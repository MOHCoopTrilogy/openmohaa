/*
===========================================================================
Copyright (C) 2023 the OpenMoHAA team

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

OpenMoHAA source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with OpenMoHAA source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/

// DESCRIPTION:
// Temporary models effects

#include "cg_local.h"
#include "cg_commands.h"
#include "tiki.h"

cvar_t *cg_showtempmodels;
qboolean CG_HzmConvFxMap(void);
cvar_t *cg_max_tempmodels;
cvar_t *cg_cullTempModels;   // HZM coop - PVS-cull tempmodels so brass/debris/FX don't render through walls
cvar_t *cg_reserve_tempmodels;
cvar_t *cg_detail;
cvar_t *cg_effectdetail;
cvar_t *cg_effect_physicsrate;

extern refEntity_t *current_entity;
extern int          current_entity_number;
extern centity_t   *current_centity;
extern float        current_scale;
extern dtiki_t     *current_tiki;

extern Event EV_Client_Swipe;
extern Event EV_Client_SwipeOn;
extern Event EV_Client_SwipeOff;

//=============
// HZM coop [perf1 A1] cg_hzmTempLeaf - "is this temp model in a part of the map the camera can see?" without a
// map-tree walk per particle per frame (4.9 % of a quiet Omaha frame). The leaf is kept with the particle and
// looked up again when it is cg_hzmTempLeafMs old or the particle is cg_hzmTempLeafDist units from where it was
// looked up. The view leaf is fresh every frame; only the particle's own leaf is remembered.
// It can only err one way: a remembered leaf that says HIDDEN is never trusted - the particle is looked up again
// at once - so nothing is ever hidden that the old code would draw. What can happen is a particle that has just
// crossed into a hidden leaf being drawn for a few more frames (as retail always drew it).
// 0 = a lookup every frame (the old code), 1 = remembered, 2 = both, differences counted (^~^~^ TEMPLEAF).
//=============
static cvar_t *cg_hzmTempLeaf;

// [smoke&fire Phase 1] SPRITE REMAP (cg_hzmSprRemap, flags 0, default 0 = off). Our own smoke art replaces a retail
// smoke sprite EVERYWHERE it is drawn - the ~1,190 weapon muzzle-smoke blocks, every volumetric (VSS) plume, chimneys -
// without editing those tiks. Table: scripts/coop_sprremap.txt in the fx pak ("from.spr to.spr" lines, "exclude <map
// prefix>" lines: Omaha and the disc missions keep the retail look). Remapped by HANDLE after registration (an int
// compare per particle), re-read on every map; live: flipping the cvar takes effect on the next frame.
#define HZM_SPRREMAP_MAX 32
static int s_hzmRemapFrom[HZM_SPRREMAP_MAX], s_hzmRemapTo[HZM_SPRREMAP_MAX], s_hzmRemapN = -1;
static char s_hzmRemapMap[MAX_QPATH];
static cvar_t *cg_hzmSprRemap;

static void CG_HzmSprRemapLoad(void)
{
    char *buf = NULL;
    char       *p;
    const char *tok;
    char  from[MAX_QPATH];
    int   excluded = 0;

    s_hzmRemapN = 0;
    Q_strncpyz(s_hzmRemapMap, cgs.mapname, sizeof(s_hzmRemapMap));
    if (cgi.FS_ReadFile("scripts/coop_sprremap.txt", (void **)&buf, qtrue) <= 0 || !buf) {
        return;
    }
    p = buf;
    for (;;) {
        tok = COM_Parse(&p);
        if (!tok || !tok[0]) {
            break;
        }
        if (!Q_stricmp(tok, "exclude")) {
            tok = COM_Parse(&p);
            // map prefix, matched against "maps/<name>"
            if (tok && tok[0] && !Q_stricmpn(cgs.mapname + 5, tok, strlen(tok))) {
                excluded = 1;
            }
            continue;
        }
        Q_strncpyz(from, tok, sizeof(from));
        tok = COM_Parse(&p);
        if (!tok || !tok[0] || s_hzmRemapN >= HZM_SPRREMAP_MAX) {
            break;
        }
        s_hzmRemapFrom[s_hzmRemapN] = cgi.R_RegisterModel(from);
        s_hzmRemapTo[s_hzmRemapN]   = cgi.R_RegisterModel(tok);
        if (s_hzmRemapFrom[s_hzmRemapN] && s_hzmRemapTo[s_hzmRemapN]) {
            s_hzmRemapN++;
        }
    }
    cgi.FS_FreeFile(buf);
    if (excluded) {
        s_hzmRemapN = 0;
    }
    cgi.Printf("^~^~^ SPRREMAP %s: %d entries%s\n", cgs.mapname, s_hzmRemapN, excluded ? " (map excluded)" : "");
}

int CG_HzmSprRemap(int hModel)
{
    int i;
    if (!cg_hzmSprRemap) {
        cg_hzmSprRemap = cgi.Cvar_Get("cg_hzmSprRemap", "0", 0);
    }
    if (!cg_hzmSprRemap->integer || !hModel) {
        return hModel;
    }
    if (s_hzmRemapN < 0 || Q_stricmp(s_hzmRemapMap, cgs.mapname)) {
        CG_HzmSprRemapLoad();
    }
    for (i = 0; i < s_hzmRemapN; i++) {
        if (s_hzmRemapFrom[i] == hModel) {
            return s_hzmRemapTo[i];
        }
    }
    return hModel;
}
// [smoke&fire D7] the tik keyword `spritegridlighting` set T2_SPRITEGRIDLIGHTING and nothing read it (only `collision`
// lit smoke). 1 = mark such particles RF_HZM_GRIDLIT; the gl2 renderer lights them if their shader is not additive.
// Flags 0, default 0 (old look) until the user signs it off.
static cvar_t *cg_hzmSmokeGridLight;
static cvar_t *cg_hzmTempLeafMs;
static cvar_t *cg_hzmTempLeafDist;
static struct {
    int checked, hiddenWrongly, drawnLonger;
    int asked, lookups;
    int lastPrint;
} s_tempLeafStat;

//=============
// HZM coop [brass depth 2026-10-25] A tempmodel spawned from the FIRST-PERSON gun (casing, gun smoke) inherited the view
// weapon's RF_DEPTHHACK, so its depth was compressed into the weapon range and it was drawn in front of every wall and crate
// (and for the 45 s coop_brassLife that the brass now stays). A free tempmodel is a WORLD object: it keeps the weapon treatment
// only while the weapon projection really differs from the world one (ADS zoom: r_weaponfovx / shift) AND it is younger than
// 250 ms (still at the port), and then only while the eye can see it.
//=============
static qboolean CG_HzmWeaponProjSame(void)
{
    return (fabsf(cg_fAdsWeaponFov - cg.refdef.fov_x) < 0.05f && CG_AdsPoseFactor() < 0.001f) ? qtrue : qfalse;
}

static qboolean CG_HzmFreeTempVisible(const vec3_t org)
{
    trace_t tr;

    CG_Trace(&tr, cg.refdef.vieworg, vec3_origin, vec3_origin, org, ENTITYNUM_NONE, CONTENTS_SOLID, qfalse, qfalse, "BrassVis");
    return tr.fraction > 0.98f ? qtrue : qfalse;
}

/*
HZM volsmoke [2026-11-24, PLAN 6b] the SITE of a volume-smoke marker, for the gl2 pass (tr_hzm_volsmoke.c): how far up
the first roof is (0 = open sky within 320 u -> outdoors) and how far the ground drops within 160 u (the low ground a
bank pools into). Written into the marker's axis[0] (x roof, y drop, z = 77 as a validity tag); the marker's own
orientation is meaningless (it is never drawn where the volume runs, and its stage is invisible). Traced once per
marker (a marker never moves) and cached by tempmodel + creation time: at most 5 traces when a marker appears.
*/
typedef struct {
    const ctempmodel_t *p;
    int                 created;
    float               roof, drop;
} hzmVsSite_t;
static hzmVsSite_t s_hzmVsSite[32];
static int         s_hzmVsSiteNext;

static void CG_HzmVolSmokeSite(const ctempmodel_t *p, refEntity_t *ent)
{
    static const float off[4][2] = {{160, 0}, {-160, 0}, {0, 160}, {0, -160}};
    trace_t            tr;
    vec3_t             a, b;
    float              roof = 0.0f, drop = 0.0f, g0;
    int                i;

    for (i = 0; i < 32; i++) {
        if (s_hzmVsSite[i].p == p && s_hzmVsSite[i].created == p->cgd.createTime) {
            break;
        }
    }
    if (i == 32) {
        // roof: straight up from just above the marker
        VectorCopy(ent->origin, a);
        a[2] += 16.0f;
        VectorCopy(a, b);
        b[2] += 320.0f;
        CG_Trace(&tr, a, vec3_origin, vec3_origin, b, ENTITYNUM_NONE, CONTENTS_SOLID, qfalse, qfalse, "VolSmokeRoof");
        if (tr.fraction < 1.0f && !(tr.surfaceFlags & SURF_SKY)) {
            roof = 16.0f + tr.fraction * 320.0f;
        }
        // ground under the marker, then at four points around it: the deepest drop below it
        VectorCopy(ent->origin, a);
        a[2] += 32.0f;
        VectorCopy(a, b);
        b[2] -= 256.0f;
        CG_Trace(&tr, a, vec3_origin, vec3_origin, b, ENTITYNUM_NONE, CONTENTS_SOLID, qfalse, qfalse, "VolSmokeGround");
        g0 = tr.endpos[2];
        for (i = 0; i < 4; i++) {
            a[0] = ent->origin[0] + off[i][0];
            a[1] = ent->origin[1] + off[i][1];
            a[2] = g0 + 48.0f;
            VectorCopy(a, b);
            b[2] = g0 - 256.0f;
            CG_Trace(&tr, a, vec3_origin, vec3_origin, b, ENTITYNUM_NONE, CONTENTS_SOLID, qfalse, qfalse, "VolSmokeGround");
            if (!tr.startsolid && tr.fraction < 1.0f && g0 - tr.endpos[2] > drop) {
                drop = g0 - tr.endpos[2];
            }
        }
        i = s_hzmVsSiteNext;
        s_hzmVsSiteNext = (s_hzmVsSiteNext + 1) & 31;
        s_hzmVsSite[i].p       = p;
        s_hzmVsSite[i].created = p->cgd.createTime;
        s_hzmVsSite[i].roof    = roof;
        s_hzmVsSite[i].drop    = drop;
    }
    ent->axis[0][0] = s_hzmVsSite[i].roof;
    ent->axis[0][1] = s_hzmVsSite[i].drop;
    ent->axis[0][2] = 77.0f;
}

