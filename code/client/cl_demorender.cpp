/*
===========================================================================
HZM coop [v1.10.59] demo editor #6: render presets + GIF export.

One click picks how the next render (F10, the Film Room, a range render, the highlight reel) comes out:

  0 Custom             the render settings as they are (cl_aviFrameRate, the screen's size)
  1 YouTube 1080p60    60 fps, 1920 x 1080
  2 4K 30              30 fps, 3840 x 2160
  3 Vertical short     30 fps, 1080 x 1920 (the middle of the picture, 9:16)
  4 GIF                15 fps, 480 wide, a looping GIF

The preset sets cl_aviFrameRate when it is picked. When the size it needs is bigger than the screen (4K, or
a vertical short's 1920 lines, on a 1080p screen) every video frame is rendered as tiles, the way photo
mode does it (demo time held while the tiles of one frame are drawn), stitched, and written to the AVI as
one big frame (JPEG, through the renderer's encoder). Captions and the letterbox are put on the stitched
frame; the HUD, the timeline and the corner view stay out; motion blur sub-frames are off while tiling.
The finished AVI then goes to ffmpeg (when it is on this PC): scaled to the preset's size, cropped for the
vertical short, or turned into a GIF with a two-pass palette (G: GIF of the clip range in one go).

Cvars: demo_renderPreset 0-4 (archived), demo_renderPresetName (ROM, for the menu).
Commands: demo_preset <0-4|next>, demo_gif (a GIF of the clip in / out range, or the whole demo).
===========================================================================
*/

#include "client.h"
#include "cl_demomenu.h"
#include <stdlib.h>

static cvar_t *demo_renderPreset;

typedef struct {
    const char *name;
    int         fps;
    int         w, h;      // output (0 = as rendered)
    int         needH;     // lines the render needs before ffmpeg (0 = the screen's)
    const char *vf;        // ffmpeg -vf for the MP4 ("" = the default even-size scale)
    qboolean    gif;
} drPreset_t;

static const drPreset_t s_presets[] = {
    {"Custom", 0, 0, 0, 0, "", qfalse},
    {"YouTube 1080p60", 60, 1920, 1080, 1080,
     "scale=1920:1080:flags=lanczos:force_original_aspect_ratio=decrease,pad=1920:1080:(ow-iw)/2:(oh-ih)/2", qfalse},
    {"4K 30", 30, 3840, 2160, 2160,
     "scale=3840:2160:flags=lanczos:force_original_aspect_ratio=decrease,pad=3840:2160:(ow-iw)/2:(oh-ih)/2", qfalse},
    {"Vertical short 1080x1920", 30, 1080, 1920, 1920, "crop=trunc(ih*9/16/2)*2:ih,scale=1080:1920:flags=lanczos", qfalse},
    {"GIF 15 fps", 15, 480, 0, 0, "", qtrue},
};
#define DR_NUM_PRESETS ((int)(sizeof(s_presets) / sizeof(s_presets[0])))

static struct {
    qboolean on;       // this render is tiled
    int      n;        // tiles per side
    int      vw, vh;   // the screen
    int      sub;      // the tile drawn last frame (-1 = none yet)
    int      cap;      // the tile whose read-back is queued (-1 none)
    int      got;      // tiles of this frame stitched so far
    byte    *big;      // RGB, bottom-up, n*vw x n*vh
    byte    *tc, *te;  // a tile's read-back buffers
    qboolean userPaused;
    int      phase;      // 0: the tile's first frame, 1: its second (the read-back follows)
    qboolean wantPaused; // [v1.10.59 stats] the editor's pause for the frame (a range end or the card holds it)
} dr = {qfalse, 1, 0, 0, -1, -1};

static int DR_Preset(void)
{
    int p = demo_renderPreset ? demo_renderPreset->integer : 0;
    return (p < 0 || p >= DR_NUM_PRESETS) ? 0 : p;
}

static void DR_Publish(void)
{
    const char *n = va("%d  %s", DR_Preset(), s_presets[DR_Preset()].name);
    if (strcmp(Cvar_VariableString("demo_renderPresetName"), n)) {
        Cvar_Set("demo_renderPresetName", n);
    }
}

