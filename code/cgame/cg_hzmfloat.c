/*
HZM [omahawater 2026-12-22, user: "how would these waves impact the higgins boats that are near the shore and lightweight
objects?" ... "implement that too"]

cg_hzmfloat.c - WHAT THE OMAHA SWELL DOES TO BOATS AND LIGHT THINGS. Everything here is DRAWN, NOT MOVED: the server's
origins, the boats' collision, the men's paths and the triggers never change. All of it needs the swell (CG_HzmSwellOn:
sv_omahaSwell, gl2) and is a function of place and cg.time (hzm_swell.h), so every client draws the same thing.

A. HULLS (cg_hzmSwellHulls 0 = off). A landing craft at rest on the sand is aground, not afloat: its bow stays where it is,
   the stern is lifted up to HULL_LIFT u by a crest under it and settles again, with a little roll. The lift scales with
   the water at the stern and is nothing on dry sand; a wreck or a boat lying askew moves a third of it. A hull lying still
   in deep water rides the swell slowly instead. Men, bodies, the ramp, fire and smoke inside the hull's box are drawn with
   the same shift, so nothing slides on the deck. The motion eases out while a player is aboard (the ramp scene, a man
   using the boat as cover inside it) and while the hull is driven by a script.
B. LIGHT THINGS (cg_hzmSwellFloats 0 = off). A life preserver, a helmet knocked off a man in the water, a severed limb and
   the pieces the map sets adrift (models/coop_float) lie on the surface, tilt with it, are carried forward by a crest and
   back in the trough; those set adrift work their way in to the wash line within some minutes and stay there, nudged by
   the larger waves. What is heavy stays on the bed.
C. SPRAY where a crest strikes a hull or one of the fixed things (the map's posts and hedgehogs: r_hzmSurfPosts).
*/
#include "cg_local.h"
#include "../qcommon/hzm_swell.h"

#define HULLS       40
#define HULL_BOW    262.0f      // the ramp's hinge, ahead of the model's origin
#define HULL_STERN  -300.0f
#define HULL_HALF   118.0f
#define HULL_LIFT   6.0f
#define LIFT_FROM   0.0f        // the water over its still level under the stern at which she begins to lift ...
#define LIFT_OVER   9.0f        // ... and how much more brings her to 0.76 of the full lift

typedef struct {
    int      num;
    vec3_t   org, f, l, u;
    float    yaw;
    qboolean wreck, well;
    // this frame's motion about the hinge: stern-up angle, roll (radians), heave
    float    a, b, h;
} hzmHull_t;

typedef struct {
    vec3_t org;
    int    seen, since;         // cg.time last in a snapshot; at rest since
    float  k;                   // 0 = held still .. 1 = moves with the water
    float  peak;                // the highest lift since it last lay down
    int    sndT;
} hzmHullState_t;

static hzmHull_t       s_hull[HULLS];
static int             s_hullN, s_hullFrame = -1;
static hzmHullState_t  s_hst[MAX_GENTITIES];
static hzmSwellSheet_t s_sh;
static float           s_K;

static float Bed(float y)
{
    return y < -1792.0f ? -576.0f : -576.0f + 0.09375f * (y + 1792.0f);
}

static float EtaT(float x, float y, double dt)
{
    return HzmSwell_Eta(&s_sh, x, y, cg.time * 0.001 + dt, s_K);
}

static float Soft(float v, float w)     // max(v, 0) without the corner
{
    float q = v / w;
    return q > 20.0f ? v : (q < -20.0f ? 0.0f : w * (float)log(1.0 + exp(q)));
}

static const char *ModelName(const entityState_t *s1)
{
    dtiki_t *tk;

    if (s1->modelindex <= 0 || s1->modelindex >= MAX_MODELS || !cgs.model_draw[s1->modelindex]) {
        return "";
    }
    tk = cgi.R_Model_GetHandle(cgs.model_draw[s1->modelindex]);
    return (tk && tk->name) ? tk->name : "";
}