static qboolean CG_HzmTempModelInView(ctempmodel_t *p, int viewLeafNum, const vec3_t org)
{
    int      mode = cg_hzmTempLeaf->integer;
    qboolean fresh, vis;
    vec3_t   d;

    if (!mode) {
        return cgi.CM_LeafInPVS(viewLeafNum, cgi.CM_PointLeafnum(org));
    }

    s_tempLeafStat.asked++;
    fresh = qfalse;
    VectorSubtract(org, p->hzmLeafOrg, d);
    if (p->hzmLeaf < 0
        || (unsigned int)(cg.time - p->hzmLeafTime) >= (unsigned int)cg_hzmTempLeafMs->integer
        || DotProduct(d, d) > cg_hzmTempLeafDist->value * cg_hzmTempLeafDist->value) {
        fresh = qtrue;
    } else if (!cgi.CM_LeafInPVS(viewLeafNum, p->hzmLeaf)) {
        fresh = qtrue;    // never hide on a remembered leaf
    }
    if (fresh) {
        p->hzmLeaf     = cgi.CM_PointLeafnum(org);
        p->hzmLeafTime = cg.time;
        VectorCopy(org, p->hzmLeafOrg);
        s_tempLeafStat.lookups++;
    }
    vis = cgi.CM_LeafInPVS(viewLeafNum, p->hzmLeaf);

    if (mode >= 2) {
        qboolean old = cgi.CM_LeafInPVS(viewLeafNum, cgi.CM_PointLeafnum(org));

        s_tempLeafStat.checked++;
        if (old && !vis) {
            s_tempLeafStat.hiddenWrongly++;
        } else if (!old && vis) {
            s_tempLeafStat.drawnLonger++;
        }
        if (cg.time - s_tempLeafStat.lastPrint >= 2000 || cg.time < s_tempLeafStat.lastPrint) {
            cgi.Printf(
                "^~^~^ TEMPLEAF verify (checked/DIFFERENT) %d/%d = hidden wrongly | drawn a moment longer %d | map "
                "lookups %d of %d\n",
                s_tempLeafStat.checked,
                s_tempLeafStat.hiddenWrongly,
                s_tempLeafStat.drawnLonger,
                s_tempLeafStat.lookups,
                s_tempLeafStat.asked
            );
            s_tempLeafStat.lastPrint = cg.time;
        }
        vis = old;    // the verify mode always acts on the old answer
    }
    return vis;
}

//=============
// AllocateTempModel
//=============
ctempmodel_t *ClientGameCommandManager::AllocateTempModel(void)
{
    ctempmodel_t *p;

    p = m_free_tempmodels;
    if (!p) {
        // no free entities
        return NULL;
    }

    m_free_tempmodels = m_free_tempmodels->next;

    // link into the active list
    p->next                        = m_active_tempmodels.next;
    p->prev                        = &m_active_tempmodels;
    m_active_tempmodels.next->prev = p;
    m_active_tempmodels.next       = p;

    p->hzmLeaf = -1;    // HZM coop [perf1 A1] a reused temp model starts with no remembered leaf

    return p;
}

//===============
// FreeTempModel
//===============
void ClientGameCommandManager::FreeTempModel(ctempmodel_t *p)
{
    if (!p->prev) {
        cgi.Error(ERR_DROP, "CCM::FreeTempModel: not active");
    }

    RemoveClientEntity(p->number, p->cgd.tiki, NULL, p);

    if (m_active_tempmodels.next == p) {
        // use the next active temp model
        m_active_tempmodels.next = p->next;
    }

    // remove from the doubly linked active list
    p->prev->next = p->next;
    p->next->prev = p->prev;

    // the free list is only singly linked
    p->next           = m_free_tempmodels;
    m_free_tempmodels = p;

    if (p->m_spawnthing) {
        p->m_spawnthing->numtempmodels--;
        // delete unused spawnthings
        if (!p->m_spawnthing->numtempmodels) {
            m_emitters.RemoveObject(p->m_spawnthing);

            if (p->m_spawnthing == m_spawnthing) {
                m_spawnthing = NULL;
            }

            delete p->m_spawnthing;
        }

        p->m_spawnthing = NULL;
    }
}

//===============
// FreeAllTempModels
//===============
void ClientGameCommandManager::FreeAllTempModels(void)
{
    ctempmodel_t *p, *next;

    // Go through all the temp models and run the physics if necessary,
    // then add them to the ref
    p = m_active_tempmodels.prev;
    for (; p != &m_active_tempmodels; p = next) {
        // grab next now, so if the local entity is freed we still have it
        next = p->prev;
        FreeTempModel(p);
    }
}

//===============
// FreeSomeTempModels
//===============
void ClientGameCommandManager::FreeSomeTempModels(void)
{
    ctempmodel_t *model;
    int           count = 0;
    unsigned int  i;
    unsigned int  numToFree;

    if (!m_free_tempmodels) {
        return;
    }

    for (model = m_active_tempmodels.prev; model != &m_active_tempmodels; model = model->prev) {
        count++;
    }

    // HZM coop [convfx] converted maps carry the original's own particle systems, which need more room
    // than the archived default; the user's cvar is left alone
    int hzmMax = cg_max_tempmodels->integer;
    if (hzmMax < 3200 && CG_HzmConvFxMap()) {
        hzmMax = 3200;
    }
    // HZM [sh_drop 2026-12-07] t1l1's air war (3D sky rooms: impostor streams, canopy streams, crash sites) keeps
    // ~6 k long-lived particles alive; under the archived 4000 the oldest - the planes and chutes - were evicted
    {
        static cvar_t *hzmT1l1Pool = NULL;
        if (!hzmT1l1Pool) {
            hzmT1l1Pool = cgi.Cvar_Get("cg_hzmT1l1FxPool", "8000", 0);
        }
        if (hzmT1l1Pool->integer > hzmMax && strstr(cgs.mapname, "t1l1")) {
            hzmMax = hzmT1l1Pool->integer > MAX_TEMPMODELS ? MAX_TEMPMODELS : hzmT1l1Pool->integer;
        }
    }

    if (cg_reserve_tempmodels->integer <= (hzmMax - count)) {
        // nothing to free
        return;
    }

    numToFree = cg_reserve_tempmodels->integer - (hzmMax - count);

    for (i = 0; i < numToFree; i++) {
        FreeTempModel(m_active_tempmodels.prev);
    }
}

//===============
// FreeSpawnthing
//===============
void ClientGameCommandManager::FreeSpawnthing(spawnthing_t *sp)
{
    ctempmodel_t *model;
    ctempmodel_t *prev;

    if (sp->numtempmodels) {
        for (model = m_active_tempmodels.prev; model != &m_active_tempmodels; model = prev) {
            prev = model->prev;

            if (model->m_spawnthing == sp) {
                FreeTempModel(model);
            }
        }
    } else {
        m_emitters.RemoveObject(sp);

        if (sp == m_spawnthing) {
            m_spawnthing = NULL;
        }

        delete sp;
    }
}

//===============
// ResetTempModels
//===============
void ClientGameCommandManager::ResetTempModels(void)
{
    // Go through all the active tempmodels and free them
    ctempmodel_t *p, *next;

    p = m_active_tempmodels.prev;
    for (; p != &m_active_tempmodels; p = next) {
        next = p->prev;
        FreeTempModel(p);
    }
}

static int lastTempModelFrameTime = 0;
int        next_tempmodel_warning = 0;

void CG_ResetTempModels(void)
{
    commandManager.ResetTempModels();
    lastTempModelFrameTime = cg.time;
}

//=============
// InitializeTempModels
//=============
void ClientGameCommandManager::InitializeTempModels(void)
{
    int i;
    int numtempmodels = MAX_TEMPMODELS;

    m_active_tempmodels.next = &m_active_tempmodels;
    m_active_tempmodels.prev = &m_active_tempmodels;

    m_free_tempmodels = &m_tempmodels[0];

    for (i = 0; i < numtempmodels - 1; i++) {
        m_tempmodels[i].next = &m_tempmodels[i + 1];
    }
    m_tempmodels[numtempmodels - 1].next = NULL;
}

void ClientGameCommandManager::InitializeTempModelCvars(void)
{
    cg_showtempmodels = cgi.Cvar_Get("cg_showtempmodels", "0", 0);
    cg_detail         = cgi.Cvar_Get("detail", "1", CVAR_ARCHIVE);

    cg_effectdetail = cgi.Cvar_Get("cg_effectdetail", "0.2", CVAR_ARCHIVE);
    cgi.Cvar_CheckRange(cg_effectdetail, 0.2, 1.0, qfalse);

    cg_effect_physicsrate = cgi.Cvar_Get("cg_effect_physicsrate", "10", CVAR_ARCHIVE);
    cg_max_tempmodels     = cgi.Cvar_Get("cg_max_tempmodels", "1100", CVAR_ARCHIVE);
    cgi.Cvar_CheckRange(cg_max_tempmodels, 200, MAX_TEMPMODELS, qtrue);

    cg_reserve_tempmodels = cgi.Cvar_Get("cg_reserve_tempmodels", "200", CVAR_ARCHIVE);

    // HZM coop - 1 = skip drawing tempmodels (brass casings, debris, blood, smoke) whose leaf is not in
    // the view PVS, so they no longer show through walls. Marks/decals already do this; tempmodels did not.
    cg_cullTempModels = cgi.Cvar_Get("cg_cullTempModels", "1", CVAR_ARCHIVE);
    // HZM coop [perf1 A1] see CG_HzmTempModelInView. Tuning switches, not archived.
    cg_hzmTempLeaf     = cgi.Cvar_Get("cg_hzmTempLeaf", "1", 0);
    cg_hzmSmokeGridLight = cgi.Cvar_Get("cg_hzmSmokeGridLight", "0", 0);
    // HZM coop [2026-12-15] coop_smokeFix (renderer gl2 smoke lighting + VSS / volumetric eye fade) is map-scoped:
    // a map's script stuffs "set coop_smokeFix 1" after spawn (SEC2 admits coop_*), every level load clears it here.
    cgi.Cvar_Get("coop_smokeFix", "0", 0);
    cgi.Cvar_Set("coop_smokeFix", "0");
    // HZM coop [2026-12-15] coop_fireLightDist (HZM firelight cull range, cg_commands.cpp) is map-scoped too: t1l1 stuffs
    // 4500 for the burning house; every level load puts the default back (a mission can end by disconnect or map change).
    cgi.Cvar_Get("coop_fireLightDist", "1500", 0);
    cgi.Cvar_Set("coop_fireLightDist", "1500");
    cg_hzmTempLeafMs   = cgi.Cvar_Get("cg_hzmTempLeafMs", "100", 0);
    cg_hzmTempLeafDist = cgi.Cvar_Get("cg_hzmTempLeafDist", "24", 0);

    if (cg_max_tempmodels->integer > MAX_TEMPMODELS) {
        // 2.40 sets the integer value directly rather than calling Cvar_Set()
        //cg_max_tempmodels->integer = MAX_TEMPMODELS
        cgi.Cvar_Set("cg_max_tempmodels", va("%i", MAX_TEMPMODELS));
    }

    if (cg_reserve_tempmodels->integer * 5 > cg_max_tempmodels->integer) {
        // 2.40 sets the integer value directly rather than calling Cvar_Set()
        //cg_reserve_tempmodels->integer = cg_max_tempmodels->integer / 5;
        cgi.Cvar_Set("cg_reserve_tempmodels", va("%i", cg_max_tempmodels->integer / 5));
    }
}

//===============
// AnimateTempModel - animate temp models
//===============
void ClientGameCommandManager::AnimateTempModel(ctempmodel_t *p, Vector origin, refEntity_t *newEnt)
{
    int   numframes;
    int   deltatime;
    int   frametime;
    float prev;

    // This code is for animating tempmodels that are spawned from the client
    // side

    if (!p->cgd.tiki) {
        return;
    }

    // Calc frame stuff
    frametime = 1000.0f * cgi.Anim_Frametime(p->cgd.tiki, p->ent.frameInfo[0].index);
    deltatime = cg.time - p->lastAnimTime;
    numframes = cgi.Anim_NumFrames(p->cgd.tiki, p->ent.frameInfo[0].index);

    if (!p->addedOnce) {
        // Process entry commands
        CG_ProcessEntityCommands(TIKI_FRAME_ENTRY, p->ent.frameInfo[0].index, -1, &p->ent, NULL);
    }

    if (numframes < 2) {
        return;
    }

    // Go through all the frames, and process any commands associated with the
    // tempmodel as well
    prev = deltatime;
    while (deltatime >= frametime) {
        deltatime -= frametime;
        p->lastAnimTime += frametime;
        p->ent.wasframe = (p->ent.wasframe + 1) % numframes;
        CG_ProcessEntityCommands(p->ent.wasframe, p->ent.frameInfo[0].index, -1, &p->ent, NULL);

        if (deltatime == prev) {
            break;
        }

        prev = deltatime;
    }
}

