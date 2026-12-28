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

#define SQ_HOLD_MS  250    // a press held this long starts the placement marker; shorter is the follow / hold toggle
#define SQ_MAX      16
#define SQ_RANGE    2400.0f // the farthest a move order reaches (and the placement trace)
#define SQ_ATK_RANGE 4800.0f // [sqattack] the farthest soldier an attack order can name
#define SQ_CANCEL_R 110.0f  // the marker on one of my squadmates = cancel

static int       s_sqDown, s_sqT0, s_sqCancelled;
static int       s_sqStarMod = -1, s_sqMarkMod = -1;
static int       s_sqN;
static int       s_sqEnt[SQ_MAX], s_sqSt[SQ_MAX];
static float     s_sqPos[SQ_MAX][2];
static qboolean  s_sqMarkOn;
static vec3_t    s_sqMark;
static int       s_sqMarkT;
static cvar_t   *s_cvStars, *s_cvMark, *s_cvSess, *s_cvHud;
/* [squadghost 2026-11-30] THE ORDER PREVIEW (user: "like an rts ... when you command cover while holding it down it
   silhouettes where your soldiers will move for cover"). While the marker is up, userinfo sq_h 1 tells the server the
   key is held; coop_mod/squadcmd.scr then runs the order's own cover picker on the player's aim every ~0.2 s and puts
   one ghost per man (models/coop/sqghost*.tik: the soldier skeleton in the stance he will take, every surface on a
   see-through glow shader) and a thin line to it, visible to this client alone (svflags +singleclient). Release
   commits exactly that plan. All of it is snapshot entities - no reliable command per update, no stufftext.
   The server says it can (coop_sqGhostOn 1, stuffed once a second while it holds: game.dll with sv_hzmSqGhost and
   coop_squadGhost not 0); the player can say no (coop_sqGhost 0, archived). With ghosts on, the marker no longer snaps
   to a cover spot of its own: the ghosts show the cover, and the order is centred where the player aims. */
static cvar_t   *s_cvGhostOn, *s_cvGhost;
static int       s_sqHoldSent;
static int       s_ghMove, s_ghAtk; // [squadghost] the server's ghosts in this snapshot, by kind (CG_DrawCoopSquad)

// [squadghost] the marker names a soldier (PM_ATTACK) but the server, whose call it is (squadcmd.scr isFoe), previews a
// MOVE there (a friendly, a man the server's trace does not reach): show the server's verdict, not the client's guess
static qboolean CG_SqAttackShown(void)
{
    return !(s_ghMove > 0 && s_ghAtk == 0);
}
static qhandle_t s_hWhite;

// the placement marker (only while the key is held past SQ_HOLD_MS)
enum { PM_INVALID, PM_OPEN, PM_COVER, PM_CANCEL, PM_ATTACK }; // [sqattack] PM_ATTACK: the aim is on a soldier
static int s_pmEnt = -1; // [sqattack] his entity number
static qboolean    s_pmOn;
static int         s_pmState, s_pmT0;
static vec3_t      s_pm, s_pmFace, s_pmFwd;
static const char *s_pmWhy = "";
static int         s_sqSeq;
static float       s_sqLift = 2.0f; // how far the ring polys float over the ground (grows with range, CG_CoopSquadAddScene)

static void CG_SquadParse(void);

static void CG_SquadCvars(void)
{
    if (!s_cvStars) {
        s_cvStars = cgi.Cvar_Get("coop_sqStars", "none", 0);
        s_cvMark  = cgi.Cvar_Get("coop_sqMark", "none", 0);
        s_cvSess  = cgi.Cvar_Get("coop_isCoopSession", "0", 0);
        s_cvHud   = cgi.Cvar_Get("coop_hudSquad", "", 0);
        // the order channel: USERINFO keys, so a whole order (verb + point) arrives in one userinfo update for the host
        // and every joiner alike (coop_mod/squadcmd.scr::input reads them; TRAPS T8 - never the 32-char name bus)
        cgi.Cvar_Get("sq_n", "0", CVAR_USERINFO);
        cgi.Cvar_Get("sq_v", "", CVAR_USERINFO);
        cgi.Cvar_Get("sq_x", "0", CVAR_USERINFO);
        cgi.Cvar_Get("sq_y", "0", CVAR_USERINFO);
        cgi.Cvar_Get("sq_z", "0", CVAR_USERINFO);
        cgi.Cvar_Get("sq_h", "0", CVAR_USERINFO); // [squadghost] 1 while the placement marker is up
        s_cvGhostOn = cgi.Cvar_Get("coop_sqGhostOn", "0", 0);
        s_cvGhost   = cgi.Cvar_Get("coop_sqGhost", "1", CVAR_ARCHIVE);
    }
}

// [squadghost] the order preview is live: the server has it and the player has not turned it off
static qboolean CG_SqGhostMode(void)
{
    CG_SquadCvars();
    return s_cvGhostOn->integer == 1 && s_cvGhost->integer != 0 && s_cvSess->integer;
}

// [squadghost] tell the server the key is (no longer) held; a no-op when unchanged, so one userinfo update per edge
// on: 0 = released, 1 = the marker on the ground (a MOVE), 1000 + n = the marker names soldier n (an ATTACK on him):
// sq_h "0" / "1" / "a<n>" - the server previews exactly what the release will send (verb 'a' carries the same n), so
// the client's own target pick drives the attack ghosts. A target change goes up at most every 250 ms.
static void CG_SqHoldState(int on)
{
    static int lastT;

    CG_SquadCvars();
    if (on && !CG_SqGhostMode()) {
        on = 0;
    }
    if (on == s_sqHoldSent) {
        return;
    }
    if (on && s_sqHoldSent && cg.time - lastT < 250 && cg.time >= lastT) {
        return; // rate limit while held (the release itself is never held back)
    }
    lastT        = cg.time;
    s_sqHoldSent = on;
    cgi.Cvar_Set("sq_h", on >= 1000 ? va("a%i", on - 1000) : (on ? "1" : "0"));
}

static qboolean CG_SquadHave(void)
{
    CG_SquadCvars();
    return s_cvSess->integer && s_cvHud->string[0] && s_cvHud->string[0] != '-';
}

