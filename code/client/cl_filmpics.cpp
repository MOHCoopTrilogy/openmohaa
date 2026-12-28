/*
===========================================================================
HZM coop [bug-14585] THE FILM ROOM'S PICTURES ("a lot of recordings make the recording menu real slow").

Every card used to register its recording's full screenshot (demos/<name>.jpg, 3440x1440 = 19 MB as a texture) as a
material of its own: decoded on the game's thread, all the cards of a screen in one frame, and never released. Now:

  - ONE LOADER THREAD reads, decodes and shrinks. The game's thread only hands over finished pixels, at most
    FP_UPLOADS_PER_FRAME a frame; a card without its picture yet draws its dark box, as a card without a picture does.
  - A FIXED SET of images (re.SetDynamicImage, tr_hzm_dynimage.c): FP_CARDS small ones that the cards on show share,
    least recently drawn first out, and one bigger one for the details' screen. The number of recordings no longer
    matters to memory.
  - demos/thumbs/<name>.jpg is the card's own small picture (FP_THUMB_W x FP_THUMB_H, 16:9 out of the middle). A new
    recording gets it when it is made (renderer `demothumb`). For an older recording the loader makes it once, the first
    time its card comes on show, from demos/<name>.jpg - which stays as it is. One older than its picture is made again.

A recording's own picture is cropped to the shape it is shown in, never stretched. Map art is drawn over the whole box as before.
The thread touches nothing of the engine but its own state (fp->mx), files it was given the full path of, and libjpeg.
===========================================================================
*/

#include "client.h"
#include "cl_ui.h"
#include "cl_filmpics.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

extern "C" {
#include <jpeglib.h>
}

#define FP_CARDS             24  // three rows of three on show, a row either way ahead of them, and some to come back to
#define FP_CARD_W            512 // the images: powers of two (SetDynamicImage); drawn 16:9, so the texels are not square
#define FP_CARD_H            256
#define FP_SHOT_W            1024
#define FP_SHOT_H            512
#define FP_THUMB_W           512 // demos/thumbs/<name>.jpg - the same size as the renderers' `demothumb` writes
#define FP_THUMB_H           288
#define FP_THUMB_QUALITY     85
#define FP_MAX_JOBS          3 // waiting for the loader: a card scrolled past must not hold up the ones on show
#define FP_UPLOADS_PER_FRAME 2
#define FP_SHOT_IMAGE        "textures/hzm/film_shot.tga"

typedef struct {
    int         slot; // a card's, -1 = the big picture
    int         serial;
    std::string file;  // its own picture on disk
    std::string thumb; // where its small one is / goes ("" = none)
    byte       *mem;   // map art: the file's bytes (malloc)
    long        memLen;
    float       aspect; // crop to this, 0 = the whole picture over the whole box
    int         w, h;
} fpJob_t;

typedef struct {
    int   slot, serial;
    byte *rgba; // malloc, NULL = no picture could be read
    int   w, h;
} fpDone_t;

typedef struct {
    std::mutex              mx;
    std::condition_variable work, idle;
    std::deque<fpJob_t>     jobs;
    std::deque<fpDone_t>    done;
    bool                    busy;
    std::thread            *th;
} fpLoader_t;

// never freed: the thread may still wait on it while the process goes down
static fpLoader_t *fp;

enum { FPS_FREE, FPS_LOADING, FPS_READY, FPS_NONE };

typedef struct {
    int         state, serial, lastUsed;
    std::string demo, art;
    long long   stamp;
} fpSlot_t;

static fpSlot_t s_cards[FP_CARDS];
static fpSlot_t s_shot;      // what the big image holds or is loading
static bool     s_shotIn;    // the big image shows a picture (kept on show while the next one loads)
static int      s_frame, s_serial;
static int      s_upN;
static double   s_upMs, s_upWorst;

/*
=================================================================
the loader's side
=================================================================
*/
typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf               jb;
} fpErr_t;

static void FP_ErrorExit(j_common_ptr cinfo)
{
    longjmp(((fpErr_t *)cinfo->err)->jb, 1);
}

static void FP_OutputMessage(j_common_ptr cinfo)
{
    (void)cinfo;
}

