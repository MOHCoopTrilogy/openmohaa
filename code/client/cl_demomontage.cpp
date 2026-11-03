/*
===========================================================================
HZM coop [v1.10.59] demo editor #2: the montage editor.

C (demo playback) opens the montage panel: on the left every saved clip (demos/, as \ saves them), on the
right the montage - the clips in order, each with the transition into the next one. While it is open it takes
the keys:

  Up / Down        move in a list              Left / Right   the other list
  Enter            clips: add it to the end    montage: its transition (cut / fade to black / crossfade)
  Del, Backspace   take it out of the montage  PgUp / PgDn    move it earlier / later
  M                the music (none, then each of the game's own tracks, sound/music)
  S / L            save / load the montage (demos/montages/<name>.mtg; L steps through the saved ones)
  R                render the montage          C or Esc       close

R renders each clip in turn the way F10 renders a demo (its captions, the stats card, the render preset's
frame rate and size, render sound), then ffmpeg (when it is on this PC) joins them into one MP4 in videos/:
cuts, half-second fades through black or half-second crossfades (picture and sound), the music mixed under
the game sound and trimmed to the video, the preset's scale / crop last. The clips' own AVIs are removed once
the MP4 is written. The GIF preset is not used for montages.

Commands: demo_montage open | add <clip> | remove <n> | move <n> <-1|1> | trans <n> <cut|fade|cross> |
music next|none|<path> | save [name] | load [name] | render | list | clear.
===========================================================================
*/

#include "client.h"
#include "cl_demomenu.h"
#include <stdio.h>

int CL_FontStringWidth(fontheader_t *pFont, const char *pszString, int iMaxLen); // cl_ui.cpp

#define MT_MAX      24
#define MT_LIB_MAX  256
#define MT_TRANS_S  0.5f

enum { MTT_CUT, MTT_FADE, MTT_CROSS };
static const char *s_transName[] = {"cut", "fade", "crossfade"};

typedef struct {
    char name[MAX_QPATH]; // the clip's demo name (demos/<name>.dm_N, no extension)
    int  trans;           // into the next clip
} mtItem_t;

static struct {
    mtItem_t item[MT_MAX];
    int      n;
    char     music[MAX_QPATH]; // sound/music/... or ""
    char     name[MAX_QPATH];  // the montage file's name
    // the panel
    qboolean open;
    int      col, selLib, selSeq;
    char     lib[MT_LIB_MAX][MAX_QPATH];
    int      numLib;
    int      loadIdx;
    // the render
    int      state; // 0 idle, 1 playing clip `cur` with video, 2 waiting for the next, 3 encoding
    int      cur, startedAt;
    qboolean sawVideo;
    char     avi[MT_MAX][MAX_QPATH];
    float    dur[MT_MAX];
    qboolean audio[MT_MAX];
    int      fps;
    char     oldMp4[16], oldPaused[16];
} mt;

static void MT_Toast(const char *fmt, ...)
{
    va_list ap;
    char    msg[160];
    va_start(ap, fmt);
    Q_vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    CL_DemoEd_Toast(msg);
    Com_Printf("Montage: %s\n", msg);
}

static void MT_Publish(void)
{
    const char *m = mt.music[0] ? COM_SkipPath(mt.music) : "none";
    Cvar_Set("demo_montageInfo", va("%d clip%s, music %s", mt.n, mt.n == 1 ? "" : "s", m));
}

static void MT_ScanLib(void)
{
    char  **list;
    int     n, i;
    char    ext[16];
    Com_sprintf(ext, sizeof(ext), "dm_%d", com_protocol->integer);
    list      = FS_ListFiles("demos", ext, qfalse, &n);
    mt.numLib = 0;
    for (i = 0; i < n && mt.numLib < MT_LIB_MAX; i++) {
        char b[MAX_QPATH];
        COM_StripExtension(list[i], b, sizeof(b));
        Q_strncpyz(mt.lib[mt.numLib++], b, sizeof(mt.lib[0]));
    }
    FS_FreeFileList(list);
    if (mt.selLib >= mt.numLib) {
        mt.selLib = mt.numLib ? mt.numLib - 1 : 0;
    }
}

