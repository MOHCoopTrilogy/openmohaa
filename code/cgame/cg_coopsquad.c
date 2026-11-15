/*
===========================================================================
HZM coop [user 2026-11-15, "All"] SQUAD COMMANDS - the client half. Server half: coop_mod/squadcmd.scr.

The original (European Assault, 1_11 "Their Dying Breath"): the partisan leader hands the player three squadmates,
who follow; holding L3 sends them to the aimed point, Recall brings them back; green stars on the compass mark them
and a star turns grey when its man dies. Ours:

  INPUT   +coopsquad / -coopsquad (default N, Options > Controls "Squad: Send (hold) / Recall (tap)"). HOLD the key
          SQ_HOLD_MS and the squad is sent the moment the hold is long enough (feedback while the key is still down);
          a TAP recalls. Both go up the name bus as " ,sqs" / " ,sqr" (player.scr bus 54 -> squadcmd.scr): no
          game.dll change, works for the host and every joiner alike (the bus is the client's own userinfo).
          "coopsquad s|r" is the same pair as a plain command, for the Tab wheel's ability page (the pad's way in).
          Coop sessions only (coop_isCoopSession): MP never parses the bus, so the tokens would just sit in the name.
  STARS   coop_sqStars, published by the server to each player for HIS squadmates only (the co-op split):
          "ent:state:x:y,..." (state 1 alive, 2 down, 0 dead) or "none". Drawn on the top compass bar
          (cg_drawtools.cpp CG_CompassBarSquad): a live man in this snapshot is placed from his entity, anyone
          else from the published point (refreshed once a second). Grey = dead, amber = down.
  MARKER  coop_sqMark "x:y:z" or "none": the point this player sent his squad to. A small green star with the
          range in metres, drawn while the order stands (recall or reassignment clears it).

Both cvars travel by stufftext (TRAPS T8): unquoted, one statement, no ';' - and every coop_* cvar is
server-writable. Lossy, so the server re-sends every few seconds; the parse below accepts any garbage as "none".
===========================================================================
*/

#include "cg_local.h"

#define SQ_HOLD_MS 350 // a press held this long is a SEND; shorter is a RECALL
#define SQ_MAX     16

static int       s_sqDown, s_sqT0, s_sqSent;
static int       s_sqStarMod = -1, s_sqMarkMod = -1;
static int       s_sqN;
static int       s_sqEnt[SQ_MAX], s_sqSt[SQ_MAX];
static float     s_sqPos[SQ_MAX][2];
static qboolean  s_sqMarkOn;
static vec3_t    s_sqMark;
static int       s_sqMarkT;
static cvar_t   *s_cvStars, *s_cvMark, *s_cvSess;
static qhandle_t s_hWhite;

static void CG_SquadParse(void);

static void CG_SquadCvars(void)
{
    if (!s_cvStars) {
        s_cvStars = cgi.Cvar_Get("coop_sqStars", "none", 0);
        s_cvMark  = cgi.Cvar_Get("coop_sqMark", "none", 0);
        s_cvSess  = cgi.Cvar_Get("coop_isCoopSession", "0", 0);
    }
}

static void CG_SquadSend(char c)
{
    CG_SquadCvars();
    if (!s_cvSess->integer) {
        return;
    }
    cgi.Cmd_Execute(EXEC_APPEND, va("append name ,sq%c\n", c));
    if (cgi.Cvar_Get("coop_sqDebug", "0", 0)->integer) {
        cgi.Printf("^~^~^ SQCL %s t=%d held=%d\n", c == 's' ? "send" : "recall", cg.time, cg.time - s_sqT0);
    }
}

void CG_CoopSquadDown_f(void)
{
    if (s_sqDown) {
        return; // a second key bound to the same command
    }
    s_sqDown = 1;
    s_sqT0   = cg.time;
    s_sqSent = 0;
}

void CG_CoopSquadUp_f(void)
{
    if (!s_sqDown) {
        return;
    }
    s_sqDown = 0;
    if (s_sqSent) {
        return;
    }
    // released before any frame saw the threshold (a low frame rate): judge by the time held
    CG_SquadSend((cg.time - s_sqT0 >= SQ_HOLD_MS) ? 's' : 'r');
}

// "coopsquad s" / "coopsquad r" - the wheel's slices
void CG_CoopSquad_f(void)
{
    const char *a = cgi.Argv(1);

    if (a[0] == 't') {
        CG_SquadParse();
        a = s_sqMarkOn ? "r" : "s"; // the wheel's one slice: recall a standing order, else send
    }
    if (a[0] == 's' || a[0] == 'r') {
        s_sqT0 = cg.time;
        CG_SquadSend(a[0]);
    }
}