static void HullMotion(hzmHull_t *h, hzmHullState_t *st)
{
    float  m = 0.0f, mL = 0.0f, mR = 0.0f, k, y, d, lift;
    int    i;

    h->a = h->b = h->h = 0.0f;
    if (st->k <= 0.0f || Distance(h->org, cg.refdef.vieworg) > 5200.0f) {
        return;
    }
    k = st->k * st->k * (3.0f - 2.0f * st->k);
    if (h->org[1] < -2816.0f) {
        // lying to in deep water: she rides it, slowly
        float bow = 0.0f, stern = 0.0f, port = 0.0f, stbd = 0.0f, heavy = h->wreck ? 0.22f : 0.8f;

        for (i = 0; i < 3; i++) {
            float q = 90.0f + 90.0f * i;
            bow += EtaT(h->org[0] + h->f[0] * q, h->org[1] + h->f[1] * q, -0.5);
            stern += EtaT(h->org[0] - h->f[0] * q, h->org[1] - h->f[1] * q, -0.5);
        }
        port = EtaT(h->org[0] + h->l[0] * 90.0f, h->org[1] + h->l[1] * 90.0f, -0.4);
        stbd = EtaT(h->org[0] - h->l[0] * 90.0f, h->org[1] - h->l[1] * 90.0f, -0.4);
        bow /= 3.0f;
        stern /= 3.0f;
        h->a = k * heavy * (stern - bow) / 360.0f;
        h->b = k * heavy * 0.6f * (port - stbd) / 180.0f;
        h->a = 0.045f * (float)tanh(h->a / 0.045f);
        h->b = 0.035f * (float)tanh(h->b / 0.035f);
        h->h = k * heavy * 0.5f * (bow + stern) + h->a * -HULL_BOW;     // about the middle, not the hinge
        return;
    }
    // aground. The water under the after half, both sides, over the last two thirds of a second: she is heavy
    for (i = 0; i < 3; i++) {
        static const float at[3] = {-290.0f, -200.0f, -90.0f}, wg[3] = {0.5f, 0.3f, 0.2f};
        float              q = at[i], x0 = h->org[0] + h->f[0] * q, y0 = h->org[1] + h->f[1] * q;
        mL += 0.5f * wg[i] * (EtaT(x0 + h->l[0] * 80.0f, y0 + h->l[1] * 80.0f, -0.15) + EtaT(x0 + h->l[0] * 80.0f, y0 + h->l[1] * 80.0f, -0.65));
        mR += 0.5f * wg[i] * (EtaT(x0 - h->l[0] * 80.0f, y0 - h->l[1] * 80.0f, -0.15) + EtaT(x0 - h->l[0] * 80.0f, y0 - h->l[1] * 80.0f, -0.65));
    }
    m = 0.5f * (mL + mR);
    y = h->org[1] + h->f[1] * (HULL_STERN + 60.0f);
    d = HzmSwell_WaterZ(&s_sh, y) - Bed(y);
    k *= HzmSwell_Step(8.0f, 46.0f, d) * (h->wreck ? 0.33f : 1.0f);
    lift = HULL_LIFT * (float)tanh(Soft(m - LIFT_FROM, 1.6f) / LIFT_OVER);
    h->a = k * lift / (HULL_BOW - HULL_STERN);
    h->b = k * 0.0175f * (float)tanh((mL - mR) / 9.0f) * (0.25f + 0.75f * lift / HULL_LIFT);
    // she comes down on the sand again: a slosh, now and then a creak, quiet
    lift *= k;
    if (lift > st->peak) {
        st->peak = lift;
    }
    if (st->peak > 2.4f && lift < 0.7f) {
        static int s_last;
        float      dist = Distance(h->org, cg.refdef.vieworg);

        st->peak = 0.0f;
        if (dist < 1500.0f && cg.time - st->sndT > 21000 + (h->num % 7) * 2300 && (cg.time - s_last > 5000 || cg.time < s_last)) {
            static const char *const nm[4] = {"sound/mechanics/row_boat_slow01.wav", "sound/characters/fs_metalcreak_02.wav",
                                              "sound/mechanics/row_boat_slow03.wav", "sound/characters/fs_woodcreak_04.wav"};
            int                      w = ((cg.time / 1000) * 7 + h->num) & 3;
            vec3_t                   at;

            VectorMA(h->org, -200.0f, h->f, at);
            at[2] += 40.0f;
            cgi.S_StartSound(at, ENTITYNUM_WORLD, CHAN_AUTO, cgi.S_RegisterSound(nm[w], 0), (w & 1) ? 0.22f : 0.40f, 220.0f,
                             (w & 1) ? 0.62f : 0.72f, 1500.0f, 0);
            st->sndT = s_last = cg.time;
        }
    } else if (lift < 0.2f) {
        st->peak = 0.0f;
    }
}

// is p (a drawn thing's place) inside hull h; loc: its place along, across, over
static qboolean InHull(const hzmHull_t *h, const vec3_t p, vec3_t loc)
{
    vec3_t d;

    VectorSubtract(p, h->org, d);
    loc[0] = DotProduct(d, h->f);
    loc[1] = DotProduct(d, h->l);
    loc[2] = DotProduct(d, h->u);
    return (loc[0] > HULL_STERN - 24.0f && loc[0] < HULL_BOW + 14.0f && fabs(loc[1]) < HULL_HALF && loc[2] > -14.0f && loc[2] < 190.0f) ? qtrue : qfalse;
}