// a whole file into malloc memory
static byte *FP_ReadFile(const char *path, long *len)
{
    FILE *f = Sys_FOpen(path, "rb");
    byte *b = NULL;

    *len = 0;
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (*len > 0 && *len < 64 * 1024 * 1024) {
        b = (byte *)malloc(*len);
        if (b && fread(b, 1, *len, f) != (size_t)*len) {
            free(b);
            b = NULL;
        }
    }
    fclose(f);
    return b;
}

// JPEG -> RGB (malloc). libjpeg shrinks by n/8 while it decodes: the smallest step that still covers needW x needH in the
// part that is used (aspect) - a 3440x1440 screenshot never exists at full size here
static byte *FP_Decode(const byte *file, long len, float aspect, int needW, int needH, int *outW, int *outH)
{
    struct jpeg_decompress_struct cinfo;
    fpErr_t                       jerr;
    byte *volatile                out = NULL;

    cinfo.err               = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit     = FP_ErrorExit;
    jerr.pub.output_message = FP_OutputMessage;
    if (setjmp(jerr.jb)) {
        jpeg_destroy_decompress(&cinfo);
        free(out);
        return NULL;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, (unsigned char *)file, (unsigned long)len);
    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    {
        float w = (float)cinfo.image_width, h = (float)cinfo.image_height;
        int   n;

        if (aspect > 0.0f) {
            if (w > h * aspect) {
                w = h * aspect;
            } else {
                h = w / aspect;
            }
        }
        for (n = 1; n < 8 && (w * n / 8 < needW || h * n / 8 < needH); n++) {
        }
        cinfo.scale_num   = n;
        cinfo.scale_denom = 8;
    }
    jpeg_start_decompress(&cinfo);
    if (cinfo.output_components != 3 || !cinfo.output_width || !cinfo.output_height || cinfo.output_width > 16384
        || cinfo.output_height > 16384) {
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }
    out = (byte *)malloc((size_t)cinfo.output_width * cinfo.output_height * 3);
    if (!out) {
        jpeg_destroy_decompress(&cinfo);
        return NULL;
    }
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = (JSAMPROW)(out + (size_t)cinfo.output_scanline * cinfo.output_width * 3);
        jpeg_read_scanlines(&cinfo, &row, 1);
    }
    *outW = cinfo.output_width;
    *outH = cinfo.output_height;
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    return out;
}

// the middle of src in the shape `aspect` (0 = all of it) over w x h: the average of the pixels under each one, bilinear when
// it is enlarged. `comps` 3 or 4 (alpha 255)
static byte *FP_Resample(const byte *src, int sw, int sh, float aspect, int w, int h, int comps)
{
    byte *out = (byte *)malloc((size_t)w * h * comps);
    float x0 = 0, y0 = 0, cw = (float)sw, ch = (float)sh, sx, sy;
    int   x, y, c;

    if (!out) {
        return NULL;
    }
    if (aspect > 0.0f) {
        if (cw > ch * aspect) {
            cw = ch * aspect;
            x0 = (sw - cw) * 0.5f;
        } else {
            ch = cw / aspect;
            y0 = (sh - ch) * 0.5f;
        }
    }
    sx = cw / w;
    sy = ch / h;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            byte *d = out + ((size_t)y * w + x) * comps;

            if (sx > 1.0f || sy > 1.0f) {
                int ax = (int)(x0 + x * sx), bx = (int)(x0 + (x + 1) * sx + 0.5f);
                int ay = (int)(y0 + y * sy), by = (int)(y0 + (y + 1) * sy + 0.5f);
                int r[3] = {0, 0, 0}, n, i, j;

                ax = ax > sw - 1 ? sw - 1 : ax;
                ay = ay > sh - 1 ? sh - 1 : ay;
                bx = bx <= ax ? ax + 1 : (bx > sw ? sw : bx);
                by = by <= ay ? ay + 1 : (by > sh ? sh : by);
                for (j = ay; j < by; j++) {
                    const byte *p = src + ((size_t)j * sw + ax) * 3;
                    for (i = ax; i < bx; i++, p += 3) {
                        r[0] += p[0];
                        r[1] += p[1];
                        r[2] += p[2];
                    }
                }
                n = (bx - ax) * (by - ay);
                for (c = 0; c < 3; c++) {
                    d[c] = (byte)((r[c] + n / 2) / n);
                }
            } else {
                float fx = x0 + (x + 0.5f) * sx - 0.5f, fy = y0 + (y + 0.5f) * sy - 0.5f;
                int   ix, iy, jx, jy;

                fx = fx < 0 ? 0 : fx;
                fy = fy < 0 ? 0 : fy;
                ix = (int)fx > sw - 1 ? sw - 1 : (int)fx;
                iy = (int)fy > sh - 1 ? sh - 1 : (int)fy;
                jx = ix + 1 > sw - 1 ? sw - 1 : ix + 1;
                jy = iy + 1 > sh - 1 ? sh - 1 : iy + 1;
                fx -= ix;
                fy -= iy;
                for (c = 0; c < 3; c++) {
                    float a = src[((size_t)iy * sw + ix) * 3 + c] * (1 - fx) + src[((size_t)iy * sw + jx) * 3 + c] * fx;
                    float b = src[((size_t)jy * sw + ix) * 3 + c] * (1 - fx) + src[((size_t)jy * sw + jx) * 3 + c] * fx;
                    d[c]    = (byte)(a * (1 - fy) + b * fy + 0.5f);
                }
            }
            if (comps == 4) {
                d[3] = 255;
            }
        }
    }
    return out;
}