static void DR_SetPreset(int p)
{
    p = ((p % DR_NUM_PRESETS) + DR_NUM_PRESETS) % DR_NUM_PRESETS;
    Cvar_Set("demo_renderPreset", va("%d", p));
    if (s_presets[p].fps) {
        Cvar_Set("cl_aviFrameRate", va("%d", s_presets[p].fps));
    }
    DR_Publish();
    CL_DemoEd_Toast(va("RENDER PRESET   %s", s_presets[p].name));
    Com_Printf("^~^~^ DEMORENDER preset %d %s (cl_aviFrameRate %s)\n", p, s_presets[p].name,
               Cvar_VariableString("cl_aviFrameRate"));
}

qboolean CL_DemoRender_Tiling(void)
{
    return dr.on;
}

// the tile being drawn this frame (for the 2D that has to land on the big frame: the captions)
qboolean CL_DemoRender_TileOrigin(float *ox, float *oy, float *bigW, float *bigH)
{
    int t;
    if (!dr.on || dr.sub < 0) {
        return qfalse;
    }
    t     = dr.sub;
    *ox   = -(float)((t % dr.n) * dr.vw);
    *oy   = -(float)((t / dr.n) * dr.vh);
    *bigW = (float)(dr.vw * dr.n);
    *bigH = (float)(dr.vh * dr.n);
    return qtrue;
}

static void DR_SetTile(int t)
{
    Cvar_Set("r_photoTiles", va("%d", dr.n));
    Cvar_Set("r_photoTileX", va("%d", t % dr.n));
    Cvar_Set("r_photoTileY", va("%d", t / dr.n));
}

static void DR_Free(void)
{
    free(dr.big);
    free(dr.tc);
    free(dr.te);
    dr.big = dr.tc = dr.te = NULL;
}

// cl_avi.cpp CL_OpenAVIForWriting: the video's size (a tiled render's frame is n x the screen)
void CL_DemoRender_Open(int *w, int *h)
{
    int need, n;
    dr.on = qfalse;
    Cvar_Set("demo_toast", ""); // a toast shown just before the render never lands in it
    if (!clc.demoplaying || !demo_renderPreset) {
        return;
    }
    need = s_presets[DR_Preset()].needH;
    if (need <= *h) {
        return;
    }
    n = (need + *h - 1) / *h;
    if (n > 4) {
        n = 4;
    }
    dr.vw  = *w;
    dr.vh  = *h;
    dr.n   = n;
    dr.big = (byte *)malloc((size_t)dr.vw * n * dr.vh * n * 3);
    dr.tc  = (byte *)malloc((size_t)dr.vw * dr.vh * 4 + 32);
    dr.te  = (byte *)malloc((size_t)dr.vw * dr.vh * 4 + 32);
    if (!dr.big || !dr.tc || !dr.te) {
        DR_Free();
        Com_Printf(S_COLOR_YELLOW "Render preset: not enough memory to tile - rendering at the screen's size\n");
        return;
    }
    dr.on         = qtrue;
    dr.sub        = -1;
    dr.phase      = 0;
    dr.cap        = -1;
    dr.got        = 0;
    dr.userPaused = CL_DemoEd_Paused();
    dr.wantPaused = dr.userPaused;
    *w            = dr.vw * n;
    *h            = dr.vh * n;
    Cvar_Set("demo_photoOn", "1"); // cgame: the HUD-less branch draws none of its own 2D (as for a photo)
    Com_Printf("^~^~^ DEMORENDER tiled %dx%d (%d x %d tiles per frame)\n", *w, *h, n, n);
}

void CL_DemoRender_Close(void)
{
    if (!dr.on) {
        return;
    }
    dr.on = qfalse;
    DR_Free();
    Cvar_Set("r_photoTiles", "0");
    Cvar_Set("r_photoTileX", "0");
    Cvar_Set("r_photoTileY", "0");
    Cvar_Set("demo_photoOn", "0");
    CL_DemoEd_SetPaused(dr.userPaused);
}