// once a frame: the hulls in the snapshot, how each moves, and the list of those at rest for the water pass
static void HullFrame(void)
{
    static cvar_t *pOn = NULL, *pDbg;
    static int     s_pubT;
    int            i, j, n = 0;
    qboolean       on;

    if (s_hullFrame == cg.clientFrame) {
        return;
    }
    s_hullFrame = cg.clientFrame;
    if (!pOn) {
        pOn  = cgi.Cvar_Get("cg_hzmSwellHulls", "1", 0);
        pDbg = cgi.Cvar_Get("cg_hzmSwellDbg", "0", 0);
        cgi.Cvar_Get("r_hzmHulls", "", 0);
    }
    s_hullN = 0;
    if (!cg.snap || !CG_HzmSwellOn(NULL)) {
        return;
    }
    s_sh = *(const hzmSwellSheet_t *)CG_HzmSwellSheet(&s_K);
    on   = pOn->integer ? qtrue : qfalse;
    for (i = 0; i < cg.snap->numEntities && n < HULLS; i++) {
        const entityState_t *es = &cg.snap->entities[i];
        centity_t           *ce = &cg_entities[es->number];
        hzmHullState_t      *st;
        hzmHull_t           *h;
        const char          *nm;
        float                dt;
        qboolean             hold = qfalse, moved, tilted;

        if (es->eType != ET_MODELANIM && es->eType != ET_MODELANIM_SKEL && es->eType != ET_GENERAL) {
            continue;
        }
        nm = ModelName(es);
        if (!strstr(nm, "vehicles/") || !strstr(nm, "higgins") || strstr(nm, "door")) {
            continue;
        }
        h  = &s_hull[n++];
        st = &s_hst[es->number];
        memset(h, 0, sizeof(*h));
        h->num = es->number;
        VectorCopy(ce->lerpOrigin, h->org);
        AngleVectorsLeft(ce->lerpAngles, h->f, h->l, h->u);
        h->yaw   = ce->lerpAngles[YAW];
        tilted   = (fabs(AngleSubtract(ce->lerpAngles[PITCH], 0)) > 3.0f || fabs(AngleSubtract(ce->lerpAngles[ROLL], 0)) > 3.0f) ? qtrue : qfalse;
        h->wreck = (strstr(nm, "damage") || tilted) ? qtrue : qfalse;
        dt       = (cg.time - st->seen) * 0.001f;
        moved    = DistanceSquared(es->origin, st->org) > 0.02f ? qtrue : qfalse;
        if (dt < 0.0f || dt > 1.0f || moved) {
            if (dt < 0.0f || dt > 1.0f || DistanceSquared(es->origin, st->org) > 64.0f * 64.0f) {
                st->k    = 0.0f;      // another hull in this slot, or one that comes into view
                st->peak = 0.0f;
                st->sndT = 0;
            }
            VectorCopy(es->origin, st->org);
            st->since = cg.time;
        }
        st->seen = cg.time;
        if (dt < 0.0f || dt > 0.2f) {
            dt = 0.0f;
        }
        // a dry deck has no water drawn in it: whole boats whose deck (40 u over the keel) is not under
        h->well = (!h->wreck && h->org[2] + 40.0f > HzmSwell_WaterZ(&s_sh, h->org[1]) - 14.0f) ? qtrue : qfalse;
        // held still: driven by a script, or a player aboard
        if (!on || cg.time - st->since < 1500) {
            hold = qtrue;
        }
        if (!hold) {
            vec3_t loc;

            if (InHull(h, cg.predicted_player_state.origin, loc)) {
                hold = qtrue;
            }
            for (j = 0; j < cg.snap->numEntities && !hold; j++) {
                if (cg.snap->entities[j].eType == ET_PLAYER && !(cg.snap->entities[j].eFlags & EF_DEAD)
                    && InHull(h, cg.snap->entities[j].origin, loc)) {
                    hold = qtrue;
                }
            }
        }
        st->k += hold ? -dt / 0.8f : dt / 3.0f;
        st->k = st->k < 0.0f ? 0.0f : (st->k > 1.0f ? 1.0f : st->k);
        HullMotion(h, st);
        if (pDbg->integer > 1 && cg.time / 250 != (cg.time - cg.frametime) / 250 && Distance(h->org, cg.refdef.vieworg) < 1600.0f) {
            cgi.Printf("^~^~^ HULLDBG t=%d ent=%d y=%.0f k=%.2f wreck=%d well=%d lift=%.2f pitch=%.2f roll=%.2f heave=%.2f\n", cg.time, h->num, h->org[1], st->k,
                       h->wreck, h->well, h->a * (HULL_BOW - HULL_STERN), RAD2DEG(h->a), RAD2DEG(h->b), h->h);
        }
    }
    s_hullN = n;
    // for the water pass (tr_hzm_water.c HZM_ObsFrame): those that lie still or nearly; four times a second at most
    if (cg.time - s_pubT > 250 || cg.time < s_pubT) {
        static char s_was[1024];
        char        buf[1024];
        int         len = 0;

        s_pubT = cg.time;
        buf[0] = 0;
        for (i = 0; i < n && len < (int)sizeof(buf) - 40; i++) {
            const hzmHull_t      *h  = &s_hull[i];
            const hzmHullState_t *st = &s_hst[h->num];
            const centity_t      *ce = &cg_entities[h->num];
            float                 wz = HzmSwell_WaterZ(&s_sh, h->org[1]);

            if (h->org[1] < -3200.0f || h->org[1] > -500.0f || h->org[2] + 105.0f < wz || h->org[2] > wz + 20.0f) {
                continue;     // out of the map of the surf, under, or dry
            }
            if (cg.time - st->since < 300 && Distance(ce->currentState.origin, ce->nextState.origin) > 0.8f) {
                continue;     // under way: the water pass has her as a boat with a wake
            }
            len += Com_sprintf(buf + len, sizeof(buf) - len, "%.0f %.0f %.0f %d;", h->org[0], h->org[1], h->yaw, h->well);
        }
        if (strcmp(buf, s_was)) {
            Q_strncpyz(s_was, buf, sizeof(s_was));
            cgi.Cvar_Set("r_hzmHulls", buf);
        }
    }
}

// the map's fixed things that stand in the surf: x, y, reach (tr_hzm_water.c HZM_ObsBuild)
static float s_post[96][3];
static int   s_postN;

