/*
===========================================================================
HZM coop - DEMO EDITOR (client side)

Built into demo playback, no external tool. This file owns everything that needs the client:
  - the playback clock (pause, speed, step, seek - backward seeks rewind the demo file to just
    after its gamestate and fast-forward, applying configstrings on the way)
  - the free camera (real-time WASD/mouse, never scaled by the demo speed, never touched by the
    recorded player's zoom/scope/ADS - the cgame sensitivity scale is skipped)
  - camera paths (waypoints, Hermite position + quaternion rotation, saved per demo)
  - player name aliases (demo_setname), applied inside the configstrings so every cgame screen
    (scoreboard, feed, names) shows them, saved per demo
  - the keypad controls

The cgame reads the camera from the cvar demo_cam ("x y z pitch yaw roll fov", empty = off),
the HUD mode from demo_hud (0 full, 1 names only, 2 none) and the status line from demo_status.
After a seek the client runs the cgame commands demoed_cs <index> (changed configstrings) and
demoed_reset <snapshotNum> <serverCommandSequence> (rebuild the snapshot pipeline).
===========================================================================
*/

#include "client.h"
#include "../qcommon/q_shared.h"
#include "../qcommon/hzm_filters.h" // HZM coop - visual filter names
#include "cl_demomenu.h"            // HZM coop [v1.10.57] the F1 menu

// defined in cl_cgame.cpp with C++ linkage, not in a header
void     CL_ConfigstringModified(int index, char *s);
qboolean CL_GetServerCommand(int serverCommandNumber, qboolean differentServer);

#define DE_MAX_WP 128
#define DE_SEEK_STEP_MS 5000

typedef struct {
    int    time; // demo server time (ms) when the waypoint was set
    vec3_t org;
    vec3_t ang;
    float  fov;
    float  speed; // playback speed the path ramps to at this point (0 = 1x)
} deWaypoint_t;

// what the camera aims at while a path plays (the path's own angles otherwise)
enum {
    DE_LOCK_OFF,
    DE_LOCK_FOLLOW, // a player
    DE_LOCK_POINT   // a fixed point
};

typedef struct {
    qboolean started; // first snapshot seen for this demo
    qboolean paused;
    float    speed;
    double   demoTime; // ms, server time we are showing
    int      lastRealMs;
    int      firstSnapTime;
    int      lastSnapTime; // newest snapshot time read so far (for the status line)
    // A demo that changes level holds one gamestate per level (a SEGMENT). The editor's clock runs on across
    // them: display ms = segBase + (demoTime - firstSnapTime). Waypoints and every seek are in display ms.
    int      segBase;
    int      segIndex;

    // rewind point (captured when the gamestate is parsed)
    qboolean haveRewind;
    int      gamestates;
    qboolean atEnd; // ran out of demo: holding the last frame
    int      rewindOffset;
    int      rewindCmdSeq;

    // free camera
    qboolean freecam;
    vec3_t   camOrg;
    vec3_t   camAng;

    // camera path
    deWaypoint_t wp[DE_MAX_WP];
    int          numWp;
    qboolean     pathPlaying;
    qboolean     pathRealtime; // the timed path (demo_path timed): even steps on a path clock, the waypoints' times unused
    double       pathClock;    // ms, realtime-mode clock
    float        pathRate;     // the waypoint speed ramp's factor this frame (1 off a path)
    int          lockMode;     // DE_LOCK_*
    int          lockSlot;     // DE_LOCK_FOLLOW: the player's client number
    vec3_t       lockPoint;    // DE_LOCK_POINT

    int  hudMode;
    char baseName[MAX_QPATH];

    char alias[MAX_CLIENTS][MAX_NAME_LENGTH];
    char origName[MAX_CLIENTS][MAX_NAME_LENGTH];
} demoEd_t;

static demoEd_t     de;
// a seek that has to wait for a level to load (forward across a level change, or back into an earlier level,
// which restarts the demo). Outside de: a restart resets de. The camera state rides along.
static struct {
    qboolean active;
    int      displayMs;
    qboolean freecam, paused;
    vec3_t   camOrg, camAng;
    float    speed;
    char     demo[MAX_QPATH];
} s_pend;
// bug-10354: a seek back into an earlier level reloads the demo ("disconnect + demo"). Queue that once (a seek
// asked again while it waits only moves the target), and keep a running F10 / Film Room render open across it:
// the disconnect must not close the video, and nothing is captured - picture or sound - until the seek lands.
static qboolean s_reloadQueued;
static qboolean s_ctrlChord; // [bug-14616] Ctrl is held for Ctrl+Z, not to sink the free camera
static float    s_ctrlCamZ;
static qboolean s_keepVideo;

qboolean CL_DemoEd_KeepVideo(void)
{
    return s_keepVideo;
}

static gameState_t  de_rewindGS;
static entityState_t de_rewindBaselines[MAX_GENTITIES];

static cvar_t *demo_editor;
static cvar_t *demo_fov;
static cvar_t *demo_camSpeed;
static cvar_t *demo_pathSegTime;
static cvar_t *demo_cam;
static cvar_t *demo_hud;
static cvar_t *demo_playing; // 1 while a demo plays: lets gl1's post-FX run with no server
static cvar_t *r_ppFilterCv;  // the visual filter (renderer reads it)
// HUD mode, 0 full / 1 player names only (demos) / 2 none. Outside de on purpose: a clean HUD set while
// playing (cleanhud, KP Minus) stays through map changes and into a demo or an F10 render.
static int s_hudMode;
static cvar_t *demo_status;

static void DE_SaveCam(void);
static void PE_Undo(qboolean redo);
static void DE_TacticalOff(void);      // HZM coop [film room]
static void DE_ToggleTactical(void);
static void DE_LoadCam(void);
static void TL_Frame(void);
static void DE_CpLevelStart(qboolean firstOfDemo);
static qboolean TL_MouseKey(int key, qboolean down);
static qboolean TL_HoldKey(int key, qboolean down);
static void TL_JumpMark(int dir);
static void TL_ReelKey(void);
static void TL_ReelFrame(void);
static void TL_ReelUserSeek(const char *why);
static qboolean TL_HoldReleased(int key);
static const char *TL_HoldLabel(void);
static int TL_ClampEarlier(int ms);
static void TL_ResetInput(void);
// v1.10.57 demo-cams (defined near the end)
static void     DE_SetFov(float f);
static void     DE_SetRoll(float r);
static void     DE_SetDirector(qboolean on);
static qboolean DE_DirectorOn(void);
static void     DE_DirectorFrame(float dtSec);
static void     DE_ToggleOverlay(int n);
static void     DE_PublishMirrors(void);
static void     DE_Reset57(void);
static void     DE_Init57(void);
static qboolean TL_CutKey(int key, qboolean down, qboolean boxOnly); // HZM coop [v1.10.57] clips + captions
static void DE_SaveNames(void);
static void DE_LoadNames(void);

/*
==================
helpers
==================
*/
qboolean CL_DemoEd_Enabled(void)
{
    return (clc.demoplaying && demo_editor && demo_editor->integer && !cl_timedemo->integer) ? qtrue : qfalse;
}

static qboolean DE_Ready(void)
{
    if (!CL_DemoEd_Enabled() || clc.state != CA_ACTIVE || !de.started) {
        Com_Printf("Demo editor: only while a demo is playing.\n");
        return qfalse;
    }
    return qtrue;
}

static double DE_DisplayMs(void)
{
    return de.segBase + (de.demoTime - de.firstSnapTime);
}

static float DE_Clock(void)
{
    return (float)(DE_DisplayMs() / 1000.0);
}

static void DE_FmtTime(float sec, char *out, int size)
{
    int m;
    if (sec < 0) {
        sec = 0;
    }
    m = (int)(sec / 60.0f);
    Com_sprintf(out, size, "%d:%04.1f", m, sec - m * 60.0f);
}

static void DE_PlayerEye(vec3_t org, vec3_t ang)
{
    VectorCopy(cl.snap.ps.origin, org);
    org[2] += cl.snap.ps.viewheight;
    VectorCopy(cl.snap.ps.viewangles, ang);
}

static void DE_CurrentCamera(vec3_t org, vec3_t ang, float *fov)
{
    if (de.freecam) {
        VectorCopy(de.camOrg, org);
        VectorCopy(de.camAng, ang);
    } else {
        DE_PlayerEye(org, ang);
    }
    *fov = demo_fov->value;
}

/*
==================
quaternion maths for the path
==================
*/
static void DE_AnglesToQuat(const vec3_t ang, float q[4])
{
    vec3_t ax[3];
    float  m[3][3], tr, s;
    int    r, c;

    AnglesToAxis(ang, ax);
    for (r = 0; r < 3; r++) {
        for (c = 0; c < 3; c++) {
            m[r][c] = ax[c][r]; // columns are forward / left / up
        }
    }
    tr = m[0][0] + m[1][1] + m[2][2];
    if (tr > 0) {
        s    = sqrt(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s;
        q[0] = (m[2][1] - m[1][2]) / s;
        q[1] = (m[0][2] - m[2][0]) / s;
        q[2] = (m[1][0] - m[0][1]) / s;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        s    = sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        q[3] = (m[2][1] - m[1][2]) / s;
        q[0] = 0.25f * s;
        q[1] = (m[0][1] + m[1][0]) / s;
        q[2] = (m[0][2] + m[2][0]) / s;
    } else if (m[1][1] > m[2][2]) {
        s    = sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        q[3] = (m[0][2] - m[2][0]) / s;
        q[0] = (m[0][1] + m[1][0]) / s;
        q[1] = 0.25f * s;
        q[2] = (m[1][2] + m[2][1]) / s;
    } else {
        s    = sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
        q[3] = (m[1][0] - m[0][1]) / s;
        q[0] = (m[0][2] + m[2][0]) / s;
        q[1] = (m[1][2] + m[2][1]) / s;
        q[2] = 0.25f * s;
    }
}

static void DE_QuatToAngles(float q[4], vec3_t ang)
{
    float  x = q[0], y = q[1], z = q[2], w = q[3];
    float  m[3][3];
    vec3_t fwd, up, r0, u0, a0;
    float  len = sqrt(x * x + y * y + z * z + w * w);

    if (len < 1e-6f) {
        VectorClear(ang);
        return;
    }
    x /= len;
    y /= len;
    z /= len;
    w /= len;
    m[0][0] = 1 - 2 * (y * y + z * z);
    m[0][1] = 2 * (x * y - z * w);
    m[0][2] = 2 * (x * z + y * w);
    m[1][0] = 2 * (x * y + z * w);
    m[1][1] = 1 - 2 * (x * x + z * z);
    m[1][2] = 2 * (y * z - x * w);
    m[2][0] = 2 * (x * z - y * w);
    m[2][1] = 2 * (y * z + x * w);
    m[2][2] = 1 - 2 * (x * x + y * y);

    fwd[0] = m[0][0];
    fwd[1] = m[1][0];
    fwd[2] = m[2][0];
    up[0]  = m[0][2];
    up[1]  = m[1][2];
    up[2]  = m[2][2];
    vectoangles(fwd, ang);
    VectorSet(a0, ang[PITCH], ang[YAW], 0);
    AngleVectors(a0, NULL, r0, u0);
    ang[ROLL]  = RAD2DEG(atan2(DotProduct(up, r0), DotProduct(up, u0)));
    ang[PITCH] = AngleNormalize180(ang[PITCH]);
    ang[YAW]   = AngleNormalize180(ang[YAW]);
}

// cubic Hermite with time-scaled tangents
static float DE_Hermite(float p0, float m0, float p1, float m1, float u, float dt)
{
    float u2 = u * u, u3 = u2 * u;
    return (2 * u3 - 3 * u2 + 1) * p0 + (u3 - 2 * u2 + u) * dt * m0 + (-2 * u3 + 3 * u2) * p1 + (u3 - u2) * dt * m1;
}

// the moment waypoint i is reached on the clock a path PLAYS on. The timeline and every jump use de.wp[i].time itself
static float DE_WpTime(int i)
{
    if (de.pathRealtime) {
        float seg = demo_pathSegTime->value > 0.1f ? demo_pathSegTime->value : 0.1f;
        return i * seg * 1000.0f;
    }
    return (float)de.wp[i].time;
}

// 8 channels: org xyz, quat xyzw, fov
static void DE_WpChannels(int i, float out[8], const float *prevQuat)
{
    float q[4];
    DE_AnglesToQuat(de.wp[i].ang, q);
    if (prevQuat && (q[0] * prevQuat[0] + q[1] * prevQuat[1] + q[2] * prevQuat[2] + q[3] * prevQuat[3]) < 0) {
        q[0] = -q[0];
        q[1] = -q[1];
        q[2] = -q[2];
        q[3] = -q[3];
    }
    out[0] = de.wp[i].org[0];
    out[1] = de.wp[i].org[1];
    out[2] = de.wp[i].org[2];
    out[3] = q[0];
    out[4] = q[1];
    out[5] = q[2];
    out[6] = q[3];
    out[7] = de.wp[i].fov;
}

static qboolean DE_EvalPath(float t, vec3_t org, vec3_t ang, float *fov)
{
    static float ch[DE_MAX_WP][8];
    float        m0[8], m1[8], res[8], q[4];
    int          i, k, n = de.numWp;
    float        t0, t1, u, dt;

    if (n <= 0) {
        return qfalse;
    }
    for (i = 0; i < n; i++) {
        DE_WpChannels(i, ch[i], i ? &ch[i - 1][3] : NULL);
    }
    if (n == 1 || t <= DE_WpTime(0)) {
        i = 0;
        memcpy(res, ch[0], sizeof(res));
    } else if (t >= DE_WpTime(n - 1)) {
        memcpy(res, ch[n - 1], sizeof(res));
    } else {
        for (i = 0; i < n - 2 && t >= DE_WpTime(i + 1); i++) {
        }
        t0 = DE_WpTime(i);
        t1 = DE_WpTime(i + 1);
        dt = t1 - t0;
        if (dt < 1.0f) {
            dt = 1.0f;
        }
        u = (t - t0) / dt;
        for (k = 0; k < 8; k++) {
            // zero velocity at the two ends (ease in / ease out), Catmull-Rom style tangents inside
            m0[k] = (i > 0) ? (ch[i + 1][k] - ch[i - 1][k]) / (DE_WpTime(i + 1) - DE_WpTime(i - 1) + 0.001f) : 0.0f;
            m1[k] = (i + 2 < n) ? (ch[i + 2][k] - ch[i][k]) / (DE_WpTime(i + 2) - DE_WpTime(i) + 0.001f) : 0.0f;
            res[k] = DE_Hermite(ch[i][k], m0[k], ch[i + 1][k], m1[k], u, dt);
        }
    }
    VectorCopy(res, org);
    q[0] = res[3];
    q[1] = res[4];
    q[2] = res[5];
    q[3] = res[6];
    DE_QuatToAngles(q, ang);
    *fov = res[7];
    return qtrue;
}

/*
HZM coop [bug-14616] "sometimes all the waypoints get put at the start". Two waypoints less than 50 ms apart used to switch the
WHOLE path to the timed mode by themselves, and the timeline then drew every marker at i x demo_pathSegTime from the
start of the demo, with no word about it and no way to drag them. Now the timeline always shows the stored times, the timed
path is on only when asked for (demo_path timed, F1 > Path; `timed` in the .cam file), and without it a waypoint that would land
on another one goes the shortest step later that keeps them apart.
*/
#define DE_WP_GAP 50

static int TL_TotalMs(void);
static void PE_CamLoaded(void);

static qboolean DE_WpTimeFree(int t, int skip)
{
    int i;
    for (i = 0; i < de.numWp; i++) {
        if (i != skip && abs(de.wp[i].time - t) < DE_WP_GAP) {
            return qfalse;
        }
    }
    return qtrue;
}

// the first free moment at or after t (before it at the very end of the demo); skip: the waypoint being moved
static int DE_FreeWpTime(int t, int skip)
{
    int i, best = -1, end = TL_TotalMs(), k;

    if (de.pathRealtime || DE_WpTimeFree(t, skip)) {
        return t;
    }
    for (i = 0; i < de.numWp; i++) {
        k = de.wp[i].time + DE_WP_GAP;
        if (i != skip && k > t && k <= end && DE_WpTimeFree(k, skip) && (best < 0 || k < best)) {
            best = k;
        }
    }
    if (best >= 0) {
        return best;
    }
    for (i = 0; i < de.numWp; i++) {
        k = de.wp[i].time - DE_WP_GAP;
        if (i != skip && k < t && k >= 0 && DE_WpTimeFree(k, skip) && k > best) {
            best = k;
        }
    }
    return best >= 0 ? best : t;
}

// waypoints that share a moment (a path from an older version, or one that was timed): later ones step aside
static qboolean DE_SpreadWps(void)
{
    qboolean moved = qfalse;
    int      i;
    for (i = 1; i < de.numWp; i++) {
        if (de.wp[i].time < de.wp[i - 1].time + DE_WP_GAP) {
            de.wp[i].time = de.wp[i - 1].time + DE_WP_GAP;
            moved         = qtrue;
        }
    }
    return moved;
}

/*
==================
speed ramps: each waypoint can carry a playback speed (demo_waypoint speed). While the path plays, the
demo clock runs at demo_speed x the ramp, eased (smoothstep) from one waypoint's speed to the next - so
0.25x at a blast and 1x either side slows in, holds, and speeds back up without a jolt.
==================
*/
static float DE_WpSpeed(int i)
{
    float s = de.wp[i].speed;
    return s > 0.01f ? s : 1.0f;
}

static float DE_PathRate(float t)
{
    int   i, n = de.numWp;
    float t0, t1, u;

    if (n <= 0) {
        return 1.0f;
    }
    if (n == 1 || t <= DE_WpTime(0)) {
        return DE_WpSpeed(0);
    }
    if (t >= DE_WpTime(n - 1)) {
        return DE_WpSpeed(n - 1);
    }
    for (i = 0; i < n - 2 && t >= DE_WpTime(i + 1); i++) {
    }
    t0 = DE_WpTime(i);
    t1 = DE_WpTime(i + 1);
    u  = (t1 - t0) > 1.0f ? (t - t0) / (t1 - t0) : 1.0f;
    if (u < 0) {
        u = 0;
    } else if (u > 1) {
        u = 1;
    }
    u = u * u * (3.0f - 2.0f * u);
    return DE_WpSpeed(i) + (DE_WpSpeed(i + 1) - DE_WpSpeed(i)) * u;
}

/*
==================
aim locks: while a path plays the camera can keep a player (follow) or a fixed point (look at) in the
centre of the shot; the path still moves it. The player's position is interpolated between the two
snapshots either side of the demo clock, so the aim glides instead of stepping at the server's rate.
==================
*/
static qboolean DE_SnapPlayerPos(const clSnapshot_t *sn, int slot, vec3_t out)
{
    int k;

    if (!sn->valid) {
        return qfalse;
    }
    if (sn->ps.clientNum == slot) {
        VectorCopy(sn->ps.origin, out);
        out[2] += sn->ps.viewheight > 0 ? sn->ps.viewheight - 12.0f : 44.0f; // the face, not the eye
        return qtrue;
    }
    if (cl.parseEntitiesNum - sn->parseEntitiesNum > MAX_PARSE_ENTITIES - sn->numEntities) {
        return qfalse; // the ring has moved on past this snapshot's entities
    }
    for (k = 0; k < sn->numEntities; k++) {
        entityState_t *es = &cl.parseEntities[(sn->parseEntitiesNum + k) & (MAX_PARSE_ENTITIES - 1)];
        if (es->number == slot) {
            VectorCopy(es->origin, out);
            out[2] += 50.0f;
            return qtrue;
        }
    }
    return qfalse;
}

static qboolean DE_FollowTarget(int slot, double t, vec3_t out)
{
    const clSnapshot_t *a = NULL, *b = NULL;
    vec3_t              pa, pb;
    int                 i;

    // the newest snapshot at or before t, and the oldest one after it, among the last few read
    for (i = 0; i < 8; i++) {
        const clSnapshot_t *sn = &cl.snapshots[(cl.snap.messageNum - i) & PACKET_MASK];
        if (!sn->valid || sn->messageNum != cl.snap.messageNum - i) {
            break;
        }
        if (sn->serverTime > t) {
            b = sn;
        } else {
            a = sn;
            break;
        }
    }
    if (a && b && DE_SnapPlayerPos(a, slot, pa) && DE_SnapPlayerPos(b, slot, pb)
        && b->serverTime > a->serverTime) {
        float f = (float)((t - a->serverTime) / (double)(b->serverTime - a->serverTime));
        if (Distance(pa, pb) > 256.0f) {
            f = 1.0f; // a respawn or teleport: no slide across the map
        }
        out[0] = pa[0] + (pb[0] - pa[0]) * f;
        out[1] = pa[1] + (pb[1] - pa[1]) * f;
        out[2] = pa[2] + (pb[2] - pa[2]) * f;
        return qtrue;
    }
    if (a && DE_SnapPlayerPos(a, slot, out)) {
        return qtrue;
    }
    if (b && DE_SnapPlayerPos(b, slot, out)) {
        return qtrue;
    }
    return DE_SnapPlayerPos(&cl.snap, slot, out);
}

// HZM coop [demo-fx] the depth of field's focus point: what a playing path's aim lock keeps centred (a followed player's
// face, a look-at point). qfalse = none (the renderer then focuses on the nearest thing around the screen centre)
qboolean CL_DemoEd_FocusPoint(vec3_t out)
{
    if (!CL_DemoEd_Enabled() || !de.started || !de.pathPlaying) {
        return qfalse;
    }
    if (de.lockMode == DE_LOCK_FOLLOW) {
        return DE_FollowTarget(de.lockSlot, de.demoTime, out);
    }
    if (de.lockMode == DE_LOCK_POINT) {
        VectorCopy(de.lockPoint, out);
        return qtrue;
    }
    return qfalse;
}

static void DE_ApplyLock(void)
{
    vec3_t tgt, d, ang;

    if (de.lockMode == DE_LOCK_FOLLOW) {
        if (!DE_FollowTarget(de.lockSlot, de.demoTime, tgt)) {
            return; // not in this snapshot (out of the recorder's view): keep the path's own aim
        }
    } else if (de.lockMode == DE_LOCK_POINT) {
        VectorCopy(de.lockPoint, tgt);
    } else {
        return;
    }
    VectorSubtract(tgt, de.camOrg, d);
    if (VectorLength(d) < 1.0f) {
        return;
    }
    vectoangles(d, ang);
    de.camAng[PITCH] = AngleNormalize180(ang[PITCH]);
    de.camAng[YAW]   = AngleNormalize180(ang[YAW]);
    // roll stays the path's own
}

/*
==================
name aliases (inside the configstrings)
==================
*/
static void DE_CleanName(const char *in, char *out, int size)
{
    int j = 0;
    for (; *in && j < size - 1; in++) {
        if (*in == '\\' || *in == '"' || *in == ';' || (unsigned char)*in < 32) {
            continue;
        }
        out[j++] = *in;
    }
    out[j] = 0;
}

// incoming configstring: remember the recorded name, return the string to store (alias applied)
// HZM coop [v1.10.59] weather / time of day (the WX block, after the path editing)
static const char *WX_Filter(int index, const char *s);
static qboolean    ST_HoldForCard(void); // [v1.10.59] the stats end card
static void        FW_Apply(float dtSec);                // [v1.10.59] follow anything
static void        FW_Reset(void);
static qboolean    DC_Frame(void); // [v1.10.60] the death camera (bug-10392)
static qboolean    DC_Active(void);
static double      SB_Rate(void);                        // [v1.10.62] the speed curve
static qboolean    SB_BulletFrame(int dt);               // [v1.10.62] bullet time: qtrue = the clock stands still
static void        SB_BulletCheck(double before);
static void        SB_BulletCamera(void);
static qboolean    SB_BulletActive(void);
static void        SB_Frame(void);
static qboolean    SB_Key(int key, qboolean down);
static qboolean    TS_DrawMode(void);                    // [v1.10.62] the telestrator
static qboolean    TS_Mouse(int key, qboolean down);
static void        TS_Draw(void);
static qboolean    TS_LabelPending(void);
static void        TS_LabelDone(const char *text);
static void        TS_Frame(void);
static void        TR_Reset(void);                       // [v1.10.62] trails / heatmap
static void        TR_Sample(int slot);
static void        TR_Draw(void);
static void        AR_Start(void);                       // [v1.10.62] the auto highlight reel
static void        AR_Frame(void);
static void        AR_NoteHeadshot(void);
static void        AR_NoteEnemyDeath(float dist);
static void        DC_Reset(void);
static qboolean    FW_PickAt(float x, float y);
static void        WX_Raw(qboolean recorded);

const char *CL_DemoEd_FilterConfigstring(int index, const char *s)
{
    static char buf[MAX_INFO_STRING];
    int         slot;

    if (clc.demoplaying) {
        const char *w = WX_Filter(index, s);
        if (w != s) {
            return w;
        }
    }

    if (!clc.demoplaying || index < CS_PLAYERS || index >= CS_PLAYERS + MAX_CLIENTS) {
        return s;
    }
    slot = index - CS_PLAYERS;
    if (s[0]) {
        Q_strncpyz(de.origName[slot], Info_ValueForKey(s, "name"), sizeof(de.origName[slot]));
    } else {
        de.origName[slot][0] = 0;
    }
    if (!de.alias[slot][0] || !s[0] || strlen(s) >= sizeof(buf) - MAX_NAME_LENGTH) {
        return s;
    }
    Q_strncpyz(buf, s, sizeof(buf));
    Info_SetValueForKey(buf, "name", de.alias[slot]);
    return buf;
}

static const char *DE_CS(int index)
{
    return cl.gameState.stringData + cl.gameState.stringOffsets[index];
}

// re-store one player slot's configstring with its alias (or the recorded name)
static void DE_ApplyAlias(int slot, qboolean notifyCgame)
{
    char        buf[MAX_INFO_STRING];
    int         index = CS_PLAYERS + slot;
    const char *cur   = DE_CS(index);

    if (!cur[0] || strlen(cur) >= sizeof(buf) - MAX_NAME_LENGTH) {
        return;
    }
    Q_strncpyz(buf, cur, sizeof(buf));
    Info_SetValueForKey(buf, "name", de.alias[slot][0] ? de.alias[slot] : de.origName[slot]);
    if (strcmp(buf, cur)) {
        // CL_ConfigstringModified runs the filter, which would overwrite origName with the alias: keep it
        char keep[MAX_NAME_LENGTH];
        Q_strncpyz(keep, de.origName[slot], sizeof(keep));
        CL_ConfigstringModified(index, buf);
        Q_strncpyz(de.origName[slot], keep, sizeof(de.origName[slot]));
        if (notifyCgame && cls.cgameStarted) {
            Cmd_ExecuteString(va("demoed_cs %d\n", index));
        }
    }
}

// the gamestate strings are raw recorded ones: read the names, then apply aliases
static void DE_ApplyAllAliasesRaw(qboolean notifyCgame)
{
    int i;
    for (i = 0; i < MAX_CLIENTS; i++) {
        const char *cur = DE_CS(CS_PLAYERS + i);
        if (cur[0]) {
            Q_strncpyz(de.origName[i], Info_ValueForKey(cur, "name"), sizeof(de.origName[i]));
        } else {
            de.origName[i][0] = 0;
        }
        if (de.alias[i][0]) {
            DE_ApplyAlias(i, notifyCgame);
        }
    }
}

/*
==================
files: demos/cameras/<demo>.cam and .names
==================
*/
static void DE_SetBaseName(void)
{
    char *p;
    Q_strncpyz(de.baseName, clc.demoName, sizeof(de.baseName));
    p = strstr(de.baseName, ".dm_");
    if (!p) {
        p = strstr(de.baseName, ".DM_");
    }
    if (p) {
        *p = 0;
    }
    for (p = de.baseName; *p; p++) {
        if (*p == '\\') {
            *p = '/';
        }
    }
}

static void DE_SaveCam(void)
{
    fileHandle_t f;
    int          i;

    if (!de.baseName[0]) {
        return;
    }
    f = FS_FOpenFileWrite(va("demos/cameras/%s.cam", de.baseName));
    if (!f) {
        Com_Printf("Demo editor: could not write demos/cameras/%s.cam\n", de.baseName);
        return;
    }
    // v2 adds the waypoint speed (older builds skip the extra field) and the aim lock line
    FS_Printf(f, "// HZM demo camera path v2 - wp <time_ms> <x> <y> <z> <pitch> <yaw> <roll> <fov> <speed>\n");
    FS_Printf(f, "fov %g\n", demo_fov->value);
    FS_Printf(f, "timed %d\n", de.pathRealtime ? 1 : 0); // [bug-14616] older builds skip the line
    for (i = 0; i < de.numWp; i++) {
        deWaypoint_t *w = &de.wp[i];
        FS_Printf(
            f, "wp %d %.2f %.2f %.2f %.3f %.3f %.3f %.2f %g\n", w->time, w->org[0], w->org[1], w->org[2],
            w->ang[0], w->ang[1], w->ang[2], w->fov, DE_WpSpeed(i)
        );
    }
    if (de.lockMode == DE_LOCK_FOLLOW) {
        FS_Printf(f, "lock follow %d\n", de.lockSlot);
    } else if (de.lockMode == DE_LOCK_POINT) {
        FS_Printf(f, "lock point %.1f %.1f %.1f\n", de.lockPoint[0], de.lockPoint[1], de.lockPoint[2]);
    }
    FS_FCloseFile(f);
}

static void DE_LoadCam(void)
{
    char *buf;
    char *p, *tok;
    int   len;

    int   timed = -1;

    de.numWp        = 0;
    de.pathRealtime = qfalse;
    de.lockMode     = DE_LOCK_OFF;
    if (!de.baseName[0]) {
        return;
    }
    len = FS_ReadFile(va("demos/cameras/%s.cam", de.baseName), (void **)&buf);
    if (len <= 0 || !buf) {
        return;
    }
    p = buf;
    while (1) {
        tok = COM_ParseExt(&p, qtrue);
        if (!tok[0]) {
            break;
        }
        if (!Q_stricmp(tok, "fov")) {
            Cvar_Set("demo_fov", COM_ParseExt(&p, qfalse));
        } else if (!Q_stricmp(tok, "timed")) {
            timed = atoi(COM_ParseExt(&p, qfalse));
        } else if (!Q_stricmp(tok, "wp") && de.numWp < DE_MAX_WP) {
            deWaypoint_t *w = &de.wp[de.numWp];
            int           k;
            w->time         = atoi(COM_ParseExt(&p, qfalse)); // display ms (v1 files: identical for a one-level demo)
            for (k = 0; k < 3; k++) {
                w->org[k] = atof(COM_ParseExt(&p, qfalse));
            }
            for (k = 0; k < 3; k++) {
                w->ang[k] = atof(COM_ParseExt(&p, qfalse));
            }
            tok    = COM_ParseExt(&p, qfalse);
            w->fov = tok[0] ? atof(tok) : demo_fov->value;
            if (w->fov < 10 || w->fov > 160) {
                w->fov = 90;
            }
            // the speed is optional (v1 files end the line at the fov): only read it when this same line has
            // another word. COM_ParseExt would step over the newline first, and SkipRestOfLine below would then
            // throw the NEXT waypoint away - or, on the last line, run off the end of the text (bug-10356)
            {
                const char *q = p;
                while (q && (*q == ' ' || *q == '\t')) {
                    q++;
                }
                tok = (q && *q && *q != '\n' && *q != '\r') ? COM_ParseExt(&p, qfalse) : (char *)"";
            }
            w->speed = tok[0] ? atof(tok) : 1.0f; // v1 files: 1x everywhere
            if (w->speed < 0.05f || w->speed > 16.0f) {
                w->speed = 1.0f;
            }
            de.numWp++;
        } else if (!Q_stricmp(tok, "lock")) {
            int k;
            tok = COM_ParseExt(&p, qfalse);
            if (!Q_stricmp(tok, "follow")) {
                de.lockMode = DE_LOCK_FOLLOW;
                de.lockSlot = atoi(COM_ParseExt(&p, qfalse));
            } else if (!Q_stricmp(tok, "point")) {
                de.lockMode = DE_LOCK_POINT;
                for (k = 0; k < 3; k++) {
                    de.lockPoint[k] = atof(COM_ParseExt(&p, qfalse));
                }
            }
        }
        SkipRestOfLine(&p);
    }
    FS_FreeFile(buf);
    if (timed < 0 && de.numWp > 1) {
        // from before the line was written: a path that is all one moment was meant to be timed, one that has times was not
        int i;
        for (i = 1, timed = 1; i < de.numWp; i++) {
            if (de.wp[i].time - de.wp[i - 1].time >= DE_WP_GAP) {
                timed = 0;
            }
        }
    }
    de.pathRealtime = timed > 0 ? qtrue : qfalse;
    if (!de.pathRealtime && DE_SpreadWps()) {
        Com_Printf("Demo editor: waypoints that shared a moment were set %.2f s apart\n", DE_WP_GAP / 1000.0f);
    }
    PE_CamLoaded();
    if (de.numWp) {
        Com_Printf("Demo editor: loaded %d waypoint(s) from demos/cameras/%s.cam\n", de.numWp, de.baseName);
    }
}

static void DE_SaveNames(void)
{
    fileHandle_t f;
    int          i, n = 0;

    if (!de.baseName[0]) {
        return;
    }
    for (i = 0; i < MAX_CLIENTS; i++) {
        n += de.alias[i][0] ? 1 : 0;
    }
    f = FS_FOpenFileWrite(va("demos/cameras/%s.names", de.baseName));
    if (!f) {
        Com_Printf("Demo editor: could not write demos/cameras/%s.names\n", de.baseName);
        return;
    }
    FS_Printf(f, "// HZM demo name aliases v1 - <slot> \"<name>\"\n");
    for (i = 0; i < MAX_CLIENTS; i++) {
        if (de.alias[i][0]) {
            FS_Printf(f, "%d \"%s\"\n", i, de.alias[i]);
        }
    }
    FS_FCloseFile(f);
    (void)n;
}

static void DE_LoadNames(void)
{
    char *buf, *p, *tok;
    int   len, slot;

    memset(de.alias, 0, sizeof(de.alias));
    if (!de.baseName[0]) {
        return;
    }
    len = FS_ReadFile(va("demos/cameras/%s.names", de.baseName), (void **)&buf);
    if (len <= 0 || !buf) {
        return;
    }
    p = buf;
    while (1) {
        tok = COM_ParseExt(&p, qtrue);
        if (!tok[0]) {
            break;
        }
        slot = atoi(tok);
        tok  = COM_ParseExt(&p, qfalse);
        if (slot >= 0 && slot < MAX_CLIENTS && tok[0]) {
            DE_CleanName(tok, de.alias[slot], sizeof(de.alias[slot]));
        }
        SkipRestOfLine(&p);
    }
    FS_FreeFile(buf);
}

/*
==================
HEAD ICONS / PLAYER NAMES [bug-14726]

Two rows of the F1 menu (Overlays; Shift+1, Shift+2): the markers the cgame draws at a character and the player names, each
shown or hidden. They hold in every camera and HUD mode and in whatever is made from the playback, only take away (a HUD mode
that hides them already still does), and never act outside a demo (cg_demoedit.c). Saved in demos/cameras/<demo>.vis, read
before the first frame, so a reopened film is clean from its start.
==================
*/
static void        DE_Toast(const char *fmt, ...);
static const char *s_visCvar[2]  = {"demo_showIcons", "demo_showNames"};
static const char *s_visLabel[2] = {"HEAD ICONS", "PLAYER NAMES"};

static void DE_SaveVis(const char *base)
{
    fileHandle_t f;
    const char  *path = va("demos/cameras/%s.vis", base);
    const char  *line = va("%d %d\n", Cvar_VariableIntegerValue(s_visCvar[0]), Cvar_VariableIntegerValue(s_visCvar[1]));

    if (!base[0]) {
        return;
    }
    f = FS_FOpenFileWrite(path);
    if (!f) {
        Com_Printf("Demo editor: could not write %s\n", path);
        return;
    }
    FS_Write(line, strlen(line), f);
    FS_FCloseFile(f);
}

static void DE_LoadVis(void)
{
    char *buf = NULL;
    int   a = 1, b = 1;

    if (de.baseName[0] && FS_ReadFile(va("demos/cameras/%s.vis", de.baseName), (void **)&buf) > 0 && buf) {
        sscanf(buf, "%d %d", &a, &b);
        FS_FreeFile(buf);
    }
    Cvar_Set(s_visCvar[0], a ? "1" : "0");
    Cvar_Set(s_visCvar[1], b ? "1" : "0");
}

// a clip saved from this demo starts with the same choice
void CL_DemoEd_ClipSaved(const char *name)
{
    if (!Cvar_VariableIntegerValue(s_visCvar[0]) || !Cvar_VariableIntegerValue(s_visCvar[1])) {
        DE_SaveVis(name);
    } else {
        FS_HomeRemove(va("demos/cameras/%s.vis", name)); // an older clip of this name
    }
}

static void DE_SetVis(int n, int on)
{
    Cvar_Set(s_visCvar[n], on ? "1" : "0");
    DE_SaveVis(de.baseName);
    DE_Toast("%s   %s", s_visLabel[n], on ? "show" : "hide");
}

// demo_show <icons | names> [0 | 1]
static void DE_Show_f(void)
{
    int n = !Q_stricmp(Cmd_Argv(1), "icons") ? 0 : !Q_stricmp(Cmd_Argv(1), "names") ? 1 : -1;

    if (n < 0) {
        Com_Printf("demo_show <icons|names> [0|1]   (Shift+1, Shift+2 during a demo)\n");
        return;
    }
    if (!DE_Ready()) {
        return;
    }
    DE_SetVis(n, Cmd_Argc() > 2 ? atoi(Cmd_Argv(2)) : !Cvar_VariableIntegerValue(s_visCvar[n]));
}

/*
==================
lifecycle
==================
*/
static void DE_StuffResetAll(void);
static void DE_StuffForget(void);

void CL_DemoEd_Reset(void)
{
    DC_Reset(); // [v1.10.60]
    FW_Reset(); // HZM coop [v1.10.59] follow anything: entity numbers belong to one demo play
    DE_TacticalOff();   // HZM coop [film room] give the near clip plane back
    DE_StuffResetAll(); // give back what the demo's stufftexts changed
    // keep the rewind buffers allocated, drop everything per-demo
    memset(&de, 0, sizeof(de));
    de.speed = 1.0f;
    TL_ResetInput();
    DE_Reset57(); // HZM coop [v1.10.57] director off, menu closed
    if (demo_cam) {
        Cvar_Set("demo_cam", "");
        Cvar_Set("demo_status", "");
        Cvar_Set("demo_playing", "0");
        if ((s_hudMode == 1 || s_hudMode == 3) && !s_pend.active) { // a seek's demo restart keeps them
            s_hudMode = 0; // names only and clean shot are demo modes (no viewmodel would follow into play)
            Cvar_Set("demo_hud", "0");
        }
    }
}

// called at the end of CL_ParseGamestate: the file now sits on the first message after it
void CL_DemoEd_GamestateParsed(void)
{
    if (!clc.demoplaying || !clc.demofile) {
        return;
    }
    Cvar_Set("demo_playing", "1");
    DE_CpLevelStart(de.gamestates == 0); // checkpoints: a new demo drops them, a restart of the SAME one keeps them
    if (de.gamestates++ > 0) {
        // a level change inside the demo: a new segment. The clock carries on from the old level's last
        // snapshot; the new level's first snapshot re-anchors it (CL_DemoEd_SetTime)
        if (de.started) {
            de.segBase += (int)(de.lastSnapTime - de.firstSnapTime) + 50; // one snapshot between levels (DE_SegStartGap)
        }
        de.segIndex++;
        DE_StuffForget(); // the remembered originals belong to the old level
        de.started    = qfalse;
        de.atEnd      = qfalse;
        de.pathPlaying = qfalse;
        de.freecam     = qfalse; // the old level's camera spot means nothing in the new one
        Com_Printf(
            "Demo editor: level %d of this demo starts at %.1f s - loading it (the keypad waits until it is up)\n",
            de.segIndex + 1, de.segBase / 1000.0f
        );
    } else {
        DE_SetBaseName();
    }
    {
        // this level's rewind point
        de.rewindOffset = FS_FTell(clc.demofile);
        de.rewindCmdSeq = clc.serverCommandSequence;
        de_rewindGS     = cl.gameState; // raw recorded strings
        memcpy(de_rewindBaselines, cl.entityBaselines, sizeof(de_rewindBaselines));
        de.haveRewind = qtrue;
        if (de.gamestates == 1) {
            DE_LoadNames();
            DE_LoadVis();
        }
    }
    DE_ApplyAllAliasesRaw(qfalse); // the cgame is not up yet: it reads them in CG_Init
    WX_Raw(qtrue);                 // [v1.10.59] the weather override on the recorded strings
}

/*
==================
seeking
==================
*/

/*
==================
server-stuffed client state across seeks

The server sets a lot of per-client state by stufftext ("set coop_dbnoView 1" = the downed haze, storm,
map grade, suppression, HUD toggles ...). Played forward, a demo runs them; a seek skips them, and a
rewind never undoes them - seek back past a DBNO and the first-person view kept the bleed-out haze.
So: the value a cvar had before the demo first set it is remembered (per level), a rewind restores
those, and the stufftexts a seek runs over are replayed (last value per cvar). Only plain `set` of the
mod's own cvars (coop_*, r_pp*, cg_*) - never seta (that would write the player's config) and nothing
else, whatever the demo file says.
==================
*/
#define DE_MAX_STUFF 128
typedef struct {
    char name[64];
    char val[160];
} deStuff_t;
static deStuff_t s_stuffOrig[DE_MAX_STUFF];
static int       s_numStuffOrig;
static deStuff_t s_stuffPend[DE_MAX_STUFF];
static int       s_numStuffPend;

static qboolean DE_StuffCvarOk(const char *n)
{
    return (!Q_stricmpn(n, "coop_", 5) || !Q_stricmpn(n, "r_pp", 4) || !Q_stricmpn(n, "cg_", 3)) ? qtrue : qfalse;
}

// one word of a console line: quoted or bare; returns the position after it
static const char *DE_Word(const char *p, char *out, int size)
{
    int n = 0;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p == '"') {
        p++;
        while (*p && *p != '"' && n < size - 1) {
            out[n++] = *p++;
        }
        if (*p == '"') {
            p++;
        }
    } else {
        while (*p && *p != ' ' && *p != '\t' && *p != ';' && *p != '\n' && n < size - 1) {
            out[n++] = *p++;
        }
    }
    out[n] = 0;
    return p;
}

static void DE_StuffRemember(const char *name)
{
    int i;
    for (i = 0; i < s_numStuffOrig; i++) {
        if (!Q_stricmp(s_stuffOrig[i].name, name)) {
            return;
        }
    }
    if (s_numStuffOrig < DE_MAX_STUFF) {
        Q_strncpyz(s_stuffOrig[s_numStuffOrig].name, name, sizeof(s_stuffOrig[0].name));
        Q_strncpyz(s_stuffOrig[s_numStuffOrig].val, Cvar_VariableString(name), sizeof(s_stuffOrig[0].val));
        s_numStuffOrig++;
    }
}

static void DE_StuffPend(const char *name, const char *val)
{
    int i;
    for (i = 0; i < s_numStuffPend; i++) {
        if (!Q_stricmp(s_stuffPend[i].name, name)) {
            Q_strncpyz(s_stuffPend[i].val, val, sizeof(s_stuffPend[0].val));
            return;
        }
    }
    if (s_numStuffPend < DE_MAX_STUFF) {
        Q_strncpyz(s_stuffPend[s_numStuffPend].name, name, sizeof(s_stuffPend[0].name));
        Q_strncpyz(s_stuffPend[s_numStuffPend].val, val, sizeof(s_stuffPend[0].val));
        s_numStuffPend++;
    }
}

// walk the `set name value` statements of a stufftext body; remember originals, and queue when pending
static void DE_StuffScan(const char *text, qboolean pend)
{
    char        w[64], name[64], val[160];
    const char *p = text;

    while (p && *p) {
        p = DE_Word(p, w, sizeof(w));
        if (!Q_stricmp(w, "set")) {
            p = DE_Word(p, name, sizeof(name));
            p = DE_Word(p, val, sizeof(val));
            if (name[0] && DE_StuffCvarOk(name)) {
                DE_StuffRemember(name);
                if (pend) {
                    DE_StuffPend(name, val);
                }
            }
        }
        // on to the next statement
        while (*p && *p != ';' && *p != '\n') {
            p++;
        }
        while (*p == ';' || *p == '\n') {
            p++;
        }
    }
}

// a stufftext that normal playback is about to run (CL_GetServerCommand): remember what it changes
void CL_DemoEd_NoteStuff(const char *text)
{
    if (CL_DemoEd_Enabled() && text) {
        DE_StuffScan(text, qfalse);
    }
}

// the stufftext inside a raw server command string ("stufftext \"...\""), for the seek loop
static void DE_StuffFromCommand(const char *s)
{
    char body[1024];
    if (Q_stricmpn(s, "stufftext", 9)) {
        return;
    }
    DE_Word(s + 9, body, sizeof(body));
    DE_StuffScan(body, qtrue);
}

static void DE_StuffRestoreOriginals(void)
{
    int i;
    for (i = 0; i < s_numStuffOrig; i++) {
        Cvar_Set(s_stuffOrig[i].name, s_stuffOrig[i].val);
    }
}

static void DE_StuffForget(void)
{
    s_numStuffOrig = 0;
    s_numStuffPend = 0;
}

static void DE_StuffResetAll(void)
{
    DE_StuffRestoreOriginals();
    s_numStuffOrig = 0;
    s_numStuffPend = 0;
}

static void DE_StuffApplyPending(void)
{
    int i;
    for (i = 0; i < s_numStuffPend; i++) {
        Cvar_Set(s_stuffPend[i].name, s_stuffPend[i].val);
    }
    s_numStuffPend = 0;
}

static void DE_ApplySeekCommands(int from)
{
    int         n;
    const char *s;

    for (n = from + 1; n <= clc.serverCommandSequence; n++) {
        if (n <= clc.serverCommandSequence - MAX_RELIABLE_COMMANDS) {
            continue;
        }
        s = clc.serverCommands[n & (MAX_RELIABLE_COMMANDS - 1)];
        DE_StuffFromCommand(s);
        if (!strncmp(s, "cs ", 3) || !strncmp(s, "bcs", 3)) {
            CL_GetServerCommand(n, qfalse); // stores the configstring (bcs pieces reassembled there)
        }
        clc.lastExecutedServerCommand = n;
    }
}

static void DE_SeekTo(int target);

// the gap the clock puts between two levels (one snapshot)
static int DE_SegStartGap(void)
{
    return 50;
}

static void DE_Pend(int displayMs, qboolean restart)
{
    s_pend.active    = qtrue;
    s_pend.displayMs = displayMs < 0 ? 0 : displayMs;
    s_pend.freecam   = qfalse; // a waiting seek always lands in another level: the old camera spot means nothing there
    s_pend.paused    = de.paused;
    s_pend.speed     = de.speed > 0 ? de.speed : 1.0f;
    VectorCopy(de.camOrg, s_pend.camOrg);
    VectorCopy(de.camAng, s_pend.camAng);
    Q_strncpyz(s_pend.demo, clc.demoName, sizeof(s_pend.demo));
    if (restart) {
        if (s_reloadQueued) {
            return; // already reloading: the new target is in s_pend, nothing to queue again
        }
        s_reloadQueued = qtrue;
        if (CL_VideoRecording()) {
            s_keepVideo = qtrue; // the render goes on in the same file once the seek lands
        }
        // an earlier level: play the demo again from its start and seek once that level is up
        Com_Printf("Demo editor: %.1f s is in an earlier level - reloading the demo\n", s_pend.displayMs / 1000.0f);
        // disconnect first: it frees the loaded map (CL_FlushMemory). "demo" straight over a playing demo does
        // not, and the renderer then refuses the first level's world ("redundantly load world map")
        Cbuf_ExecuteText(EXEC_APPEND, va("disconnect\ndemo %s\n", s_pend.demo));
    }
}

// every seek goes through here (display ms, across levels)
static void DE_SeekDisplay(int ms)
{
    if (ms < 0) {
        ms = 0;
    }
    if (ms < de.segBase) {
        DE_Pend(TL_ClampEarlier(ms), qtrue);
        return;
    }
    DE_SeekTo(de.firstSnapTime + (ms - de.segBase));
}


/*
==================
rewind checkpoints

A backward seek used to re-read its level from the start: 60 ms at 32 s in, a second or more deep into a
long level. Every demo message passes CL_DemoEd_MessageRead; every few seconds of each level it copies what
a later message needs: the file offset, the configstrings, the command sequence, the last snapshots a delta
can reference and their entities. A seek starts from the nearest checkpoint before its target. They fill in
as the demo is played or read through (a seek's own read-ahead included), so after one pass every point of a
level is close to one. The command ring is not copied: like the level-start rewind, only the sequence number
matters (every configstring command up to it is already in the copied configstrings).
==================
*/
#define DE_CP_SEGS    32
#define DE_CP_PER_SEG 128          // thinned to every other one (and the spacing doubled) when full
#define DE_CP_TOTAL   1024
#define DE_CP_BUDGET  (512 << 20)  // bytes, all levels of one demo
#define DE_CP_SPACING 4000         // ms of demo between checkpoints, to start with

typedef struct {
    int            segIndex;
    int            snapTime;
    int            offset;
    int            msgSeq;
    int            cmdSeq;
    int            parseEntitiesNum;
    int            numSnaps;
    clSnapshot_t  *snaps; // oldest first, the last one is cl.snap
    int            entFirst, numEnts;
    entityState_t *ents;
    char          *gsData;
    int           *gsOffsets;
    int            gsCount;
    int            bytes;
    qboolean       bad; // a seek from it could not decode: never used again
    deStuff_t     *stuff; // the stuffed cvars (DE_StuffScan) as they stood here
    int            numStuff;
} deCheckpoint_t;

static deCheckpoint_t s_cp[DE_CP_TOTAL];
static int            s_numCp, s_cpBytes;
static char           s_cpDemo[MAX_QPATH];
static int            s_cpSpacing[DE_CP_SEGS];
static int            s_maxDelta; // the furthest back a delta reached in this level so far

static void DE_CpFree(deCheckpoint_t *c)
{
    free(c->snaps);
    free(c->ents);
    free(c->gsData);
    free(c->gsOffsets);
    free(c->stuff);
    s_cpBytes -= c->bytes;
    memset(c, 0, sizeof(*c));
}

static void DE_CpClear(void)
{
    int i;
    for (i = 0; i < s_numCp; i++) {
        DE_CpFree(&s_cp[i]);
    }
    s_numCp   = 0;
    s_cpBytes = 0;
    for (i = 0; i < DE_CP_SEGS; i++) {
        s_cpSpacing[i] = DE_CP_SPACING;
    }
}

static void DE_CpRemove(int i)
{
    DE_CpFree(&s_cp[i]);
    memmove(&s_cp[i], &s_cp[i + 1], (s_numCp - i - 1) * sizeof(s_cp[0]));
    s_numCp--;
    memset(&s_cp[s_numCp], 0, sizeof(s_cp[0]));
}

static void DE_CpCapture(void)
{
    deCheckpoint_t c;
    clSnapshot_t  *list[PACKET_BACKUP];
    int            i, k, n = 0, seg = de.segIndex, t = cl.snap.serverTime, at, count = 0;

    if (seg < 0 || seg >= DE_CP_SEGS || s_numCp >= DE_CP_TOTAL || s_cpBytes > DE_CP_BUDGET) {
        return;
    }
    for (i = 0; i < s_numCp; i++) {
        if (s_cp[i].segIndex == seg) {
            count++;
            if (abs(s_cp[i].snapTime - t) < s_cpSpacing[seg]) {
                return;
            }
        }
    }
    k = s_maxDelta + 3;
    if (k < 3) {
        k = 3;
    } else if (k > PACKET_BACKUP - 1) {
        k = PACKET_BACKUP - 1;
    }
    for (i = k - 1; i >= 0; i--) {
        int           m = cl.snap.messageNum - i;
        clSnapshot_t *s = &cl.snapshots[m & PACKET_MASK];
        if (s->valid && s->messageNum == m) {
            list[n++] = s;
        }
    }
    if (!n || list[n - 1]->messageNum != cl.snap.messageNum) {
        return;
    }
    memset(&c, 0, sizeof(c));
    c.segIndex         = seg;
    c.snapTime         = t;
    c.offset           = FS_FTell(clc.demofile);
    c.msgSeq           = clc.serverMessageSequence;
    c.cmdSeq           = clc.serverCommandSequence;
    c.parseEntitiesNum = cl.parseEntitiesNum;
    c.numSnaps         = n;
    c.entFirst         = list[0]->parseEntitiesNum;
    c.numEnts          = cl.parseEntitiesNum - c.entFirst;
    if (c.numEnts < 0 || c.numEnts > MAX_PARSE_ENTITIES) {
        return;
    }
    c.gsCount   = cl.gameState.dataCount;
    c.snaps     = (clSnapshot_t *)malloc(n * sizeof(clSnapshot_t));
    c.ents      = (entityState_t *)malloc((c.numEnts ? c.numEnts : 1) * sizeof(entityState_t));
    c.gsData    = (char *)malloc(c.gsCount ? c.gsCount : 1);
    c.gsOffsets = (int *)malloc(sizeof(cl.gameState.stringOffsets));
    if (!c.snaps || !c.ents || !c.gsData || !c.gsOffsets) {
        free(c.snaps);
        free(c.ents);
        free(c.gsData);
        free(c.gsOffsets);
        return;
    }
    for (i = 0; i < n; i++) {
        c.snaps[i] = *list[i];
    }
    c.snaps[n - 1] = cl.snap;
    for (i = 0; i < c.numEnts; i++) {
        c.ents[i] = cl.parseEntities[(c.entFirst + i) & (MAX_PARSE_ENTITIES - 1)];
    }
    memcpy(c.gsData, cl.gameState.stringData, c.gsCount);
    if (s_numStuffOrig) {
        // the value each stuffed cvar has at this point of the demo: one a seek has read but not yet
        // applied (pending), else the live one
        c.stuff = (deStuff_t *)malloc(s_numStuffOrig * sizeof(deStuff_t));
        if (c.stuff) {
            for (i = 0; i < s_numStuffOrig; i++) {
                int j;
                Q_strncpyz(c.stuff[i].name, s_stuffOrig[i].name, sizeof(c.stuff[i].name));
                Q_strncpyz(c.stuff[i].val, Cvar_VariableString(s_stuffOrig[i].name), sizeof(c.stuff[i].val));
                for (j = 0; j < s_numStuffPend; j++) {
                    if (!Q_stricmp(s_stuffPend[j].name, s_stuffOrig[i].name)) {
                        Q_strncpyz(c.stuff[i].val, s_stuffPend[j].val, sizeof(c.stuff[i].val));
                    }
                }
            }
            c.numStuff = s_numStuffOrig;
        }
    }
    memcpy(c.gsOffsets, cl.gameState.stringOffsets, sizeof(cl.gameState.stringOffsets));
    c.bytes = n * sizeof(clSnapshot_t) + c.numEnts * sizeof(entityState_t) + c.gsCount
            + sizeof(cl.gameState.stringOffsets);

    // sorted by level, then time
    for (at = 0; at < s_numCp; at++) {
        if (s_cp[at].segIndex > seg || (s_cp[at].segIndex == seg && s_cp[at].snapTime > t)) {
            break;
        }
    }
    memmove(&s_cp[at + 1], &s_cp[at], (s_numCp - at) * sizeof(s_cp[0]));
    s_cp[at] = c;
    s_numCp++;
    s_cpBytes += c.bytes;

    if (count + 1 > DE_CP_PER_SEG) {
        // a long level: keep every other one, twice as far apart from now on
        int keep = 0;
        for (i = 0; i < s_numCp; i++) {
            if (s_cp[i].segIndex == seg && (keep++ & 1)) {
                DE_CpRemove(i);
                i--;
            }
        }
        s_cpSpacing[seg] *= 2;
    }
}

// the latest usable checkpoint of the loaded level at or before t (server ms)
static deCheckpoint_t *DE_CpFind(int t)
{
    deCheckpoint_t *best = NULL;
    int             i;
    for (i = 0; i < s_numCp; i++) {
        if (s_cp[i].segIndex == de.segIndex && !s_cp[i].bad && s_cp[i].snapTime <= t) {
            best = &s_cp[i];
        }
    }
    return best;
}

static void DE_CpRestore(const deCheckpoint_t *c)
{
    int i;
    FS_Seek(clc.demofile, c->offset, FS_SEEK_SET);
    memcpy(cl.gameState.stringOffsets, c->gsOffsets, sizeof(cl.gameState.stringOffsets));
    memcpy(cl.gameState.stringData, c->gsData, c->gsCount);
    cl.gameState.dataCount        = c->gsCount;
    clc.serverCommandSequence     = c->cmdSeq;
    clc.lastExecutedServerCommand = c->cmdSeq;
    clc.serverMessageSequence     = c->msgSeq;
    for (i = 0; i < PACKET_BACKUP; i++) {
        cl.snapshots[i].valid = qfalse;
    }
    for (i = 0; i < c->numSnaps; i++) {
        cl.snapshots[c->snaps[i].messageNum & PACKET_MASK] = c->snaps[i];
    }
    for (i = 0; i < c->numEnts; i++) {
        cl.parseEntities[(c->entFirst + i) & (MAX_PARSE_ENTITIES - 1)] = c->ents[i];
    }
    cl.parseEntitiesNum = c->parseEntitiesNum;
    cl.snap             = c->snaps[c->numSnaps - 1];
    // the stuffed client state: back to the level's originals, then as it stood at the checkpoint
    DE_StuffRestoreOriginals();
    s_numStuffPend = 0;
    for (i = 0; i < c->numStuff; i++) {
        Cvar_Set(c->stuff[i].name, c->stuff[i].val);
    }
}

static void DE_CpLevelStart(qboolean firstOfDemo)
{
    s_maxDelta = 0;
    if (firstOfDemo && Q_stricmp(s_cpDemo, clc.demoName)) {
        DE_CpClear(); // checkpoints are file offsets
        Q_strncpyz(s_cpDemo, clc.demoName, sizeof(s_cpDemo));
    }
}

// after every demo message (CL_ReadDemoMessage): note how far back deltas reach, and take a checkpoint
void CL_DemoEd_MessageRead(void)
{
    clSnapshot_t *s;
    if (!CL_DemoEd_Enabled() || !de.started || !clc.demofile) {
        return;
    }
    s = &cl.snapshots[clc.serverMessageSequence & PACKET_MASK];
    if (!s->valid || s->messageNum != clc.serverMessageSequence) {
        return;
    }
    if (s->deltaNum > 0 && s->messageNum - s->deltaNum > s_maxDelta) {
        s_maxDelta = s->messageNum - s->deltaNum;
    }
    if (cl.snap.messageNum == s->messageNum) {
        DE_CpCapture();
    }
}

static void DE_LevelStartRewind(void)
{
    int i;
    FS_Seek(clc.demofile, de.rewindOffset, FS_SEEK_SET);
    cl.gameState = de_rewindGS;
    memcpy(cl.entityBaselines, de_rewindBaselines, sizeof(cl.entityBaselines));
    clc.serverCommandSequence     = de.rewindCmdSeq;
    clc.lastExecutedServerCommand = de.rewindCmdSeq;
    for (i = 0; i < PACKET_BACKUP; i++) {
        cl.snapshots[i].valid = qfalse;
    }
    cl.snap.valid = qfalse;
    DE_StuffRestoreOriginals(); // the stuffed client state as this level started
    s_numStuffPend = 0;
}

static void DE_SeekTo(int target)
{
    static gameState_t before;
    CL_FR_InvalidateExtension(); // HZM coop [film room] the other players' delta chains restart at a full one
    int                applied, i, badSnaps = 0;
    int                rewound = 0; // 1 from the level start, 2 from a checkpoint
    deCheckpoint_t    *cp      = NULL;
    int                targetD;
    int                t0      = Sys_Milliseconds();

    if (target < de.firstSnapTime + 1) {
        target = de.firstSnapTime + 1;
    }
    before = cl.gameState;
    targetD = de.segBase + (target - de.firstSnapTime); // display ms, for a seek a level change interrupts

    {
        qboolean back = (target < cl.snap.serverTime - 1 || target < de.demoTime) ? qtrue : qfalse;
        cp            = DE_CpFind(target);
        if (cp && (back || cp->snapTime > cl.snap.serverTime + 1000)) {
            // from the nearest checkpoint (also a long jump forward: no need to read the gap)
            DE_CpRestore(cp);
            DE_ApplyAllAliasesRaw(qfalse);
            WX_Raw(qfalse); // [v1.10.59] a checkpoint's strings may hold an earlier override: keep the originals (bug-10393)
            rewound  = 2;
            de.atEnd = qfalse;
        } else if (back) {
            cp = NULL;
            if (!de.haveRewind) {
                Com_Printf("Demo editor: this demo cannot be rewound.\n");
                return;
            }
            // back to just after the gamestate: the next message is the first, non-delta snapshot
            DE_LevelStartRewind();
            DE_ApplyAllAliasesRaw(qfalse);
            WX_Raw(qtrue); // [v1.10.59] the level start's recorded strings: the originals, then the override
            rewound  = qtrue;
            de.atEnd = qfalse;
        } else {
            cp = NULL;
        }
    }

    applied = clc.serverCommandSequence;
    while (!cl.snap.valid || cl.snap.serverTime <= target) {
        int segWas = de.segIndex;
        if (cl.snap.valid && cl.snap.serverTime > de.lastSnapTime) {
            de.lastSnapTime = cl.snap.serverTime;
        }
        CL_ReadDemoMessage();
        if (cp && clc.demoplaying && de.segIndex == segWas) {
            clSnapshot_t *s = &cl.snapshots[clc.serverMessageSequence & PACKET_MASK];
            if (s->messageNum == clc.serverMessageSequence && !s->valid && ++badSnaps > 3) {
                // a delta reached past what the checkpoint kept: never use it again, start the level over
                Com_Printf("Demo editor: a rewind checkpoint could not be read on - rewinding the level instead\n");
                cp->bad = qtrue;
                cp      = NULL;
                DE_LevelStartRewind();
                DE_ApplyAllAliasesRaw(qfalse);
                WX_Raw(qtrue); // [v1.10.59] the level start's recorded strings: the originals, then the override
                rewound = qtrue;
                applied = clc.serverCommandSequence;
                continue;
            }
        }
        if (clc.demoplaying && de.segIndex != segWas) {
            // a new level: it loads over the next frames; the rest of the seek runs once it is up
            DE_Pend(targetD, qfalse);
            return;
        }
        if (clc.state != CA_ACTIVE || !clc.demoplaying) {
            return; // ran off the end: the demo finished
        }
        DE_ApplySeekCommands(applied);
        if (de.atEnd) {
            target = cl.snap.serverTime - 1; // past the end: hold the last frame
            break;
        }
        applied = clc.serverCommandSequence;
    }
    DE_StuffApplyPending();
    clc.lastExecutedServerCommand = clc.serverCommandSequence;

    de.demoTime           = target;
    cl.serverTime         = target;
    cl.oldServerTime      = target;
    cl.oldFrameServerTime = cl.snap.serverTime;
    cl.newSnapshots       = qfalse;
    de.lastSnapTime       = cl.snap.serverTime;

    S_StopAllSounds(qfalse);

    // tell the cgame: changed configstrings first, then the snapshot pipeline
    for (i = 0; i < MAX_CONFIGSTRINGS; i++) {
        const char *a = before.stringData + before.stringOffsets[i];
        const char *b = cl.gameState.stringData + cl.gameState.stringOffsets[i];
        if (strcmp(a, b)) {
            Cmd_ExecuteString(va("demoed_cs %d\n", i));
        }
    }
    Cmd_ExecuteString(va("demoed_reset %d %d\n", cl.snap.messageNum, clc.serverCommandSequence));

    if (developer && developer->integer) {
        Com_Printf(
            "^~^~^ DEMOED seek t=%.1f rewound=%d snap=%d took=%dms cps=%d (%d KB)\n", DE_Clock(), rewound,
            cl.snap.messageNum, Sys_Milliseconds() - t0, s_numCp, s_cpBytes / 1024
        );
    }
}

/*
==================
per frame: the clock, the camera, the published state
==================
*/
/*
HZM coop [film room] TACTICAL VIEW (T / demo_tactical): the free camera straight down from high above,
panning flat with W A S D (Space / Ctrl = higher / lower), the mouse turning it. On gl2 the near clip
plane is pushed down to just above the floor the view started on, so roofs and ceilings drop away and a
whole-map demo shows every soldier in the buildings below.
*/
static qboolean s_tactical;
static float    s_tactBaseZ;
static char     s_tactZnear[32];

static void DE_TactZnear(void)
{
    float h = de.camOrg[2] - s_tactBaseZ - 220.0f;
    Cvar_Set2("r_znear", va("%.0f", h < 4.0f ? 4.0f : h), qtrue);
}

static void DE_TacticalOff(void)
{
    if (!s_tactical) {
        return;
    }
    s_tactical = qfalse;
    Cvar_Set2("r_znear", s_tactZnear[0] ? s_tactZnear : "4", qtrue);
    if (de.freecam) {
        de.camAng[PITCH] = 35.0f;
    }
}

static void DE_ToggleTactical(void)
{
    vec3_t eye, ang;

    if (s_tactical) {
        DE_TacticalOff();
        Com_Printf("Demo editor: tactical view OFF\n");
        return;
    }
    DE_PlayerEye(eye, ang);
    if (de.freecam) {
        VectorCopy(de.camOrg, eye);
        eye[2] -= 60.0f;
        ang[YAW] = de.camAng[YAW];
    }
    s_tactBaseZ = eye[2];
    VectorCopy(eye, de.camOrg);
    de.camOrg[2] += 1600.0f;
    VectorSet(de.camAng, 89.0f, ang[YAW], 0);
    de.freecam     = qtrue;
    de.pathPlaying = qfalse;
    Q_strncpyz(s_tactZnear, Cvar_VariableString("r_znear"), sizeof(s_tactZnear));
    s_tactical = qtrue;
    DE_TactZnear();
    Com_Printf("Demo editor: tactical view ON - W A S D pan, Space / Ctrl height, T again leaves it\n");
}

static void DE_Tactical_f(void)
{
    if (!DE_Ready()) {
        return;
    }
    DE_ToggleTactical();
}

static void DE_MoveFreecam(float dtSec)
{
    vec3_t f, r;
    float  spd = demo_camSpeed->value;
    float  fm = 0, rm = 0, um = 0;

    if (Key_GetCatcher() != 0) {
        return;
    }
    if (keys['w'].down || keys['W'].down) {
        fm += 1;
    }
    if (keys['s'].down || keys['S'].down) {
        fm -= 1;
    }
    if (keys['d'].down || keys['D'].down) {
        rm += 1;
    }
    if (keys['a'].down || keys['A'].down) {
        rm -= 1;
    }
    if (keys[K_SPACE].down) {
        um += 1;
    }
    if (keys[K_CTRL].down && !s_ctrlChord) {
        um -= 1;
    }
    if (keys[K_SHIFT].down) {
        spd *= 3.0f;
    }
    if (keys[K_ALT].down) {
        spd *= 0.25f;
    }
    if (s_tactical) {
        // flat pan along the camera's heading, faster the higher it is; height clamps the roof clip
        float yaw = DEG2RAD(de.camAng[YAW]);
        float k   = (de.camOrg[2] - s_tactBaseZ) / 800.0f;
        VectorSet(f, cos(yaw), sin(yaw), 0);
        VectorSet(r, sin(yaw), -cos(yaw), 0);
        spd *= k < 1.0f ? 1.0f : k;
        VectorMA(de.camOrg, fm * spd * dtSec, f, de.camOrg);
        VectorMA(de.camOrg, rm * spd * dtSec, r, de.camOrg);
        de.camOrg[2] += um * spd * dtSec;
        if (de.camOrg[2] < s_tactBaseZ + 400.0f) {
            de.camOrg[2] = s_tactBaseZ + 400.0f;
        }
        if (um != 0) {
            DE_TactZnear();
        }
        de.camAng[PITCH] = 89.0f;
        return;
    }
    AngleVectors(de.camAng, f, r, NULL);
    VectorMA(de.camOrg, fm * spd * dtSec, f, de.camOrg);
    VectorMA(de.camOrg, rm * spd * dtSec, r, de.camOrg);
    de.camOrg[2] += um * spd * dtSec;
}

static float s_pathFov = 90.0f;

/*
HZM coop [v1.10.62] handheld camera: a war correspondent's shake on the free camera (flying, paths, follow, the
director). demo_handheld 0 (off) .. 1 (heavy). Layered sines at unrelated rates on DEMO time, so a render is the same
every time and slow motion slows the operator down with it. Only the published view moves: the camera itself, its
path and its waypoints are untouched.
*/
static cvar_t *demo_handheld;

static void DE_Handheld(vec3_t org, vec3_t ang)
{
    float k = demo_handheld ? demo_handheld->value : 0.0f, t;
    if (k <= 0.0f || !de.freecam) {
        return;
    }
    if (k > 1.0f) {
        k = 1.0f;
    }
    t = (float)(de.demoTime / 1000.0);
    // breathing sway (slow), the operator's footing (mid), and a fine tremor (fast)
    ang[PITCH] += k * (0.90f * sinf(t * 0.71f + 0.3f) + 0.35f * sinf(t * 2.37f + 1.1f) + 0.10f * sinf(t * 9.3f));
    ang[YAW] += k * (1.10f * sinf(t * 0.53f + 2.0f) + 0.40f * sinf(t * 1.91f + 0.7f) + 0.12f * sinf(t * 8.1f + 1.7f));
    ang[ROLL] += k * (0.80f * sinf(t * 0.43f + 1.4f) + 0.25f * sinf(t * 2.9f));
    org[0] += k * 1.6f * sinf(t * 0.87f + 0.5f);
    org[1] += k * 1.6f * sinf(t * 0.61f + 2.2f);
    org[2] += k * 1.2f * sinf(t * 1.33f + 1.0f);
}

static void DE_Publish(void)
{
    char buf[256];
    char tb[32];

    if (de.freecam || DC_Active()) {
        vec3_t o, a;
        VectorCopy(de.camOrg, o);
        VectorCopy(de.camAng, a);
        DE_Handheld(o, a);
        Com_sprintf(
            buf, sizeof(buf), "%.2f %.2f %.2f %.3f %.3f %.3f %.2f", o[0], o[1], o[2],
            a[0], a[1], a[2], de.pathPlaying ? s_pathFov : (de.freecam ? demo_fov->value : 90.0f)
        );
    } else {
        buf[0] = 0;
    }
    DE_PublishMirrors(); // HZM coop [v1.10.57] what the F1 menu shows
    if (strcmp(buf, demo_cam->string)) {
        Cvar_Set("demo_cam", buf);
    }

    DE_FmtTime(DE_Clock(), tb, sizeof(tb));
    Com_sprintf(
        buf, sizeof(buf), "%s  %s%s%s%s  wp %d%s", tb, TL_HoldLabel()[0] ? "" : (de.atEnd ? "END  " : (de.paused ? "PAUSED  " : "")),
        TL_HoldLabel()[0] ? TL_HoldLabel() : va("%gx%s", floor(SB_Rate() * (de.pathPlaying ? de.pathRate : 1.0f) * 100.0f + 0.5f) / 100.0f, SB_Rate() != de.speed ? " curve" : ""),
        SB_BulletActive() ? "  BULLET TIME" : de.freecam ? (DE_DirectorOn() ? "  DIRECTOR" : "  FREECAM") : (DC_Active() ? "  DEATH CAM" : ""), de.pathPlaying ? "  PATH" : "", de.numWp,
        de.pathRealtime && de.numWp > 1 ? " (timed)" : ""
    );
    if (CL_VideoRecording()) {
        buf[0] = 0; // nothing of the editor in an F10 render
    }
    if (strcmp(buf, demo_status->string)) {
        Cvar_Set("demo_status", buf);
    }
    if (demo_hud->integer != s_hudMode) {
        Cvar_Set("demo_hud", va("%d", s_hudMode));
    }
}

void CL_DemoEd_SetTime(void)
{
    int   now = cls.realtime; // the client's frame clock: real time, or the fixed AVI step while F10 renders
    int   dt;
    float dtSec;

    if (!de.started) {
        de.started       = qtrue;
        de.demoTime      = cl.snap.serverTime;
        de.firstSnapTime = cl.snap.serverTime;
        de.lastRealMs    = now;
        de.speed         = de.speed > 0 ? de.speed : 1.0f;
        DE_LoadCam(); // waypoint times are display ms
        if (de.segIndex == 0 && !s_pend.active && Cvar_VariableIntegerValue("demo_startPaused")) {
            de.paused = qtrue; // hold on the first frame (test scripts: the load time varies)
        }
        de.lastSnapTime  = cl.snap.serverTime;
        if (s_pend.active && !Q_stricmp(s_pend.demo, clc.demoName)) {
            s_pend.active = qfalse;
            de.freecam    = s_pend.freecam;
            de.paused     = s_pend.paused;
            de.speed      = s_pend.speed;
            VectorCopy(s_pend.camOrg, de.camOrg);
            VectorCopy(s_pend.camAng, de.camAng);
            if (s_pend.displayMs > de.segBase) {
                DE_SeekDisplay(s_pend.displayMs);
            }
            s_reloadQueued = qfalse;
            s_keepVideo    = qfalse; // landed: capture picks up from here
        }
    }
    CL_DemoPhoto_Frame(); // HZM coop [v1.10.59] photo mode's tiles
    CL_DemoPhoto_MenuFrame();
    dt = now - de.lastRealMs;
    de.lastRealMs = now;
    if (dt < 0) {
        dt = 0;
    } else if (dt > 250) {
        dt = 250;
    }
    dtSec = dt / 1000.0f;

    if (de.atEnd && !de.paused) {
        // play pressed on the last frame: start over (from the first level)
        de.paused = qfalse;
        DE_SeekDisplay(0);
    }
    // a playing path's speed ramp scales the clock (read where the path is now, before it moves on)
    de.pathRate = 1.0f;
    if (de.pathPlaying && de.numWp > 0) {
        de.pathRate = DE_PathRate(de.pathRealtime ? (float)de.pathClock : (float)DE_DisplayMs());
    }
    if (!de.paused && !de.atEnd && !SB_BulletFrame(dt)) {
        double rate   = SB_Rate() * de.pathRate; // [v1.10.62] the speed curve, when it has keys (else demo_speed)
        double before = DE_DisplayMs();
        if (rate > 16.0) {
            rate = 16.0;
        }
        de.demoTime += dt * rate;
        if (de.pathPlaying && de.pathRealtime) {
            de.pathClock += dt * rate;
        }
        SB_BulletCheck(before); // [v1.10.62] a bullet-time mark was crossed: stop the clock on it
    }

    // camera path drives the free camera
    if (de.pathPlaying) {
        float  t = de.pathRealtime ? (float)de.pathClock : (float)DE_DisplayMs();
        float  tEnd = DE_WpTime(de.numWp - 1);
        if (de.numWp <= 0) {
            de.pathPlaying = qfalse;
        } else {
            DE_EvalPath(t, de.camOrg, de.camAng, &s_pathFov);
            DE_ApplyLock();
            de.freecam = qtrue;
            if (t >= tEnd) {
                de.pathPlaying = qfalse;
                Com_Printf("Demo editor: path finished.\n");
            }
        }
    } else if (DE_DirectorOn()) {
        DE_DirectorFrame(dtSec); // HZM coop [v1.10.57] the auto-director owns the camera
    } else if (de.freecam) {
        DE_MoveFreecam(dtSec);
        FW_Apply(dtSec); // HZM coop [v1.10.59] a followed soldier / vehicle / projectile
    }
    DC_Frame(); // HZM coop [v1.10.60] the watched player is dead and we look through his eyes: the death camera
    SB_BulletCamera(); // HZM coop [v1.10.62] bullet time owns the camera while the clock stands still

    cl.serverTime = (int)de.demoTime;
    if (cl.serverTime < cl.oldServerTime) {
        cl.serverTime = cl.oldServerTime;
    }
    cl.serverTimeDelta = cl.serverTime - cls.realtime;
    if (cl.snap.serverTime > de.lastSnapTime) {
        de.lastSnapTime = cl.snap.serverTime;
    }

    TL_Frame(); // the timeline: its scan of the file, and a scrub in progress
    DE_Publish();
}

// the demo file ran out: with the editor on, hold the last frame (paused) instead of leaving the demo
qboolean CL_DemoEd_HoldAtEnd(void)
{
    if (!CL_DemoEd_Enabled() || !de.started || !de.haveRewind || clc.state != CA_ACTIVE || !cl.snap.valid) {
        return qfalse;
    }
    if (!de.atEnd) {
        Com_Printf("Demo editor: end of the demo - holding the last frame. Seek back, play to restart, or Esc to leave.\n");
        // an F10 render ends with the demo: the held frame would otherwise keep being captured (a 6 s demo
        // wrote ~24 s). Closing also starts the MP4 encode (cl_avi_mp4 queues it from CL_CloseAVI). Queued as
        // stopvideo, NOT CL_CloseAVI() here: this runs inside the demo read, mid-frame, and closing the file
        // under the frame's own capture froze the client (bug-10338).
        if (CL_VideoRecording() && !ST_HoldForCard()) { // [v1.10.59] or after the stats card (ST_Frame)
            Cbuf_AddText("stopvideo\n");
            Com_Printf("Demo editor: render finished at the end of the demo.\n");
        }
    }
    de.atEnd      = qtrue;
    de.paused     = qtrue;
    de.pathPlaying = qfalse;
    de.demoTime   = cl.snap.serverTime - 1;
    cl.serverTime = (int)de.demoTime; // ends CL_SetCGameTime's read loop
    return qtrue;
}

/*
==================
input
==================
*/
qboolean CL_DemoEd_FreecamActive(void)
{
    return (CL_DemoEd_Enabled() && de.freecam && clc.state == CA_ACTIVE) ? qtrue : qfalse;
}

// HZM coop [v1.10.61] bug-10400: the view is not the recorded player's eyes (free camera, follow, death camera,
// tactical). His own screen effects - the damage flash, fades - belong to his eyes and are left out then.
qboolean CL_DemoEd_CameraAway(void)
{
    return (CL_DemoEd_Enabled() && clc.state == CA_ACTIVE && (de.freecam || DC_Active() || s_tactical)) ? qtrue
                                                                                                      : qfalse;
}

// mouse deltas already carry the sensitivity chain (NOT the cgame zoom scale)
qboolean CL_DemoEd_MouseLook(float mx, float my)
{
    if (!CL_DemoEd_FreecamActive()) {
        return qfalse;
    }
    if (CL_DemoMenu_IsOpen()) {
        return qtrue; // the F1 menu has the mouse
    }
    if (de.pathPlaying || DE_DirectorOn()) {
        return qtrue; // the path / the auto-director owns the camera
    }
    de.camAng[YAW] -= m_yaw->value * mx;
    de.camAng[YAW] = AngleNormalize180(de.camAng[YAW]);
    if (s_tactical) {
        de.camAng[PITCH] = 89.0f; // straight down: the mouse only turns it
        de.camAng[ROLL]  = 0;
        return qtrue;
    }
    de.camAng[PITCH] += m_pitch->value * my;
    if (de.camAng[PITCH] > 89.0f) {
        de.camAng[PITCH] = 89.0f;
    } else if (de.camAng[PITCH] < -89.0f) {
        de.camAng[PITCH] = -89.0f;
    }
    // the roll stays: a tilt set with , / . (HZM coop v1.10.57)
    return qtrue;
}

static void DE_ToggleFreecam(void)
{
    DE_TacticalOff();
    if (!de.freecam) {
        if (!DC_Active()) { // [v1.10.60] from the death camera: start where it is
            DE_PlayerEye(de.camOrg, de.camAng);
        }
        de.camAng[ROLL] = 0;
        de.freecam      = qtrue;
    } else {
        de.freecam     = qfalse;
        de.pathPlaying = qfalse;
        DE_SetDirector(qfalse);
    }
    Com_Printf("Demo editor: free camera %s\n", de.freecam ? "ON" : "OFF");
}

static void DE_SetSpeed(float s)
{
    if (s < 0.05f) {
        s = 0.05f;
    } else if (s > 16.0f) {
        s = 16.0f;
    }
    de.speed = s;
    Com_Printf("Demo editor: speed %gx\n", s);
}

static void DE_Step(int n)
{
    de.paused = qtrue;
    while (n-- > 0) {
        // the snapshot ahead of the shown time becomes the shown one
        if (cl.snap.valid && cl.snap.serverTime > de.demoTime) {
            de.demoTime = cl.snap.serverTime;
        } else {
            de.demoTime += 50;
        }
        if (n > 0) {
            CL_ReadDemoMessage();
            if (clc.state != CA_ACTIVE) {
                return;
            }
        }
    }
}

static void DE_Toast(const char *fmt, ...);

// a level of the demo is on its way: the clock and the camera are not the ones the user will see
static qboolean DE_Loading(void)
{
    if (!s_pend.active && !s_reloadQueued) {
        return qfalse;
    }
    DE_Toast("One moment: the demo is loading that level");
    Com_Printf("Demo editor: not now, a level is loading\n");
    return qtrue;
}

static void DE_ToastMoved(int k, int by)
{
    DE_Toast("WAYPOINT %d set %.2f s %s: another one is on this moment", k + 1, abs(by) / 1000.0f, by > 0 ? "later" : "earlier");
}

static void DE_AddWaypoint(void)
{
    deWaypoint_t w;
    int          i, now;

    // KP + and KP Enter together (the player's trigger): the path had just jumped to its first waypoint, and the new one landed on it
    if (de.pathPlaying) {
        DE_Toast("The path is playing: stop it first (KP +), then add");
        Com_Printf("Demo editor: no waypoint added, the path is playing\n");
        return;
    }
    if (DE_Loading()) {
        return;
    }
    if (de.numWp >= DE_MAX_WP) {
        Com_Printf("Demo editor: waypoint limit (%d) reached\n", DE_MAX_WP);
        return;
    }
    DE_CurrentCamera(w.org, w.ang, &w.fov);
    now     = (int)DE_DisplayMs();
    w.time  = DE_FreeWpTime(now, -1);
    w.speed = 1.0f;
    // keep the list in time order; a waypoint at the same time goes after the ones already there
    for (i = de.numWp; i > 0 && de.wp[i - 1].time > w.time; i--) {
        de.wp[i] = de.wp[i - 1];
    }
    de.wp[i] = w;
    de.numWp++;
    DE_SaveCam();
    if (w.time != now) {
        DE_ToastMoved(i, w.time - now);
    } else {
        DE_Toast("WAYPOINT %d of %d added   U or Ctrl+Z undoes", i + 1, de.numWp);
    }
    Com_Printf("Demo editor: waypoint %d of %d added at %.2f s\n", i + 1, de.numWp, w.time / 1000.0f);
}

static void DE_PathPlay(void)
{
    if (de.numWp <= 0) {
        Com_Printf("Demo editor: no waypoints - press KP Enter to add some.\n");
        return;
    }
    DE_SetDirector(qfalse); // one camera owner at a time
    de.freecam = qtrue;
    if (!de.pathRealtime && de.numWp > 1) {
        DE_SeekDisplay(de.wp[0].time);
    }
    de.pathClock   = 0;
    de.pathPlaying = qtrue;
    de.paused      = qfalse;
    Com_Printf("Demo editor: playing path (%d waypoints, %s)\n", de.numWp, de.pathRealtime ? "timed" : "demo time");
}

static void DE_PathStop(void)
{
    if (de.pathPlaying) {
        de.pathPlaying = qfalse;
        Com_Printf("Demo editor: path stopped\n");
    }
}

static void DE_SetHud(int m)
{
    // 3 = clean shot (H, demos): no HUD, crosshair, viewmodel or name tags / overhead icons
    static const char *names[] = {"full HUD", "player names only", "no HUD", "clean shot"};
    if (m < 0 || m > 3) {
        m = 0;
    }
    s_hudMode = m;
    Cvar_Set("demo_hud", va("%d", s_hudMode));
    Com_Printf("HUD: %s\n", names[s_hudMode]);
}

// demos cycle full -> names only -> none; live play toggles full <-> none
static void DE_CycleHud(void)
{
    if (CL_DemoEd_Enabled()) {
        DE_SetHud(s_hudMode >= 2 ? 0 : s_hudMode + 1); // clean shot steps back to the full HUD too
    } else {
        DE_SetHud(s_hudMode ? 0 : 2);
    }
}

// H: clean shot on, or back to the HUD mode it was switched from
static void DE_ToggleClean(void)
{
    static int s_before = 0;
    if (s_hudMode == 3) {
        DE_SetHud(s_before);
    } else {
        s_before = s_hudMode;
        DE_SetHud(3);
    }
}

static void DE_Clean_f(void)
{
    if (!CL_DemoEd_Enabled()) {
        Com_Printf("demo_clean: only while a demo plays (cleanhud works in live play)\n");
        return;
    }
    if (Cmd_Argc() > 1) {
        DE_SetHud(atoi(Cmd_Argv(1)) ? 3 : 0);
    } else {
        DE_ToggleClean();
    }
}

// L: letterbox bars on (the last aspect used, 2.39 by default) / off
static void DE_LetterboxToggle_f(void)
{
    static float s_last = 2.39f;
    float        cur    = Cvar_VariableValue("demo_letterbox");
    if (cur > 0) {
        s_last = cur >= 1.2f ? cur : 2.39f;
        Cvar_Set("demo_letterbox", "0");
        Com_Printf("Letterbox off\n");
    } else {
        Cvar_Set("demo_letterbox", va("%g", s_last));
        Com_Printf("Letterbox %g:1\n", s_last);
    }
}

static void DE_SetFilter(int n)
{
    n = ((n % (HZM_NUM_FILTERS + 1)) + HZM_NUM_FILTERS + 1) % (HZM_NUM_FILTERS + 1);
    Cvar_Set("r_ppFilter", va("%d", n));
    Com_Printf("Filter: %s (%d/%d)\n", hzmFilterNames[n], n, HZM_NUM_FILTERS);
}

// keypad controls; returns qtrue when the key was used (so no bind fires)
qboolean CL_DemoEd_KeyEvent(int key, qboolean down)
{
    // HZM coop - live play too (also while recording with F9): KP Minus = clean HUD, KP* / KP/ = next /
    // previous filter. Only when the key is unbound, so a player's own keypad binds win.
    if ((key == K_KP_MINUS || key == K_KP_STAR || key == K_KP_SLASH) && clc.state == CA_ACTIVE
        && Key_GetCatcher() == 0 && !CL_DemoEd_Enabled()) {
        const char *b = Key_GetBinding(key);
        if (b && b[0]) {
            return qfalse;
        }
        if (down) {
            if (key == K_KP_MINUS) {
                DE_CycleHud();
            } else {
                DE_SetFilter(r_ppFilterCv->integer + (key == K_KP_STAR ? 1 : -1));
            }
        }
        return qtrue;
    }
    if (key == K_MOUSE2 && !down) {
        TL_MouseKey(key, down); // a release always clears the hold, whatever is up now
    }
    if (!down && TL_HoldReleased(key)) {
        return qtrue; // KP4 / KP6 let go: the scrub stops, even mid level load
    }
    // HZM coop [v1.10.57] the caption text box takes every key while it is open (it is modal, over the F1 menu too)
    if (CL_DemoEd_Enabled() && clc.state == CA_ACTIVE && !(Key_GetCatcher() & KEYCATCH_CONSOLE)
        && TL_CutKey(key, down, qtrue)) {
        return qtrue;
    }
    if (!CL_DemoEd_Enabled() || clc.state != CA_ACTIVE || !de.started || Key_GetCatcher() != 0) {
        return qfalse;
    }
    if (CL_DemoPhoto_Active()) {
        return qtrue; // [v1.10.59] a photo is being taken: the picture holds still
    }
    // HZM coop [v1.10.57] the F1 menu: open, it takes every key and button; F1 opens it (demos only - in play
    // F1 is the player's own bind, this point is past the CL_DemoEd_Enabled() check)
    if (CL_DemoMenu_IsOpen() && CL_DemoMenu_Key(key, down)) {
        return qtrue; // the menu used it; anything else is still a shortcut below
    }
    if (key == K_F1) {
        if (down) {
            CL_DemoMenu_Toggle();
        }
        return qtrue;
    }
    // HZM coop [v1.10.62] Shift+C = build the auto highlight reel into the montage editor
    if ((key == 'c' || key == 'C') && keys[K_SHIFT].down && !CL_DemoMenu_IsOpen()) {
        if (down) {
            AR_Start();
        }
        return qtrue;
    }
    // HZM coop [v1.10.59] C = the montage editor; open, it takes the keys (cl_demomontage.cpp)
    if (!CL_DemoMenu_IsOpen() && CL_DemoMontage_Key(key, down)) {
        return qtrue;
    }
    // HZM coop [bug-14616] Ctrl+Z undoes, Ctrl+Y / Ctrl+Shift+Z redoes, as everywhere else. It used to zoom (Z) while Ctrl
    // sank the camera: the height it had when Ctrl went down is given back
    if (key == K_CTRL && (!down || !s_ctrlChord)) {
        if (!down) {
            s_ctrlChord = qfalse;
        } else if (keys[key].repeats <= 1) {
            s_ctrlCamZ = de.camOrg[2];
        }
    }
    if (keys[K_CTRL].down && (key == 'z' || key == 'Z' || key == 'y' || key == 'Y')) {
        if (down) {
            if (!s_ctrlChord && de.freecam && !de.pathPlaying) {
                de.camOrg[2] = s_ctrlCamZ;
            }
            s_ctrlChord = qtrue;
            PE_Undo((key == 'y' || key == 'Y' || keys[K_SHIFT].down) ? qtrue : qfalse);
        }
        return qtrue;
    }
    // HZM coop [v1.10.57] [ ] \ Y, Del / Enter on a selection (after the menu: a key it used never gets here)
    if (TL_CutKey(key, down, qfalse)) {
        return qtrue;
    }
    if (key == K_MOUSE1 || key == K_MOUSE2 || key == K_MWHEELUP || key == K_MWHEELDOWN) {
        return TL_MouseKey(key, down); // the timeline
    }
    // HZM coop [v1.10.57] G director, Z / X zoom, , / . tilt, 1-4 overlays (Shift: fine steps)
    if (key == 'g' || key == 'G' || key == 'z' || key == 'Z' || key == 'x' || key == 'X' || key == ',' || key == '.'
        || (key >= '1' && key <= '4')) {
        if (down) {
            float st = keys[K_SHIFT].down ? 1.0f : 5.0f;
            if (key == 'g' || key == 'G') {
                DE_SetDirector(!DE_DirectorOn());
            } else if (key == 'z' || key == 'Z') {
                DE_SetFov(demo_fov->value - st);
            } else if (key == 'x' || key == 'X') {
                DE_SetFov(demo_fov->value + st);
            } else if (key == ',') {
                DE_SetRoll(de.camAng[ROLL] - st);
            } else if (key == '.') {
                DE_SetRoll(de.camAng[ROLL] + st);
            } else if (keys[K_SHIFT].down && key <= '2') { // [bug-14726]
                DE_SetVis(key - '1', !Cvar_VariableIntegerValue(s_visCvar[key - '1']));
            } else {
                DE_ToggleOverlay(key - '1');
            }
        }
        return qtrue;
    }
    // HZM coop [v1.10.59] R = next render preset, Shift+R = GIF of the clip range (cl_demorender.cpp)
    if (CL_DemoRender_Key(key, down, keys[K_SHIFT].down)) {
        return qtrue;
    }
    // HZM coop [v1.10.59] F = photo (cl_demophoto.cpp)
    if (key == 'f' || key == 'F') {
        if (down) {
            CL_DemoPhoto_Take();
        }
        return qtrue;
    }
    // HZM coop [demo-fx] J = depth of field, K = motion blur (Shift: their strength), B = outlines (cl_demofx.cpp)
    if (key == 'j' || key == 'J' || key == 'k' || key == 'K' || key == 'b' || key == 'B') {
        if (down) {
            CL_DemoFx_Key(key, keys[K_SHIFT].down);
        }
        return qtrue;
    }
    // HZM coop [render sound] M = sound in renders on / off (cl_avi_audio.cpp)
    if (CL_AviAudio_KeyEvent(key, down)) {
        return qtrue;
    }
    // HZM coop [demo-pip] I = picture-in-picture on / off, O = the next player in it
    if (key == 'i' || key == 'I' || key == 'o' || key == 'O') {
        if (down) {
            Cbuf_ExecuteText(EXEC_NOW, (key == 'i' || key == 'I') ? "demo_pip toggle\n" : "demo_pip next\n");
        }
        return qtrue;
    }
    // HZM coop [film room] P = the next player's own eyes, T = tactical view ([ ] \ and Y: TL_CutKey, above)
    if (key == 'p' || key == 'P' || key == 't' || key == 'T'
        || key == 'h' || key == 'H' || key == 'l' || key == 'L') {
        if (down) {
            if (key == 'h' || key == 'H') {
                DE_ToggleClean(); // HZM coop [v1.10.56] clean shot
            } else if (key == 'l' || key == 'L') {
                DE_LetterboxToggle_f();
            } else if (key == 'p' || key == 'P') {
                Cbuf_ExecuteText(EXEC_NOW, "demo_pov next\n");
            } else {
                DE_ToggleTactical();
            }
        }
        return qtrue;
    }
    switch (key) {
    case K_KP_INS:
    case K_KP_LEFTARROW:
    case K_KP_RIGHTARROW:
    case K_KP_5:
    case K_DEL:
    case K_KP_DEL:
    case K_KP_ENTER:
    case K_KP_PLUS:
    case K_KP_MINUS:
    case K_KP_END:
    case K_KP_DOWNARROW:
    case K_KP_PGDN:
    case K_KP_HOME:
    case K_KP_PGUP:
    case K_KP_STAR:
    case K_KP_SLASH:
    case K_PGUP: // highlights (TL_JumpMark)
    case K_PGDN:
    case K_KP_UPARROW: // the highlight reel (TL_ReelKey)
        break;
    default:
        return qfalse;
    }
    if (!down) {
        return qtrue;
    }
    switch (key) {
    case K_KP_INS:
        DE_ToggleFreecam();
        break;
    case K_KP_LEFTARROW:
    case K_KP_RIGHTARROW:
        TL_HoldKey(key, qtrue); // a tap jumps 5 s; held, it scrubs faster and faster
        break;
    case K_PGUP:
    case K_PGDN:
        TL_JumpMark(key == K_PGDN ? 1 : -1);
        break;
    case K_KP_UPARROW:
        TL_ReelKey();
        break;
    case K_KP_5:
        DE_Step(1);
        break;
    case K_DEL:
    case K_KP_DEL:
        de.paused = !de.paused;
        Com_Printf("Demo editor: %s\n", de.paused ? "paused" : "playing");
        break;
    case K_KP_ENTER:
        if (keys[key].repeats <= 1) { // held a little long: still one waypoint
            DE_AddWaypoint();
        }
        break;
    case K_KP_PLUS:
        if (de.pathPlaying) {
            DE_PathStop();
        } else {
            DE_PathPlay();
        }
        break;
    case K_KP_MINUS:
        DE_CycleHud();
        break;
    case K_KP_END:
        DE_SetSpeed(0.5f);
        break;
    case K_KP_DOWNARROW:
        DE_SetSpeed(1.0f);
        break;
    case K_KP_PGDN:
        DE_SetSpeed(2.0f);
        break;
    case K_KP_HOME:
        DE_SetSpeed(4.0f);
        break;
    case K_KP_PGUP:
        DE_SetSpeed(5.0f);
        break;
    case K_KP_STAR:
        DE_SetFilter(r_ppFilterCv->integer + 1);
        break;
    case K_KP_SLASH:
        DE_SetFilter(r_ppFilterCv->integer - 1);
        break;
    }
    return qtrue;
}

// HZM coop [v1.10.59] for the photo / montage / stats modules
qboolean CL_DemoEd_Paused(void)
{
    return de.paused;
}

void CL_DemoEd_SetPaused(qboolean p)
{
    de.paused = p;
}

int CL_DemoEd_DisplayMs(void)
{
    return de.started ? (int)DE_DisplayMs() : 0;
}

void CL_DemoEd_Toast(const char *msg);

int CL_DemoEd_HudMode(void)
{
    if (clc.state != CA_ACTIVE) {
        return 0;
    }
    if (clc.demoplaying && (CL_DemoPhoto_Active() || CL_DemoRender_Tiling())) {
        return 2; // [v1.10.59] a photo or a tiled render: nothing 2D in the tiles
    }
    // HZM coop [v1.10.58] the F1 menu's panel is see-through: while it is open in a demo the player's HUD
    // is hidden as in "none" (bug-10371) and given back on close. demo_hud itself is not changed;
    // clean shot (3) already hides it and keeps its own viewmodel rule
    if (clc.demoplaying && CL_DemoMenu_IsOpen() && s_hudMode < 2) {
        return 2;
    }
    if (CL_FR_SplitOn()) {
        return 3; // [v1.10.62] a split screen: the recorded player's HUD and gun belong to one tile, not the screen
    }
    return s_hudMode;
}

/*
==================
console commands
==================
*/
static float DE_ParseTime(const char *s)
{
    const char *c = strchr(s, ':');
    if (c) {
        return atoi(s) * 60.0f + (float)atof(c + 1);
    }
    return (float)atof(s);
}

static void DE_Seek_f(void)
{
    if (!DE_Ready()) {
        return;
    }
    if (Cmd_Argc() < 2) {
        Com_Printf("demo_seek <seconds | m:ss>  - jump to a time from the start of the demo\n");
        return;
    }
    DE_SeekDisplay((int)(DE_ParseTime(Cmd_Argv(1)) * 1000.0f));
}

static void DE_SeekBy_f(void)
{
    if (!DE_Ready()) {
        return;
    }
    if (Cmd_Argc() < 2) {
        Com_Printf("demo_seekby <+/-seconds>\n");
        return;
    }
    DE_SeekDisplay((int)(DE_DisplayMs() + atof(Cmd_Argv(1)) * 1000.0));
}

static void DE_Step_f(void)
{
    if (!DE_Ready()) {
        return;
    }
    DE_Step(Cmd_Argc() > 1 ? atoi(Cmd_Argv(1)) : 1);
}

static void DE_Pause_f(void)
{
    if (!DE_Ready()) {
        return;
    }
    de.paused = (Cmd_Argc() > 1) ? (atoi(Cmd_Argv(1)) ? qtrue : qfalse) : !de.paused;
    Com_Printf("Demo editor: %s\n", de.paused ? "paused" : "playing");
}

static void DE_Speed_f(void)
{
    if (!DE_Ready()) {
        return;
    }
    if (Cmd_Argc() < 2) {
        Com_Printf("demo_speed <x>  (now %gx)\n", de.speed);
        return;
    }
    DE_SetSpeed(atof(Cmd_Argv(1)));
}

static void DE_Camera_f(void)
{
    const char *a = Cmd_Argc() > 1 ? Cmd_Argv(1) : "toggle";

    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "toggle")) {
        DE_ToggleFreecam();
    } else if (!Q_stricmp(a, "on") || !strcmp(a, "1")) {
        if (!de.freecam) {
            DE_ToggleFreecam();
        }
    } else if (!Q_stricmp(a, "off") || !strcmp(a, "0")) {
        if (de.freecam) {
            DE_ToggleFreecam();
        }
    } else if (!Q_stricmp(a, "fov") && Cmd_Argc() > 2) {
        Cvar_Set("demo_fov", Cmd_Argv(2));
    } else if (!Q_stricmp(a, "speed") && Cmd_Argc() > 2) {
        Cvar_Set("demo_camSpeed", Cmd_Argv(2));
    } else if (!Q_stricmp(a, "save")) {
        DE_SaveCam();
        Com_Printf("Demo editor: saved demos/cameras/%s.cam\n", de.baseName);
    } else if (!Q_stricmp(a, "load")) {
        DE_LoadCam();
    } else if (!Q_stricmp(a, "set") && Cmd_Argc() >= 8) {
        int k;
        for (k = 0; k < 3; k++) {
            de.camOrg[k] = atof(Cmd_Argv(2 + k));
            de.camAng[k] = atof(Cmd_Argv(5 + k));
        }
        de.freecam = qtrue;
    } else if (!Q_stricmp(a, "chase")) {
        // put the camera around a player, looking at him: chase [dist] [yaw offset] [height] [slot]
        // (no slot = the recorded player; any other slot is found among this snapshot's entities)
        float  dist = Cmd_Argc() > 2 ? atof(Cmd_Argv(2)) : 160.0f;
        float  yo   = Cmd_Argc() > 3 ? atof(Cmd_Argv(3)) : 0.0f;
        float  hgt  = Cmd_Argc() > 4 ? atof(Cmd_Argv(4)) : 60.0f;
        vec3_t fwd, tgt, d, ya;

        float  baseYaw = cl.snap.ps.viewangles[YAW];
        int    slot    = Cmd_Argc() > 5 ? atoi(Cmd_Argv(5)) : cl.snap.ps.clientNum;

        VectorCopy(cl.snap.ps.origin, tgt);
        if (slot != cl.snap.ps.clientNum) {
            int k, found = 0;
            for (k = 0; k < cl.snap.numEntities; k++) {
                entityState_t *es = &cl.parseEntities[(cl.snap.parseEntitiesNum + k) & (MAX_PARSE_ENTITIES - 1)];
                if (es->number == slot) {
                    VectorCopy(es->origin, tgt);
                    baseYaw = es->angles[YAW];
                    found   = 1;
                    break;
                }
            }
            if (!found) {
                Com_Printf("Demo editor: player %d is not in view of this snapshot\n", slot);
                return;
            }
        }
        VectorSet(ya, 0, baseYaw + yo, 0);
        AngleVectors(ya, fwd, NULL, NULL);
        tgt[2] += 44.0f;
        VectorMA(tgt, -dist, fwd, de.camOrg);
        de.camOrg[2] += hgt - 44.0f;
        VectorSubtract(tgt, de.camOrg, d);
        vectoangles(d, de.camAng);
        de.camAng[PITCH] = AngleNormalize180(de.camAng[PITCH]);
        de.camAng[ROLL]  = 0;
        de.freecam       = qtrue;
    } else if (!Q_stricmp(a, "where")) {
        Com_Printf(
            "camera %.1f %.1f %.1f  angles %.1f %.1f %.1f  fov %g\n", de.camOrg[0], de.camOrg[1], de.camOrg[2],
            de.camAng[0], de.camAng[1], de.camAng[2], demo_fov->value
        );
    } else {
        Com_Printf("demo_camera [toggle|on|off|fov <deg>|speed <u/s>|save|load|where|chase [dist] [yaw] [height] [slot]|set x y z pitch yaw roll]\n");
    }
}

static int DE_NearestWp(void)
{
    int    i, best = -1;
    float  bd = 1e30f;
    vec3_t o, a, d;
    float  f;

    DE_CurrentCamera(o, a, &f);
    for (i = 0; i < de.numWp; i++) {
        VectorSubtract(de.wp[i].org, o, d);
        if (VectorLength(d) < bd) {
            bd   = VectorLength(d);
            best = i;
        }
    }
    return best;
}

static void DE_Waypoint_f(void)
{
    const char *a = Cmd_Argc() > 1 ? Cmd_Argv(1) : "add";
    int         i, n;
    char        tb[32];

    if (!DE_Ready()) {
        return;
    }
    n = (Cmd_Argc() > 2) ? atoi(Cmd_Argv(2)) - 1 : -1;
    if (!Q_stricmp(a, "add")) {
        DE_AddWaypoint();
    } else if (!Q_stricmp(a, "update")) {
        if (n < 0) {
            n = DE_NearestWp();
        }
        if (n < 0 || n >= de.numWp) {
            Com_Printf("Demo editor: no such waypoint\n");
            return;
        }
        DE_CurrentCamera(de.wp[n].org, de.wp[n].ang, &de.wp[n].fov);
        if (Cmd_Argc() > 3 && !Q_stricmp(Cmd_Argv(3), "retime")) {
            de.wp[n].time = DE_FreeWpTime((int)DE_DisplayMs(), n);
        }
        // re-sort after a time change
        {
            deWaypoint_t w = de.wp[n];
            for (i = n; i < de.numWp - 1; i++) {
                de.wp[i] = de.wp[i + 1];
            }
            de.numWp--;
            for (i = de.numWp; i > 0 && de.wp[i - 1].time > w.time; i--) {
                de.wp[i] = de.wp[i - 1];
            }
            de.wp[i] = w;
            de.numWp++;
            Com_Printf("Demo editor: waypoint updated (now %d of %d)\n", i + 1, de.numWp);
        }
        DE_SaveCam();
    } else if (!Q_stricmp(a, "delete") || !Q_stricmp(a, "del")) {
        if (n < 0) {
            n = de.numWp - 1;
        }
        if (n < 0 || n >= de.numWp) {
            Com_Printf("Demo editor: no such waypoint\n");
            return;
        }
        for (i = n; i < de.numWp - 1; i++) {
            de.wp[i] = de.wp[i + 1];
        }
        de.numWp--;
        DE_SaveCam();
        Com_Printf("Demo editor: waypoint %d deleted, %d left\n", n + 1, de.numWp);
    } else if (!Q_stricmp(a, "goto")) {
        if (n < 0 || n >= de.numWp) {
            Com_Printf("demo_waypoint goto <n>\n");
            return;
        }
        DE_SeekDisplay(de.wp[n].time);
        VectorCopy(de.wp[n].org, de.camOrg);
        VectorCopy(de.wp[n].ang, de.camAng);
        de.freecam = qtrue;
        de.paused  = qtrue;
    } else if (!Q_stricmp(a, "speed")) {
        // speed <x> (the nearest waypoint) | speed <n> <x>: the playback speed the path ramps to there
        float s;
        if (Cmd_Argc() >= 4) {
            n = atoi(Cmd_Argv(2)) - 1;
            s = atof(Cmd_Argv(3));
        } else if (Cmd_Argc() == 3) {
            n = DE_NearestWp();
            s = atof(Cmd_Argv(2));
        } else {
            Com_Printf("demo_waypoint speed [n] <x>   e.g. 0.25 for quarter-speed slow motion, 1 for normal\n");
            return;
        }
        if (n < 0 || n >= de.numWp) {
            Com_Printf("Demo editor: no such waypoint\n");
            return;
        }
        if (s < 0.05f || s > 16.0f) {
            Com_Printf("Demo editor: speed must be 0.05 - 16\n");
            return;
        }
        de.wp[n].speed = s;
        DE_SaveCam();
        Com_Printf("Demo editor: waypoint %d plays at %gx\n", n + 1, s);
    } else if (!Q_stricmp(a, "list")) {
        for (i = 0; i < de.numWp; i++) {
            DE_FmtTime(de.wp[i].time / 1000.0f, tb, sizeof(tb));
            Com_Printf(
                "%2d  %s  %.0f %.0f %.0f  (%.0f %.0f %.0f)  fov %g  %gx\n", i + 1, tb, de.wp[i].org[0], de.wp[i].org[1],
                de.wp[i].org[2], de.wp[i].ang[0], de.wp[i].ang[1], de.wp[i].ang[2], de.wp[i].fov, DE_WpSpeed(i)
            );
        }
        Com_Printf("%d waypoint(s)%s\n", de.numWp, de.pathRealtime && de.numWp > 1 ? ", timed path" : "");
        if (de.lockMode == DE_LOCK_FOLLOW) {
            Com_Printf("aim: follows player %d\n", de.lockSlot);
        } else if (de.lockMode == DE_LOCK_POINT) {
            Com_Printf("aim: looks at %.0f %.0f %.0f\n", de.lockPoint[0], de.lockPoint[1], de.lockPoint[2]);
        }
    } else {
        Com_Printf("demo_waypoint [add|update [n] [retime]|delete [n]|goto <n>|speed [n] <x>|list]\n");
    }
}

static void DE_Path_f(void)
{
    const char *a = Cmd_Argc() > 1 ? Cmd_Argv(1) : "toggle";

    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "play")) {
        DE_PathPlay();
    } else if (!Q_stricmp(a, "stop")) {
        DE_PathStop();
    } else if (!Q_stricmp(a, "toggle")) {
        if (de.pathPlaying) {
            DE_PathStop();
        } else {
            DE_PathPlay();
        }
    } else if (!Q_stricmp(a, "timed")) {
        // timed [on | off]: even steps of demo_pathSegTime seconds, whatever moments the waypoints are on
        qboolean on = !de.pathRealtime;
        if (Cmd_Argc() > 2) {
            on = (!Q_stricmp(Cmd_Argv(2), "on") || atoi(Cmd_Argv(2))) ? qtrue : qfalse;
        }
        DE_PathStop();
        de.pathRealtime = on;
        if (!on) {
            DE_SpreadWps();
        }
        DE_SaveCam();
        if (on) {
            DE_Toast("TIMED PATH   on: %.1f s from waypoint to waypoint", demo_pathSegTime->value);
        } else {
            DE_Toast("TIMED PATH   off: the waypoints' own moments count");
        }
        Com_Printf("Demo editor: timed path %s\n", on ? "on" : "off");
    } else if (!Q_stricmp(a, "follow")) {
        // follow [slot | off]: the camera keeps that player centred while the path moves it
        if (Cmd_Argc() > 2 && !Q_stricmp(Cmd_Argv(2), "off")) {
            de.lockMode = DE_LOCK_OFF;
            Com_Printf("Demo editor: path aim is the waypoints' own\n");
        } else {
            vec3_t tmp;
            de.lockSlot = Cmd_Argc() > 2 ? atoi(Cmd_Argv(2)) : cl.snap.ps.clientNum;
            de.lockMode = DE_LOCK_FOLLOW;
            Com_Printf(
                "Demo editor: path follows player %d%s\n", de.lockSlot,
                DE_SnapPlayerPos(&cl.snap, de.lockSlot, tmp) ? "" : " (not in this snapshot right now)"
            );
        }
        DE_SaveCam();
    } else if (!Q_stricmp(a, "lookat")) {
        // lookat [x y z | off]: no point = what the centre of the current view is on
        if (Cmd_Argc() > 2 && !Q_stricmp(Cmd_Argv(2), "off")) {
            de.lockMode = DE_LOCK_OFF;
            Com_Printf("Demo editor: path aim is the waypoints' own\n");
        } else if (Cmd_Argc() >= 5) {
            int k;
            for (k = 0; k < 3; k++) {
                de.lockPoint[k] = atof(Cmd_Argv(2 + k));
            }
            de.lockMode = DE_LOCK_POINT;
        } else {
            vec3_t  org, ang, fwd, end;
            float   fov;
            trace_t tr;
            DE_CurrentCamera(org, ang, &fov);
            AngleVectors(ang, fwd, NULL, NULL);
            VectorMA(org, 8192.0f, fwd, end);
            CM_BoxTrace(&tr, org, end, vec3_origin, vec3_origin, 0, CONTENTS_SOLID, qfalse);
            VectorCopy(tr.endpos, de.lockPoint);
            de.lockMode = DE_LOCK_POINT;
        }
        if (de.lockMode == DE_LOCK_POINT) {
            Com_Printf(
                "Demo editor: path looks at %.0f %.0f %.0f\n", de.lockPoint[0], de.lockPoint[1], de.lockPoint[2]
            );
        }
        DE_SaveCam();
    } else {
        Com_Printf("demo_path [play|stop|toggle|timed [on|off]|follow [slot|off]|lookat [x y z|off]]\n");
    }
}

static void DE_CameraClear_f(void)
{
    if (!DE_Ready()) {
        return;
    }
    de.numWp        = 0;
    de.pathRealtime = qfalse;
    de.pathPlaying  = qfalse;
    DE_SaveCam();
    Com_Printf("Demo editor: all waypoints cleared\n");
}

static void DE_HideHud_f(void)
{
    if (Cmd_Argc() > 1) {
        DE_SetHud(atoi(Cmd_Argv(1)));
    } else {
        DE_CycleHud();
    }
}

// cleanhud [0|1] - every HUD element off / back, in play or in a demo (KP Minus)
static void DE_CleanHud_f(void)
{
    if (Cmd_Argc() > 1) {
        DE_SetHud(atoi(Cmd_Argv(1)) ? 2 : 0);
    } else {
        DE_SetHud(s_hudMode ? 0 : 2);
    }
}

// filter [next | prev | off | list | <number> | <name>]   (KP* / KP/)
static void DE_Filter_f(void)
{
    const char *a;
    int         i, cur = r_ppFilterCv->integer;

    if (Cmd_Argc() < 2) {
        DE_SetFilter(cur + 1);
        return;
    }
    a = Cmd_ArgsFrom(1);
    if (!Q_stricmp(a, "next")) {
        DE_SetFilter(cur + 1);
    } else if (!Q_stricmp(a, "prev")) {
        DE_SetFilter(cur - 1);
    } else if (!Q_stricmp(a, "off")) {
        DE_SetFilter(0);
    } else if (!Q_stricmp(a, "list")) {
        for (i = 0; i <= HZM_NUM_FILTERS; i++) {
            Com_Printf("  %2d  %s%s\n", i, hzmFilterNames[i], i == cur ? "  <" : "");
        }
        Com_Printf("filter <number | name | next | prev | off>   r_ppFilterStrength 0..1 fades it\n");
    } else if (a[0] >= '0' && a[0] <= '9') {
        DE_SetFilter(atoi(a));
    } else {
        for (i = 0; i <= HZM_NUM_FILTERS; i++) {
            if (!Q_stricmpn(a, hzmFilterNames[i], strlen(a))) {
                DE_SetFilter(i);
                return;
            }
        }
        Com_Printf("No filter called \"%s\" (filter list)\n", a);
    }
}

static void DE_Names_f(void)
{
    int i, n = 0;

    if (!DE_Ready()) {
        return;
    }
    for (i = 0; i < MAX_CLIENTS; i++) {
        if (!DE_CS(CS_PLAYERS + i)[0]) {
            continue;
        }
        if (de.alias[i][0]) {
            Com_Printf("  slot %2d: %s  ^7->  %s\n", i, de.origName[i], de.alias[i]);
        } else {
            Com_Printf("  slot %2d: %s\n", i, de.origName[i]);
        }
        n++;
    }
    Com_Printf("%d player(s). demo_setname <slot> \"New name\"  ( - restores the recorded name)\n", n);
}

static void DE_SetName_f(void)
{
    int  slot;
    char clean[MAX_NAME_LENGTH];

    if (!DE_Ready()) {
        return;
    }
    if (Cmd_Argc() < 3) {
        Com_Printf("demo_setname <slot> \"New name\"   (use - to restore the recorded name)\n");
        return;
    }
    slot = atoi(Cmd_Argv(1));
    if (slot < 0 || slot >= MAX_CLIENTS) {
        Com_Printf("Demo editor: slot out of range (0-%d)\n", MAX_CLIENTS - 1);
        return;
    }
    if (!strcmp(Cmd_Argv(2), "-")) {
        de.alias[slot][0] = 0;
    } else {
        DE_CleanName(Cmd_ArgsFrom(2), clean, sizeof(clean));
        if (!clean[0]) {
            Com_Printf("Demo editor: empty name\n");
            return;
        }
        Q_strncpyz(de.alias[slot], clean, sizeof(de.alias[slot]));
    }
    DE_ApplyAlias(slot, qtrue);
    DE_SaveNames();
    Com_Printf(
        "Demo editor: slot %d is now \"%s\"\n", slot, de.alias[slot][0] ? de.alias[slot] : de.origName[slot]
    );
}

/*
==================
TIMELINE - a YouTube-style bar along the bottom while a demo plays with the full HUD

The length, the level boundaries and the kill / death / objective markers come from a second read of the
demo file (TL_ScanStep, a few ms a frame, so a long demo never stalls a frame). It reads each message only
up to its snapshot's server time: server commands come before svc_snapshot in every message, and a
gamestate starts a new level. Its display clock is the same one the editor runs (segBase): a level starts
one snapshot (DE_SegStartGap) after the previous level's last snapshot.

The mouse drives a cursor of its own (TL_CursorActive): always while you watch through the recorded
player's eyes, and while the right button is held with the free camera on (the mouse turns the camera
otherwise). Click the bar to jump, drag to scrub (the seeks are throttled, and stay inside the level
that is loaded; letting go lands anywhere, loading another level if it must). Never drawn in the clean
HUD modes or into an F10 render.
==================
*/
#define TL_MAX_SEG  32
#define TL_MAX_MARK 1024

// KILL = a player or allied death, FRAG = an enemy soldier killed (by anyone). The highlights (v1.10.56):
// PKILL = a kill by the recorded player (the server's kill confirmation, CGM_NOTIFY_KILL), MULTI = kills
// chained within TL_MULTI_MS, BOOM = a big explosion (not grenades), VEH = a vehicle destroyed (a wreck model
// appears)
enum { TLM_KILL, TLM_DEATH, TLM_OBJ, TLM_WP, TLM_FRAG, TLM_PKILL, TLM_MULTI, TLM_BOOM, TLM_VEH };
#define TL_MULTI_MS 4000

typedef struct {
    int  ms;     // display ms, -1 until the message's snapshot is read
    int  ms2;    // the end of what it marks (a multi-kill's last kill), 0 = the same moment
    int  kind;
    int  score;  // how much of a highlight it is (TL_JumpMark, the highlight reel)
    int  guess;  // a kill worked out from aim + fire (hardcore sends no kill confirmations): dropped if any came
    char label[96];
    char victim[MAX_NAME_LENGTH];
} tlMark_t;
static void AR_NoteKillMark(tlMark_t *m); // [v1.10.62] the auto highlight reel
static qboolean AR_KillCounted(void);

static struct {
    char         file[MAX_OSPATH]; // the demo file the scan belongs to
    fileHandle_t f;
    qboolean     scanning, done;
    int          bytes, msgs, t0;
    int          numSeg;
    int          segStart[TL_MAX_SEG]; // display ms
    int          segFirst[TL_MAX_SEG], segLast[TL_MAX_SEG];
    qboolean     segHasSnap[TL_MAX_SEG];
    int          cmdSeq;
    int          pendFrom;
    tlMark_t     mark[TL_MAX_MARK];
    int          numMark;
    int          objFlags[MAX_OBJECTIVES];
    // a full decode of every snapshot (CL_ParseSnapshot / CL_ParsePacketEntities, into the scan's own buffers):
    // an AI that dies gets EF_DEAD on its entity (actor.cpp, bug-780)
    playerState_t ps[PACKET_BACKUP];
    struct {
        int msg, first, num;
    } sn[PACKET_BACKUP];               // msg -1 = not decoded
    entityState_t *base;               // MAX_GENTITIES baselines, from each level's gamestate
    entityState_t *ents;               // MAX_PARSE_ENTITIES ring
    int            parseNum;
    int           *seenMsg;            // MAX_GENTITIES: the message an entity was last seen in (this level)
    int           *lastFlags;          // and its eFlags then
    int            decoded, skipped, aiDeaths;
    char         objText[MAX_OBJECTIVES][MAX_STRING_CHARS / 4];
    // highlights
    int            protocol;           // from the file name (.dm_17): cgame messages are only read for 15+
    int            curMs, curSlot;     // the snapshot just read: display ms, ring slot (-1 none)
    int            lastKillMs[2], chainN[2], chainMark[2]; // [0] confirmed kills, [1] guessed ones
    int            cgmKills, lastClip, lastFireMs;
    int            boomMark, vehMark;
    int           *lastModel;          // MAX_GENTITIES: modelindex when last seen
    int            pkills, booms, vehs;
    // HZM coop [v1.10.59] the stats overlay: the recorded player's shots and hits, sampled over the demo
    int            shots, hits, numShotSamp;
    int            clipChanges, clipMax, cgmHits;   // the print's diagnostics
    int            shotSamp[4096][3];  // display ms, shots so far, hits so far (a row when either changes)
} tl;
static char s_tlModel[MAX_MODELS][64]; // CS_MODELS of the level being scanned
static void TL_StatSample(void);       // [v1.10.59]

// the cursor, the drag, the hover (per demo play, not per file)
static struct {
    float    x, y;
    qboolean placed;
    int      movedAt;
    qboolean rmb;
    qboolean drag;
    qboolean wasPaused;
    int      dragMs, lastSeekMs, nextSeekAt;
    float    pressX; // where the drag began: no scrub seek until the mouse moves (a marker press keeps its moment)
    qboolean hoverBar, hoverPanel, hoverPlay;
    int      hoverMs;
    int      hoverMark; // index into the merged list below, -1 none
} tlc;

static cvar_t *demo_timeline;
static cvar_t *demo_tlDump;

static void TL_ResetInput(void)
{
    tlc.drag = qfalse;
    tlc.rmb  = qfalse;
}
static char    s_demoFile[MAX_OSPATH];
static byte    s_tlMsg[MAX_MSGLEN];
int            CL_FontStringWidth(fontheader_t *pFont, const char *pszString, int iMaxLen); // cl_ui.cpp

void CL_DemoEd_SetFile(const char *name)
{
    Q_strncpyz(s_demoFile, name, sizeof(s_demoFile));
}

static int TL_TotalMs(void)
{
    int k = tl.numSeg - 1, t;
    if (k < 0) {
        return 0;
    }
    t = tl.segStart[k] + (tl.segHasSnap[k] ? tl.segLast[k] - tl.segFirst[k] : 0);
    if (!tl.done && DE_DisplayMs() > t) {
        t = (int)DE_DisplayMs();
    }
    return t > 1 ? t : 1;
}

// end of the level that is loaded, display ms
static int TL_SegEndMs(int seg)
{
    if (seg < 0 || seg >= tl.numSeg) {
        return TL_TotalMs();
    }
    if (seg + 1 < tl.numSeg) {
        return tl.segStart[seg + 1] - DE_SegStartGap();
    }
    return TL_TotalMs();
}

static const char *TL_Quoted(const char *s, char *out, int size)
{
    int n = 0;
    while (*s && *s != '"') {
        s++;
    }
    if (*s != '"') {
        out[0] = 0;
        return s;
    }
    s++;
    while (*s && *s != '"') {
        if (n < size - 1) {
            out[n++] = *s;
        }
        s++;
    }
    out[n] = 0;
    return *s ? s + 1 : s;
}

static tlMark_t *TL_NewMark(int kind)
{
    tlMark_t *m;
    if (tl.numMark >= TL_MAX_MARK) {
        return NULL;
    }
    m = &tl.mark[tl.numMark++];
    memset(m, 0, sizeof(*m));
    m->ms   = -1;
    m->kind = kind;
    return m;
}

// a wreck model: what the scripts swap in when a vehicle is destroyed (models/vehicles/*_d.tik, *destroyed*)
static qboolean TL_IsWreck(const char *m)
{
    if (Q_stricmpn(m, "models/vehicles/", 16) && Q_stricmpn(m, "vehicles/", 9)) {
        return qfalse;
    }
    return (Q_stristr(m, "_d.tik") || Q_stristr(m, "_d_") || Q_stristr(m, "destroyed")) ? qtrue : qfalse;
}

static void TL_WreckName(const char *m, char *out, int size)
{
    static const char *names[][2] = {
        {"kingtank", "King Tiger"}, {"tigertank", "Tiger tank"}, {"panzerwerfer", "Panzerwerfer"},
        {"panzer", "Panzer"}, {"t34", "T-34"},
        {"opeltruck", "Opel truck"}, {"bmwbike", "motorcycle"}, {"halftrack", "halftrack"}, {"sdkfz", "halftrack"},
        {"jeep", "jeep"}, {"sherman", "Sherman"}, {"flak", "flak gun"}, {"stug", "StuG"}, {"kubel", "Kubelwagen"},
        {"stuka", "Stuka"}, {"c47", "C-47"}, {"fockwulf", "Fw 190"}, {"gmc", "GMC truck"}, {"oiltanker", "fuel truck"},
        {"trooptruck", "troop truck"}, {"churchill", "Churchill"},
    };
    int i;
    for (i = 0; i < (int)ARRAY_LEN(names); i++) {
        if (Q_stristr(m, names[i][0])) {
            Q_strncpyz(out, names[i][1], size);
            return;
        }
    }
    Q_strncpyz(out, "vehicle", size);
}

// [v1.10.59] one row of the shots / hits history (at the snapshot being read)
static void TL_StatSample(void)
{
    int n = tl.numShotSamp;
    if (tl.curMs < 0) {
        return;
    }
    if (n > 0 && tl.shotSamp[n - 1][0] == tl.curMs) {
        n--; // the same moment: update its row
    } else if (n >= 4096) {
        return;
    }
    tl.shotSamp[n][0] = tl.curMs;
    tl.shotSamp[n][1] = tl.shots;
    tl.shotSamp[n][2] = tl.hits;
    tl.numShotSamp    = n + 1;
}

static void TL_NoteKill(int g)
{
    tlMark_t *m;
    int       t = tl.curMs;
    if (t < 0) {
        return;
    }
    if (AR_KillCounted()) {
        return; // [v1.10.62] the headshot cue already counted this kill
    }
    if (!g) {
        tl.cgmKills++;
    }
    tl.pkills++;
    if ((m = TL_NewMark(TLM_PKILL))) {
        m->ms    = t;
        m->score = 4;
        m->guess = g;
        Q_strncpyz(m->label, "Kill", sizeof(m->label));
        AR_NoteKillMark(m); // [v1.10.62] a headshot / long shot just before it upgrades it
    }
    if (tl.chainN[g] > 0 && t - tl.lastKillMs[g] <= TL_MULTI_MS) {
        tl.chainN[g]++;
        if (tl.chainN[g] == 2) {
            // the chain's first kill is the mark just before this one
            tlMark_t *mm    = TL_NewMark(TLM_MULTI);
            tl.chainMark[g] = mm ? (int)(mm - tl.mark) : -1;
            if (mm) {
                mm->ms    = tl.lastKillMs[g];
                mm->guess = g;
            }
        }
        if (tl.chainMark[g] >= 0 && tl.chainMark[g] < tl.numMark) {
            tlMark_t *mm = &tl.mark[tl.chainMark[g]];
            static const char *word[] = {"", "", "Double kill", "Triple kill", "Quad kill"};
            mm->ms2   = t;
            mm->score = 8 + 2 * (tl.chainN[g] - 2);
            if (tl.chainN[g] <= 4) {
                Q_strncpyz(mm->label, word[tl.chainN[g]], sizeof(mm->label));
            } else {
                Com_sprintf(mm->label, sizeof(mm->label), "Multi-kill x%d", tl.chainN[g]);
            }
        }
    } else {
        tl.chainN[g]    = 1;
        tl.chainMark[g] = -1;
    }
    tl.lastKillMs[g] = t;
}

// hardcore sends no kill confirmation: an enemy dying within a moment of the recorded player firing (the clip
// went down), close to the middle of their aim, is taken as their kill
static void TL_GuessKill(const entityState_t *es)
{
    const playerState_t *ps;
    vec3_t               eye, fwd, to;
    float                d;
    if (tl.curSlot < 0 || tl.curMs - tl.lastFireMs > 700) {
        return;
    }
    ps = &tl.ps[tl.curSlot];
    VectorCopy(ps->origin, eye);
    eye[2] += ps->viewheight;
    AngleVectors(ps->viewangles, fwd, NULL, NULL);
    VectorSubtract(es->origin, eye, to);
    to[2] += 40.0f; // the chest, not the feet
    d = VectorNormalize(to);
    if (DotProduct(to, fwd) > (d < 250.0f ? 0.80f : 0.978f)) { // within ~12 degrees (wider up close)
        TL_NoteKill(1);
    }
}

static void TL_NoteBoom(int type, const vec3_t pos)
{
    static const char *what[] = {"", "Grenade", "Explosion", "Heavy shell explosion", "Tank shell explosion"};
    tlMark_t *m = NULL;
    float     d = 99999.0f;
    int       sc;
    if (type < 2 || type > 4 || tl.curMs < 0) {
        return; // grenades go off all the time: not a highlight
    }
    if (tl.curSlot >= 0) {
        vec3_t v;
        VectorSubtract(pos, tl.ps[tl.curSlot].origin, v);
        d = VectorLength(v);
    }
    sc = 3 + type + (d < 800.0f ? 2 : 0) - (d > 3000.0f ? 3 : 0);
    tl.booms++;
    if (tl.boomMark >= 0 && tl.boomMark < tl.numMark && tl.curMs - tl.mark[tl.boomMark].ms2 <= 1500) {
        m = &tl.mark[tl.boomMark]; // a barrage: one mark
        m->ms2 = tl.curMs;
        if (sc <= m->score) {
            return;
        }
    } else if ((m = TL_NewMark(TLM_BOOM))) {
        m->ms = m->ms2 = tl.curMs;
        tl.boomMark    = (int)(m - tl.mark);
    }
    if (m) {
        m->score = sc;
        Com_sprintf(m->label, sizeof(m->label), "%s%s", what[type], d < 800.0f ? " (close)" : "");
    }
}

// the cgame messages after a snapshot (CG_ParseCGMessage_ver_15, read only): kill confirmations, explosions
static void TL_ParseCGM(msg_t *m)
{
    int    type, i, n;
    vec3_t v;
    do {
        type = MSG_ReadBits(m, 6);
        if (demo_tlDump && demo_tlDump->integer) {
            Com_Printf("^~^~^ TLCGM %d\n", type);
        }
        switch (type) {
        case CGM_BULLET_1:
        case CGM_BULLET_2:
        case CGM_BULLET_5:
        case CGM_BULLET_NO_BARREL_1:
        case CGM_BULLET_NO_BARREL_2:
            n = (type == CGM_BULLET_1 || type == CGM_BULLET_NO_BARREL_1) ? 9 : 6;
            for (i = 0; i < n; i++) {
                MSG_ReadCoord(m);
            }
            MSG_ReadBits(m, 2);
            if (MSG_ReadBits(m, 1)) {
                MSG_ReadBits(m, 10);
            }
            break;
        case CGM_BULLET_3:
        case CGM_BULLET_4:
            if (type == CGM_BULLET_3) {
                MSG_ReadCoord(m);
                MSG_ReadCoord(m);
                MSG_ReadCoord(m);
                MSG_ReadBits(m, 6);
            }
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadBits(m, 2);
            if (MSG_ReadBits(m, 1)) {
                MSG_ReadBits(m, 10);
            }
            n = MSG_ReadBits(m, 6);
            for (i = 0; i < n * 3; i++) {
                MSG_ReadCoord(m);
            }
            break;
        case CGM_BULLET_6:
        case CGM_BULLET_7:
        case CGM_BULLET_8:
        case CGM_BULLET_9:
        case CGM_BULLET_10:
        case CGM_BULLET_11:
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadDir(m, v);
            MSG_ReadBits(m, 2);
            break;
        case CGM_MELEE_IMPACT:
            for (i = 0; i < 6; i++) {
                MSG_ReadCoord(m);
            }
            break;
        case CGM_EXPLOSION_EFFECT_1:
        case CGM_EXPLOSION_EFFECT_2:
        case CGM_EXPLOSION_EFFECT_3:
        case CGM_EXPLOSION_EFFECT_4:
            v[0] = MSG_ReadCoord(m);
            v[1] = MSG_ReadCoord(m);
            v[2] = MSG_ReadCoord(m);
            TL_NoteBoom(type - CGM_EXPLOSION_EFFECT_1 + 1, v);
            break;
        case CGM_MAKE_EFFECT_1:
        case CGM_MAKE_EFFECT_2:
        case CGM_MAKE_EFFECT_3:
        case CGM_MAKE_EFFECT_4:
        case CGM_MAKE_EFFECT_5:
        case CGM_MAKE_EFFECT_6:
        case CGM_MAKE_EFFECT_7:
        case CGM_MAKE_EFFECT_8:
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadDir(m, v);
            break;
        case CGM_MAKE_CRATE_DEBRIS:
        case CGM_MAKE_WINDOW_DEBRIS:
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadByte(m);
            break;
        case CGM_HUDDRAW_SHADER:
        case CGM_HUDDRAW_STRING:
        case CGM_HUDDRAW_FONT:
            MSG_ReadByte(m);
            MSG_ReadString(m);
            break;
        case CGM_HUDDRAW_ALIGN:
            MSG_ReadByte(m);
            MSG_ReadBits(m, 4);
            break;
        case CGM_HUDDRAW_RECT:
            MSG_ReadByte(m);
            for (i = 0; i < 4; i++) {
                MSG_ReadShort(m);
            }
            break;
        case CGM_HUDDRAW_VIRTUALSIZE:
            MSG_ReadByte(m);
            MSG_ReadBits(m, 1);
            break;
        case CGM_HUDDRAW_COLOR:
            for (i = 0; i < 4; i++) {
                MSG_ReadByte(m);
            }
            break;
        case CGM_HUDDRAW_ALPHA:
            MSG_ReadByte(m);
            MSG_ReadByte(m);
            break;
        case CGM_NOTIFY_HIT:
            tl.hits++; // [v1.10.59] the stats overlay's accuracy
            TL_StatSample();
            break;
        case CGM_NOTIFY_KILL:
            TL_NoteKill(0);
            break;
        case CGM_VOICE_CHAT:
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadCoord(m);
            MSG_ReadBits(m, 7);
            MSG_ReadString(m);
            break;
        case CGM_FENCEPOST:
            for (i = 0; i < 6; i++) {
                MSG_ReadCoord(m);
            }
            MSG_ReadByte(m);
            MSG_ReadByte(m);
            break;
        default:
            return; // not one we know: stop reading this message
        }
    } while (m->readcount <= m->cursize && MSG_ReadBits(m, 1));
}

static void TL_Command(const char *s)
{
    if (strstr(s, "set coop_hsCue")) {
        AR_NoteHeadshot(); // [v1.10.62] the server's headshot-kill cue to the recorded player (sentient.cpp)
    }
    if (demo_tlDump && demo_tlDump->integer) {
        Com_Printf("^~^~^ TLCMD seg=%d %.150s\n", tl.numSeg, s);
    }
    if (!strncmp(s, "printdeathmsg ", 14)) {
        char      s1[64], s2[64], att[MAX_NAME_LENGTH], vic[MAX_NAME_LENGTH], a[MAX_NAME_LENGTH], v[MAX_NAME_LENGTH];
        const char *p = s + 14;
        tlMark_t  *m;
        p = TL_Quoted(p, s1, sizeof(s1));
        p = TL_Quoted(p, s2, sizeof(s2));
        p = TL_Quoted(p, att, sizeof(att));
        p = TL_Quoted(p, vic, sizeof(vic));
        while (*p == ' ') {
            p++;
        }
        DE_CleanName(att, a, sizeof(a));
        DE_CleanName(vic, v, sizeof(v));
        if (!v[0] || !(m = TL_NewMark(TLM_KILL))) {
            return;
        }
        Q_strncpyz(m->victim, v, sizeof(m->victim));
        // the cgame's own obituary wording (CG_ServerCommand printdeathmsg): "x" is an empty part;
        // type p = killed by a player, s = suicide, w = the world (and every AI kill in coop)
        if (s1[0] == 'x' && !s1[1]) {
            s1[0] = 0;
        }
        if (s2[0] == 'x' && !s2[1]) {
            s2[0] = 0;
        }
        if (tolower(*p) == 'p' && a[0]) {
            Com_sprintf(m->label, sizeof(m->label), "%s %s %s%s", v, s1[0] ? s1 : "killed by", a, s2);
        } else {
            Com_sprintf(m->label, sizeof(m->label), "%s %s", v, s1[0] ? s1 : "died");
        }
        return;
    }
    if (!strncmp(s, "cs ", 3)) {
        int         idx = atoi(s + 3), o, flags;
        const char *p   = s + 3;
        char        val[MAX_STRING_CHARS], text[MAX_STRING_CHARS / 4];
        tlMark_t   *m;

        if (idx >= CS_MODELS && idx < CS_MODELS + MAX_MODELS) {
            while (*p && *p != ' ') {
                p++;
            }
            while (*p == ' ') {
                p++;
            }
            if (*p == '"') {
                TL_Quoted(p, val, sizeof(val));
            } else {
                Q_strncpyz(val, p, sizeof(val));
            }
            Q_strncpyz(s_tlModel[idx - CS_MODELS], val, sizeof(s_tlModel[0]));
            return;
        }
        if (idx < CS_OBJECTIVES || idx >= CS_OBJECTIVES + MAX_OBJECTIVES) {
            return;
        }
        o = idx - CS_OBJECTIVES;
        while (*p && *p != ' ') {
            p++;
        }
        while (*p == ' ') {
            p++;
        }
        if (*p == '"') {
            TL_Quoted(p, val, sizeof(val));
        } else {
            Q_strncpyz(val, p, sizeof(val));
        }
        flags = atoi(Info_ValueForKey(val, "flags"));
        Q_strncpyz(text, Info_ValueForKey(val, "text"), sizeof(text));
        if (flags == tl.objFlags[o] && !strcmp(text, tl.objText[o])) {
            return; // the same objective pushed again
        }
        tl.objFlags[o] = flags;
        Q_strncpyz(tl.objText[o], text, sizeof(tl.objText[o]));
        if (flags == OBJ_FLAG_NONE || (flags & OBJ_FLAG_HIDDEN) || !text[0] || !(m = TL_NewMark(TLM_OBJ))) {
            return;
        }
        Com_sprintf(
            m->label, sizeof(m->label), "%s: %s", (flags & OBJ_FLAG_COMPLETED) ? "Objective complete" : "Objective", text
        );
        m->score = (flags & OBJ_FLAG_COMPLETED) ? 8 : 2;
    }
}

static void TL_FinishPending(int ms)
{
    int i;
    for (i = tl.pendFrom; i < tl.numMark; i++) {
        if (tl.mark[i].ms < 0) {
            tl.mark[i].ms = ms;
        }
    }
    tl.pendFrom = tl.numMark;
}

static void TL_NewSegment(void)
{
    int k = tl.numSeg;
    if (k > 0) {
        TL_FinishPending(tl.segStart[k - 1] + (tl.segHasSnap[k - 1] ? tl.segLast[k - 1] - tl.segFirst[k - 1] : 0));
    }
    if (k >= TL_MAX_SEG) {
        return;
    }
    if (k == 0) {
        tl.segStart[0] = 0;
    } else {
        // the same sum CL_DemoEd_GamestateParsed makes
        tl.segStart[k] = tl.segStart[k - 1]
                       + (tl.segHasSnap[k - 1] ? tl.segLast[k - 1] - tl.segFirst[k - 1] + DE_SegStartGap() : 0);
    }
    tl.segHasSnap[k] = qfalse;
    tl.numSeg++;
    for (k = 0; k < PACKET_BACKUP; k++) {
        tl.sn[k].msg = -1;
    }
    if (tl.seenMsg) {
        memset(tl.seenMsg, 0xff, MAX_GENTITIES * sizeof(int));
    }
    memset(tl.objFlags, 0, sizeof(tl.objFlags));
    memset(tl.objText, 0, sizeof(tl.objText));
    memset(s_tlModel, 0, sizeof(s_tlModel));
    tl.chainN[0] = tl.chainN[1] = 0;
    tl.lastClip  = 0;
    tl.lastFireMs = -100000;
    tl.boomMark = tl.vehMark = -1;
    tl.curMs    = -1;
    tl.curSlot  = -1;
}

static void TL_DeltaEntity(msg_t *m, int newnum, entityState_t *old, qboolean unchanged, int *count)
{
    entityState_t *state = &tl.ents[tl.parseNum & (MAX_PARSE_ENTITIES - 1)];
    if (unchanged) {
        *state = *old;
    } else {
        MSG_ReadDeltaEntity(m, old, state, newnum, cls.serverFrameTime);
    }
    if (state->number == (MAX_GENTITIES - 1)) {
        return; // delta removed
    }
    tl.parseNum++;
    (*count)++;
}

// CL_ParsePacketEntities, on the scan's buffers
static void TL_ParseEntities(msg_t *m, int oldSlot, int newSlot)
{
    int            newnum, oldindex = 0, oldnum, count = 0;
    entityState_t *oldstate = NULL;

    tl.sn[newSlot].first = tl.parseNum;
#define TL_OLD()                                                                                                \
    do {                                                                                                        \
        if (oldSlot < 0 || oldindex >= tl.sn[oldSlot].num) {                                                    \
            oldnum = 99999;                                                                                     \
        } else {                                                                                                \
            oldstate = &tl.ents[(tl.sn[oldSlot].first + oldindex) & (MAX_PARSE_ENTITIES - 1)];                  \
            oldnum   = oldstate->number;                                                                        \
        }                                                                                                       \
    } while (0)
    TL_OLD();
    while (1) {
        newnum = MSG_ReadEntityNum(m);
        if (newnum == (MAX_GENTITIES - 1) || m->readcount > m->cursize) {
            break;
        }
        while (oldnum < newnum) {
            TL_DeltaEntity(m, oldnum, oldstate, qtrue, &count);
            oldindex++;
            TL_OLD();
        }
        if (oldnum == newnum) {
            TL_DeltaEntity(m, newnum, oldstate, qfalse, &count);
            oldindex++;
            TL_OLD();
            continue;
        }
        if (oldnum > newnum) {
            TL_DeltaEntity(m, newnum, &tl.base[newnum], qfalse, &count);
        }
    }
    while (oldnum != 99999) {
        TL_DeltaEntity(m, oldnum, oldstate, qtrue, &count);
        oldindex++;
        TL_OLD();
    }
#undef TL_OLD
    tl.sn[newSlot].num = count;
}

// a snapshot, after its server time: playerstate and entities; an AI turning EF_DEAD is a death marker
static void TL_ReadSnapshot(msg_t *m, int seq)
{
    byte area[MAX_MAP_AREA_BYTES];
    int  deltaB, alen, oldSlot = -1, slot = seq & PACKET_MASK, i;

    MSG_ReadByte(m); // serverTimeResidual
    deltaB = MSG_ReadByte(m);
    MSG_ReadByte(m); // snapFlags
    tl.sn[slot].msg = -1;
    if (!tl.ents) {
        return;
    }
    if (deltaB) {
        int dn = seq - deltaB;
        if (tl.sn[dn & PACKET_MASK].msg != dn) {
            tl.skipped++;
            return; // its base was not decoded: wait for a full snapshot
        }
        oldSlot = dn & PACKET_MASK;
    }
    alen = MSG_ReadByte(m);
    if (alen > (int)sizeof(area)) {
        return;
    }
    MSG_ReadData(m, area, alen);
    MSG_ReadDeltaPlayerstate(m, oldSlot >= 0 ? &tl.ps[oldSlot] : NULL, &tl.ps[slot], cls.serverFrameTime);
    TL_ParseEntities(m, oldSlot, slot);
    {
        // the snapshot's sounds come last (CL_ParseSnapshot): read past them, the cgame messages follow
        static server_sound_t snd[64];
        int                   nsnd = 0;
        MSG_ReadSounds(m, snd, &nsnd);
    }
    tl.sn[slot].msg = seq;
    tl.decoded++;
    {
        int clip = tl.ps[slot].stats[STAT_CLIPAMMO];
        if (clip != tl.lastClip) {
            tl.clipChanges++;
            if (demo_tlDump && demo_tlDump->integer) {
                Com_Printf("^~^~^ DEMOSTATS clip %d -> %d at %d ms (weapon %d)\n", tl.lastClip, clip, tl.curMs,
                           tl.ps[slot].stats[STAT_WEAPONS]);
            }
        }
        if (clip > tl.clipMax) {
            tl.clipMax = clip;
        }
        if (clip < tl.lastClip) {
            tl.lastFireMs = tl.curMs; // the clip went down: they fired
            if (tl.lastClip - clip <= 3) {
                tl.shots += tl.lastClip - clip; // [v1.10.59] rounds fired (a bigger drop is a weapon change)
                TL_StatSample();
            }
        }
        tl.lastClip = clip;
    }
    tl.curSlot = slot;

    for (i = 0; i < tl.sn[slot].num; i++) {
        const entityState_t *es = &tl.ents[(tl.sn[slot].first + i) & (MAX_PARSE_ENTITIES - 1)];
        int                  n  = es->number;
        if (n < 0 || n >= MAX_GENTITIES) {
            continue;
        }
        if ((es->eType == ET_MODELANIM || es->eType == ET_MODELANIM_SKEL) && (es->eFlags & (EF_AXIS | EF_ALLIES))
            && (es->eFlags & EF_DEAD) && tl.seenMsg[n] >= 0 && !(tl.lastFlags[n] & EF_DEAD)) {
            tlMark_t *mk;
            if (es->eFlags & EF_AXIS) {
                TL_GuessKill(es);
                AR_NoteEnemyDeath(Distance(tl.ps[slot].origin, es->origin)); // [v1.10.62] long shots
            }
            mk = TL_NewMark((es->eFlags & EF_AXIS) ? TLM_FRAG : TLM_KILL);
            if (mk) {
                tl.aiDeaths++;
                Q_strncpyz(
                    mk->label, (es->eFlags & EF_AXIS) ? "Enemy soldier killed" : "Allied soldier killed",
                    sizeof(mk->label)
                );
                mk->score = 1;
            }
        }
        // a vehicle destroyed: a wreck model appears (a new entity, or a model swap), after the level's first
        // seconds (wrecks the map starts with are scenery)
        if (tl.lastModel && es->modelindex > 0 && es->modelindex < MAX_MODELS && tl.curMs >= 0
            && (tl.seenMsg[n] < 0 || tl.lastModel[n] != es->modelindex) && TL_IsWreck(s_tlModel[es->modelindex])
            && tl.curMs - tl.segStart[tl.numSeg - 1] > 3000) {
            if (tl.vehMark >= 0 && tl.vehMark < tl.numMark && tl.curMs - tl.mark[tl.vehMark].ms <= 2000) {
                // the hull and the turret are two wrecks: one mark
            } else {
                tlMark_t *mk = TL_NewMark(TLM_VEH);
                if (mk) {
                    char nm[32];
                    TL_WreckName(s_tlModel[es->modelindex], nm, sizeof(nm));
                    mk->ms = mk->ms2 = tl.curMs;
                    mk->score        = 9;
                    tl.vehMark       = (int)(mk - tl.mark);
                    tl.vehs++;
                    Com_sprintf(mk->label, sizeof(mk->label), "Vehicle destroyed: %s", nm);
                    {
                        const char *wm = s_tlModel[es->modelindex];
                        if (Q_stristr(wm, "stuka") || Q_stristr(wm, "c47") || Q_stristr(wm, "p47") || Q_stristr(wm, "plane")
                            || Q_stristr(wm, "bf109") || Q_stristr(wm, "ju87")) {
                            mk->score = 10; // [v1.10.62] an aircraft brought down
                            Com_sprintf(mk->label, sizeof(mk->label), "Aircraft shot down: %s", nm);
                        }
                    }
                }
            }
        }
        if (tl.lastModel) {
            tl.lastModel[n] = es->modelindex;
        }
        tl.seenMsg[n]   = seq;
        tl.lastFlags[n] = es->eFlags;
    }
    TR_Sample(slot); // [v1.10.62] where everyone is (trails / heatmap)
}

// the level's baselines (CL_ParseGamestate); configstrings are read past
static void TL_ParseGamestate(msg_t *m)
{
    entityState_t nullstate;
    int           cmd, newnum;

    while (m->readcount <= m->cursize) {
        cmd = MSG_ReadByte(m);
        if (cmd == svc_EOF) {
            break;
        }
        if (cmd == svc_configstring) {
            int         i = MSG_ReadShort(m);
            const char *v = MSG_ReadScrambledBigString(m);
            if (i >= CS_MODELS && i < CS_MODELS + MAX_MODELS) {
                Q_strncpyz(s_tlModel[i - CS_MODELS], v, sizeof(s_tlModel[0]));
            }
        } else if (cmd == svc_baseline && tl.base) {
            newnum = MSG_ReadEntityNum(m);
            if (newnum < 0 || newnum >= MAX_GENTITIES) {
                break;
            }
            MSG_GetNullEntityState(&nullstate);
            MSG_ReadDeltaEntity(m, &nullstate, &tl.base[newnum], newnum, cls.serverFrameTime);
        } else {
            break;
        }
    }
}

static void TL_ParseMsg(int seq, int len)
{
    msg_t m;
    int   cmd;

    MSG_Init(&m, s_tlMsg, sizeof(s_tlMsg));
    m.cursize = len;
    MSG_Bitstream(&m);
    MSG_ReadLong(&m); // reliable acknowledge
    tl.pendFrom = tl.numMark;
    while (m.readcount <= m.cursize) {
        cmd = MSG_ReadByte(&m);
        if (cmd == svc_nop) {
            continue;
        }
        if (cmd == svc_serverCommand) {
            int         seq = MSG_ReadLong(&m);
            const char *s   = MSG_ReadScrambledString(&m);
            if (seq > tl.cmdSeq) {
                tl.cmdSeq = seq;
                TL_Command(s);
            }
            continue;
        }
        if (cmd == svc_gamestate) {
            tl.cmdSeq = MSG_ReadLong(&m);
            TL_NewSegment();
            TL_ParseGamestate(&m);
            return;
        }
        if (cmd == svc_snapshot) {
            int t = MSG_ReadLong(&m), k = tl.numSeg - 1;
            if (k < 0 || k >= TL_MAX_SEG) {
                return;
            }
            tl.curMs = tl.segStart[k] + (tl.segHasSnap[k] ? t - tl.segFirst[k] : 0);
            TL_ReadSnapshot(&m, seq);
            tl.curSlot = tl.sn[seq & PACKET_MASK].msg == seq ? (seq & PACKET_MASK) : -1;
            if (!tl.segHasSnap[k]) {
                tl.segHasSnap[k] = qtrue;
                tl.segFirst[k]   = t;
                tl.segLast[k]    = t;
            }
            if (t > tl.segLast[k]) {
                tl.segLast[k] = t;
            }
            TL_FinishPending(tl.segStart[k] + tl.segLast[k] - tl.segFirst[k]);
            if (tl.curSlot < 0) {
                return; // not decoded (its delta base was skipped): what follows cannot be found
            }
            continue; // centerprints and cgame messages follow it
        }
        if (cmd == svc_centerprint) {
            MSG_ReadScrambledString(&m);
            continue;
        }
        if (cmd == svc_locprint) {
            MSG_ReadShort(&m);
            MSG_ReadShort(&m);
            MSG_ReadScrambledString(&m);
            continue;
        }
        if (cmd == svc_cgameMessage && tl.protocol >= PROTOCOL_MOHTA_MIN) {
            TL_ParseCGM(&m);
            continue;
        }
        return;
    }
}

static void TL_ScanFinish(void)
{
    int k = tl.numSeg - 1;
    if (k >= 0) {
        TL_FinishPending(tl.segStart[k] + (tl.segHasSnap[k] ? tl.segLast[k] - tl.segFirst[k] : 0));
    }
    if (tl.cgmKills > 0) {
        // the server confirmed kills in this demo: the guessed ones were the same kills, worked out
        int i, n = 0;
        for (i = 0; i < tl.numMark; i++) {
            if (!tl.mark[i].guess) {
                tl.mark[n++] = tl.mark[i];
            } else if (tl.mark[i].kind == TLM_PKILL) {
                tl.pkills--;
            }
        }
        tl.numMark = n;
    }
    if (tl.f) {
        FS_FCloseFile(tl.f);
        tl.f = 0;
    }
    tl.scanning = qfalse;
    tl.done     = qtrue;
    free(tl.base);
    free(tl.ents);
    free(tl.seenMsg);
    free(tl.lastFlags);
    free(tl.lastModel);
    tl.base = tl.ents = NULL;
    tl.seenMsg = tl.lastFlags = tl.lastModel = NULL;
    if (developer && developer->integer) {
        Com_Printf(
            "^~^~^ DEMOED timeline scan %s: %d levels, %.1f s, %d markers, %d msgs, %d KB, %d ms\n", tl.file, tl.numSeg,
            TL_TotalMs() / 1000.0f, tl.numMark, tl.msgs, tl.bytes / 1024, Sys_Milliseconds() - tl.t0
        );
        for (k = 0; k < tl.numSeg; k++) {
            Com_Printf("^~^~^ DEMOED timeline level %d at %.2f s\n", k + 1, tl.segStart[k] / 1000.0f);
        }
        Com_Printf(
            "^~^~^ DEMOED timeline snapshots decoded %d skipped %d, AI deaths %d\n", tl.decoded, tl.skipped, tl.aiDeaths
        );
        Com_Printf(
            "^~^~^ DEMOED timeline highlights: your kills %d, explosions %d, vehicles %d (protocol %d)\n", tl.pkills,
            tl.booms, tl.vehs, tl.protocol
        );
        for (k = 0; k < tl.numMark; k++) {
            Com_Printf("^~^~^ DEMOED timeline mark %.2f s %s\n", tl.mark[k].ms / 1000.0f, tl.mark[k].label);
        }
    }
}

// a few ms of the scan per frame
static void TL_ScanStep(void)
{
    int t0, n = 0;

    if (!s_demoFile[0]) {
        return;
    }
    if (Q_stricmp(tl.file, s_demoFile)) {
        // a new demo (a restart of the same one keeps what was found)
        if (tl.f) {
            FS_FCloseFile(tl.f);
        }
        free(tl.base);
        free(tl.ents);
        free(tl.seenMsg);
        free(tl.lastFlags);
        free(tl.lastModel);
        memset(&tl, 0, sizeof(tl));
        TR_Reset(); // [v1.10.62] the trails come from this scan too
        tl.boomMark = tl.vehMark = tl.chainMark[0] = tl.chainMark[1] = -1;
        tl.lastFireMs = -100000;
        tl.curMs = tl.curSlot = -1;
        {
            const char *ext = strstr(s_demoFile, ".dm_");
            tl.protocol     = ext ? atoi(ext + 4) : 0;
        }
        tl.base      = (entityState_t *)calloc(MAX_GENTITIES, sizeof(entityState_t));
        tl.ents      = (entityState_t *)calloc(MAX_PARSE_ENTITIES, sizeof(entityState_t));
        tl.seenMsg   = (int *)malloc(MAX_GENTITIES * sizeof(int));
        tl.lastFlags = (int *)calloc(MAX_GENTITIES, sizeof(int));
        tl.lastModel = (int *)calloc(MAX_GENTITIES, sizeof(int));
        if (!tl.base || !tl.ents || !tl.seenMsg || !tl.lastFlags || !tl.lastModel) {
            free(tl.base);
            free(tl.ents);
            free(tl.seenMsg);
            free(tl.lastFlags);
            free(tl.lastModel);
            tl.base = tl.ents = NULL; // markers without the AI deaths
            tl.seenMsg = tl.lastFlags = tl.lastModel = NULL;
        } else {
            memset(tl.seenMsg, 0xff, MAX_GENTITIES * sizeof(int));
        }
        Q_strncpyz(tl.file, s_demoFile, sizeof(tl.file));
        FS_FOpenFileRead(tl.file, &tl.f, qtrue, qtrue);
        if (!tl.f) {
            tl.done = qtrue;
            return;
        }
        tl.scanning = qtrue;
        tl.t0       = Sys_Milliseconds();
    }
    if (!tl.scanning) {
        return;
    }
    t0 = Sys_Milliseconds();
    while (Sys_Milliseconds() - t0 < 3) {
        int seq, len;
        if (FS_Read(&seq, 4, tl.f) != 4 || FS_Read(&len, 4, tl.f) != 4) {
            TL_ScanFinish();
            return;
        }
        len = LittleLong(len);
        if (len < 0 || len > (int)sizeof(s_tlMsg) || FS_Read(s_tlMsg, len, tl.f) != len) {
            TL_ScanFinish();
            return;
        }
        tl.bytes += len + 8;
        tl.msgs++;
        TL_ParseMsg(LittleLong(seq), len);
        if (++n > 4000) {
            break;
        }
    }
}

/*
---- layout, shared by the drawing and the mouse
*/
typedef struct {
    float s, W, H;
    float px, py, pw, ph;       // panel
    float bx, bw;               // play / pause button
    float tx0, tx1, ty;         // track ends, track centre line
    float speedX, timeX;
} tlLayout_t;
static void SB_DrawTrack(const tlLayout_t *L); // [v1.10.62] speed keys + bullet-time marks

static fontheader_t *TL_Font(void)
{
    return re.LoadFont("verdana-14");
}

static float TL_TextW(const char *t, float scale)
{
    fontheader_t *f = TL_Font();
    return f ? (float)CL_FontStringWidth(f, t, -1) * scale : 0.0f;
}

static float s_2dOx, s_2dOy; // [v1.10.59] a tiled render's tile origin, while the captions draw

static void TL_Text(const char *t, float x, float y, float scale, const float *rgba)
{
    fontheader_t *font = TL_Font();
    x += s_2dOx;
    y += s_2dOy;
    vec2_t        sc;
    vec4_t        shadow = {0, 0, 0, rgba[3] * 0.8f};
    if (!font) {
        return;
    }
    sc[0] = sc[1] = scale;
    re.SetColor(shadow);
    re.DrawString(font, t, (x + 1.0f) / scale, (y + 1.0f) / scale, -1, sc);
    re.SetColor(rgba);
    re.DrawString(font, t, x / scale, y / scale, -1, sc);
    re.SetColor(NULL);
}

static void TL_Box(float x, float y, float w, float h, const float *rgba)
{
    re.SetColor(rgba);
    re.DrawBox(x + s_2dOx, y + s_2dOy, w, h);
}

static void TL_TimeText(char *out, int size)
{
    char a[32], b[32];
    DE_FmtTime(DE_Clock(), a, sizeof(a));
    DE_FmtTime(TL_TotalMs() / 1000.0f, b, sizeof(b));
    Com_sprintf(out, size, "%s / %s%s", a, b, tl.done ? "" : "+");
}

static void TL_Layout(tlLayout_t *L)
{
    float sw;

    L->W = (float)cls.glconfig.vidWidth;
    L->H = (float)cls.glconfig.vidHeight;
    L->s = L->H / 720.0f;
    if (L->s < 0.8f) {
        L->s = 0.8f;
    }
    // just above the editor's status panel (CG_DemoEdDrawStatus: 46 high, 14 off the bottom)
    L->ph = 30.0f * L->s;
    L->px = 24.0f * L->s;
    L->pw = L->W - 48.0f * L->s;
    L->py = L->H - (14.0f + 46.0f + 8.0f + 24.0f) * L->s - L->ph; // +24: clear of the health / ammo HUD
    L->bx = L->px + 10.0f * L->s;
    L->bw = 18.0f * L->s;
    L->speedX = L->bx + L->bw + 10.0f * L->s;
    sw     = TL_TextW(">> 32x", L->s * 0.8f); // the speed, or a held KP4 / KP6's scrub rate
    L->tx0   = L->speedX + sw + 14.0f * L->s;
    L->timeX = L->px + L->pw - 12.0f * L->s - TL_TextW("00:00.0 / 00:00.0+", L->s * 0.8f);
    L->tx1   = L->timeX - 14.0f * L->s;
    L->ty    = L->py + L->ph * 0.5f;
}

static float TL_MsToX(const tlLayout_t *L, int ms)
{
    float f = (float)ms / (float)TL_TotalMs();
    if (f < 0) {
        f = 0;
    } else if (f > 1) {
        f = 1;
    }
    return L->tx0 + f * (L->tx1 - L->tx0);
}

static int TL_XToMs(const tlLayout_t *L, float x)
{
    float f = (x - L->tx0) / (L->tx1 - L->tx0);
    if (f < 0) {
        f = 0;
    } else if (f > 1) {
        f = 1;
    }
    return (int)(f * TL_TotalMs());
}

// every marker: the scanned ones, then the camera waypoints (index >= tl.numMark)
static int TL_NumMarks(void)
{
    return tl.numMark + de.numWp;
}

static void TL_GetMark(int i, int *ms, int *kind, char *label, int size)
{
    if (i < tl.numMark) {
        const tlMark_t *m = &tl.mark[i];
        char            me[MAX_NAME_LENGTH];
        *ms   = m->ms;
        *kind = m->kind;
        Q_strncpyz(label, m->label, size);
        if (m->kind == TLM_FRAG) {
            return;
        }
        if (m->kind == TLM_KILL) {
            // the recorded player's own death stands out
            DE_CleanName(Info_ValueForKey(DE_CS(CS_PLAYERS + clc.clientNum), "name"), me, sizeof(me));
            if ((me[0] && !Q_stricmp(me, m->victim))
                || (de.origName[clc.clientNum][0] && !Q_stricmp(de.origName[clc.clientNum], m->victim))) {
                *kind = TLM_DEATH;
            }
        }
        return;
    }
    i -= tl.numMark;
    *ms   = de.wp[i].time;
    *kind = TLM_WP;
    Com_sprintf(label, size, "Camera waypoint %d", i + 1);
}

// HZM coop [v1.10.57] trim + captions (the block before CL_DemoEd_Init): what the timeline code calls
static qboolean TL_CutDragging(void);
static void     TL_CutHover(const tlLayout_t *L);
static qboolean TL_CutHoverLabel(int *ms, char *label, int size);
static qboolean TL_CutMouseDown(void);
static qboolean TL_CutMouseUp(void);
static void     TL_CutFrame(void);
static void     TL_CutDrawTrack(const tlLayout_t *L);
static void     TH_DrawHover(float x, float top, int ms, const tlLayout_t *L); // [v1.10.59]

static qboolean TL_Visible(void)
{
    return (CL_DemoEd_Enabled() && clc.state == CA_ACTIVE && de.started && s_hudMode == 0 && demo_timeline
            && demo_timeline->integer && !CL_VideoRecording() && !(Key_GetCatcher() & ~KEYCATCH_CONSOLE))
             ? qtrue
             : qfalse;
}

static qboolean TL_CursorActive(void)
{
    if (!TL_Visible() || Key_GetCatcher() != 0) {
        return qfalse;
    }
    return (!de.freecam || de.pathPlaying || tlc.rmb || tlc.drag || TL_CutDragging() || TS_DrawMode()) ? qtrue : qfalse;
}

static void TL_UpdateHover(void)
{
    tlLayout_t L;
    float      best = 1e9f, tol;
    int        i;

    tlc.hoverBar = tlc.hoverPanel = tlc.hoverPlay = qfalse;
    tlc.hoverMark = -1;
    TL_CutHover(NULL); // no clip / caption marker under the cursor until shown otherwise below
    if (!TL_CursorActive()) {
        return;
    }
    TL_Layout(&L);
    tlc.hoverPanel = (tlc.x >= L.px && tlc.x <= L.px + L.pw && tlc.y >= L.py - 16.0f * L.s && tlc.y <= L.py + L.ph)
                       ? qtrue
                       : qfalse;
    if (!tlc.hoverPanel && !tlc.drag) {
        return;
    }
    tlc.hoverPlay = (tlc.x >= L.bx - 4.0f * L.s && tlc.x <= L.bx + L.bw + 4.0f * L.s) ? qtrue : qfalse;
    tlc.hoverBar  = (tlc.drag || (tlc.x >= L.tx0 - 6.0f * L.s && tlc.x <= L.tx1 + 6.0f * L.s)) ? qtrue : qfalse;
    tlc.hoverMs   = TL_XToMs(&L, tlc.x);
    if (!tlc.hoverBar || tlc.drag) {
        return;
    }
    tol = 6.0f * L.s;
    for (i = 0; i < TL_NumMarks(); i++) {
        int  ms, kind;
        char lb[96];
        float d;
        TL_GetMark(i, &ms, &kind, lb, sizeof(lb));
        if (ms < 0) {
            continue;
        }
        d = fabs(TL_MsToX(&L, ms) - tlc.x);
        if (d <= tol && d < best) {
            best          = d;
            tlc.hoverMark = i;
        }
    }
    TL_CutHover(&L); // clip in / out and caption markers win over the rest
}

// mouse motion: qtrue when the cursor took it (the camera and the view never see it)
qboolean CL_DemoEd_CursorMouse(int dx, int dy)
{
    float k;
    if (CL_DemoMenu_IsOpen()) {
        CL_DemoMenu_Mouse(dx, dy); // HZM coop [v1.10.57] the F1 menu's own cursor
        return qtrue;
    }
    if (!TL_CursorActive()) {
        return qfalse;
    }
    if (!tlc.placed) {
        tlc.x      = cls.glconfig.vidWidth * 0.5f;
        tlc.y      = cls.glconfig.vidHeight * 0.5f;
        tlc.placed = qtrue;
    }
    k = cls.glconfig.vidHeight / 900.0f;
    if (k < 0.5f) {
        k = 0.5f;
    }
    tlc.x += dx * k;
    tlc.y += dy * k;
    tlc.x = tlc.x < 0 ? 0 : (tlc.x > cls.glconfig.vidWidth - 1 ? cls.glconfig.vidWidth - 1 : tlc.x);
    tlc.y = tlc.y < 0 ? 0 : (tlc.y > cls.glconfig.vidHeight - 1 ? cls.glconfig.vidHeight - 1 : tlc.y);
    tlc.movedAt = cls.realtime;
    return qtrue;
}

static void TL_Seek(int ms, const char *why)
{
    int t0 = Sys_Milliseconds();
    TL_ReelUserSeek(why);
    DE_SeekDisplay(ms);
    tlc.lastSeekMs = ms;
    // scrub throttle: never spend more than about a third of the time seeking
    t0            = Sys_Milliseconds() - t0;
    tlc.nextSeekAt = Sys_Milliseconds() + (t0 * 2 > 30 ? t0 * 2 : 30);
    if (developer && developer->integer) {
        Com_Printf("^~^~^ DEMOED timeline %s %.2f s (took %d ms)\n", why, ms / 1000.0f, t0);
    }
}

// is it a highlight? (PgUp / PgDn and the reel skip the everyday AI deaths and plain objective updates)
static int TL_MarkScore(int i, int *ms)
{
    int  kind;
    char lb[96];
    TL_GetMark(i, ms, &kind, lb, sizeof(lb));
    if (*ms < 0 || i >= tl.numMark) {
        return 0;
    }
    if (kind == TLM_DEATH) {
        return 3; // the recorded player's own death
    }
    if (kind == TLM_PKILL) {
        int j;
        for (j = 0; j < tl.numMark; j++) {
            const tlMark_t *mm = &tl.mark[j];
            if (mm->kind == TLM_MULTI && mm->guess == tl.mark[i].guess && *ms >= mm->ms && *ms <= mm->ms2) {
                return 2; // one of a multi-kill's kills: the multi-kill is the highlight
            }
        }
    }
    return tl.mark[i].score;
}

// PgDn / PgUp: the next / previous highlight, landing a second before it. With no highlights in the demo,
// every marker counts.
static void TL_JumpMark(int dir)
{
    int  i, best = -1, bestMs = 0, bestSc = 0, now = (int)DE_DisplayMs(), minSc = 3, ms, sc, kind;
    char lb[96], tb[32];

    for (i = 0; i < tl.numMark; i++) {
        if (TL_MarkScore(i, &ms) >= 3) {
            break;
        }
    }
    if (i >= tl.numMark) {
        minSc = 1;
    }
    for (i = 0; i < tl.numMark; i++) {
        sc = TL_MarkScore(i, &ms);
        if (sc < minSc) {
            continue;
        }
        if (dir > 0 ? ms <= now + 1100 : ms >= now - 1500) {
            continue;
        }
        if (best < 0 || (dir > 0 ? ms < bestMs : ms > bestMs) || (ms == bestMs && sc > bestSc)) {
            best   = i;
            bestMs = ms;
            bestSc = sc;
        }
    }
    if (best < 0) {
        Com_Printf("Demo editor: no %s highlight\n", dir > 0 ? "later" : "earlier");
        return;
    }
    TL_GetMark(best, &ms, &kind, lb, sizeof(lb));
    DE_FmtTime(ms / 1000.0f, tb, sizeof(tb));
    Com_Printf("Demo editor: %s highlight %s - %s\n", dir > 0 ? "next" : "previous", tb, lb);
    TL_Seek(ms - 1000 > 0 ? ms - 1000 : 0, dir > 0 ? "highlight next" : "highlight previous");
}

static void TL_EndDrag(void)
{
    int segEnd;
    if (!tlc.drag) {
        return;
    }
    tlc.drag = qfalse;
    segEnd   = TL_SegEndMs(de.segIndex) - 2 * DE_SegStartGap();
    de.paused = tlc.wasPaused;
    if (tlc.dragMs != tlc.lastSeekMs || tlc.dragMs < de.segBase || tlc.dragMs > segEnd) {
        TL_Seek(tlc.dragMs, "release"); // the drag may have left the loaded level: land there now
    }
}

/*
KP4 / KP6 held, as in a video player: the press is today's 5 s jump; held past TL_HOLD_START_MS the picture
scrubs that way at 2x, doubling every TL_HOLD_STEP_MS up to 32x, until the key comes up. Each step is an
ordinary seek (back ones start from a rewind checkpoint), throttled like a mouse scrub. It runs on across
levels: the hold lives outside de, and while a level loads it just waits.
*/
#define TL_HOLD_START_MS 300
#define TL_HOLD_STEP_MS  750
#define TL_HOLD_MAX_RATE 32

static struct {
    int      key; // 0 = none
    int      dir; // -1 back, +1 forward
    int      downAt, lastAt; // Sys_Milliseconds
    qboolean scrub;
    qboolean wasPaused;
    double   target; // display ms
    int      rate;
} s_hold;

static int TL_HoldRate(int heldMs)
{
    int rate = 2, n = (heldMs - TL_HOLD_START_MS) / TL_HOLD_STEP_MS;
    while (n-- > 0 && rate < TL_HOLD_MAX_RATE) {
        rate *= 2;
    }
    return rate;
}

static qboolean TL_HoldCanSeek(void)
{
    return (CL_DemoEd_Enabled() && clc.state == CA_ACTIVE && de.started && !s_pend.active) ? qtrue : qfalse;
}

static void TL_HoldStop(void)
{
    if (!s_hold.key) {
        return;
    }
    if (s_hold.scrub) {
        if (TL_HoldCanSeek() && (int)s_hold.target != tlc.lastSeekMs) {
            TL_Seek((int)s_hold.target, "hold end"); // land where the scrub had got to
        }
        // play / pause as before the hold (a level that is still loading takes it from the waiting seek)
        if (s_pend.active) {
            s_pend.paused = s_hold.wasPaused;
        } else {
            de.paused = s_hold.wasPaused;
        }
        if (developer && developer->integer) {
            Com_Printf("^~^~^ DEMOED hold end %.2f s (shown %.2f s, %s)\n", s_hold.target / 1000.0,
                       DE_DisplayMs() / 1000.0, s_hold.wasPaused ? "paused" : "playing");
        }
    }
    Com_Memset(&s_hold, 0, sizeof(s_hold));
}

// the rate on the status line while a hold scrubs ("" otherwise)
static const char *TL_HoldLabel(void)
{
    static char lb[16];
    if (!s_hold.scrub || !s_hold.rate) {
        return "";
    }
    Com_sprintf(lb, sizeof(lb), "%s %dx", s_hold.dir < 0 ? "<<" : ">>", s_hold.rate);
    return lb;
}

// a seek back into an earlier level: stop short of that level's last snapshots. A seek reads to the snapshot
// AFTER its target, and from there it would run into the next level's gamestate and load it straight back
// (a 5 s tap or a scrub that just crossed the split landed in the last 50 ms and bounced)
static int TL_ClampEarlier(int ms)
{
    int seg, end;
    for (seg = tl.numSeg - 1; seg > 0 && ms < tl.segStart[seg]; seg--) {
    }
    if (seg < 0 || seg > de.segIndex || seg >= tl.numSeg - 1) { // the loaded level or a later one, or the last
        return ms;
    }
    end = TL_SegEndMs(seg) - 2 * DE_SegStartGap();
    if (ms > end) {
        ms = end > tl.segStart[seg] ? end : tl.segStart[seg];
    }
    return ms;
}

static qboolean TL_HoldReleased(int key)
{
    if (!s_hold.key || key != s_hold.key) {
        return qfalse;
    }
    TL_HoldStop();
    return qtrue;
}

static qboolean TL_HoldKey(int key, qboolean down)
{
    int dir = key == K_KP_LEFTARROW ? -1 : 1;
    if (!down) {
        return TL_HoldReleased(key);
    }
    if (s_hold.key == key) {
        return qtrue; // already held
    }
    TL_HoldStop(); // the other arrow was still down
    TL_Seek((int)DE_DisplayMs() + dir * DE_SEEK_STEP_MS, dir < 0 ? "tap back" : "tap forward");
    s_hold.key    = key;
    s_hold.dir    = dir;
    s_hold.downAt = s_hold.lastAt = Sys_Milliseconds();
    return qtrue;
}

// per frame: move the scrub on
static void TL_HoldFrame(void)
{
    int    now = Sys_Milliseconds(), dt, rate;
    double lo = 0, hi;
    if (!s_hold.key) {
        return;
    }
    if (!keys[s_hold.key].down || Key_GetCatcher() != 0) {
        TL_HoldStop(); // the up event went elsewhere (console opened, focus lost)
        return;
    }
    dt            = now - s_hold.lastAt;
    s_hold.lastAt = now;
    if (dt > 500 && s_hold.scrub) {
        // back from a level load: ramp up from 2x again, not straight on at 32x
        s_hold.downAt = now - TL_HOLD_START_MS;
        dt            = 0;
    }
    if (!TL_HoldCanSeek() || now - s_hold.downAt < TL_HOLD_START_MS) {
        return; // a level is loading (the time it takes is not scrubbed through), or still a tap
    }
    if (dt > 100) {
        dt = 100;
    }
    if (!s_hold.scrub) {
        s_hold.scrub     = qtrue;
        s_hold.wasPaused = de.paused;
        s_hold.target    = DE_DisplayMs();
        dt               = 0;
    }
    de.paused = qtrue; // the scrub moves the picture, not playback
    rate = TL_HoldRate(now - s_hold.downAt);
    if (rate != s_hold.rate) {
        s_hold.rate = rate;
        if (developer && developer->integer) {
            Com_Printf("^~^~^ DEMOED hold %s %dx at %.2f s\n", s_hold.dir < 0 ? "back" : "forward", rate,
                       DE_DisplayMs() / 1000.0);
        }
    }
    s_hold.target += (double)s_hold.dir * rate * dt;
    hi = tl.done ? TL_TotalMs() - 2 * DE_SegStartGap() : 1e12;
    if (s_hold.dir < 0) {
        s_hold.target = TL_ClampEarlier((int)s_hold.target); // never into a level's last snapshots going back
    }
    if (s_hold.target < lo) {
        s_hold.target = lo;
    } else if (s_hold.target > hi) {
        s_hold.target = hi;
    }
    if ((int)s_hold.target != tlc.lastSeekMs && Sys_Milliseconds() >= tlc.nextSeekAt) {
        TL_Seek((int)s_hold.target, s_hold.dir < 0 ? "hold back" : "hold forward");
    }
}

// mouse buttons and wheel: qtrue when used
static qboolean TL_MouseKey(int key, qboolean down)
{
    if (TS_Mouse(key, down)) {
        return qtrue; // [v1.10.62] the telestrator draws with the mouse on the picture
    }
    if (key == K_MOUSE2) {
        tlc.rmb = down && TL_Visible() && de.freecam ? qtrue : qfalse;
        if (!down) {
            TL_EndDrag();
        }
        return TL_Visible();
    }
    if (key == K_MOUSE1 && !down) {
        if (TL_CutMouseUp()) {
            return qtrue;
        }
        if (tlc.drag) {
            TL_EndDrag();
            return qtrue;
        }
        return TL_CursorActive();
    }
    if (!TL_CursorActive()) {
        return qfalse;
    }
    TL_UpdateHover();
    if (key == K_MWHEELUP || key == K_MWHEELDOWN) {
        if (!tlc.hoverPanel) {
            return qfalse;
        }
        TL_Seek((int)DE_DisplayMs() + (key == K_MWHEELUP ? DE_SEEK_STEP_MS : -DE_SEEK_STEP_MS), "wheel");
        return qtrue;
    }
    if (key != K_MOUSE1) {
        return qfalse;
    }
    tlc.movedAt = cls.realtime;
    if (tlc.hoverPlay) {
        de.paused = !de.paused;
        Com_Printf("Demo editor: %s\n", de.paused ? "paused" : "playing");
        return qtrue;
    }
    if (TL_CutMouseDown()) {
        return qtrue; // a clip point or a caption: select / drag / edit
    }
    if (tlc.hoverBar) {
        int ms = tlc.hoverMs, kind, segEnd = TL_SegEndMs(de.segIndex) - 2 * DE_SegStartGap();
        char lb[96];
        if (tlc.hoverMark >= 0) {
            TL_GetMark(tlc.hoverMark, &ms, &kind, lb, sizeof(lb)); // a marker: its exact moment
        }
        tlc.wasPaused = de.paused;
        TL_Seek(ms, tlc.hoverMark >= 0 ? "marker" : "click");
        if (de.started && ms >= de.segBase && ms <= segEnd) {
            // inside the loaded level: hold the picture still and scrub with the mouse
            tlc.drag   = qtrue;
            tlc.dragMs = ms;
            tlc.pressX = tlc.x;
            de.paused  = qtrue;
        }
        return qtrue;
    }
    if (!tlc.hoverPanel && de.freecam && FW_PickAt(tlc.x, tlc.y)) {
        return qtrue; // [v1.10.59] a soldier / vehicle / projectile under the cursor: follow it
    }
    if (!tlc.hoverPanel) {
        // a click in the picture: pause / play, as in a video player
        de.paused = !de.paused;
        Com_Printf("Demo editor: %s\n", de.paused ? "paused" : "playing");
    }
    return qtrue;
}

// per frame (from CL_DemoEd_SetTime): the scan, the scrub
static void TL_Frame(void)
{
    TL_ScanStep();
    TL_HoldFrame();
    TL_CutFrame(); // before the reel: a range render wins over a saved reel
    TL_ReelFrame();
    if (!tlc.drag) {
        return;
    }
    if (!TL_CursorActive() || !de.started) {
        tlc.drag  = qfalse;
        de.paused = tlc.wasPaused;
        return;
    }
    {
        tlLayout_t L;
        // a seek reads until the snapshot AFTER its target: stop two snapshots short of the level's last
        // one, or the read runs into the next level's gamestate and loads it with the button still down
        int        ms, lo = de.segBase, hi = TL_SegEndMs(de.segIndex) - 2 * DE_SegStartGap();
        TL_Layout(&L);
        if (tlc.pressX >= 0 && fabs(tlc.x - tlc.pressX) < 1.0f) {
            return; // not moved yet
        }
        tlc.pressX = -1;
        ms = TL_XToMs(&L, tlc.x);
        tlc.dragMs = ms;
        if (ms < lo) {
            ms = lo; // no level loads while the button is down
        } else if (ms > hi) {
            ms = hi;
        }
        if (ms != tlc.lastSeekMs && Sys_Milliseconds() >= tlc.nextSeekAt) {
            TL_Seek(ms, "scrub");
        }
    }
}

static void TL_DrawCursor(float x, float y, float s)
{
    vec4_t dark = {0, 0, 0, 0.85f}, lite = {1.0f, 0.95f, 0.82f, 1.0f};
    int    i;
    float  u = s < 1.0f ? 1.0f : s;
    for (i = 0; i < 14; i++) {
        float w = (i < 10 ? i : 19 - i) + 1.0f;
        TL_Box(x - u, y + (i - 1) * u, (w + 2.0f) * u, 3.0f * u, dark);
    }
    for (i = 0; i < 13; i++) {
        float w = (i < 10 ? i : 19 - i);
        if (w > 0) {
            TL_Box(x, y + i * u, w * u, u, lite);
        }
    }
    re.SetColor(NULL);
}

static void TL_ReelDraw(const tlLayout_t *L);

void CL_DemoEd_DrawTimeline(void)
{
    tlLayout_t L;
    char       buf[160];
    float      s, x, h, phx;
    int        i, n, cur;
    qboolean   showCursor;
    vec4_t bg     = {0.04f, 0.04f, 0.05f, 0.62f};
    vec4_t edge   = {1.0f, 0.86f, 0.52f, 0.55f};
    vec4_t gold   = {1.0f, 0.86f, 0.52f, 1.0f};
    vec4_t dim    = {0.86f, 0.84f, 0.79f, 0.85f};
    vec4_t trackC = {0.86f, 0.84f, 0.79f, 0.22f};
    vec4_t ahead  = {0.86f, 0.84f, 0.79f, 0.10f};
    vec4_t kill   = {1.0f, 0.55f, 0.35f, 0.95f};
    vec4_t death  = {1.0f, 0.18f, 0.15f, 1.0f};
    vec4_t frag   = {0.70f, 1.0f, 0.55f, 0.90f};
    vec4_t obj    = {1.0f, 0.86f, 0.52f, 1.0f};
    vec4_t wpC    = {0.55f, 0.85f, 1.0f, 1.0f};
    vec4_t pkillC = {1.0f, 0.80f, 0.30f, 1.0f};
    vec4_t multiC = {1.0f, 0.95f, 0.70f, 1.0f};
    vec4_t boomC  = {1.0f, 0.45f, 0.10f, 1.0f};
    vec4_t vehC   = {0.75f, 0.82f, 0.95f, 1.0f};
    vec4_t sep    = {0.95f, 0.95f, 0.95f, 0.85f};
    vec4_t black  = {0, 0, 0, 0.9f};
    vec4_t hoverC = {1.0f, 1.0f, 1.0f, 0.45f};

    // HZM coop [v1.10.58] the F1 menu covers the bar: under its see-through panel the bar
    // read as part of the menu (bug-10370), so it hides while the menu is open
    if (!TL_Visible() || CL_DemoMenu_IsOpen()) {
        return;
    }
    TL_UpdateHover();
    TL_Layout(&L);
    s = L.s;

    TL_Box(L.px, L.py, L.pw, L.ph, bg);
    TL_Box(L.px, L.py, L.pw, 2.0f, edge);

    // play / pause
    {
        vec4_t *c = tlc.hoverPlay ? &gold : &dim;
        float   by = L.ty - 7.0f * s;
        if (de.paused || de.atEnd) {
            // play triangle, in steps
            for (i = 0; i < 7; i++) {
                float hh = (14.0f - 2.0f * i) * s;
                TL_Box(L.bx + 3.0f * s + i * 2.0f * s, L.ty - hh * 0.5f, 2.0f * s, hh, *c);
            }
        } else {
            TL_Box(L.bx + 3.0f * s, by, 4.0f * s, 14.0f * s, *c);
            TL_Box(L.bx + 11.0f * s, by, 4.0f * s, 14.0f * s, *c);
        }
    }
    // speed
    if (s_hold.scrub && s_hold.rate) {
        Com_sprintf(buf, sizeof(buf), "%s %dx", s_hold.dir < 0 ? "<<" : ">>", s_hold.rate);
        TL_Text(buf, L.speedX, L.ty - 8.0f * s, s * 0.8f, gold);
    } else {
        Com_sprintf(buf, sizeof(buf), "%gx", de.speed);
        TL_Text(buf, L.speedX, L.ty - 8.0f * s, s * 0.8f, de.speed != 1.0f ? gold : dim);
    }
    // time
    TL_TimeText(buf, sizeof(buf));
    TL_Text(buf, L.timeX, L.ty - 8.0f * s, s * 0.8f, dim);

    // the track
    h   = (tlc.hoverBar ? 7.0f : 4.0f) * s;
    phx = TL_MsToX(&L, (int)DE_DisplayMs());
    TL_Box(L.tx0, L.ty - h * 0.5f, L.tx1 - L.tx0, h, trackC);
    if (!tl.done) {
        // not scanned yet: the rest of the bar is a guess
        float sx = TL_MsToX(&L, TL_TotalMs());
        TL_Box(sx, L.ty - h * 0.5f, L.tx1 - sx, h, ahead);
    }
    TL_Box(L.tx0, L.ty - h * 0.5f, phx - L.tx0, h, gold);

    // the loaded level, faintly framed
    if (tl.numSeg > 1) {
        float a = TL_MsToX(&L, de.segBase), b = TL_MsToX(&L, TL_SegEndMs(de.segIndex));
        vec4_t lv = {1.0f, 0.86f, 0.52f, 0.12f};
        TL_Box(a, L.ty - 9.0f * s, b - a, 18.0f * s, lv);
    }
    // level boundaries
    for (i = 1; i < tl.numSeg; i++) {
        x = TL_MsToX(&L, tl.segStart[i]);
        TL_Box(x - 1.5f * s, L.ty - 9.0f * s, 3.0f * s, 18.0f * s, black);
        TL_Box(x - 0.5f * s, L.ty - 9.0f * s, 1.0f * s, 18.0f * s, sep);
        Com_sprintf(buf, sizeof(buf), "L%d", i + 1);
        TL_Text(buf, x + 3.0f * s, L.py + 1.0f * s, s * 0.55f, dim);
    }
    if (tl.numSeg > 1) {
        TL_Text("L1", L.tx0 + 3.0f * s, L.py + 1.0f * s, s * 0.55f, dim);
    }

    // markers
    n = TL_NumMarks();
    for (i = 0; i < n; i++) {
        int  ms, kind;
        char lb[96];
        float big = (i == tlc.hoverMark) ? 1.5f : 1.0f;
        TL_GetMark(i, &ms, &kind, lb, sizeof(lb));
        if (ms < 0) {
            continue;
        }
        x = TL_MsToX(&L, ms);
        switch (kind) {
        case TLM_KILL:
            TL_Box(x - 1.0f * s * big, L.ty - 12.0f * s * big, 2.0f * s * big, 8.0f * s * big, kill);
            break;
        case TLM_DEATH:
            TL_Box(x - 2.0f * s * big, L.ty - 14.0f * s * big, 4.0f * s * big, 10.0f * s * big, death);
            TL_Box(x - 4.0f * s * big, L.ty - 14.0f * s * big, 8.0f * s * big, 2.0f * s * big, death);
            break;
        case TLM_FRAG:
            TL_Box(x - 0.75f * s * big, L.ty - 9.0f * s * big, 1.5f * s * big, 5.0f * s * big, frag);
            break;
        case TLM_OBJ:
            TL_Box(x - 3.5f * s * big, L.ty - 3.5f * s * big, 7.0f * s * big, 7.0f * s * big, black);
            TL_Box(x - 2.5f * s * big, L.ty - 2.5f * s * big, 5.0f * s * big, 5.0f * s * big, obj);
            break;
        case TLM_PKILL:
            TL_Box(x - 1.5f * s * big, L.ty - 15.0f * s * big, 3.0f * s * big, 11.0f * s * big, pkillC);
            break;
        case TLM_MULTI:
            TL_Box(x - 5.0f * s * big, L.ty - 21.0f * s * big, 10.0f * s * big, 7.0f * s * big, black);
            TL_Box(x - 4.0f * s * big, L.ty - 20.0f * s * big, 8.0f * s * big, 5.0f * s * big, multiC);
            break;
        case TLM_BOOM:
            TL_Box(x - 3.0f * s * big, L.ty + 4.0f * s, 6.0f * s * big, 6.0f * s * big, boomC);
            break;
        case TLM_VEH:
            TL_Box(x - 5.0f * s * big, L.ty - 14.0f * s * big, 10.0f * s * big, 4.0f * s * big, black);
            TL_Box(x - 4.0f * s * big, L.ty - 13.5f * s * big, 8.0f * s * big, 3.0f * s * big, vehC);
            break;
        default:
            TL_Box(x - 1.5f * s * big, L.ty + 4.0f * s, 3.0f * s * big, 7.0f * s * big, wpC);
            break;
        }
    }

    TL_ReelDraw(&L);
    TL_CutDrawTrack(&L);
    SB_DrawTrack(&L);

    // playhead
    TL_Box(phx - 3.0f * s, L.ty - 8.0f * s, 6.0f * s, 16.0f * s, black);
    TL_Box(phx - 2.0f * s, L.ty - 7.0f * s, 4.0f * s, 14.0f * s, gold);

    // hover: a line and the time (and the marker) above the panel
    if (tlc.hoverBar) {
        char tb[32], lb[96];
        int  ms = tlc.drag ? tlc.dragMs : tlc.hoverMs, kind;
        float tw, bw, bx, by, lh = 18.0f * s;
        lb[0] = 0;
        if (tlc.hoverMark >= 0) {
            TL_GetMark(tlc.hoverMark, &ms, &kind, lb, sizeof(lb));
        } else {
            TL_CutHoverLabel(&ms, lb, sizeof(lb));
        }
        x = TL_MsToX(&L, ms);
        TL_Box(x - 0.5f * s, L.ty - 9.0f * s, 1.0f * s, 18.0f * s, hoverC);
        DE_FmtTime(ms / 1000.0f, tb, sizeof(tb));
        cur = 0;
        for (i = 0; i < tl.numSeg; i++) {
            if (ms >= tl.segStart[i]) {
                cur = i;
            }
        }
        if (tl.numSeg > 1) {
            Q_strcat(tb, sizeof(tb), va("   L%d", cur + 1));
        }
        tw = TL_TextW(tb, s * 0.8f);
        bw = tw;
        if (lb[0] && TL_TextW(lb, s * 0.72f) > bw) {
            bw = TL_TextW(lb, s * 0.72f);
        }
        bw += 20.0f * s;
        bx = x - bw * 0.5f;
        if (bx < L.px) {
            bx = L.px;
        } else if (bx + bw > L.px + L.pw) {
            bx = L.px + L.pw - bw;
        }
        by = L.py - (lb[0] ? 2.0f : 1.0f) * lh - 12.0f * s;
        TL_Box(bx, by, bw, (lb[0] ? 2.0f : 1.0f) * lh + 6.0f * s, bg);
        TL_Box(bx, by + (lb[0] ? 2.0f : 1.0f) * lh + 4.0f * s, bw, 2.0f, edge);
        TL_Text(tb, bx + (bw - tw) * 0.5f, by + 3.0f * s, s * 0.8f, gold);
        if (lb[0]) {
            TL_Text(lb, bx + (bw - TL_TextW(lb, s * 0.72f)) * 0.5f, by + 3.0f * s + lh, s * 0.72f, dim);
        }
        TH_DrawHover(x, by, ms, &L); // HZM coop [v1.10.59] the moment's picture
    }

    showCursor = TL_CursorActive() && (tlc.drag || tlc.hoverPanel || cls.realtime - tlc.movedAt < 2500) && tlc.placed;
    if (showCursor) {
        TL_DrawCursor(tlc.x, tlc.y, s);
    }
    re.SetColor(NULL);
}

// test aid (the harness has no OS cursor to aim with): demo_tlcursor <seconds> puts the timeline cursor on
// the bar at that moment, demo_tlcursor xy <x> <y> anywhere. The press itself is a real mouse button.
static void TL_Cursor_f(void)
{
    tlLayout_t L;
    if (!DE_Ready()) {
        return;
    }
    TL_Layout(&L);
    if (Cmd_Argc() >= 4 && !Q_stricmp(Cmd_Argv(1), "button")) {
        // harness: demo_tlcursor button <1|2> <1 down|0 up> - a mouse button at the cursor, as the real one
        int b = atoi(Cmd_Argv(2)) == 2 ? K_MOUSE2 : K_MOUSE1, d = atoi(Cmd_Argv(3)) ? 1 : 0;
        CL_DemoEd_KeyEvent(b, d ? qtrue : qfalse);
        return;
    }
    if (Cmd_Argc() >= 4 && !Q_stricmp(Cmd_Argv(1), "xy")) {
        tlc.x = (float)atof(Cmd_Argv(2));
        tlc.y = (float)atof(Cmd_Argv(3));
    } else if (Cmd_Argc() >= 2) {
        tlc.x = TL_MsToX(&L, (int)(atof(Cmd_Argv(1)) * 1000.0f));
        tlc.y = L.ty;
    }
    tlc.placed  = qtrue;
    tlc.movedAt = cls.realtime;
    Com_Printf(
        "^~^~^ DEMOED timeline cursor %.1f %.1f (track %.1f..%.1f y %.1f, total %.2f s, %d px/s)\n", tlc.x, tlc.y, L.tx0,
        L.tx1, L.ty, TL_TotalMs() / 1000.0f, (int)((L.tx1 - L.tx0) * 1000.0f / TL_TotalMs())
    );
}

/*
==================
HIGHLIGHT REEL (v1.10.56)

KP8 cuts about a minute of the demo's best moments together: the highlight markers (multi-kills, vehicles,
completed objectives, explosions near the player, the recorded player's kills and death) ranked by score, a
few seconds of lead-in and follow-through each, merged where they overlap, played in demo order. It plays at
once as a preview, and is saved beside the camera path (demos/cameras/<demo>.reel): a render of the demo
(F10's lastclip, the Film Room) then records the reel instead of the whole demo, and finishes the video at
its end. KP8 during the reel stops it; "demo_reel clear" removes it.
==================
*/
#define TL_REEL_MAX    24
#define TL_REEL_TARGET 60000

static struct {
    qboolean active, rendering, autoTried;
    int      n, idx, landAt;
    int      a[TL_REEL_MAX], b[TL_REEL_MAX];
    char     file[MAX_OSPATH]; // the demo it was cut from
} s_reel;

static const char *TL_ReelPath(void)
{
    return va("demos/cameras/%s.reel", de.baseName);
}

static void TL_ReelSave(void)
{
    fileHandle_t f;
    int          i;
    if (!de.baseName[0] || !(f = FS_FOpenFileWrite(TL_ReelPath()))) {
        Com_Printf("Demo editor: could not save the reel\n");
        return;
    }
    FS_Printf(f, "// HZM demo highlight reel v1 - clip <from_ms> <to_ms> (display ms)\n");
    for (i = 0; i < s_reel.n; i++) {
        FS_Printf(f, "clip %d %d\n", s_reel.a[i], s_reel.b[i]);
    }
    FS_FCloseFile(f);
}

static qboolean TL_ReelLoad(void)
{
    char *buf, *p, *tok;
    s_reel.n = 0;
    if (!de.baseName[0] || FS_ReadFile(TL_ReelPath(), (void **)&buf) <= 0 || !buf) {
        return qfalse;
    }
    p = buf;
    while ((tok = COM_ParseExt(&p, qtrue))[0]) {
        if (!Q_stricmp(tok, "clip") && s_reel.n < TL_REEL_MAX) {
            s_reel.a[s_reel.n] = atoi(COM_ParseExt(&p, qfalse));
            s_reel.b[s_reel.n] = atoi(COM_ParseExt(&p, qfalse));
            if (s_reel.b[s_reel.n] > s_reel.a[s_reel.n]) {
                s_reel.n++;
            }
        }
        SkipRestOfLine(&p);
    }
    FS_FreeFile(buf);
    Q_strncpyz(s_reel.file, tl.file, sizeof(s_reel.file));
    return s_reel.n > 0 ? qtrue : qfalse;
}

typedef struct {
    int a, b, score, ms;
} tlReelCand_t;

static int TL_ReelCandCmp(const void *x, const void *y)
{
    const tlReelCand_t *p = (const tlReelCand_t *)x, *q = (const tlReelCand_t *)y;
    if (p->score != q->score) {
        return q->score - p->score;
    }
    return p->ms - q->ms;
}

static int TL_ReelClipCmp(const void *x, const void *y)
{
    return ((const int *)x)[0] - ((const int *)y)[0];
}

// pick the clips: best first until about TL_REEL_TARGET ms, then in demo order
static int TL_ReelBuild(void)
{
    static tlReelCand_t c[TL_MAX_MARK];
    int                 nc = 0, i, j, k, minSc = 3, total = 0, ms, sc, sel[TL_REEL_MAX][2], ns = 0;

    for (i = 0; i < tl.numMark; i++) {
        if (TL_MarkScore(i, &ms) >= 3) {
            break;
        }
    }
    if (i >= tl.numMark) {
        minSc = 1; // nothing big happened: any marker will do
    }
    for (i = 0; i < tl.numMark; i++) {
        const tlMark_t *m = &tl.mark[i];
        int             a, b;
        sc = TL_MarkScore(i, &ms);
        if (sc < minSc) {
            continue;
        }
        a = ms - (m->kind == TLM_MULTI ? 3000 : 4000);
        b = (m->ms2 > ms ? m->ms2 : ms) + 2500;
        for (k = tl.numSeg - 1; k > 0 && ms < tl.segStart[k]; k--) {
        }
        if (k >= 0 && k < tl.numSeg) {
            // a clip never crosses a level change (and stops short of a level's last snapshots)
            int lo = tl.segStart[k], hi = TL_SegEndMs(k) - 2 * DE_SegStartGap();
            a = a < lo ? lo : a;
            b = b > hi ? hi : b;
        }
        if (b - a < 1500) {
            continue;
        }
        c[nc].a     = a;
        c[nc].b     = b;
        c[nc].score = sc;
        c[nc].ms    = ms;
        nc++;
    }
    qsort(c, nc, sizeof(c[0]), TL_ReelCandCmp);
    for (i = 0; i < nc && total < TL_REEL_TARGET - 3000; i++) {
        for (j = 0; j < ns; j++) {
            if (c[i].a <= sel[j][1] + 1000 && c[i].b >= sel[j][0] - 1000) {
                break; // overlaps a clip already in: grow it
            }
        }
        if (j < ns) {
            int a = c[i].a < sel[j][0] ? c[i].a : sel[j][0], b = c[i].b > sel[j][1] ? c[i].b : sel[j][1];
            int add = (b - a) - (sel[j][1] - sel[j][0]);
            if (total + add <= TL_REEL_TARGET + 5000) {
                sel[j][0] = a;
                sel[j][1] = b;
                total += add;
            }
            continue;
        }
        if (ns >= TL_REEL_MAX) {
            break;
        }
        if (total + (c[i].b - c[i].a) > TL_REEL_TARGET + 5000) {
            if (TL_REEL_TARGET - total < 3000) {
                continue;
            }
            c[i].a = c[i].b - (TL_REEL_TARGET - total); // the last one, cut to fit
        }
        sel[ns][0] = c[i].a;
        sel[ns][1] = c[i].b;
        total += c[i].b - c[i].a;
        ns++;
    }
    qsort(sel, ns, sizeof(sel[0]), TL_ReelClipCmp);
    s_reel.n = 0;
    for (i = 0; i < ns; i++) {
        if (s_reel.n && sel[i][0] <= s_reel.b[s_reel.n - 1] + 500) {
            if (sel[i][1] > s_reel.b[s_reel.n - 1]) {
                s_reel.b[s_reel.n - 1] = sel[i][1]; // touching after all: one clip
            }
            continue;
        }
        s_reel.a[s_reel.n] = sel[i][0];
        s_reel.b[s_reel.n] = sel[i][1];
        s_reel.n++;
    }
    Q_strncpyz(s_reel.file, tl.file, sizeof(s_reel.file));
    return s_reel.n;
}

static int TL_ReelLength(void)
{
    int i, t = 0;
    for (i = 0; i < s_reel.n; i++) {
        t += s_reel.b[i] - s_reel.a[i];
    }
    return t;
}

static void TL_ReelGo(int i)
{
    s_reel.idx    = i;
    s_reel.landAt = Sys_Milliseconds();
    if (developer && developer->integer) {
        Com_Printf("^~^~^ DEMOED reel clip %d/%d %.2f-%.2f s\n", i + 1, s_reel.n, s_reel.a[i] / 1000.0f,
                   s_reel.b[i] / 1000.0f);
    }
    TL_Seek(s_reel.a[i], "reel");
    de.paused = qfalse;
}

static void TL_ReelStart(qboolean rendering)
{
    if (s_reel.n <= 0) {
        return;
    }
    s_reel.active    = qtrue;
    s_reel.rendering = rendering;
    de.speed         = 1.0f;
    de.pathPlaying   = qfalse;
    TL_ReelGo(0);
}

static void TL_ReelStop(const char *why)
{
    if (!s_reel.active) {
        return;
    }
    s_reel.active = qfalse;
    Com_Printf("Demo editor: highlight reel %s\n", why);
    if (s_reel.rendering && CL_VideoRecording()) {
        // finish the render the way F11 does (stop the AVI, back to the menu)
        Cbuf_AddText(Q_stristr(Cvar_VariableString("clip_f11"), "f11_go") ? "vstr clip_f11\n" : "stopvideo\n");
    }
    s_reel.rendering = qfalse;
}

static void TL_ReelUserSeek(const char *why)
{
    if (s_reel.active && strcmp(why, "reel")) {
        TL_ReelStop("stopped (you moved)");
    }
}

static void TL_ReelFrame(void)
{
    int now, i;
    if (s_reel.n && Q_stricmp(s_reel.file, tl.file)) {
        s_reel.n      = 0; // another demo
        s_reel.active = qfalse;
    }
    if (!CL_VideoRecording()) {
        s_reel.autoTried = qfalse;
    } else if (!s_reel.autoTried && de.started && !s_reel.active) {
        // a render of a demo that has a reel records the reel
        s_reel.autoTried = qtrue;
        if (TL_ReelLoad()) {
            Com_Printf("Demo editor: rendering the highlight reel (%d clips, %.0f s)\n", s_reel.n,
                       TL_ReelLength() / 1000.0f);
            TL_ReelStart(qtrue);
        }
    }
    if (!s_reel.active || !de.started || s_pend.active || clc.state != CA_ACTIVE) {
        return;
    }
    now = (int)DE_DisplayMs();
    i   = s_reel.idx;
    if (now >= s_reel.b[i]) {
        if (i + 1 >= s_reel.n) {
            de.paused = qtrue;
            TL_ReelStop("finished");
        } else {
            TL_ReelGo(i + 1);
        }
        return;
    }
    if (now < s_reel.a[i] - 1500 && Sys_Milliseconds() - s_reel.landAt > 3000) {
        TL_ReelGo(i); // the seek did not land (a level was loading): again
    }
}

static void TL_ReelDraw(const tlLayout_t *L)
{
    vec4_t span = {1.0f, 0.86f, 0.52f, 0.55f}, cur = {1.0f, 0.95f, 0.75f, 1.0f};
    int    i;
    if (s_reel.n <= 0 || Q_stricmp(s_reel.file, tl.file)) {
        return;
    }
    for (i = 0; i < s_reel.n; i++) {
        float xa = TL_MsToX(L, s_reel.a[i]), xb = TL_MsToX(L, s_reel.b[i]);
        TL_Box(xa, L->ty + 11.5f * L->s, xb - xa < 2.0f ? 2.0f : xb - xa, 2.5f * L->s,
               s_reel.active && i == s_reel.idx ? cur : span);
    }
    if (s_reel.active) {
        char buf[48];
        Com_sprintf(buf, sizeof(buf), "HIGHLIGHT REEL  %d / %d", s_reel.idx + 1, s_reel.n);
        TL_Text(buf, L->px + 6.0f * L->s, L->py - 16.0f * L->s, L->s * 0.7f, cur);
    }
}

// KP8: cut the reel and preview it; during the reel, stop it
static void TL_ReelKey(void)
{
    if (s_reel.active) {
        TL_ReelStop("stopped");
        return;
    }
    if (!tl.done) {
        Com_Printf("Demo editor: still reading the demo for its highlights - try again in a moment\n");
        return;
    }
    if (!TL_ReelBuild()) {
        Com_Printf("Demo editor: no highlights in this demo to make a reel from\n");
        return;
    }
    TL_ReelSave();
    Com_Printf("Demo editor: highlight reel - %d clips, %.0f s. Saved: rendering this demo (F10 for lastclip, or the "
               "Film Room) now records the reel. KP8 stops it, demo_reel clear removes it.\n",
               s_reel.n, TL_ReelLength() / 1000.0f);
    TL_ReelStart(qfalse);
}

// demo_reel [clear | play]: KP8 from the console, remove the saved reel, play the saved one
static void TL_Reel_f(void)
{
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(Cmd_Argv(1), "clear")) {
        TL_ReelStop("stopped");
        s_reel.n = 0;
        FS_HomeRemove(TL_ReelPath());
        Com_Printf("Demo editor: highlight reel removed\n");
    } else if (!Q_stricmp(Cmd_Argv(1), "play")) {
        if (TL_ReelLoad()) {
            TL_ReelStart(qfalse);
        } else {
            Com_Printf("Demo editor: no saved reel for this demo\n");
        }
    } else {
        TL_ReelKey();
    }
}

// demo_mark next | prev: PgDn / PgUp from the console
static void TL_Mark_f(void)
{
    if (DE_Ready()) {
        TL_JumpMark(!Q_stricmp(Cmd_Argv(1), "prev") ? -1 : 1);
    }
}

/*
==================================================================================================================
v1.10.57 demo-cams: on-screen toasts, zoom / tilt (Z X , .), the auto-director (G), overlay toggles (1-4), the
state mirrors the F1 menu reads, and the menu lines of the editor's own tools. Keys only act while a demo plays
(CL_DemoEd_KeyEvent's letter block sits after the CL_DemoEd_Enabled() check): in play they are the player's own.
==================================================================================================================
*/

// a short line the cgame shows for a moment (cg_demoedit.c): any HUD mode, never into an F10 render
static void DE_Toast(const char *fmt, ...)
{
    static int s_n;
    va_list    ap;
    char       msg[128];

    if (CL_VideoRecording() || CL_DemoMenu_IsOpen()) {
        return; // never in a render; with the menu open the menu itself shows the value
    }
    va_start(ap, fmt);
    Q_vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    s_n = (s_n + 1) & 0xffff;
    Cvar_Set("demo_toast", va("%d|%s", s_n, msg));
}

// ---- zoom and tilt: the free camera's FOV and roll; KP Enter stores both in the waypoint, the path eases them
#define DE_FOV_MIN  10.0f
#define DE_FOV_MAX  130.0f
#define DE_ROLL_MAX 60.0f

void CL_DemoEd_Toast(const char *msg)
{
    DE_Toast("%s", msg);
}

static void DE_SetFov(float f)
{
    f = f < DE_FOV_MIN ? DE_FOV_MIN : (f > DE_FOV_MAX ? DE_FOV_MAX : f);
    Cvar_Set("demo_fov", va("%g", f));
    DE_Toast(de.pathPlaying ? "ZOOM   FOV %.0f   (the path's waypoints set it while it plays)" : "ZOOM   FOV %.0f", f);
}

static void DE_SetRoll(float r)
{
    r = r < -DE_ROLL_MAX ? -DE_ROLL_MAX : (r > DE_ROLL_MAX ? DE_ROLL_MAX : r);
    if (!de.freecam) {
        DE_PlayerEye(de.camOrg, de.camAng); // tilting starts the free camera where the eye is
        de.freecam = qtrue;
    }
    de.camAng[ROLL] = r;
    DE_Toast(de.pathPlaying ? "TILT   %+.0f deg   (the path's waypoints set it while it plays)" : "TILT   %+.0f deg", r);
}

// demo_zoom [+ | - | <fov>]   demo_tilt [+ | - | <deg> | 0]
static void DE_Zoom_f(void)
{
    const char *a = Cmd_Argv(1);
    float       step = keys[K_SHIFT].down ? 1.0f : 5.0f;
    if (!DE_Ready()) {
        return;
    }
    if (!a[0]) {
        Com_Printf("demo_zoom [+|-|<fov>]   now %g\n", demo_fov->value);
    } else if (!strcmp(a, "+")) {
        DE_SetFov(demo_fov->value - step); // + = zoom in = a narrower view
    } else if (!strcmp(a, "-")) {
        DE_SetFov(demo_fov->value + step);
    } else {
        DE_SetFov((float)atof(a));
    }
}

static void DE_Tilt_f(void)
{
    const char *a = Cmd_Argv(1);
    float       step = keys[K_SHIFT].down ? 1.0f : 5.0f;
    if (!DE_Ready()) {
        return;
    }
    if (!a[0]) {
        Com_Printf("demo_tilt [+|-|<deg>]   now %g\n", de.camAng[ROLL]);
    } else if (!strcmp(a, "+")) {
        DE_SetRoll(de.camAng[ROLL] + step);
    } else if (!strcmp(a, "-")) {
        DE_SetRoll(de.camAng[ROLL] - step);
    } else {
        DE_SetRoll((float)atof(a));
    }
}

// ---- the auto-director: a camera that cuts between the action on its own -----------------------------------
// It frames one player at a time from a set of shot types, cuts every few seconds, and cuts early to whoever a
// timeline highlight / kill / death is about just before it happens. Its clock is the demo's display clock, so an
// F10 render or the highlight reel gets the same cuts every time; a seek (the reel's included) re-frames at once.
typedef struct {
    float dist, yaw, height; // behind / around the subject (yaw 0 = behind him, looking where he looks)
    float smooth;            // how quickly the camera follows (1/s)
} deShot_t;

static const deShot_t s_dirShots[] = {
    {120.0f,  20.0f,  58.0f, 5.0f}, // over the shoulder
    {190.0f,  95.0f,  70.0f, 4.0f}, // side on
    {170.0f, 180.0f,  34.0f, 4.0f}, // low, from the front
    {400.0f,  35.0f, 250.0f, 2.5f}, // high and wide
    {260.0f,-110.0f,  90.0f, 3.0f}, // long, the other side
    {150.0f, -25.0f,  64.0f, 5.0f}, // the other shoulder
};
#define DE_NUM_SHOTS ((int)(sizeof(s_dirShots) / sizeof(s_dirShots[0])))

static struct {
    qboolean on;
    int      subject;   // client number
    int      shot;
    double   cutAt;     // display ms
    double   lastMs;    // display ms of the last frame (a jump = a seek)
    double   lastMarkMs;
    qboolean snap;      // place the camera outright (a cut, a seek)
    vec3_t   org;
    int      cuts;
} s_dir;

static cvar_t *demo_director;

// a pseudo-random number from the display time: the same demo moment always makes the same choice
static unsigned DE_DirRand(double ms, unsigned salt)
{
    unsigned x = (unsigned)(ms / 50.0) * 2654435761u ^ (salt * 40503u + 0x9e3779b9u);
    x ^= x >> 15;
    x *= 2246822519u;
    x ^= x >> 13;
    return x;
}

// the players this snapshot carries (the recorded one first), living ones only
static int DE_DirCandidates(int *out, int max)
{
    int n = 0, k;
    if (!cl.snap.valid) {
        return 0;
    }
    if (cl.snap.ps.stats[STAT_HEALTH] > 0) {
        out[n++] = cl.snap.ps.clientNum;
    }
    for (k = 0; k < cl.snap.numEntities && n < max; k++) {
        entityState_t *es = &cl.parseEntities[(cl.snap.parseEntitiesNum + k) & (MAX_PARSE_ENTITIES - 1)];
        if (es->number >= MAX_CLIENTS || es->number == cl.snap.ps.clientNum || es->eType != ET_PLAYER) {
            continue;
        }
        if (es->eFlags & EF_DEAD) {
            continue;
        }
        out[n++] = es->number;
    }
    return n;
}

static float DE_DirSubjectYaw(int slot)
{
    int k;
    if (slot == cl.snap.ps.clientNum) {
        return cl.snap.ps.viewangles[YAW];
    }
    for (k = 0; k < cl.snap.numEntities; k++) {
        entityState_t *es = &cl.parseEntities[(cl.snap.parseEntitiesNum + k) & (MAX_PARSE_ENTITIES - 1)];
        if (es->number == slot) {
            return es->angles[YAW];
        }
    }
    return 0.0f;
}

// the player a mark's victim name belongs to, or -1
static int DE_DirSlotByName(const char *name)
{
    char a[MAX_NAME_LENGTH], b[MAX_NAME_LENGTH];
    int  i;
    if (!name || !name[0]) {
        return -1;
    }
    Q_strncpyz(a, name, sizeof(a));
    Q_CleanStr(a);
    for (i = 0; i < MAX_CLIENTS; i++) {
        const char *cs = DE_CS(CS_PLAYERS + i);
        if (!cs[0]) {
            continue;
        }
        Q_strncpyz(b, Info_ValueForKey(cs, "name"), sizeof(b));
        Q_CleanStr(b);
        if (b[0] && !Q_stricmp(a, b)) {
            return i;
        }
    }
    return -1;
}

static void DE_DirCut(double now, int subject, int shot, double holdMs)
{
    s_dir.subject = subject;
    s_dir.shot    = shot;
    s_dir.cutAt   = now + holdMs;
    s_dir.snap    = qtrue;
    s_dir.cuts++;
}

// a timeline highlight / kill / death coming up within the next second: cut to it now
static qboolean DE_DirEvent(double now)
{
    int    i, best = -1;
    double bestMs = 0;

    for (i = 0; i < tl.numMark; i++) {
        const tlMark_t *m = &tl.mark[i];
        if (m->ms < 0 || m->ms <= s_dir.lastMarkMs || m->ms <= now - 200 || m->ms > now + 1000) {
            continue;
        }
        if (m->kind == TLM_WP || m->guess) {
            continue;
        }
        if (best < 0 || m->ms < bestMs) {
            best   = i;
            bestMs = m->ms;
        }
    }
    if (best < 0) {
        return qfalse;
    }
    {
        const tlMark_t *m    = &tl.mark[best];
        int             subj = cl.snap.ps.clientNum, v;
        int             shot;
        double          endMs = (m->ms2 > m->ms ? m->ms2 : m->ms) + 2600.0;
        if (m->kind == TLM_KILL || m->kind == TLM_DEATH || m->kind == TLM_FRAG) {
            v = DE_DirSlotByName(m->victim);
            if (v >= 0) {
                subj = v;
            }
        }
        // explosions, vehicles and multi-kills read best wide; one man's kill or death closer in
        shot = (m->kind == TLM_BOOM || m->kind == TLM_VEH || m->kind == TLM_MULTI) ? 3 : (int)(DE_DirRand(m->ms, 7) % 3);
        s_dir.lastMarkMs = m->ms;
        DE_DirCut(now, subj, shot, endMs - now);
    }
    return qtrue;
}

static void DE_DirectorFrame(float dtSec)
{
    double         now = DE_DisplayMs();
    vec3_t         tgt, want, fwd, d, ya, head;
    const deShot_t *sh;
    trace_t        tr;
    vec3_t         mins = {-6, -6, -6}, maxs = {6, 6, 6};
    float          k;
    int            tries;

    if (fabs(now - s_dir.lastMs) > 800.0) {
        // a seek (a reel clip, the timeline, a level change): frame again from here
        s_dir.cutAt      = now;
        s_dir.lastMarkMs = now - 1.0;
        s_dir.snap       = qtrue;
    }
    s_dir.lastMs = now;

    if (!DE_DirEvent(now) && now >= s_dir.cutAt) {
        int cand[MAX_CLIENTS], n = DE_DirCandidates(cand, MAX_CLIENTS);
        unsigned r = DE_DirRand(now, (unsigned)s_dir.cuts);
        int      subj = cl.snap.ps.clientNum, shot;
        if (n > 1 && (r % 100) >= 55) {
            subj = cand[1 + (r >> 8) % (n - 1)]; // 45% of the plain cuts go to someone else
        } else if (n > 0) {
            subj = cand[0];
        }
        shot = (int)((r >> 16) % DE_NUM_SHOTS);
        if (shot == s_dir.shot && subj == s_dir.subject) {
            shot = (shot + 1) % DE_NUM_SHOTS;
        }
        DE_DirCut(now, subj, shot, 3500.0 + (double)((r >> 4) % 2500));
    }

    if (!DE_FollowTarget(s_dir.subject, de.demoTime, tgt)) {
        // gone from the snapshot (out of the recorder's view, dead and removed): back to the recorded player
        if (s_dir.subject != cl.snap.ps.clientNum) {
            DE_DirCut(now, cl.snap.ps.clientNum, s_dir.shot, 3000.0);
        }
        return;
    }
    VectorCopy(tgt, head);

    // the shot's camera spot, pulled in where a wall is in the way (and another shot when it would be too close)
    for (tries = 0; tries < DE_NUM_SHOTS; tries++) {
        sh = &s_dirShots[s_dir.shot];
        VectorSet(ya, 0, DE_DirSubjectYaw(s_dir.subject) + sh->yaw, 0);
        AngleVectors(ya, fwd, NULL, NULL);
        VectorMA(head, -sh->dist, fwd, want);
        want[2] += sh->height - 10.0f;
        CM_BoxTrace(&tr, head, want, mins, maxs, 0, CONTENTS_SOLID, qfalse);
        if (tr.fraction >= 1.0f) {
            break;
        }
        if (tr.fraction * sh->dist > 70.0f) {
            VectorSubtract(want, head, d);
            VectorMA(head, tr.fraction * 0.85f, d, want);
            break;
        }
        s_dir.shot = (s_dir.shot + 1) % DE_NUM_SHOTS;
        s_dir.snap = qtrue;
    }

    if (s_dir.snap) {
        VectorCopy(want, s_dir.org);
        s_dir.snap = qfalse;
    } else {
        k = 1.0f - (float)exp(-dtSec * s_dirShots[s_dir.shot].smooth);
        s_dir.org[0] += (want[0] - s_dir.org[0]) * k;
        s_dir.org[1] += (want[1] - s_dir.org[1]) * k;
        s_dir.org[2] += (want[2] - s_dir.org[2]) * k;
    }
    VectorCopy(s_dir.org, de.camOrg);
    VectorSubtract(head, de.camOrg, d);
    if (VectorLength(d) > 1.0f) {
        vec3_t ang;
        vectoangles(d, ang);
        de.camAng[PITCH] = AngleNormalize180(ang[PITCH]);
        de.camAng[YAW]   = AngleNormalize180(ang[YAW]);
        de.camAng[ROLL]  = 0;
    }
    de.freecam = qtrue;
}

static void DE_SetDirector(qboolean on)
{
    if (on == s_dir.on) {
        return;
    }
    s_dir.on = on;
    if (on) {
        DE_TacticalOff();
        if (de.pathPlaying) {
            de.pathPlaying = qfalse; // one camera owner at a time
        }
        s_dir.lastMs     = -1e9; // first frame frames at once
        s_dir.lastMarkMs = -1.0;
        de.freecam       = qtrue;
    }
    Cvar_Set("demo_director", on ? "1" : "0");
    DE_Toast(on ? "AUTO-DIRECTOR   on   (G off)" : "AUTO-DIRECTOR   off");
}

// demo_director [toggle | on | off]
static void DE_Director_f(void)
{
    const char *a = Cmd_Argc() > 1 ? Cmd_Argv(1) : "toggle";
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "on") || !strcmp(a, "1")) {
        DE_SetDirector(qtrue);
    } else if (!Q_stricmp(a, "off") || !strcmp(a, "0")) {
        DE_SetDirector(qfalse);
    } else {
        DE_SetDirector(!s_dir.on);
    }
}

// ---- overlay toggles: kill feed, chat, compass, objectives - each on its own, demos only ---------------------
static const char *s_ovCvar[4]  = {"demo_ovKillfeed", "demo_ovChat", "demo_ovCompass", "demo_ovObjectives"};
static const char *s_ovLabel[4] = {"KILL FEED", "CHAT", "COMPASS", "OBJECTIVES"};

// qtrue when overlay n (0 kill feed, 1 chat, 2 compass, 3 objectives) should show: always outside demo playback
qboolean CL_DemoEd_OverlayOn(int n)
{
    if (n < 0 || n > 3 || !clc.demoplaying) {
        return qtrue;
    }
    return Cvar_VariableIntegerValue(s_ovCvar[n]) ? qtrue : qfalse;
}

static void DE_ToggleOverlay(int n)
{
    int on = !Cvar_VariableIntegerValue(s_ovCvar[n]);
    Cvar_Set(s_ovCvar[n], on ? "1" : "0");
    if (!on && n <= 1) {
        UI_DemoEdClearDMBox(); // the kill feed and the chat share one box: what it already shows goes too
    }
    DE_Toast("%s   %s", s_ovLabel[n], on ? "on" : "off");
}

// demo_overlay <killfeed | chat | compass | objectives> [0 | 1]
static void DE_Overlay_f(void)
{
    static const char *names[4] = {"killfeed", "chat", "compass", "objectives"};
    int                i;
    for (i = 0; i < 4; i++) {
        if (!Q_stricmp(Cmd_Argv(1), names[i])) {
            if (Cmd_Argc() > 2) {
                Cvar_Set(s_ovCvar[i], atoi(Cmd_Argv(2)) ? "1" : "0");
                DE_Toast("%s   %s", s_ovLabel[i], atoi(Cmd_Argv(2)) ? "on" : "off");
            } else {
                DE_ToggleOverlay(i);
            }
            return;
        }
    }
    Com_Printf("demo_overlay <killfeed|chat|compass|objectives> [0|1]   (1 2 3 4 during a demo)\n");
}

// ---- the menu's view of the editor's state (CVAR_ROM mirrors, written when they change) ----------------------
static void DE_Mirror(const char *name, const char *val)
{
    if (strcmp(Cvar_VariableString(name), val)) {
        Cvar_Set(name, val);
    }
}

static void DE_PublishMirrors(void)
{
    DE_Mirror("demo_freecamOn", de.freecam ? "1" : "0");
    DE_Mirror("demo_pausedOn", de.paused ? "1" : "0");
    DE_Mirror("demo_pathOn", de.pathPlaying ? "1" : "0");
    DE_Mirror("demo_speedNow", va("%g", de.speed));
    DE_Mirror("demo_cleanOn", s_hudMode == 3 ? "1" : "0");
    DE_Mirror("demo_roll", va("%g", de.camAng[ROLL]));
    DE_Mirror("demo_pathTimed", de.pathRealtime ? "1" : "0");
    DE_Mirror("demo_lockOn", de.lockMode != DE_LOCK_OFF ? "1" : "0");
    DE_Mirror("demo_tacticalOn", s_tactical ? "1" : "0");
}

// small commands the menu clicks (the keys do the same)
static void DE_MenuCmd_f(void)
{
    const char *a = Cmd_Argv(1);
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "freecam")) {
        DE_ToggleFreecam();
    } else if (!Q_stricmp(a, "pause")) {
        de.paused = !de.paused;
    } else if (!Q_stricmp(a, "path")) {
        if (de.pathPlaying) {
            DE_PathStop();
        } else {
            DE_SetDirector(qfalse);
            DE_PathPlay();
        }
    } else if (!Q_stricmp(a, "waypoint")) {
        DE_AddWaypoint();
    } else if (!Q_stricmp(a, "speed")) {
        DE_SetSpeed((float)atof(Cmd_Argv(2)));
    } else if (!Q_stricmp(a, "hud")) {
        DE_SetHud(atoi(Cmd_Argv(2)));
    } else if (!Q_stricmp(a, "lock")) {
        if (de.lockMode != DE_LOCK_OFF) {
            de.lockMode = DE_LOCK_OFF;
            DE_Toast("AIM LOCK   off");
        } else {
            de.lockMode = DE_LOCK_FOLLOW;
            de.lockSlot = cl.snap.ps.clientNum;
            DE_Toast("AIM LOCK   follows player %d", de.lockSlot);
        }
        DE_SaveCam();
    } else if (!Q_stricmp(a, "tactical")) {
        DE_ToggleTactical();
    }
}

// the menu lines of the editor's own tools (the other v1.10.57 tools register theirs in their own init)
static void DE_RegisterMenu(void)
{
    static const demoMenuItem_t items[] = {
        {"Camera", "Free camera", "KP0", DMK_TOGGLE, "demo_freecamOn", "demo_menu freecam", 0, 0, 0, NULL},
        {"Camera", "Auto-director", "G", DMK_TOGGLE, "demo_director", "demo_director toggle", 0, 0, 0, NULL},
        {"Camera", "Zoom (FOV)", "Z / X", DMK_VALUE, "demo_fov", "demo_zoom", DE_FOV_MIN, DE_FOV_MAX, 5, "%.0f"},
        {"Camera", "Tilt (roll)", ", / .", DMK_VALUE, "demo_roll", "demo_tilt", -DE_ROLL_MAX, DE_ROLL_MAX, 5, "%+.0f deg"},
        {"Camera", "Camera speed", "", DMK_VALUE, "demo_camSpeed", "", 50, 1500, 50, "%.0f"},
        {"Camera", "Tactical view", "T", DMK_TOGGLE, "demo_tacticalOn", "demo_menu tactical", 0, 0, 0, NULL},
        {"Camera", "Next player's eyes", "P", DMK_ACTION, "", "demo_pov next", 0, 0, 0, NULL},
        {"Path", "Add waypoint", "KP Enter", DMK_ACTION, "", "demo_menu waypoint", 0, 0, 0, NULL},
        {"Path", "Play path", "KP +", DMK_TOGGLE, "demo_pathOn", "demo_menu path", 0, 0, 0, NULL},
        {"Path", "Timed path (even steps)", "", DMK_TOGGLE, "demo_pathTimed", "demo_path timed", 0, 0, 0, NULL},
        {"Path", "Timed path: seconds a step", "", DMK_VALUE, "demo_pathSegTime", "", 0.5f, 10, 0.5f, "%.1f"},
        {"Path", "Aim lock (follow player)", "", DMK_TOGGLE, "demo_lockOn", "demo_menu lock", 0, 0, 0, NULL},
        {"Path", "Clear waypoints", "", DMK_ACTION, "", "demo_camera_clear", 0, 0, 0, NULL},
        {"Playback", "Pause", "Del", DMK_TOGGLE, "demo_pausedOn", "demo_menu pause", 0, 0, 0, NULL},
        {"Playback", "Speed", "KP 1 2 3 7 9", DMK_VALUE, "demo_speedNow", "demo_menu speed", 0.1f, 5, 0.25f, "%.2fx"},
        {"Playback", "Next highlight", "PgDn", DMK_ACTION, "", "demo_mark next", 0, 0, 0, NULL},
        {"Playback", "Previous highlight", "PgUp", DMK_ACTION, "", "demo_mark prev", 0, 0, 0, NULL},
        {"Playback", "Highlight reel", "KP 8", DMK_ACTION, "", "demo_reel", 0, 0, 0, NULL},
        {"Picture", "HUD mode (full / names / none / clean)", "KP -", DMK_VALUE, "demo_hud", "demo_menu hud", 0, 3, 1, "%.0f"},
        {"Picture", "Clean shot", "H", DMK_TOGGLE, "demo_cleanOn", "demo_clean", 0, 0, 0, NULL},
        {"Picture", "Letterbox", "L", DMK_TOGGLE, "demo_letterbox", "demo_letterbox_toggle", 0, 0, 0, NULL},
        {"Picture", "Letterbox shape", "", DMK_VALUE, "demo_letterbox", "", 1.5f, 2.76f, 0.05f, "%.2f:1"},
        {"Picture", "Filter", "KP * / KP /", DMK_VALUE, "r_ppFilter", "filter", 0, HZM_NUM_FILTERS, 1, "%.0f"},
        {"Picture", "Filter strength", "", DMK_VALUE, "r_ppFilterStrength", "", 0, 1, 0.1f, "%.1f"},
        {"Picture", "Corner view (another player)", "I", DMK_ACTION, "", "demo_pip toggle", 0, 0, 0, NULL},
        {"Picture", "Corner view: next player", "O", DMK_ACTION, "", "demo_pip next", 0, 0, 0, NULL},
        {"Overlays", "Kill feed", "1", DMK_TOGGLE, "demo_ovKillfeed", "", 0, 0, 0, NULL},
        {"Overlays", "Chat", "2", DMK_TOGGLE, "demo_ovChat", "", 0, 0, 0, NULL},
        {"Overlays", "Compass", "3", DMK_TOGGLE, "demo_ovCompass", "", 0, 0, 0, NULL},
        {"Overlays", "Objectives", "4", DMK_TOGGLE, "demo_ovObjectives", "", 0, 0, 0, NULL},
        {"Overlays", "Head icons", "Shift 1", DMK_TOGGLE, "demo_showIcons", "demo_show icons", 0, 0, 0, "SHOW|HIDE"},
        {"Overlays", "Player names", "Shift 2", DMK_TOGGLE, "demo_showNames", "demo_show names", 0, 0, 0, "SHOW|HIDE"},
    };
    int i;
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

static void DE_Init57(void)
{
    int i;
    Cvar_Get("demo_toast", "", CVAR_ROM);
    demo_director = Cvar_Get("demo_director", "0", CVAR_ROM);
    for (i = 0; i < 4; i++) {
        Cvar_Get(s_ovCvar[i], "1", CVAR_ARCHIVE);
    }
    Cvar_Get("demo_freecamOn", "0", CVAR_ROM);
    Cvar_Get("demo_pausedOn", "0", CVAR_ROM);
    Cvar_Get("demo_pathOn", "0", CVAR_ROM);
    Cvar_Get("demo_speedNow", "1", CVAR_ROM);
    Cvar_Get("demo_cleanOn", "0", CVAR_ROM);
    Cvar_Get("demo_roll", "0", CVAR_ROM);
    Cvar_Get("demo_lockOn", "0", CVAR_ROM);
    Cvar_Get("demo_tacticalOn", "0", CVAR_ROM);
    Cmd_AddCommand("demo_zoom", DE_Zoom_f);
    Cmd_AddCommand("demo_tilt", DE_Tilt_f);
    Cmd_AddCommand("demo_director", DE_Director_f);
    Cmd_AddCommand("demo_overlay", DE_Overlay_f);
    Cvar_Get(s_visCvar[0], "1", CVAR_ROM);
    Cvar_Get(s_visCvar[1], "1", CVAR_ROM);
    Cmd_AddCommand("demo_show", DE_Show_f);
    Cmd_AddCommand("demo_menu", DE_MenuCmd_f);
    Cmd_AddCommand("demo_menutest", CL_DemoMenu_Test_f);
    DE_RegisterMenu();
}

static qboolean DE_DirectorOn(void)
{
    return s_dir.on;
}

static void DE_Reset57(void)
{
    s_dir.on = qfalse;
    if (demo_director) {
        Cvar_Set("demo_director", "0");
    }
    CL_DemoMenu_Close();
}

/*
==================
TRIM + CAPTIONS (v1.10.57)

Clips: [ marks the in point, ] the out point, \ saves the piece as its own demo (the Film Room's export:
a keyframe at the in point, then the demo's own messages). The points are timeline times kept per demo in
demos/cameras/<demo>.clip, drawn as brackets with the range shaded. Click one to select it (and see that
frame), drag it to move it, Del clears it. The Film Room can only cut where the playback stands, so a save
after a drag first seeks to the in point and marks it there, then to the out point, then comes back.
With demo_renderRange 1, a render of the demo (F10, the Film Room) records just the marked range.

Captions: Y opens a text box at the playback time (Enter keeps it, Esc drops it). A caption shows lower
centre for demo_captionLen seconds (fading in and out) and burns into renders, since it draws in the same
2D pass. Each is a marker under the track: click selects it, a second click (or Enter) edits it, Del
removes it. Saved per demo in demos/cameras/<demo>.cap; a saved clip takes the captions inside its range.
==================
*/
#define TL_CAP_MAX  64
#define TL_CAP_TEXT 96

typedef struct {
    int  ms, dur;
    char text[TL_CAP_TEXT];
} tlCap_t;

static struct {
    char     file[MAX_OSPATH]; // the demo the points and captions belong to (tl.file)
    int      in, out;          // display ms, -1 = not set
    int      frIn, frOut;      // the points the Film Room's own clip was last marked at
    int      sel;              // 0 none, 1 in, 2 out, 3 caption selCap
    int      selCap;
    int      hIn, hOut, hCap;  // under the cursor
    int      drag;             // 1 / 2 = moving the in / out point
    qboolean dragWasPaused, dragMoved;
    float    pressX;
    // \ after a drag: seek, mark, seek, mark, export, come back
    int      job, jobBack, jobAt;
    qboolean jobPaused;
    char     jobName[MAX_QPATH];
    // demo_renderRange
    qboolean rangeTried, ranging;
    int      rangeLandAt;
    tlCap_t  cap[TL_CAP_MAX];
    int      numCap;
    // HZM coop [v1.10.59] camera path editing: sel 4 = waypoint selWp, drag 3 = retiming it
    int      selWp, hWp;
    int      dragWpMs; // its time when the drag began
} s_cut = {"", -1, -1, -1, -1, 0, -1, 0, 0, -1};

// HZM coop [v1.10.59] the path editing block (after the trim + caption code)
static void     PE_SelectWp(int n, qboolean jump);
static void     PE_MoveSel(qboolean retime);
static void     PE_DeleteSel(void);
static void     PE_UndoFrame(void);
static qboolean PE_Key(int key, qboolean down);
static void     TH_Frame(void);
static void     WX_Frame(void);
static void     ST_Frame(void);
static qboolean FW_Key(int key, qboolean down);
static void     FW_DrawMarker(void);
static qboolean ST_Key(int key, qboolean down);
static qboolean ST_HoldForCard(void);
static qboolean WX_Key(int key, qboolean down);
static qboolean TH_Key(int key, qboolean down);
static void     TH_DrawHover(float x, float top, int ms, const tlLayout_t *L);

static struct {
    qboolean open, wasPaused;
    int      idx;  // the caption being edited, -1 = a new one
    int      atMs; // a new one's time
    char     buf[TL_CAP_TEXT];
    int      len, cur;
    int      openAt;
    int      eat; // the Y that opened the box also arrives as a character: drop it
} s_capEd;

static cvar_t *demo_renderRange;
static cvar_t *demo_captionLen;

static const char *TL_CutPath(const char *ext)
{
    return va("demos/cameras/%s.%s", de.baseName, ext);
}

static qboolean TL_CutDragging(void)
{
    return s_cut.drag ? qtrue : qfalse;
}

static int TL_CapCmp(const void *x, const void *y)
{
    return ((const tlCap_t *)x)->ms - ((const tlCap_t *)y)->ms;
}

static void TL_ClipSaveFile(void)
{
    fileHandle_t f;
    if (!de.baseName[0]) {
        return;
    }
    if (s_cut.in < 0) {
        FS_HomeRemove(TL_CutPath("clip"));
        return;
    }
    if (!(f = FS_FOpenFileWrite(TL_CutPath("clip")))) {
        return;
    }
    FS_Printf(f, "// HZM demo clip points v1 - in <ms> out <ms> (display ms, -1 = not set)\n");
    FS_Printf(f, "in %d\nout %d\n", s_cut.in, s_cut.out);
    FS_FCloseFile(f);
}

static void TL_CapWrite(const char *path, int from, int to, int shift)
{
    fileHandle_t f;
    int          i;
    if (!(f = FS_FOpenFileWrite(path))) {
        Com_Printf("Demo editor: could not save the captions\n");
        return;
    }
    FS_Printf(f, "// HZM demo captions v1 - cap <ms> <duration_ms> \"text\" (display ms)\n");
    for (i = 0; i < s_cut.numCap; i++) {
        const tlCap_t *c = &s_cut.cap[i];
        if (c->ms >= from && c->ms < to) {
            int dur = c->dur;
            if (c->ms + dur > to) {
                dur = to - c->ms;
            }
            FS_Printf(f, "cap %d %d \"%s\"\n", c->ms - shift, dur, c->text);
        }
    }
    FS_FCloseFile(f);
}

static void TL_CapSaveFile(void)
{
    if (!de.baseName[0]) {
        return;
    }
    if (s_cut.numCap <= 0) {
        FS_HomeRemove(TL_CutPath("cap"));
        return;
    }
    TL_CapWrite(TL_CutPath("cap"), 0, 0x7fffffff, 0);
}

static void TL_CutLoad(void)
{
    char *buf, *p, *tok;
    s_cut.in = s_cut.out = -1;
    s_cut.numCap         = 0;
    if (FS_ReadFile(TL_CutPath("clip"), (void **)&buf) > 0 && buf) {
        p = buf;
        while ((tok = COM_ParseExt(&p, qtrue))[0]) {
            if (!Q_stricmp(tok, "in")) {
                s_cut.in = atoi(COM_ParseExt(&p, qfalse));
            } else if (!Q_stricmp(tok, "out")) {
                s_cut.out = atoi(COM_ParseExt(&p, qfalse));
            }
            SkipRestOfLine(&p);
        }
        FS_FreeFile(buf);
        if (s_cut.in < 0 || s_cut.out <= s_cut.in) {
            s_cut.out = -1;
        }
    }
    if (FS_ReadFile(TL_CutPath("cap"), (void **)&buf) > 0 && buf) {
        p = buf;
        while ((tok = COM_ParseExt(&p, qtrue))[0]) {
            if (!Q_stricmp(tok, "cap") && s_cut.numCap < TL_CAP_MAX) {
                tlCap_t *c = &s_cut.cap[s_cut.numCap];
                c->ms      = atoi(COM_ParseExt(&p, qfalse));
                c->dur     = atoi(COM_ParseExt(&p, qfalse));
                Q_strncpyz(c->text, COM_ParseExt(&p, qfalse), sizeof(c->text));
                if (c->text[0] && c->dur > 0 && c->ms >= 0) {
                    s_cut.numCap++;
                }
            }
            SkipRestOfLine(&p);
        }
        FS_FreeFile(buf);
        qsort(s_cut.cap, s_cut.numCap, sizeof(tlCap_t), TL_CapCmp);
    }
}

static int TL_CapLenMs(void)
{
    float s = demo_captionLen ? demo_captionLen->value : 4.0f;
    if (s < 0.5f) {
        s = 0.5f;
    } else if (s > 60.0f) {
        s = 60.0f;
    }
    return (int)(s * 1000.0f);
}

/*
--- clip points ---
*/
static void TL_ClipMark(int which)
{
    int now = (int)DE_DisplayMs();
    if (s_cut.job) {
        return;
    }
    if (which == 1) {
        s_cut.in = now;
        if (s_cut.out >= 0 && s_cut.out <= now) {
            s_cut.out = -1;
        }
        Cbuf_ExecuteText(EXEC_NOW, "demo_markin\n"); // the Film Room's keyframe, here and now
        s_cut.frIn  = now;
        s_cut.frOut = -1;
        s_cut.sel   = 1;
        Com_Printf("Demo editor: clip in at %.1f s\n", now / 1000.0f);
    } else {
        if (s_cut.in < 0 || now <= s_cut.in) {
            Com_Printf("Demo editor: mark the clip's start first ( [ ), then its end after it\n");
            return;
        }
        s_cut.out = now;
        if (s_cut.frIn == s_cut.in) {
            Cbuf_ExecuteText(EXEC_NOW, "demo_markout\n");
            s_cut.frOut = now;
        }
        s_cut.sel = 2;
        Com_Printf("Demo editor: clip out at %.1f s (%.1f s long) - \\ saves it\n", now / 1000.0f,
                   (s_cut.out - s_cut.in) / 1000.0f);
    }
    TL_ClipSaveFile();
}

static void TL_ClipClear(void)
{
    s_cut.in = s_cut.out = -1;
    if (s_cut.sel == 1 || s_cut.sel == 2) {
        s_cut.sel = 0;
    }
    TL_ClipSaveFile();
}

static void TL_ClipAutoName(char *out, int size)
{
    const char *b = strrchr(de.baseName, '/');
    int         n;
    b = b ? b + 1 : de.baseName;
    for (n = 1; n < 1000; n++) {
        Com_sprintf(out, size, "%s_clip%d", b, n);
        if (!FS_FileExists(va("demos/%s.dm_%d", out, com_protocol->integer))) {
            return;
        }
    }
}

static void TL_ClipExport(const char *name)
{
    int fin, fout;
    CL_FR_ClipRange(&fin, &fout);
    if (fin < 0 || fout < 0) {
        Com_Printf("^1Demo editor: the clip could not be marked - not saved\n");
        return;
    }
    Cbuf_ExecuteText(EXEC_NOW, va("demo_export \"%s\"\n", name));
    if (!FS_FileExists(va("demos/%s.dm_%d", name, com_protocol->integer))) {
        return; // demo_export said why
    }
    {
        int i, n = 0;
        for (i = 0; i < s_cut.numCap; i++) {
            n += (s_cut.cap[i].ms >= s_cut.in && s_cut.cap[i].ms < s_cut.out) ? 1 : 0;
        }
        if (n > 0) {
            TL_CapWrite(va("demos/cameras/%s.cap", name), s_cut.in, s_cut.out, s_cut.in); // its captions go along
        }
    }
    Com_Printf("^~^~^ DEMOED clip saved %s in %d out %d\n", name, s_cut.in, s_cut.out);
}

static void TL_ClipSave(const char *name)
{
    int fin, fout;
    if (s_cut.job) {
        Com_Printf("Demo editor: still saving the last clip\n");
        return;
    }
    if (s_cut.in < 0 || s_cut.out <= s_cut.in) {
        Com_Printf("Demo editor: mark the clip's start ( [ ) and end ( ] ) first\n");
        return;
    }
    if (name && name[0]) {
        Q_strncpyz(s_cut.jobName, name, sizeof(s_cut.jobName));
    } else {
        TL_ClipAutoName(s_cut.jobName, sizeof(s_cut.jobName));
    }
    CL_FR_ClipRange(&fin, &fout);
    if (fin >= 0 && fout >= 0 && s_cut.frIn == s_cut.in && s_cut.frOut == s_cut.out) {
        TL_ClipExport(s_cut.jobName); // marked where it stands: no seeking
        return;
    }
    // the points moved (or the demo restarted since): go and mark them, then come back
    s_cut.job       = 1;
    s_cut.jobBack   = (int)DE_DisplayMs();
    s_cut.jobPaused = de.paused;
    de.paused       = qtrue;
    Com_Printf("Demo editor: saving the clip (marking %.1f - %.1f s)...\n", s_cut.in / 1000.0f, s_cut.out / 1000.0f);
}

static qboolean TL_CutLanded(int ms)
{
    return (de.started && !s_pend.active && clc.state == CA_ACTIVE && fabs(DE_DisplayMs() - ms) < 250.0) ? qtrue
                                                                                                   : qfalse;
}

static void TL_ClipJobFrame(void)
{
    int fin, fout;
    if (s_cut.job && CL_VideoRecording()) {
        s_cut.job = 0; // a render started: never seek under it
        Com_Printf("^1Demo editor: clip save stopped - a render started\n");
        return;
    }
    switch (s_cut.job) {
    case 1:
    case 3:
        TL_Seek(s_cut.job == 1 ? s_cut.in : s_cut.out, "clipsave");
        de.paused   = qtrue;
        s_cut.jobAt = Sys_Milliseconds();
        s_cut.job++;
        return;
    case 2:
    case 4:
        if (!TL_CutLanded(s_cut.job == 2 ? s_cut.in : s_cut.out)) {
            if (Sys_Milliseconds() - s_cut.jobAt > 20000) {
                Com_Printf("^1Demo editor: the clip's %s could not be reached - not saved\n",
                           s_cut.job == 2 ? "start" : "end");
                s_cut.job = 5;
            }
            return;
        }
        if (s_cut.job == 2) {
            Cbuf_ExecuteText(EXEC_NOW, "demo_markin\n");
            CL_FR_ClipRange(&fin, &fout);
            s_cut.frIn  = fin >= 0 ? s_cut.in : -1;
            s_cut.frOut = -1;
            s_cut.job   = fin >= 0 ? 3 : 5;
        } else {
            Cbuf_ExecuteText(EXEC_NOW, "demo_markout\n");
            CL_FR_ClipRange(&fin, &fout);
            s_cut.frOut = fout >= 0 ? s_cut.out : -1;
            TL_ClipExport(s_cut.jobName);
            s_cut.job = 5;
        }
        return;
    case 5:
        s_cut.job = 0;
        TL_Seek(s_cut.jobBack, "clipsave");
        de.paused = s_cut.jobPaused;
        return;
    }
}

// demo_renderRange 1: a render records the marked range only, and finishes the video at its end
static void TL_RangeFrame(void)
{
    int now;
    if (!CL_VideoRecording()) {
        s_cut.rangeTried = qfalse;
        s_cut.ranging    = qfalse;
        return;
    }
    if (!s_cut.rangeTried && de.started) {
        s_cut.rangeTried = qtrue;
        if (demo_renderRange && demo_renderRange->integer && s_cut.in >= 0 && s_cut.out > s_cut.in) {
            s_cut.ranging     = qtrue;
            s_reel.autoTried  = qtrue; // the range wins over a saved reel
            de.speed          = 1.0f;
            de.paused         = qfalse;
            s_cut.rangeLandAt = Sys_Milliseconds();
            Com_Printf("Demo editor: rendering the marked range only (%.1f - %.1f s)\n", s_cut.in / 1000.0f,
                       s_cut.out / 1000.0f);
            TL_Seek(s_cut.in, "range");
        }
    }
    if (!s_cut.ranging || !de.started || s_pend.active || clc.state != CA_ACTIVE) {
        return;
    }
    now = (int)DE_DisplayMs();
    if (now >= s_cut.out) {
        de.paused = qtrue;
        if (ST_HoldForCard()) {
            return; // [v1.10.59] the stats card first (ST_Frame ends the video)
        }
        s_cut.ranging = qfalse;
        Com_Printf("Demo editor: range rendered\n");
        Cbuf_AddText(Q_stristr(Cvar_VariableString("clip_f11"), "f11_go") ? "vstr clip_f11\n" : "stopvideo\n");
    } else if (now < s_cut.in - 1500 && Sys_Milliseconds() - s_cut.rangeLandAt > 3000) {
        s_cut.rangeLandAt = Sys_Milliseconds(); // the seek did not land (a level was loading): again
        TL_Seek(s_cut.in, "range");
    }
}

/*
--- captions ---
*/
static void TL_CapEdOpen(int idx)
{
    if (s_capEd.open) {
        return;
    }
    if (CL_DemoMenu_IsOpen()) {
        CL_DemoMenu_Toggle(); // "Add caption" from the F1 menu: the box comes up on a clear screen
    }
    Com_Memset(&s_capEd, 0, sizeof(s_capEd));
    s_capEd.open      = qtrue;
    s_capEd.idx       = idx;
    s_capEd.atMs      = idx >= 0 ? s_cut.cap[idx].ms : (int)DE_DisplayMs();
    s_capEd.wasPaused = de.paused;
    s_capEd.openAt    = Sys_Milliseconds();
    de.paused         = qtrue; // the picture holds while you type
    if (idx >= 0) {
        Q_strncpyz(s_capEd.buf, s_cut.cap[idx].text, sizeof(s_capEd.buf));
        s_capEd.len = s_capEd.cur = (int)strlen(s_capEd.buf);
    }
}

static void TL_CapRemove(int idx)
{
    if (idx < 0 || idx >= s_cut.numCap) {
        return;
    }
    memmove(&s_cut.cap[idx], &s_cut.cap[idx + 1], (s_cut.numCap - idx - 1) * sizeof(tlCap_t));
    s_cut.numCap--;
    if (s_cut.sel == 3) {
        s_cut.sel = 0;
    }
    TL_CapSaveFile();
}

static int TL_CapAdd(int ms, int dur, const char *text)
{
    tlCap_t *c;
    int      i;
    if (s_cut.numCap >= TL_CAP_MAX) {
        Com_Printf("Demo editor: %d captions is the most a demo can have\n", TL_CAP_MAX);
        return -1;
    }
    c      = &s_cut.cap[s_cut.numCap++];
    c->ms  = ms;
    c->dur = dur;
    Q_strncpyz(c->text, text, sizeof(c->text));
    qsort(s_cut.cap, s_cut.numCap, sizeof(tlCap_t), TL_CapCmp);
    TL_CapSaveFile();
    for (i = 0; i < s_cut.numCap; i++) {
        if (s_cut.cap[i].ms == ms && !strcmp(s_cut.cap[i].text, text)) {
            return i;
        }
    }
    return -1;
}

static void TL_CapEdClose(qboolean keep)
{
    char t[TL_CAP_TEXT];
    int  i, j;
    if (!s_capEd.open) {
        return;
    }
    s_capEd.open = qfalse;
    de.paused    = s_capEd.wasPaused;
    if (!keep) {
        if (TS_LabelPending()) {
            TS_LabelDone(NULL); // [v1.10.62] a telestrator label cancelled
        }
        return;
    }
    // trim
    for (i = 0; s_capEd.buf[i] == ' '; i++) {
    }
    Q_strncpyz(t, s_capEd.buf + i, sizeof(t));
    for (j = (int)strlen(t) - 1; j >= 0 && t[j] == ' '; j--) {
        t[j] = 0;
    }
    if (TS_LabelPending()) {
        TS_LabelDone(t); // [v1.10.62] the telestrator's label
        return;
    }
    if (s_capEd.idx >= 0 && s_capEd.idx < s_cut.numCap) {
        if (!t[0]) {
            TL_CapRemove(s_capEd.idx); // emptied: gone
            Com_Printf("Demo editor: caption removed\n");
        } else {
            Q_strncpyz(s_cut.cap[s_capEd.idx].text, t, sizeof(s_cut.cap[0].text));
            TL_CapSaveFile();
        }
    } else if (t[0]) {
        i = TL_CapAdd(s_capEd.atMs, TL_CapLenMs(), t);
        if (i >= 0) {
            s_cut.sel    = 3;
            s_cut.selCap = i;
            Com_Printf("^~^~^ DEMOED caption added %d %d \"%s\"\n", s_cut.cap[i].ms, s_cut.cap[i].dur, t);
        }
    }
}

static void TL_CapEdKey(int key)
{
    switch (key) {
    case K_ENTER:
    case K_KP_ENTER:
        TL_CapEdClose(qtrue);
        return;
    case K_ESCAPE:
        TL_CapEdClose(qfalse);
        return;
    case K_BACKSPACE:
        if (s_capEd.cur > 0) {
            memmove(s_capEd.buf + s_capEd.cur - 1, s_capEd.buf + s_capEd.cur, s_capEd.len - s_capEd.cur + 1);
            s_capEd.cur--;
            s_capEd.len--;
        }
        return;
    case K_DEL:
        if (s_capEd.cur < s_capEd.len) {
            memmove(s_capEd.buf + s_capEd.cur, s_capEd.buf + s_capEd.cur + 1, s_capEd.len - s_capEd.cur);
            s_capEd.len--;
        }
        return;
    case K_LEFTARROW:
        s_capEd.cur -= s_capEd.cur > 0 ? 1 : 0;
        return;
    case K_RIGHTARROW:
        s_capEd.cur += s_capEd.cur < s_capEd.len ? 1 : 0;
        return;
    case K_HOME:
        s_capEd.cur = 0;
        return;
    case K_END:
        s_capEd.cur = s_capEd.len;
        return;
    }
}

qboolean CL_DemoEd_CaptionChar(int ch)
{
    if (!s_capEd.open) {
        return qfalse;
    }
    if (s_capEd.eat && (ch == 'y' || ch == 'Y') && Sys_Milliseconds() - s_capEd.openAt < 500) {
        s_capEd.eat = 0;
        return qtrue;
    }
    s_capEd.eat = 0;
    if (ch < 32 || ch > 255 || ch == 127) {
        return qtrue;
    }
    if (ch == '"') {
        ch = '\''; // the .cap file quotes the text
    }
    if (s_capEd.len < TL_CAP_TEXT - 1) {
        memmove(s_capEd.buf + s_capEd.cur + 1, s_capEd.buf + s_capEd.cur, s_capEd.len - s_capEd.cur + 1);
        s_capEd.buf[s_capEd.cur++] = (char)ch;
        s_capEd.len++;
    }
    return qtrue;
}

static void TL_CutDelete(void)
{
    if (s_cut.sel == 1) {
        TL_ClipClear();
        Com_Printf("Demo editor: clip points cleared\n");
    } else if (s_cut.sel == 2) {
        s_cut.out = -1;
        s_cut.sel = 0;
        TL_ClipSaveFile();
        Com_Printf("Demo editor: clip end cleared\n");
    } else if (s_cut.sel == 3) {
        TL_CapRemove(s_cut.selCap);
        Com_Printf("Demo editor: caption removed\n");
    } else if (s_cut.sel == 4) {
        PE_DeleteSel();
    }
}

static qboolean TL_CutKey(int key, qboolean down, qboolean boxOnly)
{
    if (s_capEd.open) {
        if (!de.started) {
            TL_CapEdClose(qfalse);
            return qfalse;
        }
        if (down) {
            TL_CapEdKey(key);
        }
        return qtrue; // the box takes every key, ups too
    }
    if (boxOnly || !de.started || Key_GetCatcher() != 0) {
        return qfalse;
    }
    switch (key) {
    case '[':
    case ']':
        if (down) {
            TL_ClipMark(key == '[' ? 1 : 2);
        }
        return qtrue;
    case '\\':
        if (down) {
            TL_ClipSave(NULL);
        }
        return qtrue;
    case 'y':
    case 'Y':
        if (down) {
            TL_CapEdOpen(-1);
            s_capEd.eat = 1;
        }
        return qtrue;
    case K_DEL: // with a clip point or caption selected; else it pauses, as before
        if (!s_cut.sel) {
            return qfalse;
        }
        if (down) {
            TL_CutDelete();
        }
        return qtrue;
    case K_ENTER:
        if (s_cut.sel == 4) { // a waypoint: Enter moves it to the camera, Shift+Enter also retimes it to now
            if (down) {
                PE_MoveSel(keys[K_SHIFT].down);
            }
            return qtrue;
        }
        if (s_cut.sel != 3) {
            return qfalse;
        }
        if (down) {
            TL_CapEdOpen(s_cut.selCap);
        }
        return qtrue;
    }
    if (TH_Key(key, down) || WX_Key(key, down) || ST_Key(key, down) || FW_Key(key, down) || SB_Key(key, down)) {
        return qtrue;
    }
    return PE_Key(key, down);
}

/*
--- the timeline: hover, mouse, per frame, drawing ---
*/
static void TL_CutHover(const tlLayout_t *L)
{
    float best, tol, d;
    int   i;
    s_cut.hIn = s_cut.hOut = 0;
    s_cut.hCap             = -1;
    s_cut.hWp              = -1;
    if (!L || !tlc.hoverBar || tlc.drag || s_cut.drag) {
        return;
    }
    tol  = 7.0f * L->s;
    best = tol;
    if (tlc.y > L->ty + 3.0f * L->s) {
        // under the track: the caption tabs first (a clip bracket on the same moment is reached from above)
        for (i = 0; i < s_cut.numCap; i++) {
            if ((d = fabs(TL_MsToX(L, s_cut.cap[i].ms) - tlc.x)) <= best) {
                best       = d;
                s_cut.hCap = i;
            }
        }
        if (s_cut.hCap >= 0) {
            tlc.hoverMark = -1;
            return;
        }
    }
    // HZM coop [v1.10.59] camera waypoints: select / drag to retime (clip brackets on the same spot still win)
    for (i = 0; i < de.numWp; i++) {
        if ((d = fabs(TL_MsToX(L, de.wp[i].time) - tlc.x)) < best) {
            best      = d;
            s_cut.hWp = i;
        }
    }
    if (s_cut.in >= 0 && (d = fabs(TL_MsToX(L, s_cut.in) - tlc.x)) <= best) {
        best      = d;
        s_cut.hIn = 1;
        s_cut.hWp = -1;
    }
    if (s_cut.out >= 0 && (d = fabs(TL_MsToX(L, s_cut.out) - tlc.x)) <= best) {
        best       = d;
        s_cut.hIn  = 0;
        s_cut.hOut = 1;
        s_cut.hWp  = -1;
    }
    if (s_cut.hIn || s_cut.hOut || s_cut.hCap >= 0 || s_cut.hWp >= 0) {
        tlc.hoverMark = -1;
    }
}

static qboolean TL_CutHoverLabel(int *ms, char *label, int size)
{
    if (s_cut.drag) {
        *ms = s_cut.drag == 1 ? s_cut.in : s_cut.out;
        Q_strncpyz(label, s_cut.drag == 1 ? "Clip in (drag)" : "Clip out (drag)", size);
    } else if (s_cut.hIn || s_cut.hOut) {
        *ms = s_cut.hIn ? s_cut.in : s_cut.out;
        Com_sprintf(label, size, "Clip %s  -  %.1f s long%s", s_cut.hIn ? "in" : "out",
                    s_cut.out > s_cut.in ? (s_cut.out - s_cut.in) / 1000.0f : 0.0f, "   drag to move, Del clears");
    } else if (s_cut.drag == 3 && s_cut.selWp < de.numWp) {
        *ms = de.wp[s_cut.selWp].time;
        Com_sprintf(label, size, "Waypoint %d (drag to retime)", s_cut.selWp + 1);
    } else if (s_cut.hWp >= 0) {
        *ms = de.wp[s_cut.hWp].time;
        Com_sprintf(label, size, "Waypoint %d  %s", s_cut.hWp + 1,
                    s_cut.sel == 4 && s_cut.selWp == s_cut.hWp ? "drag to retime, Enter moves it here, Del deletes"
                                                               : "click to select, drag to retime");
    } else if (s_cut.hCap >= 0) {
        *ms = s_cut.cap[s_cut.hCap].ms;
        Com_sprintf(label, size, "\"%s\"  %s", s_cut.cap[s_cut.hCap].text,
                    s_cut.sel == 3 && s_cut.selCap == s_cut.hCap ? "click to edit, Del removes" : "click to select");
    } else {
        return qfalse;
    }
    return qtrue;
}

static qboolean TL_CutMouseDown(void)
{
    if (s_cut.job) {
        return qtrue;
    }
    if (s_cut.hIn || s_cut.hOut) {
        int ms              = s_cut.hIn ? s_cut.in : s_cut.out;
        s_cut.sel           = s_cut.hIn ? 1 : 2;
        s_cut.drag          = s_cut.sel;
        s_cut.dragWasPaused = de.paused;
        s_cut.dragMoved     = qfalse;
        s_cut.pressX        = tlc.x;
        de.paused           = qtrue;
        TL_Seek(ms, "marker"); // the frame at the point
        return qtrue;
    }
    if (s_cut.hWp >= 0) {
        PE_SelectWp(s_cut.hWp, qfalse);
        if (de.pathRealtime) {
            DE_Toast("TIMED PATH: its steps are even, no moments to drag (F1 > Path turns it off)");
        } else {
            s_cut.drag          = 3;
            s_cut.dragWasPaused = de.paused;
            s_cut.dragMoved     = qfalse;
            s_cut.pressX        = tlc.x;
            s_cut.dragWpMs      = de.wp[s_cut.selWp].time;
            de.paused           = qtrue;
        }
        TL_Seek(de.wp[s_cut.selWp].time, "marker");
        return qtrue;
    }
    if (s_cut.hCap >= 0) {
        if (s_cut.sel == 3 && s_cut.selCap == s_cut.hCap) {
            TL_CapEdOpen(s_cut.hCap); // second click: edit
        } else {
            s_cut.sel    = 3;
            s_cut.selCap = s_cut.hCap;
            TL_Seek(s_cut.cap[s_cut.hCap].ms, "marker");
        }
        return qtrue;
    }
    if (tlc.hoverBar) {
        s_cut.sel = 0; // a click anywhere else on the bar lets go of the selection
    }
    return qfalse;
}

static qboolean TL_CutMouseUp(void)
{
    if (!s_cut.drag) {
        return qfalse;
    }
    if (s_cut.drag == 3) {
        s_cut.drag = 0;
        de.paused  = s_cut.dragWasPaused;
        if (s_cut.dragMoved && s_cut.selWp < de.numWp) {
            DE_SaveCam();
            DE_Toast("WAYPOINT %d moved   U or Ctrl+Z undoes", s_cut.selWp + 1);
            Com_Printf("^~^~^ DEMOED waypoint %d retimed %d -> %d\n", s_cut.selWp + 1, s_cut.dragWpMs,
                       de.wp[s_cut.selWp].time);
        }
        return qtrue;
    }
    s_cut.drag = 0;
    de.paused  = s_cut.dragWasPaused;
    if (s_cut.dragMoved) {
        TL_ClipSaveFile();
        Com_Printf("^~^~^ DEMOED clip points %d %d\n", s_cut.in, s_cut.out);
    }
    return qtrue;
}

static void TL_CutDragFrame(void)
{
    tlLayout_t L;
    int        ms, lo, hi;
    if (!s_cut.drag) {
        return;
    }
    if (!TL_Visible() || !de.started) {
        TL_CutMouseUp();
        return;
    }
    TL_Layout(&L);
    if (!s_cut.dragMoved && fabs(tlc.x - s_cut.pressX) < 1.0f) {
        return;
    }
    s_cut.dragMoved = qtrue;
    ms              = TL_XToMs(&L, tlc.x);
    if (s_cut.drag == 3) {
        // a waypoint keeps its place in the order: it stops 50 ms short of its neighbours
        int k = s_cut.selWp;
        if (k >= de.numWp) {
            TL_CutMouseUp();
            return;
        }
        if (k > 0 && ms < de.wp[k - 1].time + 50) {
            ms = de.wp[k - 1].time + 50;
        }
        if (k < de.numWp - 1 && ms > de.wp[k + 1].time - 50) {
            ms = de.wp[k + 1].time - 50;
        }
        if (k > 0 && ms < de.wp[k - 1].time + DE_WP_GAP) {
            return; // no room between the two
        }
        de.wp[k].time = ms < 0 ? 0 : ms;
    } else if (s_cut.drag == 1) {
        if (s_cut.out >= 0 && ms > s_cut.out - 200) {
            ms = s_cut.out - 200;
        }
        s_cut.in = ms < 0 ? 0 : ms;
    } else {
        if (ms < s_cut.in + 200) {
            ms = s_cut.in + 200;
        }
        s_cut.out = ms;
    }
    // show the frame there, inside the loaded level (no level loads while the button is down)
    lo = de.segBase;
    hi = TL_SegEndMs(de.segIndex) - 2 * DE_SegStartGap();
    if (ms >= lo && ms <= hi && ms != tlc.lastSeekMs && Sys_Milliseconds() >= tlc.nextSeekAt) {
        TL_Seek(ms, "clipdrag");
    }
}

static void TL_CutFrame(void)
{
    if (tl.file[0] && de.baseName[0] && Q_stricmp(s_cut.file, tl.file)) {
        Q_strncpyz(s_cut.file, tl.file, sizeof(s_cut.file)); // another demo: its own points and captions
        TL_CutLoad();
        s_cut.sel   = 0;
        s_cut.drag  = 0;
        s_cut.job   = 0;
        s_cut.frIn  = s_cut.frOut = -1;
    }
    if (s_capEd.open && !de.started) {
        TL_CapEdClose(qfalse);
    }
    if (s_cut.sel == 3 && s_cut.selCap >= s_cut.numCap) {
        s_cut.sel = 0;
    }
    if (s_cut.sel == 4 && s_cut.selWp >= de.numWp) {
        s_cut.sel = 0;
    }
    TL_CutDragFrame();
    PE_UndoFrame();
    TH_Frame(); // [v1.10.59] the hover preview's cache
    WX_Frame(); // [v1.10.59] the weather / time override, loaded per demo
    SB_Frame(); // [v1.10.62] the speed curve and bullet-time marks, loaded per demo
    TS_Frame(); // [v1.10.62] the telestrator's drawings, loaded per demo
    AR_Frame(); // [v1.10.62] the auto highlight reel being cut
    ST_Frame(); // [v1.10.59] a render held on its last frame for the stats card
    TL_ClipJobFrame();
    TL_RangeFrame();
    {
        char a[32], b[32];
        if (s_cut.in >= 0) {
            DE_FmtTime(s_cut.in / 1000.0f, a, sizeof(a));
        } else {
            Q_strncpyz(a, "-", sizeof(a));
        }
        Cvar_Set("demo_clipIn", a);
        if (s_cut.out >= 0) {
            DE_FmtTime(s_cut.out / 1000.0f, b, sizeof(b));
        } else {
            Q_strncpyz(b, "-", sizeof(b));
        }
        Cvar_Set("demo_clipOut", b);
        Cvar_Set("demo_clipRange",
                 s_cut.job ? "saving..." : (s_cut.out > s_cut.in && s_cut.in >= 0 ? va("%.1f s", (s_cut.out - s_cut.in) / 1000.0f) : "-"));
    }
}

static void TL_CutDrawTrack(const tlLayout_t *L)
{
    vec4_t shade = {0.45f, 1.0f, 0.62f, 0.20f}, clipC = {0.45f, 1.0f, 0.62f, 1.0f}, selC = {1, 1, 1, 1};
    vec4_t black = {0, 0, 0, 0.9f}, capC = {0.92f, 0.80f, 1.0f, 1.0f}, capBand = {0.92f, 0.80f, 1.0f, 0.35f};
    float  s = L->s, x, xb;
    int    i, k;

    if (s_cut.in >= 0 && s_cut.out > s_cut.in) {
        x  = TL_MsToX(L, s_cut.in);
        xb = TL_MsToX(L, s_cut.out);
        TL_Box(x, L->ty - 9.0f * s, xb - x, 18.0f * s, shade);
    }
    // the brackets: [ at the in point, ] at the out point
    for (k = 1; k <= 2; k++) {
        int    ms  = k == 1 ? s_cut.in : s_cut.out;
        float  big = ((k == 1 && s_cut.hIn) || (k == 2 && s_cut.hOut) || s_cut.drag == k) ? 1.3f : 1.0f;
        float  dir = k == 1 ? 1.0f : -1.0f, hh = 13.0f * s * big;
        float *c   = s_cut.sel == k ? selC : clipC;
        if (ms < 0) {
            continue;
        }
        x = TL_MsToX(L, ms);
        TL_Box(x - 2.0f * s, L->ty - hh - 1.0f * s, 4.0f * s, 2.0f * hh + 2.0f * s, black);
        TL_Box(x - 1.0f * s, L->ty - hh, 2.0f * s, 2.0f * hh, c);
        TL_Box(dir > 0 ? x : x - 6.0f * s * big, L->ty - hh, 6.0f * s * big, 2.0f * s, c);
        TL_Box(dir > 0 ? x : x - 6.0f * s * big, L->ty + hh - 2.0f * s, 6.0f * s * big, 2.0f * s, c);
    }
    // captions: a tab under the track and a band for how long it shows
    for (i = 0; i < s_cut.numCap; i++) {
        const tlCap_t *cp  = &s_cut.cap[i];
        float          big = (i == s_cut.hCap) ? 1.4f : 1.0f;
        qboolean       sel = (s_cut.sel == 3 && s_cut.selCap == i) ? qtrue : qfalse;
        x                  = TL_MsToX(L, cp->ms);
        xb                 = TL_MsToX(L, cp->ms + cp->dur);
        TL_Box(x, L->ty + 9.5f * s, xb - x < 2.0f ? 2.0f : xb - x, 2.0f * s, capBand);
        TL_Box(x - 4.0f * s * big, L->ty + 5.0f * s, 8.0f * s * big, 7.0f * s * big, black);
        TL_Box(x - 3.0f * s * big, L->ty + 6.0f * s, 6.0f * s * big, 5.0f * s * big, sel ? selC : capC);
    }
    // HZM coop [v1.10.59] the selected / hovered camera waypoint: a white diamond with its number
    for (k = 0; k < de.numWp; k++) {
        qboolean sel = (s_cut.sel == 4 && s_cut.selWp == k) ? qtrue : qfalse;
        float    big;
        vec4_t   wpSel = {1, 1, 1, 1}, wpHov = {0.55f, 0.85f, 1.0f, 1.0f};
        if (!sel && k != s_cut.hWp) {
            continue;
        }
        big = sel ? 1.5f : 1.3f;
        x   = TL_MsToX(L, de.wp[k].time);
        TL_Box(x - 5.0f * s * big, L->ty - 5.0f * s * big, 10.0f * s * big, 10.0f * s * big, black);
        TL_Box(x - 4.0f * s * big, L->ty - 4.0f * s * big, 8.0f * s * big, 8.0f * s * big, sel ? wpSel : wpHov);
        TL_Text(va("%d", k + 1), x - 3.0f * s, L->ty - 22.0f * s, s * 0.7f, sel ? wpSel : wpHov);
    }
    if (s_cut.job) {
        TL_Text("SAVING CLIP...", L->px + L->pw - 120.0f * s, L->py - 16.0f * s, s * 0.7f, clipC);
    }
    re.SetColor(NULL);
}

// one caption, lower centre: slot 0 lowest; cursor >= 0 draws the text box's caret there
static void TL_CapDrawOne(const char *text, float alpha, int slot, int cursor, qboolean box)
{
    fontheader_t *font = TL_Font();
    float         H = (float)cls.glconfig.vidHeight, W = (float)cls.glconfig.vidWidth, ox, oy;
    float         k, sc, tw, th, bw, bh, bx, by;
    if (CL_DemoRender_TileOrigin(&ox, &oy, &W, &H)) {
        s_2dOx = ox; // [v1.10.59] laid out on the whole stitched frame, drawn into this tile
        s_2dOy = oy;
    }
    k  = H / 720.0f;
    sc = 1.9f * k;
    vec4_t        bg = {0.02f, 0.02f, 0.03f, 0.62f * alpha}, fg = {1.0f, 0.97f, 0.90f, alpha};
    vec4_t        edge = {1.0f, 0.86f, 0.52f, 0.9f * alpha}, caret = {1.0f, 0.86f, 0.52f, alpha};
    if (!font) {
        return;
    }
    tw = (float)CL_FontStringWidth(font, text, -1) * sc;
    th = 17.0f * sc;
    bw = tw + 36.0f * k;
    if (box && bw < 420.0f * k) {
        bw = 420.0f * k;
    }
    bh = th + 16.0f * k;
    bx = (W - bw) * 0.5f;
    by = H * 0.72f - slot * (bh + 6.0f * k);
    TL_Box(bx, by, bw, bh, bg);
    if (box) {
        TL_Box(bx, by + bh - 2.0f * k, bw, 2.0f * k, edge);
    }
    TL_Text(text, (W - tw) * 0.5f, by + 7.0f * k, sc, fg);
    if (cursor >= 0 && ((Sys_Milliseconds() / 450) & 1) == 0) {
        float cx = (W - tw) * 0.5f + (float)CL_FontStringWidth(font, text, cursor) * sc;
        TL_Box(cx, by + 7.0f * k, 2.0f * k, th, caret);
    }
    re.SetColor(NULL);
    s_2dOx = s_2dOy = 0;
}

/*
HZM coop [v1.10.62] title cards: a caption whose text starts with '#' fills the screen as a newsreel title card -
"#TITLE|a line under it". Shift+9 starts one (the caption box, with the '#'). Our own masthead (never a real
newsreel company's): FRONT LINE PICTORIAL. The card flickers like projected film, on demo time (renders repeat).
*/
static void TL_CardDraw(const char *text, float alpha, int now)
{
    fontheader_t *font = TL_Font();
    float         H = (float)cls.glconfig.vidHeight, W = (float)cls.glconfig.vidWidth, ox, oy, k, fr, fl, y, tw;
    char          title[TL_CAP_TEXT], sub[TL_CAP_TEXT], *bar;
    int           i;
    qboolean      sepia = (r_ppFilterCv && (r_ppFilterCv->integer == 2 || r_ppFilterCv->integer == 12)) ? qtrue : qfalse;
    vec4_t        bg, ink, rule;
    if (!font) {
        return;
    }
    if (CL_DemoRender_TileOrigin(&ox, &oy, &W, &H)) {
        s_2dOx = ox;
        s_2dOy = oy;
    }
    k  = H / 720.0f;
    fr = (float)floor(now / 41.666);                          // a 24 fps film frame
    fl = 1.0f + 0.06f * (float)(sin(fr * 12.9898) * 43758.5453 - floor(sin(fr * 12.9898) * 43758.5453) - 0.5);
    if (sepia) {
        VectorSet4(bg, 0.16f * fl, 0.12f * fl, 0.08f * fl, alpha);
        VectorSet4(ink, 0.96f, 0.88f, 0.72f, alpha);
    } else {
        VectorSet4(bg, 0.07f * fl, 0.07f * fl, 0.07f * fl, alpha);
        VectorSet4(ink, 0.95f, 0.95f, 0.93f, alpha);
    }
    VectorSet4(rule, ink[0], ink[1], ink[2], alpha * 0.85f);
    Q_strncpyz(title, text, sizeof(title));
    sub[0] = 0;
    bar    = strchr(title, '|');
    if (bar) {
        *bar = 0;
        Q_strncpyz(sub, bar + 1, sizeof(sub));
    }
    Q_strupr(title);
    TL_Box(0, 0, W, H, bg);
    // a double frame
    TL_Box(W * 0.06f, H * 0.08f, W * 0.88f, 3.0f * k, rule);
    TL_Box(W * 0.06f, H * 0.92f - 3.0f * k, W * 0.88f, 3.0f * k, rule);
    TL_Box(W * 0.06f, H * 0.08f, 3.0f * k, H * 0.84f, rule);
    TL_Box(W * 0.94f - 3.0f * k, H * 0.08f, 3.0f * k, H * 0.84f, rule);
    TL_Box(W * 0.075f, H * 0.105f, W * 0.85f, 1.0f * k, rule);
    TL_Box(W * 0.075f, H * 0.895f, W * 0.85f, 1.0f * k, rule);
    // the masthead
    {
        const char *m = "*   FRONT LINE PICTORIAL   *";
        tw            = TL_TextW(m, 1.1f * k);
        TL_Text(m, (W - tw) * 0.5f, H * 0.22f, 1.1f * k, ink);
        TL_Box(W * 0.5f - 160.0f * k, H * 0.22f + 26.0f * k, 320.0f * k, 1.5f * k, rule);
    }
    // the title, and the line under it
    y  = H * 0.42f;
    tw = TL_TextW(title, 3.0f * k);
    if (tw > W * 0.80f) {
        float sc = 3.0f * k * (W * 0.80f) / tw;
        tw       = TL_TextW(title, sc);
        TL_Text(title, (W - tw) * 0.5f, y, sc, ink);
    } else {
        TL_Text(title, (W - tw) * 0.5f, y, 3.0f * k, ink);
    }
    if (sub[0]) {
        tw = TL_TextW(sub, 1.5f * k);
        TL_Text(sub, (W - tw) * 0.5f, H * 0.62f, 1.5f * k, ink);
    }
    // projected film: a scratch or two on some frames
    for (i = 0; i < 2; i++) {
        double h = sin((fr + i * 7.0) * 78.233) * 43758.5453;
        h -= floor(h);
        if (h > 0.6) {
            vec4_t sc = {ink[0], ink[1], ink[2], alpha * 0.35f};
            TL_Box((float)(W * ((h - 0.6) / 0.4)), 0, 1.5f * k, H, sc);
        }
    }
    re.SetColor(NULL);
    s_2dOx = s_2dOy = 0;
}

// HZM coop [v1.10.57] the captions (in every render too) and the caption text box (cl_uiview3d Draw2D)
void CL_DemoEd_DrawCaptions(void)
{
    int i, slot = 0, now;
    if (!CL_DemoEd_Enabled() || clc.state != CA_ACTIVE || !de.started || CL_DemoPhoto_Active()) {
        return;
    }
    now = (int)DE_DisplayMs();
    CL_FR_SplitDraw(); // [v1.10.62] the split screen's names and seams
    TS_Draw(); // [v1.10.62] the telestrator's drawings (renders too), under the captions
    if (s_capEd.open) {
        vec4_t      dim = {0.86f, 0.84f, 0.79f, 0.95f};
        char        hint[160], t[32];
        float       k = cls.glconfig.vidHeight / 720.0f;
        const char *w;
        TL_CapDrawOne(s_capEd.buf, 1.0f, 0, s_capEd.cur, qtrue);
        DE_FmtTime(s_capEd.atMs / 1000.0f, t, sizeof(t));
        Com_sprintf(hint, sizeof(hint), "%s  at %s, %.1f s   -   Enter keeps it   Esc cancels%s",
                    s_capEd.idx >= 0 ? "EDIT CAPTION" : "NEW CAPTION", t,
                    (s_capEd.idx >= 0 ? s_cut.cap[s_capEd.idx].dur : TL_CapLenMs()) / 1000.0f,
                    s_capEd.idx >= 0 ? "   (empty removes it)" : "");
        w = hint;
        TL_Text(w, (cls.glconfig.vidWidth - TL_TextW(w, 0.8f * k)) * 0.5f,
                cls.glconfig.vidHeight * 0.72f + 52.0f * k, 0.8f * k, dim);
        slot = 1;
    }
    for (i = 0; i < s_cut.numCap; i++) {
        const tlCap_t *c = &s_cut.cap[i];
        float          a;
        if (s_capEd.open && i == s_capEd.idx) {
            continue;
        }
        if (now < c->ms || now >= c->ms + c->dur) {
            continue;
        }
        a = 1.0f;
        if (now - c->ms < 250) {
            a = (now - c->ms) / 250.0f;
        } else if (c->ms + c->dur - now < 250) {
            a = (c->ms + c->dur - now) / 250.0f;
        }
        if (c->text[0] == '#') {
            TL_CardDraw(c->text + 1, a, now); // [v1.10.62] a title card
            continue;
        }
        TL_CapDrawOne(c->text, a, slot++, -1, qfalse);
    }
}

/*
--- commands ---
*/
// demo_clip in | out | save [name] | clear
static void TL_Clip_f(void)
{
    const char *a = Cmd_Argv(1);
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "in")) {
        TL_ClipMark(1);
    } else if (!Q_stricmp(a, "out")) {
        TL_ClipMark(2);
    } else if (!Q_stricmp(a, "save")) {
        TL_ClipSave(Cmd_Argc() > 2 ? Cmd_Argv(2) : NULL);
    } else if (!Q_stricmp(a, "clear")) {
        TL_ClipClear();
    } else if (!Q_stricmp(a, "set") && Cmd_Argc() > 3) { // test aid: demo_clip set <in s> <out s>, as a drag
        s_cut.in  = (int)(atof(Cmd_Argv(2)) * 1000.0f);
        s_cut.out = (int)(atof(Cmd_Argv(3)) * 1000.0f);
        if (s_cut.out <= s_cut.in) {
            s_cut.out = -1;
        }
        TL_ClipSaveFile();
    } else {
        Com_Printf("demo_clip in | out | save [name] | clear   (keys [ ] \\)  now: %d - %d ms\n", s_cut.in, s_cut.out);
    }
}

// demo_caption new | add <sec> <text> | edit | del | len <sec> | clear | list
static void TL_Caption_f(void)
{
    const char *a = Cmd_Argv(1);
    int         i;
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "new") || !a[0]) {
        TL_CapEdOpen(-1);
    } else if (!Q_stricmp(a, "card")) { // [v1.10.62] a title card: the caption box with the '#'
        TL_CapEdOpen(-1);
        if (s_capEd.open && !s_capEd.len) {
            Q_strncpyz(s_capEd.buf, "#", sizeof(s_capEd.buf));
            s_capEd.len = s_capEd.cur = 1;
        }
    } else if (!Q_stricmp(a, "add") && Cmd_Argc() > 3) {
        TL_CapAdd((int)(atof(Cmd_Argv(2)) * 1000.0f), TL_CapLenMs(), Cmd_ArgsFrom(3));
    } else if (!Q_stricmp(a, "edit")) {
        if (s_cut.sel == 3) {
            TL_CapEdOpen(s_cut.selCap);
        }
    } else if (!Q_stricmp(a, "del")) {
        if (s_cut.sel == 3) {
            TL_CapRemove(s_cut.selCap);
        }
    } else if (!Q_stricmp(a, "len")) {
        if (Cmd_Argc() > 2) {
            Cvar_Set("demo_captionLen", Cmd_Argv(2));
            if (s_cut.sel == 3 && s_cut.selCap < s_cut.numCap) {
                s_cut.cap[s_cut.selCap].dur = TL_CapLenMs(); // the selected caption takes it too
                TL_CapSaveFile();
            }
        }
        Com_Printf("demo_captionLen %s s\n", demo_captionLen->string);
    } else if (!Q_stricmp(a, "clear")) {
        s_cut.numCap = 0;
        if (s_cut.sel == 3) {
            s_cut.sel = 0;
        }
        TL_CapSaveFile();
    } else {
        for (i = 0; i < s_cut.numCap; i++) {
            Com_Printf("%2d  %7.2f s  %4.1f s  \"%s\"\n", i + 1, s_cut.cap[i].ms / 1000.0f, s_cut.cap[i].dur / 1000.0f,
                       s_cut.cap[i].text);
        }
        Com_Printf("demo_caption new | add <sec> <text> | edit | del | len <sec> | clear | list   (key Y)\n");
    }
}

/*
===========================================================================
HZM coop [v1.10.59] camera path editing

V shows the path in the free camera: the curve the camera will fly, with a numbered marker at each waypoint
(the selected one white). On the timeline each waypoint is a marker you can click to select and drag to
retime (it stays between its neighbours). N / Shift+N select the next / previous waypoint and put the camera
on it. With one selected: Enter moves it to where the camera is now (and its zoom / tilt), Shift+Enter also
retimes it to the current moment, Del deletes it.

U (or Ctrl+Z) undoes and Shift+U (or Ctrl+Y) redoes any edit to the path, the clip points or the captions (from the keys, the menu,
the timeline or the console): the editor keeps the state from before every change, per demo, 48 steps deep.
===========================================================================
*/
#define PE_UNDO_MAX 48
#define PE_SAMPLES  20 // per path segment

typedef struct {
    deWaypoint_t wp[DE_MAX_WP];
    int          numWp;
    int          timed;
    int          lockMode, lockSlot;
    vec3_t       lockPoint;
    int          in, out;
    tlCap_t      cap[TL_CAP_MAX];
    int          numCap;
} peState_t;

static peState_t s_peBase; // the state as of the last frame with no edit under way
static peState_t s_peUndo[PE_UNDO_MAX], s_peRedo[PE_UNDO_MAX];
static int       s_peNumUndo, s_peNumRedo;
static char      s_peKey[MAX_OSPATH * 2]; // the demo the history belongs to
static cvar_t   *demo_pathShow;

// the main view of the last frame (CL_HzmRenderScene): the path is drawn with the camera that drew the picture
static struct {
    qboolean valid;
    int      frame;
    float    x, y, w, h, tx, ty;
    vec3_t   org, axis[3];
} s_peView;

void CL_DemoEd_NoteScene(const refdef_t *fd)
{
    if (!fd || (fd->rdflags & RDF_NOWORLDMODEL) || fd->width < cls.glconfig.vidWidth * 0.75f) {
        return; // the menus' 3D models, the corner view
    }
    s_peView.valid = qtrue;
    s_peView.frame = cls.framecount;
    s_peView.x     = (float)fd->x;
    s_peView.y     = (float)fd->y;
    s_peView.w     = (float)fd->width;
    s_peView.h     = (float)fd->height;
    s_peView.tx    = tan(DEG2RAD(fd->fov_x * 0.5f));
    s_peView.ty    = tan(DEG2RAD(fd->fov_y * 0.5f));
    VectorCopy(fd->vieworg, s_peView.org);
    AxisCopy(fd->viewaxis, s_peView.axis);
}

static qboolean PE_Project(const vec3_t p, float *sx, float *sy)
{
    vec3_t d;
    float  f, l, u;
    VectorSubtract(p, s_peView.org, d);
    f = DotProduct(d, s_peView.axis[0]);
    if (f < 4.0f) {
        return qfalse;
    }
    l   = DotProduct(d, s_peView.axis[1]);
    u   = DotProduct(d, s_peView.axis[2]);
    *sx = s_peView.x + s_peView.w * 0.5f * (1.0f - l / (f * s_peView.tx));
    *sy = s_peView.y + s_peView.h * 0.5f * (1.0f - u / (f * s_peView.ty));
    return (*sx > -2000 && *sx < 6000 && *sy > -2000 && *sy < 6000) ? qtrue : qfalse;
}

static void PE_Capture(peState_t *st)
{
    Com_Memset(st, 0, sizeof(*st));
    memcpy(st->wp, de.wp, de.numWp * sizeof(de.wp[0]));
    st->numWp    = de.numWp;
    st->timed    = de.pathRealtime;
    st->lockMode = de.lockMode;
    st->lockSlot = de.lockSlot;
    VectorCopy(de.lockPoint, st->lockPoint);
    st->in  = s_cut.in;
    st->out = s_cut.out;
    memcpy(st->cap, s_cut.cap, s_cut.numCap * sizeof(s_cut.cap[0]));
    st->numCap = s_cut.numCap;
}

static void PE_Apply(const peState_t *st)
{
    qboolean camChanged = (st->numWp != de.numWp || memcmp(st->wp, de.wp, st->numWp * sizeof(de.wp[0]))
                           || st->lockMode != de.lockMode || st->timed != de.pathRealtime)
                            ? qtrue
                            : qfalse;
    qboolean cutChanged = (st->in != s_cut.in || st->out != s_cut.out) ? qtrue : qfalse;
    qboolean capChanged = (st->numCap != s_cut.numCap || memcmp(st->cap, s_cut.cap, st->numCap * sizeof(s_cut.cap[0])))
                            ? qtrue
                            : qfalse;
    memcpy(de.wp, st->wp, sizeof(de.wp));
    de.numWp    = st->numWp;
    de.lockMode = st->lockMode;
    de.pathRealtime = st->timed ? qtrue : qfalse;
    de.lockSlot = st->lockSlot;
    VectorCopy(st->lockPoint, de.lockPoint);
    s_cut.in  = st->in;
    s_cut.out = st->out;
    memcpy(s_cut.cap, st->cap, sizeof(s_cut.cap));
    s_cut.numCap = st->numCap;
    if (s_cut.sel != 4 || s_cut.selWp >= de.numWp) {
        s_cut.sel = 0;
    }
    if (de.pathPlaying && de.numWp < 2) {
        DE_PathStop();
    }
    if (camChanged) {
        DE_SaveCam();
    }
    if (cutChanged) {
        TL_ClipSaveFile();
    }
    if (capChanged) {
        TL_CapSaveFile();
    }
}

static void PE_Push(peState_t *stack, int *n, const peState_t *st)
{
    if (*n >= PE_UNDO_MAX) {
        memmove(&stack[0], &stack[1], (PE_UNDO_MAX - 1) * sizeof(stack[0]));
        *n = PE_UNDO_MAX - 1;
    }
    stack[(*n)++] = *st;
}

// the .cam file was read again (a level of the demo loaded, or the demo was restarted for a seek). It holds rounded numbers: taken
// as they are, the first look at them made an undo step that changed nothing, and dropped the redo steps
static void PE_CamLoaded(void)
{
    int i, k, n = (int)strlen(de.baseName);

    if (Q_strncmp(s_peKey, de.baseName, n) || s_peKey[n] != '|' || s_peBase.numWp != de.numWp || s_peBase.timed != (int)de.pathRealtime
        || s_peBase.lockMode != de.lockMode) {
        return;
    }
    for (i = 0; i < de.numWp; i++) {
        const deWaypoint_t *a = &s_peBase.wp[i], *b = &de.wp[i];
        for (k = 0; k < 3; k++) {
            if (fabs(a->org[k] - b->org[k]) > 0.02f || fabs(a->ang[k] - b->ang[k]) > 0.002f) {
                return;
            }
        }
        if (a->time != b->time || fabs(a->fov - b->fov) > 0.02f || fabs(a->speed - b->speed) > 0.001f) {
            return;
        }
    }
    memcpy(de.wp, s_peBase.wp, sizeof(de.wp));
    de.lockSlot = s_peBase.lockSlot;
    VectorCopy(s_peBase.lockPoint, de.lockPoint);
}

static void PE_PublishUndo(void)
{
    DE_Mirror("demo_undoNow", va("%d / %d", s_peNumUndo, s_peNumRedo));
}

// per frame: any change since the last frame (from anywhere) becomes one undo step. A drag, an open caption
// box or a level load in progress is one edit still under way: it is taken once it is finished.
static void PE_UndoFrame(void)
{
    static peState_t cur;
    char             key[sizeof(s_peKey)];

    if (!de.started || s_pend.active || s_reloadQueued || !de.baseName[0] || !s_cut.file[0]) {
        return;
    }
    Com_sprintf(key, sizeof(key), "%s|%s", de.baseName, s_cut.file);
    if (strcmp(key, s_peKey)) {
        Q_strncpyz(s_peKey, key, sizeof(s_peKey)); // another demo: its own history
        s_peNumUndo = s_peNumRedo = 0;
        PE_Capture(&s_peBase);
        PE_PublishUndo();
        return;
    }
    if (s_cut.drag || s_capEd.open) {
        return;
    }
    PE_Capture(&cur);
    if (memcmp(&cur, &s_peBase, sizeof(cur))) {
        PE_Push(s_peUndo, &s_peNumUndo, &s_peBase);
        s_peNumRedo = 0;
        s_peBase    = cur;
        PE_PublishUndo();
    }
}

static void PE_Undo(qboolean redo)
{
    peState_t *from = redo ? s_peRedo : s_peUndo, *to = redo ? s_peUndo : s_peRedo;
    int       *nf = redo ? &s_peNumRedo : &s_peNumUndo, *nt = redo ? &s_peNumUndo : &s_peNumRedo;

    if (DE_Loading()) {
        return; // the edit before the jump is not on the stack yet, and the waypoints are read again when it lands
    }
    PE_UndoFrame(); // anything not yet taken goes on the stack first
    if (s_cut.drag || s_capEd.open) {
        return;
    }
    if (*nf <= 0) {
        DE_Toast(redo ? "Nothing to redo" : "Nothing to undo");
        Com_Printf("Demo editor: nothing to %s\n", redo ? "redo" : "undo");
        return;
    }
    PE_Push(to, nt, &s_peBase);
    s_peBase = from[--(*nf)];
    PE_Apply(&s_peBase);
    PE_PublishUndo();
    DE_Toast("%s   %d more", redo ? "REDO" : "UNDO", *nf);
    Com_Printf("^~^~^ DEMOED %s -> %d waypoint(s), clip %d %d, %d caption(s)\n", redo ? "redo" : "undo", de.numWp,
               s_cut.in, s_cut.out, s_cut.numCap);
}

static void PE_PublishSel(void)
{
    DE_Mirror("demo_wpSelNow", s_cut.sel == 4 && s_cut.selWp < de.numWp
                                   ? va("%d of %d", s_cut.selWp + 1, de.numWp)
                                   : (de.numWp ? va("- of %d", de.numWp) : "-"));
}

// select waypoint n (0-based); jump: put the camera on it (its moment, place, zoom and tilt)
static void PE_SelectWp(int n, qboolean jump)
{
    if (n < 0 || n >= de.numWp) {
        s_cut.sel = 0;
        return;
    }
    s_cut.sel   = 4;
    s_cut.selWp = n;
    if (jump) {
        if (de.pathPlaying) {
            DE_PathStop();
        }
        DE_TacticalOff();
        DE_SeekDisplay(de.wp[n].time);
        VectorCopy(de.wp[n].org, de.camOrg);
        VectorCopy(de.wp[n].ang, de.camAng);
        if (de.wp[n].fov > 0) {
            DE_SetFov(de.wp[n].fov);
        }
        de.freecam = qtrue;
        de.paused  = qtrue;
    }
    DE_Toast("WAYPOINT %d of %d   Enter moves it here, Del deletes", n + 1, de.numWp);
    Com_Printf("^~^~^ DEMOED waypoint select %d\n", n + 1);
}

// reinsert waypoint k in time order; returns its new index
static int PE_Resort(int k)
{
    deWaypoint_t w = de.wp[k];
    int          i;
    for (i = k; i < de.numWp - 1; i++) {
        de.wp[i] = de.wp[i + 1];
    }
    de.numWp--;
    for (i = de.numWp; i > 0 && de.wp[i - 1].time > w.time; i--) {
        de.wp[i] = de.wp[i - 1];
    }
    de.wp[i] = w;
    de.numWp++;
    return i;
}

static void PE_MoveSel(qboolean retime)
{
    int k = s_cut.selWp, by = 0;
    if (s_cut.sel != 4 || k >= de.numWp) {
        DE_Toast("Select a waypoint first (N, or click it on the timeline)");
        return;
    }
    if (!de.freecam) {
        DE_Toast("Free camera first (KP0): the waypoint moves to the camera");
        return;
    }
    if (DE_Loading()) {
        return;
    }
    DE_CurrentCamera(de.wp[k].org, de.wp[k].ang, &de.wp[k].fov);
    if (retime) {
        int now       = (int)DE_DisplayMs();
        de.wp[k].time = DE_FreeWpTime(now, k);
        by            = de.wp[k].time - now;
        k             = PE_Resort(k);
        s_cut.selWp   = k;
    }
    DE_SaveCam();
    if (by) {
        DE_ToastMoved(k, by);
    } else {
        DE_Toast("WAYPOINT %d %s   U or Ctrl+Z undoes", k + 1, retime ? "moved here, now" : "moved here");
    }
    Com_Printf("^~^~^ DEMOED waypoint %d moved%s\n", k + 1, retime ? " + retimed" : "");
}

static void PE_DeleteSel(void)
{
    int i, k = s_cut.selWp;
    if (s_cut.sel != 4 || k >= de.numWp) {
        return;
    }
    for (i = k; i < de.numWp - 1; i++) {
        de.wp[i] = de.wp[i + 1];
    }
    de.numWp--;
    s_cut.sel = 0;
    if (de.pathPlaying && de.numWp < 2) {
        DE_PathStop();
    }
    DE_SaveCam();
    DE_Toast("WAYPOINT %d deleted   U or Ctrl+Z undoes", k + 1);
    Com_Printf("^~^~^ DEMOED waypoint %d deleted, %d left\n", k + 1, de.numWp);
}

static void PE_Cycle(int dir)
{
    int n;
    if (de.numWp <= 0) {
        DE_Toast("No waypoints yet: KP Enter adds one");
        return;
    }
    if (s_cut.sel == 4 && s_cut.selWp < de.numWp) {
        n = (s_cut.selWp + dir + de.numWp) % de.numWp;
    } else {
        // nothing selected: the one at or after (N) / before (Shift+N) the current moment
        int now = (int)DE_DisplayMs();
        n       = dir > 0 ? 0 : de.numWp - 1;
        for (int i = 0; i < de.numWp; i++) {
            int j = dir > 0 ? i : de.numWp - 1 - i;
            if (dir > 0 ? de.wp[j].time >= now - 1 : de.wp[j].time <= now + 1) {
                n = j;
                break;
            }
        }
    }
    PE_SelectWp(n, qtrue);
}

static void PE_ToggleShow(void)
{
    Cvar_Set("demo_pathShow", demo_pathShow->integer ? "0" : "1");
    DE_Toast("CAMERA PATH   %s", demo_pathShow->integer ? "shown" : "hidden");
}

static qboolean PE_Key(int key, qboolean down)
{
    switch (key) {
    case 'v':
    case 'V':
        if (down) {
            PE_ToggleShow();
        }
        return qtrue;
    case 'n':
    case 'N':
        if (down) {
            PE_Cycle(keys[K_SHIFT].down ? -1 : 1);
        }
        return qtrue;
    case 'u':
    case 'U':
        if (down) {
            PE_Undo(keys[K_SHIFT].down);
        }
        return qtrue;
    }
    return qfalse;
}

// demo_wp next | prev | <n> | none | move | retime | delete      demo_undo      demo_redo
static void PE_Wp_f(void)
{
    const char *a = Cmd_Argv(1);
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "next") || !Q_stricmp(a, "prev")) {
        PE_Cycle(!Q_stricmp(a, "next") ? 1 : -1);
    } else if (!Q_stricmp(a, "none")) {
        s_cut.sel = 0;
    } else if (!Q_stricmp(a, "move")) {
        PE_MoveSel(qfalse);
    } else if (!Q_stricmp(a, "retime")) {
        PE_MoveSel(qtrue);
    } else if (!Q_stricmp(a, "delete") || !Q_stricmp(a, "del")) {
        if (s_cut.sel != 4) {
            DE_Toast("Select a waypoint first (N, or click it on the timeline)");
        }
        PE_DeleteSel();
    } else if (!Q_stricmp(a, "show")) {
        PE_ToggleShow();
    } else if (a[0] >= '0' && a[0] <= '9') {
        PE_SelectWp(atoi(a) - 1, qtrue);
    } else {
        Com_Printf("demo_wp next | prev | <n> | none | move | retime | delete | show\n");
    }
}

static void PE_Undo_f(void)
{
    if (DE_Ready()) {
        PE_Undo(qfalse);
    }
}

static void PE_Redo_f(void)
{
    if (DE_Ready()) {
        PE_Undo(qtrue);
    }
}

// the path in the picture: the curve as dots, each waypoint a numbered marker with a tick along its aim
static void PE_DrawDot(float x, float y, float r, const float *c)
{
    TL_Box(x - r, y - r, 2.0f * r, 2.0f * r, c);
}

void CL_DemoEd_DrawPath(void)
{
    static vec3_t    pts[(DE_MAX_WP - 1) * PE_SAMPLES + 1];
    static int       numPts;
    static peState_t key;
    static float     keySeg = -1;
    static peState_t now;
    vec4_t           lineC = {0.55f, 0.85f, 1.0f, 0.85f}, wpC = {0.55f, 0.85f, 1.0f, 1.0f};
    vec4_t           selC = {1, 1, 1, 1}, black = {0, 0, 0, 0.85f}, aimC = {1.0f, 0.86f, 0.52f, 0.9f};
    float            s, x0, y0, x1, y1;
    int              i, k;

    PE_PublishSel();
    TR_Draw();       // [v1.10.62] trails / heatmap (renders too)
    FW_DrawMarker(); // [v1.10.59] the followed target
    if (!CL_DemoEd_Enabled() || clc.state != CA_ACTIVE || !de.started || !demo_pathShow || !demo_pathShow->integer
        || !de.freecam || de.pathPlaying || s_hudMode != 0 || CL_VideoRecording() || de.numWp <= 0 || CL_DemoMenu_IsOpen()
        || !s_peView.valid || cls.framecount - s_peView.frame > 1) {
        return;
    }
    s = cls.glconfig.vidHeight / 720.0f;
    // the curve is sampled again only when the waypoints change
    PE_Capture(&now);
    if (now.numWp != key.numWp || memcmp(now.wp, key.wp, sizeof(now.wp)) || now.timed != key.timed
        || keySeg != demo_pathSegTime->value) {
        key    = now;
        keySeg = demo_pathSegTime->value;
        numPts = 0;
        for (i = 0; i + 1 < de.numWp; i++) {
            float t0 = DE_WpTime(i), t1 = DE_WpTime(i + 1);
            for (k = 0; k < PE_SAMPLES; k++) {
                vec3_t a;
                float  f;
                DE_EvalPath(t0 + (t1 - t0) * k / PE_SAMPLES, pts[numPts], a, &f);
                numPts++;
            }
        }
        VectorCopy(de.wp[de.numWp - 1].org, pts[numPts]);
        numPts++;
    }
    // the curve: dots every few pixels along each projected piece
    for (i = 0; i + 1 < numPts; i++) {
        float dx, dy, len;
        int   n;
        if (!PE_Project(pts[i], &x0, &y0) || !PE_Project(pts[i + 1], &x1, &y1)) {
            continue;
        }
        dx  = x1 - x0;
        dy  = y1 - y0;
        len = sqrt(dx * dx + dy * dy);
        n   = (int)(len / (4.0f * s));
        if (n > 60) {
            n = 60;
        }
        for (k = 0; k <= n; k++) {
            float f = n ? (float)k / n : 0;
            PE_DrawDot(x0 + dx * f, y0 + dy * f, 1.2f * s, lineC);
        }
    }
    // the waypoints
    for (i = 0; i < de.numWp; i++) {
        qboolean sel = (s_cut.sel == 4 && s_cut.selWp == i) ? qtrue : qfalse;
        float   *c   = sel ? selC : wpC;
        vec3_t   fwd, tip;
        char     num[8];
        float    r = (sel ? 7.0f : 5.0f) * s;
        if (!PE_Project(de.wp[i].org, &x0, &y0)) {
            continue;
        }
        AngleVectors(de.wp[i].ang, fwd, NULL, NULL);
        VectorMA(de.wp[i].org, 48.0f, fwd, tip);
        if (PE_Project(tip, &x1, &y1)) {
            float dx = x1 - x0, dy = y1 - y0;
            for (k = 0; k <= 10; k++) {
                PE_DrawDot(x0 + dx * k / 10.0f, y0 + dy * k / 10.0f, 1.0f * s, aimC);
            }
        }
        TL_Box(x0 - r - 1.5f * s, y0 - r - 1.5f * s, 2.0f * r + 3.0f * s, 2.0f * r + 3.0f * s, black);
        TL_Box(x0 - r, y0 - r, 2.0f * r, 2.0f * r, c);
        Com_sprintf(num, sizeof(num), "%d", i + 1);
        TL_Text(num, x0 + r + 3.0f * s, y0 - r - 4.0f * s, s * 0.8f, c);
    }
    re.SetColor(NULL);
}

/*
===========================================================================
HZM coop [v1.10.59] timeline hover preview

Hovering (or dragging) on the timeline shows a small picture of that moment above the time, like a video
site's scrub preview. The pictures are cached as the demo is watched or scrubbed: one per slice of the
timeline (2 s, or longer for a long demo so there are at most TH_MAX), taken from the middle of the screen
(clear of the HUD and the bar) when that moment has been on screen for a few frames. A hovered slice with no
picture yet shows the nearest one beside it, or says how to make them: Shift+E builds every picture of the
loaded level in one go (it steps the demo through it, paused, and comes back). E turns the preview on / off.
The cache belongs to the demo (another demo starts it again); nothing is taken in a render, a photo, with the
menu open or while a level loads.
===========================================================================
*/
#define TH_MAX   600
#define TH_W     256 // power of two: DrawStretchRaw
#define TH_H     128
#define TH_SLICE 2000

static struct {
    char     file[MAX_OSPATH];
    byte    *pic[TH_MAX]; // RGBA TH_W x TH_H
    int      count;
    int      lastBucket, stable; // the bucket on screen, and for how many frames
    int      want;               // the bucket whose read-back is queued (-1 none)
    int      lastTakeMs;
    byte    *tc, *te;
    int      bw, bh;             // the read-back buffers' screen size
    // Shift+E
    qboolean building, bWasPaused;
    int      bNext, bEnd, bBack, bWait, bStartMs;
} th = {"", {0}, 0, -1, 0, -1};
static cvar_t *demo_thumbs;

static int TH_SliceMs(void)
{
    int total = TL_TotalMs(), s = TH_SLICE;
    while (total / s >= TH_MAX) {
        s += TH_SLICE;
    }
    return s;
}

static int TH_Bucket(int ms)
{
    int b = ms / TH_SliceMs();
    return (b < 0 || b >= TH_MAX) ? -1 : b;
}

static void TH_Clear(void)
{
    int i;
    for (i = 0; i < TH_MAX; i++) {
        free(th.pic[i]);
        th.pic[i] = NULL;
    }
    th.count = 0;
    th.want  = -1;
}

static void TH_Rebucket(void)
{
    static int s_slice;
    if (s_slice != TH_SliceMs()) { // the demo turned out longer: the slices widen, start the cache again
        if (s_slice) {
            TH_Clear();
        }
        s_slice = TH_SliceMs();
    }
}

// cl_avi.cpp: the read-back of the frame the preview asked for (BGR, bottom-up, 4-byte lines)
qboolean CL_DemoThumb_TakeFrame(const byte *buf, int size)
{
    int   line, pad, b = th.want, x, y, W = th.bw, H = th.bh;
    float x0, y0, cw, ch;
    byte *out;

    if (b < 0) {
        return qfalse;
    }
    th.want = -1;
    line    = W * 3;
    pad     = (line + 3) & ~3;
    if (size < pad * H || th.pic[b]) {
        return qtrue;
    }
    out = (byte *)malloc(TH_W * TH_H * 4);
    if (!out) {
        return qtrue;
    }
    // the middle 70% of the picture, 16:9 like the screen: clear of the HUD's corners and the bar
    cw = W * 0.70f;
    ch = H * 0.70f;
    x0 = (W - cw) * 0.5f;
    y0 = H * 0.08f; // from the top
    for (y = 0; y < TH_H; y++) {
        for (x = 0; x < TH_W; x++) {
            int   r = 0, g = 0, bl = 0, k;
            for (k = 0; k < 4; k++) { // 2x2 samples
                float fx = x0 + (x + 0.25f + 0.5f * (k & 1)) * cw / TH_W;
                float fy = y0 + (y + 0.25f + 0.5f * (k >> 1)) * ch / TH_H;
                int   sx = (int)fx, sy = H - 1 - (int)fy; // bottom-up
                const byte *p;
                sx = sx < 0 ? 0 : (sx >= W ? W - 1 : sx);
                sy = sy < 0 ? 0 : (sy >= H ? H - 1 : sy);
                p  = buf + (size_t)sy * pad + (size_t)sx * 3;
                bl += p[0];
                g += p[1];
                r += p[2];
            }
            out[(y * TH_W + x) * 4 + 0] = (byte)(r >> 2);
            out[(y * TH_W + x) * 4 + 1] = (byte)(g >> 2);
            out[(y * TH_W + x) * 4 + 2] = (byte)(bl >> 2);
            out[(y * TH_W + x) * 4 + 3] = 255;
        }
    }
    th.pic[b] = out;
    th.count++;
    return qtrue;
}

static qboolean TH_CanTake(void)
{
    return (demo_thumbs && demo_thumbs->integer && de.started && !s_pend.active && !s_reloadQueued && !CL_VideoRecording()
            && !CL_DemoPhoto_Active() && !CL_DemoMenu_IsOpen() && !s_capEd.open && clc.state == CA_ACTIVE
            && !(Key_GetCatcher() & ~KEYCATCH_CONSOLE))
             ? qtrue
             : qfalse;
}

static void TH_Request(int b)
{
    if (!th.tc || th.bw != cls.glconfig.vidWidth || th.bh != cls.glconfig.vidHeight) {
        free(th.tc);
        free(th.te);
        th.bw = cls.glconfig.vidWidth;
        th.bh = cls.glconfig.vidHeight;
        th.tc = (byte *)malloc((size_t)th.bw * th.bh * 4 + 32);
        th.te = (byte *)malloc((size_t)th.bw * th.bh * 4 + 32);
        if (!th.tc || !th.te) {
            return;
        }
    }
    th.want       = b;
    th.lastTakeMs = Sys_Milliseconds();
    re.TakeVideoFrame(th.bw, th.bh, th.tc, th.te, qfalse); // the last drawn frame
}

static void TH_BuildStop(const char *why)
{
    if (!th.building) {
        return;
    }
    th.building = qfalse;
    TL_Seek(th.bBack, "thumbs");
    de.paused = th.bWasPaused;
    DE_Toast("PREVIEWS   %d pictures (%s)", th.count, why);
    Com_Printf("^~^~^ DEMOTHUMB build %s, %d pictures\n", why, th.count);
}

// per frame (TL_CutFrame)
static void TH_Frame(void)
{
    int b;
    if (tl.file[0] && Q_stricmp(th.file, tl.file)) {
        Q_strncpyz(th.file, tl.file, sizeof(th.file)); // another demo
        TH_Clear();
        th.building = qfalse;
    }
    TH_Rebucket();
    if (!TH_CanTake()) {
        th.stable = 0;
        if (th.building && (CL_VideoRecording() || !de.started)) {
            th.building = qfalse;
        }
        return;
    }
    b = TH_Bucket((int)DE_DisplayMs());
    if (b != th.lastBucket) {
        th.lastBucket = b;
        th.stable     = 0;
    } else {
        th.stable++;
    }
    if (th.building) {
        if (Sys_Milliseconds() - th.bStartMs > 120000) {
            TH_BuildStop("time limit");
            return;
        }
        if (th.bNext >= th.bEnd) {
            TH_BuildStop("done");
            return;
        }
        if (th.pic[th.bNext]) {
            th.bNext++;
            th.bWait = 0;
            return;
        }
        if (!th.bWait) {
            de.paused = qtrue;
            TL_Seek(th.bNext * TH_SliceMs() + TH_SliceMs() / 2, "thumbs");
            th.bWait = 1;
            return;
        }
        if (b == th.bNext && th.stable >= 3 && th.want < 0) {
            TH_Request(b);
            th.bNext++;
            th.bWait = 0;
        } else if (++th.bWait > 120) { // never landed (a level boundary): skip it
            th.bNext++;
            th.bWait = 0;
        }
        return;
    }
    if (b >= 0 && !th.pic[b] && th.stable >= 3 && th.want < 0 && Sys_Milliseconds() - th.lastTakeMs > 120) {
        TH_Request(b);
    }
}

static void TH_Build(void)
{
    if (!de.started || CL_VideoRecording()) {
        return;
    }
    if (th.building) {
        TH_BuildStop("stopped");
        return;
    }
    Cvar_Set("demo_thumbs", "1");
    th.building   = qtrue;
    th.bWasPaused = de.paused;
    th.bBack      = (int)DE_DisplayMs();
    th.bNext      = TH_Bucket(de.segBase) < 0 ? 0 : TH_Bucket(de.segBase);
    th.bEnd       = TH_Bucket(TL_SegEndMs(de.segIndex) - 2 * DE_SegStartGap());
    th.bEnd       = th.bEnd < 0 ? TH_MAX : th.bEnd + 1;
    th.bWait      = 0;
    th.bStartMs   = Sys_Milliseconds();
    DE_Toast("PREVIEWS   building...   Shift+E stops");
    Com_Printf("^~^~^ DEMOTHUMB build %d..%d\n", th.bNext, th.bEnd);
}

// the hovered moment's picture, above the time label (x = its spot on the bar, top = the label's top)
static void TH_DrawHover(float x, float top, int ms, const tlLayout_t *L)
{
    float  s = L->s, w = 192.0f * s, h = 108.0f * s, bx, by;
    vec4_t frame = {0, 0, 0, 0.85f}, edge = {1.0f, 0.86f, 0.52f, 0.55f}, dim = {0.86f, 0.84f, 0.79f, 0.9f};
    int    b = TH_Bucket(ms), d, use = -1;

    if (!demo_thumbs || !demo_thumbs->integer || b < 0) {
        return;
    }
    for (d = 0; d <= 3 && use < 0; d++) { // the slice itself, else the nearest within 3
        if (b + d < TH_MAX && th.pic[b + d]) {
            use = b + d;
        } else if (b - d >= 0 && th.pic[b - d]) {
            use = b - d;
        }
    }
    bx = x - w * 0.5f;
    if (bx < L->px) {
        bx = L->px;
    } else if (bx + w > L->px + L->pw) {
        bx = L->px + L->pw - w;
    }
    by = top - h - 6.0f * s;
    TL_Box(bx - 2.0f * s, by - 2.0f * s, w + 4.0f * s, h + 4.0f * s, frame);
    if (use >= 0) {
        re.SetColor(NULL);
        re.DrawStretchRaw((int)bx, (int)by, (int)w, (int)h, TH_W, TH_H, 0, th.pic[use]);
    } else {
        const char *t1 = "no preview yet", *t2 = "Shift+E makes them";
        TL_Text(t1, bx + (w - TL_TextW(t1, 0.75f * s)) * 0.5f, by + h * 0.5f - 16.0f * s, 0.75f * s, dim);
        TL_Text(t2, bx + (w - TL_TextW(t2, 0.65f * s)) * 0.5f, by + h * 0.5f + 2.0f * s, 0.65f * s, dim);
    }
    TL_Box(bx - 2.0f * s, by + h + 1.0f * s, w + 4.0f * s, 1.0f * s, edge);
    re.SetColor(NULL);
}

static qboolean TH_Key(int key, qboolean down)
{
    if (key != 'e' && key != 'E') {
        return qfalse;
    }
    if (down) {
        if (keys[K_SHIFT].down) {
            TH_Build();
        } else {
            Cvar_Set("demo_thumbs", demo_thumbs->integer ? "0" : "1");
            DE_Toast("TIMELINE PREVIEW   %s", demo_thumbs->integer ? "on" : "off");
        }
    }
    return qtrue;
}

static void TH_Thumbs_f(void)
{
    const char *a = Cmd_Argv(1);
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "build")) {
        TH_Build();
    } else if (!Q_stricmp(a, "clear")) {
        TH_Clear();
    } else if (!Q_stricmp(a, "info")) {
        Com_Printf("^~^~^ DEMOTHUMB %d pictures, slice %d ms\n", th.count, TH_SliceMs());
    } else {
        Cvar_Set("demo_thumbs", demo_thumbs->integer ? "0" : "1");
    }
    DE_Mirror("demo_thumbsCount", va("%d", th.count));
}

static void TH_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Timeline", "Hover preview", "E", DMK_TOGGLE, "demo_thumbs", NULL, 0, 0, 0, NULL},
        {"Timeline", "Build previews (this level)", "Shift+E", DMK_ACTION, "demo_thumbsCount", "demo_thumbs build", 0, 0, 0, NULL},
    };
    int i;
    demo_thumbs = Cvar_Get("demo_thumbs", "1", CVAR_ARCHIVE);
    Cvar_Get("demo_thumbsCount", "0", CVAR_ROM);
    Cmd_AddCommand("demo_thumbs", TH_Thumbs_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

/*
===========================================================================
HZM coop [v1.10.59] weather and time of day during playback

6 cycles the weather: as recorded / clear / rain / heavy rain / snow / blizzard / fog. 7 cycles the time of
day: as recorded / dawn / day / dusk / night. Both re-light the demo without re-recording it:

  weather   the recorded rain configstrings (CS_RAIN_*) are replaced by the mod's own looks (coop_mod/
            weather.scr rainLook / snowLook, densities from global/weather.scr), so the cgame's global rain
            or snow falls around the camera; fog replaces the fog configstring (CS_FOGINFO) with a close grey
            fog; clear sets the density to 0 and keeps the map's fog.
  time      a colour grade layer for the gl2 renderer (r_ppDemoGrade: exposure, contrast, saturation,
            temperature - after the player's, night, map and storm layers) and the fog's colour (gl1: the
            fog colour only).

Every replaced string is kept as recorded and put back when the override goes; nothing is written to the
demo. Both settings are saved beside the camera path (demos/cameras/<demo>.wx) and come back with it.
===========================================================================
*/
enum { WX_REC, WX_CLEAR, WX_RAIN, WX_STORM, WX_SNOW, WX_BLIZZARD, WX_FOG, WX_NUM };
enum { TOD_REC, TOD_DAWN, TOD_DAY, TOD_DUSK, TOD_NIGHT, TOD_NUM };
static const char *s_wxName[WX_NUM]   = {"as recorded", "clear", "rain", "heavy rain", "snow", "blizzard", "fog"};
static const char *s_todName[TOD_NUM] = {"as recorded", "dawn", "day", "dusk", "night"};
// exposure, contrast, saturation, temperature; fog colour
static const float s_todGrade[TOD_NUM][7] = {
    {1, 1, 1, 0, -1, -1, -1},
    {0.88f, 1.04f, 0.88f, 0.10f, 0.78f, 0.64f, 0.56f},
    {1.08f, 1.05f, 1.06f, 0.02f, 0.72f, 0.78f, 0.86f},
    {0.78f, 1.10f, 0.86f, 0.20f, 0.70f, 0.42f, 0.26f},
    {0.42f, 1.15f, 0.50f, -0.16f, 0.04f, 0.06f, 0.11f},
};

#define WX_FIRST CS_FOGINFO
#define WX_LAST  CS_RAIN_NUMSHADERS
static struct {
    int  wx, tod;
    char orig[WX_LAST - WX_FIRST + 1][MAX_STRING_CHARS];
    char base[MAX_QPATH]; // the demo the settings were loaded for
} s_wx;

static qboolean WX_Mine(int index)
{
    return (index == CS_FOGINFO || (index >= CS_RAIN_DENSITY && index <= CS_RAIN_NUMSHADERS)) ? qtrue : qfalse;
}

// the string this index shows under the override (NULL = the recorded one)
static const char *WX_Override(int index)
{
    static char out[MAX_STRING_CHARS];
    const char *o = s_wx.orig[index - WX_FIRST];
    int         w = s_wx.wx;

    if (index == CS_FOGINFO) {
        float v[13] = {0};
        int   n, i;
        if (w != WX_FOG && (s_wx.tod == TOD_REC || s_todGrade[s_wx.tod][4] < 0)) {
            return NULL;
        }
        n = sscanf(o, "%f %f %f %f %f %f %f %f %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7],
                   &v[8], &v[9], &v[10], &v[11], &v[12]);
        if (n < 5) {
            return NULL; // no fog string recorded: nothing to change
        }
        {
            qboolean ver15 = n >= 8 ? qtrue : qfalse;
            int      dist = 1, col = ver15 ? 5 : 2;
            if (w == WX_FOG) {
                v[0]          = 1; // cull at the fog: beyond it the picture is the fog colour (the maps' own fog look)
                v[dist]       = 1600;
                v[col + 0]    = 0.62f;
                v[col + 1]    = 0.64f;
                v[col + 2]    = 0.67f;
                if (ver15) {
                    v[2]  = 200; // the bias: fog builds from here (a bias past the distance shows no fog at all)
                    v[9]  = -1; // no far clip / colour override from the map script
                    v[10] = v[11] = v[12] = -1;
                }
            }
            if (s_wx.tod != TOD_REC && v[dist] > 0) {
                // the time's fog colour (a night fog is dark blue, a dusk fog warm), mixed 70 / 30 with the look's
                for (i = 0; i < 3; i++) {
                    v[col + i] = 0.7f * s_todGrade[s_wx.tod][4 + i] + 0.3f * v[col + i];
                }
                if (ver15) {
                    v[10] = v[11] = v[12] = -1;
                }
            }
            if (ver15) {
                Com_sprintf(out, sizeof(out), "%d %g %g %g %g %g %g %g %d %g %g %g %g", (int)v[0], v[1], v[2], v[3], v[4],
                            v[5], v[6], v[7], (int)v[8], v[9], v[10], v[11], v[12]);
            } else {
                Com_sprintf(out, sizeof(out), "%d %g %g %g %g", (int)v[0], v[1], v[2], v[3], v[4]);
            }
            return out;
        }
    }
    if (w == WX_REC || w == WX_FOG) {
        return NULL;
    }
    if (w == WX_CLEAR) {
        return index == CS_RAIN_DENSITY ? "0" : NULL;
    }
    {
        qboolean snow = (w == WX_SNOW || w == WX_BLIZZARD) ? qtrue : qfalse;
        qboolean big  = (w == WX_STORM || w == WX_BLIZZARD) ? qtrue : qfalse;
        switch (index) {
        case CS_RAIN_DENSITY:
            return big ? "10" : "3";
        case CS_RAIN_SPEED:
            return snow ? "32" : "2048";
        case CS_RAIN_SPEEDVARY:
            return snow ? "16" : "400";
        case CS_RAIN_SLANT:
            return snow ? (big ? "450" : "250") : (big ? "90" : "50");
        case CS_RAIN_LENGTH:
            return snow ? "2" : "90";
        case CS_RAIN_MINDIST:
            return snow ? "1800" : "512";
        case CS_RAIN_WIDTH:
            return "1";
        case CS_RAIN_SHADER:
            return snow ? "textures/snow" : "textures/rain";
        case CS_RAIN_NUMSHADERS:
            return "12";
        }
    }
    return NULL;
}

static const char *WX_Filter(int index, const char *s)
{
    const char *o;
    if (!WX_Mine(index)) {
        return s;
    }
    o = WX_Override(index);
    if (o && !strcmp(s, o)) {
        return s; // our own string coming back (a re-store): not a recorded one
    }
    Q_strncpyz(s_wx.orig[index - WX_FIRST], s, sizeof(s_wx.orig[0]));
    o = WX_Override(index);
    return o ? o : s;
}

// the gamestate's strings were just parsed or restored: recorded ones (a gamestate from the file, the level
// start) are the originals; a checkpoint's were saved with whatever override was on then, so they are not
static void WX_Raw(qboolean recorded)
{
    int i;
    for (i = WX_FIRST; i <= WX_LAST && recorded; i++) {
        if (WX_Mine(i)) {
            const char *cur = DE_CS(i), *o = WX_Override(i);
            if (!o || strcmp(cur, o)) {
                Q_strncpyz(s_wx.orig[i - WX_FIRST], cur, sizeof(s_wx.orig[0]));
            }
        }
    }
    for (i = WX_FIRST; i <= WX_LAST; i++) {
        if (WX_Mine(i)) {
            CL_ConfigstringModified(i, s_wx.orig[i - WX_FIRST]); // through the filter: the override, or the original
        }
    }
}

// put every string through the filter again and tell the cgame
static void WX_Apply(void)
{
    int i;
    if (!clc.demoplaying || clc.state < CA_PRIMED) {
        return;
    }
    for (i = WX_FIRST; i <= WX_LAST; i++) {
        if (WX_Mine(i)) {
            const char *before = DE_CS(i);
            char        keep[MAX_STRING_CHARS];
            Q_strncpyz(keep, before, sizeof(keep));
            CL_ConfigstringModified(i, s_wx.orig[i - WX_FIRST]);
            if (strcmp(keep, DE_CS(i)) && cls.cgameStarted) {
                Cmd_ExecuteString(va("demoed_cs %d\n", i));
            }
        }
    }
}

static void WX_PublishGrade(void)
{
    const char *g = "";
    if (clc.demoplaying && s_wx.tod != TOD_REC) {
        const float *k = s_todGrade[s_wx.tod];
        g             = va("%g %g %g %g", k[0], k[1], k[2], k[3]);
    }
    DE_Mirror("r_ppDemoGrade", g);
    DE_Mirror("demo_weatherName", s_wxName[s_wx.wx]);
    DE_Mirror("demo_timeName", s_todName[s_wx.tod]);
}

static const char *WX_Path(void)
{
    return va("demos/cameras/%s.wx", de.baseName);
}

static void WX_Save(void)
{
    fileHandle_t f;
    if (!de.baseName[0]) {
        return;
    }
    if (s_wx.wx == WX_REC && s_wx.tod == TOD_REC) {
        if (FS_FileExists(WX_Path())) {
            f = FS_FOpenFileWrite(WX_Path());
            if (f) {
                FS_Write("0 0\n", 4, f);
                FS_FCloseFile(f);
            }
        }
        return;
    }
    f = FS_FOpenFileWrite(WX_Path());
    if (f) {
        const char *l = va("%d %d\n", s_wx.wx, s_wx.tod);
        FS_Write(l, strlen(l), f);
        FS_FCloseFile(f);
    }
}

// once per demo (a seek's reload keeps them): the saved settings
static void WX_Frame(void)
{
    if (!clc.demoplaying || !de.started || !de.baseName[0]) {
        if (!clc.demoplaying && (s_wx.wx || s_wx.tod || s_wx.base[0])) {
            s_wx.wx = s_wx.tod = 0;
            s_wx.base[0]       = 0;
            WX_PublishGrade();
        }
        return;
    }
    if (Q_stricmp(s_wx.base, de.baseName)) {
        char *buf = NULL;
        int   a = 0, b = 0;
        Q_strncpyz(s_wx.base, de.baseName, sizeof(s_wx.base));
        if (FS_ReadFile(WX_Path(), (void **)&buf) > 0 && buf) {
            sscanf(buf, "%d %d", &a, &b);
            FS_FreeFile(buf);
        }
        s_wx.wx  = (a >= 0 && a < WX_NUM) ? a : 0;
        s_wx.tod = (b >= 0 && b < TOD_NUM) ? b : 0;
        WX_Apply();
        if (s_wx.wx || s_wx.tod) {
            Com_Printf("Demo editor: weather %s, time %s (saved with the camera path)\n", s_wxName[s_wx.wx], s_todName[s_wx.tod]);
        }
    }
    WX_PublishGrade();
}

static void WX_Set(int wx, int tod)
{
    s_wx.wx  = ((wx % WX_NUM) + WX_NUM) % WX_NUM;
    s_wx.tod = ((tod % TOD_NUM) + TOD_NUM) % TOD_NUM;
    WX_Apply();
    WX_PublishGrade();
    WX_Save();
    DE_Toast("WEATHER   %s      TIME   %s", s_wxName[s_wx.wx], s_todName[s_wx.tod]);
    Com_Printf("^~^~^ DEMOWX weather %d %s time %d %s | fog \"%s\" (recorded \"%s\") rain %s %s\n", s_wx.wx, s_wxName[s_wx.wx],
               s_wx.tod, s_todName[s_wx.tod], DE_CS(CS_FOGINFO), s_wx.orig[CS_FOGINFO - WX_FIRST], DE_CS(CS_RAIN_DENSITY),
               DE_CS(CS_RAIN_SHADER));
}

static qboolean WX_Key(int key, qboolean down)
{
    if (key != '6' && key != '7') {
        return qfalse;
    }
    if (down) {
        int d = keys[K_SHIFT].down ? -1 : 1;
        if (key == '6') {
            WX_Set(s_wx.wx + d, s_wx.tod);
        } else {
            WX_Set(s_wx.wx, s_wx.tod + d);
        }
    }
    return qtrue;
}

// demo_weather [next|prev|<0-6>|<name>]   demo_time [next|prev|<0-4>|<name>]
static int WX_Arg(const char *a, int cur, int num, const char **names)
{
    int i;
    if (!a[0] || !Q_stricmp(a, "next")) {
        return cur + 1;
    }
    if (!Q_stricmp(a, "prev")) {
        return cur - 1;
    }
    for (i = 0; i < num; i++) {
        if (!Q_stricmp(a, names[i]) || (!Q_stricmp(a, "recorded") && i == 0) || (!Q_stricmp(a, "heavy") && i == WX_STORM && names == s_wxName)) {
            return i;
        }
    }
    return atoi(a);
}

static void WX_Weather_f(void)
{
    if (DE_Ready()) {
        WX_Set(WX_Arg(Cmd_Argv(1), s_wx.wx, WX_NUM, s_wxName), s_wx.tod);
    }
}

static void WX_Time_f(void)
{
    if (DE_Ready()) {
        WX_Set(s_wx.wx, WX_Arg(Cmd_Argv(1), s_wx.tod, TOD_NUM, s_todName));
    }
}

static void WX_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Picture", "Weather", "6", DMK_ACTION, "demo_weatherName", "demo_weather next", 0, 0, 0, NULL},
        {"Picture", "Time of day", "7", DMK_ACTION, "demo_timeName", "demo_time next", 0, 0, 0, NULL},
    };
    int i;
    Cvar_Get("r_ppDemoGrade", "", CVAR_ROM);
    Cvar_Get("demo_weatherName", "as recorded", CVAR_ROM);
    Cvar_Get("demo_timeName", "as recorded", CVAR_ROM);
    Cmd_AddCommand("demo_weather", WX_Weather_f);
    Cmd_AddCommand("demo_time", WX_Time_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

/*
===========================================================================
HZM coop [v1.10.59] stats overlay and end card

5 cycles the stats: off / corner / end card / both. They come from the timeline's read of the demo file (the
same scan that finds the highlights), for the recorded player:

  kills       the server's kill confirmations (on hardcore, which sends none: enemies dying just after the
              player fired, as the highlights guess them)
  deaths      the recorded player's own deaths in the kill feed
  accuracy    hits (the server's hit confirmations) / rounds fired (the clip going down)
  highlights  multi-kills, vehicles destroyed, objectives completed, and the best three moments

The corner panel counts up to the moment on screen. The end card is a summary over the held last frame: a
render of the marked range or of the whole demo holds its last frame for demo_statsCardSec seconds (4) with
the card on it before the video ends; the card also shows on the editor's held last frame. Both are 2D like
the captions, so they burn into renders (and are laid out on the whole frame of a tiled preset render).
===========================================================================
*/
static cvar_t *demo_stats, *demo_statsCardSec;
static struct {
    qboolean holding;  // a render's last frame is held for the card
    int      holdStart;
} st;

typedef struct {
    int  kills, deaths, shots, hits, multis, best, vehs, objs;
    int  top[3];     // mark indices of the best moments (-1 none)
    char name[MAX_NAME_LENGTH];
} stStats_t;

static void ST_Compute(int upto, stStats_t *o)
{
    char me[MAX_NAME_LENGTH];
    int  i, j, topScore[3] = {0, 0, 0};

    memset(o, 0, sizeof(*o));
    o->top[0] = o->top[1] = o->top[2] = -1;
    DE_CleanName(Info_ValueForKey(DE_CS(CS_PLAYERS + clc.clientNum), "name"), me, sizeof(me));
    Q_strncpyz(o->name, de.origName[clc.clientNum][0] ? de.origName[clc.clientNum] : me, sizeof(o->name));
    for (i = 0; i < tl.numMark; i++) {
        const tlMark_t *m = &tl.mark[i];
        if (m->ms < 0 || m->ms > upto) {
            continue;
        }
        switch (m->kind) {
        case TLM_PKILL:
            if (!m->guess || tl.cgmKills == 0) {
                o->kills++;
            }
            break;
        case TLM_KILL:
            if ((me[0] && !Q_stricmp(me, m->victim))
                || (de.origName[clc.clientNum][0] && !Q_stricmp(de.origName[clc.clientNum], m->victim))) {
                o->deaths++;
            }
            break;
        case TLM_MULTI: {
            int n = 0, q; // the kills inside its span
            for (q = 0; q < tl.numMark; q++) {
                if (tl.mark[q].kind == TLM_PKILL && tl.mark[q].guess == m->guess && tl.mark[q].ms >= m->ms
                    && tl.mark[q].ms <= (m->ms2 ? m->ms2 : m->ms)) {
                    n++;
                }
            }
            o->multis++;
            if (n > o->best) {
                o->best = n;
            }
            break;
        }
        case TLM_VEH:
            o->vehs++;
            break;
        case TLM_OBJ:
            o->objs++;
            break;
        }
        if (m->kind != TLM_KILL && m->kind != TLM_FRAG && (!m->guess || tl.cgmKills == 0)) {
            for (j = 0; j < 3; j++) { // the three best moments, ties to the earlier
                if (m->score > topScore[j]) {
                    int k;
                    for (k = 2; k > j; k--) {
                        topScore[k] = topScore[k - 1];
                        o->top[k]   = o->top[k - 1];
                    }
                    topScore[j] = m->score;
                    o->top[j]   = i;
                    break;
                }
            }
        }
    }
    for (i = 0; i < tl.numShotSamp && tl.shotSamp[i][0] <= upto; i++) {
        o->shots = tl.shotSamp[i][1];
        o->hits  = tl.shotSamp[i][2];
    }
}

static qboolean ST_On(int bit)
{
    return (demo_stats && (demo_stats->integer & bit)) ? qtrue : qfalse;
}

// the card is up: a render holding its last frame for it, or the editor's own held last frame
static qboolean ST_CardUp(void)
{
    return ST_On(2) && (st.holding || de.atEnd) ? qtrue : qfalse;
}

// a render reached its end (range out, or the demo's end): hold for the card first? qtrue = holding, the
// caller does not stop the video yet
static qboolean ST_HoldForCard(void)
{
    if (!ST_On(2) || !CL_VideoRecording()) {
        return qfalse;
    }
    if (!st.holding) {
        st.holding   = qtrue;
        st.holdStart = cls.realtime;
        Com_Printf("^~^~^ DEMOSTATS end card %.0f s\n", demo_statsCardSec->value);
    }
    return qtrue;
}

qboolean CL_DemoStats_Holding(void)
{
    return st.holding;
}

// per frame (TL_CutFrame): end the held render once the card has shown long enough
static void ST_Frame(void)
{
    DE_Mirror("demo_statsName", demo_stats->integer == 0   ? "off"
                                : demo_stats->integer == 1 ? "corner"
                                : demo_stats->integer == 2 ? "end card"
                                                           : "corner + end card");
    if (!st.holding) {
        return;
    }
    if (!CL_VideoRecording()) {
        st.holding = qfalse;
        return;
    }
    de.paused = qtrue;
    if (cls.realtime - st.holdStart >= (int)(demo_statsCardSec->value * 1000.0f)) {
        st.holding = qfalse;
        Cbuf_AddText(Q_stristr(Cvar_VariableString("clip_f11"), "f11_go") ? "vstr clip_f11\n" : "stopvideo\n");
        Com_Printf("Demo editor: render finished after the stats card\n");
    }
}

static void ST_Row(float x, float y, float w, float s, const char *a, const char *b, const float *ca, const float *cb)
{
    TL_Text(a, x, y, s, ca);
    TL_Text(b, x + w - TL_TextW(b, s), y, s, cb);
}

void CL_DemoEd_DrawStats(void)
{
    stStats_t o;
    float     W = (float)cls.glconfig.vidWidth, H = (float)cls.glconfig.vidHeight, ox, oy, k;
    vec4_t    bg = {0.03f, 0.03f, 0.04f, 0.72f}, edge = {1.0f, 0.86f, 0.52f, 0.85f}, gold = {1.0f, 0.86f, 0.52f, 1.0f};
    vec4_t    txt = {0.94f, 0.92f, 0.88f, 1.0f}, dim = {0.70f, 0.68f, 0.64f, 1.0f}, shade = {0, 0, 0, 0.45f};
    char      buf[64];
    int       now;

    if (!CL_DemoEd_Enabled() || !clc.demoplaying || clc.state != CA_ACTIVE || !de.started || !demo_stats
        || !demo_stats->integer || CL_DemoPhoto_Active() || CL_DemoMenu_IsOpen()) {
        return;
    }
    if (CL_DemoRender_TileOrigin(&ox, &oy, &W, &H)) {
        s_2dOx = ox;
        s_2dOy = oy;
    }
    k   = H / 720.0f;
    now = (int)DE_DisplayMs();
    if (ST_CardUp()) {
        float cw = 460.0f * k, ch = 300.0f * k, cx = (W - cw) * 0.5f, cy = (H - ch) * 0.45f, y, rw, s = 1.0f * k;
        int   i;
        ST_Compute(0x7fffffff, &o);
        TL_Box(0, 0, W, H, shade);
        TL_Box(cx, cy, cw, ch, bg);
        TL_Box(cx, cy, cw, 3.0f * k, edge);
        y = cy + 16.0f * k;
        TL_Text(o.name[0] ? o.name : "Player", cx + 20.0f * k, y, 1.5f * k, gold);
        Com_sprintf(buf, sizeof(buf), "%s%s", cl.mapname[0] ? COM_SkipPath(cl.mapname) : "", tl.done ? "" : "   (still reading)");
        COM_StripExtension(buf, buf, sizeof(buf));
        TL_Text(buf, cx + cw - 20.0f * k - TL_TextW(buf, 0.8f * k), y + 10.0f * k, 0.8f * k, dim);
        y += 44.0f * k;
        rw = (cw - 60.0f * k) * 0.5f;
        ST_Row(cx + 20.0f * k, y, rw, s, "Kills", va("%d", o.kills), dim, txt);
        ST_Row(cx + 40.0f * k + rw, y, rw, s, "Deaths", va("%d", o.deaths), dim, txt);
        y += 26.0f * k;
        ST_Row(cx + 20.0f * k, y, rw, s, "K / D", o.deaths ? va("%.2f", (float)o.kills / o.deaths) : va("%d", o.kills), dim, txt);
        ST_Row(cx + 40.0f * k + rw, y, rw, s, "Accuracy", o.shots ? va("%d%%", (int)(100.0f * o.hits / o.shots + 0.5f)) : "-", dim, txt);
        y += 26.0f * k;
        ST_Row(cx + 20.0f * k, y, rw, s, "Shots / hits", va("%d / %d", o.shots, o.hits), dim, txt);
        ST_Row(cx + 40.0f * k + rw, y, rw, s, "Multi-kills", va("%d", o.multis), dim, txt);
        y += 26.0f * k;
        ST_Row(cx + 20.0f * k, y, rw, s, "Vehicles", va("%d", o.vehs), dim, txt);
        ST_Row(cx + 40.0f * k + rw, y, rw, s, "Objectives", va("%d", o.objs), dim, txt);
        y += 36.0f * k;
        TL_Text("HIGHLIGHTS", cx + 20.0f * k, y, 0.8f * k, gold);
        y += 22.0f * k;
        for (i = 0; i < 3; i++) {
            char t[32];
            if (o.top[i] < 0) {
                if (i == 0) {
                    TL_Text("-", cx + 20.0f * k, y, 0.9f * k, dim);
                }
                break;
            }
            DE_FmtTime(tl.mark[o.top[i]].ms / 1000.0f, t, sizeof(t));
            TL_Text(t, cx + 20.0f * k, y, 0.9f * k, dim);
            TL_Text(tl.mark[o.top[i]].label, cx + 100.0f * k, y, 0.9f * k, txt);
            y += 22.0f * k;
        }
    } else if (ST_On(1)) {
        float pw = 250.0f * k, ph = 62.0f * k, px = W - pw - 20.0f * k, py = 20.0f * k;
        ST_Compute(now, &o);
        TL_Box(px, py, pw, ph, bg);
        TL_Box(px, py, 3.0f * k, ph, edge);
        TL_Text(o.name[0] ? o.name : "Player", px + 14.0f * k, py + 6.0f * k, 0.9f * k, gold);
        Com_sprintf(buf, sizeof(buf), "K %d    D %d    ACC %s", o.kills, o.deaths,
                    o.shots ? va("%d%%", (int)(100.0f * o.hits / o.shots + 0.5f)) : "-");
        TL_Text(buf, px + 14.0f * k, py + 32.0f * k, 1.0f * k, txt);
    }
    re.SetColor(NULL);
    s_2dOx = s_2dOy = 0;
}

static void ST_Stats_f(void)
{
    const char *a = Cmd_Argv(1);
    stStats_t   o;
    if (!a[0] || !Q_stricmp(a, "next")) {
        Cvar_Set("demo_stats", va("%d", (demo_stats->integer + 1) & 3));
    } else if (!Q_stricmp(a, "print")) {
        if (DE_Ready()) {
            ST_Compute(0x7fffffff, &o);
            Com_Printf("^~^~^ DEMOSTATS %s kills %d deaths %d shots %d hits %d multis %d best %d vehs %d objs %d done %d\n",
                       o.name, o.kills, o.deaths, o.shots, o.hits, o.multis, o.best, o.vehs, o.objs, tl.done);
            Com_Printf("^~^~^ DEMOSTATS scan: clip changes %d, clip max %d, kill confirmations %d\n", tl.clipChanges, tl.clipMax,
                       tl.cgmKills);
        }
        return;
    } else {
        Cvar_Set("demo_stats", va("%d", atoi(a) & 3));
    }
    DE_Toast("STATS   %s", demo_stats->integer == 0 ? "off" : demo_stats->integer == 1 ? "corner" : demo_stats->integer == 2 ? "end card" : "corner + end card");
}

static qboolean ST_Key(int key, qboolean down)
{
    if (key != '5') {
        return qfalse;
    }
    if (down) {
        Cmd_TokenizeString("demo_stats next");
        ST_Stats_f();
    }
    return qtrue;
}

static void ST_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Overlays", "Stats (off / corner / end card / both)", "5", DMK_VALUE, "demo_stats", NULL, 0, 3, 1, "%.0f"},
        {"Overlays", "End card length", "", DMK_VALUE, "demo_statsCardSec", NULL, 1, 10, 1, "%.0f s"},
    };
    int i;
    demo_stats        = Cvar_Get("demo_stats", "0", CVAR_ARCHIVE);
    demo_statsCardSec = Cvar_Get("demo_statsCardSec", "4", CVAR_ARCHIVE);
    Cvar_Get("demo_statsName", "off", CVAR_ROM);
    Cmd_AddCommand("demo_stats", ST_Stats_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

/*
===========================================================================
HZM coop [v1.10.59] follow anything

The free camera can lock onto any soldier (players and AI), vehicle or projectile in flight (grenade,
rocket, tank shell). Q picks the next target - the one nearest the middle of the picture first, then the
next nearest each press - from the kinds demo_followKinds allows (all / soldiers / vehicles / projectiles);
a click in the picture (with the cursor up: hold the right button) picks the one under it. Shift+Q stops.

  aim      (demo_followStyle 0) the camera stays where it is (WASD still moves it) and turns to keep the
           target in the middle
  chase    (1) the camera rides behind and above the target, along its direction of travel
  a projectile always gets the projectile cam: close behind it, looking along its flight; when it bursts
           (it leaves the snapshot) the camera holds on the impact point for 3 s of demo time, then lets go.

Everything runs on demo time, so slow motion (KP1 / KP2, waypoint speed ramps) slows the ride with it. The
target is also the path's aim lock, so a playing camera path keeps it in the middle (demo_waypoint ... ).
===========================================================================
*/
enum { FWK_ALL, FWK_SOLDIER, FWK_VEHICLE, FWK_PROJECTILE, FWK_AIRCRAFT, FWK_EXPLOSION, FWK_NUM }; // [v1.10.62] + aircraft, explosions
static cvar_t *demo_followStyle, *demo_followKinds, *demo_followDist;
static struct {
    int      ent;      // -1 none
    int      kind;     // FWK_*
    vec3_t   last, vel, dir;
    double   lastSeen; // demo ms the target was last in a snapshot
    qboolean impact;   // a projectile burst: holding on its last point
    double   impactAt;
    vec3_t   chaseOff;
} fw = {-1};

static void FW_Lerp(const vec3_t a, const vec3_t b, float f, vec3_t out)
{
    out[0] = a[0] + (b[0] - a[0]) * f;
    out[1] = a[1] + (b[1] - a[1]) * f;
    out[2] = a[2] + (b[2] - a[2]) * f;
}

static void FW_Reset(void)
{
    fw.ent    = -1;
    fw.impact = qfalse;
}

static int FW_KindOf(const entityState_t *es)
{
    const char *m = (es->modelindex > 0 && es->modelindex < MAX_MODELS) ? DE_CS(CS_MODELS + es->modelindex) : "";
    if (es->eType == ET_PLAYER) {
        return (es->eFlags & EF_DEAD) ? -1 : FWK_SOLDIER;
    }
    // [v1.10.62] aircraft (the Norway finale's Stukas, the flyover P-47s and C-47s, their falling wrecks)
    if (Q_stristr(m, "stuka") || Q_stristr(m, "fly.tik") || Q_stristr(m, "plane") || Q_stristr(m, "ju87") || Q_stristr(m, "bf109")
        || Q_stristr(m, "fw190") || Q_stristr(m, "p47") || Q_stristr(m, "c47") || Q_stristr(m, "spitfire") || Q_stristr(m, "aircraft")) {
        if (!Q_stristr(m, "fx/") && !Q_stristr(m, "ammo/")) {
            return FWK_AIRCRAFT;
        }
    }
    // [v1.10.62] an explosion the server spawned as an entity (a truck, a tank, a bazooka hit, a Stuka bomb's burst)
    if (Q_stristr(m, "fx/") && (Q_stristr(m, "exp") || Q_stristr(m, "explosion"))) {
        return FWK_EXPLOSION;
    }
    if (Q_stristr(m, "ammo/") && Q_stristr(m, "bomb")) {
        return FWK_PROJECTILE; // a falling bomb
    }
    if (es->eType == ET_VEHICLE || Q_stristr(m, "vehicles/")) {
        return FWK_VEHICLE;
    }
    if (Q_stristr(m, "projectile") || Q_stristr(m, "grenade") || Q_stristr(m, "rocket") || Q_stristr(m, "shell")
        || Q_stristr(m, "bazooka") || Q_stristr(m, "panzerschreck")) {
        if (Q_stristr(m, "weapons/") && !Q_stristr(m, "projectile")) {
            return -1; // a grenade lying in a holster / pickup, not one in flight
        }
        return FWK_PROJECTILE;
    }
    if ((es->eType == ET_MODELANIM || es->eType == ET_MODELANIM_SKEL) && (es->eFlags & (EF_AXIS | EF_ALLIES))) {
        return (es->eFlags & EF_DEAD) ? -1 : FWK_SOLDIER;
    }
    return -1;
}

static const char *FW_KindName(int k)
{
    return k == FWK_SOLDIER ? "soldier" : k == FWK_VEHICLE ? "vehicle" : k == FWK_PROJECTILE ? "projectile"
         : k == FWK_AIRCRAFT ? "aircraft" : k == FWK_EXPLOSION ? "explosion" : "-";
}

static void FW_Label(int ent, int kind, char *out, int size)
{
    if (ent >= 0 && ent < MAX_CLIENTS && de.origName[ent][0]) {
        Com_sprintf(out, size, "%s", de.alias[ent][0] ? de.alias[ent] : de.origName[ent]);
    } else {
        const entityState_t *es = NULL;
        int                  k;
        for (k = 0; k < cl.snap.numEntities; k++) {
            const entityState_t *e = &cl.parseEntities[(cl.snap.parseEntitiesNum + k) & (MAX_PARSE_ENTITIES - 1)];
            if (e->number == ent) {
                es = e;
                break;
            }
        }
        if (es && kind == FWK_SOLDIER) {
            Com_sprintf(out, size, "%s soldier #%d", (es->eFlags & EF_AXIS) ? "Axis" : "Allied", ent);
        } else if (es && es->modelindex > 0 && es->modelindex < MAX_MODELS) {
            char m[64];
            COM_StripExtension(COM_SkipPath((char *)DE_CS(CS_MODELS + es->modelindex)), m, sizeof(m));
            Com_sprintf(out, size, "%s (%s #%d)", m, FW_KindName(kind), ent);
        } else {
            Com_sprintf(out, size, "%s #%d", FW_KindName(kind), ent);
        }
    }
}

static void FW_Stop(const char *why)
{
    if (fw.ent < 0) {
        return;
    }
    fw.ent    = -1;
    fw.impact = qfalse;
    if (de.lockMode == DE_LOCK_FOLLOW) {
        de.lockMode = DE_LOCK_OFF;
    }
    DE_Mirror("demo_followName", "-");
    DE_Toast("FOLLOW   off%s%s", why ? "   " : "", why ? why : "");
    Com_Printf("^~^~^ DEMOFOLLOW off %s\n", why ? why : "");
}

static void FW_Start(int ent, int kind)
{
    char lb[96];
    if (!de.freecam) {
        DE_PlayerEye(de.camOrg, de.camAng);
        de.camAng[ROLL] = 0;
        de.freecam      = qtrue;
    }
    DE_TacticalOff();
    DE_SetDirector(qfalse);
    fw.ent      = ent;
    fw.kind     = kind;
    fw.impact   = qfalse;
    fw.lastSeen = de.demoTime;
    VectorClear(fw.vel);
    VectorClear(fw.dir);
    DE_FollowTarget(ent, de.demoTime, fw.last);
    VectorSubtract(de.camOrg, fw.last, fw.chaseOff);
    de.lockMode = DE_LOCK_FOLLOW; // a playing path aims at it too
    de.lockSlot = ent;
    FW_Label(ent, kind, lb, sizeof(lb));
    DE_Mirror("demo_followName", lb);
    DE_Toast("FOLLOW   %s   (%s)   Shift+Q stops", lb, kind == FWK_PROJECTILE ? "projectile cam" : kind == FWK_EXPLOSION ? "aim" : demo_followStyle->integer ? "chase" : "aim");
    Com_Printf("^~^~^ DEMOFOLLOW %d %s %s\n", ent, FW_KindName(kind), lb);
}

// the candidates in this snapshot, nearest the middle of the picture first
static int FW_Candidates(int *ents, int *kinds, int max)
{
    vec3_t fwd, d;
    float  score[256];
    int    n = 0, k, i, j, want = demo_followKinds->integer;

    AngleVectors(de.camAng, fwd, NULL, NULL);
    for (k = 0; k < cl.snap.numEntities && n < max && n < 256; k++) {
        const entityState_t *es = &cl.parseEntities[(cl.snap.parseEntitiesNum + k) & (MAX_PARSE_ENTITIES - 1)];
        int                  kind = FW_KindOf(es);
        float                len;
        if (kind < 0 || (want && kind != want)) {
            continue;
        }
        VectorSubtract(es->origin, de.camOrg, d);
        len = VectorNormalize(d);
        ents[n]  = es->number;
        kinds[n] = kind;
        score[n] = -DotProduct(d, fwd) + len * 0.00002f; // most in front, then nearer
        n++;
    }
    for (i = 0; i < n && ents[i] != cl.snap.ps.clientNum; i++) {
    }
    if (i == n && cl.snap.ps.clientNum >= 0 && (!want || want == FWK_SOLDIER) && n < max
        && !(cl.snap.ps.pm_flags & PMF_SPECTATING)) {
        VectorSubtract(cl.snap.ps.origin, de.camOrg, d); // the recorded player (not in the entity list)
        VectorNormalize(d);
        ents[n]  = cl.snap.ps.clientNum;
        kinds[n] = FWK_SOLDIER;
        score[n] = -DotProduct(d, fwd);
        n++;
    }
    for (i = 1; i < n; i++) { // insertion sort by score
        for (j = i; j > 0 && score[j] < score[j - 1]; j--) {
            float s = score[j];
            int   e = ents[j], q = kinds[j];
            score[j]     = score[j - 1];
            ents[j]      = ents[j - 1];
            kinds[j]     = kinds[j - 1];
            score[j - 1] = s;
            ents[j - 1]  = e;
            kinds[j - 1] = q;
        }
    }
    return n;
}

static void FW_Next(void)
{
    int ents[256], kinds[256], n, i, pick = 0;
    n = FW_Candidates(ents, kinds, 256);
    if (!n) {
        DE_Toast("FOLLOW   nothing to follow here (%s)", demo_followKinds->integer ? FW_KindName(demo_followKinds->integer) : "any kind");
        return;
    }
    for (i = 0; i < n; i++) {
        if (ents[i] == fw.ent) {
            pick = (i + 1) % n;
            break;
        }
    }
    FW_Start(ents[pick], kinds[pick]);
}

static qboolean FW_PickAt(float x, float y)
{
    int   ents[256], kinds[256], n, i, best = -1;
    float bd = 48.0f * cls.glconfig.vidHeight / 1080.0f;
    n = FW_Candidates(ents, kinds, 256);
    for (i = 0; i < n; i++) {
        vec3_t p;
        float  sx, sy, dd;
        if (!DE_FollowTarget(ents[i], de.demoTime, p) || !PE_Project(p, &sx, &sy)) {
            continue;
        }
        dd = sqrt((sx - x) * (sx - x) + (sy - y) * (sy - y));
        if (dd < bd) {
            bd   = dd;
            best = i;
        }
    }
    if (best < 0) {
        return qfalse;
    }
    FW_Start(ents[best], kinds[best]);
    return qtrue;
}

static void FW_Apply(float dtSec)
{
    vec3_t pos, d, ang, want;
    float  speed, dist;

    if (fw.ent < 0 || de.pathPlaying) {
        return;
    }
    if (DE_FollowTarget(fw.ent, de.demoTime, pos) && !fw.impact) {
        if (de.demoTime > fw.lastSeen + 1) {
            float  dtD = (float)((de.demoTime - fw.lastSeen) / 1000.0);
            vec3_t v;
            VectorSubtract(pos, fw.last, v);
            if (dtD > 0.0005f && VectorLength(v) < 2000.0f) {
                VectorScale(v, 1.0f / dtD, v);
                FW_Lerp(fw.vel, v, 0.25f, fw.vel); // smoothed
            }
        }
        VectorCopy(pos, fw.last);
        fw.lastSeen = de.demoTime;
    } else if (!fw.impact) {
        if (de.demoTime - fw.lastSeen > 150) {
            if (fw.kind == FWK_PROJECTILE) {
                fw.impact   = qtrue; // it burst: hold on the impact point
                fw.impactAt = de.demoTime;
                Com_Printf("^~^~^ DEMOFOLLOW impact %.0f %.0f %.0f\n", fw.last[0], fw.last[1], fw.last[2]);
            } else if (de.demoTime - fw.lastSeen > 3000) {
                FW_Stop("(the target is gone)");
                return;
            }
        }
        VectorCopy(fw.last, pos);
    } else {
        VectorCopy(fw.last, pos);
        if (de.demoTime - fw.impactAt > 3000 || de.demoTime < fw.impactAt - 100) {
            FW_Stop("(impact)");
            return;
        }
    }
    speed = VectorLength(fw.vel);
    if (speed > 30.0f) {
        vec3_t n;
        VectorScale(fw.vel, 1.0f / speed, n);
        FW_Lerp(fw.dir, n, 0.15f, fw.dir);
    }
    if (fw.kind != FWK_EXPLOSION && (fw.kind == FWK_PROJECTILE || demo_followStyle->integer)) {
        if (fw.kind == FWK_PROJECTILE && !fw.impact) {
            dist = 48.0f; // close behind, looking along the flight
            if (VectorLength(fw.dir) > 0.3f) {
                VectorMA(pos, -dist, fw.dir, want);
                want[2] += 10.0f;
            } else {
                VectorAdd(pos, fw.chaseOff, want);
            }
        } else if (fw.kind == FWK_PROJECTILE) {
            VectorCopy(de.camOrg, want); // the impact: stay, look at it
        } else {
            dist = demo_followDist->value > 40.0f ? demo_followDist->value : 40.0f;
            if (fw.kind == FWK_VEHICLE) {
                dist *= 2.2f;
            } else if (fw.kind == FWK_AIRCRAFT) {
                dist *= 5.0f; // [v1.10.62] a plane: well back, it covers ground fast
            }
            if (VectorLength(fw.dir) > 0.3f && speed > 30.0f) {
                vec3_t flat;
                VectorCopy(fw.dir, flat);
                flat[2] = 0;
                VectorNormalize(flat);
                VectorMA(pos, -dist, flat, want);
            } else {
                vec3_t off;
                VectorCopy(fw.chaseOff, off); // standing still: keep the side the camera is on
                off[2] = 0;
                if (VectorNormalize(off) < 1.0f) {
                    off[0] = 1;
                }
                VectorMA(pos, dist, off, want);
            }
            want[2] = pos[2] + dist * 0.35f;
        }
        // a wall between the target and the spot: the camera stays on the target's side of it (the
        // auto-director's recipe, DE_DirectorFrame)
        if (!fw.impact) {
            static vec3_t mins = {-6, -6, -6}, maxs = {6, 6, 6};
            trace_t       tr;
            vec3_t        from, d2;
            VectorCopy(pos, from);
            if (fw.kind != FWK_PROJECTILE) {
                from[2] += 8.0f;
            }
            CM_BoxTrace(&tr, from, want, mins, maxs, 0, CONTENTS_SOLID, qfalse);
            if (tr.fraction < 1.0f) {
                VectorSubtract(want, from, d2);
                VectorMA(from, tr.fraction * 0.85f, d2, want);
            }
        }
        // ease toward it (frame-rate independent); a projectile cam sticks tight
        {
            float f = 1.0f - expf(-dtSec * (fw.kind == FWK_PROJECTILE ? 30.0f : fw.kind == FWK_AIRCRAFT ? 12.0f : 6.0f));
            if (Distance(de.camOrg, want) > 1500.0f) {
                f = 1.0f;
            }
            FW_Lerp(de.camOrg, want, f, de.camOrg);
        }
        VectorSubtract(de.camOrg, pos, fw.chaseOff);
    }
    VectorSubtract(pos, de.camOrg, d);
    if (VectorLength(d) > 1.0f) {
        vectoangles(d, ang);
        de.camAng[PITCH] = AngleNormalize180(ang[PITCH]);
        de.camAng[YAW]   = AngleNormalize180(ang[YAW]);
    }
}

// the followed target's bracket in the picture (editing only: never in a render)
static void FW_DrawMarker(void)
{
    vec3_t p;
    float  x, y, s = cls.glconfig.vidHeight / 720.0f, r = 14.0f * s;
    vec4_t c = {1.0f, 0.86f, 0.52f, 0.9f};
    if (fw.ent < 0 || !de.freecam || CL_VideoRecording() || s_hudMode != 0 || !s_peView.valid || !PE_Project(fw.last, &x, &y)) {
        return;
    }
    (void)p;
    TL_Box(x - r, y - r, r * 0.6f, 2.0f * s, c);
    TL_Box(x - r, y - r, 2.0f * s, r * 0.6f, c);
    TL_Box(x + r - r * 0.6f, y - r, r * 0.6f, 2.0f * s, c);
    TL_Box(x + r - 2.0f * s, y - r, 2.0f * s, r * 0.6f, c);
    TL_Box(x - r, y + r - 2.0f * s, r * 0.6f, 2.0f * s, c);
    TL_Box(x - r, y + r - r * 0.6f, 2.0f * s, r * 0.6f, c);
    TL_Box(x + r - r * 0.6f, y + r - 2.0f * s, r * 0.6f, 2.0f * s, c);
    TL_Box(x + r - 2.0f * s, y + r - r * 0.6f, 2.0f * s, r * 0.6f, c);
    re.SetColor(NULL);
}

static qboolean FW_Key(int key, qboolean down)
{
    if (key != 'q' && key != 'Q') {
        return qfalse;
    }
    if (down) {
        if (keys[K_SHIFT].down) {
            FW_Stop(NULL);
        } else {
            FW_Next();
        }
    }
    return qtrue;
}

// demo_follow next | stop | <entity number> | style [aim|chase] | kinds [all|soldiers|vehicles|projectiles|aircraft|explosions]
static void FW_Follow_f(void)
{
    const char *a = Cmd_Argv(1);
    if (!DE_Ready()) {
        return;
    }
    if (!a[0] || !Q_stricmp(a, "next")) {
        FW_Next();
    } else if (!Q_stricmp(a, "stop") || !Q_stricmp(a, "off")) {
        FW_Stop(NULL);
    } else if (!Q_stricmp(a, "style")) {
        const char *b = Cmd_Argv(2);
        Cvar_Set("demo_followStyle", !b[0] ? (demo_followStyle->integer ? "0" : "1") : (!Q_stricmp(b, "chase") || !strcmp(b, "1")) ? "1" : "0");
        DE_Toast("FOLLOW STYLE   %s", demo_followStyle->integer ? "chase" : "aim");
    } else if (!Q_stricmp(a, "kinds")) {
        const char *b = Cmd_Argv(2);
        int         k = !b[0] ? (demo_followKinds->integer + 1) % FWK_NUM
                      : !Q_stricmpn(b, "sold", 4) ? 1 : !Q_stricmpn(b, "veh", 3) ? 2 : !Q_stricmpn(b, "proj", 4) ? 3
                      : !Q_stricmpn(b, "air", 3) || !Q_stricmpn(b, "plane", 5) ? 4 : !Q_stricmpn(b, "exp", 3) ? 5 : atoi(b);
        Cvar_Set("demo_followKinds", va("%d", (k < 0 || k >= FWK_NUM) ? 0 : k));
        DE_Toast("FOLLOW   %s", demo_followKinds->integer ? FW_KindName(demo_followKinds->integer) : "any kind");
    } else if (!Q_stricmp(a, "list")) {
        int ents[256], kinds[256], n = FW_Candidates(ents, kinds, 256), i;
        for (i = 0; i < n; i++) {
            char lb[96];
            FW_Label(ents[i], kinds[i], lb, sizeof(lb));
            Com_Printf("^~^~^ DEMOFOLLOW cand %d %s %s\n", ents[i], FW_KindName(kinds[i]), lb);
        }
    } else if (a[0] >= '0' && a[0] <= '9') {
        int      e = atoi(a), k, kind = FWK_SOLDIER;
        for (k = 0; k < cl.snap.numEntities; k++) {
            const entityState_t *es = &cl.parseEntities[(cl.snap.parseEntitiesNum + k) & (MAX_PARSE_ENTITIES - 1)];
            if (es->number == e) {
                kind = FW_KindOf(es) < 0 ? FWK_SOLDIER : FW_KindOf(es);
            }
        }
        FW_Start(e, kind);
    }
}

static void FW_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Camera", "Follow next target", "Q", DMK_ACTION, "demo_followName", "demo_follow next", 0, 0, 0, NULL},
        {"Camera", "Stop following", "Shift+Q", DMK_ACTION, NULL, "demo_follow stop", 0, 0, 0, NULL},
        {"Camera", "Follow style (0 aim / 1 chase)", "", DMK_VALUE, "demo_followStyle", NULL, 0, 1, 1, "%.0f"},
        {"Camera", "Follow kinds (all / soldiers / vehicles / shots / aircraft / explosions)", "", DMK_VALUE, "demo_followKinds", NULL, 0, 5, 1, "%.0f"},
        {"Camera", "Chase distance", "", DMK_VALUE, "demo_followDist", NULL, 60, 600, 20, "%.0f"},
    };
    int i;
    demo_followStyle = Cvar_Get("demo_followStyle", "0", CVAR_ARCHIVE);
    demo_followKinds = Cvar_Get("demo_followKinds", "0", CVAR_ARCHIVE);
    demo_followDist  = Cvar_Get("demo_followDist", "160", CVAR_ARCHIVE);
    Cvar_Get("demo_followName", "-", CVAR_ROM);
    Cmd_AddCommand("demo_follow", FW_Follow_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

/*
===========================================================================
HZM coop [v1.10.60] the death camera (bug-10392)

Watching through the recorded player's eyes (no free camera), the view stayed inside the corpse while he
was dead. Now, while the watched player (the recorded one, or demo_pov's) is dead, the editor's camera takes
over: pulled back from the body, a little above it, turning slowly around it, kept out of walls; on respawn
the view is his eyes again. It is worked out from the snapshot on screen, so seeking into or out of a death
does the right thing, and a render records it too. A downed (DBNO) player is alive: his own downed view
stays, as in the game. The free camera, a camera path, the director and the tactical view are untouched;
KP0 from the death camera starts the free camera where it is. demo_deathCam 0 turns it off.
===========================================================================
*/
static cvar_t *demo_deathCam;
static struct {
    qboolean active;
    double   since;   // demo ms the death camera started
    float    yaw0;
    vec3_t   body;
} dc;

static qboolean DC_Active(void)
{
    return dc.active;
}

static void DC_Reset(void)
{
    dc.active = qfalse;
}

static qboolean DC_WatchedDead(vec3_t body, float *yaw)
{
    playerState_t ps = cl.snap.ps;
    if (!cl.snap.valid) {
        return qfalse;
    }
    CL_FR_PovSnapshot(cl.snap.messageNum, &ps); // demo_pov's player, when one is watched
    if (ps.stats[STAT_HEALTH] > 0 || (ps.pm_flags & PMF_SPECTATING)) {
        return qfalse;
    }
    VectorCopy(ps.origin, body);
    *yaw = ps.viewangles[YAW];
    return qtrue;
}

static qboolean DC_Frame(void)
{
    vec3_t body, want, d, ang;
    float  yaw, t, dist, k;

    if (!demo_deathCam || !demo_deathCam->integer || de.freecam || s_tactical || !de.started
        || !DC_WatchedDead(body, &yaw)) {
        if (dc.active) {
            dc.active = qfalse;
            Com_Printf("^~^~^ DEMODEATHCAM off at %.1f s\n", DE_DisplayMs() / 1000.0);
        }
        return qfalse;
    }
    if (!dc.active || Distance(body, dc.body) > 256.0f || de.demoTime < dc.since) {
        dc.active = qtrue;
        dc.since  = de.demoTime;
        dc.yaw0   = yaw + 180.0f; // start behind where he was looking
        Com_Printf("^~^~^ DEMODEATHCAM on at %.1f s, body %.0f %.0f %.0f\n", DE_DisplayMs() / 1000.0, body[0], body[1],
                   body[2]);
    }
    VectorCopy(body, dc.body);
    t    = (float)((de.demoTime - dc.since) / 1000.0);
    k    = t < 0.8f ? t / 0.8f : 1.0f;
    k    = k * k * (3.0f - 2.0f * k); // eased pull-back
    dist = 40.0f + 150.0f * k;
    VectorSet(ang, 0, dc.yaw0 + t * 10.0f, 0);
    AngleVectors(ang, d, NULL, NULL);
    body[2] += 20.0f;
    VectorMA(body, -dist, d, want);
    want[2] += 30.0f + 50.0f * k;
    {
        static vec3_t mins = {-8, -8, -8}, maxs = {8, 8, 8};
        trace_t       tr;
        CM_BoxTrace(&tr, body, want, mins, maxs, 0, CONTENTS_SOLID, qfalse);
        if (tr.fraction < 1.0f) {
            vec3_t dd;
            VectorSubtract(want, body, dd);
            VectorMA(body, tr.fraction * 0.85f, dd, want);
        }
    }
    VectorCopy(want, de.camOrg);
    VectorSubtract(body, want, d);
    vectoangles(d, ang);
    de.camAng[PITCH] = AngleNormalize180(ang[PITCH]);
    de.camAng[YAW]   = AngleNormalize180(ang[YAW]);
    de.camAng[ROLL]  = 0;
    return qtrue;
}

static void DC_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Camera", "Death camera (when the player you watch dies)", "", DMK_TOGGLE, "demo_deathCam", NULL, 0, 0, 0, NULL},
    };
    demo_deathCam = Cvar_Get("demo_deathCam", "1", CVAR_ARCHIVE);
    CL_DemoMenu_Add(&items[0]);
    {
        // HZM coop [v1.10.62] handheld camera (DE_Handheld)
        static const demoMenuItem_t hh = {"Camera", "Handheld shake (0 off .. 1 heavy)", "'", DMK_VALUE, "demo_handheld", NULL, 0, 1, 0.1f, "%.1f"};
        demo_handheld = Cvar_Get("demo_handheld", "0", CVAR_ARCHIVE);
        CL_DemoMenu_Add(&hh);
    }
}

/*
===========================================================================
HZM coop [v1.10.62] speed ramps and bullet time

SPEED CURVE. Shift+8 puts a speed key at the moment on screen, with the speed set now (KP1 2 3 7 9, or demo_speed);
Shift+8 on a key takes it away. With keys, playback follows the curve through them - eased from one key's speed
to the next (in log space, so 1x -> 0.25x looks like an even slow-down), holding the first key's speed before it
and the last key's after it. demo_speedCurve 0 ignores them. Saved in demos/cameras/<demo>.spd with the marks.

BULLET TIME. 8 puts a bullet-time mark at the moment on screen (8 on a mark takes it away) and plays it there and
then. When playback - a render too - reaches a mark, the demo clock stands still for demo_bulletSec seconds of
screen time while the camera swings demo_bulletOrbit degrees around the action, then the clock runs on and the
camera is back where it was. The action is what the free camera is following (Q), else what a path aims at,
else the first solid thing in the middle of the picture (within 600 units).
Demo playback is local, so stopping the clock is safe: nothing else is told about it.
===========================================================================
*/
#define SB_MAX_KEYS 64
#define SB_MAX_BT 32
static cvar_t *demo_speedCurve, *demo_bulletSec, *demo_bulletOrbit;
static struct {
    char   base[MAX_QPATH];
    int    nk;
    int    kms[SB_MAX_KEYS];
    float  kspd[SB_MAX_KEYS];
    int    nb;
    int    bms[SB_MAX_BT];
    // a bullet time playing
    qboolean active;
    int      at;        // the mark (display ms)
    float    elapsed;   // seconds of screen time
    qboolean wasFree, wasPath;
    vec3_t   org0, ang0, focus;
    float    radius, yaw0, height;
    int      skipMs;    // just played this mark: do not stop on it again until the clock leaves it
} sb = {"", 0};

static const char *SB_Path(void)
{
    return va("demos/cameras/%s.spd", de.baseName);
}

static void SB_Save(void)
{
    fileHandle_t f;
    int          i;
    if (!de.baseName[0]) {
        return;
    }
    if (!sb.nk && !sb.nb && !FS_FileExists(SB_Path())) {
        return;
    }
    f = FS_FOpenFileWrite(SB_Path());
    if (!f) {
        return;
    }
    FS_Printf(f, "// HZM demo speed curve v1 - key <display_ms> <speed> / bullet <display_ms>\n");
    for (i = 0; i < sb.nk; i++) {
        FS_Printf(f, "key %d %g\n", sb.kms[i], sb.kspd[i]);
    }
    for (i = 0; i < sb.nb; i++) {
        FS_Printf(f, "bullet %d\n", sb.bms[i]);
    }
    FS_FCloseFile(f);
}

static void SB_SortKeys(void)
{
    int i, j;
    for (i = 1; i < sb.nk; i++) {
        for (j = i; j > 0 && sb.kms[j] < sb.kms[j - 1]; j--) {
            int   m = sb.kms[j];
            float s = sb.kspd[j];
            sb.kms[j]      = sb.kms[j - 1];
            sb.kspd[j]     = sb.kspd[j - 1];
            sb.kms[j - 1]  = m;
            sb.kspd[j - 1] = s;
        }
    }
    for (i = 1; i < sb.nb; i++) {
        for (j = i; j > 0 && sb.bms[j] < sb.bms[j - 1]; j--) {
            int m          = sb.bms[j];
            sb.bms[j]      = sb.bms[j - 1];
            sb.bms[j - 1]  = m;
        }
    }
}

static void SB_Frame(void)
{
    char *buf = NULL, *p, *tok;
    if (!clc.demoplaying || !de.started || !de.baseName[0] || !Q_stricmp(sb.base, de.baseName)) {
        return;
    }
    Q_strncpyz(sb.base, de.baseName, sizeof(sb.base));
    sb.nk = sb.nb = 0;
    sb.active     = qfalse;
    sb.skipMs     = -1;
    if (FS_ReadFile(SB_Path(), (void **)&buf) > 0 && buf) {
        p = buf;
        while (1) {
            tok = COM_ParseExt(&p, qtrue);
            if (!tok[0]) {
                break;
            }
            if (!Q_stricmp(tok, "key") && sb.nk < SB_MAX_KEYS) {
                sb.kms[sb.nk]  = atoi(COM_ParseExt(&p, qfalse));
                sb.kspd[sb.nk] = (float)atof(COM_ParseExt(&p, qfalse));
                if (sb.kspd[sb.nk] >= 0.02f && sb.kspd[sb.nk] <= 16.0f) {
                    sb.nk++;
                }
            } else if (!Q_stricmp(tok, "bullet") && sb.nb < SB_MAX_BT) {
                sb.bms[sb.nb++] = atoi(COM_ParseExt(&p, qfalse));
            }
            SkipRestOfLine(&p);
        }
        FS_FreeFile(buf);
        SB_SortKeys();
        if (sb.nk || sb.nb) {
            Com_Printf("Demo editor: %d speed key(s), %d bullet-time mark(s) (saved with the camera path)\n", sb.nk, sb.nb);
        }
    }
}

static double SB_Rate(void)
{
    double t;
    int    i;
    if (!demo_speedCurve || !demo_speedCurve->integer || sb.nk < 1 || !de.started) {
        return de.speed;
    }
    t = DE_DisplayMs();
    if (t <= sb.kms[0]) {
        return sb.kspd[0];
    }
    if (t >= sb.kms[sb.nk - 1]) {
        return sb.kspd[sb.nk - 1];
    }
    for (i = 0; i + 1 < sb.nk && t > sb.kms[i + 1]; i++) {
    }
    {
        double f = (t - sb.kms[i]) / (double)(sb.kms[i + 1] - sb.kms[i] > 0 ? sb.kms[i + 1] - sb.kms[i] : 1);
        f = f * f * (3.0 - 2.0 * f);
        return exp(log(sb.kspd[i]) + (log(sb.kspd[i + 1]) - log(sb.kspd[i])) * f);
    }
}

static int SB_Near(const int *ms, int n, int at, int tol)
{
    int i;
    for (i = 0; i < n; i++) {
        if (abs(ms[i] - at) <= tol) {
            return i;
        }
    }
    return -1;
}

static void SB_SpeedKey(void)
{
    int at = (int)DE_DisplayMs(), i = SB_Near(sb.kms, sb.nk, at, 150);
    char tb[32];
    DE_FmtTime(at / 1000.0f, tb, sizeof(tb));
    if (i >= 0) {
        memmove(&sb.kms[i], &sb.kms[i + 1], (sb.nk - i - 1) * sizeof(int));
        memmove(&sb.kspd[i], &sb.kspd[i + 1], (sb.nk - i - 1) * sizeof(float));
        sb.nk--;
        DE_Toast("SPEED KEY   removed at %s   (%d left)", tb, sb.nk);
    } else if (sb.nk < SB_MAX_KEYS) {
        sb.kms[sb.nk]  = at;
        sb.kspd[sb.nk] = de.speed < 0.02f ? 0.02f : de.speed;
        sb.nk++;
        SB_SortKeys();
        DE_Toast("SPEED KEY   %gx at %s   (%d keys - KP1 2 3 7 9 set the next key's speed)", floor(de.speed * 100.0f + 0.5f) / 100.0f, tb, sb.nk);
        if (demo_speedCurve && !demo_speedCurve->integer) {
            Cvar_Set("demo_speedCurve", "1");
        }
    }
    Com_Printf("^~^~^ DEMOSPEED keys %d\n", sb.nk);
    SB_Save();
}

// the thing bullet time swings around
static void SB_Focus(const vec3_t org, const vec3_t ang, vec3_t out)
{
    vec3_t        fwd, end;
    trace_t       tr;
    static vec3_t z = {0, 0, 0};
    if (fw.ent >= 0 && DE_FollowTarget(fw.ent, de.demoTime, out)) {
        out[2] += fw.kind == FWK_SOLDIER ? 40.0f : 0.0f;
        return;
    }
    if (de.lockMode == DE_LOCK_FOLLOW && DE_FollowTarget(de.lockSlot, de.demoTime, out)) {
        out[2] += 40.0f;
        return;
    }
    if (de.lockMode == DE_LOCK_POINT) {
        VectorCopy(de.lockPoint, out);
        return;
    }
    AngleVectors(ang, fwd, NULL, NULL);
    VectorMA(org, 600.0f, fwd, end);
    CM_BoxTrace(&tr, org, end, z, z, 0, CONTENTS_SOLID | CONTENTS_BODY, qfalse);
    if (tr.fraction < 1.0f && tr.fraction * 600.0f > 60.0f) {
        VectorMA(org, tr.fraction * 600.0f, fwd, out);
    } else {
        VectorMA(org, 250.0f, fwd, out);
    }
}

static qboolean SB_BulletActive(void)
{
    return sb.active;
}

static void SB_BulletStart(int at)
{
    vec3_t d;
    sb.wasFree = de.freecam;
    sb.wasPath = de.pathPlaying;
    if (de.freecam) {
        VectorCopy(de.camOrg, sb.org0);
        VectorCopy(de.camAng, sb.ang0);
    } else {
        DE_PlayerEye(sb.org0, sb.ang0);
        sb.ang0[ROLL] = 0;
    }
    SB_Focus(sb.org0, sb.ang0, sb.focus);
    VectorSubtract(sb.org0, sb.focus, d);
    sb.height = d[2];
    d[2]      = 0;
    sb.radius = VectorLength(d);
    if (sb.radius < 60.0f) {
        sb.radius = 60.0f;
    }
    sb.yaw0    = (float)RAD2DEG(atan2(d[1], d[0]));
    sb.active  = qtrue;
    sb.at      = at;
    sb.elapsed = 0;
    de.freecam = qtrue;
    Com_Printf("^~^~^ DEMOBULLET on at %.2f s, focus %.0f %.0f %.0f, radius %.0f\n", at / 1000.0, sb.focus[0], sb.focus[1], sb.focus[2], sb.radius);
}

static void SB_BulletEnd(void)
{
    sb.active = qfalse;
    sb.skipMs = sb.at;
    if (sb.wasFree) {
        VectorCopy(sb.org0, de.camOrg);
        VectorCopy(sb.ang0, de.camAng);
    } else {
        de.freecam = qfalse;
    }
    Com_Printf("^~^~^ DEMOBULLET off\n");
}

// qtrue: the clock stands still this frame (bullet time is playing)
static qboolean SB_BulletFrame(int dt)
{
    float len;
    if (!sb.active) {
        return qfalse;
    }
    len = demo_bulletSec ? demo_bulletSec->value : 3.0f;
    if (len < 0.5f) {
        len = 0.5f;
    }
    sb.elapsed += dt / 1000.0f;
    if (sb.elapsed >= len) {
        SB_BulletEnd();
        return qfalse;
    }
    return qtrue;
}

static void SB_BulletCheck(double before)
{
    double now = DE_DisplayMs();
    int    i;
    if (sb.active || sb.nb <= 0 || de.paused || now <= before) {
        return;
    }
    if (sb.skipMs >= 0 && (now < sb.skipMs - 50 || now > sb.skipMs + 500)) {
        sb.skipMs = -1; // the clock has left the last mark
    }
    for (i = 0; i < sb.nb; i++) {
        if (sb.bms[i] > before && sb.bms[i] <= now && sb.bms[i] != sb.skipMs) {
            de.demoTime -= now - sb.bms[i]; // stand exactly on the mark
            SB_BulletStart(sb.bms[i]);
            return;
        }
    }
}

static void SB_BulletCamera(void)
{
    float  len, f, yaw;
    vec3_t want, d, ang;
    if (!sb.active) {
        return;
    }
    if (fabs(DE_DisplayMs() - sb.at) > 250.0) {
        SB_BulletEnd(); // a seek away from the mark
        return;
    }
    len = demo_bulletSec ? demo_bulletSec->value : 3.0f;
    f   = sb.elapsed / (len > 0.5f ? len : 0.5f);
    f   = f < 0 ? 0 : (f > 1 ? 1 : f);
    f   = f * f * (3.0f - 2.0f * f);
    yaw = DEG2RAD(sb.yaw0 + (demo_bulletOrbit ? demo_bulletOrbit->value : 120.0f) * f);
    want[0] = sb.focus[0] + sb.radius * (float)cos(yaw);
    want[1] = sb.focus[1] + sb.radius * (float)sin(yaw);
    want[2] = sb.focus[2] + sb.height;
    {
        static vec3_t mins = {-6, -6, -6}, maxs = {6, 6, 6};
        trace_t       tr;
        vec3_t        dd;
        CM_BoxTrace(&tr, sb.focus, want, mins, maxs, 0, CONTENTS_SOLID, qfalse);
        if (tr.fraction < 1.0f) {
            VectorSubtract(want, sb.focus, dd);
            VectorMA(sb.focus, tr.fraction * 0.85f, dd, want);
        }
    }
    VectorCopy(want, de.camOrg);
    VectorSubtract(sb.focus, want, d);
    vectoangles(d, ang);
    de.camAng[PITCH] = AngleNormalize180(ang[PITCH]);
    de.camAng[YAW]   = AngleNormalize180(ang[YAW]);
    de.camAng[ROLL]  = 0;
    de.freecam       = qtrue;
}

static void SB_BulletMark(void)
{
    int  at = (int)DE_DisplayMs(), i = SB_Near(sb.bms, sb.nb, at, 150);
    char tb[32];
    DE_FmtTime(at / 1000.0f, tb, sizeof(tb));
    if (sb.active) {
        SB_BulletEnd();
        return;
    }
    if (i >= 0) {
        memmove(&sb.bms[i], &sb.bms[i + 1], (sb.nb - i - 1) * sizeof(int));
        sb.nb--;
        DE_Toast("BULLET TIME   mark removed at %s", tb);
    } else if (sb.nb < SB_MAX_BT) {
        sb.bms[sb.nb++] = at;
        SB_SortKeys();
        DE_Toast("BULLET TIME   at %s   (%.1f s, %.0f deg - 8 again here removes it)", tb, demo_bulletSec->value, demo_bulletOrbit->value);
        SB_BulletStart(at); // play it now
    }
    Com_Printf("^~^~^ DEMOBULLET marks %d\n", sb.nb);
    SB_Save();
}

static void SB_DrawTrack(const tlLayout_t *L)
{
    vec4_t key = {0.55f, 1.0f, 0.85f, 1.0f}, bt = {1.0f, 0.45f, 0.95f, 1.0f}, line = {0.55f, 1.0f, 0.85f, 0.45f};
    float  s = L->s, x, px = 0, py = 0;
    int    i;
    for (i = 0; i < sb.nk; i++) {
        // a speed key: a dot, higher the faster (0.1x at the track, 4x and up at the top)
        float h = (float)(log(sb.kspd[i] / 0.1) / log(40.0));
        h = h < 0 ? 0 : (h > 1 ? 1 : h);
        x = TL_MsToX(L, sb.kms[i]);
        TL_Box(x - 3.0f * s, L->ty - 6.0f * s - h * 16.0f * s, 6.0f * s, 6.0f * s, key);
        if (i > 0) {
            TL_Box(px, py, x - px, 1.0f * s, line);
        }
        px = x;
        py = L->ty - 3.0f * s - h * 16.0f * s;
    }
    for (i = 0; i < sb.nb; i++) {
        // a bullet-time mark: a tall magenta bar
        x = TL_MsToX(L, sb.bms[i]);
        TL_Box(x - 1.5f * s, L->ty - 22.0f * s, 3.0f * s, 30.0f * s, bt);
    }
}

static qboolean SB_Key(int key, qboolean down)
{
    if (key == '9') { // [v1.10.62] 9 = the newsreel look on / off, Shift+9 = a title card here
        if (down) {
            if (keys[K_SHIFT].down) {
                TL_CapEdOpen(-1);
                if (s_capEd.open && !s_capEd.len) {
                    Q_strncpyz(s_capEd.buf, "#", sizeof(s_capEd.buf));
                    s_capEd.len = s_capEd.cur = 1;
                }
                DE_Toast("TITLE CARD   type: TITLE|a line under it   (Enter keeps it)");
            } else {
                DE_SetFilter(r_ppFilterCv->integer == 11 ? 0 : 11);
                DE_Toast("LOOK   %s   (KP* / KP/ step through every look)", hzmFilterNames[r_ppFilterCv->integer >= 0 && r_ppFilterCv->integer <= HZM_NUM_FILTERS ? r_ppFilterCv->integer : 0]);
            }
        }
        return qtrue;
    }
    if (key == '\'') { // [v1.10.62] handheld camera: off, light, medium, heavy
        if (down) {
            float v = demo_handheld->value;
            v       = v < 0.15f ? 0.3f : v < 0.45f ? 0.6f : v < 0.8f ? 1.0f : 0.0f;
            Cvar_Set("demo_handheld", va("%.1f", v));
            DE_Toast("HANDHELD   %s", v <= 0.0f ? "off" : v < 0.45f ? "light" : v < 0.8f ? "medium" : "heavy");
        }
        return qtrue;
    }
    if (key == '-') { // [v1.10.62] split screen
        if (down) {
            Cbuf_ExecuteText(EXEC_NOW, "demo_split next\n");
        }
        return qtrue;
    }
    if (key == '=') { // [v1.10.62] trails / heatmap
        if (down) {
            Cbuf_ExecuteText(EXEC_NOW, "demo_trails next\n");
        }
        return qtrue;
    }
    if (key == ';') { // [v1.10.62] the telestrator
        if (down) {
            Cbuf_ExecuteText(EXEC_NOW, keys[K_SHIFT].down ? "demo_draw undo\n" : "demo_draw\n");
        }
        return qtrue;
    }
    if (key != '8') {
        return qfalse;
    }
    if (down) {
        if (keys[K_SHIFT].down) {
            SB_SpeedKey();
        } else {
            SB_BulletMark();
        }
    }
    return qtrue;
}

// demo_speedkey [add|del|clear|list]   demo_bullet [add|del|clear|list|now]
static void SB_SpeedKey_f(void)
{
    const char *a = Cmd_Argv(1);
    int         i;
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "clear")) {
        sb.nk = 0;
        SB_Save();
        DE_Toast("SPEED KEYS   cleared");
    } else if (!Q_stricmp(a, "list")) {
        for (i = 0; i < sb.nk; i++) {
            Com_Printf("^~^~^ DEMOSPEED key %d %.2f s %gx\n", i, sb.kms[i] / 1000.0, sb.kspd[i]);
        }
    } else {
        SB_SpeedKey();
    }
}

static void SB_Bullet_f(void)
{
    const char *a = Cmd_Argv(1);
    int         i;
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "clear")) {
        sb.nb = 0;
        SB_Save();
        DE_Toast("BULLET TIME   marks cleared");
    } else if (!Q_stricmp(a, "list")) {
        for (i = 0; i < sb.nb; i++) {
            Com_Printf("^~^~^ DEMOBULLET mark %d %.2f s\n", i, sb.bms[i] / 1000.0);
        }
    } else if (!Q_stricmp(a, "now")) {
        if (!sb.active) {
            SB_BulletStart((int)DE_DisplayMs());
        }
    } else {
        SB_BulletMark();
    }
}

static void SB_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Playback", "Bullet time here (freeze + orbit)", "8", DMK_ACTION, NULL, "demo_bullet", 0, 0, 0, NULL},
        {"Playback", "Bullet time length (s)", "", DMK_VALUE, "demo_bulletSec", NULL, 1, 8, 0.5f, "%.1f"},
        {"Playback", "Bullet time swing (degrees)", "", DMK_VALUE, "demo_bulletOrbit", NULL, -360, 360, 30, "%.0f"},
        {"Playback", "Speed key here (current speed)", "Shift+8", DMK_ACTION, NULL, "demo_speedkey", 0, 0, 0, NULL},
        {"Playback", "Speed curve", "", DMK_TOGGLE, "demo_speedCurve", NULL, 0, 0, 0, NULL},
        {"Playback", "Clear speed keys", "", DMK_ACTION, NULL, "demo_speedkey clear", 0, 0, 0, NULL},
        {"Playback", "Clear bullet-time marks", "", DMK_ACTION, NULL, "demo_bullet clear", 0, 0, 0, NULL},
        {"Picture", "Newsreel look (Newsreel 1944)", "9", DMK_ACTION, NULL, "filter 11", 0, 0, 0, NULL},
        {"Timeline", "Add title card (newsreel)", "Shift+9", DMK_ACTION, NULL, "demo_caption card", 0, 0, 0, NULL},
    };
    int i;
    demo_speedCurve  = Cvar_Get("demo_speedCurve", "1", CVAR_ARCHIVE);
    demo_bulletSec   = Cvar_Get("demo_bulletSec", "3", CVAR_ARCHIVE);
    demo_bulletOrbit = Cvar_Get("demo_bulletOrbit", "120", CVAR_ARCHIVE);
    Cmd_AddCommand("demo_speedkey", SB_SpeedKey_f);
    Cmd_AddCommand("demo_bullet", SB_Bullet_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

/*
===========================================================================
HZM coop [v1.10.62] telestrator

; turns drawing on (the demo pauses, the cursor comes up) and off. On the picture: drag with the left button for an
arrow, with the right button for a circle; a click (no drag) puts a label there - type it in the caption box, Enter
keeps it. Shift+; takes the last drawing back. Each drawing belongs to the moment it was made and shows from there
for demo_drawSec seconds, in renders too (screen-relative, so any render size). Saved per demo in
demos/cameras/<demo>.tel. demo_draw clear takes them all away.
===========================================================================
*/
#define TS_MAX 96
enum { TSK_ARROW, TSK_CIRCLE, TSK_LABEL };
typedef struct {
    int   ms, dur, kind;
    float x0, y0, x1, y1; // fractions of the screen
    char  text[48];
} tsItem_t;
static cvar_t *demo_drawSec;
static struct {
    char     base[MAX_QPATH];
    tsItem_t it[TS_MAX];
    int      n;
    qboolean draw, wasPaused;
    int      btn;           // 0 none, K_MOUSE1 / K_MOUSE2 held
    float    sx, sy;        // where the drag started (pixels)
    qboolean label;         // the caption box is typing a label
    float    lx, ly;
} ts;

static qboolean TS_DrawMode(void)
{
    return ts.draw;
}

static const char *TS_Path(void)
{
    return va("demos/cameras/%s.tel", de.baseName);
}

static void TS_Save(void)
{
    fileHandle_t f;
    int          i;
    if (!de.baseName[0] || (!ts.n && !FS_FileExists(TS_Path()))) {
        return;
    }
    f = FS_FOpenFileWrite(TS_Path());
    if (!f) {
        return;
    }
    FS_Printf(f, "// HZM demo telestrator v1 - <kind 0 arrow 1 circle 2 label> <ms> <dur> <x0> <y0> <x1> <y1> [label text]\n");
    for (i = 0; i < ts.n; i++) {
        const tsItem_t *t = &ts.it[i];
        FS_Printf(f, "%d %d %d %.4f %.4f %.4f %.4f %s\n", t->kind, t->ms, t->dur, t->x0, t->y0, t->x1, t->y1, t->kind == TSK_LABEL ? t->text : "");
    }
    FS_FCloseFile(f);
}

static void TS_Frame(void)
{
    char *buf = NULL, *p;
    if (!clc.demoplaying || !de.started || !de.baseName[0] || !Q_stricmp(ts.base, de.baseName)) {
        return;
    }
    Q_strncpyz(ts.base, de.baseName, sizeof(ts.base));
    ts.n    = 0;
    ts.draw = qfalse;
    if (FS_ReadFile(TS_Path(), (void **)&buf) > 0 && buf) {
        p = buf;
        while (*p && ts.n < TS_MAX) {
            char     line[160];
            int      k = 0;
            tsItem_t t;
            while (*p && *p != '\n' && k < (int)sizeof(line) - 1) {
                line[k++] = *p++;
            }
            line[k] = 0;
            if (*p == '\n') {
                p++;
            }
            if (line[0] == '/' || !line[0]) {
                continue;
            }
            Com_Memset(&t, 0, sizeof(t));
            if (sscanf(line, "%d %d %d %f %f %f %f", &t.kind, &t.ms, &t.dur, &t.x0, &t.y0, &t.x1, &t.y1) == 7 && t.kind >= 0 && t.kind <= TSK_LABEL) {
                if (t.kind == TSK_LABEL) {
                    const char *q = line;
                    int         w;
                    for (w = 0; w < 7 && *q; w++) { // past the seven numbers
                        while (*q == ' ') {
                            q++;
                        }
                        while (*q && *q != ' ') {
                            q++;
                        }
                    }
                    while (*q == ' ') {
                        q++;
                    }
                    Q_strncpyz(t.text, q, sizeof(t.text));
                    k = (int)strlen(t.text);
                    while (k > 0 && (t.text[k - 1] == '\r' || t.text[k - 1] == ' ')) {
                        t.text[--k] = 0;
                    }
                }
                ts.it[ts.n++] = t;
            }
        }
        FS_FreeFile(buf);
        if (ts.n) {
            Com_Printf("Demo editor: %d telestrator drawing(s)\n", ts.n);
        }
    }
}

static void TS_Add(int kind, float x0, float y0, float x1, float y1, const char *text)
{
    tsItem_t *t;
    float     W = (float)cls.glconfig.vidWidth, H = (float)cls.glconfig.vidHeight;
    if (ts.n >= TS_MAX) {
        DE_Toast("DRAW   full (%d drawings) - Shift+; takes one back", TS_MAX);
        return;
    }
    t       = &ts.it[ts.n++];
    t->kind = kind;
    t->ms   = (int)DE_DisplayMs();
    t->dur  = (int)((demo_drawSec ? demo_drawSec->value : 4.0f) * 1000.0f);
    t->x0   = x0 / W;
    t->y0   = y0 / H;
    t->x1   = x1 / W;
    t->y1   = y1 / H;
    Q_strncpyz(t->text, text ? text : "", sizeof(t->text));
    Com_Printf("^~^~^ DEMODRAW %s at %.2f s (%d)\n", kind == TSK_ARROW ? "arrow" : kind == TSK_CIRCLE ? "circle" : "label", t->ms / 1000.0, ts.n);
    TS_Save();
}

static qboolean TS_LabelPending(void)
{
    return ts.label;
}

static void TS_LabelDone(const char *text)
{
    ts.label = qfalse;
    if (text && text[0]) {
        TS_Add(TSK_LABEL, ts.lx, ts.ly, ts.lx, ts.ly, text);
    }
}

static qboolean TS_Mouse(int key, qboolean down)
{
    tlLayout_t L;
    if (!ts.draw || (key != K_MOUSE1 && key != K_MOUSE2)) {
        return qfalse;
    }
    if (down) {
        TL_Layout(&L);
        if (tlc.y >= L.py) {
            return qfalse; // on the timeline panel: the timeline's
        }
        ts.btn = key;
        ts.sx  = tlc.x;
        ts.sy  = tlc.y;
        return qtrue;
    }
    if (ts.btn != key) {
        return qfalse;
    }
    ts.btn = 0;
    {
        float dx = tlc.x - ts.sx, dy = tlc.y - ts.sy, d = sqrtf(dx * dx + dy * dy);
        if (d < 6.0f) {
            ts.label = qtrue; // a click: a label here
            ts.lx    = ts.sx;
            ts.ly    = ts.sy;
            TL_CapEdOpen(-1);
            DE_Toast("DRAW   type the label, Enter keeps it");
        } else {
            TS_Add(key == K_MOUSE1 ? TSK_ARROW : TSK_CIRCLE, ts.sx, ts.sy, tlc.x, tlc.y, NULL);
        }
    }
    return qtrue;
}

// a thick line out of small squares (a dark edge first): TL_Box draws only upright boxes
static void TS_Line(float x0, float y0, float x1, float y1, float w, const float *c, const float *edge)
{
    float d = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)), t;
    int   n = (int)(d / (w * 0.4f)) + 1, i, pass;
    for (pass = 0; pass < 2; pass++) {
        float ww = pass ? w : w + 3.0f;
        for (i = 0; i <= n; i++) {
            t = (float)i / n;
            TL_Box(x0 + (x1 - x0) * t - ww * 0.5f, y0 + (y1 - y0) * t - ww * 0.5f, ww, ww, pass ? c : edge);
        }
    }
}

static void TS_DrawOne(const tsItem_t *t, float a, float W, float H)
{
    vec4_t c = {1.0f, 0.86f, 0.20f, a}, edge = {0.0f, 0.0f, 0.0f, 0.75f * a};
    float  k = H / 720.0f, w = 4.0f * k;
    float  x0 = t->x0 * W, y0 = t->y0 * H, x1 = t->x1 * W, y1 = t->y1 * H;
    if (t->kind == TSK_ARROW) {
        float dx = x1 - x0, dy = y1 - y0, d = sqrtf(dx * dx + dy * dy), hx, hy, h = 22.0f * k;
        if (d < 1.0f) {
            return;
        }
        dx /= d;
        dy /= d;
        TS_Line(x0, y0, x1, y1, w, c, edge);
        // the head: two strokes back from the tip, 30 degrees off the shaft
        hx = -dx * 0.866f - dy * 0.5f;
        hy = -dy * 0.866f + dx * 0.5f;
        TS_Line(x1, y1, x1 + hx * h, y1 + hy * h, w, c, edge);
        hx = -dx * 0.866f + dy * 0.5f;
        hy = -dy * 0.866f - dx * 0.5f;
        TS_Line(x1, y1, x1 + hx * h, y1 + hy * h, w, c, edge);
    } else if (t->kind == TSK_CIRCLE) {
        float r = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)), px = x0 + r, py = y0;
        int   i, n = (int)(r * 0.25f) + 24;
        for (i = 1; i <= n; i++) {
            float an = (float)i / n * 2.0f * (float)M_PI, nx = x0 + r * cosf(an), ny = y0 + r * sinf(an);
            TS_Line(px, py, nx, ny, w, c, edge);
            px = nx;
            py = ny;
        }
    } else {
        vec4_t bg = {0.02f, 0.02f, 0.03f, 0.70f * a};
        float  sc = 1.3f * k, tw = TL_TextW(t->text, sc);
        TL_Box(x0 - 8.0f * k, y0 - 6.0f * k, tw + 16.0f * k, 30.0f * k, bg);
        TL_Box(x0 - 8.0f * k, y0 + 22.0f * k, tw + 16.0f * k, 2.0f * k, c);
        TL_Text(t->text, x0, y0, sc, c);
    }
}

static void TS_Draw(void)
{
    float W = (float)cls.glconfig.vidWidth, H = (float)cls.glconfig.vidHeight, ox, oy;
    int   i, now = (int)DE_DisplayMs();
    if (CL_DemoRender_TileOrigin(&ox, &oy, &W, &H)) {
        s_2dOx = ox;
        s_2dOy = oy;
    }
    for (i = 0; i < ts.n; i++) {
        const tsItem_t *t = &ts.it[i];
        float           a = 1.0f;
        if (now < t->ms - 50 || now >= t->ms + t->dur) {
            continue;
        }
        if (t->ms + t->dur - now < 300) {
            a = (t->ms + t->dur - now) / 300.0f;
        }
        TS_DrawOne(t, a, W, H);
    }
    // the stroke being dragged
    if (ts.draw && ts.btn && !CL_VideoRecording()) {
        tsItem_t p;
        Com_Memset(&p, 0, sizeof(p));
        p.kind = ts.btn == K_MOUSE1 ? TSK_ARROW : TSK_CIRCLE;
        p.x0   = ts.sx / W;
        p.y0   = ts.sy / H;
        p.x1   = tlc.x / W;
        p.y1   = tlc.y / H;
        TS_DrawOne(&p, 0.7f, W, H);
    }
    if (ts.draw && !CL_VideoRecording()) {
        vec4_t g = {1.0f, 0.86f, 0.20f, 0.95f};
        float  k = H / 720.0f;
        TL_Text("DRAW   left drag: arrow   right drag: circle   click: label   Shift+; undo   ; done", 20.0f * k, 18.0f * k, 0.8f * k, g);
    }
    re.SetColor(NULL);
    s_2dOx = s_2dOy = 0;
}

// demo_draw [on|off] | undo | clear | list
static void TS_Draw_f(void)
{
    const char *a = Cmd_Argv(1);
    if (!DE_Ready()) {
        return;
    }
    if (!Q_stricmp(a, "undo")) {
        if (ts.n > 0) {
            ts.n--;
            TS_Save();
            DE_Toast("DRAW   took the last drawing back (%d left)", ts.n);
        }
    } else if (!Q_stricmp(a, "clear")) {
        ts.n = 0;
        TS_Save();
        DE_Toast("DRAW   all drawings cleared");
    } else if (!Q_stricmp(a, "list")) {
        int i;
        for (i = 0; i < ts.n; i++) {
            Com_Printf("^~^~^ DEMODRAW item %d kind %d %.2f s %.3f %.3f %.3f %.3f %s\n", i, ts.it[i].kind, ts.it[i].ms / 1000.0,
                       ts.it[i].x0, ts.it[i].y0, ts.it[i].x1, ts.it[i].y1, ts.it[i].text);
        }
    } else if (!Q_stricmp(a, "arrow") || !Q_stricmp(a, "circle") || !Q_stricmp(a, "label")) {
        // test aid: demo_draw arrow|circle|label <x0> <y0> <x1> <y1> [text] (fractions of the screen)
        float W = (float)cls.glconfig.vidWidth, H = (float)cls.glconfig.vidHeight;
        TS_Add(!Q_stricmp(a, "arrow") ? TSK_ARROW : !Q_stricmp(a, "circle") ? TSK_CIRCLE : TSK_LABEL,
               (float)atof(Cmd_Argv(2)) * W, (float)atof(Cmd_Argv(3)) * H, (float)atof(Cmd_Argv(4)) * W, (float)atof(Cmd_Argv(5)) * H, Cmd_ArgsFrom(6));
    } else {
        qboolean on = !Q_stricmp(a, "on") ? qtrue : !Q_stricmp(a, "off") ? qfalse : !ts.draw;
        if (on == ts.draw) {
            return;
        }
        ts.draw = on;
        ts.btn  = 0;
        if (on) {
            ts.wasPaused = de.paused;
            de.paused    = qtrue;
            if (CL_DemoMenu_IsOpen()) {
                CL_DemoMenu_Toggle();
            }
            DE_Toast("DRAW   on - left drag: arrow, right drag: circle, click: label   ( ; when done)");
        } else {
            de.paused = ts.wasPaused;
            DE_Toast("DRAW   off   (%d drawings)", ts.n);
        }
        Com_Printf("^~^~^ DEMODRAW mode %d\n", ts.draw);
    }
}

static void TS_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Timeline", "Draw on the picture (telestrator)", ";", DMK_ACTION, NULL, "demo_draw", 0, 0, 0, NULL},
        {"Timeline", "Take the last drawing back", "Shift+;", DMK_ACTION, NULL, "demo_draw undo", 0, 0, 0, NULL},
        {"Timeline", "Drawing length (s)", "", DMK_VALUE, "demo_drawSec", NULL, 1, 15, 0.5f, "%.1f"},
        {"Timeline", "Clear all drawings", "", DMK_ACTION, NULL, "demo_draw clear", 0, 0, 0, NULL},
    };
    int i;
    demo_drawSec = Cvar_Get("demo_drawSec", "4", CVAR_ARCHIVE);
    Cmd_AddCommand("demo_draw", TS_Draw_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

/*
===========================================================================
HZM coop [v1.10.62] trails and heatmap

= steps through off, trails, heatmap. The timeline's scan of the demo file (it reads every snapshot once) notes where
each player is every 400 ms of the demo - the recorded player, and everyone else the demo carries (a server
recording carries them all). TRAILS draws each player's path on this level up to the moment on screen, a colour per
player, the last 20 seconds bright and the rest faint, with a dot where he is now. HEATMAP colours the ground where
the players spent their time on this level (the whole level, blue a little -> red a lot). Drawn over the picture,
so through walls too: it is a map overlay. In renders too, except the tiled (4K / vertical) presets.
===========================================================================
*/
#define TR_MAXP 32
#define TR_MAXPTS 4096
#define TR_STEP_MS 400
#define TR_CELL 96.0f
typedef struct {
    float org[3];
    int   ms;
    byte  seg;
} trPt_t;
static cvar_t *demo_trails;
static struct {
    int    client[TR_MAXP]; // client number per track (-1 none)
    int    n[TR_MAXP];
    int    lastMs[TR_MAXP];
    trPt_t pt[TR_MAXP][TR_MAXPTS];
} tr;

static void TR_Reset(void)
{
    int i;
    for (i = 0; i < TR_MAXP; i++) {
        tr.client[i] = -1;
        tr.n[i]      = 0;
        tr.lastMs[i] = -100000;
    }
}

static int TR_Track(int client)
{
    int i, freeAt = -1;
    for (i = 0; i < TR_MAXP; i++) {
        if (tr.client[i] == client) {
            return i;
        }
        if (tr.client[i] < 0 && freeAt < 0) {
            freeAt = i;
        }
    }
    if (freeAt >= 0) {
        tr.client[freeAt] = client;
        tr.n[freeAt]      = 0;
        tr.lastMs[freeAt] = -100000;
    }
    return freeAt;
}

static void TR_Add(int client, const vec3_t org)
{
    int k;
    if (client < 0 || client >= MAX_CLIENTS || tl.curMs < 0 || tl.numSeg <= 0) {
        return;
    }
    k = TR_Track(client);
    if (k < 0 || tr.n[k] >= TR_MAXPTS || tl.curMs - tr.lastMs[k] < TR_STEP_MS) {
        return;
    }
    VectorCopy(org, tr.pt[k][tr.n[k]].org);
    tr.pt[k][tr.n[k]].ms  = tl.curMs;
    tr.pt[k][tr.n[k]].seg = (byte)(tl.numSeg - 1);
    tr.n[k]++;
    tr.lastMs[k] = tl.curMs;
}

static void TR_Sample(int slot)
{
    int i;
    if (!(tl.ps[slot].pm_flags & PMF_SPECTATING) && tl.ps[slot].stats[STAT_HEALTH] > 0) {
        TR_Add(tl.ps[slot].clientNum, tl.ps[slot].origin);
    }
    for (i = 0; i < tl.sn[slot].num; i++) {
        const entityState_t *es = &tl.ents[(tl.sn[slot].first + i) & (MAX_PARSE_ENTITIES - 1)];
        if (es->eType == ET_PLAYER && es->number < MAX_CLIENTS && !(es->eFlags & EF_DEAD)) {
            TR_Add(es->number, es->origin);
        }
    }
}

static void TR_Colour(int track, float a, vec4_t out)
{
    static const float pal[8][3] = {{1.0f, 0.80f, 0.25f}, {0.40f, 0.80f, 1.0f}, {0.55f, 1.0f, 0.45f}, {1.0f, 0.45f, 0.85f},
                                    {1.0f, 0.55f, 0.30f}, {0.70f, 0.60f, 1.0f}, {0.30f, 1.0f, 0.85f}, {1.0f, 1.0f, 0.55f}};
    out[0] = pal[track & 7][0];
    out[1] = pal[track & 7][1];
    out[2] = pal[track & 7][2];
    out[3] = a;
}

static void TR_Draw(void)
{
    int   mode = demo_trails ? demo_trails->integer : 0, now, seg, k, i;
    float s, ox, oy, W, H;
    if (mode <= 0 || !CL_DemoEd_Enabled() || clc.state != CA_ACTIVE || !de.started || CL_DemoMenu_IsOpen() || !s_peView.valid
        || cls.framecount - s_peView.frame > 1 || CL_DemoRender_TileOrigin(&ox, &oy, &W, &H)) {
        return;
    }
    now = (int)DE_DisplayMs();
    seg = de.segIndex;
    s   = cls.glconfig.vidHeight / 720.0f;
    if (mode == 1) {
        for (k = 0; k < TR_MAXP; k++) {
            float  px = 0, py = 0;
            int    have = 0, last = -1;
            vec4_t c, e = {0, 0, 0, 0.5f};
            for (i = 0; i < tr.n[k]; i++) {
                const trPt_t *p = &tr.pt[k][i];
                float         x, y, a;
                vec3_t        o;
                if (p->seg != seg || p->ms > now) {
                    have = 0;
                    continue;
                }
                VectorCopy(p->org, o);
                o[2] += 8.0f; // just off the ground
                if (!PE_Project(o, &x, &y)) {
                    have = 0;
                    continue;
                }
                if (have) {
                    float dx = x - px, dy = y - py, len = sqrtf(dx * dx + dy * dy);
                    a = now - p->ms < 20000 ? 0.95f : 0.30f;
                    TR_Colour(k, a, c);
                    if (len < 400.0f * s) { // a long jump on screen is a respawn: no line
                        int n = (int)(len / (3.0f * s)) + 1, j;
                        for (j = 0; j <= n; j++) {
                            float t = (float)j / n;
                            TL_Box(px + dx * t - 1.5f * s, py + dy * t - 1.5f * s, 3.0f * s, 3.0f * s, c);
                        }
                    }
                }
                px   = x;
                py   = y;
                have = 1;
                last = i;
            }
            if (last >= 0 && now - tr.pt[k][last].ms < 1500) { // where he is now
                TR_Colour(k, 1.0f, c);
                TL_Box(px - 6.0f * s, py - 6.0f * s, 12.0f * s, 12.0f * s, e);
                TL_Box(px - 4.5f * s, py - 4.5f * s, 9.0f * s, 9.0f * s, c);
            }
        }
    } else {
        // heatmap: count the samples of this level per ground cell
        static int   cx[2048], cy[2048], cnt[2048];
        static float cz[2048];
        int          nc = 0, maxc = 1;
        for (k = 0; k < TR_MAXP; k++) {
            for (i = 0; i < tr.n[k]; i++) {
                const trPt_t *p = &tr.pt[k][i];
                int           gx, gy, j;
                if (p->seg != seg) {
                    continue;
                }
                gx = (int)floor(p->org[0] / TR_CELL);
                gy = (int)floor(p->org[1] / TR_CELL);
                for (j = 0; j < nc && (cx[j] != gx || cy[j] != gy); j++) {
                }
                if (j == nc) {
                    if (nc >= 2048) {
                        continue;
                    }
                    cx[nc]  = gx;
                    cy[nc]  = gy;
                    cnt[nc] = 0;
                    cz[nc]  = p->org[2];
                    nc++;
                }
                cnt[j]++;
                if (cnt[j] > maxc) {
                    maxc = cnt[j];
                }
            }
        }
        for (i = 0; i < nc; i++) {
            vec3_t a, b;
            float  x0, y0, x1, y1, f = (float)cnt[i] / maxc, sz;
            vec4_t c;
            a[0] = (cx[i] + 0.5f) * TR_CELL;
            a[1] = (cy[i] + 0.5f) * TR_CELL;
            a[2] = cz[i] + 4.0f;
            VectorCopy(a, b);
            b[0] += TR_CELL * 0.5f;
            if (!PE_Project(a, &x0, &y0) || !PE_Project(b, &x1, &y1)) {
                continue;
            }
            sz = fabsf(x1 - x0) * 1.6f + 2.0f;
            if (sz > 160.0f * s) {
                sz = 160.0f * s;
            }
            f    = sqrtf(f);
            c[0] = f < 0.5f ? 0.2f + f * 1.2f : 1.0f;
            c[1] = f < 0.5f ? 0.4f + f * 0.8f : 1.6f - f * 1.4f;
            c[2] = f < 0.5f ? 1.0f - f * 1.4f : 0.15f;
            c[3] = 0.20f + 0.35f * f;
            TL_Box(x0 - sz * 0.5f, y0 - sz * 0.5f, sz, sz, c);
        }
    }
    re.SetColor(NULL);
}

static void TR_Trails_f(void)
{
    const char *a = Cmd_Argv(1);
    int         m = !a[0] || !Q_stricmp(a, "next") ? (demo_trails->integer + 1) % 3 : !Q_stricmp(a, "trails") ? 1 : !Q_stricmp(a, "heat") || !Q_stricmp(a, "heatmap") ? 2 : atoi(a);
    int         k, pts = 0, players = 0;
    Cvar_Set("demo_trails", va("%d", m < 0 || m > 2 ? 0 : m));
    DE_Mirror("demo_trailsName", demo_trails->integer == 1 ? "trails" : demo_trails->integer == 2 ? "heatmap" : "off");
    for (k = 0; k < TR_MAXP; k++) {
        pts += tr.n[k];
        players += tr.n[k] > 0;
    }
    DE_Toast("%s   (%d players, %d positions%s)", demo_trails->integer == 1 ? "TRAILS" : demo_trails->integer == 2 ? "HEATMAP" : "TRAILS   off", players, pts,
             tl.done ? "" : " - the scan is still reading the demo");
    Com_Printf("^~^~^ DEMOTRAILS mode %d players %d points %d\n", demo_trails->integer, players, pts);
}

static void TR_Init(void)
{
    static const demoMenuItem_t item = {"Overlays", "Trails / heatmap (off / trails / heat)", "=", DMK_ACTION, "demo_trailsName", "demo_trails next", 0, 0, 0, NULL};
    demo_trails = Cvar_Get("demo_trails", "0", 0);
    Cvar_Get("demo_trailsName", "off", CVAR_ROM);
    Cmd_AddCommand("demo_trails", TR_Trails_f);
    CL_DemoMenu_Add(&item);
    TR_Reset();
}

/*
===========================================================================
HZM coop [v1.10.62] auto highlight reel

The timeline's scan already finds multi-kills and destroyed vehicles. It now also marks, for the recorded player:
  - a HEADSHOT kill: the server's headshot cue (the coop_hsCue command it sends him, sentient.cpp) by a kill
  - a LONG SHOT: the enemy who fell was more than demo_reelLongShot units away (1600 = about 40 m)
  - an AIRCRAFT brought down: a plane's wreck appearing (the Stukas, the C-47s)
Shift+C cuts the best of them - multi-kills, aircraft, vehicles, long shots, headshots, up to demo_reelMax - into
clips (3 s before to 2.5 s after each), puts them in the montage editor in order with crossfades and music (the
music bed if one is picked, else the first game track) and opens it: R there renders the reel.
===========================================================================
*/
#define AR_MAX 12
static cvar_t *demo_reelMax, *demo_reelLongShot;
static struct {
    int   hsMs;            // the last headshot cue (display ms)
    int   hsKillMs;        // a kill the cue counted (no kill confirmation came with it)
    qboolean inCue;
    int   deathMs;         // the last enemy death and how far it was
    float deathDist;
    // a reel being cut
    int   state, n, i, phase, t0, backMs, saveIn, saveOut;
    int   in[AR_MAX], out[AR_MAX];
    char  name[AR_MAX][MAX_QPATH];
    char  label[AR_MAX][64];
} ar = {-100000, -100000, -100000};

static void AR_Upgrade(tlMark_t *m, int score, const char *what)
{
    if (!m || m->kind != TLM_PKILL) {
        return;
    }
    if (score > m->score) {
        m->score = score;
    }
    if (!Q_stricmp(m->label, "Kill")) {
        Q_strncpyz(m->label, what, sizeof(m->label));
    } else if (!strstr(m->label, what)) {
        Q_strcat(m->label, sizeof(m->label), va(", %s", what));
    }
}

static tlMark_t *AR_LastKill(int within)
{
    int i;
    for (i = tl.numMark - 1; i >= 0 && i >= tl.numMark - 8; i--) {
        if (tl.mark[i].kind == TLM_PKILL && tl.mark[i].ms >= 0 && tl.curMs - tl.mark[i].ms <= within) {
            return &tl.mark[i];
        }
    }
    return NULL;
}

static void AR_NoteHeadshot(void)
{
    tlMark_t *m = AR_LastKill(800);
    ar.hsMs     = tl.curMs;
    Com_Printf("^~^~^ DEMOREEL headshot cue at %.2f s%s\n", tl.curMs / 1000.0, m ? "" : " (counted as a kill)");
    if (m) {
        AR_Upgrade(m, 6, "Headshot"); // the kill was confirmed first
        return;
    }
    // no kill confirmation with it (a scripted overkill, a server that sends none): the cue is the kill
    ar.inCue = qtrue;
    TL_NoteKill(0);
    ar.inCue    = qfalse;
    ar.hsKillMs = tl.curMs;
}

// a kill confirmation right after the cue counted it: the same kill
static qboolean AR_KillCounted(void)
{
    return (!ar.inCue && tl.curMs >= ar.hsKillMs && tl.curMs - ar.hsKillMs <= 800) ? qtrue : qfalse;
}

static void AR_NoteEnemyDeath(float dist)
{
    float lim = demo_reelLongShot ? demo_reelLongShot->value : 1600.0f;
    ar.deathMs   = tl.curMs;
    ar.deathDist = dist;
    if (dist >= lim) {
        AR_Upgrade(AR_LastKill(600), 7, va("Long shot (%.0f m)", dist * 0.0254f));
    }
}

static void AR_NoteKillMark(tlMark_t *m)
{
    float lim = demo_reelLongShot ? demo_reelLongShot->value : 1600.0f;
    if (tl.curMs >= ar.hsMs && tl.curMs - ar.hsMs <= 800) {
        AR_Upgrade(m, 6, "Headshot");
    }
    if (tl.curMs >= ar.deathMs && tl.curMs - ar.deathMs <= 600 && ar.deathDist >= lim) {
        AR_Upgrade(m, 7, va("Long shot (%.0f m)", ar.deathDist * 0.0254f));
    }
}

static int AR_SegEnd(int ms)
{
    int k;
    for (k = 0; k + 1 < tl.numSeg; k++) {
        if (ms < tl.segStart[k + 1]) {
            return tl.segStart[k + 1] - 200;
        }
    }
    return TL_TotalMs();
}

static int AR_SegStart(int ms)
{
    int k, s = 0;
    for (k = 0; k < tl.numSeg; k++) {
        if (tl.segStart[k] <= ms) {
            s = tl.segStart[k];
        }
    }
    return s;
}

static void AR_Start(void)
{
    int         idx[TL_MAX_MARK], n = 0, i, j, want;
    const char *b;
    if (!DE_Ready()) {
        return;
    }
    if (ar.state) {
        DE_Toast("HIGHLIGHT REEL   already cutting (%d of %d)", ar.i + 1, ar.n);
        return;
    }
    if (!tl.done) {
        DE_Toast("HIGHLIGHT REEL   the timeline is still reading the demo - a moment");
        return;
    }
    if (CL_VideoRecording() || s_cut.job) {
        DE_Toast("HIGHLIGHT REEL   wait for the render / clip save to finish");
        return;
    }
    for (i = 0; i < tl.numMark; i++) {
        const tlMark_t *m = &tl.mark[i];
        if (m->ms < 0 || m->score < 6 || (m->kind != TLM_PKILL && m->kind != TLM_MULTI && m->kind != TLM_VEH)) {
            continue;
        }
        idx[n++] = i;
    }
    // best first (ties: earlier first)
    for (i = 1; i < n; i++) {
        for (j = i; j > 0; j--) {
            const tlMark_t *a = &tl.mark[idx[j]], *c = &tl.mark[idx[j - 1]];
            if (a->score > c->score || (a->score == c->score && a->ms < c->ms)) {
                int t      = idx[j];
                idx[j]     = idx[j - 1];
                idx[j - 1] = t;
            } else {
                break;
            }
        }
    }
    want = demo_reelMax ? demo_reelMax->integer : 6;
    want = want < 1 ? 1 : (want > AR_MAX ? AR_MAX : want);
    ar.n = 0;
    for (i = 0; i < n && ar.n < want; i++) {
        const tlMark_t *m = &tl.mark[idx[i]];
        int             in = m->ms - 3000, out = (m->ms2 > m->ms ? m->ms2 : m->ms) + 2500, k, ss = AR_SegStart(m->ms), se = AR_SegEnd(m->ms);
        qboolean        dup = qfalse;
        in  = in < ss + 100 ? ss + 100 : in;
        out = out > se ? se : out;
        if (out - in < 1500) {
            continue;
        }
        for (k = 0; k < ar.n; k++) {
            if (in < ar.out[k] && out > ar.in[k]) { // overlaps one already in: it is in that clip
                dup = qtrue;
                break;
            }
        }
        if (dup) {
            continue;
        }
        ar.in[ar.n]  = in;
        ar.out[ar.n] = out;
        Q_strncpyz(ar.label[ar.n], m->label, sizeof(ar.label[0]));
        ar.n++;
    }
    if (!ar.n) {
        DE_Toast("HIGHLIGHT REEL   no highlights in this demo (multi-kills, headshots, long shots, vehicles, aircraft)");
        Com_Printf("^~^~^ DEMOREEL none (marks %d)\n", tl.numMark);
        return;
    }
    // in demo order
    for (i = 1; i < ar.n; i++) {
        for (j = i; j > 0 && ar.in[j] < ar.in[j - 1]; j--) {
            int  t;
            char l[64];
            t             = ar.in[j];
            ar.in[j]      = ar.in[j - 1];
            ar.in[j - 1]  = t;
            t             = ar.out[j];
            ar.out[j]     = ar.out[j - 1];
            ar.out[j - 1] = t;
            Q_strncpyz(l, ar.label[j], sizeof(l));
            Q_strncpyz(ar.label[j], ar.label[j - 1], sizeof(l));
            Q_strncpyz(ar.label[j - 1], l, sizeof(l));
        }
    }
    b = strrchr(de.baseName, '/');
    b = b ? b + 1 : de.baseName;
    for (i = 0; i < ar.n; i++) {
        int k;
        for (k = 1; k < 1000; k++) {
            Com_sprintf(ar.name[i], sizeof(ar.name[0]), "%s_hl%d", b, k);
            if (!FS_FileExists(va("demos/%s.dm_%d", ar.name[i], com_protocol->integer))) {
                break;
            }
        }
        // the names must also differ from each other before any is written
        for (j = 0; j < i; j++) {
            if (!Q_stricmp(ar.name[i], ar.name[j])) {
                Com_sprintf(ar.name[i], sizeof(ar.name[0]), "%s_hl%d", b, k + i);
            }
        }
        Com_Printf("^~^~^ DEMOREEL clip %d %s %.1f - %.1f s  %s\n", i + 1, ar.name[i], ar.in[i] / 1000.0, ar.out[i] / 1000.0, ar.label[i]);
    }
    ar.backMs  = (int)DE_DisplayMs();
    ar.saveIn  = s_cut.in;
    ar.saveOut = s_cut.out;
    ar.state   = 1;
    ar.i       = 0;
    ar.phase   = 0;
    Cbuf_ExecuteText(EXEC_NOW, "demo_montage clear\n");
    DE_Toast("HIGHLIGHT REEL   cutting %d highlights...", ar.n);
}

static void AR_Finish(qboolean ok)
{
    int i;
    ar.state  = 0;
    s_cut.in  = ar.saveIn;
    s_cut.out = ar.saveOut;
    if (!ok) {
        DE_Toast("HIGHLIGHT REEL   stopped");
        return;
    }
    for (i = 1; i < ar.n; i++) {
        Cbuf_ExecuteText(EXEC_NOW, va("demo_montage trans %d cross\n", i));
    }
    {
        const char *mus = Cvar_VariableString("demo_musicBed");
        Cbuf_ExecuteText(EXEC_NOW, mus[0] ? va("demo_montage music %s\n", mus) : "demo_montage music next\n");
    }
    TL_Seek(ar.backMs, "reel");
    if (!CL_DemoMontage_Open()) {
        Cbuf_ExecuteText(EXEC_NOW, "demo_montage open\n");
    }
    DE_Toast("HIGHLIGHT REEL   %d clips in the montage - R renders it", ar.n);
    Com_Printf("^~^~^ DEMOREEL done %d\n", ar.n);
}

static void AR_Frame(void)
{
    if (!ar.state) {
        return;
    }
    if (CL_VideoRecording() || !clc.demoplaying) {
        AR_Finish(qfalse);
        return;
    }
    if (ar.phase == 0) {
        if (s_cut.job) {
            return;
        }
        s_cut.in  = ar.in[ar.i];
        s_cut.out = ar.out[ar.i];
        TL_ClipSave(ar.name[ar.i]);
        ar.phase = 1;
        ar.t0    = Sys_Milliseconds();
        return;
    }
    if (s_cut.job && Sys_Milliseconds() - ar.t0 < 90000) {
        return; // still seeking / writing
    }
    if (FS_FileExists(va("demos/%s.dm_%d", ar.name[ar.i], com_protocol->integer))) {
        Cbuf_ExecuteText(EXEC_NOW, va("demo_montage add %s\n", ar.name[ar.i]));
    } else {
        Com_Printf("^1Demo editor: highlight %d (%s) could not be saved\n", ar.i + 1, ar.name[ar.i]);
    }
    ar.i++;
    ar.phase = 0;
    if (ar.i >= ar.n) {
        AR_Finish(qtrue);
    }
}

static void AR_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Montage", "Auto highlight reel (build it)", "Shift+C", DMK_ACTION, NULL, "demo_autoreel", 0, 0, 0, NULL},
        {"Montage", "Highlight reel: most clips", "", DMK_VALUE, "demo_reelMax", NULL, 1, AR_MAX, 1, "%.0f"},
    };
    int i;
    demo_reelMax      = Cvar_Get("demo_reelMax", "6", CVAR_ARCHIVE);
    demo_reelLongShot = Cvar_Get("demo_reelLongShot", "1600", CVAR_ARCHIVE);
    Cmd_AddCommand("demo_autoreel", AR_Start);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

// demo_render_go: start a render of the marked range (or of the whole demo from its start) - demo_gif uses it
static void DE_RenderGo_f(void)
{
    if (!DE_Ready() || CL_VideoRecording()) {
        return;
    }
    if (s_cut.in >= 0 && s_cut.out > s_cut.in) {
        Cvar_Set("demo_renderRange", "1");
        Cbuf_AddText("video\n");
    } else {
        TL_Seek(0, "render");
        Cbuf_AddText("video\n");
    }
    Com_Printf("^~^~^ DEMORENDER go %d %d\n", s_cut.in, s_cut.out);
}

static void PE_Init(void)
{
    static const demoMenuItem_t items[] = {
        {"Path", "Show path (free camera)", "V", DMK_TOGGLE, "demo_pathShow", NULL, 0, 0, 0, NULL},
        {"Path", "Select next waypoint", "N", DMK_ACTION, "demo_wpSelNow", "demo_wp next", 0, 0, 0, NULL},
        {"Path", "Select previous waypoint", "Shift+N", DMK_ACTION, NULL, "demo_wp prev", 0, 0, 0, NULL},
        {"Path", "Move waypoint to camera", "Enter", DMK_ACTION, NULL, "demo_wp move", 0, 0, 0, NULL},
        {"Path", "Move + retime to now", "Shift+Enter", DMK_ACTION, NULL, "demo_wp retime", 0, 0, 0, NULL},
        {"Path", "Delete waypoint", "Del", DMK_ACTION, NULL, "demo_wp delete", 0, 0, 0, NULL},
        {"Path", "Undo (path, clips, captions)", "U / Ctrl+Z", DMK_ACTION, "demo_undoNow", "demo_undo", 0, 0, 0, NULL},
        {"Path", "Redo", "Shift+U / Ctrl+Y", DMK_ACTION, NULL, "demo_redo", 0, 0, 0, NULL},
    };
    int i;
    demo_pathShow = Cvar_Get("demo_pathShow", "1", CVAR_ARCHIVE);
    Cvar_Get("demo_wpSelNow", "-", CVAR_ROM);
    Cvar_Get("demo_undoNow", "0 / 0", CVAR_ROM);
    Cmd_AddCommand("demo_wp", PE_Wp_f);
    Cmd_AddCommand("demo_render_go", DE_RenderGo_f); // [v1.10.59] demo_gif
    Cmd_AddCommand("demo_undo", PE_Undo_f);
    Cmd_AddCommand("demo_redo", PE_Redo_f);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

// HZM coop [bug-10540] how recordings are named, from the F1 menu (Timeline) and the console
static void TL_RecNames_f(void)
{
    Com_Printf("^3Recordings never overwrite each other:\n"
               "  F9 while hosting  -> demos/srv_<map>_<date>_<time>  (the whole map)\n"
               "  F9 on another server -> demos/lastclip  (what you saw)\n"
               "  record <name>     -> demos/<name>  (<name>_2, _3 ... if it is taken)\n"
               "  Film Room: select a film and rename it.\n"
               "This demo: %s\n", Cvar_VariableString("demo_fileName"));
    DE_Toast("F9 = srv_<map>_<date>   record <name> = your own name   rename in the Film Room");
}

static void TL_CutInit(void)
{
    static const demoMenuItem_t items[] = {
        {"Timeline", "Recording names (F9 = srv_<map>_<date>, record <name>)", "", DMK_ACTION, "demo_fileName", "demo_recnames", 0, 0, 0, NULL},
        {"Timeline", "Mark in", "[", DMK_ACTION, "demo_clipIn", "demo_clip in", 0, 0, 0, NULL},
        {"Timeline", "Mark out", "]", DMK_ACTION, "demo_clipOut", "demo_clip out", 0, 0, 0, NULL},
        {"Timeline", "Save clip", "\\", DMK_ACTION, "demo_clipRange", "demo_clip save", 0, 0, 0, NULL},
        {"Timeline", "Render range only", "", DMK_TOGGLE, "demo_renderRange", NULL, 0, 0, 0, NULL},
        {"Timeline", "Add caption", "Y", DMK_ACTION, NULL, "demo_caption new", 0, 0, 0, NULL},
        {"Timeline", "Caption length", "", DMK_VALUE, "demo_captionLen", "demo_caption len", 1.0f, 20.0f, 0.5f,
         "%.1f s"},
    };
    int i;
    demo_renderRange = Cvar_Get("demo_renderRange", "0", CVAR_ARCHIVE);
    demo_captionLen  = Cvar_Get("demo_captionLen", "4", CVAR_ARCHIVE);
    Cvar_Get("demo_clipIn", "-", CVAR_ROM);
    Cvar_Get("demo_clipOut", "-", CVAR_ROM);
    Cvar_Get("demo_clipRange", "-", CVAR_ROM);
    Cmd_AddCommand("demo_clip", TL_Clip_f);
    Cmd_AddCommand("demo_caption", TL_Caption_f);
    Cmd_AddCommand("demo_recnames", TL_RecNames_f);
    Cvar_Get("demo_fileName", "", CVAR_ROM);
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++) {
        CL_DemoMenu_Add(&items[i]);
    }
}

void CL_DemoEd_Init(void)
{
    TL_CutInit(); // HZM coop [v1.10.57] trim + captions
    demo_editor      = Cvar_Get("demo_editor", "1", CVAR_ARCHIVE);
    demo_fov         = Cvar_Get("demo_fov", "90", CVAR_ARCHIVE);
    demo_camSpeed    = Cvar_Get("demo_camSpeed", "320", CVAR_ARCHIVE);
    demo_pathSegTime = Cvar_Get("demo_pathSegTime", "2", CVAR_ARCHIVE);
    demo_cam         = Cvar_Get("demo_cam", "", CVAR_ROM);
    demo_hud         = Cvar_Get("demo_hud", "0", CVAR_ROM);
    demo_playing     = Cvar_Get("demo_playing", "0", CVAR_ROM);
    r_ppFilterCv     = Cvar_Get("r_ppFilter", "0", 0);
    demo_status      = Cvar_Get("demo_status", "", CVAR_ROM);
    demo_timeline    = Cvar_Get("demo_timeline", "1", CVAR_ARCHIVE); // the bar along the bottom (full HUD only)
    demo_tlDump      = Cvar_Get("demo_tlDump", "0", 0);
    Cvar_Get("demo_startPaused", "0", 0); // 1: a demo starts paused on its first frame              // print every server command the scan reads

    Cmd_AddCommand("demo_seek", DE_Seek_f);
    Cmd_AddCommand("demo_seekby", DE_SeekBy_f);
    Cmd_AddCommand("demo_step", DE_Step_f);
    Cmd_AddCommand("demo_pause", DE_Pause_f);
    Cmd_AddCommand("demo_speed", DE_Speed_f);
    Cmd_AddCommand("demo_camera", DE_Camera_f);
    Cmd_AddCommand("demo_waypoint", DE_Waypoint_f);
    Cmd_AddCommand("demo_path", DE_Path_f);
    Cmd_AddCommand("demo_camera_clear", DE_CameraClear_f);
    Cmd_AddCommand("demo_hidehud", DE_HideHud_f);
    Cmd_AddCommand("demo_names", DE_Names_f);
    Cmd_AddCommand("demo_setname", DE_SetName_f);
    Cmd_AddCommand("cleanhud", DE_CleanHud_f);
    Cmd_AddCommand("filter", DE_Filter_f);
    Cmd_AddCommand("demo_tactical", DE_Tactical_f); // HZM coop [film room]
    Cmd_AddCommand("demo_tlcursor", TL_Cursor_f);
    // clean shot (H) and letterbox bars (L): demo_letterbox 0 = off, else the picture's aspect (1 = 2.39)
    Cvar_Get("demo_letterbox", "0", CVAR_ARCHIVE);
    Cmd_AddCommand("demo_clean", DE_Clean_f);
    Cmd_AddCommand("demo_letterbox_toggle", DE_LetterboxToggle_f);
    Cmd_AddCommand("demo_reel", TL_Reel_f);
    Cmd_AddCommand("demo_mark", TL_Mark_f);

    DE_Init57(); // HZM coop [v1.10.57] zoom / tilt, director, overlays, the menu lines
    PE_Init();   // HZM coop [v1.10.59] path editing + undo (after DE_Init57: its lines follow the Path ones)
    TH_Init();   // HZM coop [v1.10.59] timeline hover preview
    WX_Init();   // HZM coop [v1.10.59] weather / time of day
    ST_Init();   // HZM coop [v1.10.59] stats overlay / end card
    FW_Init();   // HZM coop [v1.10.59] follow anything
    DC_Init();   // HZM coop [v1.10.60] the death camera
    SB_Init();   // HZM coop [v1.10.62] speed ramps + bullet time
    TS_Init();   // HZM coop [v1.10.62] the telestrator
    TR_Init();   // HZM coop [v1.10.62] trails / heatmap
    AR_Init();   // HZM coop [v1.10.62] the auto highlight reel
    CL_DemoEd_Reset();
}