static void MT_Add(const char *clip)
{
    if (mt.n >= MT_MAX) {
        MT_Toast("the montage is full (%d clips)", MT_MAX);
        return;
    }
    Q_strncpyz(mt.item[mt.n].name, clip, sizeof(mt.item[0].name));
    mt.item[mt.n].trans = mt.n ? mt.item[mt.n - 1].trans : MTT_FADE;
    mt.n++;
    MT_Publish();
    Com_Printf("^~^~^ DEMOMONTAGE add %s (%d)\n", clip, mt.n);
}

static void MT_Remove(int i)
{
    if (i < 0 || i >= mt.n) {
        return;
    }
    memmove(&mt.item[i], &mt.item[i + 1], (mt.n - i - 1) * sizeof(mt.item[0]));
    mt.n--;
    if (mt.selSeq >= mt.n) {
        mt.selSeq = mt.n ? mt.n - 1 : 0;
    }
    MT_Publish();
}

static void MT_Move(int i, int dir)
{
    int j = i + dir;
    if (i < 0 || i >= mt.n || j < 0 || j >= mt.n) {
        return;
    }
    {
        mtItem_t t = mt.item[i];
        mt.item[i] = mt.item[j];
        mt.item[j] = t;
    }
    mt.selSeq = j;
}

static void MT_MusicNext(void)
{
    char **list;
    int    n, i, at = -1;
    list = FS_ListFiles("sound/music", "mp3", qfalse, &n);
    for (i = 0; i < n; i++) {
        if (!Q_stricmp(va("sound/music/%s", list[i]), mt.music)) {
            at = i;
        }
    }
    if (at + 1 >= n) {
        mt.music[0] = 0;
    } else {
        Com_sprintf(mt.music, sizeof(mt.music), "sound/music/%s", list[at + 1]);
    }
    FS_FreeFileList(list);
    MT_Publish();
    MT_Toast("MONTAGE MUSIC   %s", mt.music[0] ? COM_SkipPath(mt.music) : "none");
}

static void MT_Save(const char *name)
{
    fileHandle_t f;
    int          i;
    if (name && name[0]) {
        Q_strncpyz(mt.name, name, sizeof(mt.name));
    }
    if (!mt.name[0]) {
        for (i = 1; i < 1000; i++) {
            Com_sprintf(mt.name, sizeof(mt.name), "montage%d", i);
            if (!FS_FileExists(va("demos/montages/%s.mtg", mt.name))) {
                break;
            }
        }
    }
    f = FS_FOpenFileWrite(va("demos/montages/%s.mtg", mt.name));
    if (!f) {
        MT_Toast("could not save %s", mt.name);
        return;
    }
    FS_Printf(f, "// HZM coop demo montage: music <path>, then clip <demo> <transition into the next>\n");
    FS_Printf(f, "music %s\n", mt.music[0] ? mt.music : "-");
    for (i = 0; i < mt.n; i++) {
        FS_Printf(f, "clip %s %s\n", mt.item[i].name, s_transName[mt.item[i].trans]);
    }
    FS_FCloseFile(f);
    MT_Toast("MONTAGE SAVED   demos/montages/%s.mtg", mt.name);
}

static qboolean MT_Load(const char *name)
{
    char       *buf = NULL, *p, line[512];
    const char *path = va("demos/montages/%s.mtg", name);
    if (FS_ReadFile(path, (void **)&buf) <= 0 || !buf) {
        MT_Toast("no montage %s", name);
        return qfalse;
    }
    mt.n        = 0;
    mt.music[0] = 0;
    Q_strncpyz(mt.name, name, sizeof(mt.name));
    for (p = buf; *p;) {
        char  *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        char   a[64], b[MAX_QPATH], c[32];
        if (l >= sizeof(line)) {
            l = sizeof(line) - 1;
        }
        memcpy(line, p, l);
        line[l] = 0;
        a[0] = b[0] = c[0] = 0;
        if (sscanf(line, "%63s %63s %31s", a, b, c) >= 2) {
            if (!Q_stricmp(a, "music")) {
                Q_strncpyz(mt.music, strcmp(b, "-") ? b : "", sizeof(mt.music));
            } else if (!Q_stricmp(a, "clip") && mt.n < MT_MAX) {
                Q_strncpyz(mt.item[mt.n].name, b, sizeof(mt.item[0].name));
                mt.item[mt.n].trans = !Q_stricmp(c, "cut") ? MTT_CUT : !Q_stricmpn(c, "cross", 5) ? MTT_CROSS : MTT_FADE;
                mt.n++;
            }
        }
        if (!e) {
            break;
        }
        p = e + 1;
    }
    FS_FreeFile(buf);
    MT_Publish();
    MT_Toast("MONTAGE LOADED   %s   %d clips", name, mt.n);
    return qtrue;
}