static void ReadPosts(void)
{
    static cvar_t *pPosts = NULL;
    static int     s_mod  = -1;
    const char    *s;

    if (!pPosts) {
        pPosts = cgi.Cvar_Get("r_hzmSurfPosts", "", 0);
    }
    if (pPosts->modificationCount == s_mod) {
        return;
    }
    s_mod   = pPosts->modificationCount;
    s_postN = 0;
    for (s = pPosts->string; s && *s && s_postN < 96;) {
        if (sscanf(s, "%f %f %f", &s_post[s_postN][0], &s_post[s_postN][1], &s_post[s_postN][2]) == 3) {
            s_postN++;
        }
        s = strchr(s, ';');
        if (s) {
            s++;
        }
    }
}

// a drifting piece goes round what stands in its way: how far aside at (x, y). x0 = its own lane, which settles the side
static float RoundThings(float x0, float x, float y)
{
    float l = 0.0f, r = 0.0f;       // the farthest any of them pushes it, to each side
    int   i;

    ReadPosts();
    for (i = 0; i < s_postN + s_hullN; i++) {
        qboolean post = i < s_postN ? qtrue : qfalse;
        float    px = post ? s_post[i][0] : s_hull[i - s_postN].org[0], py = post ? s_post[i][1] : s_hull[i - s_postN].org[1];
        float    R = post ? s_post[i][2] + 26.0f : 140.0f, L0 = post ? s_post[i][2] + 20.0f : 330.0f;
        float    dx = x - px, dy = (float)fabs(y - py), p;

        if (fabs(dx) >= R || dy >= L0 + 140.0f) {
            continue;
        }
        p = 1.0f - HzmSwell_Step(L0, L0 + 140.0f, dy);
        if (x0 >= px) {
            p *= R - dx;
            r = p > r ? p : r;
        } else {
            p *= R + dx;
            l = p > l ? p : l;
        }
    }
    return r - l;
}