// verb t = follow / hold toggle; m = move to (x y z), c = the marker sat on cover (1) or open ground (0)
static void CG_SquadOrder(char verb, const vec3_t p, int cover)
{
    CG_SquadCvars();
    if (!s_cvSess->integer) {
        return;
    }
    s_sqSeq = (s_sqSeq + 1) % 1000;
    if (p) {
        cgi.Cvar_Set("sq_x", va("%i", (int)p[0]));
        cgi.Cvar_Set("sq_y", va("%i", (int)p[1]));
        cgi.Cvar_Set("sq_z", va("%i", (int)p[2]));
    }
    cgi.Cvar_Set("sq_v", va("%c%i", verb, cover));
    cgi.Cvar_Set("sq_n", va("%i", s_sqSeq + 1));
    if (cgi.Cvar_Get("coop_sqDebug", "0", 0)->integer) {
        cgi.Printf("^~^~^ SQCL %c%i seq %i at %s t=%d held=%d\n", verb, cover, s_sqSeq + 1, p ? va("%i %i %i", (int)p[0], (int)p[1], (int)p[2]) : "-", cg.time,
                   cg.time - s_sqT0);
    }
}

void CG_CoopSquadDown_f(void)
{
    if (s_sqDown) {
        return; // a second key bound to the same command
    }
    s_sqDown      = 1;
    s_sqT0        = cg.time;
    s_sqCancelled = 0;
    s_pmOn        = qfalse;
}

void CG_CoopSquadUp_f(void)
{
    if (!s_sqDown) {
        return;
    }
    s_sqDown = 0;
    CG_SqHoldState(0); // [squadghost] the preview ends (the order below rides the same userinfo update)
    if (s_sqCancelled) {
        s_pmOn = qfalse;
        return;
    }
    if (!s_pmOn) {
        if (cg.time - s_sqT0 < SQ_HOLD_MS) {
            CG_SquadOrder('t', NULL, 0); // a tap: follow <-> hold
        }
        return;
    }
    s_pmOn = qfalse;
    if (s_pmState == PM_OPEN || s_pmState == PM_COVER) {
        CG_SquadOrder('m', s_pm, s_pmState == PM_COVER);
        cgi.S_StartLocalSound("sound/menu/apply.wav", qfalse);
    } else if (s_pmState == PM_ATTACK) {
        // [sqattack 2026-11-24] verb a, the target's entity number in the cover slot; the server decides whether he is
        // an enemy (coop_mod/squadcmd.scr input: an ally there is a move to his place)
        CG_SquadOrder('a', s_pm, s_pmEnt);
        cgi.S_StartLocalSound("sound/menu/apply.wav", qfalse);
    } else if (s_pmState == PM_INVALID) {
        cgi.S_StartLocalSound("sound/menu/scroll.wav", qfalse);
    }
}

// "coopsquad t" (the Tab / Y wheel's Squad slice: the follow / hold toggle); "coopsquad r|s" kept for old binds
void CG_CoopSquad_f(void)
{
    const char *a = cgi.Argv(1);

    if (a[0] == 't' || a[0] == 'r' || a[0] == 's') {
        s_sqT0 = cg.time;
        CG_SquadOrder('t', NULL, 0);
    }
}

/*
=====================================================================================================================
THE PLACEMENT MARKER (user 2026-11-16: "hold n brings up a placement marker and they'll move to that area", in the
spirit of Brothers in Arms: Hell's Highway's move order - our own look). While the key is held: a ring on the ground
where you aim, updated every frame:
  OPEN    cream ring              open ground: they spread round it and find what cover there is
  COVER   green ring + a bar      snapped to the nearest spot with something low to fire over (or a wall) facing the
                                  way you look, within 144u of the aim; the bar lies along the cover
  INVALID red ring + a cross      too far (SQ_RANGE), water, no ground / the void, a wall or a slope - release does nothing
  CANCEL  grey ring               the marker is on one of your own squadmates - release does nothing
Firing while the marker is up cancels it too. Reachability is the server's call (squadcmd.scr refuses a place the
path graph cannot reach and says so in the feed).
=====================================================================================================================
*/
static void CG_SqTrace(trace_t *tr, const vec3_t a, const vec3_t b, int mask)
{
    vec3_t z = {0, 0, 0};
    // cliptoentities: a converted disc map keeps much of its ground in brush entities, not in the world model
    CG_Trace(tr, a, z, z, b, cg.snap ? cg.snap->ps.clientNum : ENTITYNUM_NONE, mask, qfalse, qtrue, "sqmark");
}

#define SQ_MASK (CONTENTS_SOLID | CONTENTS_PLAYERCLIP | MASK_WATER)

// the floor under p (from 48u above it, 160u down); qfalse = none, or water
static qboolean CG_SqGround(const vec3_t p, vec3_t out)
{
    trace_t t;
    vec3_t  a, b;

    VectorCopy(p, a);
    a[2] += 48.0f;
    VectorCopy(p, b);
    b[2] -= 112.0f;
    CG_SqTrace(&t, a, b, SQ_MASK);
    if (t.startsolid || t.allsolid || t.fraction >= 1.0f || t.plane.normal[2] < 0.7f) {
        return qfalse;
    }
    if (t.contents & MASK_WATER) {
        return qfalse;
    }
    VectorCopy(t.endpos, out);
    return qtrue;
}

// 2 = low cover (blocked at the waist within 64u along f, clear at the eye), 1 = a wall (blocked at the chest), 0 = none
static int CG_SqCover(const vec3_t g, const vec3_t f, vec3_t face)
{
    trace_t t;
    vec3_t  a, b;

    VectorCopy(g, a);
    a[2] += 30.0f;
    VectorMA(a, 64.0f, f, b);
    CG_SqTrace(&t, a, b, CONTENTS_SOLID);
    if (t.startsolid || t.fraction >= 1.0f) {
        return 0;
    }
    VectorCopy(t.endpos, face);
    face[2] = g[2];
    a[2]    = g[2] + 64.0f;
    VectorMA(a, 72.0f, f, b);
    CG_SqTrace(&t, a, b, CONTENTS_SOLID);
    return (t.fraction >= 1.0f && !t.startsolid) ? 2 : 1;
}

// is there room for a man standing at g (a box, not a point)
static qboolean CG_SqRoom(const vec3_t g)
{
    trace_t t;
    vec3_t  mn = {-14, -14, 4}, mx = {14, 14, 56};

    CG_Trace(&t, g, mn, mx, g, cg.snap->ps.clientNum, CONTENTS_SOLID | CONTENTS_PLAYERCLIP, qfalse, qtrue, "sqroom");
    return !t.startsolid && !t.allsolid;
}

