/*
===========================================================================
HZM coop [demo-fx] demo editor #4 (depth of field, motion blur) and #8 (see-through outlines), client side.

Keys (demo playback only - cl_demoedit.cpp CL_DemoEd_KeyEvent; in play J / K / B keep the player's own binds):
  J        depth of field on / off          Shift+J  its strength, 0.1 .. 1.0 in 0.1 steps (wraps)
  K        motion blur on / off             Shift+K  its strength (the shutter), 0.1 .. 1.0 (wraps)
  B        outlines: off -> players -> players + AI
Each press shows the new value on screen (demo_fxLabel, drawn by cg_demofx.c; full HUD only).

Cvars (all archived; the demo editor menu, F1, drives the same ones):
  demo_dof 0/1, demo_dofStrength 0.1-1, demo_dofFocus (0 = auto: the path's followed player / look-at point,
  else the nearest thing around the screen centre; > 0 = a fixed focus distance in game units),
  demo_mblur 0/1, demo_mblurStrength 0.1-1, demo_mblurFrames 1-8 (F10 renders: sub-frames averaged per video
  frame, when cl_aviFrameRate x frames <= 500), demo_outlines 0/1/2.

Each frame (CL_DemoFx_Frame, from CL_CGameRendering) the client publishes the ROM cvar demo_fx for the gl2 renderer
(tr_hzm_demofx.c); empty outside demo playback. None of these touch the player's own lens cvars (r_dofBlur,
r_ppDoF, r_ppMotionBlur) nor the free camera's neutralised lens / injury state.
===========================================================================
*/

#include "client.h"
#include "cl_demomenu.h"

static cvar_t *demo_dof, *demo_dofStrength, *demo_dofFocus;
static cvar_t *demo_mblur, *demo_mblurStrength, *demo_mblurFrames;
static cvar_t *demo_outlines;
static cvar_t *demo_fx, *demo_fxLabel;

static int    s_sub   = -1;   // the sub-frame just rendered (F10 render with motion blur), -1 = not stepping
static int    s_subN  = 1;
static double s_rem   = 0.0;  // fractional ms carried between sub-frame steps

static qboolean DF_Playing(void)
{
    return (clc.demoplaying && clc.state == CA_ACTIVE) ? qtrue : qfalse;
}

static float DF_Step(float v)
{
    // 0.1 .. 1.0 in tenths, wrapping
    int t = (int)(v * 10.0f + 0.5f) + 1;
    if (t > 10 || t < 1) {
        t = 1;
    }
    return t / 10.0f;
}

static void DF_Label(const char *s)
{
    Cvar_Set("demo_fxLabel", s);
}

static void DF_ShowDof(void)
{
    if (!demo_dof->integer) {
        DF_Label("DEPTH OF FIELD   OFF");
    } else if (demo_dofFocus->value > 0.0f) {
        DF_Label(va("DEPTH OF FIELD   %.1f   focus %d", demo_dofStrength->value, (int)demo_dofFocus->value));
    } else {
        DF_Label(va("DEPTH OF FIELD   %.1f   auto focus", demo_dofStrength->value));
    }
}

static void DF_ShowBlur(void)
{
    DF_Label(demo_mblur->integer ? va("MOTION BLUR   %.1f", demo_mblurStrength->value) : "MOTION BLUR   OFF");
}

static void DF_ShowOutlines(void)
{
    static const char *names[] = {"OFF", "PLAYERS", "PLAYERS + AI"};
    int                m = demo_outlines->integer;
    DF_Label(va("OUTLINES   %s", names[m < 0 || m > 2 ? 0 : m]));
}