/*
CG_HzmFloatPose - from CG_ModelAnim, when the model's place and axes are set and nothing has been attached yet: puts this
entity where the water has it. Returns 0 = untouched, 1 = moved by the water itself, 2 = by the hull it is in.
*/
int CG_HzmFloatPose(centity_t *cent, refEntity_t *model)
{
    static cvar_t *pFl = NULL;
    static int     s_wetT[MAX_GENTITIES], s_seenT[MAX_GENTITIES], s_mdl[MAX_GENTITIES];
    static int     s_heldT[MAX_GENTITIES];
    static float   s_lastZ[MAX_GENTITIES];
    static char    s_dry[MAX_GENTITIES];
    const entityState_t *s1 = &cent->currentState;
    const char          *nm;
    int                  i, num = s1->number, kind = 0;
    float                fill = 0.0f, x, y, wz, d0, surf, bed, draft, dd, afl, deep, ex, ey, T, h1, h2, up, sx, sy, rest = 0.0f, in = 1.0f, yaw = 0.0f, held = 0.0f;
    vec3_t               at;

    if (num < 0 || num >= ENTITYNUM_WORLD || !CG_HzmSwellOn(NULL) || (model->renderfx & (RF_FIRST_PERSON | RF_DEPTHHACK))
        || s1->parent != ENTITYNUM_NONE) {
        return 0;
    }
    HullFrame();
    if (model->origin[1] > s_sh.edgeY + 500.0f) {
        return 0;
    }
    nm = ModelName(s1);

    // --- the blood the map lays on the still water (coopified.scr coop_waterBlood: flat planes some 6 u above it, drawn
    // before the water). In a trough the water went down under them: a red filter with a ruled edge over the men and
    // obstacles standing there (bug-14187). Drawn below the deepest trough (-19.5 u) they show through water only.
    if (strstr(nm, "coop_bloodslick")) {
        if (model->origin[1] > -1400.0f || fabs(model->origin[2] - HzmSwell_WaterZ(&s_sh, model->origin[1])) > 12.0f) {
            return 0;       // a pool on the sand
        }
        model->origin[2] -= 34.0f;
        model->oldorigin[2] -= 34.0f;
        model->lightingOrigin[2] -= 34.0f;
        return 1;
    }

    // --- in or part of a hull
    for (i = 0; i < s_hullN; i++) {
        const hzmHull_t *h = &s_hull[i];
        vec3_t           loc, piv, d, v;
        float            a = h->a, b = h->b;
        qboolean         self = (h->num == num) ? qtrue : qfalse, door = qfalse, man;

        if (!self) {
            if (fabs(model->origin[0] - h->org[0]) > 460.0f || fabs(model->origin[1] - h->org[1]) > 460.0f) {
                continue;
            }
            if (strstr(nm, "higginsdoor")) {
                // hers if her hinge is where this one's is: shut they share an origin, open the door's lies round the hinge
                VectorMA(h->org, HULL_BOW, h->f, piv);
                door = Distance(piv, model->origin) < 330.0f ? qtrue : qfalse;
                if (!door) {
                    continue;
                }
                if (DotProduct(model->axis[0], h->f) < 0.92f) {
                    a = 0.0f;       // the ramp is down: it lies on the sand
                    b *= 0.35f;
                }
            } else if (strstr(nm, "higgins") || !InHull(h, model->origin, loc)) {
                continue;
            }
        }
        if (a == 0.0f && b == 0.0f && h->h == 0.0f) {
            return 2;
        }
        VectorMA(h->org, HULL_BOW, h->f, piv);
        VectorSubtract(model->origin, piv, d);
        loc[0] = DotProduct(d, h->f);
        loc[1] = DotProduct(d, h->l);
        loc[2] = DotProduct(d, h->u);
        if (!self && !door && loc[0] > 0.0f) {
            loc[0] = 0.0f;          // on the sill: nothing is pushed into the sand
        }
        // stern up by a, port side up by b, about the hinge (small angles)
        VectorSet(v, loc[2] * a, -loc[2] * b, -loc[0] * a + loc[1] * b + h->h);
        for (i = 0; i < 3; i++) {
            float s = h->f[i] * v[0] + h->l[i] * v[1] + h->u[i] * v[2];
            model->origin[i] += s;
            model->oldorigin[i] += s;
            model->lightingOrigin[i] += s;
        }
        man = (s1->eType == ET_PLAYER || (strstr(nm, "models/human/") && !(s1->eFlags & EF_DEAD))) ? qtrue : qfalse;
        if (!man) {
            for (i = 0; i < 3; i++) {
                float vf = DotProduct(model->axis[i], h->f), vl = DotProduct(model->axis[i], h->l), vu = DotProduct(model->axis[i], h->u);
                float nf = vf + vu * a, nl = vl - vu * b, nu = vu - vf * a + vl * b;
                int   k;

                for (k = 0; k < 3; k++) {
                    model->axis[i][k] = h->f[k] * nf + h->l[k] * nl + h->u[k] * nu;
                }
            }
            for (i = 0; i < 3; i++) {
                VectorNormalize(model->axis[i]);
            }
        }
        return 2;
    }

    // --- what the map plays at the still water's surface: shell plumes, bullet spouts, spray (bug-14194)
    if (strstr(nm, "fx_mortar_water") || strstr(nm, "fx/bh_water") || strstr(nm, "fx_water_spray") || strstr(nm, "fx_waterexplosion")
        || strstr(nm, "coop_waterwake")) {
        static vec3_t s_fxAt[MAX_GENTITIES];
        static int    s_fxMoved[MAX_GENTITIES], s_fxSeen[MAX_GENTITIES];

        if (cg.time - s_fxSeen[num] > 700 || cg.time < s_fxSeen[num]) {
            s_fxMoved[num] = 0;
        } else if (Distance(s_fxAt[num], model->origin) > 0.5f) {
            s_fxMoved[num] = cg.time;
        }
        VectorCopy(model->origin, s_fxAt[num]);
        s_fxSeen[num] = cg.time;
        wz = HzmSwell_WaterZ(&s_sh, model->origin[1]);
        // what moves is on a craft under way: she rides the swell herself and takes it along
        if ((s_fxMoved[num] && cg.time - s_fxMoved[num] < 1500) || model->origin[1] > s_sh.edgeY || model->origin[2] < wz - 45.0f
            || model->origin[2] > wz + 34.0f) {
            return 0;
        }
        up = EtaT(model->origin[0], model->origin[1], 0.0);
        model->origin[2] += up;
        model->oldorigin[2] += up;
        model->lightingOrigin[2] += up;
        return 1;
    }

    // --- light things
    if (!pFl) {
        pFl = cgi.Cvar_Get("cg_hzmSwellFloats", "1", 0);
    }
    if (!pFl->integer || s1->eType == ET_PLAYER) {
        return 0;
    }
    VectorCopy(model->origin, at);
    if (strstr(nm, "coop_float/")) {
        kind = 1;                                                   // set adrift by the map
    } else if (strstr(nm, "ifepreserver") || strstr(nm, "ifePreserver")) {
        kind = 2;
    } else if (s1->surfaces[30] & 0x01) {
        kind = 4;                                                   // a severed piece: its own place is origin2, not the hidden body's root
        VectorCopy(s1->origin2, at);
        if (at[0] == 0.0f && at[1] == 0.0f) {
            return 0;
        }
        at[2] -= 9.0f;                                              // origin2 is its lighting point, that much over the piece
    } else if (!(s1->eFlags & EF_DEAD) && (strstr(nm, "helmet") || strstr(nm, "Helmet"))) {
        kind = 3;                                                   // floats only if it is seen to fall in, see below
    }
    if (!kind || at[1] < -7000.0f || at[1] > s_sh.edgeY) {
        return 0;
    }
    T  = (cg.time - cgs.levelStartTime) * 0.001f;
    h1 = num * 0.6180340f;
    h1 -= (float)floor(h1);
    h2 = num * 0.7548777f;
    h2 -= (float)floor(h2);
    x = at[0];
    y = at[1];
    if (kind == 1) {
        // in toward the beach at 1.6 to 3 u a second, slower and slower, to its place in the wash line
        float yw = -905.0f + 62.0f * h2, D = yw - y, v = 1.6f + 1.4f * h1;

        if (strstr(nm, "helmet")) {
            // steel: it floats crown up for a few minutes, then a wave fills it and it goes down where it is
            float end = 190.0f + 230.0f * h1;

            fill = HzmSwell_Step(end, end + 5.0f, T);
            T    = T > end + 5.0f ? end + 5.0f : T;
        }

        if (D > 1.0f && T > 0.0f) {
            y += D * (1.0f - (float)exp(-v * T / D));
        }
        x += 22.0f * (float)sin(T / 97.0 + 6.28 * h1) + 9.0f * (float)sin(T / 41.0 + 6.28 * h2);
        x += RoundThings(at[0], x, y);
    }
    wz    = HzmSwell_WaterZ(&s_sh, y);
    bed   = Bed(y);
    d0    = wz - bed;
    draft = kind == 2 || kind == 1 ? 1.5f : (kind == 3 ? 3.0f : 2.0f);
    if (kind == 3 || kind == 4) {
        // it has to fall in while it is being watched: what lies on the bed when first seen is waterlogged
        qboolean under = (at[2] < wz + EtaT(x, y, 0.0) - draft) ? qtrue : qfalse;
        // a severed piece in water is kept at the still surface by the server (CoopLimbGib::Think): that one floats,
        // however it was first seen, and it goes down into a trough as well (bug-14193: it hung in the air there)
        qboolean level = (kind == 4 && d0 > 16.0f && fabs(at[2] - wz) < 14.0f) ? qtrue : qfalse;

        if (s_mdl[num] != s1->modelindex || cg.time - s_seenT[num] > 700 || cg.time < s_seenT[num]) {
            s_mdl[num]   = s1->modelindex;
            s_wetT[num]  = 0;
            s_dry[num]   = under ? 0 : 1;
            s_heldT[num] = level ? cg.time - 1000 : 0;
            s_lastZ[num] = at[2];
        }
        s_seenT[num] = cg.time;
        if (!level || fabs(at[2] - s_lastZ[num]) > 3.0f) {
            s_heldT[num] = 0;
        } else if (!s_heldT[num]) {
            s_heldT[num] = cg.time;
        }
        s_lastZ[num] = at[2];
        if (s_heldT[num]) {
            held = (cg.time - s_heldT[num]) / 900.0f;
            held = held > 1.0f ? 1.0f : held;
            held = held * held * (3.0f - 2.0f * held);
        }
        if (s_heldT[num] && !s_wetT[num] && (under || !s_dry[num])) {
            s_dry[num]  = 1;
            s_wetT[num] = s_heldT[num];
        }
        if (!s_dry[num] || (kind == 3 && (num & 1))) {
            return 0;       // every other helmet goes in upside down and fills
        }
        if (!s_wetT[num]) {
            if (!under && !s_heldT[num]) {
                return 0;
            }
            s_wetT[num] = s_heldT[num] ? s_heldT[num] : cg.time;
        }
        in = (cg.time - s_wetT[num]) / 900.0f;
        in = in > 1.0f ? 1.0f : in;
        in = in * in * (3.0f - 2.0f * in);
        if (d0 < draft + 2.0f) {
            return 0;
        }
    } else {
        rest = 0.6f;
    }
    // carried forward under a crest and back in the trough; in the wash only while there is water to carry it
    deep = HzmSwell_Step(14.0f, 34.0f, d0);
    ey   = deep * 0.42f * EtaT(x, y, -1.4) + (1.0f - deep) * 0.9f * Soft(EtaT(x, y, -0.45) - 1.5f, 1.2f);
    ey   = 17.0f * (float)tanh(ey / 17.0f) * HzmSwell_Step(-2.0f, 5.0f, d0) * in * (1.0f - fill);
    ex   = 0.22f * ey * (h2 - 0.5f) * 2.0f;
    x += ex;
    y += ey;
    surf = HzmSwell_WaterZ(&s_sh, y) + EtaT(x, y, 0.0);
    dd   = (surf - draft - (Bed(y) + rest)) * (1.0f - fill) - 6.0f * fill;
    afl  = HzmSwell_Step(0.0f, 7.0f, dd);
    up   = Bed(y) + rest + Soft(dd, 0.8f) - at[2];
    if (kind == 2 && d0 < 4.0f) {
        return 0;           // on the sand above the water: it lies where the map put it
    }
    if (kind == 3 || kind == 4) {
        if (up < 0.0f) {
            up *= held;
        }
        if (at[2] + up > surf + 2.0f && held <= 0.0f) {
            return 0;
        }
        // from the moment it goes under it is held at the surface; no rise from the bed
    }
    if (kind < 5) {
        static cvar_t *pDbg = NULL;

        if (!pDbg) {
            pDbg = cgi.Cvar_Get("cg_hzmSwellDbg", "0", 0);
        }
        if (pDbg->integer > 1 && cg.time / 500 != (cg.time - cg.frametime) / 500) {
            cgi.Printf("^~^~^ FLOATDBG t=%d ent=%d kind=%d at %.0f %.0f %.1f surf %.1f depth %.0f afloat %.2f %s\n", cg.time, num, kind, x, y, at[2] + up, surf, d0, afl,
                       COM_SkipPath((char *)nm));
        }
    }
    VectorSet(at, x - at[0], y - at[1], up);
    VectorAdd(model->origin, at, model->origin);
    VectorAdd(model->oldorigin, at, model->oldorigin);
    VectorAdd(model->lightingOrigin, at, model->lightingOrigin);
    if (kind == 4) {
        return 1;           // the piece hangs off a hidden body's root: turning the root would swing it
    }
    sx  = (EtaT(x + 24.0f, y, 0.0) - EtaT(x - 24.0f, y, 0.0)) / 48.0f * afl;
    sy  = (EtaT(x, y + 24.0f, 0.0) - EtaT(x, y - 24.0f, 0.0)) / 48.0f * afl;
    sx  = 0.42f * (float)tanh(sx / 0.42f) + 0.05f * afl * (float)sin(T * 1.3 + 6.28 * h1);
    sy  = 0.42f * (float)tanh(sy / 0.42f) + 0.05f * afl * (float)sin(T * 1.7 + 6.28 * h2);
    sx *= in;
    sy *= in;
    yaw = in * deep * (0.7f * (float)sin(T / 19.0 + 6.28 * h1) + 0.35f * (float)sin(T / 7.3 + 6.28 * h2));
    {
        vec3_t f, l, u, o[3];
        float  c = (float)cos(yaw), s = (float)sin(yaw);
        int    k;

        if (kind == 3) {
            // whatever way it tumbled, it lies crown up
            float n2;
            VectorSet(f, model->axis[0][0], model->axis[0][1], 0.0f);
            n2 = VectorLength(f);
            if (n2 < 0.05f) {
                VectorSet(f, 1.0f, 0.0f, 0.0f);
                n2 = 1.0f;
            }
            VectorScale(f, 1.0f / n2, f);
            for (k = 0; k < 3; k++) {
                f[k] = model->axis[0][k] + (f[k] - model->axis[0][k]) * in;
                u[k] = model->axis[2][k] + ((k == 2 ? 1.0f : 0.0f) - model->axis[2][k]) * in;
            }
            if (VectorNormalize(f) < 0.05f) {
                VectorSet(f, 1.0f, 0.0f, 0.0f);
            }
            VectorMA(u, -DotProduct(u, f), f, u);
            if (VectorNormalize(u) < 0.05f) {
                return 1;
            }
            CrossProduct(u, f, l);
            VectorCopy(f, model->axis[0]);
            VectorCopy(l, model->axis[1]);
            VectorCopy(u, model->axis[2]);
        }
        // the water's own frame at this place, and the model turned with it
        VectorSet(f, c, s, c * sx + s * sy);
        VectorNormalize(f);
        VectorSet(u, -sx, -sy, 1.0f);
        VectorMA(u, -DotProduct(u, f), f, u);
        VectorNormalize(u);
        CrossProduct(u, f, l);
        for (i = 0; i < 3; i++) {
            for (k = 0; k < 3; k++) {
                o[i][k] = model->axis[i][0] * f[k] + model->axis[i][1] * l[k] + model->axis[i][2] * u[k];
            }
        }
        AxisCopy(o, model->axis);
    }
    return 1;
}