//===============
// UpdateSwarm
//===============
void ClientGameCommandManager::UpdateSwarm(ctempmodel_t *p)
{
    if (p->cgd.swarmfreq == 0) {
        return;
    }

    // If the frequency is hit, set a new velocity
    if (!(rand() % p->cgd.swarmfreq)) {
        p->cgd.velocity.x = crandom() * p->cgd.swarmmaxspeed;
        p->cgd.velocity.y = crandom() * p->cgd.swarmmaxspeed;
        p->cgd.velocity.z = crandom() * p->cgd.swarmmaxspeed;
    }

    // Try to move toward the origin by the specified delta
    if (p->cgd.origin.x < p->cgd.parentOrigin.x) {
        p->cgd.velocity.x += p->cgd.swarmdelta;
    } else {
        p->cgd.velocity.x -= p->cgd.swarmdelta;
    }

    if (p->cgd.origin.y < p->cgd.parentOrigin.y) {
        p->cgd.velocity.y += p->cgd.swarmdelta;
    } else {
        p->cgd.velocity.y -= p->cgd.swarmdelta;
    }

    if (p->cgd.origin.z < p->cgd.parentOrigin.z) {
        p->cgd.velocity.z += p->cgd.swarmdelta;
    } else {
        p->cgd.velocity.z -= p->cgd.swarmdelta;
    }
}

// HZM coop [convfx] age (ms) the next spawned particle starts at; set only while an emitter prerolls
int cg_hzmConvPrerollAge = 0;

static float CG_HzmConvRamp(float x, float lo, float hi)
{
    // 0 at lo, 1 at hi (either order); a degenerate ramp is a step at lo
    if (hi == lo) {
        return (x >= lo) ? 1.0f : 0.0f;
    }
    x = (x - lo) / (hi - lo);
    return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

// HZM coop [convfx] colour and alpha of a converted-map particle at this moment of its life
static void CG_HzmConvFxShade(ctempmodel_t *p)
{
    const hzmConvFx_t *c = &p->cgd.conv;
    float              f = p->cgd.life > 0 ? (float)p->aliveTime / (float)p->cgd.life : 1.0f;
    float              a;
    int                i;

    f = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);

    if (c->on & 1) {
        for (i = 0; i < 3; i++) {
            float v = c->pc0[i] + (c->pc1[i] - c->pc0[i]) * f;
            p->ent.shaderRGBA[i] = (byte)(v < 0.0f ? 0 : (v > 1.0f ? 255 : (int)(v * 255.0f)));
        }
    }

    if (c->on & 2) {
        a = c->pa0 + (c->aend - c->pa0) * f;
        if (c->fin > 0.0f && f < c->fin) {
            a *= f / c->fin;
        }
        if (c->fout < 1.0f && f > c->fout) {
            a *= (1.0f - f) / (1.0f - c->fout);
        }
    } else {
        a = p->ent.shaderRGBA[3] / 255.0f;
    }

    if ((c->on & 8) && a > 0.0f) {
        vec3_t d;
        float  dist;

        VectorSubtract(p->cgd.origin, cg.refdef.vieworg, d);
        dist = VectorLength(d);
        if (c->dist[1] > 0.0f || c->dist[0] > 0.0f) {
            a *= CG_HzmConvRamp(dist, c->dist[0], c->dist[1]);
        }
        if (c->dist[3] > 0.0f) {
            a *= 1.0f - CG_HzmConvRamp(dist, c->dist[2], c->dist[3]);
        }
    }

    if ((c->on & 16) && a > 0.0f) {
        float h = p->cgd.origin[2] - c->baseZ;

        a *= CG_HzmConvRamp(h, c->height[0], c->height[1]);
        a *= 1.0f - CG_HzmConvRamp(h, c->height[2], c->height[3]);
    }

    p->ent.shaderRGBA[3] = (byte)(a < 0.0f ? 0 : (a > 1.0f ? 255 : (int)(a * 255.0f)));
}

qboolean ClientGameCommandManager::TempModelRealtimeEffects(ctempmodel_t *p, float ftime, float scale)
{
    float fade, fadein;
    float dtime;
    byte  tempColor[4];

    if (p->cgd.flags & (T_FADE | T_SCALEUPDOWN)) {
        fade = 1.0f - (float)(p->aliveTime - p->cgd.fadedelay) / (float)(p->cgd.life - p->cgd.fadedelay);

        // Clamp the fade
        if (fade > 1) {
            fade = 1;
        }
        if (fade < 0) {
            fade = 0;
        }
    } else {
        fade = 1.0f;
    }

    dtime = (cg.time - p->cgd.createTime);

    // Calculate fade in value
    if (p->cgd.flags & T_FADEIN) {
        fadein = dtime / (float)p->cgd.fadeintime;
    } else {
        fadein = 0;
    }

    // Convert dtime to seconds
    dtime *= 0.001f;

    // Do the scale animation
    if (ftime && p->cgd.scaleRate) {
        p->ent.scale += p->cgd.scale * (p->cgd.scaleRate * ftime);
    } else if (p->cgd.flags & T_DLIGHT) {
        p->cgd.lightIntensity += p->cgd.scaleRate * ftime * p->cgd.lightIntensity;
        if (p->cgd.lightIntensity < 0.0f) {
            return qfalse;
        }
    }

    if (p->cgd.flags & T_SCALEUPDOWN) {
        p->ent.scale = p->cgd.scale * sin((fade)*M_PI);

        if (p->ent.scale < p->cgd.scalemin) {
            p->ent.scale = p->cgd.scalemin;
        }
        if (p->ent.scale > p->cgd.scalemax) {
            p->ent.scale = p->cgd.scalemax;
        }
    }

    if (p->cgd.lightstyle >= 0) {
        int   i;
        float color[4];
        CG_LightStyleColor(p->cgd.lightstyle, dtime * 1000, color);
        for (i = 0; i < 4; i++) {
            tempColor[i] = (byte)(color[i] * 255.0f);
        }
    } else {
        if (p->cgd.flags2 & T2_COLOR_AVEL) {
            p->cgd.color[0] += p->cgd.avelocity.x * ftime;
            p->cgd.color[1] += p->cgd.avelocity.y * ftime;
            p->cgd.color[2] += p->cgd.avelocity.z * ftime;

            if (p->cgd.color[0] < 0.0f) {
                p->cgd.color[0] = 0.0f;
            }
            if (p->cgd.color[1] < 0.0f) {
                p->cgd.color[1] = 0.0f;
            }
            if (p->cgd.color[2] < 0.0f) {
                p->cgd.color[2] = 0.0f;
            }
        }

        tempColor[0] = (int)(p->cgd.color[0] * 255.0f);
        tempColor[1] = (int)(p->cgd.color[1] * 255.0f);
        tempColor[2] = (int)(p->cgd.color[2] * 255.0f);
        tempColor[3] = (int)(p->cgd.color[3] * 255.0f);
    }

    if (p->cgd.flags & T_TWINKLE) {
        // See if we should toggle the twinkle
        if (cg.time > p->twinkleTime) {
            // If off, turn it on
            if (p->cgd.flags & T_TWINKLE_OFF) {
                p->cgd.flags &= ~T_TWINKLE_OFF;
                p->twinkleTime = cg.time + p->cgd.min_twinkletimeon + random() * p->cgd.max_twinkletimeon;
            } else {
                p->cgd.flags |= T_TWINKLE_OFF;
                p->twinkleTime = cg.time + p->cgd.min_twinkletimeoff + random() * p->cgd.max_twinkletimeoff;
            }
        }

        if (p->cgd.flags & T_TWINKLE_OFF) {
            memset(tempColor, 0, sizeof(tempColor));
        }
    }

    if (p->cgd.flags & T_COLLISION) {
        vec3_t vLighting;
        cgi.R_GetLightingForSmoke(vLighting, p->ent.origin);

        p->ent.shaderRGBA[0] = (int)((float)tempColor[0] * vLighting[0]);
        p->ent.shaderRGBA[1] = (int)((float)tempColor[1] * vLighting[1]);
        p->ent.shaderRGBA[2] = (int)((float)tempColor[2] * vLighting[2]);
    } else {
        p->ent.shaderRGBA[0] = tempColor[0];
        p->ent.shaderRGBA[1] = tempColor[1];
        p->ent.shaderRGBA[2] = tempColor[2];
    }
    // [smoke&fire D7] cleared every frame so the cvar is a live A/B; `collision` particles are already lit above
    p->ent.renderfx &= ~RF_HZM_GRIDLIT;
    if (!(p->cgd.flags & T_COLLISION) && (p->cgd.flags2 & T2_SPRITEGRIDLIGHTING) && cg_hzmSmokeGridLight
        && cg_hzmSmokeGridLight->integer) {
        p->ent.renderfx |= RF_HZM_GRIDLIT;
    }

    if (p->cgd.flags & T_FADEIN && (fadein < 1)) // Do the fadein effect
    {
        p->ent.shaderRGBA[3] = (int)((float)tempColor[3] * (fadein * p->cgd.alpha));
    } else if (p->cgd.flags & T_FADE) // Do a fadeout effect
    {
        p->ent.shaderRGBA[3] = (int)((float)tempColor[3] * (fade * p->cgd.alpha));
    } else {
        p->ent.shaderRGBA[3] = (int)((float)tempColor[3] * p->cgd.alpha);
    }

    if (p->cgd.flags & T_FLICKERALPHA) {
        float random = random();

        if (p->cgd.flags & (T_FADE | T_FADEIN)) {
            p->ent.shaderRGBA[3] *= random;
        } else {
            p->ent.shaderRGBA[3] = p->cgd.color[3] * random;
        }
    }

    // HZM coop [convfx] the converted-map life curves replace the stock colour and alpha
    if (p->cgd.conv.on) {
        CG_HzmConvFxShade(p);

        // [eawire 108] convfx ownerfade: the emitting entity is gone (removed / out of the snapshot) -> fade over ms, then die
        if (p->cgd.conv.ownerFadeMs > 0 && p->cgd.conv.owner >= 0 && p->cgd.conv.owner < MAX_GENTITIES) {
            if (!cg_entities[p->cgd.conv.owner].currentValid && !p->cgd.conv.ownerGoneAt) {
                p->cgd.conv.ownerGoneAt = cg.time ? cg.time : 1;
            }
            if (p->cgd.conv.ownerGoneAt) {
                float of = 1.0f - (float)(cg.time - p->cgd.conv.ownerGoneAt) / (float)p->cgd.conv.ownerFadeMs;
                if (of <= 0.0f) {
                    p->ent.shaderRGBA[3] = 0;   // the caller ignores the return: invisible now, freed next frame (AddTempModels)
                    return false;
                }
                p->ent.shaderRGBA[3] = (int)(p->ent.shaderRGBA[3] * of);
            }
        }
    }

    // HZM coop [sh_drop r19] near fade: an emitter given a MIN spawnrange stops spawning inside it (stock) AND its live
    // particles fade with the view's distance to each one: none inside 0.5 x min, full beyond 0.9 x min. Lets a big
    // soft ground-mist sprite read from altitude without ever filling the lens on the ground (min > 0 is used by no
    // stock or mod tiki before this).
    if (p->m_spawnthing && p->m_spawnthing->fMinRangeSquared > 0) {
        vec3_t d;
        float  mn, dist, f;

        VectorSubtract(p->ent.origin, cg.refdef.vieworg, d);
        dist = VectorLength(d);
        mn   = sqrt(p->m_spawnthing->fMinRangeSquared);
        f    = (dist - 0.5f * mn) / (0.4f * mn);
        if (f < 0) {
            f = 0;
        } else if (f > 1) {
            f = 1;
        }
        p->ent.shaderRGBA[3] = (int)(p->ent.shaderRGBA[3] * f * f * (3 - 2 * f));
    }

    // HZM coop [2026-12-15] coop_smokeFix (map-scoped; cg_hzmTempNearFade 1 = everywhere): smoke puffs (vsssource.spr,
    // or any grid-lit sprite) fade with the view's distance to each - none inside 0.3 x the puff's radius, full beyond
    // 1.2 x. Standing in a screen of them drew the nearest across the whole lens as a flat bright wall (smk8).
    {
        static cvar_t   *s_fixMap, *s_fixAll;
        static qhandle_t s_vssSpr = -1;
        if (!s_fixMap) {
            s_fixMap = cgi.Cvar_Get("coop_smokeFix", "0", 0);
            s_fixAll = cgi.Cvar_Get("cg_hzmTempNearFade", "0", CVAR_ARCHIVE);
        }
        if ((s_fixMap->integer || s_fixAll->integer) && p->ent.reType == RT_SPRITE) {
            if (s_vssSpr == -1) {
                s_vssSpr = cgi.R_RegisterModel("vsssource.spr");
            }
            if (p->ent.hModel == s_vssSpr || (p->cgd.flags2 & T2_SPRITEGRIDLIGHTING)) {
                float r = p->ent.scale * 64.0f;
                if (r > 24.0f) {
                    vec3_t d;
                    float  dist, f;
                    VectorSubtract(p->ent.origin, cg.refdef.vieworg, d);
                    dist = VectorLength(d);
                    f    = (dist - 0.3f * r) / (0.9f * r);
                    if (f < 1.0f) {
                        if (f < 0.0f) {
                            f = 0.0f;
                        }
                        p->ent.shaderRGBA[3] = (int)(p->ent.shaderRGBA[3] * f * f * (3.0f - 2.0f * f));
                    }
                }
            }
        }
    }

    // Check for completely faded out model
    if (fade <= 0 && p->addedOnce) {
        return false;
    }

    // Check for completely scaled out model
    if ((p->ent.scale <= 0 && p->addedOnce) && !(p->cgd.flags & T_SCALEUPDOWN)) {
        return false;
    }

    // Do swarming flies effects
    if (p->cgd.flags & T_SWARM) {
        UpdateSwarm(p);
    }

    return true;
}