static void CG_SqPlaceUpdate(void)
{
    trace_t t;
    vec3_t  a, b, g, best, face, bestFace;
    float   bestScore = 1.0e9f, dist;
    int     ring, j, i, kind;

    VectorCopy(cg.refdef.vieworg, a);
    VectorMA(a, SQ_RANGE, cg.refdef.viewaxis[0], b);
    CG_SqTrace(&t, a, b, SQ_MASK);
    s_pmFwd[0] = cg.refdef.viewaxis[0][0];
    s_pmFwd[1] = cg.refdef.viewaxis[0][1];
    s_pmFwd[2] = 0.0f;
    VectorNormalize(s_pmFwd);
    s_pmState = PM_INVALID;
    s_pmWhy   = "";
    s_pmEnt   = -1;
    {
        // [sqattack 2026-11-24] the aim on a soldier (not a player, not one of my own men): an ATTACK order on him. The
        // snapshot's animated models are tested against the aim ray (within 22u of it, between his feet and 80u up), the
        // nearest along the ray that the world does not hide wins - an actor's box is not in the client's clip list
        int    k, best = -1;
        float  bestAl = SQ_ATK_RANGE;
        const float *fw = cg.refdef.viewaxis[0];
        for (k = 0; cg.snap && k < cg.snap->numEntities; k++) {
            const entityState_t *es = &cg.snap->entities[k];
            centity_t           *ce;
            vec3_t               c, d;
            float                al, lat2;
            if (es->number < MAX_CLIENTS || es->eType != ET_MODELANIM) {
                continue;
            }
            if (es->eFlags & EF_DEAD) {
                continue; // [squadatk] a body (actor.cpp marks dead actors EF_DEAD): never an attack target
            }
            ce = &cg_entities[es->number];
            for (i = 0; i < 3; i++) {
                c[i] = ce->lerpOrigin[i];
            }
            c[2] += 44.0f;
            VectorSubtract(c, a, d);
            al = DotProduct(d, fw);
            if (al < 64.0f || al > bestAl) {
                continue;
            }
            {
                vec3_t q;
                VectorMA(a, al, fw, q);
                lat2 = (q[0] - c[0]) * (q[0] - c[0]) + (q[1] - c[1]) * (q[1] - c[1]);
                if (lat2 > 22.0f * 22.0f || q[2] < c[2] - 46.0f || q[2] > c[2] + 40.0f) {
                    continue;
                }
            }
            {
                // seen at the head, the chest or the hips (a man behind a fence or a low wall is still a target)
                trace_t  tw;
                vec3_t   hp;
                int      h;
                qboolean seen = qfalse;
                for (h = 0; h < 3 && !seen; h++) {
                    VectorCopy(c, hp);
                    hp[2] += (h == 0) ? 0.0f : (h == 1 ? 22.0f : -24.0f);
                    CG_SqTrace(&tw, a, hp, CONTENTS_SOLID);
                    seen = tw.fraction >= 0.98f;
                }
                if (!seen) {
                    continue;
                }
            }
            {
                qboolean mine = qfalse;
                for (i = 0; i < s_sqN; i++) {
                    float x, y;
                    int   st;
                    extern qboolean CG_CoopSquadStar(int i, float *x, float *y, int *state);
                    if (CG_CoopSquadStar(i, &x, &y, &st) && st != 0
                        && (x - ce->lerpOrigin[0]) * (x - ce->lerpOrigin[0]) + (y - ce->lerpOrigin[1]) * (y - ce->lerpOrigin[1]) < 48.0f * 48.0f) {
                        mine = qtrue;
                    }
                }
                if (mine) {
                    continue;
                }
            }
            best   = es->number;
            bestAl = al;
        }
        if (best >= 0) {
            VectorCopy(cg_entities[best].lerpOrigin, s_pm);
            s_pmEnt   = best;
            s_pmState = PM_ATTACK;
            s_pmWhy   = "ATTACK";
            return;
        }
    }
    if (t.fraction >= 1.0f) {
        // nothing the client can see in reach. Looking down, the ground may simply be geometry the client has no
        // collision for (a disc map's terrain props): put the marker where the aim meets the player's own floor height
        // and let the server's find_ground decide on release
        float dz = cg.refdef.viewaxis[0][2];
        if (dz < -0.03f) {
            float tt = (cg.predicted_player_state.origin[2] - a[2]) / dz;
            if (tt > 0.0f && tt <= SQ_RANGE) {
                VectorMA(a, tt, cg.refdef.viewaxis[0], s_pm);
                s_pmState = PM_OPEN;
                s_pmWhy   = "MOVE";
                return;
            }
        }
        VectorCopy(b, s_pm);
        s_pmWhy = "TOO FAR";
        if (CG_SqGround(b, g)) {
            VectorCopy(g, s_pm);
        }
        return;
    }
    VectorCopy(t.endpos, s_pm);
    if (t.contents & MASK_WATER) {
        s_pmWhy = "WATER";
        return;
    }
    // a wall or a slope: step back off it and look for the floor
    VectorMA(t.endpos, -20.0f, cg.refdef.viewaxis[0], g);
    if (!CG_SqGround(g, g)) {
        s_pmWhy = (t.plane.normal[2] < 0.7f) ? "NO FOOTING" : "NO GROUND";
        return;
    }
    VectorCopy(g, s_pm);
    if (cgi.CM_PointContents(g, 0) & MASK_WATER) {
        s_pmWhy = "WATER";
        return;
    }
    dist = Distance(cg.refdef.vieworg, g);
    if (dist > SQ_RANGE) {
        s_pmWhy = "TOO FAR";
        return;
    }
    {
        float fx = g[0] - cg.predicted_player_state.origin[0], fy = g[1] - cg.predicted_player_state.origin[1];
        if (fx * fx + fy * fy < 120.0f * 120.0f) {
            s_pmWhy = "TOO CLOSE"; // at your own feet: nothing to order
            return;
        }
    }
    // on one of my own men: cancel
    for (i = 0; i < s_sqN; i++) {
        float x, y;
        int   st;
        extern qboolean CG_CoopSquadStar(int i, float *x, float *y, int *state);
        if (!CG_CoopSquadStar(i, &x, &y, &st) || st == 0) {
            continue;
        }
        if ((x - g[0]) * (x - g[0]) + (y - g[1]) * (y - g[1]) < SQ_CANCEL_R * SQ_CANCEL_R) {
            s_pmState = PM_CANCEL;
            s_pmWhy   = "CANCEL";
            return;
        }
    }
    s_pmState = PM_OPEN;
    s_pmWhy   = "MOVE";
    if (CG_SqGhostMode()) {
        return; // [squadghost] the server's ghosts show the cover each man takes; the order is centred on the aim
    }
    // the nearest cover round the aim, facing the way the player looks
    for (ring = 0; ring <= 3; ring++) {
        int n = ring ? 12 : 1;
        for (j = 0; j < n; j++) {
            vec3_t c, cg_;
            float  ang = (float)j * (2.0f * (float)M_PI / (float)n), score;

            c[0] = g[0] + (float)(ring * 48) * (float)cos(ang);
            c[1] = g[1] + (float)(ring * 48) * (float)sin(ang);
            c[2] = g[2];
            if (!CG_SqGround(c, cg_) || fabs(cg_[2] - g[2]) > 64.0f || !CG_SqRoom(cg_)) {
                continue;
            }
            {
                float fx = cg_[0] - cg.predicted_player_state.origin[0], fy = cg_[1] - cg.predicted_player_state.origin[1];
                if (fx * fx + fy * fy < 120.0f * 120.0f) {
                    continue; // never snap back onto the player's own spot
                }
            }
            kind = CG_SqCover(cg_, s_pmFwd, face);
            if (!kind) {
                continue;
            }
            score = (float)(ring * 48) + (kind == 1 ? 40.0f : 0.0f);
            if (score < bestScore) {
                bestScore = score;
                VectorCopy(cg_, best);
                VectorCopy(face, bestFace);
            }
        }
        if (bestScore < 1.0e8f && ring >= 1) {
            break;
        }
    }
    if (bestScore < 1.0e8f) {
        VectorCopy(best, s_pm);
        VectorCopy(bestFace, s_pmFace);
        s_pmState = PM_COVER;
        s_pmWhy   = "COVER";
    }
}