static void MT_LoadNext(void)
{
    char **list;
    int    n;
    list = FS_ListFiles("demos/montages", "mtg", qfalse, &n);
    if (n <= 0) {
        FS_FreeFileList(list);
        MT_Toast("no saved montages yet (S saves this one)");
        return;
    }
    mt.loadIdx %= n;
    {
        char b[MAX_QPATH];
        COM_StripExtension(list[mt.loadIdx], b, sizeof(b));
        MT_Load(b);
    }
    mt.loadIdx++;
    FS_FreeFileList(list);
}

/*
==================
the render: each clip as F10 renders a demo, then one ffmpeg pass
==================
*/
static void MT_RestoreCvars(void)
{
    Cvar_Set("cl_aviMp4", mt.oldMp4);
    Cvar_Set("demo_startPaused", mt.oldPaused);
}

static void MT_PlayClip(int i)
{
    mt.cur       = i;
    mt.state     = 1;
    mt.sawVideo  = qfalse;
    mt.startedAt = Sys_Milliseconds();
    Com_Printf("^~^~^ DEMOMONTAGE clip %d/%d %s\n", i + 1, mt.n, mt.item[i].name);
    Cbuf_AddText(va("set activeAction video; demo \"%s\"\n", mt.item[i].name));
}

static void MT_Render(void)
{
    char extra[64];
    int  i;
    if (mt.state) {
        MT_Toast("a montage is already being made");
        return;
    }
    if (mt.n < 1) {
        MT_Toast("add clips first (C, then Enter on a clip)");
        return;
    }
    if (CL_DemoRender_Gif(extra, sizeof(extra))) {
        MT_Toast("pick an MP4 render preset first (R): montages are MP4");
        return;
    }
    for (i = 0; i < mt.n; i++) {
        if (!FS_FileExists(va("demos/%s.dm_%d", mt.item[i].name, com_protocol->integer))) {
            MT_Toast("clip %s is missing", mt.item[i].name);
            return;
        }
    }
    mt.open = qfalse;
    Q_strncpyz(mt.oldMp4, Cvar_VariableString("cl_aviMp4"), sizeof(mt.oldMp4));
    Q_strncpyz(mt.oldPaused, Cvar_VariableString("demo_startPaused"), sizeof(mt.oldPaused));
    Cvar_Set("cl_aviMp4", "0"); // the clips stay AVIs: the montage's ffmpeg pass reads them
    Cvar_Set("demo_startPaused", "0");
    mt.fps = Cvar_VariableIntegerValue("cl_aviFrameRate");
    MT_Toast("MONTAGE   rendering %d clips...", mt.n);
    MT_PlayClip(0);
}

qboolean CL_DemoMontage_Busy(void)
{
    return mt.state != 0 ? qtrue : qfalse;
}

// cl_avi.cpp CL_CloseAVI: a clip's AVI is finished
void CL_DemoMontage_AviClosed(const char *aviQ, int frames, int fps, qboolean audio)
{
    if (mt.state != 1) {
        return;
    }
    Q_strncpyz(mt.avi[mt.cur], aviQ, sizeof(mt.avi[0]));
    mt.dur[mt.cur]   = fps > 0 ? (float)frames / fps : 0;
    mt.audio[mt.cur] = audio;
    mt.state         = 2;
    Com_Printf("^~^~^ DEMOMONTAGE rendered %d %s %.2f s audio %d\n", mt.cur + 1, aviQ, mt.dur[mt.cur], audio);
}