void ClientGameCommandManager::OtherTempModelEffects(ctempmodel_t *p, Vector origin, refEntity_t *newEnt)
{
    vec3_t axis[3];

    if (p->number != -1) {
        refEntity_t *old_entity;
        dtiki_t     *old_tiki;
        int          oldnum;
        float        oldscale;

        // Set the axis
        AnglesToAxis(p->cgd.angles, axis);

        old_entity = current_entity;
        old_tiki   = current_tiki;
        oldnum     = current_entity_number;
        oldscale   = current_scale;

        current_scale         = newEnt->scale;
        current_entity        = newEnt;
        current_tiki          = p->cgd.tiki;
        current_entity_number = p->number;

        // Update any emitters that are active on this tempmodel
        UpdateEmitter(p->cgd.tiki, axis, p->number, p->cgd.parent, origin);

        // Add in trails for this tempmodel
        if (p->cgd.flags2 & T2_TRAIL) {
            Event *ev = new Event(EV_Client_Swipe);
            ev->AddVector(origin);
            commandManager.ProcessEvent(ev);
        }

        current_entity_number = oldnum;
        current_tiki          = old_tiki;
        current_entity        = old_entity;
        current_scale         = oldscale;
    }

    if (p->cgd.flags2 & T2_ALIGNSTRETCH) {
        Vector vDelta;
        float  fScale;

        vDelta = p->cgd.origin - p->cgd.oldorigin;
        fScale = vDelta.length() * p->cgd.scale2;
        VectorScale(newEnt->axis[0], fScale, newEnt->axis[0]);
    }
}

qboolean ClientGameCommandManager::TempModelPhysics(ctempmodel_t *p, float ftime, float scale)
{
    int     dtime;
    Vector  parentOrigin(0, 0, 0);
    Vector  parentAngles(0, 0, 0);
    Vector  tempangles;
    trace_t trace;
    float   dot;
    int     i;

    VectorCopy(p->ent.origin, p->lastEnt.origin);
    AxisCopy(p->ent.axis, p->lastEnt.axis);

    dtime = (cg.time - p->cgd.createTime);

    // Save oldorigin
    p->cgd.oldorigin = p->cgd.origin;

    // Update based on swarm
    if (p->cgd.flags & T_SWARM) {
        p->cgd.origin += p->cgd.velocity * ftime * scale;
    }
    // Update the orign and the angles based on velocities first
    else if (p->cgd.flags2 & (T2_MOVE | T2_ACCEL)) {
        p->cgd.origin += p->cgd.velocity * ftime * scale;
    }

    // If linked to the parent or hardlinked, get the parent's origin
    if ((p->cgd.flags & (T_PARENTLINK | T_HARDLINK)) && (p->cgd.parent != ENTITYNUM_NONE)) {
        centity_t   *pc;
        refEntity_t *e;

        pc = &cg_entities[p->cgd.parent];
        if (!pc->currentValid) {
            return false;
        }

        e = cgi.R_GetRenderEntity(p->cgd.parent);
        if (!e) {
            // HZM coop [user 2026-08-05] bug-1417: a RF_DONTDRAW parent is never added to the
            // scene (cg_modelanim.c skips R_AddRefEntityToScene for it), so R_GetRenderEntity is
            // NULL for a perfectly live entity and every parentlinked effect on it died the frame
            // it spawned - the invisible dlight emitters lost their lights instantly. The entity
            // is still fully valid in the snapshot, so fall back to its networked state. The kill
            // on !currentValid above is untouched: effects still die with their parent.
            parentOrigin = pc->currentState.origin;
            parentAngles = pc->currentState.angles;
        } else {
            parentOrigin = e->origin;
            vectoangles(e->axis[0], parentAngles);
        }
    } else if (p->cgd.flags & T_SWARM) {
        p->cgd.parentOrigin = p->cgd.velocity + p->cgd.accel * ftime * scale;
    }

    if (p->cgd.flags2 & T2_WATERONLY) {
        if (!(cgi.CM_PointContents(p->cgd.origin, 0) & (CONTENTS_WATER | CONTENTS_SLIME | CONTENTS_LAVA))) {
            return false;
        }
        // HZM [omahawater] nor in the air of a trough, where the still water would be (bug-14194)
        if (CG_HzmSwellOver(p->cgd.origin)) {
            return false;
        }
    }

    // Align the object along it's traveling vector
    if (p->cgd.flags & T_ALIGN) {
        p->cgd.angles = p->cgd.velocity.toAngles();
        parentAngles  = vec_zero;
    }

    if (p->cgd.flags & T_RANDOMROLL) {
        p->cgd.angles[ROLL] = random() * 360;
    }

    // Update the angles based on angular velocity
    if (p->cgd.flags2 & T2_AMOVE) {
        p->cgd.angles = p->cgd.angles + (ftime * p->cgd.avelocity);
    }

    // Mod the angles if needed
    p->cgd.angles[0] = AngleMod(p->cgd.angles[0]);
    p->cgd.angles[1] = AngleMod(p->cgd.angles[1]);
    p->cgd.angles[2] = AngleMod(p->cgd.angles[2]);

    // Convert to axis
    if ((p->cgd.flags & (T_ALIGN | T_RANDOMROLL | T_PARENTLINK | T_HARDLINK | T_ANGLES))
        || (p->cgd.flags2 & T2_AMOVE)) {
        // Add in parent angles
        tempangles = p->cgd.angles + parentAngles;

        AnglesToAxis(tempangles, p->ent.axis);
    }

    // Only do real collision if necessary
    if (p->cgd.flags & T_COLLISION) {
        // trace a line from previous position to new position
        CG_Trace(
            &trace,
            p->cgd.oldorigin,
            vec3_origin,
            vec3_origin,
            p->cgd.origin,
            -1,
            p->cgd.collisionmask,
            qfalse,
            qfalse,
            "Collision"
        );
    } else {
        // Fake it out so it never collides
        trace.fraction = 1.0;
    }

    // Check for collision
    if (trace.fraction == 1.0) {
        // Acceleration of velocity
        if (p->cgd.conv.on & 4) {
            // HZM coop [convfx] the launch velocity and the acceleration each run to a ratio of themselves
            // over the particle's life (per world axis)
            const hzmConvFx_t *c  = &p->cgd.conv;
            float              lf = p->cgd.life > 0 ? (float)p->aliveTime / (float)p->cgd.life : 1.0f;
            float              ls = p->cgd.life > 0 ? ftime * 1000.0f / (float)p->cgd.life : 0.0f;
            int                k;

            lf = lf > 1.0f ? 1.0f : lf;
            for (k = 0; k < 3; k++) {
                if (p->cgd.flags2 & T2_ACCEL) {
                    p->cgd.velocity[k] += ftime * p->cgd.accel[k] * (1.0f + (c->accend[k] - 1.0f) * lf);
                }
                p->cgd.velocity[k] += c->v0[k] * (c->velend[k] - 1.0f) * ls;
            }
        } else if (p->cgd.flags2 & T2_ACCEL) {
            p->cgd.velocity = p->cgd.velocity + ftime * p->cgd.accel;
        }

        if (p->cgd.flags2 & T2_FRICTION) {
            float fFriction = 1.0f - ftime * p->cgd.friction;
            if (fFriction > 0.0f) {
                p->cgd.velocity *= fFriction;
            } else {
                p->cgd.velocity = vec_zero;
            }
        }

        if (p->cgd.flags2 & T2_CLAMP_VEL) {
            p->cgd.velocity.x = Q_clamp_float(p->cgd.velocity.x, p->cgd.minVel.x, p->cgd.maxVel.x);
            p->cgd.velocity.y = Q_clamp_float(p->cgd.velocity.y, p->cgd.minVel.y, p->cgd.maxVel.y);
            p->cgd.velocity.z = Q_clamp_float(p->cgd.velocity.z, p->cgd.minVel.z, p->cgd.maxVel.z);
        } else if (p->cgd.flags2 & T2_CLAMP_VEL_AXIS) {
            Vector localVelocity;
            localVelocity.x = DotProduct(p->cgd.velocity, p->ent.axis[0]);
            localVelocity.y = DotProduct(p->cgd.velocity, p->ent.axis[1]);
            localVelocity.z = DotProduct(p->cgd.velocity, p->ent.axis[2]);

            localVelocity.x = Q_clamp_float(localVelocity.x, p->cgd.minVel.x, p->cgd.maxVel.x);
            localVelocity.y = Q_clamp_float(localVelocity.y, p->cgd.minVel.y, p->cgd.maxVel.y);
            localVelocity.z = Q_clamp_float(localVelocity.z, p->cgd.minVel.z, p->cgd.maxVel.z);

            p->cgd.velocity.x = DotProduct(localVelocity, p->ent.axis[0]);
            p->cgd.velocity.y = DotProduct(localVelocity, p->ent.axis[1]);
            p->cgd.velocity.z = DotProduct(localVelocity, p->ent.axis[2]);
        }

        if (p->cgd.flags2 & T2_WIND_AFFECT) {
            for (i = 0; i < 3; i++) {
                float fWind;

                switch (i) {
                case 0:
                    fWind = vss_wind_x->value;
                    break;
                case 1:
                    fWind = vss_wind_y->value;
                    break;
                case 2:
                    fWind = vss_wind_z->value;
                    break;
                }

                if (fWind < 0) {
                    if (p->cgd.velocity[i] > fWind) {
                        p->cgd.velocity[i] -= ftime * vss_wind_strength->value;
                        if (p->cgd.velocity[i] > fWind) {
                            p->cgd.velocity[i] = fWind;
                        }
                    } else if (p->cgd.velocity[i] < fWind) {
                        p->cgd.velocity[i] += ftime * vss_movement_dampen->value;
                        if (p->cgd.velocity[i] < fWind) {
                            p->cgd.velocity[i] = fWind;
                        }
                    }
                } else {
                    if (p->cgd.velocity[i] < fWind) {
                        p->cgd.velocity[i] += ftime * vss_wind_strength->value;
                        if (p->cgd.velocity[i] > fWind) {
                            p->cgd.velocity[i] = fWind;
                        }
                    } else if (p->cgd.velocity[i] > fWind) {
                        p->cgd.velocity[i] -= ftime * vss_wind_strength->value;
                        if (p->cgd.velocity[i] < fWind) {
                            p->cgd.velocity[i] = fWind;
                        }
                    }
                }
            }
        }
    } else {
        Vector normal;

        // Set the origin
        p->cgd.origin = trace.endpos;

        if ((p->cgd.flags2 & T2_BOUNCE_DECAL) && (p->cgd.bouncecount < p->cgd.maxbouncecount)) {
            // Put down a bounce decal
            qhandle_t shader = cgi.R_RegisterShader(p->cgd.shadername);

            CG_ImpactMarkSimple(
                shader,
                trace.endpos,
                trace.plane.normal,
                p->cgd.decal_orientation,
                p->cgd.decal_radius,
                p->cgd.color[0],
                p->cgd.color[1],
                p->cgd.color[2],
                p->cgd.alpha,
                p->cgd.flags & T_FADE,
                p->cgd.flags2 & T2_TEMPORARY_DECAL,
                qtrue,
                p->cgd.flags & T_FADEIN
            );

            p->cgd.bouncecount++;
        }

        if (p->cgd.flags & T_DIETOUCH) {
            return false;
        }

        // calculate the bounce
        normal = trace.plane.normal;

        // reflect the velocity on the trace plane
        if (p->cgd.flags2 & T2_ACCEL) {
            p->cgd.velocity = p->cgd.velocity + ftime * trace.fraction * p->cgd.accel;
        }

        dot             = p->cgd.velocity * normal;
        p->cgd.velocity = p->cgd.velocity + ((-2 * dot) * normal);
        p->cgd.velocity *= p->cgd.bouncefactor;
        p->cgd.avelocity *= -p->cgd.bouncefactor;

        // check for stop
        if (trace.plane.normal[2] > 0 && p->cgd.velocity[2] < 45) {
            p->cgd.velocity  = Vector(0, 0, 0);
            p->cgd.avelocity = Vector(0, 0, 0);
            p->cgd.flags &= ~T_WAVE;

            // HZM coop [brass rest 2026-10-25] a spent case that has stopped on a floor STAYS stopped: gravity and the angular
            // motion are switched off (the old code re-accelerated it every tick and re-traced it into the floor for the
            // whole 45 s of coop_brassLife), and it lies on its side (the case's long axis is the model z) at floor height.
            if (trace.plane.normal[2] > 0.5f && p->modelname.length() && strstr(p->modelname.c_str(), "shell")) {
                p->cgd.angles[PITCH] = 0;
                p->cgd.angles[ROLL]  = 90;
                p->cgd.flags |= T_ANGLES;
                p->cgd.origin[2] += 0.26f * (p->ent.scale > 0.0f ? p->ent.scale : 1.0f);
                p->cgd.flags2 &= ~(T2_ACCEL | T2_MOVE | T2_AMOVE);
            }
        } else {
            // HZM coop [sndhooks101 2026-12-04] A DISC MISSION'S SMALL-OBJECT LANDING. Frontline plays its ImpBnk
            // "small object" event (event 2) by the surface a falling object strikes (the Garand's empty clip on stone
            // / dirt / metal / wood); MOHAA's tempmodel has one bounce sound for every surface. When the map declares
            // "<model>_bounce_<footstep surface>" (else "<model>_bounce") for this tempmodel's model, that plays in
            // place of the bouncesound, with the same once / repeat rule. Only the converter declares them.
            if ((p->cgd.flags & (T_BOUNCESOUNDONCE | T_BOUNCESOUND)) && p->modelname.length()) {
                static const char *szSurf[] = {
                    "stone", "foliage", "snow", "carpet", "sand", "puddle", "glass", "gravel",
                    "mud", "dirt", "grill", "grass", "paper", "wood", "metal"
                };
                static const int iSurf[] = {
                    SURF_ROCK, SURF_FOLIAGE, SURF_SNOW, SURF_CARPET, SURF_SAND, SURF_PUDDLE, SURF_GLASS, SURF_GRAVEL,
                    SURF_MUD, SURF_DIRT, SURF_GRILL, SURF_GRASS, SURF_PAPER, SURF_WOOD, SURF_METAL
                };
                char             szBase[MAX_QPATH];
                const char      *szS = "stone";
                AliasListNode_t *pNode = NULL;
                str              sBounce;
                int              k;

                COM_StripExtension(COM_SkipPath(p->modelname.c_str()), szBase, sizeof(szBase));
                for (k = 0; k < (int)(sizeof(iSurf) / sizeof(iSurf[0])); k++) {
                    if ((trace.surfaceFlags & MASK_SURF_TYPE) == iSurf[k]) {
                        szS = szSurf[k];
                        break;
                    }
                }
                sBounce = va("%s_bounce_%s", szBase, szS);
                if (!cgi.Alias_FindRandom(sBounce.c_str(), &pNode) || !pNode) {
                    sBounce = va("%s_bounce", szBase);
                    pNode   = NULL;
                    if (!cgi.Alias_FindRandom(sBounce.c_str(), &pNode) || !pNode) {
                        sBounce = "";
                    }
                }
                if (sBounce.length()) {
                    p->cgd.bouncesound = sBounce;
                }
            }

            if (p->cgd.flags & T_BOUNCESOUNDONCE) {
                vec3_t org;
                VectorCopy(p->cgd.origin, org);
                PlaySound(p->cgd.bouncesound, org);
                p->cgd.flags &= ~(T_BOUNCESOUNDONCE | T_BOUNCESOUND);
            } else if ((p->cgd.flags & T_BOUNCESOUND) && (p->next_bouncesound_time < cg.time)) {
                vec3_t org;
                VectorCopy(p->cgd.origin, org);
                PlaySound(p->cgd.bouncesound, org);
                p->next_bouncesound_time = cg.time + p->cgd.bouncesound_delay;
            }
        }
    }

    // copy over origin
    VectorCopy(p->cgd.origin, p->ent.origin);

    // Add in parent's origin if linked
    if (p->cgd.flags & (T_PARENTLINK | T_HARDLINK)) {
        VectorAdd(p->ent.origin, parentOrigin, p->ent.origin);
    }

    if (!p->lastEntValid) {
        // Make the lastEnt valid, by setting it to p->ent and setting the
        // origin to the tempmodel's oldorigin
        p->lastEnt = p->ent;
        VectorCopy(p->cgd.oldorigin, p->lastEnt.origin);
        p->lastEntValid = true;
    }

    return true;
}

