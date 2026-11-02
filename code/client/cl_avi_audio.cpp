/*
===========================================================================
HZM coop [v1.10.57 #1] - sound in F10 / Film Room renders

The AVI writer (cl_avi.cpp) has an audio stream, but the stock capture only works with the old DMA mixer;
this game plays through OpenAL. So for the length of a render the sound system plays into an OpenAL Soft
loopback device (snd_openal_new.cpp, S_OPENAL_RenderLoopback) and every captured video frame pulls exactly
its own share of samples: frame n gets floor((n+1)*rate/fps) - floor(n*rate/fps). The mix only advances
when a frame asks, so picture and sound cannot drift, however slowly the render runs, through seeks
(the highlight reel) and level loads alike. The MP4 encode (cl_avi_mp4.cpp) carries the track as AAC.

  cl_aviAudio   1 = renders have sound (default). M toggles it while a demo plays. Changed during a render,
                the track goes silent / comes back (the AVI keeps its audio stream); a render started with
                it off has no audio stream.
  cl_aviVolume  0..2, the render's level. The menu's "Render volume". 1 = the full game mix: the master
                volume (s_volume) is not applied while rendering, so a muted game still records its sound.

While a render runs the player hears nothing: the mix goes to the file, not the speakers (a render is not
real time, so it would stutter anyway). The switch is a partial snd_restart, the one the in-game device
change uses, which saves and restores what is playing.
===========================================================================
*/

#include "client.h"
#include "cl_demomenu.h"

void     S_OPENAL_SetLoopback(qboolean on);
qboolean S_OPENAL_LoopbackActive(void);
qboolean S_OPENAL_RenderLoopback(short *out, int frames);
void     CL_Snd_Restart_f(void);
qboolean CL_DemoEd_Enabled(void);
int      CL_FontStringWidth(fontheader_t *pFont, const char *pszString, int iMaxLen); // cl_ui.cpp

#define AA_RATE 44100

static cvar_t *cl_aviAudio;
static cvar_t *cl_aviVolume;

static qboolean s_active;         // the sound system is on the loopback device for a render
static qboolean s_restorePending; // the render ended: back to the speakers once nothing records
static long long s_frame;         // video frames of this render (the sample clock)
static int       s_fps;
static int       s_labelUntil;    // cls.realtime the M label shows until
static char      s_label[64];

/*
============
CL_AviAudio_Begin - from CL_OpenAVIForWriting. qtrue = this AVI gets an audio stream.
============
*/
qboolean CL_AviAudio_Begin(int fps)
{
    s_restorePending = qfalse;
    s_frame          = 0;
    s_fps            = fps;

    if (!cl_aviAudio || !cl_aviAudio->integer) {
        return qfalse;
    }
    if (fps < 5) {
        Com_Printf(S_COLOR_YELLOW "Render sound: off below 5 fps (cl_aviFrameRate %d)\n", fps);
        return qfalse;
    }
    if (s_active && S_OPENAL_LoopbackActive()) {
        return qtrue; // the next part of a 2 GB split: already on the loopback device
    }

    S_OPENAL_SetLoopback(qtrue);
    CL_Snd_Restart_f();
    if (S_OPENAL_LoopbackActive()) {
        s_active = qtrue;
        return qtrue;
    }

    // no loopback on this OpenAL: back to the speakers, a silent render as before
    S_OPENAL_SetLoopback(qfalse);
    CL_Snd_Restart_f();
    s_active = qfalse;
    return qfalse;
}

/*
============
CL_AviAudio_End - from CL_CloseAVI. The restart back to the speakers waits for CL_AviAudio_Frame: a close
can come from inside CL_Disconnect or a 2 GB split, where restarting the sound system is not safe.
============
*/
void CL_AviAudio_End(void)
{
    if (s_active) {
        s_restorePending = qtrue;
    }
}

/*
============
CL_AviAudio_Frame - from CL_Frame, outside the capture
============
*/
void CL_AviAudio_Frame(void)
{
    if (s_restorePending && !CL_VideoRecording()) {
        s_restorePending = qfalse;
        s_active         = qfalse;
        S_OPENAL_SetLoopback(qfalse);
        CL_Snd_Restart_f();
    }
}

/*
============
CL_AviAudio_TakeFrame - from CL_TakeVideoFrame, once per captured video frame: this frame's samples.
============
*/
void CL_AviAudio_TakeFrame(void)
{
    static short pcm[AA_RATE / 5 * 2 + 4]; // a frame at 5 fps, stereo
    long long    a, b;
    int          frames, i, n, bytes, off;
    float        vol;

    if (!s_active || s_fps <= 0) {
        return;
    }

    a      = s_frame * AA_RATE / s_fps;
    b      = (s_frame + 1) * AA_RATE / s_fps;
    frames = (int)(b - a);
    s_frame++;
    if (frames <= 0) {
        return;
    }
    if (frames > AA_RATE / 5) {
        frames = AA_RATE / 5;
    }

    if (!S_OPENAL_RenderLoopback(pcm, frames)) {
        memset(pcm, 0, frames * 4); // the device went away: keep the track the picture's length
    }

    vol = cl_aviAudio->integer ? cl_aviVolume->value : 0.0f;
    if (vol < 0.0f) {
        vol = 0.0f;
    } else if (vol > 2.0f) {
        vol = 2.0f;
    }
    if (vol != 1.0f) {
        n = frames * 2;
        for (i = 0; i < n; i++) {
            int v = (int)(pcm[i] * vol);
            pcm[i] = (short)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
        }
    }

    // in pieces, so the writer's one-frame buffer (PCM_BUFFER_SIZE) never overflows
    bytes = frames * 4;
    for (off = 0; off < bytes; off += 4096) {
        CL_WriteAVIAudioFrame((const byte *)pcm + off, bytes - off < 4096 ? bytes - off : 4096);
    }
}