// a dead man in the surf is carried a little with it: forward under a crest, back in the trough, never on the sand
float CG_HzmBodySurge(float x, float y, float d)
{
    if (!CG_HzmSwellOn(NULL)) {
        return 0.0f;
    }
    s_sh = *(const hzmSwellSheet_t *)CG_HzmSwellSheet(&s_K);
    return 9.0f * (float)tanh(0.25f * EtaT(x, y, -1.5) / 9.0f) * HzmSwell_Step(16.0f, 36.0f, d);
}

// is this place inside a hull (a man lying on its deck is not in the water)
qboolean CG_HzmInHull(const vec3_t p)
{
    vec3_t loc;
    int    i;

    if (!CG_HzmSwellOn(NULL)) {
        return qfalse;
    }
    HullFrame();
    for (i = 0; i < s_hullN; i++) {
        if (InHull(&s_hull[i], p, loc) && loc[2] > 12.0f) {
            return qtrue;
        }
    }
    return qfalse;
}

static qboolean Puff(const vec3_t o, float size, float rot, float al, int img)
{
    polyVert_t v[4];
    vec3_t     d, r, u;
    float      dist, c = (float)cos(rot) * size, s = (float)sin(rot) * size;
    int        k;

    VectorSubtract(o, cg.refdef.vieworg, d);
    dist = VectorLength(d);
    if (dist < 30.0f || dist > 1700.0f || DotProduct(d, cg.refdef.viewaxis[0]) < 0.0f) {
        return qfalse;
    }
    al *= HzmSwell_Step(30.0f, 150.0f, dist) * (1.0f - HzmSwell_Step(1100.0f, 1700.0f, dist));
    if (al < 0.012f) {
        return qfalse;
    }
    if (al > 1.0f) {
        al = 1.0f;
    }
    for (k = 0; k < 3; k++) {
        r[k] = cg.refdef.viewaxis[1][k] * c + cg.refdef.viewaxis[2][k] * s;
        u[k] = cg.refdef.viewaxis[2][k] * c - cg.refdef.viewaxis[1][k] * s;
    }
    for (k = 0; k < 4; k++) {
        float su = (k == 1 || k == 2) ? 1.0f : -1.0f, sv = (k >= 2) ? 1.0f : -1.0f;

        VectorMA(o, su, r, v[k].xyz);
        VectorMA(v[k].xyz, sv, u, v[k].xyz);
        v[k].st[0]       = su > 0.0f ? 1.0f : 0.0f;
        v[k].st[1]       = sv > 0.0f ? 1.0f : 0.0f;
        v[k].modulate[0] = 200;
        v[k].modulate[1] = 206;
        v[k].modulate[2] = 205;
        v[k].modulate[3] = (byte)(al * 255.0f);
    }
    cgi.R_AddPolyToScene(cgi.R_RegisterShader(va("coop_surfspray%d", img + 1)), 4, v, 0);
    return qtrue;
}