qboolean ClientGameCommandManager::LerpTempModel(refEntity_t *newEnt, ctempmodel_t *p, float frac)
{
    int i, j;

    // If the tempmodel is parentlinked, then we need to get the origin of the
    // parent and add it to the tempmodel's origin
    if (p->cgd.flags & (T_PARENTLINK | T_HARDLINK)) {
        centity_t *pc;
        Vector     parentOrigin;

        // Lerp the tempmodel's local origin
        for (i = 0; i < 3; i++) {
            newEnt->origin[i] = p->cgd.oldorigin[i] + frac * (p->cgd.origin[i] - p->cgd.oldorigin[i]);
        }

        // Find the parent entity
        pc = &cg_entities[p->cgd.parent];

        if (pc->currentValid) {
            refEntity_t *e;

            e = cgi.R_GetRenderEntity(p->cgd.parent);

            if (!e) {
                // HZM coop bug-1417: same RF_DONTDRAW fallback as the update path above.
                parentOrigin = pc->currentState.origin;
            } else {
                parentOrigin = e->origin;
            }
        } else {
            return false;
        }

        // Add the parent ent's origin to the local origin
        VectorAdd(newEnt->origin, parentOrigin, newEnt->origin);
    } else {
        if (p->cgd.flags2 & (T2_MOVE | T2_ACCEL) || (p->cgd.flags & T_SWARM)) {
            // Lerp the ent's origin
            for (i = 0; i < 3; i++) {
                newEnt->origin[i] = p->lastEnt.origin[i] + frac * (p->ent.origin[i] - p->lastEnt.origin[i]);
            }
        }
    }

    if (p->cgd.flags2 & T2_PARALLEL) {
        Vector v1 = p->cgd.origin - cg.refdef.vieworg;
        vectoangles(v1, p->cgd.angles);
        AnglesToAxis(p->cgd.angles, newEnt->axis);
    } else if ((p->cgd.flags & (T_ALIGN | T_RANDOMROLL | T_PARENTLINK | T_HARDLINK)) || (p->cgd.flags2 & T2_AMOVE)) {
        // Lerp axis
        for (i = 0; i < 3; i++) {
            for (j = 0; j < 3; j++) {
                newEnt->axis[i][j] = p->lastEnt.axis[i][j] + frac * (p->ent.axis[i][j] - p->lastEnt.axis[i][j]);
            }
        }
    }

    return true;
}

//===============
// CG_AddTempModels
//===============
void CG_AddTempModels(void)
{
    commandManager.AddTempModels();
}

//===============
// AddTempModels - Update and add tempmodels to the ref
//===============
#define TOO_MUCH_TIME_PASSED 500