// written beside its name first: a game closed in the middle leaves no half picture
static void FP_WriteThumb(const char *path, const byte *rgb, int w, int h)
{
    struct jpeg_compress_struct cinfo;
    fpErr_t                     jerr;
    char                        tmp[MAX_OSPATH + 8];
    FILE *volatile              f = NULL;

    Com_sprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = Sys_FOpen(tmp, "wb");
    if (!f) {
        return;
    }
    cinfo.err               = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit     = FP_ErrorExit;
    jerr.pub.output_message = FP_OutputMessage;
    if (setjmp(jerr.jb)) {
        jpeg_destroy_compress(&cinfo);
        fclose(f);
        remove(tmp);
        return;
    }
    jpeg_create_compress(&cinfo);
    jpeg_stdio_dest(&cinfo, f);
    cinfo.image_width      = w;
    cinfo.image_height     = h;
    cinfo.input_components = 3;
    cinfo.in_color_space   = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, FP_THUMB_QUALITY, TRUE);
    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = (JSAMPROW)(rgb + (size_t)cinfo.next_scanline * w * 3);
        jpeg_write_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    if (fclose(f) != 0) {
        remove(tmp);
        return;
    }
    remove(path); // rename does not replace on Windows
    if (rename(tmp, path) != 0) {
        remove(tmp);
    }
}

static byte *FP_FromBytes(const byte *file, long len, float aspect, int w, int h)
{
    int   sw, sh;
    byte *rgb = file ? FP_Decode(file, len, aspect, w, h, &sw, &sh) : NULL;
    byte *out = rgb ? FP_Resample(rgb, sw, sh, aspect, w, h, 4) : NULL;

    free(rgb);
    return out;
}

static byte *FP_Load(const fpJob_t *j)
{
    byte *file, *out = NULL, *rgb, *shrunk;
    long  len;
    int   sw, sh;

    if (j->mem) {
        return FP_FromBytes(j->mem, j->memLen, j->aspect, j->w, j->h);
    }
    if (j->thumb.empty()) {
        file = FP_ReadFile(j->file.c_str(), &len);
        out  = FP_FromBytes(file, len, j->aspect, j->w, j->h);
        free(file);
        return out;
    }
    // a card: its small picture, unless there is none yet or the recording was made again since
    {
        struct stat a, b;
        if (!stat(j->thumb.c_str(), &a) && !stat(j->file.c_str(), &b) && a.st_mtime >= b.st_mtime) {
            file = FP_ReadFile(j->thumb.c_str(), &len);
            out  = FP_FromBytes(file, len, j->aspect, j->w, j->h);
            free(file);
            if (out) {
                return out;
            }
        }
    }
    file = FP_ReadFile(j->file.c_str(), &len);
    rgb  = file ? FP_Decode(file, len, j->aspect, FP_THUMB_W, FP_THUMB_H, &sw, &sh) : NULL;
    free(file);
    shrunk = rgb ? FP_Resample(rgb, sw, sh, j->aspect, FP_THUMB_W, FP_THUMB_H, 3) : NULL;
    free(rgb);
    if (shrunk) {
        FP_WriteThumb(j->thumb.c_str(), shrunk, FP_THUMB_W, FP_THUMB_H);
        out = FP_Resample(shrunk, FP_THUMB_W, FP_THUMB_H, 0, j->w, j->h, 4);
        free(shrunk);
    }
    return out;
}