// demo_dof [on|off|toggle|strength <v>|focus <units>]   (no argument = toggle)
static void DF_Dof_f(void)
{
    const char *a = Cmd_Argc() > 1 ? Cmd_Argv(1) : "toggle";

    if (!Q_stricmp(a, "on") || !Q_stricmp(a, "1")) {
        Cvar_Set("demo_dof", "1");
    } else if (!Q_stricmp(a, "off") || !Q_stricmp(a, "0")) {
        Cvar_Set("demo_dof", "0");
    } else if (!Q_stricmp(a, "strength") && Cmd_Argc() > 2) {
        Cvar_SetValue("demo_dofStrength", Com_Clamp(0.1f, 1.0f, atof(Cmd_Argv(2))));
    } else if (!Q_stricmp(a, "step")) {
        Cvar_SetValue("demo_dofStrength", DF_Step(demo_dofStrength->value));
        Cvar_Set("demo_dof", "1");
    } else if (!Q_stricmp(a, "focus") && Cmd_Argc() > 2) {
        Cvar_SetValue("demo_dofFocus", Com_Clamp(0.0f, 8000.0f, atof(Cmd_Argv(2))));
    } else if (!Q_stricmp(a, "toggle")) {
        Cvar_Set("demo_dof", demo_dof->integer ? "0" : "1");
    } else {
        Com_Printf("demo_dof [on|off|toggle|step|strength <0.1-1>|focus <units, 0 = auto>]\n");
        return;
    }
    DF_ShowDof();
}

// demo_mblur [on|off|toggle|step|strength <v>|frames <n>]
static void DF_Blur_f(void)
{
    const char *a = Cmd_Argc() > 1 ? Cmd_Argv(1) : "toggle";

    if (!Q_stricmp(a, "on") || !Q_stricmp(a, "1")) {
        Cvar_Set("demo_mblur", "1");
    } else if (!Q_stricmp(a, "off") || !Q_stricmp(a, "0")) {
        Cvar_Set("demo_mblur", "0");
    } else if (!Q_stricmp(a, "strength") && Cmd_Argc() > 2) {
        Cvar_SetValue("demo_mblurStrength", Com_Clamp(0.1f, 1.0f, atof(Cmd_Argv(2))));
    } else if (!Q_stricmp(a, "step")) {
        Cvar_SetValue("demo_mblurStrength", DF_Step(demo_mblurStrength->value));
        Cvar_Set("demo_mblur", "1");
    } else if (!Q_stricmp(a, "frames") && Cmd_Argc() > 2) {
        Cvar_SetValue("demo_mblurFrames", (float)(int)Com_Clamp(1.0f, 8.0f, atof(Cmd_Argv(2))));
    } else if (!Q_stricmp(a, "toggle")) {
        Cvar_Set("demo_mblur", demo_mblur->integer ? "0" : "1");
    } else {
        Com_Printf("demo_mblur [on|off|toggle|step|strength <0.1-1>|frames <1-8>]\n");
        return;
    }
    DF_ShowBlur();
}

// demo_outline [next|0|1|2]   (0 off, 1 players, 2 players + AI)
static void DF_Outline_f(void)
{
    const char *a = Cmd_Argc() > 1 ? Cmd_Argv(1) : "next";

    if (!Q_stricmp(a, "next")) {
        Cvar_SetValue("demo_outlines", (float)((demo_outlines->integer + 1) % 3));
    } else if (a[0] >= '0' && a[0] <= '9') {   // the menu's slider sends a number ("1", "2.000000")
        int v = (int)(atof(a) + 0.5f);
        Cvar_SetValue("demo_outlines", (float)(v < 0 ? 0 : (v > 2 ? 2 : v)));
    } else {
        Com_Printf("demo_outline [next|0|1|2]   (off, players, players + AI)\n");
        return;
    }
    DF_ShowOutlines();
}