// one flat quad (4 corners, already on the ground) as a poly in the world, vertex-coloured
static void CG_SqQuad(qhandle_t sh, const vec3_t p0, const vec3_t p1, const vec3_t p2, const vec3_t p3, const vec4_t c)
{
    polyVert_t v[4];
    const float *pp[4] = {p0, p1, p2, p3};
    int          k;

    for (k = 0; k < 4; k++) {
        VectorCopy(pp[k], v[k].xyz);
        v[k].xyz[2] += s_sqLift;
        v[k].st[0]       = (k == 1 || k == 2) ? 1.0f : 0.0f;
        v[k].st[1]       = (k >= 2) ? 1.0f : 0.0f;
        v[k].modulate[0] = (byte)(c[0] * 255.0f);
        v[k].modulate[1] = (byte)(c[1] * 255.0f);
        v[k].modulate[2] = (byte)(c[2] * 255.0f);
        v[k].modulate[3] = (byte)(c[3] * 255.0f);
    }
    cgi.R_AddPolyToScene(sh, 4, v, 0);
}

// a ring of 32 ground-following quads round c (radius r0..r1)
static void CG_SqRing(qhandle_t sh, const vec3_t c, float r0, float r1, const vec4_t col)
{
    vec3_t in[33], out[33], g;
    int    k;

    for (k = 0; k <= 32; k++) {
        float  a = (float)(k % 32) * (2.0f * (float)M_PI / 32.0f);
        vec3_t p;

        p[0] = c[0] + r1 * (float)cos(a);
        p[1] = c[1] + r1 * (float)sin(a);
        p[2] = c[2];
        if (CG_SqGround(p, g) && fabs(g[2] - c[2]) < 40.0f) {
            p[2] = g[2];
        }
        VectorCopy(p, out[k]);
        in[k][0] = c[0] + r0 * (float)cos(a);
        in[k][1] = c[1] + r0 * (float)sin(a);
        in[k][2] = c[2] + (p[2] - c[2]) * (r0 / r1);
    }
    for (k = 0; k < 32; k++) {
        CG_SqQuad(sh, in[k], out[k], out[k + 1], in[k + 1], col);
    }
}

// a ground bar from a to b, w wide
static void CG_SqBar(qhandle_t sh, const vec3_t a, const vec3_t b, float w, const vec4_t col)
{
    vec3_t d, s, p0, p1, p2, p3;

    VectorSubtract(b, a, d);
    d[2] = 0.0f;
    if (VectorNormalize(d) < 0.01f) {
        return;
    }
    s[0] = -d[1] * w * 0.5f;
    s[1] = d[0] * w * 0.5f;
    s[2] = 0.0f;
    VectorAdd(a, s, p0);
    VectorSubtract(a, s, p1);
    VectorSubtract(b, s, p2);
    VectorAdd(b, s, p3);
    CG_SqQuad(sh, p0, p1, p2, p3, col);
}

static qboolean CG_SqAtkMarkOn(void); // [squadatk]
static qboolean CG_SqAtkPending(void);