// the ffmpeg arguments (one per line) and the filter graph
static qboolean MT_WriteArgs(const char *argsOS, const char *musicOS)
{
    static char g[16384];
    FILE       *f = fopen(argsOS, "wb");
    const char *home = Cvar_VariableString("fs_homepath"), *game = FS_GetCurrentGameDir(), *vf = CL_DemoRender_Vf();
    float       acc = 0, T = MT_TRANS_S, total;
    int         i, gl = 0, nIn = mt.n;
    char        cv[16], ca[16];

    if (!f) {
        return qfalse;
    }
    for (i = 0; i < mt.n; i++) {
        fprintf(f, "-i\n%s\n", FS_BuildOSPath(home, game, mt.avi[i]));
    }
    if (musicOS) {
        fprintf(f, "-stream_loop\n-1\n-i\n%s\n", musicOS);
    }
#define G(...) (gl += Com_sprintf(g + gl, sizeof(g) - gl, __VA_ARGS__))
    g[0] = 0;
    for (i = 0; i < mt.n; i++) {
        float d = mt.dur[i] > 2 * T + 0.1f ? mt.dur[i] : 2 * T + 0.1f;
        G("[%d:v]settb=AVTB,fps=%d,format=yuv420p,setsar=1,scale=trunc(iw/2)*2:trunc(ih/2)*2[v%d];", i, mt.fps > 0 ? mt.fps : 30, i);
        if (mt.audio[i]) {
            G("[%d:a]aresample=44100,aformat=channel_layouts=stereo,apad,atrim=0:%.3f[a%d];", i, d, i);
        } else {
            G("anullsrc=r=44100:cl=stereo,atrim=0:%.3f[a%d];", d, i);
        }
        mt.dur[i] = d;
    }
    Q_strncpyz(cv, "v0", sizeof(cv));
    Q_strncpyz(ca, "a0", sizeof(ca));
    acc = mt.dur[0];
    for (i = 1; i < mt.n; i++) {
        int tr = mt.item[i - 1].trans;
        if (tr == MTT_CROSS) {
            G("[%s][v%d]xfade=transition=fade:duration=%.2f:offset=%.3f[x%d];", cv, i, T, acc - T, i);
            G("[%s][a%d]acrossfade=d=%.2f[y%d];", ca, i, T, i);
            acc += mt.dur[i] - T;
        } else {
            if (tr == MTT_FADE) {
                G("[%s]fade=t=out:st=%.3f:d=%.2f[fo%d];[v%d]fade=t=in:st=0:d=%.2f[fi%d];", cv, acc - T, T, i, i, T, i);
                G("[%s]afade=t=out:st=%.3f:d=%.2f[ao%d];[a%d]afade=t=in:st=0:d=%.2f[ai%d];", ca, acc - T, T, i, i, T, i);
                G("[fo%d][ao%d][fi%d][ai%d]concat=n=2:v=1:a=1[x%d][y%d];", i, i, i, i, i, i);
            } else {
                G("[%s][%s][v%d][a%d]concat=n=2:v=1:a=1[x%d][y%d];", cv, ca, i, i, i, i);
            }
            acc += mt.dur[i];
        }
        Com_sprintf(cv, sizeof(cv), "x%d", i);
        Com_sprintf(ca, sizeof(ca), "y%d", i);
    }
    total = acc;
    if (vf && vf[0]) {
        G("[%s]%s[vout];", cv, vf);
    } else {
        G("[%s]null[vout];", cv);
    }
    if (musicOS) {
        G("[%d:a]aresample=44100,aformat=channel_layouts=stereo,volume=0.55,atrim=0:%.3f,afade=t=out:st=%.3f:d=1.5[mus];", nIn,
          total, total > 1.6f ? total - 1.5f : 0, total);
        G("[%s][mus]amix=inputs=2:duration=first:dropout_transition=0:normalize=0[aout]", ca);
    } else {
        G("[%s]anull[aout]", ca);
    }
#undef G
    fprintf(f, "-filter_complex\n%s\n-map\n[vout]\n-map\n[aout]\n", g);
    fclose(f);
    Com_Printf("^~^~^ DEMOMONTAGE graph %d bytes, %.2f s\n", gl, total);
    return gl < (int)sizeof(g) - 1 ? qtrue : qfalse;
}