void ClientGameCommandManager::AddTempModels(void)
{
    ctempmodel_t *p, *next;
    int           count = 0; // Tempmodel count
    int           frameTime;
    float         effectTime, effectTime2;
    int           mstime       = 0;
    float         ftime        = 0;
    float         time2        = 0;
    float         scale        = 1.0f;
    float         lerpfrac     = 0;
    int           physics_rate = 0;
    qboolean      ret;
    refEntity_t   newEnt;
    dtiki_t      *old_tiki;
    int           old_num;
    refEntity_t  *old_ent;

    // To counteract cg.time going backwards
    if (lastTempModelFrameTime
        && ((cg.time < lastTempModelFrameTime) || (cg.time - lastTempModelFrameTime > TOO_MUCH_TIME_PASSED))) {
        p = m_active_tempmodels.prev;
        for (; p != &m_active_tempmodels; p = next) {
            next               = p->prev;
            p->lastPhysicsTime = cg.time;
        }
        lastTempModelFrameTime = cg.time;
        return;
    }

    if (lastTempModelFrameTime) {
        frameTime = cg.time - lastTempModelFrameTime;
    } else {
        frameTime = 0;
    }

    if (paused->integer) {
        lastTempModelFrameTime = 0;
    } else {
        lastTempModelFrameTime = cg.time;
    }

    memset(&newEnt, 0, sizeof(newEnt));
    newEnt.parentEntity = ENTITYNUM_NONE;
    // Set this frame time for the next one
    effectTime  = (float)frameTime / 1000.0f;
    effectTime2 = effectTime * effectTime;

    // If there is a current entity, it's scale is used as a factor
    if (current_entity) {
        scale = current_entity->scale;
    }

    // Go through all the temp models and run the physics if necessary,
    // then add them to the ref
    old_ent  = current_entity;
    old_tiki = current_tiki;
    old_num  = current_entity_number;

    // HZM coop - view leaf for PVS-culling tempmodels (see cg_cullTempModels); computed once per frame
    int viewLeafNum = cgi.CM_PointLeafnum(cg.refdef.vieworg);

    // HZM coop [convfx] cg_hzmConvFxStat 1: once a second, how many particles are alive, how many of them belong to
    // converted systems, and how many of those the leaf test would hide (^~^~^ CONVFX)
    static cvar_t *hzmConvStat = NULL, *hzmConvCull = NULL;
    static int     hzmConvStatTime = 0;
    int            hzmAlive = 0, hzmConv = 0, hzmConvHidden = 0;
    // [eawire 108 dev] cg_hzmWxCount 1: once a second, the live particles of convfx systems that carry `ownerfade` (on EA
    // 1_11 only the cemetery weather) and how many of them are fading because their emitter is gone (^~^~^ WXCOUNT)
    static cvar_t *hzmWxCount = NULL;
    static int     hzmWxCountTime = 0;
    int            hzmWxAlive = 0, hzmWxFading = 0;
    if (!hzmConvStat) {
        hzmWxCount  = cgi.Cvar_Get("cg_hzmWxCount", "0", 0);
        hzmConvStat = cgi.Cvar_Get("cg_hzmConvFxStat", "0", 0);
        hzmConvCull = cgi.Cvar_Get("cg_hzmConvFxCull", "0", 0);
    }

    p = m_active_tempmodels.prev;
    for (; p != &m_active_tempmodels; p = next) {
        // grab next now, so if the local entity is freed we still have it
        next = p->prev;
        if (hzmWxCount->integer && p->cgd.conv.on && p->cgd.conv.ownerFadeMs > 0) {
            hzmWxAlive++;
            if (p->cgd.conv.ownerGoneAt) {
                hzmWxFading++;
            }
        }
        if (hzmConvStat->integer) {
            hzmAlive++;
            if (p->cgd.conv.on) {
                hzmConv++;
                if (!cgi.CM_LeafInPVS(viewLeafNum, cgi.CM_PointLeafnum(p->cgd.origin))) {
                    hzmConvHidden++;
                }
            }
        }

        if ((p->cgd.flags & T_DETAIL) && !cg_detail->integer) {
            FreeTempModel(p);
            continue;
        }

        // [eawire 108, bug: wx73] convfx ownerfade over: free the particle. TempModelRealtimeEffects' "return false" is
        // ignored by its caller, so a faded particle came back at full alpha and lived out its life (WXCOUNT: 41 alive
        // and "fading" for 7 s after a 1 s fade)
        if (p->cgd.conv.on && p->cgd.conv.ownerFadeMs > 0 && p->cgd.conv.ownerGoneAt
            && cg.time - p->cgd.conv.ownerGoneAt >= p->cgd.conv.ownerFadeMs) {
            FreeTempModel(p);
            continue;
        }

        p->ent.tiki           = p->cgd.tiki;
        current_entity        = &p->ent;
        current_tiki          = p->cgd.tiki;
        current_entity_number = p->number;

        TempModelRealtimeEffects(p, effectTime, scale);

        if (p->lastPhysicsTime) {
            mstime = cg.time - p->lastPhysicsTime;

            // Check for physics
            physics_rate = 1000 / p->cgd.physicsRate; // Physics rate in milliseconds

            // Avoid large jumps in time
            if (mstime > physics_rate * 2) {
                mstime = physics_rate;
            }

            if ((mstime >= physics_rate) || (p->cgd.flags2 & T2_PHYSICS_EVERYFRAME)) {
                ftime = mstime / 1000.0f;
                ret   = TempModelPhysics(p, ftime, scale);

                if (!ret) {
                    FreeTempModel(p);
                    continue;
                }

                p->lastPhysicsTime = cg.time;
            }
        }

        // Calculate the lerp value based on the time passed since last physics
        // time of this tempmodel
        lerpfrac = (float)(cg.time - p->lastPhysicsTime) / (float)physics_rate;
        // Clamp
        if (lerpfrac > 1 || (p->cgd.flags2 & T2_PHYSICS_EVERYFRAME)) {
            lerpfrac = 1;
        }
        if (lerpfrac < 0) {
            lerpfrac = 0;
        }

        // Increment the time this tempmodel has been alive
        p->aliveTime += frameTime;

        // Dead, and free up the tempmodel
        if (p->aliveTime >= p->cgd.life && p->addedOnce) {
            FreeTempModel(p);
            continue;
        }

        // Run physics if the lastEnt is not valid to get a valid lerp
        if (!p->lastEntValid) {
            float t;
            t = physics_rate / 1000.0f;

            ret = TempModelPhysics(p, t, scale);
            if (!ret) {
                FreeTempModel(p);
                continue;
            }

            lerpfrac           = 0;
            p->lastPhysicsTime = cg.time;
        }

        // clear out the new entity and initialize it
        // this will become the current_entity if anything is spawned off it

        newEnt.scale = p->ent.scale;
        memcpy(newEnt.shaderRGBA, p->ent.shaderRGBA, 4);
        AxisCopy(p->ent.axis, newEnt.axis);
        VectorCopy(p->ent.origin, newEnt.origin);

        // Lerp the tempmodel
        if (!LerpTempModel(&newEnt, p, lerpfrac)) {
            FreeTempModel(p);
            continue;
        }

        if (p->cgd.flags & T_WAVE) {
            vec3_t origin;
            float  axis[3][3];

            VectorMA(p->m_spawnthing->linked_origin, newEnt.origin[0], p->m_spawnthing->linked_axis[0], origin);
            VectorMA(origin, newEnt.origin[1], p->m_spawnthing->linked_axis[1], origin);
            VectorMA(origin, newEnt.origin[2], p->m_spawnthing->linked_axis[2], origin);

            VectorCopy(origin, newEnt.origin);

            MatrixMultiply(newEnt.axis, p->m_spawnthing->linked_axis, axis);
            AxisCopy(axis, newEnt.axis);
        }

        // Animate and do trails (swipes)
        newEnt.renderfx   = p->ent.renderfx;
        newEnt.hModel     = p->ent.hModel;
        newEnt.reType     = p->ent.reType;
        newEnt.shaderTime = p->ent.shaderTime;

        newEnt.frameInfo[0].index  = p->ent.frameInfo[0].index;
        newEnt.frameInfo[0].weight = 1.0;
        newEnt.frameInfo[0].time   = 0.0;

        newEnt.wasframe     = p->ent.wasframe;
        newEnt.actionWeight = 1.0;
        newEnt.entityNumber = ENTITYNUM_NONE;
        newEnt.tiki         = p->ent.tiki;

        AnimateTempModel(p, newEnt.origin, &newEnt);

        OtherTempModelEffects(p, newEnt.origin, &newEnt);

        VectorCopy(newEnt.origin, newEnt.lightingOrigin);
        newEnt.radius = 4.0;

        // Add to the ref
        if ((p->cgd.flags & T_DLIGHT) && (p->cgd.lightType & HZM_HAZE_BIT)) {
            // HZM fx_1025: not a light - a localized heat-shimmer spot that eases out over its life
            float hAge = (p->cgd.life > 0) ? (float)(cg.time - p->cgd.createTime) / (float)p->cgd.life : 0.0f;
            float hFade = 1.0f - hAge;
            if (hFade > 0.0f) {
                CG_HazeSpotAdd(p->cgd.origin, p->cgd.lightIntensity * (1.0f + 0.5f * hAge), p->cgd.color[0] * hFade * hFade);
            }
        } else if (p->cgd.flags & T_DLIGHT) {
            // Tempmodel is a Dynamic Light
            cgi.R_AddLightToScene(
                p->cgd.origin,
                p->cgd.lightIntensity * scale,
                p->cgd.color[0],
                p->cgd.color[1],
                p->cgd.color[2],
                p->cgd.lightType
            );
        } else if (!cg_cullTempModels->integer || (p->cgd.conv.on && !hzmConvCull->integer)
                   || (newEnt.renderfx & RF_SKYENTITY) // [sh_drop far 2026-12-07] sky-room particle: the main view's PVS never holds it
                   || (newEnt.reType == RT_SPRITE && strstr(p->modelname.c_str(), "hzm_volsmoke"))
                   // [sh_drop r23c] nofog light sprites (coop_skyfx_*): far flare stars / flashes seen over the PVS
                   || (p->modelname.length() && strstr(p->modelname.c_str(), "coop_skyfx_"))
                   || CG_HzmTempModelInView(p, viewLeafNum, newEnt.origin)) {
            // HZM volsmoke [2026-11-24]: a volume-smoke MARKER sprite (model hzm_volsmoke*.spr, a gl2 shader with
            // qer_hzmVolSmoke) stands for a whole column / bank - it sits at the source's base, and a base hidden behind
            // a house must not drop the column towering above it. Never leaf-culled; the renderer culls by the volume's
            // own box, and gl1 draws the marker as an invisible quad.
            // HZM coop [convfx] a converted system's particles are not leaf-culled: flames sit in the burning roof
            // and smoke climbs above the map's last brush, both places whose leaf is "not visible", and the
            // original drew them by distance alone (its own near / far clip, see CG_HzmConvFxShade)
            // HZM coop - only draw when the tempmodel's leaf is in the view PVS (no through-wall casings)
            qboolean bHzmDraw = qtrue;

            // HZM coop [brass depth 2026-10-25] see CG_HzmWeaponProjSame
            if ((newEnt.renderfx & RF_DEPTHHACK) && !(p->cgd.flags & (T_PARENTLINK | T_HARDLINK))) {
                if (CG_HzmWeaponProjSame() || (cg.time - p->cgd.createTime) >= 250) {
                    // hip / not zoomed: one projection, so it is simply a world object; ADS zoom: the weapon projection
                    // is kept only for the first 250 ms (the case is still leaving the port), then it is a world object
                    newEnt.renderfx &= ~RF_DEPTHHACK;
                } else {
                    bHzmDraw = CG_HzmFreeTempVisible(newEnt.origin);
                }
            }

            if (!bHzmDraw) {
                // behind a wall / crate while the weapon projection is kept: not drawn
            } else if (p->ent.reType == RT_SPRITE) {
                vec3_t vTestAngles;
                if (strstr(p->modelname.c_str(), "hzm_volsmoke")) {
                    CG_HzmVolSmokeSite(p, &newEnt); // HZM volsmoke: roof / ground drop for the gl2 pass
                }
                cgi.R_AddRefSpriteToScene(&newEnt); // Sprite
                MatrixToEulerAngles(newEnt.axis, vTestAngles);
            } else {
                cgi.R_AddRefEntityToScene(&newEnt, ENTITYNUM_NONE); // Model
            }
        }

        // Set the added once flag so we can delete it later
        p->addedOnce = qtrue;

        // Local tempmodel count stat
        count++;
    }

    if (hzmConvStat->integer && (cg.time - hzmConvStatTime >= 1000 || cg.time < hzmConvStatTime)) {
        hzmConvStatTime = cg.time;
        cgi.Printf(
            "^~^~^ CONVFX alive %d converted %d leafhidden %d max %d detail %.2f\n",
            hzmAlive,
            hzmConv,
            hzmConvHidden,
            cg_max_tempmodels->integer,
            cg_effectdetail->value
        );
    }

    if (hzmWxCount->integer && (cg.time - hzmWxCountTime >= 1000 || cg.time < hzmWxCountTime)) {
        hzmWxCountTime = cg.time;
        cgi.Printf("^~^~^ WXCOUNT t %d alive %d fading %d\n", cg.time, hzmWxAlive, hzmWxFading);
    }

    current_entity        = old_ent;
    current_tiki          = old_tiki;
    current_entity_number = old_num;

    // stats
    if (cg_showtempmodels->integer) {
        cgi.DPrintf("TC:%i\n", count);
    }
}