static void FP_ThreadMain(void)
{
    std::unique_lock<std::mutex> lk(fp->mx);

    for (;;) {
        fpJob_t  j;
        fpDone_t d;

        while (fp->jobs.empty()) {
            fp->busy = false;
            fp->idle.notify_all();
            fp->work.wait(lk);
        }
        j = fp->jobs.front();
        fp->jobs.pop_front();
        fp->busy = true;
        lk.unlock();
        d.slot   = j.slot;
        d.serial = j.serial;
        d.w      = j.w;
        d.h      = j.h;
        d.rgba   = FP_Load(&j);
        free(j.mem);
        lk.lock();
        fp->done.push_back(d);
    }
}

/*
=================================================================
the game's side
=================================================================
*/
static const char *FP_CardImage(int i)
{
    return va("textures/hzm/film_card%02d.tga", i);
}

static bool FP_Start(void)
{
    if (!re.SetDynamicImage) {
        return false;
    }
    if (!fp) {
        fp       = new fpLoader_t;
        fp->busy = false;
        fp->th   = NULL;
    }
    if (!fp->th) {
        char dir[MAX_OSPATH];

        // demos/thumbs/ is made here: the thread only writes into it
        Q_strncpyz(dir, FS_BuildOSPath(Cvar_VariableString("fs_homepath"), FS_GetCurrentGameDir(), "demos/thumbs/x"), sizeof(dir));
        FS_CreatePath(dir);
        try {
            fp->th = new std::thread(FP_ThreadMain);
        } catch (...) {
            fp->th = NULL;
            return false;
        }
    }
    return true;
}

static bool FP_Same(const fpSlot_t *s, const filmPicSource_t *src)
{
    return s->state != FPS_FREE && s->stamp == src->stamp && s->demo == src->demo && s->art == src->art;
}

static bool FP_Queue(int slot, fpSlot_t *s, const filmPicSource_t *src, float aspect, int w, int h)
{
    fpJob_t j;

    j.slot   = slot;
    j.serial = ++s_serial;
    j.mem    = NULL;
    j.memLen = 0;
    j.aspect = 0;
    j.w      = w;
    j.h      = h;
    if (src->art[0]) {
        // out of a pak: read here (a small file), decoded there
        void *buf = NULL;
        long  len = FS_ReadFileEx(src->art, &buf, qtrue);

        if (buf) {
            if (len > 0 && (j.mem = (byte *)malloc(len)) != NULL) {
                memcpy(j.mem, buf, len);
                j.memLen = len;
            }
            FS_FreeFile(buf);
        }
    } else {
        j.file   = src->osPath;
        j.aspect = aspect;
        if (slot >= 0) {
            j.thumb = FS_BuildOSPath(Cvar_VariableString("fs_homepath"), FS_GetCurrentGameDir(), va("demos/thumbs/%s.jpg", src->demo));
        }
    }
    s->serial = j.serial;
    s->demo   = src->demo;
    s->art    = src->art;
    s->stamp  = src->stamp;
    if (src->art[0] && !j.mem) {
        s->state = FPS_NONE;
        return false;
    }
    s->state = FPS_LOADING;
    {
        std::lock_guard<std::mutex> lk(fp->mx);
        if (slot < 0) {
            fp->jobs.push_front(j); // the picked recording first
        } else {
            fp->jobs.push_back(j);
        }
    }
    fp->work.notify_one();
    return true;
}

void FilmPics_Frame(void)
{
    int n;

    s_frame++;
    if (!FP_Start()) {
        return;
    }
    for (n = 0; n < FP_UPLOADS_PER_FRAME;) {
        fpDone_t  d;
        fpSlot_t *s;

        {
            std::lock_guard<std::mutex> lk(fp->mx);
            if (fp->done.empty()) {
                return;
            }
            d = fp->done.front();
            fp->done.pop_front();
        }
        s = d.slot < 0 ? &s_shot : &s_cards[d.slot];
        if (s->state == FPS_LOADING && s->serial == d.serial) { // else it was asked for something else meanwhile
            if (d.rgba) {
                auto   t0 = std::chrono::steady_clock::now();
                double ms;

                re.SetDynamicImage(d.slot < 0 ? FP_SHOT_IMAGE : FP_CardImage(d.slot), d.w, d.h, d.rgba);
                s->state = FPS_READY;
                ms       = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                s_upN++;
                s_upMs += ms;
                s_upWorst = ms > s_upWorst ? ms : s_upWorst;
                n++;
            } else {
                s->state = FPS_NONE;
            }
            if (d.slot < 0) {
                s_shotIn = d.rgba != NULL;
            }
        }
        free(d.rgba);
    }
}