/*
============
demo_audio [toggle | 0 | 1] / demo_audioVolume <0..2>
============
*/
static void AA_Label(const char *t)
{
    Q_strncpyz(s_label, t, sizeof(s_label));
    s_labelUntil = cls.realtime + 1500;
    Com_Printf("%s\n", t);
}

static void CL_DemoAudio_f(void)
{
    int on;

    if (Cmd_Argc() > 1 && Q_stricmp(Cmd_Argv(1), "toggle")) {
        on = atoi(Cmd_Argv(1)) ? 1 : 0;
    } else {
        on = cl_aviAudio->integer ? 0 : 1;
    }
    Cvar_Set("cl_aviAudio", on ? "1" : "0");
    if (CL_VideoRecording() && !s_active && on) {
        AA_Label("Render sound ON (from the next render)");
    } else {
        AA_Label(on ? "Render sound ON" : "Render sound OFF");
    }
}

static void CL_DemoAudioVolume_f(void)
{
    float v;

    if (Cmd_Argc() < 2) {
        Com_Printf("demo_audioVolume <0..2>  (now %.2f)\n", cl_aviVolume->value);
        return;
    }
    v = (float)atof(Cmd_Argv(1));
    v = v < 0.0f ? 0.0f : (v > 2.0f ? 2.0f : v);
    Cvar_Set("cl_aviVolume", va("%.2f", v));
    AA_Label(va("Render volume %d%%", (int)(v * 100.0f + 0.5f)));
}

/*
============
CL_AviAudio_KeyEvent - from CL_DemoEd_KeyEvent, after its demo-playing check: M toggles render sound.
Outside a demo the player's own M bind runs (this is never reached).
============
*/
qboolean CL_AviAudio_KeyEvent(int key, qboolean down)
{
    if (key != 'm' && key != 'M') {
        return qfalse;
    }
    if (down) {
        Cbuf_ExecuteText(EXEC_NOW, "demo_audio toggle\n");
    }
    return qtrue;
}

/*
============
CL_AviAudio_Draw - the short M label, top centre. Never drawn into a render.
============
*/
void CL_AviAudio_Draw(void)
{
    fontheader_t *font;
    vec2_t        sc;
    vec4_t        gold   = {1.0f, 0.86f, 0.52f, 1.0f};
    vec4_t        shadow = {0, 0, 0, 0.8f};
    float         s, w, x, y, a;
    int           left = s_labelUntil - cls.realtime;

    if (left <= 0 || !s_label[0] || CL_VideoRecording() || !CL_DemoEd_Enabled()) {
        return;
    }
    font = re.LoadFont("verdana-14");
    if (!font) {
        return;
    }
    s = cls.glconfig.vidHeight / 480.0f;
    a = left < 400 ? left / 400.0f : 1.0f;
    gold[3] *= a;
    shadow[3] *= a;
    sc[0] = sc[1] = s;
    w         = (float)CL_FontStringWidth(font, s_label, -1) * s;
    x         = (cls.glconfig.vidWidth - w) * 0.5f;
    y         = 70.0f * s;
    re.SetColor(shadow);
    re.DrawString(font, s_label, (x + 1.0f) / s, (y + 1.0f) / s, -1, sc);
    re.SetColor(gold);
    re.DrawString(font, s_label, x / s, y / s, -1, sc);
    re.SetColor(NULL);
}

/*
============
CL_AviAudio_Init - from CL_Init
============
*/
void CL_AviAudio_Init(void)
{
    demoMenuItem_t it;

    cl_aviAudio  = Cvar_Get("cl_aviAudio", "1", CVAR_ARCHIVE);
    cl_aviVolume = Cvar_Get("cl_aviVolume", "1", CVAR_ARCHIVE);
    Cmd_AddCommand("demo_audio", CL_DemoAudio_f);
    Cmd_AddCommand("demo_audioVolume", CL_DemoAudioVolume_f);

    memset(&it, 0, sizeof(it));
    it.section = "Render";
    it.label   = "Render sound";
    it.key     = "M";
    it.kind    = DMK_TOGGLE;
    it.cvar    = "cl_aviAudio";
    it.cmd     = "demo_audio toggle";
    CL_DemoMenu_Add(&it);

    memset(&it, 0, sizeof(it));
    it.section = "Render";
    it.label   = "Render volume";
    it.kind    = DMK_VALUE;
    it.cvar    = "cl_aviVolume";
    it.cmd     = "demo_audioVolume";
    it.min     = 0.0f;
    it.max     = 2.0f;
    it.step    = 0.1f;
    it.fmt     = "%.1fx";
    CL_DemoMenu_Add(&it);
}