//=================
// SpawnTempModel
//=================
void ClientGameCommandManager::SpawnTempModel(int count, spawnthing_t *sp)
{
    m_spawnthing = sp;
    SpawnTempModel(count);
}

//=================
// SpawnTempModel
//=================
void ClientGameCommandManager::SpawnTempModel(int mcount)
{
    int           i;
    ctempmodel_t *p;
    refEntity_t   ent;
    int           count;
    float         current_entity_scale = 1.0f;
    Vector        newForward;
    Vector        delta;
    Vector        start;
    Vector        vForward, vLeft, vUp;
    float         fDist;

    delta = m_spawnthing->cgd.origin - cg.refdef.vieworg;
    fDist = delta * delta * (cg.refdef.fov_x * cg.refdef.fov_x / 6400.0);
    if (fDist >= m_spawnthing->fMaxRangeSquared || fDist < m_spawnthing->fMinRangeSquared) {
        // don't draw above the distance
        return;
    }

    if (current_entity) {
        current_entity_scale = current_entity->scale;
    } else {
        current_entity_scale = 1.0f;
    }

    if (current_scale > 0) {
        current_entity_scale *= current_scale;
    }

    // HZM coop [convfx] a converted system emits what its own data says; "effect detail" thins the stock effects only
    if (mcount > 1 && !m_spawnthing->cgd.conv.on) {
        mcount *= cg_effectdetail->value;
    }

    if (mcount < 1) {
        mcount = 1;
    }

    if (m_spawnthing->cgd.flags2 & T2_SPIN) {
        float cosa, sina;
        float fAngle;

        fAngle = (cg.time - cgs.levelStartTime) * m_spawnthing->cgd.spin_rotation / 160.0f;
        cosa   = cos(fAngle);
        sina   = sin(fAngle);

        vForward = cosa * Vector(m_spawnthing->axis[0]);
        VectorMA(vForward, -sina, m_spawnthing->axis[1], vForward);

        vLeft = sina * Vector(m_spawnthing->axis[0]);
        VectorMA(vLeft, cosa, m_spawnthing->axis[1], vLeft);
    } else {
        vForward = m_spawnthing->axis[0];
        vLeft    = m_spawnthing->axis[1];
    }

    vUp = m_spawnthing->axis[2];

    // HZM smoke&fire [convfx cluster]: one centre for the whole burst (fractions of the emit box per axis)
    float hzmClu[3] = {0.5f, 0.5f, 0.5f};
    const float hzmCluster = m_spawnthing->cgd.conv.cluster;
    if (hzmCluster > 0.0f) {
        hzmClu[0] = random();
        hzmClu[1] = random();
        hzmClu[2] = random();
    }

    for (count = 0; count < mcount; count++) {
        p = AllocateTempModel();

        if (!p) {
            if (cgi.Milliseconds() >= next_tempmodel_warning) {
                // make sure to not spam the console with this message
                cgi.DPrintf("Out of tempmodels\n");
                next_tempmodel_warning = cgi.Milliseconds() + 1000;
            }
            return;
        }

        memset(&ent, 0, sizeof(refEntity_t));
        memset(&p->lastEnt, 0, sizeof(refEntity_t));

        if (m_spawnthing->cgd.flags & T_WAVE) {
            CG_HzmEmitLeakSign(m_spawnthing); // [perf1 A1] verify: ... and never spawns again
            p->m_spawnthing = m_spawnthing;
            m_spawnthing->numtempmodels++;
            start = Vector(0, 0, 0);
        } else {
            p->m_spawnthing = NULL;
            start           = m_spawnthing->cgd.origin;
        }

        // Copy over the common data block
        p->cgd = m_spawnthing->cgd;

        // newForward may be changed by spehere or circle
        newForward = vForward;

        // Set up the origin of the tempmodel
        if (m_spawnthing->cgd.flags & T_SPHERE) {
            do {
                // Create a random forward vector so the particles burst out in a
                // sphere
                newForward = Vector(crandom(), crandom(), crandom());
            } while (newForward * newForward > 1.0);
        } else if (m_spawnthing->cgd.flags & T_CIRCLE) {
            if (m_spawnthing->sphereRadius != 0) // Offset by the radius
            {
                Vector dst;
                // Create a circular shaped burst around the up vector
                float angle;

                if (mcount == 1) {
                    angle = random() * 360;
                } else {
                    angle = ((float)count / (float)m_spawnthing->count) * 360; // * M_PI * 2;
                }

                Vector end = Vector(vLeft) * m_spawnthing->sphereRadius * current_entity_scale;
                RotatePointAroundVector(dst, Vector(vForward), end, angle);

                VectorAdd(dst, m_spawnthing->cgd.origin, p->cgd.origin);
                newForward = p->cgd.origin - m_spawnthing->cgd.origin;
                newForward.normalize();
            }
        } else if (m_spawnthing->cgd.flags & T_INWARDSPHERE) {
            // Project the origin along a random ray, and set the forward
            // vector pointing back to the origin
            Vector dir, end;

            do {
                dir = Vector(crandom(), crandom(), crandom());
            } while (dir * dir > 1.0);

            end = m_spawnthing->cgd.origin + dir * m_spawnthing->sphereRadius * current_entity_scale;
            VectorCopy(end, p->cgd.origin);
            newForward = dir * -1;
        } else if (m_spawnthing->cgd.flags2 & T2_CONE) {
            float fHeight;
            float fRadius;
            float fAngle;
            float sina;
            float cosa;

            fHeight = random();
            fRadius = random();

            if (fHeight < fRadius) {
                float fTemp = fHeight;
                fHeight     = fRadius;
                fRadius     = fTemp;
            }

            fHeight *= m_spawnthing->coneHeight;
            fRadius = m_spawnthing->sphereRadius;

            fAngle = random() * M_PI * 2;
            sina   = sin(fAngle);
            cosa   = cos(fAngle);

            p->cgd.origin = start + vForward * fHeight;
            p->cgd.origin += vLeft * (cosa * fRadius);
            p->cgd.origin += vUp * (sina * fRadius);
        } else if (m_spawnthing->sphereRadius != 0) { // Offset in a spherical pattern
            Vector dir, end;

            dir = Vector(crandom(), crandom(), crandom());

            dir.normalize();

            end = m_spawnthing->cgd.origin + dir * m_spawnthing->sphereRadius * current_entity_scale;
            VectorCopy(end, p->cgd.origin);
            newForward = dir;
        } else {
            VectorCopy(start, p->cgd.origin);
        }

        if (m_spawnthing->cgd.flags & T_SWARM && !(m_spawnthing->cgd.flags & (T_HARDLINK | T_PARENTLINK))) {
            p->cgd.parentOrigin = p->cgd.origin;
        }

        // Randomize the origin based on offsets
        for (i = 0; i < 3; i++) {
            p->cgd.origin[i] +=
                (random() * m_spawnthing->origin_offset_amplitude[i] + m_spawnthing->origin_offset_base[i])
                * current_entity_scale;
        }

        p->cgd.oldorigin = p->cgd.origin;
        p->modelname     = m_spawnthing->GetModel();

        if (!(p->cgd.flags & T_DLIGHT) && !p->modelname.length()) {
            FreeTempModel(p);
            continue;
        }

        p->addedOnce    = qfalse;
        p->lastEntValid = qfalse;

        if (p->modelname.length()) {
            ent.hModel = CG_HzmSprRemap(cgi.R_RegisterModel(p->modelname.c_str()));
        }

        // Initialize the refEntity
        // [smoke&fire fire-smooth] + a sub-millisecond jitter, invisible on the clock: particles spawned in the same
        // frame get distinct start times, which the gl2 flipbook hashes into a random start frame (r_hzmFlipRandPhase)
        ent.shaderTime = cg.time / 1000.0f + crandom() * 0.0004f;

        // Get the tikihandle
        p->cgd.tiki = cgi.R_Model_GetHandle(ent.hModel);

        // Set the reftype based on the modelname
        if (p->modelname == "*beam") {
            ent.reType       = RT_BEAM;
            ent.customShader = cgi.R_RegisterShader("beamshader");
        } else if (strstr(p->modelname, ".spr")) {
            ent.reType = RT_SPRITE;
        } else {
            ent.reType = RT_MODEL;
        }

        // Set the animation
        if (m_spawnthing->animName.length() && p->cgd.tiki) {
            ent.frameInfo[0].index = cgi.Anim_NumForName(p->cgd.tiki, m_spawnthing->animName);

            if (ent.frameInfo[0].index < 0) {
                ent.frameInfo[0].index = 0;
            }

            ent.frameInfo[0].weight = 1.0f;
            ent.frameInfo[0].time   = 0.0f;
            ent.actionWeight        = 1.0f;
        } else if (ent.reType == RT_MODEL && p->cgd.tiki) {
            ent.frameInfo[0].index = cgi.Anim_NumForName(p->cgd.tiki, "idle");

            if (ent.frameInfo[0].index < 0) {
                ent.frameInfo[0].index = 0;
            }

            ent.frameInfo[0].weight = 1.0f;
            ent.frameInfo[0].time   = 0.0f;
            ent.actionWeight        = 1.0f;
        }

        // Randomize the scale
        if (m_spawnthing->cgd.flags & T_RANDSCALE) // Check for random scale
        {
            ent.scale    = RandomizeRange(m_spawnthing->cgd.scalemin, m_spawnthing->cgd.scalemax);
            p->cgd.scale = ent.scale;
        } else {
            ent.scale = m_spawnthing->cgd.scale;
        }

        ent.scale *= current_entity_scale;

        // CURRENT ENTITY INFLUENCES ON THE TEMPMODELS HAPPEN HERE
        // copy over the renderfx from the current_entity, but only the flags we
        // want
        if (current_entity) {
            // explicitly add RF_LIGHTING ORIGIN and RF_SHADOWPLANE because we
            // don't want those on dynamic objects
            ent.renderfx |= (current_entity->renderfx & ~(RF_FLAGS_NOT_INHERITED | RF_LIGHTING_ORIGIN));
        }

        // Set up modulation for constant color
        for (i = 0; i < 4; i++) {
            p->cgd.color[i]   = m_spawnthing->cgd.color[i];
            ent.shaderRGBA[i] = (byte)(p->cgd.color[i] * 255.0);
        }

        if (p->cgd.flags2 & T2_VARYCOLOR) {
            for (i = 0; i < 3; i++) {
                p->cgd.color[i] *= 0.8f + random() * 0.2f;
            }
        }

        // Apply the alpha from the current_entity to the tempmodel
        if (current_entity) {
            if (current_entity->shaderRGBA[3] != 255) {
                // pre-multiply the alpha from the entity
                for (i = 0; i < 4; i++) {
                    p->cgd.color[3] *= current_entity->shaderRGBA[3] / 255.0;
                    ent.shaderRGBA[3] = current_entity->shaderRGBA[3];
                }
            }

            if (m_spawnthing->cgd.color[3] < 1.0f) {
                p->cgd.color[3] *= m_spawnthing->cgd.color[3];
                ent.shaderRGBA[3] = (int)(p->cgd.color[3] * 255.0f);
            }
        }

        p->ent     = ent;
        p->lastEnt = ent;
        p->number  = -1;

        // If createTime is specified, the use it.  Otherwise use the createTime
        // from the spawnthing.
        p->aliveTime = 0;

        // If animateonce is set, set the life = to the length of the anim
        if ((m_spawnthing->cgd.flags & T_ANIMATEONCE) && (p->ent.frameInfo[0].index > 0)) {
            p->cgd.life = cgi.Anim_Time(p->cgd.tiki, p->ent.frameInfo[0].index) * 1000.0f;
        } else {
            p->cgd.life = m_spawnthing->cgd.life;

            if (m_spawnthing->life_random) {
                p->cgd.life += m_spawnthing->life_random * random();
            }
        }

        // HZM coop - BRASS STAYS: ejected shell casings normally fade out in ~2s. Detect the shell model
        // (any weapon's eject, players AND AI - they all spawn client tempmodels) and give it a long life +
        // push the fade to the very end, so brass collects on the ground. Capped by cg_max_tempmodels (old
        // brass recycles). coop_brassLife = seconds the casing lingers (0 = vanilla). Kept moderate so brass
        // doesn't starve the tempmodel pool of other effects in a long firefight.
        {
            static cvar_t *pBL = NULL;
            if (!pBL) { pBL = cgi.Cvar_Get("coop_brassLife", "45", CVAR_ARCHIVE); }
            if (pBL && pBL->value > 0.0f && p->modelname.length() && strstr(p->modelname.c_str(), "shell")) {
                p->cgd.life = pBL->value * 1000.0f;
                if (p->cgd.flags & T_FADE) {
                    p->cgd.fadedelay = p->cgd.life * 0.85f; // stay solid ~85% of life, then fade out gracefully
                }
            }
        }

        p->lastAnimTime          = p->cgd.createTime;
        p->lastPhysicsTime       = p->cgd.createTime;
        p->killTime              = cg.time + p->cgd.life; // The time the tempmodel will die
        p->seed                  = m_seed++;              // For use with randomizations
        p->cgd.velocity          = Vector(0, 0, 0);       // Zero out the velocity
        p->next_bouncesound_time = 0;                     // Init the next bouncesound time

        if (p->cgd.flags & T_TWINKLE) {
            if (random() > 0.5f) {
                p->cgd.flags |= T_TWINKLE_OFF;
            }
        }

        if (p->cgd.flags2 & T2_TRAIL) {
            // Assign a global number to this entity from the
            // command_time_manager Tempmodels with trails need their own unique
            // number.
            p->number = m_command_time_manager.AssignNumber();
            p->cgd.flags |= T_ASSIGNED_NUMBER;
            int        oldnum     = current_entity_number;
            centity_t *oldcent    = current_centity;
            current_centity       = NULL;
            current_entity_number = p->number;

            Event *swipeEv = new Event(EV_Client_SwipeOn);
            swipeEv->AddString(p->cgd.swipe_shader);
            swipeEv->AddString(p->cgd.swipe_tag_start);
            swipeEv->AddString(p->cgd.swipe_tag_end);
            swipeEv->AddFloat(p->cgd.swipe_life);

            commandManager.ProcessEvent(swipeEv);

            current_centity       = oldcent;
            current_entity_number = oldnum;
        }

        // Check to see if this tiki has any emitters bound to it and update
        // it's number.  This is used for updating emitters that are attached to
        // tempmodels.
        if (p->cgd.tiki) {
            for (i = 1; i <= m_emitters.NumObjects(); i++) {
                spawnthing_t *st = m_emitters.ObjectAt(i);

                if (st->cgd.tiki == p->cgd.tiki) {
                    // Assign this tempmodel a number if he doesn't already have
                    // one
                    if (p->number == -1) {
                        p->number = st->AssignNumber();
                    }

                    st->GetEmitTime(p->number);
                }
            }
        }

        for (i = 0; i < 3; i++) {
            // Randomize avelocity or set absolute
            p->cgd.avelocity[i] = m_spawnthing->avelocity_amplitude[i] * random() + m_spawnthing->avelocity_base[i];

            // Randomize angles or set absolute
            p->cgd.angles[i] = m_spawnthing->angles_amplitude[i] * random() + m_spawnthing->cgd.angles[i];
        }

        // If forward velocity is set, just use that otherwise use random
        // variation of the velocity
        if (m_spawnthing->forwardVelocity != 0) {
            for (i = 0; i < 3; i++) {
                p->cgd.velocity[i] = newForward[i] * m_spawnthing->forwardVelocity * current_entity_scale;
            }
        }

        if (p->cgd.flags2 & T2_PARALLEL) {
            Vector v1 = p->cgd.origin - cg.refdef.vieworg;
            vectoangles(v1, p->cgd.angles);
        }

        AnglesToAxis(p->cgd.angles, m_spawnthing->axis);
        AxisCopy(m_spawnthing->axis, p->ent.axis);

        // Random offsets along axis
        for (i = 0; i < 3; i++) {
            if (p->cgd.flags2 & T2_PARALLEL) {
                p->cgd.origin +=
                    Vector(m_spawnthing->axis[i])
                    * ((m_spawnthing->axis_offset_amplitude[i] * random() + m_spawnthing->axis_offset_base[i])
                       * current_entity_scale);
            } else {
                float hzmR = random();
                if (hzmCluster > 0.0f) {
                    hzmR = hzmClu[i] + (hzmR - 0.5f) * hzmCluster;   // around the burst's centre
                    hzmR = hzmR < 0.0f ? 0.0f : (hzmR > 1.0f ? 1.0f : hzmR);
                }
                p->cgd.origin +=
                    Vector(m_spawnthing->tag_axis[i])
                    * ((m_spawnthing->axis_offset_amplitude[i] * hzmR + m_spawnthing->axis_offset_base[i])
                       * current_entity_scale);
            }
        }

        if (m_spawnthing->cgd.flags2 & T2_RADIALVELOCITY) {
            float fLength;

            p->cgd.velocity = p->cgd.origin - start;

            fLength = p->cgd.velocity.length();
            if (fLength) {
                float fVel = m_spawnthing->cgd.velocity[0]
                           + (m_spawnthing->cgd.velocity[1] + m_spawnthing->cgd.velocity[2] * random()) / fLength;

                p->cgd.velocity *= fVel;
            }
        }

        // HZM coop [convfx entityaxis] the entity's angles turn the EMIT BOX only: the launch velocity stays in world
        // axes, as the acceleration already does. EA's tilted roof / beam fires (1_11 gable, RoofFire_01: line, launch
        // and acceleration all on the package's z) are spawned along the rafter and rise straight up in the original;
        // with randvelaxis on the rafter too, every tongue slid along the beam and hugged it (it13 vs xemu).
        // cg_hzmEntAxisVel 1 = the old behaviour (velocity follows the entity too), for an A/B.
        static cvar_t *hzmEntAxisVel = NULL;
        if (!hzmEntAxisVel) {
            hzmEntAxisVel = cgi.Cvar_Get("cg_hzmEntAxisVel", "0", 0);
        }
        const qboolean worldVel =
            (m_spawnthing->cgd.conv.entaxis && m_spawnthing->tagnum == -1 && !hzmEntAxisVel->integer) ? qtrue : qfalse;

        for (i = 0; i < 3; i++) {
            float fVel =
                (m_spawnthing->randvel_base[i] + m_spawnthing->randvel_amplitude[i] * random()) * current_entity_scale;

            if (m_spawnthing->cgd.flags & T_RANDVELAXIS) {
                if (worldVel) {
                    p->cgd.velocity[i] += fVel;
                } else if (p->cgd.flags2 & T2_NOTAGAXIS) {
                    p->cgd.velocity += fVel * Vector(m_spawnthing->axis[i]);
                } else {
                    p->cgd.velocity += fVel * Vector(m_spawnthing->tag_axis[i]);
                }
            } else {
                p->cgd.velocity[i] += fVel;
            }
        }

        if (p->cgd.flags & (T_ALIGN | T_DETAIL)) {
            p->cgd.angles = p->cgd.velocity.toAngles();
        }

        p->cgd.origin += p->cgd.velocity * (p->aliveTime / 1000.0) * current_entity_scale;

        if (p->cgd.flags & T_AUTOCALCLIFE) {
            Vector  end, delta;
            float   length, speed;
            vec3_t  vForward;
            trace_t trace;

            AngleVectorsLeft(p->cgd.angles, vForward, NULL, NULL);

            end = p->cgd.origin + Vector(vForward) * MAP_SIZE;
            CG_Trace(
                &trace,
                p->cgd.origin,
                vec_zero,
                vec_zero,
                end,
                ENTITYNUM_NONE,
                CONTENTS_SOLID | CONTENTS_WATER,
                qfalse,
                qfalse,
                "AutoCalcLife"
            );

            delta  = trace.endpos - p->cgd.origin;
            length = delta.length();
            speed  = p->cgd.velocity.length();

            p->cgd.life = (length / speed) * 1000.0f;
        }

        // global fading is based on the number of animations in the
        // current_entity's animation
        if (current_entity) {
            if (m_spawnthing->cgd.flags & (T_GLOBALFADEIN | T_GLOBALFADEOUT)) {
                int numframes = cgi.Anim_NumFrames(current_tiki, current_entity->frameInfo[0].index);

                p->cgd.alpha = (float)current_entity->wasframe / (float)numframes;

                if (m_spawnthing->cgd.flags & T_GLOBALFADEOUT) {
                    p->cgd.alpha = 1.0f - p->cgd.alpha;
                }
            }
        }

        // Make sure to not spawn the world model as a tempmodel
        // Of course it would become extremely confusing...
        if (!(p->cgd.flags & T_DLIGHT) && p->ent.reType == RT_MODEL && !p->ent.hModel) {
            Com_Printf("^~^~^ not spawning tempmodel because it is using the world as a brush model\n");
            FreeTempModel(p);
            break;
        }

        if (m_spawnthing->cgd.flags2 & T2_RELATIVEANGLES) {
            float mat[3][3];

            MatrixMultiply(m_spawnthing->axis, p->ent.axis, mat);
            VectorCopy(mat[0], p->ent.axis[0]);
            VectorCopy(mat[1], p->ent.axis[1]);
            VectorCopy(mat[2], p->ent.axis[2]);
            MatrixToEulerAngles(p->ent.axis, p->cgd.angles);
        }

        // HZM coop [convfx] this particle's own picks from the ranges, and a prerolled particle's head start
        if (p->cgd.conv.on || cg_hzmConvPrerollAge > 0) {
            hzmConvFx_t *c = &p->cgd.conv;
            float        r0 = random(), r1 = random();
            int          k;

            for (k = 0; k < 3; k++) {
                c->pc0[k] = c->c0[k] + (c->c0[k + 3] - c->c0[k]) * r0;
                c->pc1[k] = c->c1[k] + (c->c1[k + 3] - c->c1[k]) * r1;
                c->v0[k]  = p->cgd.velocity[k];
            }
            c->pa0   = c->a0 + (c->a1 - c->a0) * random();
            c->baseZ = m_spawnthing->cgd.origin[2];
            c->owner       = (c->ownerFadeMs > 0) ? current_entity_number : -1;   // [eawire 108] convfx ownerfade
            c->ownerGoneAt = 0;
            if (m_spawnthing->cgd.flags & (T_HARDLINK | T_PARENTLINK)) {
                c->on &= ~16;
            }

            if (cg_hzmConvPrerollAge > 0 && cg_hzmConvPrerollAge < p->cgd.life) {
                float t = cg_hzmConvPrerollAge * 0.001f;

                p->aliveTime = cg_hzmConvPrerollAge;
                p->cgd.createTime -= cg_hzmConvPrerollAge;
                p->cgd.origin += p->cgd.velocity * t;
                if (p->cgd.flags2 & T2_ACCEL) {
                    p->cgd.origin += p->cgd.accel * (0.5f * t * t);
                    p->cgd.velocity += p->cgd.accel * t;
                }
                if (p->cgd.scaleRate) {
                    p->ent.scale += p->cgd.scale * p->cgd.scaleRate * t;
                    if (p->ent.scale < 0.001f) {
                        p->ent.scale = 0.001f;
                    }
                }
                p->cgd.oldorigin = p->cgd.origin;
                VectorCopy(p->cgd.origin, p->ent.origin);
                p->lastEnt = p->ent;
            }
        }
    }
}