int FilmPics_Card(const filmPicSource_t *src)
{
    int    i, use = -1;
    size_t waiting;

    if (!fp || !fp->th) {
        return -1;
    }
    for (i = 0; i < FP_CARDS; i++) {
        fpSlot_t *s = &s_cards[i];

        if (FP_Same(s, src)) {
            s->lastUsed = s_frame;
            return s->state == FPS_READY ? uii.Rend_RegisterMaterial(FP_CardImage(i)) : (s->state == FPS_NONE ? -1 : 0);
        }
        if (s->state == FPS_FREE) {
            if (use < 0 || s_cards[use].state != FPS_FREE) {
                use = i;
            }
        } else if (s->state != FPS_LOADING && s->lastUsed < s_frame - 1
                   && (use < 0 || (s_cards[use].state != FPS_FREE && s->lastUsed < s_cards[use].lastUsed))) {
            use = i;
        }
    }
    {
        std::lock_guard<std::mutex> lk(fp->mx);
        waiting = fp->jobs.size() + fp->done.size();
    }
    if (use < 0 || waiting >= FP_MAX_JOBS) {
        return 0; // asked again next frame
    }
    s_cards[use].lastUsed = s_frame;
    return FP_Queue(use, &s_cards[use], src, 16.0f / 9.0f, FP_CARD_W, FP_CARD_H) ? 0 : -1;
}

void FilmPics_WantShot(const filmPicSource_t *src, float aspect)
{
    if (!src) {
        s_shot.state = FPS_FREE;
        s_shotIn     = false;
        return;
    }
    if (!fp || !fp->th || FP_Same(&s_shot, src) || s_shot.state == FPS_LOADING) {
        return; // in, or one at a time: the newest pick is asked for again every frame
    }
    if (!FP_Queue(-1, &s_shot, src, aspect, FP_SHOT_W, FP_SHOT_H)) {
        s_shotIn = false;
    }
}

const char *FilmPics_ShotMaterial(void)
{
    return s_shotIn ? FP_SHOT_IMAGE : NULL;
}

void FilmPics_Forget(const char *demo)
{
    int i;

    if (fp && fp->th) {
        std::unique_lock<std::mutex> lk(fp->mx);

        for (fpJob_t& j : fp->jobs) {
            free(j.mem);
        }
        fp->jobs.clear();
        while (fp->busy) { // at most the one picture it is on
            fp->idle.wait(lk);
        }
        for (fpDone_t& d : fp->done) {
            free(d.rgba);
        }
        fp->done.clear();
    }
    for (i = 0; i <= FP_CARDS; i++) {
        fpSlot_t *s = i < FP_CARDS ? &s_cards[i] : &s_shot;
        if (s->state == FPS_LOADING || s->demo == demo) {
            s->state = FPS_FREE;
        }
    }
}

// every (re-)registration: the images exist under their names before the UI registers materials that draw them (a name
// without an image binds the default for good), 4x4 until a picture goes in - and what an earlier map left is let go
void FilmPics_RendererStarted(void)
{
    byte dark[4 * 4 * 4];
    int  i;

    if (!re.SetDynamicImage) {
        return;
    }
    for (i = 0; i < 16; i++) {
        dark[i * 4]     = 13;
        dark[i * 4 + 1] = 11;
        dark[i * 4 + 2] = 9;
        dark[i * 4 + 3] = 255;
    }
    for (i = 0; i < FP_CARDS; i++) {
        re.SetDynamicImage(FP_CardImage(i), 4, 4, dark);
        s_cards[i].state = FPS_FREE;
    }
    re.SetDynamicImage(FP_SHOT_IMAGE, 4, 4, dark);
    s_shot.state = FPS_FREE;
    s_shotIn     = false;
}

void FilmPics_Stats(int *uploads, double *uploadMs, double *worstMs)
{
    *uploads  = s_upN;
    *uploadMs = s_upMs;
    *worstMs  = s_upWorst;
    s_upN     = 0;
    s_upMs = s_upWorst = 0;
}