// seconds since the last crest of the 6.25 s train went by (x, y); *n its index
static float SinceCrest(float x, float y, float *n)
{
    float t  = (float)(cg.time % 1000000) * 0.001f;
    float ph = (t + HzmSwell_TauD(s_sh.edgeY - HZM_SWELL_EDGE_IN - y) + HzmSwell_TauX(x)) / 6.25f;

    *n = (float)floor(ph);
    return (ph - *n) * 6.25f;
}

// a throw of spray: np puffs over life seconds from a crest that struck at (x, y) age seconds ago, spread w along (tx, ty)
static int Strike(float x, float y, float tx, float ty, float w, float hgt, float size, float str, float age, float n, int np, int seed)
{
    int i, made = 0;

    for (i = 0; i < np; i++) {
        float  a1 = 43758.5453f * (float)sin(i * 12.9898 + n * 4.1414 + seed * 1.7), a2 = 24634.6345f * (float)sin(i * 39.3468 + n * 7.233 + seed * 2.1);
        float  a, z, al, q;
        vec3_t o;

        a1 -= (float)floor(a1);
        a2 -= (float)floor(a2);
        a = (age - 0.22f * a2) / (0.75f + 0.5f * a1);     // 0..1 of this puff's life
        if (a <= 0.0f || a >= 1.0f) {
            continue;
        }
        q    = (i + a1) / np * 2.0f - 1.0f;
        o[0] = x + tx * w * q + (a2 - 0.5f) * 10.0f;
        o[1] = y + ty * w * q - 8.0f * a + (a1 - 0.5f) * 10.0f;
        z    = hgt * (0.45f + 0.8f * a2) * 4.0f * a * (1.0f - 0.92f * a);
        o[2] = HzmSwell_WaterZ(&s_sh, o[1]) + EtaT(o[0], o[1], 0.0) + 3.0f + z;
        al   = str * 0.62f * (float)pow(sin(3.14159265 * a), 0.6) * (1.0f - 0.45f * a);
        if (Puff(o, size * (0.45f + 0.75f * a) * (0.7f + 0.6f * a1), 6.2831853f * a1 + (a2 - 0.5f) * a, al, (int)(a2 * 2.999f))) {
            made++;
        }
    }
    return made;
}