/*
CL_DemoFx_Key - J / K / B from CL_DemoEd_KeyEvent (key down, demo playback, the editor's own checks passed)
*/
void CL_DemoFx_Key(int key, qboolean shift)
{
    Com_DPrintf("^~^~^ DEMOFX key %c%s\n", key, shift ? " +shift" : "");
    if (key == 'j' || key == 'J') {
        Cbuf_ExecuteText(EXEC_NOW, shift ? "demo_dof step\n" : "demo_dof toggle\n");
    } else if (key == 'k' || key == 'K') {
        Cbuf_ExecuteText(EXEC_NOW, shift ? "demo_mblur step\n" : "demo_mblur toggle\n");
    } else if (key == 'b' || key == 'B') {
        Cbuf_ExecuteText(EXEC_NOW, "demo_outline next\n");
    }
}

// sub-frames for the next F10 video frame: 1 = none
static int DF_SubFrames(void)
{
    int n;

    if (!DF_Playing() || !demo_mblur->integer || !CL_VideoRecording() || cl_aviFrameRate->integer <= 0) {
        return 1;
    }
    n = demo_mblurFrames->integer;
    n = n < 1 ? 1 : (n > 8 ? 8 : n);
    while (n > 1 && cl_aviFrameRate->integer * n > 500) {
        n--;   // every sub-frame must still get >= 2 ms of demo time
    }
    return n;
}

/*
CL_DemoFx_AviStep - from CL_Frame's fixed-AVI-rate block, in place of "capture, then one frame of time".
qfalse = not stepping sub-frames (the caller does what it always did). qtrue = handled: the finished video frame
was captured if the frame just rendered was the last sub-frame, and *msec is the demo time to the next sub-frame.
The shutter (demo_mblurStrength) is open for that fraction of the frame: sub-frame 0 comes after the closed part,
the rest are spread over the open part, the total per video frame stays exactly 1 / cl_aviFrameRate.
*/
qboolean CL_DemoFx_AviStep(int *msec)
{
    int    n = DF_SubFrames(), next;
    double T, s, step;

    if (n <= 1) {
        s_sub  = -1;
        s_subN = 1;
        return qfalse;
    }
    if (n != s_subN) {
        s_subN = n;
        s_sub  = -1;
    }
    if (s_sub == n - 1) {
        CL_TakeVideoFrame();
    }
    next = s_sub < 0 ? 0 : (s_sub + 1) % n;
    T    = (1000.0 / cl_aviFrameRate->value) * com_timescale->value;
    s    = Com_Clamp(0.1f, 1.0f, demo_mblurStrength->value);
    step = (next == 0) ? T - s * T * (n - 1) / n : s * T / n;
    step += s_rem;
    *msec = (int)step;
    if (*msec < 1) {
        *msec = 1;
    }
    s_rem = step - *msec;
    s_sub = next;
    return qtrue;
}

/*
CL_DemoFx_Frame - each rendered frame (CL_CGameRendering): publish demo_fx for the renderer
*/
void CL_DemoFx_Frame(void)
{
    vec3_t   tgt = {0, 0, 0};
    qboolean have;
    int      sub = 0, n = 1;

    if (!demo_fx) {
        return;
    }
    if (!DF_Playing() || (!demo_dof->integer && (!demo_mblur->integer || CL_DemoPhoto_Active() || CL_DemoRender_Tiling()))) {
        if (demo_fx->string[0]) {
            Cvar_Set("demo_fx", "");
        }
        if (!DF_Playing()) {
            s_sub  = -1;
            s_subN = 1;
        }
        return;
    }
    have = CL_DemoEd_FocusPoint(tgt);
    if (s_sub >= 0 && s_subN > 1 && CL_VideoRecording()) {
        sub = s_sub;
        n   = s_subN;
    }
    Cvar_Set("demo_fx", va("%d %.2f %.1f %d %.2f %d %d %d %.1f %.1f %.1f", demo_dof->integer ? 1 : 0, demo_dofStrength->value,
                           demo_dofFocus->value, demo_mblur->integer && !CL_DemoPhoto_Active() && !CL_DemoRender_Tiling() ? 1 : 0, demo_mblurStrength->value, sub, n, have ? 1 : 0,
                           tgt[0], tgt[1], tgt[2]));
}