// CG_DrawActiveFrame's scene phase (cg_view.c, beside the footprints): the marker's world geometry
void CG_CoopSquadAddScene(void)
{
    static qhandle_t sh;
    vec4_t           col, rim;
    float            pulse, k;

    if (!s_pmOn || !cg.snap || !CG_DemoShowIcons()) {
        return;
    }
    if (!sh) {
        sh = cgi.R_RegisterShader("coop_sq_marker");
    }
    if (CG_SqAtkMarkOn() || CG_SqAtkPending()) {
        return; // [squadatk] the attack order is marked on the man himself (CG_SqDrawAtkMark), not on the ground
    }
    pulse = 0.85f + 0.15f * (float)sin((double)(cg.time - s_pmT0) * 0.008);
    switch (s_pmState) {
    case PM_COVER:
        col[0] = 0.45f; col[1] = 0.92f; col[2] = 0.40f;
        break;
    case PM_OPEN:
        col[0] = 0.95f; col[1] = 0.92f; col[2] = 0.78f;
        break;
    case PM_CANCEL:
        col[0] = col[1] = col[2] = 0.62f;
        break;
    case PM_ATTACK: // [sqattack] orange: fire on him
        if (!CG_SqAttackShown()) { // [squadghost] the server previews a move there
            col[0] = 0.95f; col[1] = 0.92f; col[2] = 0.78f;
            break;
        }
        col[0] = 1.0f; col[1] = 0.55f; col[2] = 0.10f;
        break;
    default:
        col[0] = 0.95f; col[1] = 0.26f; col[2] = 0.18f;
        break;
    }
    col[3] = 0.85f * pulse;
    rim[0] = rim[1] = rim[2] = 0.0f;
    rim[3] = 0.45f;
    // the ring grows with range so it stays readable (about the same size on screen from 10 to 40 m)
    k = Distance(cg.refdef.vieworg, s_pm) / 500.0f;
    if (k < 1.0f) {
        k = 1.0f;
    }
    if (k > 3.0f) {
        k = 3.0f;
    }
    s_sqLift = 2.0f + 4.0f * (k - 1.0f);
    CG_SqRing(sh, s_pm, 26.0f * k, 42.0f * k, rim);   // the dark rim under it reads on snow and on sand
    CG_SqRing(sh, s_pm, 29.0f * k, 39.0f * k, col);
    if (s_pmState == PM_OPEN || s_pmState == PM_COVER) {
        vec4_t in = {col[0], col[1], col[2], 0.16f};
        CG_SqRing(sh, s_pm, 0.0f, 29.0f * k, in);  // a faint disc: the area they spread across
    }
    if (s_pmState == PM_COVER) {
        // the bar along the cover, across the way the player looks
        vec3_t sd, a, b;
        sd[0] = -s_pmFwd[1] * 36.0f;
        sd[1] = s_pmFwd[0] * 36.0f;
        sd[2] = 0.0f;
        VectorAdd(s_pmFace, sd, a);
        VectorSubtract(s_pmFace, sd, b);
        a[2] = b[2] = s_pm[2];
        CG_SqBar(sh, a, b, 12.0f, rim);
        CG_SqBar(sh, a, b, 7.0f, col);
    } else if (s_pmState == PM_INVALID) {
        vec3_t a, b;
        a[0] = s_pm[0] - 20.0f; a[1] = s_pm[1] - 20.0f; a[2] = s_pm[2];
        b[0] = s_pm[0] + 20.0f; b[1] = s_pm[1] + 20.0f; b[2] = s_pm[2];
        CG_SqBar(sh, a, b, 7.0f, col);
        a[0] = s_pm[0] - 20.0f; a[1] = s_pm[1] + 20.0f;
        b[0] = s_pm[0] + 20.0f; b[1] = s_pm[1] - 20.0f;
        CG_SqBar(sh, a, b, 7.0f, col);
    }
}

// the frame half of the key: start the marker after SQ_HOLD_MS, keep it on the aim, cancel on fire
static void CG_SqKeyTick(void)
{
    if (cg.time < s_sqT0) {
        s_sqT0 = cg.time; // cg.time restarts with a map
    }
    if (!s_sqDown || s_sqCancelled) {
        return;
    }
    if (!s_pmOn && cg.time - s_sqT0 >= SQ_HOLD_MS) {
        if (!CG_SquadHave()) {
            s_sqCancelled = 1; // nobody to place
            return;
        }
        s_pmOn = qtrue;
        s_pmT0 = cg.time;
    }
    if (!s_pmOn) {
        return;
    }
    {
        usercmd_t uc;
        if (cgi.GetUserCmd(cgi.GetCurrentCmdNumber(), &uc) && (uc.buttons & BUTTON_ATTACKLEFT)) {
            s_sqCancelled = 1; // firing cancels the order
            s_pmOn        = qfalse;
            CG_SqHoldState(0);
            return;
        }
    }
    CG_SqPlaceUpdate();
    // [squadghost] (re-checked every frame: the server's coop_sqGhostOn may arrive mid-hold)
    CG_SqHoldState((s_pmState == PM_ATTACK && s_pmEnt >= 0) ? 1000 + s_pmEnt : 1);
    if (cgi.Cvar_Get("coop_sqDebug", "0", 0)->integer) {
        static int next;
        if (cg.time >= next || cg.time < next - 1000) {
            next = cg.time + 500;
            cgi.Printf("^~^~^ SQPM state %i %s at %i %i %i\n", s_pmState, s_pmWhy, (int)s_pm[0], (int)s_pm[1], (int)s_pm[2]);
        }
    }
}