static void MT_Encode(void)
{
    char        outQ[MAX_QPATH], argsQ[MAX_QPATH], argsOS[MAX_OSPATH], musicOS[MAX_OSPATH];
    const char *home = Cvar_VariableString("fs_homepath"), *game = FS_GetCurrentGameDir();
    const char *mus = NULL;
    int         i;

    MT_RestoreCvars();
    if (!mt.name[0]) {
        Q_strncpyz(mt.name, "montage", sizeof(mt.name));
    }
    for (i = 1; i < 1000; i++) {
        Com_sprintf(outQ, sizeof(outQ), "videos/%s%s.mp4", mt.name, i > 1 ? va("_%d", i) : "");
        if (!FS_FileExists(outQ)) {
            break;
        }
    }
    if (mt.music[0]) { // out of the pak: ffmpeg needs a file
        void *data = NULL;
        int   len  = FS_ReadFile(mt.music, &data);
        if (len > 0 && data) {
            FS_WriteFile("videos/montage_music.mp3", data, len);
            FS_FreeFile(data);
            Q_strncpyz(musicOS, FS_BuildOSPath(home, game, "videos/montage_music.mp3"), sizeof(musicOS));
            mus = musicOS;
        } else {
            Com_Printf(S_COLOR_YELLOW "Montage: could not read %s - no music\n", mt.music);
        }
    }
    Com_sprintf(argsQ, sizeof(argsQ), "videos/%s.ffargs", mt.name);
    Q_strncpyz(argsOS, FS_BuildOSPath(home, game, argsQ), sizeof(argsOS));
    if (!MT_WriteArgs(argsOS, mus)) {
        MT_Toast("MONTAGE   too many clips for one pass");
        mt.state = 0;
        return;
    }
    mt.state = 3;
    CL_AviMp4_QueueJobEx(MP4K_MONTAGE, mt.avi[0], outQ, qfalse, argsOS);
    MT_Toast("MONTAGE   joining %d clips into %s...", mt.n, outQ);
}

// cl_avi_mp4.cpp: the montage's ffmpeg pass ended
void CL_DemoMontage_EncodeDone(qboolean ok)
{
    int i;
    if (mt.state != 3) {
        return;
    }
    mt.state = 0;
    if (ok) {
        const char *home = Cvar_VariableString("fs_homepath"), *game = FS_GetCurrentGameDir();
        for (i = 0; i < mt.n; i++) { // the clips' AVIs were only the montage's material
            remove(FS_BuildOSPath(home, game, mt.avi[i]));
            remove(FS_BuildOSPath(home, game, va("%s.idx", mt.avi[i])));
        }
        remove(FS_BuildOSPath(home, game, "videos/montage_music.mp3"));
    }
    Com_Printf("^~^~^ DEMOMONTAGE done %d\n", ok ? 1 : 0);
}

// per client frame (cl_main.cpp, next to the MP4 encoder): step the render
void CL_DemoMontage_Frame(void)
{
    if (mt.state == 1) {
        if (CL_VideoRecording()) {
            mt.sawVideo = qtrue;
        } else if (Sys_Milliseconds() - mt.startedAt > 120000 && !mt.sawVideo) {
            MT_Toast("MONTAGE   clip %s never started - stopped", mt.item[mt.cur].name);
            MT_RestoreCvars();
            mt.state = 0;
        }
        return;
    }
    if (mt.state == 2 && !CL_VideoRecording()) {
        if (mt.cur + 1 < mt.n) {
            MT_PlayClip(mt.cur + 1);
        } else {
            MT_Encode();
        }
    }
}

/*
==================
the panel
==================
*/
qboolean CL_DemoMontage_Open(void)
{
    return mt.open;
}

static void MT_Text(const char *t, float x, float y, float s, const float *c)
{
    fontheader_t *f = re.LoadFont("verdana-14");
    vec2_t        sc;
    if (!f) {
        return;
    }
    sc[0] = sc[1] = s;
    re.SetColor(c);
    re.DrawString(f, t, x / s, y / s, -1, sc);
}

static void MT_Box(float x, float y, float w, float h, const float *c)
{
    re.SetColor(c);
    re.DrawBox(x, y, w, h);
}