// the wheel's Squad slice: how many of my squadmates are up (0 = unusable: no squad, or not a coop session)
int CG_CoopSquadWheelCount(void)
{
    int i, n = 0;

    CG_SquadParse();
    if (!s_cvSess->integer) {
        return 0;
    }
    for (i = 0; i < s_sqN; i++) {
        if (s_sqSt[i] == 1) {
            n++;
        }
    }
    return n;
}

qboolean CG_CoopSquadOrdered(void)
{
    CG_SquadParse();
    return s_sqMarkOn;
}

static void CG_SquadParse(void)
{
    const char *s;
    int         n = 0;

    CG_SquadCvars();
    if (s_cvStars->modificationCount != s_sqStarMod) {
        s_sqStarMod = s_cvStars->modificationCount;
        s           = s_cvStars->string;
        while (*s && n < SQ_MAX) {
            int   e, st;
            float x, y;
            if (sscanf(s, "%d:%d:%f:%f", &e, &st, &x, &y) != 4) {
                break;
            }
            s_sqEnt[n]    = e;
            s_sqSt[n]     = st;
            s_sqPos[n][0] = x;
            s_sqPos[n][1] = y;
            n++;
            s = strchr(s, ',');
            if (!s) {
                break;
            }
            s++;
        }
        s_sqN = n;
    }
    if (s_cvMark->modificationCount != s_sqMarkMod) {
        vec3_t   p;
        qboolean on;
        s_sqMarkMod = s_cvMark->modificationCount;
        on          = (sscanf(s_cvMark->string, "%f:%f:%f", &p[0], &p[1], &p[2]) == 3);
        if (on && (!s_sqMarkOn || VectorCompare(p, s_sqMark) == 0)) {
            s_sqMarkT = cg.time; // a new order: the marker pops in again
        }
        if (on) {
            VectorCopy(p, s_sqMark);
        }
        s_sqMarkOn = on;
    }
}

// squadmate i for the compass bar: world x/y and state (1 alive, 2 down, 0 dead). qfalse past the end.
qboolean CG_CoopSquadStar(int i, float *x, float *y, int *state)
{
    int e;

    if (i < 0 || i >= s_sqN) {
        return qfalse;
    }
    e      = s_sqEnt[i];
    *state = s_sqSt[i];
    *x     = s_sqPos[i][0];
    *y     = s_sqPos[i][1];
    if (*state != 0 && e > 0 && e < MAX_GENTITIES && cg_entities[e].currentValid) {
        *x = cg_entities[e].lerpOrigin[0];
        *y = cg_entities[e].lerpOrigin[1];
    }
    return qtrue;
}

int CG_CoopSquadStarCount(void)
{
    CG_SquadParse();
    return s_sqN;
}

/*
A five-point star, point up, as one quad per pixel row (there is no polygon primitive in cg_public.h - the compass
bar draws every marker this way). cx/cy = centre, rad = outer radius, all in real pixels. Spans are cropped to
[lo, hi] (the compass bar's ends). grow widens every span and adds rows: the dark rim drawn under the fill.
*/
void CG_CoopSquadStarShape(float cx, float cy, float rad, float lo, float hi, float grow)
{
    float vx[10], vy[10];
    int   i, r, top, bot;

    if (!s_hWhite) {
        s_hWhite = cgi.R_RegisterShaderNoMip("*white");
    }
    for (i = 0; i < 10; i++) {
        float a  = (float)M_PI * 0.5f + (float)i * ((float)M_PI / 5.0f);
        float rr = (i & 1) ? rad * 0.45f : rad;
        rr += grow;
        vx[i] = cx + rr * (float)cos(a);
        vy[i] = cy - rr * (float)sin(a);
    }
    top = (int)floor(cy - rad - grow);
    bot = (int)ceil(cy + rad * 0.81f + grow);
    for (r = top; r <= bot; r++) {
        float yc = (float)r + 0.5f;
        float xs[10];
        int   n = 0, k, j;
        for (i = 0; i < 10; i++) {
            int   i2 = (i + 1) % 10;
            float y0 = vy[i], y1 = vy[i2];
            if ((y0 <= yc && y1 > yc) || (y1 <= yc && y0 > yc)) {
                xs[n++] = vx[i] + (yc - y0) * (vx[i2] - vx[i]) / (y1 - y0);
            }
        }
        for (k = 1; k < n; k++) {
            float t = xs[k];
            for (j = k - 1; j >= 0 && xs[j] > t; j--) {
                xs[j + 1] = xs[j];
            }
            xs[j + 1] = t;
        }
        for (k = 0; k + 1 < n; k += 2) {
            float x0 = xs[k], x1 = xs[k + 1];
            if (x0 < lo) {
                x0 = lo;
            }
            if (x1 > hi) {
                x1 = hi;
            }
            if (x1 - x0 >= 0.5f) {
                cgi.R_DrawStretchPic(floor(x0 + 0.5f), (float)r, (float)floor(x1 - x0 + 0.5f) > 1.0f ? (float)floor(x1 - x0 + 0.5f) : 1.0f, 1.0f, 0, 0, 1, 1, s_hWhite);
            }
        }
    }
}