// the wheel's Squad slice: how many of my squadmates are up (0 = unusable: no squad, or not a coop session)
int CG_CoopSquadWheelCount(void)
{
    int i, n = 0;

    CG_SquadParse();
    if (!CG_SquadHave()) {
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

/* [squadatk 2026-12-01] THE ATTACK MARKER (user: "change the attack icon when you align it to an enemy. Not the ring we
   use for everything else. Maybe similar to how Hell's Highway does it"; then, of a first bracket box: "The icon used in
   Hell's Highway is nicer"). In the spirit of that game's order badges, our own art (docs/tools/gen_squad_atk_icons.py):
     BADGE  a small solid rounded shield over his head - red crown with a white muzzle-burst emblem, a pale lower band
            with a down-chevron (the man below is the target), dark outline all round
     DISC   a small round orange-red target disc on the man himself (chest height), white ring + dot, dark rim
   Sized for the screen (about the same size from 5 to 60 m), following him (his stance eases standing / crouched /
   prone), a short pop-in when he is picked (over-scale then settle, 180 ms). Reads on snow, at night and by day (the
   outline). Drawn by this cgame alone, for the player holding the key: nobody else sees it. Gating: an older cgame
   keeps the ring (nothing on the wire changed), and this cgame keeps the ring too when the mod pak has no badge art
   (textures/hud/coop_sq_atk_badge.tga missing: an older mod). The ring stays for MOVE / COVER / CANCEL / INVALID and
   for an aimed man the server previews as a MOVE. coop_sqAtkMark 0 = the ring for attacks too.
   Not done: the badge does not drain to grey as the target is suppressed - the client has no per-target suppression
   state (it lives in game.dll, m_fSuppressTime, never sent); it would need a new configstring or entity bit. */
static int   s_atkEnt = -1, s_atkLockT, s_atkLastT;
static float s_atkH = 76.0f;
static int   s_atkArt = -1;       // 1 = the mod has the badge art (checked once per map), 0 = no: the ring
static int   s_atkArtTime = -1;
static qhandle_t s_atkBadge, s_atkDisc;

static qboolean CG_SqAtkArt(void)
{
    if (s_atkArt < 0 || cg.time < s_atkArtTime) {
        void *buf = NULL;
        long  n   = cgi.FS_ReadFile("textures/hud/coop_sq_atk_badge.tga", &buf, qtrue);
        if (buf) {
            cgi.FS_FreeFile(buf);
        }
        s_atkArt     = (n > 18) ? 1 : 0;
        s_atkArtTime = cg.time;
        if (s_atkArt) {
            s_atkBadge = cgi.R_RegisterShaderNoMip("textures/hud/coop_sq_atk_badge");
            s_atkDisc  = cgi.R_RegisterShaderNoMip("textures/hud/coop_sq_atk_disc");
        }
    }
    return s_atkArt == 1;
}

// the aim is on a soldier and the server's preview has not answered yet (no ghost of either kind): draw nothing
static qboolean CG_SqAtkPending(void)
{
    return s_pmOn && s_pmState == PM_ATTACK && CG_SqGhostMode() && s_ghMove == 0 && s_ghAtk == 0
        && cg.time - s_pmT0 < 4000;
}

static qboolean CG_SqAtkMarkOn(void)
{
    if (CG_SqGhostMode() && s_ghAtk == 0) {
        return qfalse; // [squadatk] the badge only once the server previews an ATTACK on him
    }
    return s_pmOn && s_pmState == PM_ATTACK && s_pmEnt >= 0 && s_pmEnt < MAX_GENTITIES && CG_SqAttackShown()
        && cgi.Cvar_Get("coop_sqAtkMark", "1", CVAR_ARCHIVE)->integer && CG_SqAtkArt();
}

// a pop-in: 0 -> 1.22 in 60 % of the time, then settle to 1
static float CG_SqPop(float t)
{
    if (t <= 0.0f) {
        return 0.0f;
    }
    if (t >= 1.0f) {
        return 1.0f;
    }
    if (t < 0.6f) {
        return 1.22f * (t / 0.6f);
    }
    return 1.22f - 0.22f * ((t - 0.6f) / 0.4f);
}

static void CG_SqDrawAtkMark(void)
{
    centity_t           *ce = &cg_entities[s_pmEnt];
    const entityState_t *es = &ce->currentState;
    vec3_t               hd, ch;
    vec4_t               col;
    float                hx, hy, cx, cy, Hs = (float)cgs.glconfig.vidHeight, want, fH, dist, k, bh, bw, dd, sc, sd, al, t;
    int                  i, dt;

    {
        // his stance from the heaviest animation slot (the head diamonds' rule, squadghost)
        dtiki_t    *tk = es->modelindex > 0 ? cgi.R_Model_GetHandle(cgs.model_draw[es->modelindex]) : NULL;
        const char *an = NULL;
        int         best = -1;
        float       bwt  = -1.0f;
        for (i = 0; tk && i < MAX_FRAMEINFOS; i++) {
            if (es->frameInfo[i].weight > bwt) {
                bwt  = es->frameInfo[i].weight;
                best = i;
            }
        }
        if (best >= 0) {
            an = cgi.Anim_NameForNum(tk, es->frameInfo[best].index);
        }
        want = (an && Q_stristr(an, "prone")) ? 30.0f
             : ((an && (Q_stristr(an, "crouch") || Q_stristr(an, "kneel"))) ? 56.0f : 76.0f);
    }
    dt = cg.time - s_atkLastT;
    if (s_pmEnt != s_atkEnt || dt < 0 || dt > 300) {
        s_atkLockT = cg.time; // a new pick: pop in
        s_atkH     = want;
        dt         = -1;
    }
    fH = dt < 0 ? 1.0f : 1.0f - (float)exp(-(double)dt / 140.0);
    s_atkH += (want - s_atkH) * fH;
    s_atkEnt   = s_pmEnt;
    s_atkLastT = cg.time;

    VectorCopy(ce->lerpOrigin, hd);
    VectorCopy(ce->lerpOrigin, ch);
    hd[2] += s_atkH + 14.0f;      // the badge's point sits just over his head
    ch[2] += s_atkH * 0.74f;      // the disc on his chest
    if (!CG_SquadProject(hd, &hx, &hy) || !CG_SquadProject(ch, &cx, &cy)) {
        return;
    }
    dist = Distance(cg.refdef.vieworg, ce->lerpOrigin);
    k    = 1.12f - dist / 4500.0f; // a touch bigger close up, never tiny far off
    if (k < 0.78f) {
        k = 0.78f;
    }
    if (k > 1.12f) {
        k = 1.12f;
    }
    t  = (float)(cg.time - s_atkLockT) / 180.0f;
    sc = CG_SqPop(t);
    sd = CG_SqPop(t - 0.35f); // the disc lands a beat after the badge
    al = t < 0.4f ? 0.35f + 0.65f * (t / 0.4f) : 1.0f;
    bh = Hs * 0.050f * k * sc;
    bw = bh * 0.8f;
    dd = Hs * 0.021f * k * sd;
    {
        // [user 2026-12-02 night still] the disc is "on him": when someone else (a squadmate) or the world stands
        // between us and his chest, the disc would sit on that body instead - hide it, the badge still names him
        trace_t tr;
        CG_Trace(&tr, cg.refdef.vieworg, vec3_origin, vec3_origin, ch, cg.snap->ps.clientNum, MASK_SHOT, qfalse, qfalse,
                 "sqatkdisc");
        if (tr.fraction < 1.0f && tr.entityNum != s_pmEnt) {
            dd = 0.0f;
        }
    }
    if (dd >= 1.0f && cy - hy < bh * 0.2f + dd * 0.5f) {
        // far off the badge and the disc would overlap: the badge rides up (the disc stays on him)
        hy = cy - bh * 0.2f - dd * 0.5f;
    }
    col[0] = col[1] = col[2] = 1.0f;
    col[3] = al;
    cgi.R_SetColor(col);
    if (dd >= 1.0f) {
        cgi.R_DrawStretchPic((float)floor(cx - dd * 0.5f + 0.5f), (float)floor(cy - dd * 0.5f + 0.5f), (float)floor(dd + 0.5f),
                             (float)floor(dd + 0.5f), 0, 0, 1, 1, s_atkDisc);
    }
    if (bh >= 1.0f) {
        cgi.R_DrawStretchPic((float)floor(hx - bw * 0.5f + 0.5f), (float)floor(hy - bh + 0.5f), (float)floor(bw + 0.5f),
                             (float)floor(bh + 0.5f), 0, 0, 1, 1, s_atkBadge);
    }
    cgi.R_SetColor(NULL);
    if (cgi.Cvar_Get("coop_sqDebug", "0", 0)->integer) {
        static int next;
        if (cg.time >= next || cg.time < next - 1000) {
            next = cg.time + 100;
            cgi.Printf("^~^~^ SQATKMK ent %d badge %.1f %.1f %.1f disc %.1f %.1f %.1f h %.0f pop %.2f\n", s_pmEnt, hx, hy, bh, cx, cy, dd,
                       s_atkH, t > 1.0f ? 1.0f : t);
        }
    }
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

    CG_SquadParse();
    CG_SqKeyTick();
    draw = (draw && CG_DemoShowIcons()) ? qtrue : qfalse;
    if (cg.snap && cgi.Cvar_Get("coop_sqDebug", "0", 0)->integer) {
        // [squadghost] proof line: how many preview ghosts this client is being sent (0 on every client but the commander's)
        static int next;
        if (cg.time >= next || cg.time < next - 3000) {
            int k, n = 0;
            next = cg.time + 1000;
            for (k = 0; k < cg.snap->numEntities; k++) {
                const entityState_t *es = &cg.snap->entities[k];
                const char          *nm = es->modelindex > 0 ? CG_ConfigString(CS_MODELS + es->modelindex) : NULL;
                if (nm && Q_stristr(nm, "coop/sqghost")) {
                    n++;
                }
            }
            cgi.Printf("^~^~^ SQGHOSTCL client %d ghosts %d hold %d mode %d\n", cg.snap->ps.clientNum, n, s_sqHoldSent, (int)CG_SqGhostMode());
        }
    }
    if (draw && s_pmOn && cg.snap && CG_SqGhostMode()) {
        // [squadghost] a small diamond over each ghost's head, drawn over the world: a ghost behind foliage or a low
        // wall still reads. The ghosts are this client's alone (svflags +singleclient), so every one in the snapshot
        // is one of my previews; told apart by model name (models/coop/sqghost*.tik)
        static int       modIdx[2] = {-1, -1};
        static int       modSeen;
        static qhandle_t wh;
        int              k;
        float            H2 = (float)cgs.glconfig.vidHeight;
        int              nMove = 0, nAtk = 0;
        if (!wh) {
            wh = cgi.R_RegisterShaderNoMip("*white");
        }
        if (modSeen != cg.snap->serverTime / 1000) { // re-resolve the model indices once a second (a map can reorder them)
            int m, n = 0;
            modSeen   = cg.snap->serverTime / 1000;
            modIdx[0] = modIdx[1] = -1;
            for (m = 1; m < MAX_MODELS && n < 2; m++) {
                const char *nm = CG_ConfigString(CS_MODELS + m);
                if (nm && nm[0] && Q_stristr(nm, "coop/sqghost")) {
                    modIdx[n++] = m;
                }
            }
        }
        for (k = 0; modIdx[0] > 0 && k < cg.snap->numEntities; k++) {
            const entityState_t *es = &cg.snap->entities[k];
            vec3_t               hp;
            float                px, py, r;
            vec4_t               c;
            if (es->modelindex != modIdx[0] && es->modelindex != modIdx[1]) {
                continue;
            }
            if (Q_stristr(CG_ConfigString(CS_MODELS + es->modelindex), "atk")) {
                nAtk++;
            } else {
                nMove++;
            }
            VectorCopy(cg_entities[es->number].lerpOrigin, hp);
            {
                // over the head: lower for the crouch / prone poses (the tiki's anim names say which)
                dtiki_t    *tk = cgi.R_Model_GetHandle(cgs.model_draw[es->modelindex]);
                const char *an = tk ? cgi.Anim_NameForNum(tk, es->frameInfo[0].index) : NULL;
                hp[2] += (an && Q_stristr(an, "prone")) ? 26.0f : ((an && Q_stristr(an, "crouch")) ? 54.0f : 78.0f);
            }
            if (!CG_SquadProject(hp, &px, &py)) {
                continue;
            }
            r = H2 * 0.0065f;
            if (r < 3.0f) {
                r = 3.0f;
            }
            {
                int row;
                c[0] = c[1] = c[2] = 0.0f;
                c[3]               = 0.55f;
                for (row = 0; row < 2; row++) {
                    float rr = row ? r : r + 1.5f, y;
                    if (row) {
                        if (Q_stristr(CG_ConfigString(CS_MODELS + es->modelindex), "atk")) {
                            c[0] = 1.0f; c[1] = 0.62f; c[2] = 0.22f; // the ATTACK ghost: the attack marker's orange
                        } else {
                            c[0] = 0.55f; c[1] = 0.95f; c[2] = 0.70f;
                        }
                        c[3] = 0.9f;
                    }
                    cgi.R_SetColor(c);
                    // a diamond, one quad per pixel row
                    for (y = -rr; y <= rr; y += 1.0f) {
                        float w = rr - (float)fabs(y);
                        cgi.R_DrawStretchPic(floor(px - w + 0.5f), floor(py + y + 0.5f), floor(2.0f * w + 1.5f), 1.0f, 0, 0, 1, 1, wh);
                    }
                }
            }
        }
        cgi.R_SetColor(NULL);
        s_ghMove = nMove;
        s_ghAtk  = nAtk;
    } else {
        s_ghMove = s_ghAtk = 0;
    }
    if (draw && s_pmOn && cg.snap && CG_SqAtkMarkOn()) {
        CG_SqDrawAtkMark(); // [squadatk] the attack order's own marker, not the ring
    } else if (draw && s_pmOn && cg.snap && CG_SqAtkPending()) {
        // [squadatk] the server's verdict on the aimed soldier is still coming: no ring, no badge
    } else if (draw && s_pmOn && cg.snap) {
        // [bug-11337] the ring's outline in 2D as well, over everything: the ground polys can sink under terrain the
        // client cannot trace, or hide behind the very wall the cover spot hugs; this outline cannot
        {
            static qhandle_t wh;
            vec4_t           oc;
            float            k2 = Distance(cg.refdef.vieworg, s_pm) / 500.0f, r2, H2 = (float)cgs.glconfig.vidHeight;
            int              j;
            if (!wh) {
                wh = cgi.R_RegisterShaderNoMip("*white");
            }
            if (k2 < 1.0f) {
                k2 = 1.0f;
            }
            if (k2 > 3.0f) {
                k2 = 3.0f;
            }
            r2 = 34.0f * k2;
            oc[0] = s_pmState == PM_COVER ? 0.45f : (s_pmState == PM_INVALID ? 0.95f : (s_pmState == PM_CANCEL ? 0.62f : 0.95f));
            oc[1] = s_pmState == PM_COVER ? 0.92f : (s_pmState == PM_INVALID ? 0.26f : (s_pmState == PM_CANCEL ? 0.62f : 0.92f));
            oc[2] = s_pmState == PM_COVER ? 0.40f : (s_pmState == PM_INVALID ? 0.18f : (s_pmState == PM_CANCEL ? 0.62f : 0.78f));
            for (j = 0; j < 40; j++) {
                vec3_t pp;
                float  a = (float)j * (2.0f * (float)M_PI / 40.0f), px, py, ds = H2 * 0.0028f;
                if (ds < 2.0f) {
                    ds = 2.0f;
                }
                pp[0] = s_pm[0] + r2 * (float)cos(a);
                pp[1] = s_pm[1] + r2 * (float)sin(a);
                pp[2] = s_pm[2] + 4.0f;
                if (!CG_SquadProject(pp, &px, &py)) {
                    continue;
                }
                oc[3] = 0.55f;
                cgi.R_SetColor(NULL);
                {
                    vec4_t dk = {0.0f, 0.0f, 0.0f, 0.5f};
                    cgi.R_SetColor(dk);
                    cgi.R_DrawStretchPic(px - ds * 0.5f - 1.0f, py - ds * 0.5f - 1.0f, ds + 2.0f, ds + 2.0f, 0, 0, 1, 1, wh);
                }
                oc[3] = 0.9f;
                cgi.R_SetColor(oc);
                cgi.R_DrawStretchPic(px - ds * 0.5f, py - ds * 0.5f, ds, ds, 0, 0, 1, 1, wh);
            }
            cgi.R_SetColor(NULL);
        }
        // the placement marker's word under it: MOVE / COVER / why not / CANCEL, and the range
        vec3_t q;
        float  lx, ly;
        VectorCopy(s_pm, q);
        q[2] += 8.0f;
        if (CG_SquadProject(q, &lx, &ly)) {
            vec4_t lc;
            char   txt[32];
            float  H = (float)cgs.glconfig.vidHeight;
            int    m = (int)(Distance(cg.refdef.vieworg, s_pm) * 0.0254f + 0.5f);
            lc[0] = s_pmState == PM_COVER ? 0.55f : (s_pmState == PM_INVALID ? 1.0f : 0.95f);
            lc[1] = s_pmState == PM_COVER ? 0.95f : (s_pmState == PM_INVALID ? 0.45f : 0.92f);
            lc[2] = s_pmState == PM_COVER ? 0.50f : (s_pmState == PM_INVALID ? 0.38f : 0.80f);
            if (s_pmState == PM_CANCEL) {
                lc[0] = lc[1] = lc[2] = 0.75f;
            }
            if (s_pmState == PM_ATTACK && CG_SqAttackShown()) {
                lc[0] = 1.0f; lc[1] = 0.62f; lc[2] = 0.22f;
            }
            lc[3] = 0.95f;
            if (s_pmState == PM_OPEN || s_pmState == PM_COVER || s_pmState == PM_ATTACK) {
                Com_sprintf(txt, sizeof(txt), "%s  %i m", (s_pmState == PM_ATTACK && !CG_SqAttackShown()) ? "MOVE" : s_pmWhy, m);
            } else {
                Com_sprintf(txt, sizeof(txt), "%s", s_pmWhy);
            }
            CG_SquadText(txt, lx, ly + H * 0.012f, H * 0.017f, lc);
            cgi.R_SetColor(NULL);
        }
    }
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
    s_sqDown = s_sqCancelled = 0;
    s_pmOn   = qfalse;
    s_sqHoldSent = 0;
    s_sqN      = 0;
    s_sqMarkOn = qfalse;
    s_sqStarMod = s_sqMarkMod = -1;
    CG_SquadCvars();
    cgi.Cvar_Set("sq_n", "0"); // userinfo: no order carried over (squadcmd.scr records the first value it sees as seen)
    cgi.Cvar_Set("sq_h", "0");
    cgi.Cvar_Set("coop_sqGhostOn", "0"); // [squadghost] until this map's server says so
    cgi.Cvar_Set("coop_sqStars", "none");
    cgi.Cvar_Set("coop_sqMark", "none");
    cgi.Cvar_Set("coop_hudSquad", ""); // no squad icon until this map's squadcmd.scr publishes one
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

/*
The squad's state as one icon (user 2026-11-16: "just one icon that shows what the squad is doing"), for the item row
above the health (cg_coopfeed.c, with the key under it) and the wheel's Squad slice. coop_hudSquad is published by
coop_mod/squadcmd.scr: the number of live men then f (following), h (holding), m (moving to a place; holding once
there). Art: docs/tools/gen_squad_icons.py.
*/
qhandle_t CG_CoopSquadStateIcon(void)
{
    static qhandle_t h[3];
    const char      *v;
    int              k;

    CG_SquadCvars();
    v = s_cvHud->string;
    if (!v[0] || v[0] == '-') {
        return 0;
    }
    while (*v >= '0' && *v <= '9') {
        v++;
    }
    k = (*v == 'h') ? 1 : ((*v == 'm') ? 2 : 0);
    if (!h[k]) {
        static const char *nm[3] = {"textures/hud/coop_sq_follow", "textures/hud/coop_sq_hold", "textures/hud/coop_sq_move"};
        h[k] = cgi.R_RegisterShaderNoMip(nm[k]);
    }
    return h[k];
}

// the wheel's Squad slice, its line under the name: what selecting it does now
const char *CG_CoopSquadWheelHint(void)
{
    const char *v;

    CG_SquadCvars();
    v = s_cvHud->string;
    while (*v >= '0' && *v <= '9') {
        v++;
    }
    return (*v == 'f') ? "Following - select to hold here" : "Holding - select to follow you";
}