/*
CL_DemoRender_AviStep - cl_main.cpp's fixed-fps render step, once per client frame while tiling: read back
the tile drawn last frame, choose the next one, and move the demo on only when a new video frame starts.
*/
qboolean CL_DemoRender_AviStep(int *msec)
{
    int next, nn;
    if (!dr.on) {
        return qfalse;
    }
    nn = dr.n * dr.n;
    // every tile is drawn on two frames and read back on the third (bug-10376): the read-back runs before
    // the frame draws, and returns the frame before (or the one before that) - both are this tile
    if (dr.sub >= 0 && dr.phase == 0) {
        dr.phase = 1;
        if (dr.sub == 0) {
            dr.wantPaused = CL_DemoEd_Paused(); // what the editor wanted for this video frame
        }
        CL_DemoEd_SetPaused(qtrue); // the same moment again
        *msec = 1;
        return qtrue;
    }
    if (dr.sub >= 0) {
        dr.cap = dr.sub;
        re.TakeVideoFrame(dr.vw, dr.vh, dr.tc, dr.te, qfalse); // tile dr.sub
    }
    next     = dr.sub < 0 ? 0 : (dr.sub + 1) % nn;
    dr.phase = 0;
    DR_SetTile(next);
    if (next == 0) {
        // a new video frame: the demo moves on one frame's time (unless a range end or the stats card holds it)
        CL_DemoEd_SetPaused(CL_DemoStats_Holding() ? qtrue : dr.wantPaused);
        *msec = (int)ceil((1000.0f / cl_aviFrameRate->value) * com_timescale->value);
    } else {
        CL_DemoEd_SetPaused(qtrue); // the other tiles of the same moment
        *msec = 1;
    }
    if (*msec < 1) {
        *msec = 1;
    }
    dr.sub = next;
    return qtrue;
}

// the letterbox (L) on the stitched frame, as photo mode does (bottom-up rows: the same bars either way)
static void DR_Letterbox(byte *rgb, int W, int H)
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

// cl_avi.cpp CL_WriteAVIVideoFrame: a tile's read-back (BGR, bottom-up, 4-byte lines)
qboolean CL_DemoRender_TileFrame(const byte *buf, int size)
{
    int line = dr.vw * 3, pad = (line + 3) & ~3, tx, ty, r, W;
    if (!dr.on || dr.cap < 0) {
        return qfalse;
    }
    tx     = dr.cap % dr.n;
    ty     = dr.cap / dr.n;
    dr.cap = -1;
    W      = dr.vw * dr.n;
    if (size >= pad * dr.vh) {
        for (r = 0; r < dr.vh; r++) { // tile row ty counts from the top; the big frame is bottom-up too
            const byte *src = buf + (size_t)r * pad;
            byte       *dst = dr.big + ((size_t)((dr.n - 1 - ty) * dr.vh + r) * W + (size_t)tx * dr.vw) * 3;
            int         x;
            for (x = 0; x < dr.vw; x++) {
                dst[0] = src[2];
                dst[1] = src[1];
                dst[2] = src[0];
                dst += 3;
                src += 3;
            }
        }
    }
    if (tx == dr.n - 1 && ty == dr.n - 1) {
        DR_Letterbox(dr.big, W, dr.vh * dr.n);
        CL_AviWriteBigFrame(dr.big, W, dr.vh * dr.n); // one whole video frame
    }
    return qtrue;
}

// the MP4 step's -vf for this render (cl_avi_mp4.cpp), and whether it becomes a GIF instead
const char *CL_DemoRender_Vf(void)
{
    return s_presets[DR_Preset()].vf;
}

qboolean CL_DemoRender_Gif(char *extra, int size)
{
    if (!s_presets[DR_Preset()].gif) {
        return qfalse;
    }
    Com_sprintf(extra, size, "%d %d", s_presets[DR_Preset()].fps, s_presets[DR_Preset()].w);
    return qtrue;
}

static void DR_Preset_f(void)
{
    const char *a = Cmd_Argv(1);
    if (!a[0]) {
        int i;
        for (i = 0; i < DR_NUM_PRESETS; i++) {
            Com_Printf("%s%d  %s\n", i == DR_Preset() ? "> " : "  ", i, s_presets[i].name);
        }
        return;
    }
    DR_SetPreset(!Q_stricmp(a, "next") ? DR_Preset() + 1 : atoi(a));
}

// demo_gif: a GIF of the clip range (or the whole demo): GIF preset + range render, then F10's recipe
static void DR_Gif_f(void)
{
    if (!clc.demoplaying || clc.state != CA_ACTIVE) {
        Com_Printf("demo_gif: play a demo first\n");
        return;
    }
    if (CL_VideoRecording()) {
        return;
    }
    DR_SetPreset(4);
    Cbuf_ExecuteText(EXEC_APPEND, "demo_render_go\n");
}

