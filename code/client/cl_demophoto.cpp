/*
===========================================================================
HZM coop [v1.10.59] demo editor #4: photo mode - a supersampled still of the demo's current frame.

F (demo playback only) takes a photo: the picture as it is now (free camera, zoom, tilt, filter, depth of
field, clean shot), demo_photoScale times the screen's size each way - 2 on a 1080p screen is 3840 x 2160,
4 is 7680 x 4320. The frame is rendered as scale x scale tiles, each one a window-sized piece of a single
larger picture (the renderer shifts its projection: r_photoTiles / r_photoTileX / r_photoTileY), read back
and stitched. Nothing 2D is drawn while it runs (HUD, timeline, toasts, captions, the corner view), motion
blur is held off (a still has none), and the letterbox (L) is put on the finished picture as bars of the
same shape. The demo pauses for it and plays on afterwards if it was playing.

Saved as photos/<demo>_<time>[_n].png in the game's home folder; demo_photoFormat jpg also makes a .jpg
with ffmpeg when ffmpeg is on this PC (the PNG is kept if it is not).

Cvars: demo_photoScale 1-6 (archived, 2), demo_photoFormat png/jpg (archived, png).
Commands: demo_photo (take one), the menu's Picture section has both lines.
===========================================================================
*/

#include "client.h"
#include "cl_demomenu.h"
#include "zlib.h"
#include <stdlib.h>

#define PH_MAX_SIDE 16384 // the stitched picture's longest side

static cvar_t *demo_photoScale, *demo_photoFormat, *demo_photoOn, *demo_photoLast;
static cvar_t *r_photoTiles, *r_photoTileX, *r_photoTileY;

static struct {
    int      state; // 0 idle, 1 tiles, 2 write
    int      n, tile, wait, frames;
    int      w, h;
    byte    *big;   // n*w x n*h, RGB, top-down
    byte    *cbuf, *ebuf;
    qboolean wasPaused;
    qboolean wantTile; // a capture is queued for this tile
} ph;

qboolean CL_DemoPhoto_Active(void)
{
    return ph.state != 0 ? qtrue : qfalse;
}

static void PH_SetTile(int t)
{
    Cvar_Set("r_photoTiles", va("%d", ph.n));
    Cvar_Set("r_photoTileX", va("%d", t % ph.n));
    Cvar_Set("r_photoTileY", va("%d", t / ph.n));
}

static void PH_Free(void)
{
    if (ph.big) {
        free(ph.big);
    }
    if (ph.cbuf) {
        free(ph.cbuf);
    }
    if (ph.ebuf) {
        free(ph.ebuf);
    }
    ph.big = ph.cbuf = ph.ebuf = NULL;
}

static void PH_End(void)
{
    PH_Free();
    ph.state = 0;
    Cvar_Set("r_photoTiles", "0");
    Cvar_Set("r_photoTileX", "0");
    Cvar_Set("r_photoTileY", "0");
    Cvar_Set("demo_photoOn", "0");
    CL_DemoEd_SetPaused(ph.wasPaused);
}

void CL_DemoPhoto_Take(void)
{
    int    n, maxN;
    size_t bigSize;

    if (ph.state || !clc.demoplaying || clc.state != CA_ACTIVE || CL_VideoRecording()) {
        return;
    }
    n    = demo_photoScale->integer < 1 ? 1 : (demo_photoScale->integer > 6 ? 6 : demo_photoScale->integer);
    ph.w = cls.glconfig.vidWidth;
    ph.h = cls.glconfig.vidHeight;
    maxN = PH_MAX_SIDE / (ph.w > ph.h ? ph.w : ph.h);
    if (maxN < 1) {
        maxN = 1;
    }
    if (n > maxN) {
        n = maxN;
    }
    ph.n    = n;
    bigSize = (size_t)ph.w * n * ph.h * n * 3;
    ph.big  = (byte *)malloc((int)bigSize);
    ph.cbuf = (byte *)malloc(ph.w * ph.h * 4 + 32);
    ph.ebuf = (byte *)malloc(ph.w * ph.h * 4 + 32);
    if (!ph.big || !ph.cbuf || !ph.ebuf) {
        PH_Free();
        Com_Printf("Photo: not enough memory for %d x %d\n", ph.w * n, ph.h * n);
        return;
    }
    ph.wasPaused = CL_DemoEd_Paused();
    CL_DemoMenu_Close(); // the menu's own click took it: the photo is of the picture
    CL_DemoEd_SetPaused(qtrue);
    Cvar_Set("demo_photoOn", "1");
    ph.state    = 1;
    ph.tile     = 0;
    ph.wait     = 4; // let the 2D go and the tile's projection reach a drawn frame
    ph.frames   = 0;
    ph.wantTile = qfalse;
    PH_SetTile(0);
    Com_Printf("Photo: %d x %d (%d x %d tiles)...\n", ph.w * n, ph.h * n, n, n);
}