void CL_DemoMontage_Draw(void)
{
    vec4_t bg = {0.04f, 0.04f, 0.05f, 0.90f}, edge = {1.0f, 0.86f, 0.52f, 0.6f}, gold = {1.0f, 0.86f, 0.52f, 1.0f};
    vec4_t txt = {0.92f, 0.90f, 0.85f, 1.0f}, dim = {0.62f, 0.60f, 0.56f, 1.0f}, hi = {1.0f, 0.86f, 0.52f, 0.18f};
    float  W = (float)cls.glconfig.vidWidth, H = (float)cls.glconfig.vidHeight, s = H / 720.0f;
    float  px = W * 0.1f, py = H * 0.1f, pw = W * 0.8f, ph = H * 0.72f, cw = (pw - 60.0f * s) * 0.5f, lh = 20.0f * s;
    int    i, first, rows;

    if (!mt.open || CL_VideoRecording() || CL_DemoMenu_IsOpen()) {
        return;
    }
    MT_Box(px, py, pw, ph, bg);
    MT_Box(px, py, pw, 3.0f * s, edge);
    MT_Text("MONTAGE", px + 20.0f * s, py + 12.0f * s, 1.3f * s, gold);
    MT_Text(va("music: %s      file: %s", mt.music[0] ? COM_SkipPath(mt.music) : "none", mt.name[0] ? mt.name : "(not saved)"),
            px + 200.0f * s, py + 18.0f * s, 0.8f * s, dim);
    rows = (int)((ph - 110.0f * s) / lh);
    // left: the clips
    MT_Text(va("CLIPS (%d)", mt.numLib), px + 20.0f * s, py + 50.0f * s, 0.9f * s, mt.col == 0 ? gold : dim);
    first = mt.selLib - rows / 2;
    first = first < 0 ? 0 : first;
    for (i = first; i < mt.numLib && i < first + rows; i++) {
        float y = py + 76.0f * s + (i - first) * lh;
        if (mt.col == 0 && i == mt.selLib) {
            MT_Box(px + 16.0f * s, y - 2.0f * s, cw, lh, hi);
        }
        MT_Text(mt.lib[i], px + 22.0f * s, y, 0.8f * s, txt);
    }
    // right: the montage
    MT_Text(va("MONTAGE (%d)", mt.n), px + 40.0f * s + cw, py + 50.0f * s, 0.9f * s, mt.col == 1 ? gold : dim);
    first = mt.selSeq - rows / 2;
    first = first < 0 ? 0 : first;
    for (i = first; i < mt.n && i < first + rows; i++) {
        float y = py + 76.0f * s + (i - first) * lh;
        if (mt.col == 1 && i == mt.selSeq) {
            MT_Box(px + 36.0f * s + cw, y - 2.0f * s, cw, lh, hi);
        }
        MT_Text(va("%2d  %s", i + 1, mt.item[i].name), px + 42.0f * s + cw, y, 0.8f * s, txt);
        if (i + 1 < mt.n) {
            const char *t = s_transName[mt.item[i].trans];
            MT_Text(t, px + 36.0f * s + 2 * cw - 8.0f * s - 0.7f * s * CL_FontStringWidth(re.LoadFont("verdana-14"), t, -1), y + 2.0f * s,
                    0.7f * s, dim);
        }
    }
    MT_Text("Up/Down move   Left/Right lists   Enter add / transition   Del remove   PgUp/PgDn order   M music   S save   L load   R render   C close",
            px + 20.0f * s, py + ph - 26.0f * s, 0.7f * s, dim);
    re.SetColor(NULL);
}

static void MT_Toggle(void)
{
    mt.open = !mt.open;
    if (mt.open) {
        MT_ScanLib();
        mt.col = mt.n ? 1 : 0;
    }
    Com_Printf("^~^~^ DEMOMONTAGE panel %d\n", mt.open);
}

// demo keys (cl_demoedit.cpp CL_DemoEd_KeyEvent): C opens; open, the panel takes every key
qboolean CL_DemoMontage_Key(int key, qboolean down)
{
    if (!mt.open) {
        if (key == 'c' || key == 'C') {
            if (down) {
                MT_Toggle();
            }
            return qtrue;
        }
        return qfalse;
    }
    if (key == K_F1 || key == '`' || key == '~') {
        return qfalse;
    }
    if (!down) {
        return qtrue;
    }
    switch (key) {
    case K_ESCAPE:
    case 'c':
    case 'C':
        MT_Toggle();
        break;
    case K_UPARROW:
    case K_KP_UPARROW:
        if (mt.col == 0) {
            mt.selLib = mt.selLib > 0 ? mt.selLib - 1 : 0;
        } else {
            mt.selSeq = mt.selSeq > 0 ? mt.selSeq - 1 : 0;
        }
        break;
    case K_DOWNARROW:
    case K_KP_DOWNARROW:
        if (mt.col == 0) {
            mt.selLib = mt.selLib + 1 < mt.numLib ? mt.selLib + 1 : mt.selLib;
        } else {
            mt.selSeq = mt.selSeq + 1 < mt.n ? mt.selSeq + 1 : mt.selSeq;
        }
        break;
    case K_LEFTARROW:
    case K_RIGHTARROW:
    case K_TAB:
        mt.col = !mt.col;
        break;
    case K_ENTER:
    case K_KP_ENTER:
        if (mt.col == 0 && mt.selLib < mt.numLib) {
            MT_Add(mt.lib[mt.selLib]);
        } else if (mt.col == 1 && mt.selSeq < mt.n) {
            mt.item[mt.selSeq].trans = (mt.item[mt.selSeq].trans + 1) % 3;
        }
        break;
    case K_DEL:
    case K_BACKSPACE:
        if (mt.col == 1) {
            MT_Remove(mt.selSeq);
        }
        break;
    case K_PGUP:
    case K_PGDN:
        if (mt.col == 1) {
            MT_Move(mt.selSeq, key == K_PGUP ? -1 : 1);
        }
        break;
    case 'm':
    case 'M':
        MT_MusicNext();
        break;
    case 's':
    case 'S':
        MT_Save(NULL);
        break;
    case 'l':
    case 'L':
        MT_LoadNext();
        break;
    case 'r':
    case 'R':
        MT_Render();
        break;
    }
    return qtrue;
}