/*
HZM coop [v1.10.62] music bed: a game music track under every F10 render. 0 steps through none and each track in
sound/music (Shift+0 back). The MP4 encode mixes it in under the game sound at demo_musicVolume and ducks it when
the game gets loud - speech, a big explosion - so those come through (cl_avi_mp4.cpp). A render without game sound
gets the music alone. Montages keep their own music (M in the montage editor).
*/
static cvar_t *demo_musicBed, *demo_musicVolume;

static void DR_MusicPublish(void)
{
    char n[MAX_QPATH];
    if (demo_musicBed->string[0]) {
        COM_StripExtension(COM_SkipPath(demo_musicBed->string), n, sizeof(n));
    } else {
        Q_strncpyz(n, "none", sizeof(n));
    }
    Cvar_Set("demo_musicBedName", n);
}

static void DR_MusicStep(int dir)
{
    char **list;
    int    n, i, at = -1;
    list = FS_ListFiles("sound/music", "mp3", qfalse, &n);
    for (i = 0; i < n; i++) {
        if (!Q_stricmp(va("sound/music/%s", list[i]), demo_musicBed->string)) {
            at = i;
        }
    }
    at += dir;
    if (at < -1) {
        at = n - 1;
    }
    if (at < 0 || at >= n) {
        Cvar_Set("demo_musicBed", "");
    } else {
        Cvar_Set("demo_musicBed", va("sound/music/%s", list[at]));
    }
    FS_FreeFileList(list);
    DR_MusicPublish();
    CL_DemoEd_Toast(va("MUSIC BED   %s   (under the next render; 0 / Shift+0 change it)", Cvar_VariableString("demo_musicBedName")));
    Com_Printf("^~^~^ DEMOMUSIC %s\n", demo_musicBed->string[0] ? demo_musicBed->string : "none");
}

static void DR_Music_f(void)
{
    const char *a = Cmd_Argv(1);
    if (!a[0] || !Q_stricmp(a, "next")) {
        DR_MusicStep(1);
    } else if (!Q_stricmp(a, "prev")) {
        DR_MusicStep(-1);
    } else if (!Q_stricmp(a, "none") || !Q_stricmp(a, "off")) {
        Cvar_Set("demo_musicBed", "");
        DR_MusicPublish();
    } else {
        Cvar_Set("demo_musicBed", a);
        DR_MusicPublish();
    }
}

void CL_DemoRender_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Render", "Render preset", "R", DMK_ACTION, "demo_renderPresetName", "demo_preset next", 0, 0, 0, NULL},
        {"Render", "GIF of the clip range", "Shift+R", DMK_ACTION, NULL, "demo_gif", 0, 0, 0, NULL},
        {"Render", "Music bed (under renders)", "0", DMK_ACTION, "demo_musicBedName", "demo_music next", 0, 0, 0, NULL},
        {"Render", "Music volume", "", DMK_VALUE, "demo_musicVolume", NULL, 0.05f, 1.0f, 0.05f, "%.2f"},
    };
    int i;
    demo_musicBed    = Cvar_Get("demo_musicBed", "", CVAR_ARCHIVE);
    demo_musicVolume = Cvar_Get("demo_musicVolume", "0.35", CVAR_ARCHIVE);
    Cvar_Get("demo_musicBedName", "none", CVAR_ROM);
    Cmd_AddCommand("demo_music", DR_Music_f);
    DR_MusicPublish();
    demo_renderPreset = Cvar_Get("demo_renderPreset", "0", CVAR_ARCHIVE);
    Cvar_Get("demo_renderPresetName", "", CVAR_ROM);
    Cmd_AddCommand("demo_preset", DR_Preset_f);
    Cmd_AddCommand("demo_gif", DR_Gif_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
    DR_Publish();
}

// demo keys: R = next preset, Shift+R = GIF of the range (cl_demoedit.cpp CL_DemoEd_KeyEvent)
qboolean CL_DemoRender_Key(int key, qboolean down, qboolean shift)
{
    if (key == '0') { // [v1.10.62] the music bed
        if (down) {
            DR_MusicStep(shift ? -1 : 1);
        }
        return qtrue;
    }
    if (key != 'r' && key != 'R') {
        return qfalse;
    }
    if (down) {
        if (shift) {
            DR_Gif_f();
        } else {
            DR_SetPreset(DR_Preset() + 1);
        }
    }
    return qtrue;
}