void CG_HzmSurfStrikes(void)
{
    static cvar_t *pOn = NULL;
    int            i, made = 0;

    if (!pOn) {
        pOn = cgi.Cvar_Get("cg_hzmSwellSpray", "1", 0);
    }
    if (pOn->value <= 0.0f || !CG_HzmSwellOn(NULL)) {
        return;
    }
    HullFrame();
    ReadPosts();
    for (i = 0; i < s_hullN && made < 90; i++) {
        const hzmHull_t *h = &s_hull[i];
        float            x, y, n, age, eta, wz, str;
        int              side;

        if (Distance(h->org, cg.refdef.vieworg) > 1800.0f || h->org[2] + 100.0f < HzmSwell_WaterZ(&s_sh, h->org[1]) || cg.time - s_hst[h->num].since < 400) {
            continue;
        }
        x  = h->org[0] + h->f[0] * HULL_STERN;
        y  = h->org[1] + h->f[1] * HULL_STERN;
        wz = HzmSwell_WaterZ(&s_sh, y);
        if (wz - Bed(y) < 10.0f || y < -3400.0f) {
            continue;
        }
        age = SinceCrest(x, y, &n) + 0.25f;                      // it strikes a little before the top is there
        if (age > 6.25f) {
            age -= 6.25f;
            n += 1.0f;
        }
        if (age < 1.6f) {
            eta = EtaT(x, y, 0.25 - age);                         // how high this crest stood
            str = HzmSwell_Step(8.0f, 34.0f, eta);
            made += Strike(x, y, h->l[0], h->l[1], 98.0f, 16.0f + 34.0f * str, 26.0f, str, age, n, 11, h->num);
        }
        // along both sides as the crest runs up her
        for (side = -1; side <= 1; side += 2) {
            int q;
            for (q = 0; q < 3; q++) {
                float along = HULL_STERN + 110.0f + 150.0f * q;
                x = h->org[0] + h->f[0] * along + h->l[0] * side * 112.0f;
                y = h->org[1] + h->f[1] * along + h->l[1] * side * 112.0f;
                if (HzmSwell_WaterZ(&s_sh, y) - Bed(y) < 8.0f) {
                    continue;
                }
                age = SinceCrest(x, y, &n);
                if (age < 1.4f) {
                    str = 0.7f * HzmSwell_Step(8.0f, 34.0f, EtaT(x, y, -age));
                    made += Strike(x, y, h->f[0], h->f[1], 60.0f, 8.0f + 14.0f * str, 16.0f, str, age, n, 3, h->num * 7 + q * 2 + side);
                }
            }
        }
    }
    for (i = 0; i < s_postN && made < 150; i++) {
        float x = s_post[i][0], y = s_post[i][1], r = s_post[i][2], n, age, str;

        if (fabs(x - cg.refdef.vieworg[0]) > 1300.0f || fabs(y - cg.refdef.vieworg[1]) > 1300.0f) {
            continue;
        }
        age = SinceCrest(x, y - r, &n) + 0.12f;
        if (age > 6.25f) {
            age -= 6.25f;
            n += 1.0f;
        }
        if (age < 1.3f) {
            str = HzmSwell_Step(9.0f, 34.0f, EtaT(x, y - r, 0.12 - age));
            if (str > 0.05f) {
                made += Strike(x, y - r * 0.5f, 1.0f, 0.0f, r, 10.0f + 22.0f * str, 9.0f + 0.22f * r, 0.85f * str, age, n, r > 12.0f ? 5 : 3, i + 200);
            }
        }
    }
}