void CL_DemoFx_Init(void)
{
    demoMenuItem_t it;

    demo_dof           = Cvar_Get("demo_dof", "0", CVAR_ARCHIVE);
    demo_dofStrength   = Cvar_Get("demo_dofStrength", "0.5", CVAR_ARCHIVE);
    demo_dofFocus      = Cvar_Get("demo_dofFocus", "0", CVAR_ARCHIVE);
    demo_mblur         = Cvar_Get("demo_mblur", "0", CVAR_ARCHIVE);
    demo_mblurStrength = Cvar_Get("demo_mblurStrength", "0.5", CVAR_ARCHIVE);
    demo_mblurFrames   = Cvar_Get("demo_mblurFrames", "4", CVAR_ARCHIVE);
    demo_outlines      = Cvar_Get("demo_outlines", "0", CVAR_ARCHIVE);
    demo_fx            = Cvar_Get("demo_fx", "", CVAR_ROM);
    demo_fxLabel       = Cvar_Get("demo_fxLabel", "", 0);

    Cmd_AddCommand("demo_dof", DF_Dof_f);
    Cmd_AddCommand("demo_mblur", DF_Blur_f);
    Cmd_AddCommand("demo_outline", DF_Outline_f);

    // the demo editor menu (F1)
    Com_Memset(&it, 0, sizeof(it));
    it.section = "Render";
    it.label   = "Depth of field";
    it.key     = "J";
    it.kind    = DMK_TOGGLE;
    it.cvar    = "demo_dof";
    it.cmd     = "demo_dof toggle";
    CL_DemoMenu_Add(&it);

    Com_Memset(&it, 0, sizeof(it));
    it.section = "Render";
    it.label   = "DOF strength";
    it.key     = "Shift+J";
    it.kind    = DMK_VALUE;
    it.cvar    = "demo_dofStrength";
    it.cmd     = "demo_dof strength";
    it.min     = 0.1f;
    it.max     = 1.0f;
    it.step    = 0.1f;
    it.fmt     = "%.1f";
    CL_DemoMenu_Add(&it);

    Com_Memset(&it, 0, sizeof(it));
    it.section = "Render";
    it.label   = "Focus distance";
    it.key     = "";
    it.kind    = DMK_VALUE;
    it.cvar    = "demo_dofFocus";
    it.cmd     = "demo_dof focus";
    it.min     = 0.0f;
    it.max     = 4000.0f;
    it.step    = 50.0f;
    it.fmt     = "%.0f";
    CL_DemoMenu_Add(&it);

    Com_Memset(&it, 0, sizeof(it));
    it.section = "Render";
    it.label   = "Motion blur";
    it.key     = "K";
    it.kind    = DMK_TOGGLE;
    it.cvar    = "demo_mblur";
    it.cmd     = "demo_mblur toggle";
    CL_DemoMenu_Add(&it);

    Com_Memset(&it, 0, sizeof(it));
    it.section = "Render";
    it.label   = "Blur strength";
    it.key     = "Shift+K";
    it.kind    = DMK_VALUE;
    it.cvar    = "demo_mblurStrength";
    it.cmd     = "demo_mblur strength";
    it.min     = 0.1f;
    it.max     = 1.0f;
    it.step    = 0.1f;
    it.fmt     = "%.1f";
    CL_DemoMenu_Add(&it);

    Com_Memset(&it, 0, sizeof(it));
    it.section = "Players";
    it.label   = "Outlines";
    it.key     = "B";
    it.kind    = DMK_VALUE;
    it.cvar    = "demo_outlines";
    it.cmd     = "demo_outline";
    it.min     = 0.0f;
    it.max     = 2.0f;
    it.step    = 1.0f;
    it.fmt     = "%.0f";
    CL_DemoMenu_Add(&it);
}