static qboolean CG_SquadProject(const vec3_t p, float *sx, float *sy)
{
    vec3_t d;
    float  x, y, z, tx, ty;

    VectorSubtract(p, cg.refdef.vieworg, d);
    z = DotProduct(d, cg.refdef.viewaxis[0]);
    if (z < 8.0f) {
        return qfalse;
    }
    x  = DotProduct(d, cg.refdef.viewaxis[1]);
    y  = DotProduct(d, cg.refdef.viewaxis[2]);
    tx = (float)tan(DEG2RAD((cg.refdef.fov_x > 1.0f ? cg.refdef.fov_x : 90.0f) * 0.5f));
    ty = (float)tan(DEG2RAD((cg.refdef.fov_y > 1.0f ? cg.refdef.fov_y : 73.0f) * 0.5f));
    *sx = cg.refdef.x + cg.refdef.width * 0.5f * (1.0f - x / (z * tx));
    *sy = cg.refdef.y + cg.refdef.height * 0.5f * (1.0f - y / (z * ty));
    return qtrue;
}

static void CG_SquadText(const char *txt, float cx, float y, float px, const vec4_t col)
{
    fontheader_t *font = cgs.media.hudDrawFont;
    vec2_t        k;
    vec4_t        sh;
    float         w, x;

    if (!font || !font->sgl[0] || font->sgl[0]->height <= 0.0f) {
        return;
    }
    k[0] = k[1] = px / font->sgl[0]->height;
    w           = (float)cgi.UI_FontStringWidth(font, txt, -1) * k[0];
    x           = (float)floor(cx - w * 0.5f + 0.5f);
    y           = (float)floor(y + 0.5f);
    sh[0] = sh[1] = sh[2] = 0.0f;
    sh[3]                 = col[3] * 0.85f;
    cgi.R_SetColor(sh);
    cgi.R_DrawString(font, txt, (x + 1.0f) / k[0], (y + 1.0f) / k[1], -1, k);
    cgi.R_SetColor(col);
    cgi.R_DrawString(font, txt, x / k[0], y / k[1], -1, k);
}

/*
Every frame from CG_Draw2D. The hold timer runs here whatever is on screen; the marker draws only when draw is set
(no cinematic, no demo camera - the same gate as the crosshair family).
*/
void CG_DrawCoopSquad(qboolean draw)
{
    vec3_t p, d;
    vec4_t col;
    float  sx, sy, H, rad, dist, a, pop;

    if (s_sqDown && !s_sqSent && cg.time - s_sqT0 >= SQ_HOLD_MS) {
        s_sqSent = 1;
        CG_SquadSend('s');
    }
    if (cg.time < s_sqT0) {
        s_sqT0 = cg.time; // cg.time restarts with a map
    }
    CG_SquadParse();
    if (!draw || !s_sqMarkOn || !cg.snap || !cg_hud->integer || !s_cvSess->integer) {
        return;
    }
    if (cg.snap->ps.pm_flags & (PMF_NO_HUD | PMF_INTERMISSION)) {
        return;
    }
    VectorCopy(s_sqMark, p);
    p[2] += 36.0f;
    VectorSubtract(p, cg.refdef.vieworg, d);
    dist = VectorLength(d);
    if (dist < 64.0f || !CG_SquadProject(p, &sx, &sy)) {
        return;
    }
    H   = (float)cgs.glconfig.vidHeight;
    rad = H * 0.0125f * (1.0f - 0.35f * (dist > 3000.0f ? 1.0f : dist / 3000.0f));
    if (rad < 5.0f) {
        rad = 5.0f;
    }
    if (sx < -rad || sy < -rad || sx > cgs.glconfig.vidWidth + rad || sy > H + rad) {
        return;
    }
    // pop in over 250 ms on a new order, then hold steady (no pulse: it marks a place, it is not an alarm)
    pop = (float)(cg.time - s_sqMarkT) / 250.0f;
    if (pop < 0.0f || pop > 1.0f) {
        pop = 1.0f;
    }
    a = 0.92f;
    if (dist < 160.0f) {
        a *= (dist - 64.0f) / 96.0f; // standing on it: out of the way
    }
    rad *= 0.6f + 0.4f * pop;

    col[0] = col[1] = col[2] = 0.0f;
    col[3]                   = a * 0.8f;
    cgi.R_SetColor(col);
    CG_CoopSquadStarShape(sx, sy, rad, -1.0e6f, 1.0e6f, 1.5f);
    col[0] = 0.50f;
    col[1] = 0.88f;
    col[2] = 0.45f;
    col[3] = a;
    cgi.R_SetColor(col);
    CG_CoopSquadStarShape(sx, sy, rad, -1.0e6f, 1.0e6f, 0.0f);
    cgi.R_SetColor(NULL);

    {
        char txt[16];
        int  m = (int)(dist * 0.0254f + 0.5f); // the compass bar's metres (cg_drawtools.cpp CG_CompassBarDistText)
        Com_sprintf(txt, sizeof(txt), "%i m", m);
        CG_SquadText(txt, sx, sy + rad * 0.95f + 2.0f, H * 0.016f, col);
    }
    cgi.R_SetColor(NULL);
}

