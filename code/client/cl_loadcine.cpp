/*
===========================================================================
HZM coop [user 2026-10-18] LOADING-SCREEN CINEMATIC (docs/proposals/loadcine_2026-10-18, ENGINE.md "Loading cinematic").

A smooth looping clip behind the tip strip and bar while a map loads. The clip is a packed flipbook of baseline
JPEG frames (loadclips/<name>.hzlc, written by docs/tools/gen_loadclip.py), drawn with re.DrawStretchRaw - the
same call the RoQ player uses, so it makes no image/shader registration and is safe to draw from inside a load.

Why a flipbook and not RoQ: ffmpeg's RoQ encoder spends ~20 KB per 512x256 frame (no real inter-frame coding) and the
RoQ decoder must decode EVERY delta frame up to the wanted time; a flipbook frame is independent, so after a blocking
stall the next draw decodes exactly one frame (the one for "now") - no catch-up, no drift - at 1024x512 for about the
same bytes. Playback is time-based (Sys_Milliseconds), looping, with a fade in and a fade out.

Draw cadence is the existing load tick (UI_TestUpdateScreen from UI_LoadResource), re-timed while a clip plays.
Loads are single threaded on the GL context, so no frame can be drawn while one blocking call runs; the clip simply
jumps to the right frame at the next tick. See ENGINE.md for the measured gaps.

File format, little endian:
    u32 'HZLC'  u32 version(1)  u32 width  u32 height (both powers of two)  u32 fps  u32 frames  u32 aspect*1000
    u32 offset[frames + 1]      (from the start of the file; frame i = bytes [offset[i], offset[i+1]) )
    frame data                  (baseline JPEG, YCbCr, width x height)
The picture is the 16:9 (or any) source squeezed to width x height; it is drawn "cover" at the stored aspect.

ui/loadclips.txt picks the clip, one line each ('//' and '#' comments):
    map <mapname>[*] <clip> [clip ...]     first matching rule wins; several clips = a random one per load
    map <mapname>[*] -                     no clip for this map (its static or pool art shows, as before)
No match, no file, cl_loadCinematic 0, a damaged clip or a renderer without DrawStretchRaw all leave the old art alone.
===========================================================================
*/

#include "client.h"
#include "cl_ui.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

extern "C" {
#include <jpeglib.h>
}

extern "C" int  IN_HZM_GetSwapInterval(void);
extern "C" void IN_HZM_SetSwapInterval(int interval);

#define LC_MAGIC     0x434C5A48u // 'HZLC'
#define LC_VERSION   2u // 1 = original header (28 bytes), 2 = + u32 flags at 28 (bit 0: play once, then hold + slow zoom)
#define LC_FLAG_ONCE 1u
#define LC_TOKLEN    64
#define LC_TOKS      16
#define LC_MAXDIM    2048
#define LC_MAXFRAMES 4096

static cvar_t *cl_loadCinematic;  // 1 = play a clip when the map has one
static cvar_t *cl_loadCineVsync;  // 1 = swap interval 0 while a clip plays (the load must not wait for the display)
static cvar_t *cl_loadCineFps;    // draw cadence ceiling during a load (the clip's own rate is in the file)
static cvar_t *cl_loadCineFadeMs; // fade in and out length
static cvar_t *cl_loadCineSpeed;  // test aid: clip time runs this many times faster (a 4x clip ends in a quarter of the time), 1 = real
static cvar_t *cl_loadCineThread; // 1 = frames are decoded on a worker thread (the load tick only uploads), 0 = on the load thread

static struct {
    qboolean  active;
    byte     *file;
    int       fileLen;
    unsigned  w, h, fps, frames, aspect1000, flags;
    unsigned *off;  // frames + 1 offsets (copied out of the file: it is not aligned)
    byte     *rgba; // w * h * 4
    int       cur;  // frame currently in rgba, -1 none
    float     lastZoom; // zoom of the last drawn frame (play-once hold)
    qboolean  heldStart; // a transit (lobby / briefing) load: shows the clip's LAST frame from the first draw, no replay
    int       baseHoldMs; // hold time already spent on this picture by the previous transit load (the zoom drift carries on)
    int       holdNowMs;  // hold time at the last draw
    char      name[LC_TOKLEN];
    char      map[MAX_QPATH];
    int       startMs; // Sys_Milliseconds at the first draw; 0 until then
    int       beginMs;
    float     fadeOut; // 0 = none, up to 1 = black (UI_EndLoad's fade)

    // measurements (printed by CL_LoadCine_End; always counted, free)
    int draws, decodes, decodeMsTotal, decodeMsMax, drawMsTotal, drawMsMax, lastDrawMs;
    int wdecodes, wdecodeMsTotal, wdecodeMsMax, lagDraws; // [mapclipshd] worker decodes; draws showing an older frame than "now"
    int gapMax, gaps50, gaps100, gaps200;
    int shown[LC_MAXFRAMES / 32];
    int distinct;
} s_lc;

// survives a clip: the rotation state and the swap interval we changed
static struct {
    unsigned rng;
    char     last[LC_TOKLEN];
    int      savedSwap; // -1 = not changed by us
    char     played[LC_TOKLEN];   // the clip of the last load that showed one (the fallback picture of a transit load)
    char     weak[LC_TOKLEN];     // a MISSION load played this clip (it may be followed by the lobby of the same mission: session start)
    char     strong[LC_TOKLEN];   // a lobby / briefing load showed this clip: the mission load that follows holds its last frame
    char     holdClip[LC_TOKLEN]; // hold zoom carry-over: the clip and the hold time it had reached
    int      holdMs;
} s_lcKeep = {0, "", -1, "", "", "", "", 0};

typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf               jb;
} lcErr_t;

static void LC_ErrorExit(j_common_ptr cinfo)
{
    longjmp(((lcErr_t *)cinfo->err)->jb, 1);
}

static void LC_OutputMessage(j_common_ptr cinfo)
{
    (void)cinfo;
}

static unsigned LC_U32(const byte *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static void LC_StopWorker(void);

static void LC_Free(void)
{
    LC_StopWorker(); // [mapclipshd] before the file and the buffers it reads / writes go
    if (s_lc.file) {
        free(s_lc.file);
    }
    if (s_lc.off) {
        free(s_lc.off);
    }
    if (s_lc.rgba) {
        free(s_lc.rgba);
    }
    memset(&s_lc, 0, sizeof(s_lc));
}

// Decodes frame n into dst (w * h * 4). qfalse on any damage. Reads only s_lc.file / off / w / h / fileLen, which do not
// change while a clip is open, so the worker thread may call it (each call has its own libjpeg state).
static qboolean LC_DecodeInto(int n, byte *outRgba)
{
    struct jpeg_decompress_struct cinfo;
    lcErr_t                       jerr;
    unsigned                      y, a = s_lc.off[n], b = s_lc.off[n + 1];

    if (b <= a || b > (unsigned)s_lc.fileLen) {
        return qfalse;
    }

    cinfo.err               = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit     = LC_ErrorExit;
    jerr.pub.output_message = LC_OutputMessage;
    if (setjmp(jerr.jb)) {
        jpeg_destroy_decompress(&cinfo);
        return qfalse;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, s_lc.file + a, (unsigned long)(b - a));
    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space     = JCS_RGB;
    cinfo.dct_method          = JDCT_IFAST;
    cinfo.do_fancy_upsampling = FALSE;
    cinfo.do_block_smoothing  = FALSE;
    jpeg_start_decompress(&cinfo);
    if (cinfo.output_width != s_lc.w || cinfo.output_height != s_lc.h || cinfo.output_components != 3) {
        jpeg_destroy_decompress(&cinfo);
        return qfalse;
    }
    for (y = 0; y < s_lc.h; y++) {
        // the 3 byte/pixel scanline is parked in the tail of its own 4 byte/pixel row (w*3 fits in w*4 after w bytes)
        // and spread forward in place: the writer (4x+3) never passes the unread input (w+3x+3) while x < w
        byte    *dst = outRgba + (size_t)y * s_lc.w * 4;
        byte    *src = dst + s_lc.w;
        JSAMPROW rp  = (JSAMPROW)src;
        unsigned x;

        jpeg_read_scanlines(&cinfo, &rp, 1);
        for (x = 0; x < s_lc.w; x++) {
            byte r = src[x * 3], g = src[x * 3 + 1], bl = src[x * 3 + 2];

            dst[x * 4]     = r;
            dst[x * 4 + 1] = g;
            dst[x * 4 + 2] = bl;
            dst[x * 4 + 3] = 255;
        }
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    return qtrue;
}

static qboolean LC_Decode(int n)
{
    return LC_DecodeInto(n, s_lc.rgba);
}

/*
[mapclipshd] THE DECODE WORKER. A 2048x1024 4:4:4 frame costs 10-15 ms in the bundled IJG jpeg-9f (1024x512 4:2:0 was 2 ms),
and the load tick is the load thread: decoding there added ~1 s of work to a load. The worker follows the clip's clock by itself:
each draw publishes (the frame it wants, Sys_Milliseconds), the worker extrapolates that clock and decodes the frame due ONE STEP
AHEAD of it into its work buffer, then swaps it into the ready buffer (three buffers: the draw's front, ready, work). A draw takes
the ready frame when it is due, late or one step early, and shows it - a pointer swap, never a wait. So every draw shows the frame for "now",
as the old load-thread decode did, however irregular the load ticks are (v1 asked for one frame per draw and fell behind after
every stall: 57 of 110 frames on a disc-mission load, bug-10914). The first draw still decodes on the load thread (a held
transit picture never flashes frame 0). All shared state is under s_lcw.mx; only the worker touches `work`, only the draw `front`.
*/
static struct {
    std::thread            *th;
    std::mutex              mx;
    std::condition_variable cv;
    byte                   *ready, *work;
    int                     readyFrame, readyMs, failed, lastDone;
    int                     clockFrame, clockMs; // the last draw's wanted frame and when (-1 = no draw yet)
    float                   rate;                // clip frames per real millisecond (fps * cl_loadCineSpeed / 1000)
    bool                    quit;
} s_lcw = {NULL, {}, {}, NULL, NULL, -1, 0, -1, -1, -1, 0, 0.024f, false};

static int LC_NextFrame(int f)
{
    if (f + 1 < (int)s_lc.frames) {
        return f + 1;
    }
    return (s_lc.flags & LC_FLAG_ONCE) ? (int)s_lc.frames - 1 : 0;
}

static void LC_WorkerMain(void)
{
    std::unique_lock<std::mutex> lk(s_lcw.mx);

    while (!s_lcw.quit) {
        int  target, ms;
        bool ok;

        if (s_lcw.clockMs < 0) {
            s_lcw.cv.wait_for(lk, std::chrono::milliseconds(5));
            continue;
        }
        target = s_lcw.clockFrame + (int)((float)(Sys_Milliseconds() - s_lcw.clockMs) * s_lcw.rate);
        if (s_lc.flags & LC_FLAG_ONCE) {
            if (target > (int)s_lc.frames - 1) {
                target = (int)s_lc.frames - 1;
            }
        } else {
            target %= (int)s_lc.frames;
        }
        target = LC_NextFrame(target); // one step ahead: decoded before it is due
        if (target == s_lcw.lastDone) {
            s_lcw.cv.wait_for(lk, std::chrono::milliseconds(4));
            continue;
        }
        lk.unlock();
        auto t0 = std::chrono::steady_clock::now();
        ok      = LC_DecodeInto(target, s_lcw.work) ? true : false;
        ms      = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        lk.lock();
        s_lcw.lastDone = target;
        if (ok) {
            byte *t          = s_lcw.ready;
            s_lcw.ready      = s_lcw.work;
            s_lcw.work       = t;
            s_lcw.readyFrame = target;
            s_lcw.readyMs    = ms;
        } else {
            s_lcw.failed = target;
        }
    }
}

static void LC_StopWorker(void)
{
    if (s_lcw.th) {
        {
            std::lock_guard<std::mutex> lk(s_lcw.mx);
            s_lcw.quit = true;
        }
        s_lcw.cv.notify_all();
        s_lcw.th->join();
        delete s_lcw.th;
        s_lcw.th = NULL;
    }
    if (s_lcw.ready) {
        free(s_lcw.ready);
        s_lcw.ready = NULL;
    }
    if (s_lcw.work) {
        free(s_lcw.work);
        s_lcw.work = NULL;
    }
    s_lcw.readyFrame = s_lcw.failed = s_lcw.lastDone = s_lcw.clockFrame = s_lcw.clockMs = -1;
    s_lcw.quit = false;
}

static void LC_StartWorker(void)
{
    if (s_lcw.th || !cl_loadCineThread || !cl_loadCineThread->integer) {
        return;
    }
    s_lcw.ready = (byte *)malloc((size_t)s_lc.w * s_lc.h * 4);
    s_lcw.work  = (byte *)malloc((size_t)s_lc.w * s_lc.h * 4);
    if (!s_lcw.ready || !s_lcw.work) {
        free(s_lcw.ready);
        free(s_lcw.work);
        s_lcw.ready = s_lcw.work = NULL;
        return; // the load-thread path then
    }
    s_lcw.readyFrame = s_lcw.failed = s_lcw.clockFrame = s_lcw.clockMs = -1;
    s_lcw.lastDone   = s_lc.cur; // the first draw decoded it already
    s_lcw.quit       = false;
    try {
        s_lcw.th = new std::thread(LC_WorkerMain);
    } catch (...) {
        s_lcw.th = NULL;
        free(s_lcw.ready);
        free(s_lcw.work);
        s_lcw.ready = s_lcw.work = NULL;
    }
}

// the worker's part of a draw: publishes the clock, and brings the newest decoded frame into s_lc.rgba once it is due (or late).
// Never waits.
static void LC_WorkerPump(int frame, int now, float rate)
{
    int swapped = -1, failed = -1, ms = 0;

    {
        std::lock_guard<std::mutex> lk(s_lcw.mx);

        s_lcw.clockFrame = frame;
        s_lcw.clockMs    = now;
        s_lcw.rate       = rate;
        if (s_lcw.failed >= 0) {
            failed       = s_lcw.failed;
            s_lcw.failed = -1;
        }
        if (s_lcw.readyFrame >= 0 && s_lcw.readyFrame != s_lc.cur) {
            int ahead = s_lcw.readyFrame - frame;

            if (!(s_lc.flags & LC_FLAG_ONCE) && ahead < -(int)s_lc.frames / 2) {
                ahead += (int)s_lc.frames; // a looping clip that wrapped
            }
            if (ahead <= 1) { // due, late, or one step early (< 1/24 s): the worker always works one step ahead, and a
                              // draw that only took frames already due could find the ready frame one ahead every time
                byte *t          = s_lc.rgba;
                s_lc.rgba        = s_lcw.ready;
                s_lcw.ready      = t;
                swapped          = s_lcw.readyFrame;
                ms               = s_lcw.readyMs;
                s_lcw.readyFrame = -1;
            }
        }
    }
    s_lcw.cv.notify_one();
    if (swapped >= 0) {
        s_lc.cur = swapped;
        s_lc.wdecodes++;
        s_lc.wdecodeMsTotal += ms;
        if (ms > s_lc.wdecodeMsMax) {
            s_lc.wdecodeMsMax = ms;
        }
    }
    if (failed >= 0) {
        Com_Printf("^~^~^ LOADCINE decode failed frame %d (worker) - skipped\n", failed);
    }
}

static int LC_Tokens(const char *ls, const char *le, char tok[][LC_TOKLEN], int max)
{
    int n = 0;

    while (ls < le && n < max) {
        int k = 0;
        while (ls < le && (*ls == ' ' || *ls == '\t' || *ls == '\r')) {
            ls++;
        }
        if (ls >= le || (le - ls >= 2 && ls[0] == '/' && ls[1] == '/') || *ls == '#') {
            break;
        }
        while (ls < le && *ls != ' ' && *ls != '\t' && *ls != '\r') {
            if (k < LC_TOKLEN - 1) {
                tok[n][k++] = *ls;
            }
            ls++;
        }
        tok[n][k] = 0;
        n++;
    }
    return n;
}

static qboolean LC_MapMatches(const char *pattern, const char *mapname)
{
    size_t len = strlen(pattern);

    if (len && pattern[len - 1] == '*') {
        return !Q_stricmpn(pattern, mapname, (int)(len - 1)) ? qtrue : qfalse;
    }
    return !Q_stricmp(pattern, mapname) ? qtrue : qfalse;
}

void CL_LoadCine_Init(void)
{
    cl_loadCinematic  = Cvar_Get("cl_loadCinematic", "1", CVAR_ARCHIVE);
    cl_loadCineVsync  = Cvar_Get("cl_loadCineVsync", "1", 0);
    cl_loadCineFps    = Cvar_Get("cl_loadCineFps", "30", 0);
    cl_loadCineFadeMs = Cvar_Get("cl_loadCineFadeMs", "450", 0);
    cl_loadCineSpeed  = Cvar_Get("cl_loadCineSpeed", "1", 0);
    cl_loadCineThread = Cvar_Get("cl_loadCineThread", "1", 0);
    Cvar_Get("ui_loadCineOn", "0", 0);
}

qboolean CL_LoadCine_Active(void)
{
    return s_lc.active;
}

// ms between draws the load tick must keep while a clip plays (start to start)
int CL_LoadCine_TickMs(void)
{
    int fps = cl_loadCineFps ? cl_loadCineFps->integer : 30;

    if (fps < 5) {
        fps = 5;
    }
    if (fps > 60) {
        fps = 60;
    }
    return 1000 / fps;
}

static void LC_RestoreSwap(void)
{
    if (s_lcKeep.savedSwap >= 0) {
        int during = IN_HZM_GetSwapInterval();

        IN_HZM_SetSwapInterval(s_lcKeep.savedSwap);
        Com_Printf(
            "^~^~^ LOADCINE swap during=%d restored=%d now=%d\n", during, s_lcKeep.savedSwap, IN_HZM_GetSwapInterval()
        );
        s_lcKeep.savedSwap = -1;
    }
}

// the load tick calls this before each draw: the swap interval must be 0 (a vsynced swap is a ~16 ms wait per tick)
void CL_LoadCine_PreDraw(void)
{
    int cur;

    if (!s_lc.active || !cl_loadCineVsync || !cl_loadCineVsync->integer) {
        return;
    }
    cur = IN_HZM_GetSwapInterval();
    if (cur > 0) {
        if (s_lcKeep.savedSwap < 0) {
            s_lcKeep.savedSwap = cur;
        }
        IN_HZM_SetSwapInterval(0);
    }
}

void CL_LoadCine_End(const char *how)
{
    if (s_lc.active) {
        float avg = s_lc.decodes ? (float)s_lc.decodeMsTotal / (float)s_lc.decodes : 0.0f;
        float dav = s_lc.draws ? (float)s_lc.drawMsTotal / (float)s_lc.draws : 0.0f;

        Com_Printf("^~^~^ LOADCINE once=%d lastframe=%d/%u zoom=%.4f\n", (s_lc.flags & LC_FLAG_ONCE) ? 1 : 0, s_lc.cur, s_lc.frames, s_lc.lastZoom);
        Com_Printf(
            "^~^~^ LOADCINE end=%s map=%s clip=%s ms=%d draws=%d distinct=%d/%u decode_avg=%.2f decode_max=%d "
            "draw_avg=%.2f draw_max=%d gapmax=%d gaps_over50=%d over100=%d over200=%d wdecodes=%d wdecode_avg=%.2f wdecode_max=%d lag=%d\n",
            how,
            s_lc.map,
            s_lc.name,
            Sys_Milliseconds() - s_lc.beginMs,
            s_lc.draws,
            s_lc.distinct,
            s_lc.frames,
            avg,
            s_lc.decodeMsMax,
            dav,
            s_lc.drawMsMax,
            s_lc.gapMax,
            s_lc.gaps50,
            s_lc.gaps100,
            s_lc.gaps200,
            s_lc.wdecodes,
            s_lc.wdecodes ? (float)s_lc.wdecodeMsTotal / (float)s_lc.wdecodes : 0.0f,
            s_lc.wdecodeMsMax,
            s_lc.lagDraws
        );
    }
    if (s_lc.active && strcmp(how, "end") && !((s_lc.flags & LC_FLAG_ONCE) && s_lc.cur >= (int)s_lc.frames - 1)) {
        // HZM coop [lobbyload]: a clip that had already reached its last frame counts as seen, so the lobby holds that picture (no replay)
        s_lcKeep.weak[0] = 0; // cut short (a redirect: the picked mission was replaced by the lobby after a few seconds): not seen
    }
    if (s_lc.active && (s_lc.flags & LC_FLAG_ONCE)) {
        Q_strncpyz(s_lcKeep.holdClip, s_lc.name, sizeof(s_lcKeep.holdClip));
        s_lcKeep.holdMs = s_lc.holdNowMs; // a later load of the same picture carries the zoom drift on
    }
    LC_RestoreSwap();
    LC_Free();
    if (cl_loadCinematic) {
        Cvar_Set("ui_loadCineOn", "0");
    }
}

static qboolean LC_Open(const char *clip, const char *mapname)
{
    char         path[MAX_QPATH];
    fileHandle_t f = 0;
    long         len;
    byte        *buf;
    unsigned     i, hdr, hdrOff;

    Com_sprintf(path, sizeof(path), "loadclips/%s.hzlc", clip);
    len = FS_FOpenFileRead(path, &f, qtrue, qtrue);
    if (len < 40 || !f) {
        if (f) {
            FS_FCloseFile(f);
        }
        return qfalse;
    }
    buf = (byte *)malloc((size_t)len);
    if (!buf) {
        FS_FCloseFile(f);
        return qfalse;
    }
    if ((long)FS_Read(buf, (size_t)len, f) != len) {
        free(buf);
        FS_FCloseFile(f);
        return qfalse;
    }
    FS_FCloseFile(f);

    memset(&s_lc, 0, sizeof(s_lc));
    s_lc.file    = buf;
    s_lc.fileLen = (int)len;
    if (LC_U32(buf) != LC_MAGIC || (LC_U32(buf + 4) != 1u && LC_U32(buf + 4) != LC_VERSION)) {
        goto bad;
    }
    hdrOff = LC_U32(buf + 4) == 1u ? 28 : 32;
    s_lc.flags = hdrOff == 32 ? LC_U32(buf + 28) : 0;
    s_lc.w          = LC_U32(buf + 8);
    s_lc.h          = LC_U32(buf + 12);
    s_lc.fps        = LC_U32(buf + 16);
    s_lc.frames     = LC_U32(buf + 20);
    s_lc.aspect1000 = LC_U32(buf + 24);
    if (!s_lc.w || !s_lc.h || s_lc.w > LC_MAXDIM || s_lc.h > LC_MAXDIM || (s_lc.w & (s_lc.w - 1))
        || (s_lc.h & (s_lc.h - 1)) || !s_lc.fps || s_lc.fps > 120 || s_lc.frames < 2 || s_lc.frames > LC_MAXFRAMES
        || s_lc.aspect1000 < 500 || s_lc.aspect1000 > 4000) {
        goto bad;
    }
    hdr = hdrOff + 4 * (s_lc.frames + 1);
    if ((unsigned)len < hdr) {
        goto bad;
    }
    s_lc.off = (unsigned *)malloc(sizeof(unsigned) * (s_lc.frames + 1));
    if (!s_lc.off) {
        goto bad;
    }
    for (i = 0; i <= s_lc.frames; i++) {
        s_lc.off[i] = LC_U32(buf + hdrOff + 4 * i);
        if (s_lc.off[i] > (unsigned)len || (i && s_lc.off[i] < s_lc.off[i - 1]) || s_lc.off[i] < hdr) {
            goto bad;
        }
    }
    s_lc.rgba = (byte *)malloc((size_t)s_lc.w * s_lc.h * 4);
    if (!s_lc.rgba) {
        goto bad;
    }
    if (!LC_Decode(0)) {
        goto bad;
    }
    s_lc.cur = 0;
    Q_strncpyz(s_lc.name, clip, sizeof(s_lc.name));
    Q_strncpyz(s_lc.map, mapname, sizeof(s_lc.map));
    return qtrue;

bad:
    Com_Printf("^~^~^ LOADCINE bad clip %s\n", path);
    LC_Free();
    return qfalse;
}

// Reads ui/loadclips.txt for `mapname`: the clips of its first matching rule (return = count), -1 no rule, -2 an explicit "-".
// Also collects the `transit` clip list (the fallback picture of a lobby / briefing load that knows nothing else).
// skipAny: the catch-all `map *` is not a rule for this map (a lobby / briefing load: it would hide the upcoming mission's clip).
static int LC_RuleClips(const char *buf, long len, const char *mapname, char clips[][LC_TOKLEN], char transit[][LC_TOKLEN], int *nTransit, qboolean skipAny)
{
    const char *p = buf, *end = buf + len;
    char        tok[LC_TOKS][LC_TOKLEN];
    int         nClips = -1, n, i;

    while (p < end) {
        const char *ls = p;
        const char *le;

        while (p < end && *p != '\n') {
            p++;
        }
        le = p;
        if (p < end) {
            p++;
        }
        n = LC_Tokens(ls, le, tok, LC_TOKS);
        if (transit && nTransit && n >= 2 && !Q_stricmp(tok[0], "transit") && !*nTransit) {
            for (i = 1; i < n; i++) {
                Q_strncpyz(transit[(*nTransit)++], tok[i], LC_TOKLEN);
            }
        } else if (nClips == -1 && mapname && n >= 3 && !Q_stricmp(tok[0], "map") && !(skipAny && !strcmp(tok[1], "*"))
                   && LC_MapMatches(tok[1], mapname)) {
            nClips = 0;
            for (i = 2; i < n; i++) {
                if (!strcmp(tok[i], "-")) {
                    nClips = 0;
                    break;
                }
                Q_strncpyz(clips[nClips++], tok[i], LC_TOKLEN);
            }
            if (!nClips) {
                nClips = -2; // an explicit "-": no clip for this map
            }
        }
    }
    return nClips;
}

static qboolean LC_IsTransitMap(const char *m)
{
    return (m && (!Q_stricmpn(m, "co_lobby", 8) || !Q_stricmpn(m, "briefing", 8))) ? qtrue : qfalse;
}

static int LC_Find(char clips[][LC_TOKLEN], int n, const char *name)
{
    int i;

    for (i = 0; i < n; i++) {
        if (name[0] && !Q_stricmp(clips[i], name)) {
            return i;
        }
    }
    return -1;
}

// Own \keyalue scan: Info_ValueForKey returns one of two static ring buffers, and the caller's `mapname` (CL_ParseGamestate) is one of them.
#define LC_SEP 0x5C // the info-string separator, a backslash
static void LC_InfoValue(const char *info, const char *key, char *out, int size)
{
    size_t klen = strlen(key);

    out[0] = 0;
    if (!info) {
        return;
    }
    while (*info) {
        const char *k, *v;
        size_t      vl;

        if (*info == LC_SEP) {
            info++;
        }
        k = info;
        while (*info && *info != LC_SEP) {
            info++;
        }
        if (!*info) {
            return;
        }
        v = ++info;
        while (*info && *info != LC_SEP) {
            info++;
        }
        vl = (size_t)(info - v);
        if ((size_t)(v - 1 - k) == klen && !Q_stricmpn(k, key, (int)klen)) {
            if (vl >= (size_t)size) {
                vl = (size_t)size - 1;
            }
            memcpy(out, v, vl);
            out[vl] = 0;
            return;
        }
    }
}

// HZM coop [lobbyload, user 2026-12-20 "each mission should use its own loading screen even when loading into the lobby"]
// The mission a lobby / briefing load leads to, "" when unknown or when `mapname` is itself a mission. Called once per load by UI_BeginLoad.
// lobbyLaunch clears coop_campaignNext before the briefing map, so a briefing keeps the target of the lobby load just before it.
const char *CL_LoadCine_UpcomingMap(const char *mapname)
{
    static char target[MAX_QPATH];
    char        prev[MAX_QPATH];

    Q_strncpyz(prev, target, sizeof(prev));
    target[0] = 0;
    if (!LC_IsTransitMap(mapname)) {
        return target;
    }
    if (com_sv_running && com_sv_running->integer) {
        Q_strncpyz(target, Cvar_VariableString("coop_campaignNext"), sizeof(target)); // listen host: the server's own cvar
    } else {
        // remote client: the game publishes it as a CVAR_SERVERINFO key; the gamestate that starts this load carries it
        // (CL_ParseGamestate calls UI_BeginLoad after the configstrings are in). Old servers have no such key = unknown.
        LC_InfoValue(cl.gameState.stringData + cl.gameState.stringOffsets[CS_SERVERINFO], "coop_campaignNext", target, sizeof(target));
    }
    if (LC_IsTransitMap(target)) {
        target[0] = 0;
    }
    if (!target[0] && !Q_stricmpn(mapname, "briefing", 8)) {
        Q_strncpyz(target, prev, sizeof(target));
    }
    return target;
}

// Called by UI_BeginLoad. Returns qtrue when a clip will play (ui_loadCineOn 1).
//
// HZM coop [loadhold-fix]: a coop session start is THREE loads (the picked mission, the lobby co_lobby1, the mission again) and a level change
// TWO (lobby, next mission). The lobby / briefing loads have no rule of their own and used to show the static art pool. The clip of a mission
// plays ONCE, on whichever of its loads comes first; the following loads of the same mission hold its last frame:
//   mission load  : plays the clip (weak = it), unless a lobby already showed it (strong): then it holds the last frame
//   lobby/briefing: the UPCOMING mission is the server cvar coop_campaignNext (readable on a listen host); its clip plays unless this
//                   session's mission load just played it (weak) or a lobby showed it (strong): then the last frame holds
//   target unknown: the mission clip a lobby showed last (strong), else the first `transit` clip, else the clip shown last
qboolean CL_LoadCine_Begin(const char *mapname, const char *upcoming)
{
    char       *buf = NULL;
    long        len;
    char        clips[LC_TOKS][LC_TOKLEN], tclips[LC_TOKS][LC_TOKLEN], transit[LC_TOKS][LC_TOKLEN];
    int         nClips, nT = -1, nTransit = 0, pick = 0, i;
    qboolean    isTransit, held = qfalse;
    const char *chosen;
    char        target[MAX_QPATH];

    if (s_lc.active) {
        CL_LoadCine_End("restart");
    }
    Cvar_Set("ui_loadCineOn", "0");
    if (!cl_loadCinematic || !cl_loadCinematic->integer || !mapname || !*mapname || !cls.rendererReady
        || !re.DrawStretchRaw) {
        Com_Printf("^~^~^ LOADCINE skip map=%s why=gate cvar=%d rendererReady=%d stretch=%d\n", mapname ? mapname : "", cl_loadCinematic ? cl_loadCinematic->integer : -1, (int)cls.rendererReady, re.DrawStretchRaw ? 1 : 0);
        return qfalse;
    }

    len = FS_ReadFile("ui/loadclips.txt", (void **)&buf);
    if (len <= 0 || !buf) {
        Com_Printf("^~^~^ LOADCINE skip map=%s why=no ui/loadclips.txt\n", mapname);
        return qfalse;
    }
    isTransit = LC_IsTransitMap(mapname);
    nClips    = LC_RuleClips(buf, len, mapname, clips, transit, &nTransit, isTransit);
    target[0] = 0;
    if (isTransit && nClips == -1 && upcoming && upcoming[0]) {
        Q_strncpyz(target, upcoming, sizeof(target));
        nT = LC_RuleClips(buf, len, target, tclips, NULL, NULL, qfalse);
    }
    FS_FreeFile(buf);

    s_lcKeep.rng ^= (unsigned)Sys_Milliseconds() * 2654435761u;
    s_lcKeep.rng = s_lcKeep.rng * 1664525u + 1013904223u;

    if (!isTransit || nClips != -1) {
        // a mission load (or a transit map that has a rule / "-" of its own: used as written)
        if (nClips <= 0) {
            Com_Printf("^~^~^ LOADCINE skip map=%s why=no rule (nClips=%d)\n", mapname, nClips);
            return qfalse;
        }
        pick = (int)((s_lcKeep.rng >> 8) % (unsigned)nClips);
        if (nClips > 1 && !Q_stricmp(clips[pick], s_lcKeep.last)) {
            pick = (pick + 1) % nClips;
        }
        if (!isTransit && (i = LC_Find(clips, nClips, s_lcKeep.strong)) >= 0) {
            pick = i; // a lobby already showed this mission's clip: hold its last frame
            held = qtrue;
            s_lcKeep.strong[0] = 0;
        } else if (!isTransit) {
            s_lcKeep.strong[0] = 0; // a stale lobby picture of some other mission
        }
        chosen = clips[pick];
    } else if (nT > 0) {
        // lobby / briefing with a known target mission: that mission's clip
        pick = (int)((s_lcKeep.rng >> 8) % (unsigned)nT);
        if ((i = LC_Find(tclips, nT, s_lcKeep.weak)) >= 0 || (i = LC_Find(tclips, nT, s_lcKeep.strong)) >= 0) {
            pick = i;
            held = qtrue; // seen on the mission load that just played (session start) or on the previous transit load
        }
        chosen = tclips[pick];
    } else if (s_lcKeep.strong[0]) {
        chosen = s_lcKeep.strong;
        held   = qtrue;
    } else if (nTransit > 0) {
        // unknown mission: the neutral theatre map, never the picture of the mission played before
        chosen = transit[0];
        held   = !Q_stricmp(s_lcKeep.played, transit[0]) ? qtrue : qfalse;
    } else if (s_lcKeep.played[0]) {
        chosen = s_lcKeep.played;
        held   = qtrue;
    } else {
        Com_Printf("^~^~^ LOADCINE skip map=%s why=no rule (nClips=%d)\n", mapname, nClips);
        return qfalse;
    }

    if (!LC_Open(chosen, mapname)) {
        Com_Printf("^~^~^ LOADCINE skip map=%s why=clip %s did not open\n", mapname, chosen);
        return qfalse;
    }
    if (held && !(s_lc.flags & LC_FLAG_ONCE)) {
        held = qfalse; // a looping clip has no "last frame" to keep: it plays as a normal clip
    }
    if (held) {
        s_lc.heldStart  = qtrue;
        s_lc.baseHoldMs = !Q_stricmp(s_lcKeep.holdClip, s_lc.name) ? s_lcKeep.holdMs : 0;
    }
    // book-keeping of what the viewer has now seen
    if (!isTransit) {
        if (!held) {
            Q_strncpyz(s_lcKeep.weak, s_lc.name, sizeof(s_lcKeep.weak));
        } else {
            s_lcKeep.weak[0] = 0;
        }
    } else if (nT > 0) {
        Q_strncpyz(s_lcKeep.strong, s_lc.name, sizeof(s_lcKeep.strong));
        s_lcKeep.weak[0] = 0;
    }
    Q_strncpyz(s_lcKeep.played, s_lc.name, sizeof(s_lcKeep.played));
    Q_strncpyz(s_lcKeep.last, s_lc.name, sizeof(s_lcKeep.last));
    s_lc.active  = qtrue;
    s_lc.beginMs = Sys_Milliseconds();
    Cvar_Set("ui_loadCineOn", "1");
    Com_Printf(
        "^~^~^ LOADCINE begin map=%s clip=%s %ux%u %ufps %u frames %.1f MB held=%d target=%s\n",
        mapname,
        s_lc.name,
        s_lc.w,
        s_lc.h,
        s_lc.fps,
        s_lc.frames,
        (double)s_lc.fileLen / 1048576.0,
        held ? 1 : 0,
        target[0] ? target : "-"
    );
    return qtrue;
}

int CL_LoadCine_ElapsedMs(void)
{
    return s_lc.active ? Sys_Milliseconds() - s_lc.beginMs : 0;
}

void CL_LoadCine_SetFadeOut(float a)
{
    s_lc.fadeOut = a < 0 ? 0 : (a > 1 ? 1 : a);
}

int CL_LoadCine_FadeMs(void)
{
    int ms = cl_loadCineFadeMs ? cl_loadCineFadeMs->integer : 450;

    return ms < 0 ? 0 : (ms > 3000 ? 3000 : ms);
}

// Draws the current frame to cover the sw x sh screen, then the fade. Called from the loading menu's hzm_loadcine widget.
void CL_LoadCine_Draw(float sw, float sh)
{
    int    now, t, frame, fadeMs, t1, dm;
    float  aspect, dw, dh, a, zoom = 1.0f;
    vec4_t c;

    if (!s_lc.active || sw < 1 || sh < 1) {
        return;
    }
    now = Sys_Milliseconds();
    if (!s_lc.startMs) {
        s_lc.startMs = now;
    }
    t     = now - s_lc.startMs;
    {
        float sp = cl_loadCineSpeed ? cl_loadCineSpeed->value : 1.0f;

        if (sp > 1.0f && sp <= 16.0f) {
            t = (int)((float)t * sp); // test aid: lets a real clip end inside a short load to prove the hold
        }
    }
    if (s_lc.flags & LC_FLAG_ONCE) {
        // play once, then hold the last frame; the hold drifts in slowly (about 2% per 10 s) until the load ends
        long long fr = (long long)(s_lc.heldStart ? t + (int)((long long)s_lc.frames * 1000 / s_lc.fps) + 1 : t) * (long long)s_lc.fps / 1000;

        frame = fr >= (long long)s_lc.frames ? (int)s_lc.frames - 1 : (int)fr;
        if (fr >= (long long)s_lc.frames) {
            int holdMs = (s_lc.heldStart ? t + 1 : t - (int)((long long)s_lc.frames * 1000 / s_lc.fps)) + s_lc.baseHoldMs;

            s_lc.holdNowMs = holdMs;
            zoom = 1.0f + 0.002f * (float)holdMs / 1000.0f;
            if (zoom > 1.2f) {
                zoom = 1.2f;
            }
        }
    } else {
        frame = (int)(((long long)t * (long long)s_lc.fps / 1000) % (long long)s_lc.frames);
    }

    if (s_lcw.th && s_lc.draws > 0) {
        LC_WorkerPump(frame, now, (float)s_lc.fps * (cl_loadCineSpeed && cl_loadCineSpeed->value > 1.0f && cl_loadCineSpeed->value <= 16.0f
                                                     ? cl_loadCineSpeed->value : 1.0f) / 1000.0f); // [mapclipshd] decoded off the load thread
        if (s_lc.cur != frame) {
            s_lc.lagDraws++;
        }
        frame = s_lc.cur;
    } else if (frame != s_lc.cur) {
        int t0 = Sys_Milliseconds(), dt;

        if (!LC_Decode(frame)) {
            // HZM coop [loadhold-fix]: a bad frame must not drop the clip (ui_loadCineOn would stay 1 with nothing drawn and the
            // menu's static art would show through for the rest of the load): hold the buffer as it is and do not retry the frame.
            Com_Printf("^~^~^ LOADCINE decode failed frame %d - holding frame %d\n", frame, s_lc.cur);
            s_lc.cur = frame;
            goto drawn_decode;
        }
        dt       = Sys_Milliseconds() - t0;
        s_lc.cur = frame;
        s_lc.decodes++;
        s_lc.decodeMsTotal += dt;
        if (dt > s_lc.decodeMsMax) {
            s_lc.decodeMsMax = dt;
        }
    }
drawn_decode:
    if (!s_lcw.th && s_lc.draws == 0) {
        LC_StartWorker(); // after the first (load-thread) decode: from now on the worker decodes
    }
    if (frame >= 0 && !(s_lc.shown[frame >> 5] & (1 << (frame & 31)))) {
        s_lc.shown[frame >> 5] |= 1 << (frame & 31);
        s_lc.distinct++;
    }

    aspect = (float)s_lc.aspect1000 / 1000.0f;
    if (sw / sh > aspect) {
        dw = sw;
        dh = sw / aspect;
    } else {
        dh = sh;
        dw = sh * aspect;
    }

    s_lc.lastZoom = zoom;
    dw *= zoom;
    dh *= zoom;
    t1 = Sys_Milliseconds();
    re.SetColor(NULL);
    re.DrawStretchRaw((int)((sw - dw) * 0.5f), (int)((sh - dh) * 0.5f), (int)dw, (int)dh, (int)s_lc.w, (int)s_lc.h, 0, s_lc.rgba);

    // fade in from the first drawn frame, fade out under UI_EndLoad's ramp
    fadeMs = CL_LoadCine_FadeMs();
    a      = 1.0f;
    if (fadeMs > 0 && t < fadeMs) {
        a = (float)t / (float)fadeMs;
    }
    a *= 1.0f - s_lc.fadeOut;
    if (a < 0.999f) {
        c[0] = c[1] = c[2] = 0.0f;
        c[3]               = 1.0f - a;
        re.SetColor(c);
        re.DrawBox(0, 0, sw, sh);
        re.SetColor(NULL);
    }
    dm = Sys_Milliseconds() - t1;
    s_lc.drawMsTotal += dm;
    if (dm > s_lc.drawMsMax) {
        s_lc.drawMsMax = dm;
    }

    s_lc.draws++;
    if (s_lc.lastDrawMs) {
        int gap = now - s_lc.lastDrawMs;

        if (gap > s_lc.gapMax) {
            s_lc.gapMax = gap;
        }
        if (gap > 50) {
            s_lc.gaps50++;
        }
        if (gap > 100) {
            s_lc.gaps100++;
        }
        if (gap > 200) {
            s_lc.gaps200++;
        }
    }
    s_lc.lastDrawMs = now;
}