static void MT_Montage_f(void)
{
    const char *a = Cmd_Argv(1);
    int         i;
    if (!Q_stricmp(a, "open")) {
        if (clc.demoplaying) {
            MT_Toggle();
        }
    } else if (!Q_stricmp(a, "add")) {
        MT_Add(Cmd_Argv(2));
    } else if (!Q_stricmp(a, "remove")) {
        MT_Remove(atoi(Cmd_Argv(2)) - 1);
    } else if (!Q_stricmp(a, "move")) {
        MT_Move(atoi(Cmd_Argv(2)) - 1, atoi(Cmd_Argv(3)) < 0 ? -1 : 1);
    } else if (!Q_stricmp(a, "trans")) {
        i = atoi(Cmd_Argv(2)) - 1;
        if (i >= 0 && i < mt.n) {
            const char *t = Cmd_Argv(3);
            mt.item[i].trans = !Q_stricmp(t, "cut") ? MTT_CUT : !Q_stricmpn(t, "cross", 5) ? MTT_CROSS : MTT_FADE;
        }
    } else if (!Q_stricmp(a, "music")) {
        const char *m = Cmd_Argv(2);
        if (!m[0] || !Q_stricmp(m, "next")) {
            MT_MusicNext();
        } else if (!Q_stricmp(m, "none")) {
            mt.music[0] = 0;
            MT_Publish();
        } else {
            Q_strncpyz(mt.music, m, sizeof(mt.music));
            MT_Publish();
        }
    } else if (!Q_stricmp(a, "save")) {
        MT_Save(Cmd_Argv(2));
    } else if (!Q_stricmp(a, "load")) {
        if (Cmd_Argv(2)[0]) {
            MT_Load(Cmd_Argv(2));
        } else {
            MT_LoadNext();
        }
    } else if (!Q_stricmp(a, "render")) {
        MT_Render();
    } else if (!Q_stricmp(a, "clear")) {
        mt.n = 0;
        MT_Publish();
    } else if (!Q_stricmp(a, "list")) {
        MT_ScanLib();
        Com_Printf("^~^~^ DEMOMONTAGE %d clips in the montage, %d saved clips, music %s\n", mt.n, mt.numLib, mt.music[0] ? mt.music : "-");
        for (i = 0; i < mt.n; i++) {
            Com_Printf("  %d  %s  %s\n", i + 1, mt.item[i].name, s_transName[mt.item[i].trans]);
        }
    } else {
        Com_Printf("demo_montage open | add <clip> | remove <n> | move <n> <-1|1> | trans <n> <cut|fade|cross> | music next|none|<path> | save [name] | load [name] | render | list | clear\n");
    }
}

void CL_DemoMontage_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Montage", "Montage editor", "C", DMK_ACTION, "demo_montageInfo", "demo_montage open", 0, 0, 0, NULL},
        {"Montage", "Montage music", "M (in the editor)", DMK_ACTION, NULL, "demo_montage music next", 0, 0, 0, NULL},
        {"Montage", "Save montage", "S (in the editor)", DMK_ACTION, NULL, "demo_montage save", 0, 0, 0, NULL},
        {"Montage", "Load montage", "L (in the editor)", DMK_ACTION, NULL, "demo_montage load", 0, 0, 0, NULL},
        {"Montage", "Render montage", "R (in the editor)", DMK_ACTION, NULL, "demo_montage render", 0, 0, 0, NULL},
    };
    int i;
    Cvar_Get("demo_montageInfo", "0 clips, music none", CVAR_ROM);
    Cmd_AddCommand("demo_montage", MT_Montage_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}