// a new map: nothing carries over (the server re-publishes)
void CG_CoopSquadReset(void)
{
    s_sqDown = s_sqSent = 0;
    s_sqN      = 0;
    s_sqMarkOn = qfalse;
    s_sqStarMod = s_sqMarkMod = -1;
    CG_SquadCvars();
    cgi.Cvar_Set("coop_sqStars", "none");
    cgi.Cvar_Set("coop_sqMark", "none");
}

/*
The classic round compass (ui/hud_compass.urc, the exe's UIRadar widget, client/cl_uiradar.cpp) draws cg.radars[]
indexed by client number. The exe calls CG_UpdateRadar right before it draws, and that ends here: each squadmate
takes a client slot nobody is connected on (from the top down), with the squad star icon (radarShaders 2-4) and the
player's own axis so the icon stays upright. Beyond com_radar_range the widget pins him on the rim, like a
teammate (coop sets the range to 6144, server.scr, so a squad close by sits near the centre). No exe change: the
widget already reads whatever the slots hold. coop_sqDebug 1 prints the slots (SQRADAR).
*/
void CG_CoopSquadRadar(void)
{
    static int used[SQ_MAX];
    static int nUsed;
    int        i, n, slot, me, st;
    float      x, y;

    for (i = 0; i < nUsed; i++) {
        if (!cg.clientinfo[used[i]].name[0]) {
            cg.radars[used[i]].time = 0;
        }
    }
    nUsed = 0;
    if (!cg.snap || !cg.radarShaders[2]) {
        return;
    }
    me = cg.snap->ps.clientNum;
    if (me < 0 || me >= MAX_CLIENTS || !cg.radars[me].time) {
        return;
    }
    n    = CG_CoopSquadStarCount();
    slot = MAX_CLIENTS - 1;
    // the widget draws slots in ascending order: the living take the highest slots so they sit over a grey star
    for (i = 0; i < 2 * n; i++) {
        radarClient_t *r;
        if (!CG_CoopSquadStar(i % n, &x, &y, &st)) {
            break;
        }
        if ((i < n) == (st == 0)) {
            continue; // first pass the living, second pass the dead
        }
        while (slot >= 0 && (slot == me || cg.clientinfo[slot].name[0])) {
            slot--;
        }
        if (slot < 0) {
            break;
        }
        r                = &cg.radars[slot];
        r->time          = cg.time;
        r->lastSpeakTime = 0;
        r->teamShader    = (st == 1) ? 2 : ((st == 2) ? 3 : 4);
        r->origin[0]     = x;
        r->origin[1]     = y;
        r->axis[0]       = cg.radars[me].axis[0];
        r->axis[1]       = cg.radars[me].axis[1];
        used[nUsed++]    = slot;
        slot--;
    }
    if (cgi.Cvar_Get("coop_sqDebug", "0", 0)->integer) {
        static int next;
        if (cg.time >= next || cg.time < next - 3000) {
            next = cg.time + 2000;
            for (i = 0; i < nUsed; i++) {
                radarClient_t *r = &cg.radars[used[i]];
                cgi.Printf("^~^~^ SQRADAR slot %d shader %d sh=%d at %.0f %.0f me %.0f %.0f t=%d\n", used[i], r->teamShader,
                    cg.radarShaders[r->teamShader], r->origin[0], r->origin[1], cg.radars[me].origin[0], cg.radars[me].origin[1], r->time);
            }
        }
    }
}