// cl_avi.cpp CL_WriteAVIVideoFrame: a read-back frame is ours while a photo is being taken (BGR, bottom-up,
// lines padded to 4 bytes)
qboolean CL_DemoPhoto_TakeFrame(const byte *buf, int size)
{
    int line = ph.w * 3, pad = (line + 3) & ~3, tx, ty, r;

    if (ph.state != 1 || !ph.wantTile) {
        return qfalse;
    }
    ph.wantTile = qfalse;
    if (size < pad * ph.h) {
        Com_Printf("Photo: short frame (%d bytes)\n", size);
        return qtrue;
    }
    tx = ph.tile % ph.n;
    ty = ph.tile / ph.n;
    for (r = 0; r < ph.h; r++) {
        const byte *src = buf + (size_t)(ph.h - 1 - r) * pad;
        byte       *dst = ph.big + ((size_t)(ty * ph.h + r) * ph.w * ph.n + (size_t)tx * ph.w) * 3;
        int         x;
        for (x = 0; x < ph.w; x++) {
            dst[0] = src[2];
            dst[1] = src[1];
            dst[2] = src[0];
            dst += 3;
            src += 3;
        }
    }
    ph.tile++;
    if (ph.tile < ph.n * ph.n) {
        PH_SetTile(ph.tile);
        ph.wait = 3;
    } else {
        ph.state = 2;
    }
    return qtrue;
}

/*
==================
the file
==================
*/
static void PH_PutU32(byte *p, unsigned v)
{
    p[0] = (byte)(v >> 24);
    p[1] = (byte)(v >> 16);
    p[2] = (byte)(v >> 8);
    p[3] = (byte)v;
}

static void PH_Chunk(fileHandle_t f, const char *type, const byte *data, unsigned len)
{
    byte     hdr[8], crc[4];
    unsigned c;
    PH_PutU32(hdr, len);
    memcpy(hdr + 4, type, 4);
    c = crc32(0, hdr + 4, 4);
    if (len) {
        c = crc32(c, data, len);
    }
    PH_PutU32(crc, c);
    FS_Write(hdr, 8, f);
    if (len) {
        FS_Write(data, len, f);
    }
    FS_Write(crc, 4, f);
}

static qboolean PH_WritePNG(const char *q, const byte *rgb, int W, int H)
{
    static const byte sig[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    byte              ihdr[13];
    size_t            rawLen = (size_t)(W * 3 + 1) * H;
    uLongf            zLen;
    byte             *raw, *z;
    fileHandle_t      f;
    int               y;

    raw  = (byte *)malloc((int)rawLen);
    zLen = compressBound((uLong)rawLen);
    z    = (byte *)malloc((int)zLen);
    if (!raw || !z) {
        return qfalse;
    }
    for (y = 0; y < H; y++) {
        raw[(size_t)y * (W * 3 + 1)] = 0; // no filter
        memcpy(raw + (size_t)y * (W * 3 + 1) + 1, rgb + (size_t)y * W * 3, (size_t)W * 3);
    }
    if (compress2(z, &zLen, raw, (uLong)rawLen, 6) != Z_OK) {
        free(raw);
        free(z);
        return qfalse;
    }
    free(raw);
    f = FS_FOpenFileWrite(q);
    if (!f) {
        free(z);
        return qfalse;
    }
    PH_PutU32(ihdr, W);
    PH_PutU32(ihdr + 4, H);
    ihdr[8]  = 8; // bit depth
    ihdr[9]  = 2; // RGB
    ihdr[10] = ihdr[11] = ihdr[12] = 0;
    FS_Write(sig, 8, f);
    PH_Chunk(f, "IHDR", ihdr, 13);
    PH_Chunk(f, "IDAT", z, (unsigned)zLen);
    PH_Chunk(f, "IEND", NULL, 0);
    FS_FCloseFile(f);
    free(z);
    return qtrue;
}

// the L letterbox as black bars on the finished picture (CG_DemoEdLetterbox's shape)
static void PH_Letterbox(byte *rgb, int W, int H)
{
    float v = Cvar_VariableValue("demo_letterbox"), a;
    int   bar;
    if (v <= 0) {
        return;
    }
    a   = v < 1.2f ? 2.39f : v;
    bar = (int)((H - W / a) * 0.5f + 0.5f);
    if (bar < 1) {
        return;
    }
    memset(rgb, 0, (size_t)bar * W * 3);
    memset(rgb + (size_t)(H - bar) * W * 3, 0, (size_t)bar * W * 3);
}

static void PH_Write(void)
{
    char        base[MAX_QPATH], q[MAX_QPATH], stem[MAX_QPATH];
    const char *dn = clc.demoName;
    int         W = ph.w * ph.n, H = ph.h * ph.n, i, ms = CL_DemoEd_DisplayMs();
    const char *slash = strrchr(dn, '/');

    Q_strncpyz(base, slash ? slash + 1 : dn, sizeof(base));
    COM_StripExtension(base, base, sizeof(base));
    for (i = 0; i < 1000; i++) {
        Com_sprintf(stem, sizeof(stem), "photos/%s_%02d-%02d%s", base[0] ? base : "demo", ms / 60000, (ms / 1000) % 60,
                    i ? va("_%d", i + 1) : "");
        Com_sprintf(q, sizeof(q), "%s.png", stem);
        if (!FS_FileExists(q) && !FS_FileExists(va("%s.jpg", stem))) {
            break;
        }
    }
    PH_Letterbox(ph.big, W, H);
    if (!PH_WritePNG(q, ph.big, W, H)) {
        Com_Printf(S_COLOR_YELLOW "Photo: could not write %s\n", q);
        CL_DemoEd_Toast("PHOTO failed (see the console)");
        return;
    }
    Cvar_Set("demo_photoLast", q);
    Com_Printf("^~^~^ DEMOPHOTO saved %s %dx%d\n", q, W, H);
    CL_DemoEd_Toast(va("PHOTO   %s   %d x %d", q, W, H));
    if (!Q_stricmp(demo_photoFormat->string, "jpg") || !Q_stricmp(demo_photoFormat->string, "jpeg")) {
        char jq[MAX_QPATH];
        Com_sprintf(jq, sizeof(jq), "%s.jpg", stem);
        CL_AviMp4_QueueJob(MP4K_JPG, q, jq, qfalse); // a JPG as well: the PNG stays
    }
}

// per frame (CL_DemoEd_SetTime, before the frame is drawn)
void CL_DemoPhoto_Frame(void)
{
    if (!ph.state) {
        return;
    }
    if (!clc.demoplaying || clc.state != CA_ACTIVE || ph.w != cls.glconfig.vidWidth || ph.h != cls.glconfig.vidHeight
        || ++ph.frames > 60 + ph.n * ph.n * 12) {
        Com_Printf(S_COLOR_YELLOW "Photo: stopped (the demo or the screen changed)\n");
        PH_End();
        return;
    }
    if (ph.state == 2) {
        PH_Write();
        PH_End();
        return;
    }
    if (ph.wantTile) {
        return; // the read-back is on its way
    }
    if (ph.wait > 0) {
        ph.wait--;
        return;
    }
    ph.wantTile = qtrue;
    re.TakeVideoFrame(ph.w, ph.h, ph.cbuf, ph.ebuf, qfalse); // the last drawn frame (this tile)
}

static void PH_Photo_f(void)
{
    if (!clc.demoplaying || clc.state != CA_ACTIVE) {
        Com_Printf("demo_photo: play a demo first\n");
        return;
    }
    CL_DemoPhoto_Take();
}

static void PH_Format_f(void)
{
    qboolean jpg = (!Q_stricmp(demo_photoFormat->string, "jpg") || !Q_stricmp(demo_photoFormat->string, "jpeg")) ? qtrue : qfalse;
    Cvar_Set("demo_photoFormat", Cmd_Argc() > 1 ? Cmd_Argv(1) : (jpg ? "png" : "jpg"));
    CL_DemoEd_Toast(va("PHOTO FORMAT   %s", demo_photoFormat->string));
}

void CL_DemoPhoto_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Picture", "Photo (high-res still)", "F", DMK_ACTION, "demo_photoLast", "demo_photo", 0, 0, 0, NULL},
        {"Picture", "Photo size (x screen)", "", DMK_VALUE, "demo_photoScale", "", 1, 6, 1, "%.0fx"},
        {"Picture", "Photo as JPG too (ffmpeg)", "", DMK_TOGGLE, "demo_photoJpgOn", "demo_photo_format", 0, 0, 0, NULL},
    };
    int i;
    demo_photoScale  = Cvar_Get("demo_photoScale", "2", CVAR_ARCHIVE);
    demo_photoFormat = Cvar_Get("demo_photoFormat", "png", CVAR_ARCHIVE);
    demo_photoOn     = Cvar_Get("demo_photoOn", "0", CVAR_ROM);
    demo_photoLast   = Cvar_Get("demo_photoLast", "", CVAR_ROM);
    Cvar_Get("demo_photoJpgOn", "0", CVAR_ROM);
    r_photoTiles = Cvar_Get("r_photoTiles", "0", CVAR_ROM);
    r_photoTileX = Cvar_Get("r_photoTileX", "0", CVAR_ROM);
    r_photoTileY = Cvar_Get("r_photoTileY", "0", CVAR_ROM);
    Cmd_AddCommand("demo_photo", PH_Photo_f);
    Cmd_AddCommand("demo_photo_format", PH_Format_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

// the menu's JPG line: a toggle over demo_photoFormat
void CL_DemoPhoto_MenuFrame(void)
{
    const char *want = (!Q_stricmp(demo_photoFormat->string, "jpg") || !Q_stricmp(demo_photoFormat->string, "jpeg")) ? "1" : "0";
    if (strcmp(Cvar_VariableString("demo_photoJpgOn"), want)) {
        Cvar_Set("demo_photoJpgOn", want);
    }
}
