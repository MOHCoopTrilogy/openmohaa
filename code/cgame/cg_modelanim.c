/*
===========================================================================
Copyright (C) 2025 the OpenMoHAA team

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
// Functions for doing model animation and attachments

#include "cg_local.h"
#include "tiki.h"
#include "../qcommon/hzm_terheight.h" // [dismember-66] drawn terrain height (corpses / pieces on clip slabs)
#include "../renderercommon/hzm_storm.h"

// [dismember-66] the drawn terrain of the current map (loaded once per map)
static hzmTerHeight_t s_cgTer;

static float CG_DrawnTerrainHeight(float x, float y)
{
    if (Q_stricmp(s_cgTer.map, cgs.mapname)) {
        void *buf = NULL;
        long  len = cgi.FS_ReadFile(cgs.mapname, &buf, qtrue);
        Q_strncpyz(s_cgTer.map, cgs.mapname, sizeof(s_cgTer.map));
        HZM_TerHeight_Parse(&s_cgTer, (const unsigned char *)buf, buf ? len : 0);
        if (buf) {
            cgi.FS_FreeFile(buf);
        }
    }
    return HZM_TerHeight_At(&s_cgTer, x, y);
}

// how far to lift an entity resting under the drawn terrain: a piece samples at its limb (origin2 = pivot + 10),
// a corpse at its origin; 0 when it is on or above the surface, or more than 32 u under it (a cellar, a tunnel)
float CG_DrawnTerrainLift(const entityState_t *s1, const vec3_t origin)
{
    float x = origin[0], y = origin[1], z = origin[2], h;

    if (s1->surfaces[30] & 0x01) {
        if (!s1->origin2[0] && !s1->origin2[1] && !s1->origin2[2]) {
            return 0;
        }
        if (!(s1->surfaces[30] & 0x02)) {
            return 0; // [dismember-74] the game saw a visible floor under it (bit 1 = rests on a nodraw slab)
        }
        x = s1->origin2[0];
        y = s1->origin2[1];
        z = s1->origin2[2] - 10.0f;
    }
    h = CG_DrawnTerrainHeight(x, y);
    if (h != HZM_TER_NONE && (s1->eFlags & EF_DEAD) && !(s1->surfaces[30] & 0x01)) {
        // a corpse is ~70 u long: on a bank the uphill half stayed inside the ground (cu58). Take the mean of the
        // centre and four points 14 u out, weighted to the centre, so the body sits ON the slope, not hung over it
        static const float o[4][2] = {{14, 0}, {-14, 0}, {0, 14}, {0, -14}};
        float              sum = 2.0f * h, w = 2.0f, hh;
        int                k;
        for (k = 0; k < 4; k++) {
            hh = CG_DrawnTerrainHeight(x + o[k][0], y + o[k][1]);
            if (hh != HZM_TER_NONE) {
                sum += hh > h ? hh : h; // never pulled below the centre
                w += 1.0f;
            }
        }
        h = sum / w;
    }
    if (h == HZM_TER_NONE || h - z <= 0.5f || h - z > 32.0f) {
        return 0;
    }
    return h - z;
} // HZM coop [2026-09-28] storm darkness: the contact decal under cloud

// HZM coop [revolver chambers 2026-10-12] how many coop_round<N> surfaces the held gun draws this frame (-1 = untouched)
static int s_coopRoundShow = -1, s_coopRoundEnt = -1;

// HZM coop [client clip clock 2026-10-13] A GUN CLIP LONGER THAN THE SERVER'S ROW (bug-3736). The aimed-reload /
// aimed-cycle swap below only replaces the animation INDEX in the slot where the server plays `reload` / `fire`,
// so the shown clip ended with the server's row - and the pistol lane had padded the Welrod / TT-33 `reload`
// (1 / 7 frames -> 73) and the Welrod `fire` (1 -> 26) to keep the picture, which held the SERVER's
// WEAPON_RELOADING / DoneFiring for 2.4 s / 0.87 s. Now the tik rows the server reads stay as released and the
// cgame keeps its own clock: when the swapped client clip is longer than the server's row it is latched (slot,
// start time, length); once the server's row has ended the latched slot is kept on the client clip, on that
// clock, until the clip is over. Dropped when any other weapon animation starts, when the first-person hands
// leave the row that belongs to it (reload: VM_ANIM_RELOAD; fire: the client-only aimed cycle), or when the
// weapon entity is no longer the held gun. Display only, local player only. Inert for every clip that is not
// longer than the server's row (all other guns). coop_vmGunClipClock 0 = off, 2 = print start / end.
typedef struct {
    int      ent; // weapon entity number, -1 = none
    dtiki_t *tiki;
    int      kind; // 1 reload, 2 fire
    int      slot;
    int      anim; // the client clip
    int      src; // the server's row
    int      start; // cg.time of the clip's frame 0
    int      lenMs;
    int      seen;
} coopGunLatch_t;
static coopGunLatch_t s_coopGunLatch = {-1, NULL, 0, 0, 0, 0, 0, 0, 0};
static cvar_t        *s_pCoopGunClock = NULL;

static void CoopGunLatchEnd(const char *why)
{
    if (s_coopGunLatch.ent != -1 && s_pCoopGunClock && s_pCoopGunClock->integer > 1) {
        cgi.Printf("GUNCLOCK end kind %d at %d ms of %d (%s)\n", s_coopGunLatch.kind, cg.time - s_coopGunLatch.start,
                   s_coopGunLatch.lenMs, why);
    }
    s_coopGunLatch.ent = -1;
}

// HZM coop [other players' ADS 2026-10-19, user item 3] Is another player AIMING? No network field says so, but the server
// puts a player in the AIM torso state while his ADS button is down, and that state's action is one of the coop_aim_* /
// prone / supine aim aliases (player_Torso.st), which every client sees in his entity's frameInfo. Cached per player tiki.
static qboolean CoopPlayerEntAimed(int num)
{
    static dtiki_t          *s_tiki = NULL;
    static int               s_idx[7];
    static const char *const s_names[7] = {"coop_aim_smg",     "coop_aim_mg",    "coop_aim_rifle", "coop_aim_pistol",
                                           "coop_prone_aim",   "coop_prone_aim_pistol", "coop_supine_aim"};
    centity_t               *ce;
    dtiki_t                 *pt;
    static int               s_hold[MAX_CLIENTS]; // the aim is held 500 ms past the last frame it was seen: the aimed SHOT is its own torso state
    int                      k, q;

    if (num < 0 || num >= MAX_CLIENTS) {
        return qfalse;
    }
    ce = &cg_entities[num];
    if (ce->currentState.eType != ET_PLAYER || (ce->currentState.eFlags & EF_DEAD) || ce->currentState.modelindex <= 0) {
        return qfalse;
    }
    pt = cgi.R_Model_GetHandle(cgs.model_draw[ce->currentState.modelindex]);
    if (!pt) {
        return qfalse;
    }
    if (pt != s_tiki) {
        for (q = 0; q < 7; q++) {
            s_idx[q] = cgi.Anim_NumForName(pt, s_names[q]);
        }
        s_tiki = pt;
    }
    for (k = 0; k < MAX_FRAMEINFOS; k++) {
        const frameInfo_t *fi = &ce->currentState.frameInfo[k];
        if (fi->weight <= 0.0f || fi->index < 0) {
            continue;
        }
        for (q = 0; q < 7; q++) {
            if (s_idx[q] >= 0 && fi->index == s_idx[q]) {
                s_hold[num] = cg.time + 500;
                return qtrue;
            }
        }
    }
    return (cg.time < s_hold[num]) ? qtrue : qfalse;
}

// HZM coop [other players' gun anims 2026-10-19] The server sends weapon animations to the OWNER only (measured: two clients, A's gun
// shows fire / reload in A's own snapshots and stays `idle` in B's). So another player's gun is driven here: a shot event
// (cg_parsemsg.cpp -> CG_CoopNoteOtherShot) starts `fire` (`fire_ads` while he is aimed and the tik has it), and the start of his torso
// reload animation starts `reload` (`reload_ads_loaded` while aimed). Display only; nothing is sent.
static int s_otherShotT[MAX_CLIENTS];
static int s_otherRelT[MAX_CLIENTS];
static int s_otherRelWas[MAX_CLIENTS];

void CG_CoopNoteOtherShot(const vec3_t org)
{
    int   i, best = -1;
    float bd = 90.0f * 90.0f;

    if (!cg.snap) {
        return;
    }
    for (i = 0; i < MAX_CLIENTS; i++) {
        centity_t *ce = &cg_entities[i];
        vec3_t     d;
        float      dd;
        if (i == cg.snap->ps.clientNum || ce->currentState.eType != ET_PLAYER || (ce->currentState.eFlags & EF_DEAD)) {
            continue;
        }
        VectorSubtract(ce->lerpOrigin, org, d);
        d[2] *= 0.5f;
        dd = VectorLengthSquared(d);
        if (dd < bd) {
            bd   = dd;
            best = i;
        }
    }
    if (best >= 0) {
        s_otherShotT[best] = cg.time;
    }
}

// HZM coop [stress reload 2026-10-25] the client clip `<base>_s` / `<base>_m` for a stressed / fumbled reload when the tik
// has it, else `<base>` (a gun whose variant is not baked keeps the calm client clip). Index or -1.
static int s_coopRowVar = 0; // which server reload row shows on the held gun: 0 reload, 1 reload_s, 2 reload_m
static int CoopVarRow(dtiki_t *tiki, const char *base, int var)
{
    if (var > 0) {
        char nm[MAX_QPATH];
        int  i;
        Com_sprintf(nm, sizeof(nm), "%s_%s", base, var == 2 ? "m" : "s");
        i = cgi.Anim_NumForName(tiki, nm);
        if (i != -1) {
            return i;
        }
    }
    return cgi.Anim_NumForName(tiki, base);
}

// is player `num`'s torso in a reload animation (its alias name carries "reload")?
static qboolean CoopPlayerEntReloading(int num)
{
    centity_t *ce = &cg_entities[num];
    dtiki_t   *pt;
    int        k;

    if (num < 0 || num >= MAX_CLIENTS || ce->currentState.eType != ET_PLAYER || ce->currentState.modelindex <= 0) {
        return qfalse;
    }
    pt = cgi.R_Model_GetHandle(cgs.model_draw[ce->currentState.modelindex]);
    if (!pt) {
        return qfalse;
    }
    for (k = 0; k < MAX_FRAMEINFOS; k++) {
        const frameInfo_t *fi = &ce->currentState.frameInfo[k];
        const char        *nm;
        if (fi->weight <= 0.0f || fi->index < 0) {
            continue;
        }
        nm = cgi.Anim_NameForNum(pt, fi->index);
        if (nm && strstr(nm, "reload")) {
            return qtrue;
        }
    }
    return qfalse;
}

// the server's row `iSrc` is showing in `slot` at time `t` (s) and the cgame shows `iSwap` there (-1 = no swap)
static void CoopGunLatchSee(int ent, dtiki_t *tiki, int kind, int slot, int iSrc, int iSwap, float t)
{
    float fSwap, fSrc;
    if (!s_pCoopGunClock) {
        s_pCoopGunClock = cgi.Cvar_Get("coop_vmGunClipClock", "1", 0);
    }
    if (!s_pCoopGunClock->integer || iSwap == -1 || iSrc == -1 || slot < 0) {
        if (s_coopGunLatch.ent == ent && s_coopGunLatch.kind == kind) {
            CoopGunLatchEnd("row shown unswapped");
        }
        return;
    }
    fSwap = cgi.Anim_Time(tiki, iSwap);
    fSrc  = cgi.Anim_Time(tiki, iSrc);
    if (fSwap <= fSrc + 0.05f) {
        if (s_coopGunLatch.ent == ent && s_coopGunLatch.kind == kind) {
            CoopGunLatchEnd("clip not longer");
        }
        return;
    }
    if (s_coopGunLatch.ent != ent || s_coopGunLatch.tiki != tiki || s_coopGunLatch.anim != iSwap
        || s_coopGunLatch.slot != slot || abs((cg.time - (int)(t * 1000.0f)) - s_coopGunLatch.start) > 300) {
        if (s_pCoopGunClock->integer > 1) {
            cgi.Printf("GUNCLOCK start kind %d slot %d clip %.2f s (server row %.2f s)\n", kind, slot, fSwap, fSrc);
        }
    }
    s_coopGunLatch.ent   = ent;
    s_coopGunLatch.tiki  = tiki;
    s_coopGunLatch.kind  = kind;
    s_coopGunLatch.slot  = slot;
    s_coopGunLatch.anim  = iSwap;
    s_coopGunLatch.src   = iSrc;
    s_coopGunLatch.start = cg.time - (int)(t * 1000.0f);
    s_coopGunLatch.lenMs = (int)(fSwap * 1000.0f);
    s_coopGunLatch.seen  = cg.time;
}

// after the swaps: the server's row is over but the client clip is not - keep showing it on the client clock
static void CoopGunLatchApply(int ent, refEntity_t *model)
{
    int k, el, iIdle, iIdleEmpty;
    if (s_coopGunLatch.ent == -1) {
        return;
    }
    if (s_coopGunLatch.ent != ent || s_coopGunLatch.tiki != model->tiki) {
        if (cg.time - s_coopGunLatch.seen > 250 || cg.time < s_coopGunLatch.seen) {
            CoopGunLatchEnd("gun gone");
        }
        return;
    }
    s_coopGunLatch.seen = cg.time;
    el                  = cg.time - s_coopGunLatch.start;
    if (el < 0 || el >= s_coopGunLatch.lenMs) {
        CoopGunLatchEnd("clip over");
        return;
    }
    iIdle      = cgi.Anim_NumForName(model->tiki, "idle");
    iIdleEmpty = cgi.Anim_NumForName(model->tiki, "idle_empty");
    for (k = 0; k < MAX_FRAMEINFOS; k++) {
        int idx = model->frameInfo[k].index;
        if (!model->frameInfo[k].weight) {
            continue;
        }
        if (idx == s_coopGunLatch.anim || idx == s_coopGunLatch.src) {
            return; // the server's row is still showing (swapped above): its clock leads
        }
        if (idx != iIdle && idx != iIdleEmpty) {
            CoopGunLatchEnd("another weapon animation");
            return;
        }
    }
    if (s_coopGunLatch.kind == 1 && el > 300 && cgi.anim && cgi.anim->g_iLastVMAnim != VM_ANIM_RELOAD) {
        CoopGunLatchEnd("hands left the reload");
        return;
    }
    if (s_coopGunLatch.kind == 2 && el > 150 && !CG_VMAimedCycleActive()) {
        CoopGunLatchEnd("hands left the cycle");
        return;
    }
    for (k = 0; k < MAX_FRAMEINFOS; k++) {
        model->frameInfo[k].weight = 0.0f;
    }
    model->frameInfo[s_coopGunLatch.slot].index  = s_coopGunLatch.anim;
    model->frameInfo[s_coopGunLatch.slot].time   = (float)el / 1000.0f;
    model->frameInfo[s_coopGunLatch.slot].weight = 1.0f;
}

static qboolean cg_forceModelAllowed = qfalse;

// HZM coop [225] - set while dispatching frame commands for the draw-skipped 1P turret viewmodel
// in 3P: CG_ProcessEntityCommands (cg_commands.cpp) then runs only the SOUND-family commands, so
// the hidden gun keeps firing audio but never spawns its muzzle flash at the player's eyes.
qboolean cg_bCoopMuteVisualCmds = qfalse;

/* HZM coop [user 2026-08-21] GUNVIS PROBE. "random times now where my gun will just disappear,
   any gun at all, and then come back."

   There are FOUR independent paths that can blank the weapon or the arms, and guessing between
   them has a poor record on this project. So record WHICH one fired, with the state that decided
   it. Both probes are EDGE-TRIGGERED off a single shared visibility state per subject - one
   variable, not a hidden flag and a shown flag, because two independent latches can never both
   reset and the probe goes silent after its first print. coop_gunVisTrace 1. */
static int s_coopGunVis  = -1;   /* -1 unknown, 0 shown, 1 hidden - WEAPON */
static int s_coopArmsVis = -1;   /* -1 unknown, 0 shown, 1 hidden - ARMS   */
/* [user 2026-08-22, bug-2049] THE BLIND SPOT. The two probes above sit inside the surface-hide
   branches, so they only ever see a model that IS being drawn and is choosing to blank its
   surfaces. They cannot see a model that is never SUBMITTED - and the whole
   R_AddRefEntityToScene call is wrapped in `!(renderfx & RF_DONTDRAW) && !bCoopHideDraw`.
   A model skipped there vanishes with the arms, together, for as long as the flag holds, and
   logs NOTHING.
   That is exactly what the user reports and exactly what the probe kept missing: nine GUNVIS
   edges captured across a session in which the gun visibly vanished several more times than
   that, with the parent-miss DPrintf confirmed at zero under developer 2. Four hypotheses were
   tested and refuted against the code before instrumenting this one - which is the lesson, not
   the hypotheses. */
static int s_coopDrawVis = -1;   /* -1 unknown, 0 submitted, 1 SKIPPED - whole viewmodel */
static cvar_t *s_pGunVis = NULL;

static void CoopGunVisNote(int *pState, int bHidden, const char *why, int bUnarmed)
{
    /* HZM coop [user 2026-08-22, bug-2048] DEFAULT ON. This probe is EDGE-TRIGGERED - it prints
       only when visibility actually changes, so on a normal session that is a handful of lines,
       and zero while nothing is wrong. Left at 0 it was never armed once across two full capture
       sessions, so when the user asked why the gun vanishes there was no evidence at all and I
       spent the investigation guessing between four paths - which is the exact failure this
       probe was written to prevent. A diagnostic that has to be switched on in advance only ever
       catches bugs you already knew about. */
    // HZM coop [bug-2090] DEFAULTED OFF 2026-08-24. bug-2049 defaulted this probe ON so a session
    // could capture HIDE-WEAPON / HIDE-ARMS edges; bug-2066 CLOSED that hunt (the flicker is
    // EF_UNARMED during the weapon give) and nothing turned it back off, so it shipped armed to
    // players in v1.4.4 - the same class the v1.4.0 audit caught for coop_goreDebug/coop_profProbe.
    //
    // The default change alone reaches NOBODY. It is CVAR_ARCHIVE and shipped as 1, so every player
    // who has already launched carries `seta coop_gunVisTrace "1"` and Cvar_Get keeps an existing
    // value while updating only the reset string. Clear a stale 1 ONCE per session - the same fossil
    // fix used for coop_lowAmmoTell and coop_idleBolt (TRAPS T7). The static means a deliberate
    // `coop_gunVisTrace 1` typed at the console afterwards still holds for the rest of the session.
    if (!s_pGunVis) {
        s_pGunVis = cgi.Cvar_Get("coop_gunVisTrace", "0", CVAR_ARCHIVE);
        if (s_pGunVis->integer) { cgi.Cvar_Set("coop_gunVisTrace", "0"); }
    }
    if (!s_pGunVis->integer) { *pState = bHidden; return; }
    if (*pState == bHidden)  { return; }
    *pState = bHidden;
    cgi.Printf("^~^~^ GUNVIS t=%d %s inzoom=%d unarmed=%d drawvm=%d health=%d vmanim=%d pmflags=0x%x\n",
               cg.time, why,
               cg.snap ? cg.snap->ps.stats[STAT_INZOOM] : -1,
               bUnarmed,
               cg_drawviewmodel ? cg_drawviewmodel->integer : -1,
               cg.snap ? cg.snap->ps.stats[STAT_HEALTH] : -1,
               cg.snap ? cg.snap->ps.iViewModelAnim : -1,
               cg.snap ? cg.snap->ps.pm_flags : 0);
}

/*
===============
CG_GetPlayerModelTiki
===============
*/
const char *CG_GetPlayerModelTiki(const char *modelName)
{
    return va("models/player/%s.tik", modelName);
}

/*
===============
CG_GetPlayerLocalModelTiki
===============
*/
const char *CG_GetPlayerLocalModelTiki(const char *modelName)
{
    return va("models/player/%s_fps.tik", modelName);
}

/*
===============
CG_PlayerTeamIcon
===============
*/
void CG_PlayerTeamIcon(refEntity_t *pModel, entityState_t *pPlayerState)
{
    qboolean bInArtillery, bInTeam, bSpecialIcon;

    if (cg_protocol < PROTOCOL_MOHTA_MIN) {
        if (pPlayerState->eFlags & EF_ALLIES) {
            cg.clientinfo[pPlayerState->number].team = TEAM_ALLIES;
        } else if (pPlayerState->eFlags & EF_AXIS) {
            cg.clientinfo[pPlayerState->number].team = TEAM_AXIS;
        } else {
            cg.clientinfo[pPlayerState->number].team = TEAM_NONE;
        }
    }

    if (pPlayerState->number == cg.snap->ps.clientNum || CG_DemoHudMode() == 3 || !CG_DemoShowIcons()) {
        return; // HZM coop - demo clean shot: no team icons over heads
    }

    bInTeam      = qfalse;
    bSpecialIcon = qfalse;
    if (cgs.gametype > GT_FFA
        && (cg.snap->ps.stats[STAT_TEAM] == TEAM_ALLIES && (pPlayerState->eFlags & EF_ALLIES)
            || cg.snap->ps.stats[STAT_TEAM] == TEAM_AXIS && (pPlayerState->eFlags & EF_AXIS)
            || cg.snap->ps.stats[STAT_TEAM] != TEAM_AXIS && cg.snap->ps.stats[STAT_TEAM] != TEAM_ALLIES
                   && (pPlayerState->eFlags & EF_ANY_TEAM) != 0)) {
        bInTeam = qtrue;
    }

    if (cgs.gametype <= GT_FFA) {
        return;
    }

    bInArtillery = qfalse;
    if (pPlayerState->eFlags & EF_PLAYER_ARTILLERY) {
        bInArtillery = qtrue;
    }

    if (bInTeam || (pPlayerState->eFlags & (EF_PLAYER_IN_MENU | EF_PLAYER_TALKING)) || bInArtillery) {
        int         i;
        int         iTag;
        float       fAlpha;
        float       fDist;
        vec3_t      vTmp;
        refEntity_t iconEnt;

        memset(&iconEnt, 0, sizeof(iconEnt));
        if ((pPlayerState->eFlags & EF_PLAYER_TALKING) != 0 && ((cg.time >> 8) & 1) != 0) {
            iconEnt.hModel = cgi.R_RegisterModel("textures/hud/talking_headicon.spr");
            bSpecialIcon   = qtrue;
        } else if ((pPlayerState->eFlags & EF_PLAYER_IN_MENU) != 0) {
            iconEnt.hModel = cgi.R_RegisterModel("textures/hud/inmenu_headicon.spr");
            bSpecialIcon   = qtrue;
        } else {
            if (!bInTeam) {
                return;
            }

            if (bInArtillery) {
                iconEnt.hModel = cgi.R_RegisterModel("textures/hud/inmenu_artilleryicon.spr");
                bSpecialIcon   = qtrue;
            } else if ((pPlayerState->eFlags & 0x80) != 0) {
                iconEnt.hModel = cgi.R_RegisterModel("textures/hud/allies_headicon.spr");
            } else {
                iconEnt.hModel = cgi.R_RegisterModel("textures/hud/axis_headicon.spr");
            }
        }

        memset(vTmp, 0, sizeof(vTmp));
        AnglesToAxis(vTmp, iconEnt.axis);

        iconEnt.scale              = 0.5f;
        iconEnt.renderfx           = 0;
        iconEnt.reType             = RT_SPRITE;
        iconEnt.shaderTime         = 0.0f;
        iconEnt.frameInfo[0].index = 0;
        iconEnt.shaderRGBA[0]      = -1;
        iconEnt.shaderRGBA[1]      = -1;
        iconEnt.shaderRGBA[2]      = -1;
        VectorCopy(pModel->origin, iconEnt.origin);

        iTag = cgi.Tag_NumForName(pModel->tiki, "eyes bone");
        if (iTag == -1) {
            iconEnt.origin[2] = iconEnt.origin[2] + 96.0f;
        } else {
            orientation_t oEyes = cgi.TIKI_Orientation(pModel, iTag);

            for (i = 0; i < 3; ++i) {
                VectorMA(iconEnt.origin, oEyes.origin[i], pModel->axis[i], iconEnt.origin);
            }

            iconEnt.origin[2] = iconEnt.origin[2] + 20.0f;
        }

        VectorSubtract(iconEnt.origin, cg.refdef.vieworg, vTmp);
        fDist = VectorLength(vTmp);

        if (fDist < 256.0f) {
            iconEnt.scale = fDist / 853.0f + 0.2f;
        } else if (fDist > 512.0f) {
            // Make sure to scale so the icon can be seen far away
            iconEnt.scale = (fDist - 512.0f) / 2560.0f + 0.5f;
        }

        if (iconEnt.scale > 1.0f) {
            iconEnt.scale = 1.0f;
        }

        if (fDist > 256.0) {
            fAlpha = 1.0f;
        } else if (fDist >= 72.0f) {
            fAlpha = (fDist - 72.0f) / 184.0f;
        } else {
            fAlpha = 0.0f;
        }

        if (cg.snap->ps.stats[STAT_TEAM] == TEAM_ALLIES || cg.snap->ps.stats[STAT_TEAM] == TEAM_AXIS) {
            fAlpha = fAlpha * 0.65f;
        } else {
            fAlpha = fAlpha * 0.4f;
        }

        if (bSpecialIcon) {
            int value = (int)((fAlpha + 0.6f) * 255.0f);
            if (value > 255) {
                value = 255;
            }
            iconEnt.shaderRGBA[3] = value;
        } else {
            iconEnt.shaderRGBA[3] = (int)(fAlpha * 255.0f);
        }

        if (fAlpha > 0.0 || bSpecialIcon) {
            if (bSpecialIcon) {
                VectorMA(iconEnt.origin, -2.0f, cg.refdef.viewaxis[0], iconEnt.origin);
                iconEnt.scale += 0.05f;
            }

            cgi.R_AddRefSpriteToScene(&iconEnt);

            if (bSpecialIcon && bInTeam && fAlpha > 0.0f) {
                if (pPlayerState->eFlags & EF_ALLIES) {
                    iconEnt.hModel = cgi.R_RegisterModel("textures/hud/allies_headicon.spr");
                } else {
                    iconEnt.hModel = cgi.R_RegisterModel("textures/hud/axis_headicon.spr");
                }
                VectorMA(iconEnt.origin, 4.0f, cg.refdef.viewaxis[0], iconEnt.origin);
                iconEnt.scale         = iconEnt.scale - 0.1;
                iconEnt.shaderRGBA[3] = (int)(fAlpha * 255.0f);
                cgi.R_AddRefSpriteToScene(&iconEnt);
            }
        }
    }
}

/*
===============
CG_ActorOverheadIcon
Draws an authentic MP-style overhead faction marker above an AI actor's head, using
the SAME render path as CG_PlayerTeamIcon: a world-space RT_SPRITE billboard submitted
via cgi.R_AddRefSpriteToScene. The engine sizes/positions it, so it sits centered above
the head and stays a readable size at range (the previous hand-rolled 2D screen
projection drifted off to the side and mis-scaled). bEnemy selects the swastika sprite
(axis) vs the allied star sprite. Anchored to the head tag + 20 units, same as players.
===============
*/
/* iconType: 0 = allied star, 1 = axis swastika, 2 = officer eagle (Reichsadler),
 *           3 = surrendered German (star | Balkenkreuz badge, split diagonally) [user 2026-10-05] */
static void CG_ActorOverheadIcon(refEntity_t *pModel, int iconType)
{
    int         i, iTag;
    float       fAlpha, fDist;
    vec3_t      vTmp;
    refEntity_t iconEnt;
    const char *sprName;

    if (CG_DemoHudMode() == 3 || !CG_DemoShowIcons()) {
        return; // HZM coop - demo clean shot: no overhead markers
    }
    if (iconType == 3) {
        sprName = "textures/hud/coop_surrender_icon.spr";
    } else if (iconType == 2) {
        sprName = "textures/hud/coop_officer_icon.spr";
    } else if (iconType == 1) {
        sprName = "textures/hud/coop_axis_icon.spr";
    } else {
        sprName = "textures/hud/coop_ally_icon.spr";
    }

    memset(&iconEnt, 0, sizeof(iconEnt));
    iconEnt.hModel = cgi.R_RegisterModel(sprName);
    if (!iconEnt.hModel) {
        return;
    }

    memset(vTmp, 0, sizeof(vTmp));
    AnglesToAxis(vTmp, iconEnt.axis);

    iconEnt.scale              = 0.5f;
    iconEnt.renderfx           = 0;
    iconEnt.reType             = RT_SPRITE;
    iconEnt.shaderTime         = 0.0f;
    iconEnt.frameInfo[0].index = 0;
    iconEnt.shaderRGBA[0]      = -1;
    iconEnt.shaderRGBA[1]      = -1;
    iconEnt.shaderRGBA[2]      = -1;
    VectorCopy(pModel->origin, iconEnt.origin);

    iTag = cgi.Tag_NumForName(pModel->tiki, "eyes bone");
    if (iTag == -1) {
        iTag = cgi.Tag_NumForName(pModel->tiki, "Bip01 Head");
    }
    if (iTag == -1) {
        iconEnt.origin[2] = iconEnt.origin[2] + 96.0f;
    } else {
        orientation_t oHead = cgi.TIKI_Orientation(pModel, iTag);
        for (i = 0; i < 3; ++i) {
            VectorMA(iconEnt.origin, oHead.origin[i], pModel->axis[i], iconEnt.origin);
        }
        iconEnt.origin[2] = iconEnt.origin[2] + 20.0f;
    }

    VectorSubtract(iconEnt.origin, cg.refdef.vieworg, vTmp);
    fDist = VectorLength(vTmp);

    if (fDist < 256.0f) {
        iconEnt.scale = fDist / 853.0f + 0.2f;
    } else if (fDist > 512.0f) {
        iconEnt.scale = (fDist - 512.0f) / 2560.0f + 0.5f;
    }
    if (iconEnt.scale > 1.0f) {
        iconEnt.scale = 1.0f;
    }

    if (fDist > 256.0f) {
        fAlpha = 1.0f;
    } else if (fDist >= 72.0f) {
        fAlpha = (fDist - 72.0f) / 184.0f;
    } else {
        fAlpha = 0.0f;
    }
    // HZM coop [user 2026-10-05] the surrendered marker is range-limited like the downed-teammate icon
    // (cg_coopbleed.c): full to 1000u, gone by 1200u. A world sprite is depth-tested, so never through walls.
    if (iconType == 3 && fDist > 1000.0f) {
        fAlpha *= (fDist < 1200.0f) ? (1200.0f - fDist) / 200.0f : 0.0f;
    }
    // HZM coop [v1.10.61, user 2026-11-02] "You can see reinforcement icons through blizzards and fog as an outline when they are far
    // away". The sprite shader has no fog stage, so the marker stayed fully visible after the fog had swallowed the soldier under it.
    // Fade it with the live fog distance: full to 45 % of the far plane, gone by 75 %, where the fog has hidden the body.
    if (cg.refdef.farplane_distance > 1.0f) {
        float fF0 = cg.refdef.farplane_distance * 0.45f;
        float fF1 = cg.refdef.farplane_distance * 0.75f;
        if (fDist >= fF1) {
            fAlpha = 0.0f;
        } else if (fDist > fF0) {
            fAlpha *= (fF1 - fDist) / (fF1 - fF0);
        }
    }
    iconEnt.shaderRGBA[3] = (int)(fAlpha * 255.0f);

    // HZM coop - sprite world size = image pixel dims * scale (tr_model sprite path), so the HD icon
    // upscale (textures/hud/coop_*_icon.tga 32 -> 128) quadrupled the on-screen size ("overhead icons
    // are now MASSIVE"). Normalize back to the 32px-authored world size the distance curve above expects.
    iconEnt.scale *= 32.0f / 128.0f;

    if (fAlpha > 0.0f) {
        cgi.R_AddRefSpriteToScene(&iconEnt);
    }
}

/* Retained as an empty stub so CG_Draw2D's call (cg_drawtools.cpp) still links. The
 * old deferred 2D-stretchpic icon buffer it used to flush is gone, replaced by the
 * RT_SPRITE world sprite in CG_ActorOverheadIcon above. */
void CG_DrawCoopIcons(void)
{
}

/*
===============
CG_InterpolateAnimParms

Interpolate between current and next entity
===============
*/
void CG_InterpolateAnimParms(entityState_t *state, entityState_t *sNext, refEntity_t *model)
{
    static cvar_t *vmEntity = NULL;
    int            i;
    float          t;
    float          animLength;
    float          t1, t2;

    if (!vmEntity) {
        vmEntity = cgi.Cvar_Get("viewmodelanim", "1", 0);
    }

    if (sNext && sNext->usageIndex == state->usageIndex) {
        t1 = cg.time - cg.snap->serverTime;
        t2 = cg.nextSnap->serverTime - cg.snap->serverTime;
        t  = t1 / t2;

        model->actionWeight = (sNext->actionWeight - state->actionWeight) * t + state->actionWeight;

        for (i = 0; i < MAX_FRAMEINFOS; i++) {
            if (sNext->frameInfo[i].weight) {
                model->frameInfo[i].index = sNext->frameInfo[i].index;
                if (sNext->frameInfo[i].index == state->frameInfo[i].index && state->frameInfo[i].weight) {
                    model->frameInfo[i].weight =
                        (sNext->frameInfo[i].weight - state->frameInfo[i].weight) * t + state->frameInfo[i].weight;

                    if (sNext->frameInfo[i].time >= state->frameInfo[i].time) {
                        model->frameInfo[i].time =
                            (sNext->frameInfo[i].time - state->frameInfo[i].time) * t + state->frameInfo[i].time;
                    } else {
                        animLength = cgi.Anim_Time(model->tiki, sNext->frameInfo[i].index);
                        if (!animLength) {
                            t1 = 0.0;
                        } else {
                            t1 = (animLength + sNext->frameInfo[i].time - state->frameInfo[i].time) * t
                               + state->frameInfo[i].time;
                        }

                        t2 = t1;
                        while (t2 > animLength) {
                            t2 -= animLength;

                            if (t2 == t1) {
                                t2 = 1.0;
                                break;
                            }

                            t1 = t2;
                        }

                        model->frameInfo[i].time = t2;
                    }
                } else {
                    animLength = cgi.Anim_Time(model->tiki, sNext->frameInfo[i].index);
                    if (!animLength) {
                        t1 = 0.0;
                    } else {
                        t1 = sNext->frameInfo[i].time - (cg.nextSnap->serverTime - cg.time) / 1000.0;
                    }

                    model->frameInfo[i].time   = Q_max(0, t1);
                    model->frameInfo[i].weight = sNext->frameInfo[i].weight;
                }
            } else if (sNext->frameInfo[i].index == state->frameInfo[i].index) {
                animLength = cgi.Anim_Time(model->tiki, sNext->frameInfo[i].index);
                if (!animLength) {
                    t1 = 0.0;
                } else {
                    t1 = (cg.time - cg.snap->serverTime) / 1000.0 + state->frameInfo[i].time;
                }

                model->frameInfo[i].index  = Q_clamp_int(state->frameInfo[i].index, 0, model->tiki->a->num_anims - 1);
                model->frameInfo[i].time   = Q_min(animLength, t1);
                model->frameInfo[i].weight = (1.0 - t) * state->frameInfo[i].weight;
            } else {
                model->frameInfo[i].index  = -1;
                model->frameInfo[i].weight = 0.0;
            }
        }
    } else {
        // no next state, don't blend anims

        model->actionWeight = state->actionWeight;
        for (i = 0; i < MAX_FRAMEINFOS; i++) {
            if (state->frameInfo[i].weight) {
                model->frameInfo[i].index  = Q_clamp_int(state->frameInfo[i].index, 0, model->tiki->a->num_anims - 1);
                model->frameInfo[i].time   = state->frameInfo[i].time;
                model->frameInfo[i].weight = state->frameInfo[i].weight;
            } else {
                model->frameInfo[i].index  = -1;
                model->frameInfo[i].weight = 0.0;
            }
        }
    }

    if (vmEntity->integer == state->number) {
        static cvar_t *curanim;
        if (!curanim) {
            curanim = cgi.Cvar_Get("viewmodelanimslot", "1", 0);
        }

        cgi.Cvar_Set("viewmodelanimclienttime", va("%0.2f", model->frameInfo[curanim->integer].time));
    }
}

/*
===============
CG_CastFootShadow

Cast complex foot shadow using lights
===============
*/
void CG_CastFootShadow(const vec_t *vLightPos, vec_t *vLightIntensity, int iTag, refEntity_t *model)
{
    int           i;
    float         fAlpha;
    float         fLength;
    float         fWidth;
    float         fAlphaOfs;
    float         fOfs;
    float         fPitchCos;
    vec3_t        vPos;
    vec3_t        vEnd;
    vec3_t        vDelta;
    vec3_t        vLightAngles;
    trace_t       trace;
    orientation_t oFoot;

    VectorCopy(model->origin, vPos);
    oFoot = cgi.TIKI_Orientation(model, iTag);
    VectorMA(oFoot.origin, 2, oFoot.axis[1], vEnd);
    for (i = 0; i < 3; i++) {
        VectorMA(vPos, vEnd[i], model->axis[i], vPos);
    }

    if (cg_shadowdebug->integer) {
        vec3_t vDir;

        //
        // show debug lines
        //
        memset(vDir, 0, sizeof(vDir));
        for (i = 0; i < 3; ++i) {
            VectorMA(vDir, oFoot.axis[0][i], model->axis[i], vDir);
        }
        VectorMA(vPos, 32.0, vDir, vEnd);
        cgi.R_DebugLine(vPos, vEnd, 1.0, 0.0, 0.0, 1.0);

        memset(vDir, 0, sizeof(vDir));
        for (i = 0; i < 3; ++i) {
            VectorMA(vDir, oFoot.axis[1][i], model->axis[i], vDir);
        }
        VectorMA(vPos, 32.0, vDir, vEnd);
        cgi.R_DebugLine(vPos, vEnd, 0.0, 1.0, 0.0, 1.0);

        memset(vDir, 0, sizeof(vDir));
        for (i = 0; i < 3; ++i) {
            VectorMA(vDir, oFoot.axis[2][i], model->axis[i], vDir);
        }
        VectorMA(vPos, 32.0, vDir, vEnd);
        cgi.R_DebugLine(vPos, vEnd, 0.0, 0.0, 1.0, 1.0);
    }

    // calculate the direction
    VectorSubtract(vLightPos, vPos, vDelta);
    VectorNormalizeFast(vDelta);
    vectoangles(vDelta, vLightAngles);

    // normalize to 180 degrees
    if (vLightAngles[0] > 180) {
        vLightAngles[0] -= 360;
    }

    if (vLightAngles[0] > -5.7319679) {
        // FIXME: what is -5.7319679?
        return;
    }

    fPitchCos = cos(DEG2RAD(vLightAngles[0]));
    if (fPitchCos > 0.955) {
        fAlpha = 1.0 - (fPitchCos - 0.955) * 25;
    } else {
        fAlpha = 1.0;
    }

    fLength = fPitchCos * fPitchCos * 32.0 + fPitchCos * 8.0 + 10.0;
    fOfs    = 0.5 - (-4.1 / tan(DEG2RAD(vLightAngles[0])) + 4.0 - fLength) / fLength * 0.5;
    VectorMA(vPos, -96.0, vDelta, vEnd);
    CG_Trace(&trace, vPos, vec3_origin, vec3_origin, vEnd, 0, MASK_FOOTSHADOW, qfalse, qtrue, "CG_CastFootShadow");

    if (cg_shadowdebug->integer) {
        cgi.R_DebugLine(vPos, vLightPos, 0.75, 0.75, 0.5, 1.0);
        cgi.R_DebugLine(vPos, vEnd, 1.0, 1.0, 1.0, 1.0);
    }

    if (trace.fraction == 1.0) {
        return;
    }

    trace.fraction -= 0.0427f;
    if (trace.fraction < 0) {
        trace.fraction = 0;
    }

    fWidth    = 10.f - (1.f - trace.fraction) * 6.f;
    fAlphaOfs = (1.f - trace.fraction) * fAlpha;

    fAlpha = Q_max(vLightIntensity[0], Q_max(vLightIntensity[1], vLightIntensity[2]));

    if (fAlpha < 0.1) {
        vLightIntensity[0] *= 0.1 / fAlpha * fAlphaOfs;
        vLightIntensity[1] *= 0.1 / fAlpha * fAlphaOfs;
        vLightIntensity[2] *= 0.1 / fAlpha * fAlphaOfs;
    } else {
        vLightIntensity[0] *= fAlphaOfs;
        vLightIntensity[1] *= fAlphaOfs;
        vLightIntensity[2] *= fAlphaOfs;
    }

    fAlpha = Q_max(vLightIntensity[0], Q_max(vLightIntensity[1], vLightIntensity[2]));
    if (fAlpha > 0.6) {
        vLightIntensity[0] *= 0.6 / fAlpha;
        vLightIntensity[1] *= 0.6 / fAlpha;
        vLightIntensity[2] *= 0.6 / fAlpha;
    }

    if (vLightIntensity[0] <= 0.01 && vLightIntensity[1] <= 0.01 && vLightIntensity[2] <= 0.01) {
        return;
    }

    CG_ImpactMark(
        cgs.media.footShadowMarkShader,
        trace.endpos,
        trace.plane.normal,
        vLightAngles[1],
        fWidth,
        fLength,
        vLightIntensity[0],
        vLightIntensity[1],
        vLightIntensity[2],
        1.0,
        qfalse,
        qtrue,
        qfalse,
        qfalse,
        0.5,
        fOfs
    );
}

/*
===============
CG_CastSimpleFeetShadow

Cast basic feet shadow
===============
*/
void CG_CastSimpleFeetShadow(
    const trace_t *pTrace,
    float          fWidth,
    float          fAlpha,
    int            iRightTag,
    int            iLeftTag,
    const dtiki_t *tiki,
    refEntity_t   *model
)
{
    int           i;
    float         fShadowYaw;
    float         fLength;
    vec3_t        vPos, vRightPos, vLeftPos;
    vec3_t        vDelta;
    orientation_t oFoot;

    //
    // right foot
    //
    VectorCopy(pTrace->endpos, vRightPos);
    oFoot = cgi.TIKI_Orientation(model, iRightTag);
    VectorMA(oFoot.origin, 3, oFoot.axis[1], vPos);

    for (i = 0; i < 3; i++) {
        VectorMA(vRightPos, vPos[i], model->axis[i], vRightPos);
    }

    VectorMA(vRightPos, -2, oFoot.axis[1], vRightPos);

    //
    // left foot
    //
    VectorCopy(pTrace->endpos, vLeftPos);
    oFoot = cgi.TIKI_Orientation(model, iLeftTag);
    VectorMA(oFoot.origin, 3, oFoot.axis[1], vPos);

    for (i = 0; i < 3; i++) {
        VectorMA(vLeftPos, vPos[i], model->axis[i], vLeftPos);
    }

    VectorAdd(vRightPos, vLeftPos, vPos);
    VectorScale(vPos, 0.5, vPos);
    VectorSubtract(vRightPos, vLeftPos, vDelta);
    VectorMA(vLeftPos, 0.5, vDelta, vPos);

    // get the facing yaw
    fShadowYaw = vectoyaw(vDelta);
    fLength    = VectorNormalize(vDelta) * 0.5 + 12;
    if (fLength < fWidth * 0.7) {
        fLength = fWidth * 0.7;
    }

    // add the mark
    CG_ImpactMark(
        cgs.media.shadowMarkShader,
        vPos,
        pTrace->plane.normal,
        fShadowYaw,
        fWidth * 0.7,
        fLength,
        fAlpha,
        fAlpha,
        fAlpha,
        1.0,
        qfalse,
        qtrue,
        qfalse,
        qfalse,
        0.5,
        0.5
    );
}

/*
===============
CG_EntityShadow

Returns the Z component of the surface being shadowed

  should it return a full plane instead of a Z?
===============
*/
#define SHADOW_DISTANCE 96

qboolean CG_EntityShadow(centity_t *cent, refEntity_t *model)
{
    int     iTagL, iTagR;
    float   alpha;
    float   fWidth;
    vec3_t  end;
    vec3_t  vMins, vMaxs;
    vec3_t  vSize;
    trace_t trace;
    float   stormDecal; // HZM coop [2026-09-28] storm darkness

    iTagR = -1;
    stormDecal = 0.0f;   // HZM coop [2026-09-28] storm darkness: > 0 = real shadows are fading, decal only

    if (cg_shadows->integer == 0) {
        return qfalse;
    }

    if (model->renderfx & RF_SKYENTITY) {
        // no shadows on sky entities
        return qfalse;
    }

    // HZM gl2 REAL CHARACTER SHADOWS. renderergl2 publishes r_coopRealShadows = 1 only while
    // it is actually writing skeletal characters into the sun cascade shadow maps
    // (r_charShadows 1 and the sun chain live). Suppress BOTH the HZM Phase-A directional
    // decal immediately below AND every vanilla foot/blob path after it, so the player sees
    // exactly one shadow per actor instead of a real cast shadow with a decal painted on top.
    //
    // GL1-SAFE BY CONSTRUCTION: renderergl1 never sets this cvar, so under gl1 it stays at the
    // "0" default registered right here and this branch is never taken - gl1 behaviour is
    // bit-identical with no reasoning required. This mirrors the existing r_coopSunValid
    // pattern (published by renderergl1/tr_scene.c, consumed just below).
    //
    // NOT cg_shadows: that is the SAME cvar the renderers register their internal r_shadows
    // under, it gates the rend2 pshadow pass, it also gates CG_Splash water marks, and its
    // registration defaults disagree between cgame (0) and both renderers (1).
    //
    // To force the decal back on while real shadows are running: r_charShadowBlob 1
    // (renderer side - it makes the renderer publish 0 here).
    {
        static cvar_t *sRealShadows = NULL;
        if (!sRealShadows) {
            sRealShadows = cgi.Cvar_Get("r_coopRealShadows", "0", 0);
        }
        if (sRealShadows && sRealShadows->integer) {
            // HZM coop [2026-09-28] storm darkness: the real cast shadow fades with the sun under a storm deck, so a
            // round contact decal fades in by the same amount (the Phase-A branch below, stretch 1, alpha x fade)
            if (CG_HzmStorm_SunFade() < 0.02f) {
                return qfalse;
            }
            stormDecal = CG_HzmStorm_SunFade();
        }
    }

    // HZM coop - PHASE A directional shadow: when coop_shadowDir is on, draw a single elongated,
    // sun-oriented ground decal per model (overrides the straight-down foot/blob shadow). Uses fixed
    // sun-angle cvars (coop_shadowAz/El) so it needs no renderer sun-direction bridge. Pure cgame.
    {
        static cvar_t *sDir, *sAz, *sEl, *sLen, *sAuto, *sSunAz, *sSunEl, *sSunValid;
        if (!sDir) {
            sDir = cgi.Cvar_Get("coop_shadowDir", "1",   CVAR_ARCHIVE);
            sAz  = cgi.Cvar_Get("coop_shadowAz",  "45",  CVAR_ARCHIVE);   // MANUAL sun azimuth (deg)
            sEl  = cgi.Cvar_Get("coop_shadowEl",  "45",  CVAR_ARCHIVE);   // MANUAL sun elevation (deg); lower = longer
            sLen = cgi.Cvar_Get("coop_shadowLen", "1.5", CVAR_ARCHIVE);   // extra length multiplier
            // AUTO: follow the map's REAL sun (published each frame by the renderer, RE_RenderScene) when it has
            // one; otherwise fall back to the manual coop_shadowAz/El above. coop_shadowAuto 0 forces manual.
            sAuto     = cgi.Cvar_Get("coop_shadowAuto", "1",  CVAR_ARCHIVE);
            sSunAz    = cgi.Cvar_Get("r_coopSunAz",     "45", 0);
            sSunEl    = cgi.Cvar_Get("r_coopSunEl",     "45", 0);
            sSunValid = cgi.Cvar_Get("r_coopSunValid",  "0",  0);
        }
        if (!sDir->integer && stormDecal > 0.0f) {
            return qfalse;   // HZM coop [2026-09-28] real shadows + no Phase-A decal: today's behaviour
        }
        if (sDir->integer) {
            float azDeg = sAz->value;
            float elDeg = sEl->value;
            float w;
            if (sAuto->integer && sSunValid->integer) {
                azDeg = sSunAz->value;   // the map's real sun
                elDeg = sSunEl->value;
            }
            w = model->scale * cgi.R_ModelRadius(model->hModel);
            if (w < 1) {
                return qfalse;
            }
            VectorCopy(model->origin, end);
            end[2] -= SHADOW_DISTANCE;
            cgi.CM_BoxTrace(&trace, model->origin, end, vec3_origin, vec3_origin, 0, MASK_PLAYERSOLID, qfalse);
            if (trace.fraction == 1.0 || trace.startsolid || trace.allsolid) {
                return qfalse;
            }
            alpha = (1.0 - trace.fraction) * 0.65f;
            {
                float elr = elDeg * ((float)M_PI / 180.0f);
                float azr = azDeg * ((float)M_PI / 180.0f);
                // [user 2026-08-20] "shadows are looking gigantic again". The length is
                // 1 + len/tan(elevation), and tan collapses as the sun drops: at the 0.17rad
                // (9.7deg) floor this reaches 9.5x the model radius, which on a low-sun map is a
                // shadow the size of a truck. Clamp the RESULT rather than the elevation, so a
                // low sun still gives a long shadow but never an absurd one, and fade it as it
                // stretches - a real grazing shadow is long AND faint, not long and black.
                float stretch = 1.0f + sLen->value / tan(elr < 0.17f ? 0.17f : elr);
                {
                    static cvar_t *sMax = NULL;
                    float          cap;
                    if (!sMax) {
                        sMax = cgi.Cvar_Get("coop_shadowStretchMax", "3.0", CVAR_ARCHIVE);
                    }
                    cap = sMax->value > 1.0f ? sMax->value : 1.0f;
                    if (stretch > cap) {
                        alpha  *= cap / stretch; // longer than we allow => proportionally fainter
                        stretch = cap;
                    }
                }
                // HZM coop [2026-09-28] storm darkness: no sun under a storm deck - the shadow shrinks to a round
                // contact shadow (the offset below follows stretch, so it also re-centres)
                stretch = 1.0f + (stretch - 1.0f) * (1.0f - CG_HzmStorm_SunFade());
                if (stormDecal > 0.0f) {
                    stretch = 1.0f;
                    alpha  *= stormDecal;
                }
                vec3_t sunH, pos;
                sunH[0] = (float)cos(azr);
                sunH[1] = (float)sin(azr);
                sunH[2] = 0.0f;
                // trail the shadow centre away from the sun so it reads as cast behind the model
                VectorMA(trace.endpos, -w * (stretch - 1.0f) * 0.5f, sunH, pos);
                CG_ImpactMark(
                    cgs.media.shadowMarkShader, pos, trace.plane.normal,
                    azDeg, w * stretch, w, alpha, alpha, alpha, 1,
                    qfalse, qtrue, qfalse, qfalse, 0.5f, 0.5f);
            }
            return qtrue;
        }
    }

    if (cg_shadows->integer == 2 && (model->renderfx & RF_SHADOW_PRECISE)) {
        iTagL = cgi.Tag_NumForName(model->tiki, "Bip01 L Foot");
        if (iTagL != -1) {
            iTagR = cgi.Tag_NumForName(model->tiki, "Bip01 R Foot");
        }

        if (iTagR != -1) {
            int    iNumLights, iCurrLight;
            vec3_t avLightPos[16], avLightIntensity[16];

            iNumLights = Q_clamp(cg_shadowscount->integer, 1, 8);
            iNumLights = cgi.R_GatherLightSources(model->origin, avLightPos, avLightIntensity, iNumLights);
            if (iNumLights) {
                for (iCurrLight = 0; iCurrLight < iNumLights; iCurrLight++) {
                    CG_CastFootShadow(avLightPos[iCurrLight], avLightIntensity[iCurrLight], iTagL, model);
                    CG_CastFootShadow(avLightPos[iCurrLight], avLightIntensity[iCurrLight], iTagR, model);
                }

                // shadow was casted properly
                return qtrue;
            }
        }
    }

    // send a trace down from the player to the ground
    VectorCopy(model->origin, end);
    end[2] -= SHADOW_DISTANCE;

    cgi.CM_BoxTrace(&trace, model->origin, end, vec3_origin, vec3_origin, 0, MASK_PLAYERSOLID, qfalse);

    // no shadow if too high
    if (trace.fraction == 1.0) {
        return qfalse;
    }

    // since 2.0: no shadow if solid
    if (trace.startsolid || trace.allsolid) {
        return qfalse;
    }

    if ((cg_shadows->integer == 3) && (model->renderfx & RF_SHADOW_PRECISE)) {
        return qtrue;
    }

    //
    // get the bounds of the current frame
    //
    fWidth = model->scale * cgi.R_ModelRadius(model->hModel);
    if (fWidth < 1) {
        return qfalse;
    }

    // fade the shadow out with height
    alpha = (1.0 - trace.fraction) * 0.65f;

    if (model->renderfx & RF_SHADOW_PRECISE) {
        iTagL = cgi.Tag_NumForName(model->tiki, "Bip01 L Foot");
        if (iTagL != -1) {
            iTagR = cgi.Tag_NumForName(model->tiki, "Bip01 R Foot");
        }

        if (iTagR != -1) {
            if (cg_shadows->integer == 2) {
                alpha *= 0.6f;
            }

            CG_CastSimpleFeetShadow(&trace, fWidth, alpha, iTagR, iTagL, model->tiki, model);
            return qtrue;
        }
    }

    cgi.R_ModelBounds(model->hModel, vMins, vMaxs);
    VectorSubtract(vMaxs, vMins, vSize);
    VectorScale(vSize, 0.6f, vSize);

    // add the mark as a temporary, so it goes directly to the renderer
    // without taking a spot in the cg_marks array
    CG_ImpactMark(
        cgs.media.shadowMarkShader,
        trace.endpos,
        trace.plane.normal,
        cent->lerpAngles[YAW],
        vSize[1],
        vSize[0],
        alpha,
        alpha,
        alpha,
        1,
        qfalse,
        qtrue,
        qfalse,
        qfalse,
        0.5f,
        0.5f
    );

    return qtrue;
}

//
//
// NEW ANIMATION AND THREE PART MODEL SYSTEM
//
//

//=================
//CG_AnimationDebugMessage
//=================
void CG_AnimationDebugMessage(int number, const char *fmt, ...)
{
#ifndef NDEBUG
    if (cg_debugAnim->integer) {
        va_list argptr;
        char    msg[1024];

        va_start(argptr, fmt);
        Q_vsnprintf(msg, sizeof(msg), fmt, argptr);
        va_end(argptr);

        if ((!cg_debugAnimWatch->integer) || ((cg_debugAnimWatch->integer - 1) == number)) {
            if (cg_debugAnim->integer == 2) {
                cgi.DebugPrintf(msg);
            } else {
                cgi.Printf(msg);
            }
        }
    }
#endif
}

/*
======================
CG_AttachEntity

Modifies the entities position and axis by the given
tag location
======================
*/
void CG_AttachEntity(
    refEntity_t *entity, refEntity_t *parent, dtiki_t *tiki, int tagnum, qboolean use_angles, vec3_t attach_offset
)
{
    int i;
    orientation_t or ;
    vec3_t tempAxis[3];
    vec3_t vOrigin;
    vec3_t vDeltaLightOrg;

    or = cgi.TIKI_Orientation(parent, tagnum);
    //cgi.Printf( "th = %d %.2f %.2f %.2f\n", tikihandle, or.origin[ 0 ], or.origin[ 1 ], or.origin[ 2 ] );

    VectorSubtract(entity->lightingOrigin, entity->origin, vDeltaLightOrg);
    VectorCopy(parent->origin, entity->origin);

    for (i = 0; i < 3; i++) {
        VectorMA(entity->origin, or.origin[i], parent->axis[i], entity->origin);
    }

    if (attach_offset[0] || attach_offset[1] || attach_offset[2]) {
        MatrixMultiply(or.axis, parent->axis, tempAxis);

        for (i = 0; i < 3; i++) {
            VectorMA(entity->origin, attach_offset[i], tempAxis[i], entity->origin);
        }
    }

    VectorCopy(entity->origin, entity->oldorigin);

    if (use_angles) {
        MatrixMultiply(entity->axis, or.axis, tempAxis);
        MatrixMultiply(tempAxis, parent->axis, entity->axis);
    }

    entity->scale *= parent->scale;
    entity->renderfx |= (parent->renderfx & ~(RF_FLAGS_NOT_INHERITED | RF_LIGHTING_ORIGIN));

    MatrixTransformVectorRight(entity->axis, vDeltaLightOrg, vOrigin);
    VectorAdd(entity->origin, vOrigin, entity->lightingOrigin);
}

/*
===============
CG_AttachEyeEntity
===============
*/
void CG_AttachEyeEntity(
    refEntity_t *entity, refEntity_t *parent, dtiki_t *tiki, int tagnum, qboolean use_angles, vec_t *attach_offset
)
{
    int i;

    VectorCopy(cg.refdef.vieworg, entity->origin);

    if (use_angles) {
        AnglesToAxis(cg.refdefViewAngles, entity->axis);
    }

    if (attach_offset[0] || attach_offset[1] || attach_offset[2]) {
        for (i = 0; i < 3; i++) {
            VectorMA(entity->origin, attach_offset[i], entity->axis[i], entity->origin);
        }
    }

    VectorCopy(entity->origin, entity->oldorigin);
    entity->scale *= parent->scale;
    entity->renderfx |= (parent->renderfx & ~(RF_FLAGS_NOT_INHERITED | RF_LIGHTING_ORIGIN));
    VectorCopy(parent->lightingOrigin, entity->lightingOrigin);
}

/*
===============
CG_IsValidServerModel
===============
*/
qboolean CG_IsValidServerModel(const char *modelpath)
{
    const char *str;
    int         i;

    for (i = 1; i < MAX_MODELS; i++) {
        str = CG_ConfigString(CS_MODELS + i);
        if (!Q_stricmp(str, modelpath)) {
            return qtrue;
        }
    }

    return qfalse;
}

/*
===============
CG_CheckValidModels

This verifies the allied player model and the german player model:
- If they don't exist on the client, reset to the default allied player model
- If they don't exist on the server, don't allow forceModel so the client explicitly know the skin isn't supported
===============
*/
void CG_CheckValidModels()
{
    const char *modelpath;
    qboolean    isDirty = qfalse;

    if (dm_playermodel->modified) {
        // Check for allied model
        modelpath = va("models/player/%s.tik", dm_playermodel->string);
        if (!cgi.R_RegisterModel(modelpath)) {
            cgi.Printf(
                "Allied model '%s' is invalid, resetting to '%s'\n", dm_playermodel->string, dm_playermodel->resetString
            );

            cgi.Cvar_Set("dm_playermodel", dm_playermodel->resetString);
            modelpath = va("models/player/%s.tik", dm_playermodel->string);
        }

        cg.serverAlliedModelValid = CG_IsValidServerModel(modelpath);
    }

    if (dm_playergermanmodel->modified) {
        // Check for axis model
        modelpath = va("models/player/%s.tik", dm_playergermanmodel->string);
        if (!cgi.R_RegisterModel(modelpath)) {
            cgi.Printf(
                "Allied model '%s' is invalid, resetting to '%s'\n",
                dm_playergermanmodel->string,
                dm_playergermanmodel->resetString
            );

            cgi.Cvar_Set("dm_playergermanmodel", dm_playergermanmodel->resetString);
            modelpath = va("models/player/%s.tik", dm_playergermanmodel->string);
        }

        cg.serverAxisModelValid = CG_IsValidServerModel(modelpath);
    }

    if (dm_playermodel->modified || dm_playergermanmodel->modified) {
        cg_forceModelAllowed = cg.serverAlliedModelValid && cg.serverAxisModelValid;
    }
}

/*
===============
CG_ServerModelLoaded
===============
*/
void CG_ServerModelLoaded(const char *name, qhandle_t handle)
{
    if (!Q_stricmpn(name, "models/player/", 14) && (!cg.serverAlliedModelValid || !cg.serverAxisModelValid)) {
        char modelName[MAX_QPATH];
        COM_StripExtension(name + 14, modelName, sizeof(modelName));

        //
        // The player model has been loaded on the server
        // so try again parsing
        //
        if (!Q_stricmp(modelName, dm_playermodel->string)) {
            dm_playermodel->modified = qtrue;
        }
        if (!Q_stricmp(modelName, dm_playergermanmodel->string)) {
            dm_playergermanmodel->modified = qtrue;
        }
    }
}

/*
===============
CG_ServerModelUnloaded
===============
*/
void CG_ServerModelUnloaded(qhandle_t handle)
{
#if 0
    if (cg.serverAlliedModelValid && handle == cg.hAlliedPlayerModelHandle) {
        dm_playermodel->modified = qtrue;
    }
    if (cg.serverAxisModelValid && handle == cg.hAxisPlayerModelHandle) {
        dm_playergermanmodel->modified = qtrue;
    }
#endif
}

/*
===============
CG_UpdateForceModels
===============
*/
void CG_UpdateForceModels()
{
    qhandle_t hModel;
    char     *pszAlliesPartial;
    char     *pszAxisPartial;
    char      szAlliesModel[256];
    char      szAxisModel[256];
    qboolean  isDirty;

    isDirty = dm_playermodel->modified || dm_playergermanmodel->modified || cg_forceModel->modified;

    if (!cg_forceModelAllowed) {
        if (isDirty) {
            cgi.Printf(
                "One or more of the selected players model don't exist on the server or are not loaded, using the "
                "default skin\n"
            );
        }

        return;
    }

    if (cg.pAlliedPlayerModel && cg.pAxisPlayerModel && !isDirty) {
        return;
    }

    pszAlliesPartial = dm_playermodel->string;
    pszAxisPartial   = dm_playergermanmodel->string;

    Com_sprintf(szAlliesModel, sizeof(szAlliesModel), "models/player/%s.tik", pszAlliesPartial);
    Com_sprintf(szAxisModel, sizeof(szAxisModel), "models/player/%s.tik", pszAxisPartial);

    hModel = cg.serverAlliedModelValid ? cgi.R_RegisterModel(szAlliesModel) : 0;
    if (!hModel) {
        Com_sprintf(szAlliesModel, sizeof(szAlliesModel), "models/player/%s.tik", dm_playermodel->resetString);
        hModel = cgi.R_RegisterModel(szAlliesModel);
    }

    if (hModel) {
        cg.hAlliedPlayerModelHandle = hModel;
        cg.pAlliedPlayerModel       = cgi.R_Model_GetHandle(hModel);
        if (!cg.pAlliedPlayerModel) {
            cg.hAlliedPlayerModelHandle = 0;
        }
    } else {
        cg.hAlliedPlayerModelHandle = 0;
        cg.pAlliedPlayerModel       = NULL;
    }

    hModel = cg.serverAxisModelValid ? cgi.R_RegisterModel(szAxisModel) : 0;
    if (!hModel) {
        Com_sprintf(szAxisModel, sizeof(szAxisModel), "models/player/%s.tik", dm_playergermanmodel->resetString);
        hModel = cgi.R_RegisterModel(szAxisModel);
    }

    if (hModel) {
        cg.hAxisPlayerModelHandle = hModel;
        cg.pAxisPlayerModel       = cgi.R_Model_GetHandle(hModel);
        if (!cg.pAxisPlayerModel) {
            cg.hAxisPlayerModelHandle = 0;
        }
    } else {
        cg.hAxisPlayerModelHandle = 0;
        cg.pAxisPlayerModel       = 0;
    }

    // Clear modified flag
    //dm_playermodel->modified       = qfalse;
    //dm_playergermanmodel->modified = qfalse;
}

/*
===============
CG_ProcessPlayerModel

Checks player models, and update force models
===============
*/
void CG_ProcessPlayerModel()
{
    CG_CheckValidModels();
    if (cg_forceModel->integer) {
        CG_UpdateForceModels();
    }

    // Clear modified flag
    dm_playermodel->modified       = qfalse;
    dm_playergermanmodel->modified = qfalse;
    cg_forceModel->modified        = qfalse;
}

// HZM coop - BAKED per-gun ADS iron-sight tune, dialled in-game with the tuning workbench (numpad pad) and
// captured via adssave. name = weapon configstring (CS_WEAPONS). Standing pitch/yaw/roll + screen shift x/y
// are absolute; crouch values are EXTRA, added on top of the standing values while ducked. Guns NOT listed
// fall back to the global cg_ads* cvars. cg_modelanim applies the rotations; cg_view applies the shift.
static const adsGunTune_t s_adsGunTune[] = {
    //  name                     sP     sY     sR    sSx    sSy      cP     cY    cR    cSx    cSy
    { "Colt 45", -2.5f, -2.0f,  1.5f, -0.02f, -0.02f,   1.5f, -8.5f,  4.0f,  -0.14f,  0.04f },
    { "Walther P38", -1.5f, -0.5f,  1.5f,   0.0f, -0.02f,   0.5f, -9.5f,  1.0f, -0.145f,  0.02f },
    { "Webley Revolver",        2.5f, -1.5f,  0.0f, -0.02f, 0.12f,   0.5f,-10.0f, 1.0f,-0.16f, 0.08f },
    { "Nagant Revolver",        2.5f, -1.5f,  0.0f, -0.02f, 0.08f,   0.5f,-10.0f, 1.0f,-0.16f, 0.02f },
    { "Beretta",                0.0f, -1.0f, -2.0f,  0.005f, 0.075f, -1.0f, -8.5f, 1.0f,-0.14f, 0.02f },
    { "Hi-Standard Silenced",   0.0f, -1.0f, -2.0f, -0.02f, 0.02f,   1.0f, -8.0f, 1.0f,-0.12f, 0.02f },
    { "M1 Garand", -7.5f, -1.0f, -1.0f, -0.02f, -0.22f,   3.5f,-38.5f,  3.5f,  -0.75f,  0.08f },
    { "Mauser KAR 98K", -7.5f, -1.0f, -1.0f, -0.02f, -0.22f,   4.5f,-34.5f,  6.5f, -0.625f,  0.08f },
    { "Lee-Enfield", -7.0f, -1.0f,  1.0f, -0.02f, -0.26f,   2.0f,-34.5f,  0.0f, -0.625f, 0.045f },
    { "Mosin Nagant Rifle", -6.5f, -1.5f,  0.5f, -0.02f, -0.24f,   4.0f,-33.5f,  3.0f,  -0.61f, 0.105f },
    { "Carcano", -6.0f, -1.0f,  0.5f, -0.02f, -0.22f,   4.0f,-41.0f,  0.5f, -0.805f, 0.095f },
    { "DeLisle",                1.0f, -3.0f,  2.0f, -0.04f, 0.02f,   4.0f,-34.0f, 3.0f,-0.56f, 0.14f },
    { "Thompson",  1.0f,  2.0f,  0.0f,  0.02f,   0.0f,   1.0f,-10.5f,  1.5f, -0.165f,  0.02f },
    { "MP40",  0.5f,  2.0f, -1.5f,  0.02f,   0.0f,   2.5f,-20.0f,  1.5f, -0.335f,  0.05f },
    { "Sten Mark II",           1.0f,  1.5f, -1.5f,  0.02f,-0.04f,   1.0f,-20.0f, 1.5f,-0.28f, 0.02f },
    { "PPSH SMG", -2.5f, 11.0f, -2.0f,  0.14f, -0.08f,   1.5f,-18.0f,  2.5f,  -0.26f,  0.04f },
    { "Moschetto", -8.0f,  6.0f, -2.0f,  0.115f,-0.325f,   2.0f,-18.5f,  1.5f, -0.285f,-0.005f },
    { "BAR",  1.0f, -0.5f,  0.0f,   0.0f,  0.04f,   2.0f,-23.0f,  1.5f,  -0.38f, 0.155f },
    { "StG 44",  0.0f,  2.5f,  0.0f,  0.04f,  0.02f,   2.5f,-20.5f,  2.5f, -0.325f,  0.06f },
    { "Vickers-Berthier",  7.0f,-11.5f, -1.0f, -0.12f,  0.28f,   1.5f,-26.5f,  1.5f, -0.505f,  0.18f },
    { "Bazooka", 11.0f,  7.5f, -1.0f,  0.20f,  0.16f,   1.5f, -7.0f,  3.5f,  -0.06f, 0.055f },
    { "Panzerschreck",         11.0f,  7.5f, -1.0f,  0.08f, 0.30f,   1.5f, -7.0f, 1.0f,-0.06f, 0.04f },
    { "PIAT",                 -12.5f, 21.0f,  2.0f,  0.24f,-0.32f,   1.5f, -7.0f, 1.0f,-0.10f, 0.02f },
    { "shotgun",-12.5f, 12.0f,  2.0f,  0.12f, -0.42f,  -3.0f,-43.0f,  1.0f, -0.715f, -0.02f },
    // [user 07-18] grease guns: dialled on the SILENCED variant; regular M3 copied to match (same gun).
    { "Silenced Grease Gun",    3.0f,  0.0f,  0.0f,   0.0f, 0.095f,   1.0f,-10.5f,  1.5f, -0.165f,  0.02f },
    { "M3 Grease Gun",          3.0f,  0.0f,  0.0f,   0.0f, 0.095f,   1.0f,-10.5f,  1.5f, -0.165f,  0.02f },
    // [user 07-18 session 2] STANDING-ONLY tune pass (pistols + silenced variants, rifles, SMGs). The STAND
    // fields are dialled; the CROUCH fields on these NEW rows are the inherited default state the adssave
    // printed (crouch was NOT deliberately tuned this session) - fine as a starting point, refine later.
    // [user 2026-08-18] crouch re-synced to each gun's correct FAMILY donor ("i know i missed some for
    // crouch ads"): silenced pistols match their own base gun, PPS-43 the PPSH, Beretta M38 the Moschetto.
    // Still family guesses, not eyeballed - the standing fields remain the hand-dialled truth.
    { "Silenced Colt .45",      0.0f, -1.0f,  1.5f, -0.015f,-0.005f,   1.5f, -8.5f,  4.0f, -0.14f,  0.04f },
    { "Silenced Walther P38",  -2.0f,  0.0f,  1.5f, -0.005f,-0.025f,   0.5f, -9.5f,  1.0f, -0.145f,  0.02f },
    { "Silenced TT-33",        -2.0f, -1.0f,  1.5f, -0.01f, -0.015f,    1.0f, -8.0f,  1.0f, -0.12f,  0.02f },
    { "Silenced Beretta",      -1.0f, -1.5f,  1.5f, -0.005f, 0.01f, -1.0f, -8.5f, 1.0f,-0.14f, 0.02f },
    { "Silenced Luger P08",    -1.5f, -1.5f,  1.5f, -0.01f, -0.025f,   1.0f, -8.0f,  1.0f, -0.12f,  0.02f },
    { "Walther PPK",           -3.5f, -0.5f,  3.0f, -0.01f, -0.11f,    1.0f, -8.0f,  1.0f, -0.12f,  0.02f },
    { "Luger P08",              0.0f, -1.5f,  0.0f, -0.01f, -0.035f,   1.0f, -8.0f,  1.0f, -0.12f,  0.02f },
    { "Nambu Type 14",          1.5f, -1.5f,  0.0f, -0.015f, 0.015f,   1.0f, -8.0f,  1.0f, -0.12f,  0.02f },
    { "TT-33 Tokarev",         -1.0f, -0.5f,  0.0f, -0.015f,-0.01f,    1.0f, -8.0f,  1.0f, -0.12f,  0.02f },
    { "Welrod",                -1.0f, -2.0f,  0.0f, -0.015f,-0.01f,    1.0f, -8.0f,  1.0f, -0.12f,  0.02f },
    { "M1 Carbine",           -10.5f, -0.5f, -1.0f, -0.015f,-0.385f,   4.5f,-34.5f,  6.5f, -0.625f, 0.08f },
    { "Arisaka Type 99",       -7.0f, -1.0f,  1.0f, -0.015f,-0.29f,    2.0f,-34.5f,  0.0f, -0.625f, 0.045f },
    { "Springfield M1903",    -18.0f,  0.5f,  1.0f,  0.01f, -0.73f,    2.0f,-34.5f,  0.0f, -0.625f, 0.045f },
    { "Thompson 50rd",          4.5f,  2.0f,  0.0f,  0.02f,  0.08f,    1.0f,-10.5f,  1.5f, -0.165f, 0.02f },
    { "Silenced MP40",          4.5f,  4.0f,  0.0f,  0.045f, 0.095f,   2.5f,-20.0f,  1.5f, -0.335f,  0.05f },
    { "Type 100 SMG",          18.0f, -2.0f,  0.0f,  0.0f,   0.325f,   1.0f,-10.5f,  1.5f, -0.165f, 0.02f },
    { "Silenced PPS-43",       -2.0f,  4.0f,  0.0f,  0.065f, 0.005f,   1.5f,-18.0f,  2.5f,  -0.26f,  0.04f },
    { "Beretta M38",           -8.0f,  6.5f, -1.5f,  0.125f,-0.335f,   2.0f,-18.5f,  1.5f, -0.285f,-0.005f },
    { "Breda",                  1.5f,  2.0f, -3.0f,  0.045f, 0.035f,   2.0f,-23.0f,  1.5f, -0.38f,  0.155f },
};

/*
====================
CoopStripSkinSuffix

HZM coop [user 2026-08-17]. A skin variant is named "<Base Gun> (<Finish>)" - "Thompson (Gold)".
Strips the trailing parenthesised part so a cosmetic variant resolves to its base gun. Returns
qtrue only when something was actually stripped.
====================
*/
qboolean CoopStripSkinSuffix(const char *in, char *out, int outSize)
{
    const char *paren;
    const char *byo;
    int         len;

    if (!in || !*in || !out || outSize <= 0) {
        return qfalse;
    }
    // [discguns] a disc-gun weapon with a byo alias / sight row resolves to the base gun that row names (Sten Mk II(S)
    // (European Assault) -> Sten Mark II: the " (" cut alone gives "Sten Mk II(S)", which no table knows)
    byo = CG_AdsByoBaseName(in);
    if (byo && (int)strlen(byo) < outSize) {
        Q_strncpyz(out, byo, outSize);
        return qtrue;
    }
    paren = strstr(in, " (");
    if (!paren) {
        return qfalse;
    }
    len = (int)(paren - in);
    if (len <= 0 || len >= outSize) {
        return qfalse;
    }
    memcpy(out, in, len);
    out[len] = 0;
    return qtrue;
}

// [user 2026-08-18] "I wish there was a simpler way to get these new guns ads done and accurate
// without having to manually do it." DONOR ALIASES: a new gun that is mechanically the same
// family as a hand-dialled one borrows that gun's tune by name - one line here instead of a
// numpad session. Exact rows and the "(Finish)" strip still win, so any alias can be replaced
// by a real dialled row later without touching this list. Scoped guns are absent on purpose:
// their ADS is the scope overlay, not iron sights. Audit tool: docs/tools/ads_audit.py lists
// every shipped weapon name that resolves to no row.
static const char *const s_adsDonor[][2] = {
    {"DP-28",         "Vickers-Berthier"}, // top-magazine LMG, offset irons like the VB
    {"Bren",          "Vickers-Berthier"}, // [newguns 2026-11-09] the Bren rides the VB rig: same .303 top-magazine LMG, left-offset sights
    {"MP28",          "Sten Mark II"    }, // [newguns 2026-11-09] side-magazine SMG on the Sten rig
    {"FG 42",         "StG 44"          }, // shoulder-fired automatic rifle
    {"FG 42 Irons",   "StG 44"          }, // [fg42 irons 2026-10-13] the FG 42 without its scope: iron-sight aim
    {"G 43",          "M1 Garand"       }, // semi-auto battle rifle
    {"G 43 Irons",    "M1 Garand"       }, // [g43 irons 2026-10-12] the G43 without its scope: iron-sight aim
    {"SVT 40",        "M1 Garand"       }, // semi-auto battle rifle
    {"Johnson M1941", "M1 Garand"       }, // semi-auto battle rifle
    {"Gewehrgranate", "Mauser KAR 98K"  }, // kar98 body with a launcher cup
    {"Mauser C96",    "Luger P08"       }, // German pistol
    {"S&W M10 .38",   "Webley Revolver" }, // top-break-style revolver sight picture
    {"Lewis Gun",     "BAR"             }, // renamed from "BAR (M1918 WWI)" (reload audit 2026-10-05) - keeps its tune
    {"Webley Mk VI",  "Colt 45"         }, // renamed from "Colt 45 (M1911 WWI)" - keeps its tune
};

static float s_fAdsPose = 0.0f; // eased ADS pose factor (0 = hip, 1 = full sight alignment)

// HZM coop [user 2026-09-05] QUICK-DRAW: THE PARKED PRIMARY, PLACED IN VIEW SPACE.
//
// "with the quick swap to pistol, the thompson appears to be put away totally."
//
// It was never put away and it was never hidden. Player::CoopQDrawPose (player.cpp) calls
// Weapon::CoopQDrawPark, which attaches - it does not hideModel unless coop_qdrawShowPrimary is 0;
// the guard below only ZEROES s_fAdsPose; and the whitelist directly above admits tag_weapon_left
// to the first-person attach. The gun was drawn every single frame. It was drawn UNDER THE FLOOR OF
// THE FRUSTUM.
//
// In first person this branch resolves the tag on <skin>_fps.tik, not on the world model. EVERY
// player fps tik in the mod uses one rig - models/player/US_Army/USarmyplyr.skd, 103 of 103 - and
// on that rig tag_weapon_left is a child of "Bip01 L Hand", whose pose comes from whichever
// VIEWMODEL clip is playing. During a quick draw that is always a PISTOL clip, because
// CoopQDrawEnter ends in ViewModelAnim("pullout") and the client resolves the prefix from
// activeItems[1] == the sidearm. Measured by forward kinematics over the retail skc set, offsets
// from the "eyes bone" in game units (tik scale 0.52), and the screen fraction of the half-frame at
// cg_fov 80 on 4:3 where |x|,|y| <= 1 means on screen:
//
//   viewmodel/pistol/coltpose          fwd  +0.63  left +14.99  up -38.19    x=-28.5  y=-96.7
//   viewmodel/pistol/pullout_colt      fwd  +0.63  left +14.99  up -38.19    x=-28.5  y=-96.7
//   viewmodel/pistol/fire_colt   f2    fwd  -2.11                            BEHIND THE EYE
//   viewmodel/pistol/walk_colt         fwd  -0.25                            BEHIND THE EYE
//   viewmodel/pistol/crouch_coltpose   fwd  -0.25                            BEHIND THE EYE
//   viewmodel/pistol/crouch_colt_fire  fwd -35.60                            BEHIND THE EYE
//   viewmodel/pistol/run_colt          fwd  +3.82  left +20.59  up -38.26    x= -6.4  y=-15.9
//
// - i.e. the parked rifle sat at the character's left hip, ~38 units below the eye and level with
// or behind the near plane, in every stance the draw can be taken from. coop_qdrawParkOfs "-6 5 -4"
// then pushed it a further 6 units BACKWARD along that tag's own forward axis.
//
// THE RETAIL REFERENCE DOES NOT TRANSFER. `weaponcommand mainhand attachtohand offhand` at frame 1
// of every rifle reload really is visible in first person - but only because the RIFLE viewmodel
// clips author tag_weapon_left ON TOP OF tag_weapon_right. Measured, same method:
// viewmodel/rifle/idle_rifle and viewmodel/rifle/vm_riflereload have the two tags IDENTICAL to
// 0.01 units at every keyframe. That is a coincident-tag trick inside the rifle clips, not a
// general "the left tag is on screen" facility, and the quick draw does not play rifle clips.
//
// So the first-person placement is taken away from the skeleton entirely and expressed against the
// VIEW, exactly the way CG_AttachEyeEntity (:1029) already does for the "eyes bone" - cg.refdef and
// cg.refdefViewAngles are final by the time entities are added (CG_CalcViewValues runs to
// completion, CG_CalcFov included, before CG_AddPacketEntities; cg_view.c:4051 relies on the same
// ordering). coop_qdrawVOfs is (forward, left, up) in units FROM THE EYE; coop_qdrawVAng is
// (pitch, yaw, roll) composed in the view's own frame, not Euler-added to the view angles.
//
// WHY 20 12 -9. Half-frame at cg_fov 80 / 4:3 is tan(40) = 0.839 horizontally and 0.629 vertically
// per unit of depth, so at 20 units out the half-width is 16.78 and the half-height is 12.59:
//     x = -12 / 16.78 = -0.72      y = -9 / 12.59 = -0.72
// The grip lands ~14% across and ~86% down - the lower-left corner, comfortably inside the frame -
// while the measured PISTOL grip sits at x=+0.44 y=-0.56. Two guns, opposite sides of the frame,
// both on screen, which is the acceptance test. 20 rather than 18 so a butt-stock ~14 units behind
// the grip still clears r_znear. On 16:9 the engine widens the horizontal fov, which only moves the
// parked gun further INSIDE the frame; the vertical is unchanged.
//
// THIRD PERSON IS UNTOUCHED. This is the else arm of
// `s1->parent != cg.snap->ps.clientNum || bThirdPerson` (:1999), so a teammate still sees the rifle
// on the WORLD model's tag_weapon_left with the server-side coop_qdrawParkOfs/Ang pose, which is
// correct there - the world skeleton's left hand is where the left hand actually is.
//
// IDENTIFIED BY ENTITY NUMBER, NOT BY TAG. coop_qdrawOn now carries the parked weapon's entnum + 1
// (Player::TickCoopSidearm), because the left tag is shared: the 14 left-tag reload magazine props
// (bug-2241) ride the same tag on the same parent, and re-placing one of those into the corner of
// the frame would be a new bug of exactly the shape this one is.
// HZM coop [user 2026-10-05] quick-draw motion, cg_qdrawmotion.c
qboolean CG_QDMotion_Park(refEntity_t *ent, int iEntNum);
void     CG_QDMotion_SampleHeld(refEntity_t *ent, int iEntNum);
void     CG_QDMotion_ViewModel(refEntity_t *arms);
void     CG_QDMotion_Note(int iEntNum, const char *szTag, int iParked);

static qboolean CG_CoopQDrawIsParked(const entityState_t *s1)
{
    static cvar_t *pOn = NULL;

    if (!pOn) {
        pOn = cgi.Cvar_Get("coop_qdrawOn", "0", 0);
    }
    return (pOn->integer > 0 && s1->number == pOn->integer - 1) ? qtrue : qfalse;
}

// [user 2026-09-06] "off to the left but completely upside down ... it needs to practically look like the
// gun is being moved over to the left, out of the way, with the left hand, and it needs to be smooth."
//
// TWO THINGS THE FIRST CUT GOT WRONG, both visible in the user's screenshot. (1) The weapon mesh is not
// authored with its barrel on +X and its sights on +Z the way the pose assumed: parked at (10 -15 -25)
// it drew with the sights underneath - a half-turn about its own X (v2 read it as Y and reversed the
// muzzle; the second screenshot corrected that). The correction is a model-space half-turn whose axis
// coop_qdrawHoldFlip selects (2 = about X: negate the posed Y and Z rows, a proper rotation),
// so the pose cvars below say where the MUZZLE points and which way the SIGHTS face, in the view frame
// (pitch, yaw, roll; negative pitch = muzzle up, positive yaw = left), and read the way a person writes
// them. The defaults were derived from direction vectors and round-tripped through this same math by
// the fixer that wrote them, not typed from feel. (2) It snapped into place. The pose now eases from a
// FROM pose - low and centred, where the gun sat in both hands - to the HOLD pose over coop_qdrawHoldMs
// with a smoothstep, keyed on the parked entity number appearing or changing: no server change and no
// new state on the wire. On release the primary goes back into the hands as the viewmodel, drawn by
// the pullout clip, so there is nothing to ease out.
//
// NOT ARCHIVED, AND RENAMED. The first cut's coop_qdrawVOfs/VAng were CVAR_ARCHIVE, so the user's config
// now carries "10 -15 -25"; Cvar_Get keeps an existing value, and a changed code default under the old
// name would never have run. New names, no archive flag: what is written here is what draws.
static void CG_CoopQDrawParkInView(refEntity_t *ent, int iEntNum)
{
    static cvar_t *pOfs = NULL, *pAng = NULL, *pFromOfs = NULL, *pFromAng = NULL;
    static cvar_t *pMs = NULL, *pFlip = NULL, *pDbg = NULL;
    static int     iNext    = 0;
    static int     iLastEnt = -1, iLastTime = -1, iStart = 0;
    vec3_t         vOfs, vAng, vFromOfs, vFromAng, vO, vA;
    vec3_t         vView[3], vPose[3], vLocal[3];
    float          f, e;
    int            i;

    if (!pOfs) {
        pOfs     = cgi.Cvar_Get("coop_qdrawHoldOfs",     "16 10 -7",  0);
        // [user 2026-09-08, bug-2542] "gun is facing almost straight upwards". PITCH -37 -> 14.
        // AnglesToAxis puts axis[0][2] = -sin(pitch) (q_math.c:775-777), so a pitch of -37 aims the
        // BARREL 37 degrees UP. Screen-flat for this pose offset is pitch +14.09 - the grip is parked
        // forward and left of the eye, so a barrel angled slightly down projects as horizontal - which
        // makes the shipped value 51 degrees past flat and 65 degrees from horizontal on screen.
        // coop_qdrawHoldFlip cannot be the cause: flip 2 negates only rows 1 and 2 of the pose basis
        // (below), so it provably cannot alter barrel elevation.
        // This is a LIVE cvar, so it is dialable without a rebuild: coop_qdrawHoldAng "<pitch> 55 17".
        pAng     = cgi.Cvar_Get("coop_qdrawHoldAng",     "14 55 17",  0);
        pFromOfs = cgi.Cvar_Get("coop_qdrawHoldFromOfs", "14 2 -13",  0);
        pFromAng = cgi.Cvar_Get("coop_qdrawHoldFromAng", "18 3 0",  0);
        pMs      = cgi.Cvar_Get("coop_qdrawHoldMs",      "320",       0);
        pFlip    = cgi.Cvar_Get("coop_qdrawHoldFlip",    "2",         0);
        pDbg     = cgi.Cvar_Get("coop_qdrawVDbg",        "0",         0);
    }

    // A malformed cvar must not silently park the gun at the eye - that is the same invisible
    // failure this whole block exists to end. Fall back to the shipped pose instead.
    if (sscanf(pOfs->string, "%f %f %f", &vOfs[0], &vOfs[1], &vOfs[2]) != 3) {
        VectorSet(vOfs, 16.0f, 10.0f, -7.0f);
    }
    if (sscanf(pAng->string, "%f %f %f", &vAng[0], &vAng[1], &vAng[2]) != 3) {
        // [bug-2542] must match the Cvar_Get default above, or a malformed cvar silently restores the
        // 37-degrees-muzzle-up pose this fix exists to end.
        VectorSet(vAng, 14.0f, 55.0f, 17.0f);
    }
    if (sscanf(pFromOfs->string, "%f %f %f", &vFromOfs[0], &vFromOfs[1], &vFromOfs[2]) != 3) {
        VectorSet(vFromOfs, 14.0f, 2.0f, -13.0f);
    }
    if (sscanf(pFromAng->string, "%f %f %f", &vFromAng[0], &vFromAng[1], &vFromAng[2]) != 3) {
        VectorSet(vFromAng, 18.0f, 3.0f, 0.0f);
    }

    // A fresh park: a different entity, or this one not drawn parked within the last quarter second
    // (released and drawn again). Everything else is a continuing ease.
    if (iEntNum != iLastEnt || cg.time - iLastTime > 250) {
        iStart = cg.time;
    }
    iLastEnt  = iEntNum;
    iLastTime = cg.time;
    f = (pMs->value > 1.0f) ? (float)(cg.time - iStart) / pMs->value : 1.0f;
    if (f < 0.0f) { f = 0.0f; }
    if (f > 1.0f) { f = 1.0f; }
    e = f * f * (3.0f - 2.0f * f);
    for (i = 0; i < 3; i++) {
        vO[i] = vFromOfs[i] + (vOfs[i] - vFromOfs[i]) * e;
        vA[i] = LerpAngle(vFromAng[i], vAng[i], e);
    }

    AnglesToAxis(cg.refdefViewAngles, vView);

    VectorCopy(cg.refdef.vieworg, ent->origin);
    for (i = 0; i < 3; i++) {
        VectorMA(ent->origin, vO[i], vView[i], ent->origin);
    }
    VectorCopy(ent->origin, ent->oldorigin);
    VectorCopy(ent->origin, ent->lightingOrigin);

    // Composed, not Euler-added: adding roll to a pitched view rolls about the world axis and the
    // gun swings out of frame the moment you look up or down. The flip is the model-space half-turn
    // described above, applied to the posed frame (negating two rows keeps the determinant +1).
    AnglesToAxis(vA, vPose);
    // [user 2026-09-06, second screenshot] The v2 half-turn about Y sent the MUZZLE the wrong way: it drew
    // pointing down-right at the shooter with the stock up-left, i.e. the barrel had been on +X all along
    // and only the sights were inverted. The correction is therefore about X (keep X, negate Y and Z),
    // and the axis is now selectable so the next wrong guess costs an rcon line, not a build:
    // coop_qdrawHoldFlip 0 none, 1 about Y, 2 about X, 3 about Z. Each negates two rows: still a rotation.
    VectorCopy(vPose[0], vLocal[0]);
    VectorCopy(vPose[1], vLocal[1]);
    VectorCopy(vPose[2], vLocal[2]);
    switch (pFlip->integer) {
    case 1:
        VectorNegate(vPose[0], vLocal[0]);
        VectorNegate(vPose[2], vLocal[2]);
        break;
    case 2:
        VectorNegate(vPose[1], vLocal[1]);
        VectorNegate(vPose[2], vLocal[2]);
        break;
    case 3:
        VectorNegate(vPose[0], vLocal[0]);
        VectorNegate(vPose[1], vLocal[1]);
        break;
    default:
        break;
    }
    MatrixMultiply(vLocal, vView, ent->axis);

    // THE TUNING PROBE. coop_qdrawVDbg 1 prints the pose and the screen fraction the arithmetic above
    // predicts for the grip point, twice a second, so a tuning pass is a number rather than a squint.
    if (pDbg->integer && cg.time >= iNext) {
        static cvar_t *pWFov = NULL;
        float          fx = 9.99f, fy = 9.99f;
        float          fFovX = cg.refdef.fov_x, fFovY = cg.refdef.fov_y;

        iNext = cg.time + 500;
        // The parked gun inherits RF_DEPTHHACK and is drawn with the WEAPON projection whenever ADS has
        // zoomed the world fov (tr_main.c: r_weaponfovx), so the prediction has to use that fov or it
        // reads OFF-SCREEN for a gun that is on screen while the pistol is aimed.
        if (!pWFov) {
            pWFov = cgi.Cvar_Get("r_weaponfovx", "0", 0);
        }
        if (pWFov->value > 1.0f && fabs(pWFov->value - fFovX) > 0.05f && cg.refdef.width > 0) {
            fFovX = pWFov->value;
            fFovY = 2.0f * RAD2DEG(atan(tan(DEG2RAD(fFovX * 0.5f)) * (float)cg.refdef.height / (float)cg.refdef.width));
        }
        if (vO[0] > 0.01f && fFovX > 1.0f && fFovY > 1.0f) {
            fx = -vO[1] / (vO[0] * tan(DEG2RAD(fFovX * 0.5f)));
            fy = vO[2] / (vO[0] * tan(DEG2RAD(fFovY * 0.5f)));
        }
        cgi.Printf(
            "^~^~^ QDRAWVIS ent=%d ease=%.2f ofs=(%.1f %.1f %.1f) ang=(%.1f %.1f %.1f) flip=%d fov=(%.1f %.1f) screen=(%+.2f %+.2f) %s\n",
            iEntNum, e,
            vO[0], vO[1], vO[2], vA[0], vA[1], vA[2], pFlip->integer,
            fFovX, fFovY,
            fx, fy,
            (fx > -1.0f && fx < 1.0f && fy > -1.0f && fy < 1.0f) ? "IN-FRAME" : "OFF-SCREEN"
        );
    }
}

static const adsGunTune_t *CG_AdsTuneExact(const char *wpn)
{
    int i;

    for (i = 0; i < (int)(sizeof(s_adsGunTune) / sizeof(s_adsGunTune[0])); i++) {
        if (!Q_stricmp(wpn, s_adsGunTune[i].name)) {
            return &s_adsGunTune[i];
        }
    }
    return NULL;
}

const adsGunTune_t *CG_FindAdsTune(const char *wpn)
{
    int                 i;
    char                base[64];
    const char         *name;
    const adsGunTune_t *t;

    if (!wpn || !*wpn) {
        return NULL;
    }
    t = CG_AdsTuneExact(wpn);
    if (t) {
        return t;
    }
    //
    // [user 2026-08-17] No exact hit - fall back to the base gun. Without this a skin variant
    // silently loses every hand-dialled sight value in the table above, because the lookup is an
    // exact Q_stricmp and "Thompson (Gold)" is not "Thompson". Exact still wins, so a variant CAN
    // be given its own tuning later simply by adding a row for it.
    //
    name = wpn;
    if (CoopStripSkinSuffix(wpn, base, sizeof(base))) {
        name = base;
        t    = CG_AdsTuneExact(name);
        if (t) {
            return t;
        }
    }
    // [user 2026-08-18] donor stage: runs on the finish-stripped base name, so
    // "FG 42 (Gold)" -> "FG 42" -> StG 44's dialled values.
    for (i = 0; i < (int)(sizeof(s_adsDonor) / sizeof(s_adsDonor[0])); i++) {
        if (!Q_stricmp(name, s_adsDonor[i][0])) {
            return CG_AdsTuneExact(s_adsDonor[i][1]);
        }
    }
    return NULL;
}


/*
=================================================================================================
HZM coop [ironsights 2026-09-28] PER-FRAME IRON-SIGHT SOLVE.

"Are you capable of getting all guns perfectly aligned to their iron sights when in crouch, stand,
lean (left and right) and prone?"

The bullet leaves along the camera's final ray (Weapon::GetMuzzlePosition uses the eye position and
pitch/yaw the client sends each packet, which are cg.playerHeadPos / cg.refdefViewAngles), so the
point of impact is the SCREEN CENTRE in every stance. The sights are aligned when the AIM feature F
(front post tip / hood centre) projects to the centre and the REAR feature R projects onto it
(delta below it for the few guns with no post/notch pair).

The hand-dialled s_adsGunTune rows got there by eye, one stance at a time, and they paid for it
twice: prone and lean had no rows at all, and the screen shift is an NDC offset, so a row dialled
at 3440x1440 / fov 80 is off at any other aspect ratio or FOV slider value (a 16:9 player with the
Garand crouched was ~200 px off, predicted and measured - docs/proposals/ironsights_2026-09-28).

This solves it instead of dialling it, every frame, from the gun's own geometry:
  1. F and R are fixed points in weapon model space, extracted from the shipped mesh (generated
     table cg_adssights.h, one row per weapon TIKI, so variant meshes get their own geometry).
  2. The gun is taken in its CLEAN pose: the rig exactly as the camera placed it, before any feel
     layer (CG_AdsCleanRig, cg_view.c). Sway, recoil, bob, lag, tremor and flinch are applied
     AFTER, so they still move the picture exactly as designed - the solve never fights them.
  3. Starting from the hand-tuned table rotation (so the user's cant and framing are kept), a 2x2
     Newton solve finds the extra pitch/yaw about the GRIP (model.origin, the same pivot the table
     uses) that makes R land on F in the camera's own left/up frame - which is roll-aware, so a
     leaning camera needs nothing special.
  4. The screen shift is then COMPUTED, not tuned: shift = slope / tan(current weapon fov), so the
     aligned F lands on the centre at any aspect ratio and any FOV.
cg_adsSightSolve: 0 off (table as before), 1 solve, 2 PROBE ONLY (compute + print, change nothing -
reproduces the shipped picture and reports its error). cg_adsSightDebug 1 prints ^~^~^ ADSSIGHT.
=================================================================================================
*/
#include "cg_adssights.h"
#include "cg_adssights_scope.h" // [scopes1025]
#include "cg_adssights_alias.h" // [bug-10724]

/*
=================================================================================================
HZM coop [discguns 2026-11-16] DATA-DRIVEN sight rows for the bring-your-own-disc gun variants (H:\hzm_work\discguns\PLAN.md
section 3b). A disc gun's sight geometry is measured from the player's OWN disc by the converter on the player's PC, so it can
never be compiled in here: the converter writes it into the player's own pak, and this reads every scripts/hzm_adssights_*.txt
in the search path once (the mod ships hzm_adssights_stub.txt: the stubs' aliases; a converted gun pak adds its sight rows).

  sight <tiki> "<weapon name>" Fx Fy Fz Rx Ry Rz delta Ux Uy Uz relief <iron|scope> "<twin base weapon name>"
  alias <tiki> <base tiki> "<weapon name>" "<base weapon name>"
  fpmodel <tiki> <first-person tiki>

A sight row beats every compiled row for its tiki / name (the converted mesh is not the base mesh). `twin` names the base gun
whose hand-keyed aimed clips fit this mesh (the converter fitted it to that gun's grip): CG_AdsSightSameMesh treats the two
as one mesh. An alias (a stub = the base gun under another name, its look unchanged) sends the lookup to the base row, exactly
like cg_adssights_alias.h. Only tikis under models/weapons/byo/ are ever looked up here, so every other gun is untouched.
=================================================================================================
*/
#define ADSBYO_MAX 192
typedef struct {
    char       tiki[MAX_QPATH];
    char       name[64];
    char       twin[64];     // sight rows: the base gun whose aimed clips fit; aliases: the base weapon name
    char       baseTiki[MAX_QPATH];
    int        kind;         // 0 iron sight row, 1 scope sight row, 2 alias, 3 fpmodel (baseTiki = the first-person tiki)
    qhandle_t  hFp;          // fpmodel: the registered first-person model, -1 = failed (never retried)
    adsSight_t s;
} adsByoRow_t;
static adsByoRow_t s_adsByo[ADSBYO_MAX];
static int         s_adsByoN      = 0;
static qboolean    s_adsByoLoaded = qfalse;

static void CG_AdsByoParse(const char *file, char *text)
{
    char       *p = text;
    const char *tok;

    for (;;) {
        adsByoRow_t r;
        int         i;
        float       v[11];

        tok = COM_ParseExt(&p, qtrue);
        if (!tok || !tok[0]) {
            return;
        }
        memset(&r, 0, sizeof(r));
        if (!Q_stricmp(tok, "alias")) {
            Q_strncpyz(r.tiki, COM_ParseExt(&p, qfalse), sizeof(r.tiki));
            Q_strncpyz(r.baseTiki, COM_ParseExt(&p, qfalse), sizeof(r.baseTiki));
            Q_strncpyz(r.name, COM_ParseExt(&p, qfalse), sizeof(r.name));
            Q_strncpyz(r.twin, COM_ParseExt(&p, qfalse), sizeof(r.twin));
            r.kind = 2;
        } else if (!Q_stricmp(tok, "fpmodel")) {
            // [flgerguns 2026-12-22, user "b is fine"] a converted disc gun draws the mod's stock mesh in its own
            // first-person view (the disc model stays in third person and dropped): the converter writes the row
            Q_strncpyz(r.tiki, COM_ParseExt(&p, qfalse), sizeof(r.tiki));
            Q_strncpyz(r.baseTiki, COM_ParseExt(&p, qfalse), sizeof(r.baseTiki));
            Q_strncpyz(r.name, r.baseTiki, sizeof(r.name));
            r.kind = 3;
            if (Q_stricmpn(r.baseTiki, "models/weapons/byo/", 19)) {
                cgi.Printf("^~^~^ ADSBYO %s: fpmodel '%s' refused (only models/weapons/byo/ tikis)\n", file, r.baseTiki);
                continue;
            }
        } else if (!Q_stricmp(tok, "sight")) {
            Q_strncpyz(r.tiki, COM_ParseExt(&p, qfalse), sizeof(r.tiki));
            Q_strncpyz(r.name, COM_ParseExt(&p, qfalse), sizeof(r.name));
            for (i = 0; i < 11; i++) {
                tok  = COM_ParseExt(&p, qfalse);
                v[i] = (float)atof(tok);
            }
            tok    = COM_ParseExt(&p, qfalse);
            r.kind = !Q_stricmp(tok, "scope") ? 1 : 0;
            Q_strncpyz(r.twin, COM_ParseExt(&p, qfalse), sizeof(r.twin));
            VectorCopy(v + 0, r.s.F);
            VectorCopy(v + 3, r.s.R);
            r.s.delta = v[6];
            VectorCopy(v + 7, r.s.U);
            r.s.relief = v[10];
        } else {
            cgi.Printf("^~^~^ ADSBYO %s: unknown keyword '%s' - rest of the file skipped\n", file, tok);
            return;
        }
        if (Q_stricmpn(r.tiki, "models/weapons/byo/", 19) || !r.name[0]) {
            cgi.Printf("^~^~^ ADSBYO %s: row for '%s' refused (only models/weapons/byo/ tikis)\n", file, r.tiki);
            continue;
        }
        if (s_adsByoN >= ADSBYO_MAX) {
            cgi.Printf("^~^~^ ADSBYO %s: table full (%d)\n", file, ADSBYO_MAX);
            return;
        }
        r.s.tiki          = s_adsByo[s_adsByoN].tiki;   // point the adsSight_t strings at this slot's own storage
        r.s.name          = s_adsByo[s_adsByoN].name;
        s_adsByo[s_adsByoN++] = r;
    }
}

static void CG_AdsByoLoad(void)
{
    char **list;
    int    n = 0, i, files = 0;

    if (s_adsByoLoaded) {
        return;
    }
    s_adsByoLoaded = qtrue;
    list           = cgi.FS_ListFilteredFiles("scripts", "txt", NULL, qfalse, &n, qtrue);
    for (i = 0; list && i < n; i++) {
        char  path[MAX_QPATH];
        void *buf = NULL;
        long  len;

        if (Q_stricmpn(list[i], "hzm_adssights_", 14)) {
            continue;
        }
        Com_sprintf(path, sizeof(path), "scripts/%s", list[i]);
        len = cgi.FS_ReadFile(path, &buf, qtrue);
        if (len > 0 && buf) {
            char *text = (char *)cgi.Malloc(len + 1);
            memcpy(text, buf, len);
            text[len] = 0;
            CG_AdsByoParse(path, text);
            cgi.Free(text);
            files++;
        }
        if (buf) {
            cgi.FS_FreeFile(buf);
        }
    }
    if (list) {
        cgi.FS_FreeFileList(list);
    }
    if (files) {
        cgi.Printf("^~^~^ ADSBYO loaded %d rows from %d file(s)\n", s_adsByoN, files);
    }
}

static const adsByoRow_t *CG_AdsByoRow(const char *tiki, const char *name, int kind)
{
    int i;

    CG_AdsByoLoad();
    for (i = 0; i < s_adsByoN; i++) {
        if (s_adsByo[i].kind != kind) {
            continue;
        }
        if ((tiki && !Q_stricmp(tiki, s_adsByo[i].tiki)) || (name && !Q_stricmp(name, s_adsByo[i].name))) {
            return &s_adsByo[i];
        }
    }
    return NULL;
}

// a byo sight row for this tiki or weapon name: the scope row while a PiP scope is held, else the iron row, else the other
const void *CG_AdsByoSight(const char *tiki, const char *name, qboolean scopeHeld)
{
    const adsByoRow_t *r;

    if (tiki && Q_stricmpn(tiki, "models/weapons/byo/", 19)) {
        return NULL;
    }
    r = CG_AdsByoRow(tiki, name, scopeHeld ? 1 : 0);
    if (!r) {
        r = CG_AdsByoRow(tiki, name, scopeHeld ? 0 : 1);
    }
    return r ? &r->s : NULL;
}

// [discguns 2026-11-17, bug-11369] is s the adsSight_t of a converted SCOPE row (kind 1)? cg_view.c tested scope rows by pointer
// range against the compiled s_adsSightsScope table only, so a disc scoped rifle got the iron-sight eye move (clamped to +-4 u:
// the Mosin PU eye stopped at 4.8 u instead of its 2.35 u relief, a half-size picture), no coop_scopeScale and no ocular tracking
qboolean CG_AdsByoIsScope(const void *s)
{
    const char *p = (const char *)s, *b = (const char *)s_adsByo;
    int         i;

    if (!s || p < b || p >= b + sizeof(s_adsByo)) {
        return qfalse;
    }
    i = (int)((p - b) / sizeof(s_adsByo[0]));
    return (i < s_adsByoN && (const void *)&s_adsByo[i].s == s && s_adsByo[i].kind == 1) ? qtrue : qfalse;
}

// [flgerguns 2026-12-22] the first-person stand-in of a converted gun (fpmodel row): swaps model->hModel / model->tiki
// when the drawn tiki has one. Called only on the local player's first-person weapon attach (tag_weapon_right/left), so
// third person, other players and the dropped gun keep the entity's own (disc) model. The stand-in includes the same
// body as the gun (same anim list, client commands, tiki-local sound aliases), so frameInfo indices stay valid.
qboolean CG_AdsByoFpModel(refEntity_t *model)
{
    const char  *name;
    adsByoRow_t *r = NULL;
    int          i;

    if (!model || !model->tiki) {
        return qfalse;
    }
    name = cgi.TIKI_Name(model->tiki);
    if (!name || Q_stricmpn(name, "models/weapons/byo/", 19)) {
        return qfalse;
    }
    CG_AdsByoLoad();
    for (i = 0; i < s_adsByoN; i++) {
        if (s_adsByo[i].kind == 3 && !Q_stricmp(name, s_adsByo[i].tiki)) {
            r = &s_adsByo[i];
            break;
        }
    }
    if (!r || r->hFp < 0) {
        return qfalse;
    }
    if (r->hFp) {
        // a cached handle is only trusted while it still names the stand-in (a renderer restart / map change can hand
        // the slot to another model): a string compare, then re-register
        dtiki_t    *t  = cgi.R_Model_GetHandle(r->hFp);
        const char *tn = t ? cgi.TIKI_Name(t) : NULL;
        if (!tn || Q_stricmp(tn, r->baseTiki)) {
            r->hFp = 0;
        }
    }
    if (!r->hFp) {
        r->hFp = cgi.R_RegisterModel(r->baseTiki);
        if (!r->hFp || !cgi.R_Model_GetHandle(r->hFp)) {
            cgi.Printf("^~^~^ ADSBYO fpmodel %s -> %s failed to load: the gun keeps its own model\n", r->tiki, r->baseTiki);
            r->hFp = -1;
            return qfalse;
        }
        cgi.Printf("^~^~^ ADSBYO fpmodel %s -> %s\n", r->tiki, r->baseTiki);
    }
    model->hModel = r->hFp;
    model->tiki   = cgi.R_Model_GetHandle(r->hFp);
    return qtrue;
}

// a stub's alias: its base tiki (tiki given) or base weapon name (name given), else NULL
const char *CG_AdsByoAlias(const char *tiki, const char *name)
{
    const adsByoRow_t *r;

    if (tiki && Q_stricmpn(tiki, "models/weapons/byo/", 19)) {
        return NULL;
    }
    r = CG_AdsByoRow(tiki, name, 2);
    if (!r) {
        return NULL;
    }
    return tiki ? r->baseTiki : r->twin;
}

// weapon a carries a converted mesh fitted to weapon b's hands (sight row twin == b)
qboolean CG_AdsByoTwin(const char *a, const char *b)
{
    const adsByoRow_t *r;

    if (!a || !b) {
        return qfalse;
    }
    r = CG_AdsByoRow(NULL, a, 0);
    if (!r) {
        r = CG_AdsByoRow(NULL, a, 1);
    }
    return (r && r->twin[0] && !Q_stricmp(r->twin, b)) ? qtrue : qfalse;
}

// [discguns, coordinator 2026-11-16 decision 3] the base gun NAME of a byo weapon name: its alias row's base name, else its
// sight row's twin, else NULL. The way a variant whose own name is not "<base> (...)" (Sten Mk II(S) (European Assault) ->
// Sten Mark II) reaches every name-keyed table through CoopStripSkinSuffix. fgame CoopWeaponBaseName reads the same rows.
const char *CG_AdsByoBaseName(const char *name)
{
    const adsByoRow_t *r;

    if (!name || !name[0]) {
        return NULL;
    }
    r = CG_AdsByoRow(NULL, name, 2);
    if (!r) {
        r = CG_AdsByoRow(NULL, name, 0);
    }
    if (!r) {
        r = CG_AdsByoRow(NULL, name, 1);
    }
    if (!r || !r->twin[0] || !Q_stricmp(r->twin, name)) {
        return NULL;
    }
    return r->twin;
}

// HZM coop [bug-10724] a finish SKIN with no row of its own aims as its base gun (cg_adssights_alias.h, docs/tools/gen_sight_alias.py:
// an alias exists only when the variant tik is proven to be the base gun with other shaders). One hop, exact strings - never a
// suffix strip, which would hand a model variant (another mesh) the wrong sights. An exact iron row always wins.
static const char *CG_AdsSightAliasTiki(const char *tikiName)
{
    int i;
    const char *byoBase = CG_AdsByoAlias(tikiName, NULL);   // [discguns] a stub aims as its base gun

    if (byoBase) {
        return byoBase;
    }

    for (i = 0; i < (int)(sizeof(s_adsSights) / sizeof(s_adsSights[0])); i++) {
        if (!Q_stricmp(tikiName, s_adsSights[i].tiki)) {
            return tikiName;
        }
    }
    for (i = 0; i < (int)(sizeof(s_adsSightAlias) / sizeof(s_adsSightAlias[0])); i++) {
        if (!Q_stricmp(tikiName, s_adsSightAlias[i].tiki)) {
            return s_adsSightAlias[i].baseTiki;
        }
    }
    return tikiName;
}


// HZM coop [sight retune 2026-10-26] TEST: coop_adsSightDz shifts both sight points of the gun held (weapon model space z, + = down); coop_adsSightRelief > 0 overrides
// the eye relief. Both 0 / -1 = the table as generated. Used to find the sight height / relief of a gun whose hands must grip near the eye (MP18).
static const adsSight_t *CoopAdsSightTweak(const adsSight_t *in)
{
    static adsSight_t s_tw[2];
    static int        s_n = 0;
    static cvar_t    *pDz = NULL, *pRl = NULL;
    adsSight_t       *o;

    if (!in) { return NULL; }
    if (!pDz) { pDz = cgi.Cvar_Get("coop_adsSightDz", "0", 0); pRl = cgi.Cvar_Get("coop_adsSightRelief", "-1", 0); }
    if (pDz->value == 0.0f && pRl->value < 0.0f) { return in; }
    o = &s_tw[(s_n++) & 1];
    *o = *in;
    o->F[2] += pDz->value;
    o->R[2] += pDz->value;
    if (pRl->value >= 0.0f) { o->relief = pRl->value; }
    return o;
}

static const adsSight_t *CG_FindAdsSight(const char *tikiName)
{
    int i;

    if (!tikiName || !*tikiName) {
        return NULL;
    }
    {   // [discguns] a converted disc gun: its own measured sight row (only models/weapons/byo/ tikis)
        const adsSight_t *byo = (const adsSight_t *)CG_AdsByoSight(tikiName, NULL, CG_HzmScopeHeld());
        if (byo) {
            return CoopAdsSightTweak(byo);
        }
    }
    tikiName = CG_AdsSightAliasTiki(tikiName); // [bug-10724]
    if (CG_HzmScopeHeld()) {   // [scopes1025] a held scoped rifle (SVT 40, Silenced M1 Garand also have iron rows): the SCOPE row is the sight in use
        for (i = 0; i < (int)(sizeof(s_adsSightsScope) / sizeof(s_adsSightsScope[0])); i++) {
            if (!Q_stricmp(tikiName, s_adsSightsScope[i].tiki)) {
                return &s_adsSightsScope[i];
            }
        }
    }
    for (i = 0; i < (int)(sizeof(s_adsSights) / sizeof(s_adsSights[0])); i++) {
        if (!Q_stricmp(tikiName, s_adsSights[i].tiki)) {
            return CoopAdsSightTweak(&s_adsSights[i]);
        }
    }
    for (i = 0; i < (int)(sizeof(s_adsSightsScope) / sizeof(s_adsSightsScope[0])); i++) { // [scopes1025]
        if (!Q_stricmp(tikiName, s_adsSightsScope[i].tiki)) {
            return &s_adsSightsScope[i];
        }
    }
    return NULL;
}

static void AdsSightWorld(const float *p, float scale, const vec3_t org, vec3_t axis[3], vec3_t out)
{
    int i;

    VectorCopy(org, out);
    for (i = 0; i < 3; i++) {
        VectorMA(out, p[i] * scale, axis[i], out);
    }
}

// rotate v (a direction) by pitch a about cam[1] (left) then yaw b about cam[2] (up), degrees
static void AdsSightRotDir(const vec3_t in, vec3_t cam[3], float a, float b, vec3_t out)
{
    vec3_t t;

    if (a != 0.0f) {
        RotatePointAroundVector(t, cam[1], in, a);
    } else {
        VectorCopy(in, t);
    }
    if (b != 0.0f) {
        RotatePointAroundVector(out, cam[2], t, b);
    } else {
        VectorCopy(t, out);
    }
}

static void AdsSightRotPoint(const vec3_t P, const vec3_t G, vec3_t cam[3], float a, float b, vec3_t out)
{
    vec3_t d, r;

    VectorSubtract(P, G, d);
    AdsSightRotDir(d, cam, a, b, r);
    VectorAdd(G, r, out);
}

// tangent-plane coordinates of a point: (left/forward, up/forward)
static void AdsSightProj(const vec3_t P, const vec3_t E, vec3_t cam[3], float *pl, float *pu)
{
    vec3_t d;
    float  f;

    VectorSubtract(P, E, d);
    f = DotProduct(d, cam[0]);
    if (f < 0.05f) {
        f = 0.05f;
    }
    *pl = DotProduct(d, cam[1]) / f;
    *pu = DotProduct(d, cam[2]) / f;
}

static void AdsSightResid(
    const vec3_t Fw, const vec3_t Rw, const vec3_t G, const vec3_t E, vec3_t cam[3], float a, float b, float delta,
    float *r0, float *r1
)
{
    vec3_t F2, R2;
    float  fl, fu, rl, ru;

    AdsSightRotPoint(Fw, G, cam, a, b, F2);
    AdsSightRotPoint(Rw, G, cam, a, b, R2);
    AdsSightProj(F2, E, cam, &fl, &fu);
    AdsSightProj(R2, E, cam, &rl, &ru);
    *r0 = rl - fl;
    *r1 = (ru - fu) + delta;
}

static float s_vmhSolveA = 0.0f, s_vmhSolveB = 0.0f; // HZM coop [weaponview 2026-10-04] cg_vmHandDebug probe
static int   s_vmhSolveT = 0;

static void CG_AdsSightSolve(refEntity_t *model, refEntity_t *parent, float fPose, const char *wpn)
{
    static cvar_t *pSolve = NULL, *pDbg = NULL, *pSx = NULL, *pSy = NULL;
    static int     s_iLastPrint = 0;
    const adsSight_t *s;
    const char       *tikiName;
    vec3_t            cam[3], E, cOrg, cAxis[3], G, Fw, Rw, Fs;
    vec3_t            rigAxis[3], lo;
    float             lax[3][3];
    float             a = 0.0f, b = 0.0f, r0, r1, r00, r10, scale;
    float             tanWx, tanWy, kl, ku, shx = 0.0f, shy = 0.0f;
    int               it, i, k, iMode;
    qboolean          bClean;

    if (!pSolve) {
        pSolve = cgi.Cvar_Get("cg_adsSightSolve", "1", CVAR_ARCHIVE);
        pDbg   = cgi.Cvar_Get("cg_adsSightDebug", "0", 0);
        pSx    = cgi.Cvar_Get("cg_adsSightSignX", "-1", 0); // +1 if a positive r_weaponshiftx moves the gun RIGHT. gl2: x_clip = m0*right + m8*z_eye, z_eye = -fwd -> +shift moves LEFT
        pSy    = cgi.Cvar_Get("cg_adsSightSignY", "1", 0);  // +1 if a positive r_weaponshifty moves the gun DOWN (matches the renderer comment)
    }
    if (!pSolve->integer || !model->tiki || fPose <= 0.001f) {
        return;
    }
    // HZM coop [weaponview 2026-10-04] F1: on a gun the RIG solve owns, this gun-only Newton turn about the grip and its NDC
    // shift are the hands' enemy: the rig already put the sights on the axis in the aim pose (<= 1 px, sweepB-CO measured
    // with this solve as a probe), so here it only ever acts where the rig is deliberately NOT aligned - the ADS in/out
    // ease, a bolt cycle or a reload held aimed, the tag_weapon_left bolt/reload hand-off - and there it turned the gun
    // up to ~45 deg out of the hands and slid the picture. Probe only (mode 2 behaviour) for those guns.
    iMode = pSolve->integer;
    if (iMode == 1 && CG_VmHandFix() > 0.5f && CG_AdsRigSolveOwns()) {
        iMode = 2;
    }
    tikiName = cgi.TIKI_Name(model->tiki);
    s        = CG_FindAdsSight(tikiName);
    if (!s) {
        static int s_iMissPrint = 0;
        if (pDbg->integer && cg.time - s_iMissPrint >= 1000) {
            s_iMissPrint = cg.time;
            cgi.Printf("^~^~^ ADSSIGHT norow wpn='%s' tiki='%s'\n", wpn ? wpn : "", tikiName ? tikiName : "");
        }
        return;
    }

    AnglesToAxis(cg.refdefViewAngles, cam);
    VectorCopy(cg.refdef.vieworg, E);
    scale = (model->scale > 0.0f) ? model->scale : 1.0f;

    // the gun in its CLEAN pose: re-express the attached gun in its rig's frame, then place that on
    // the clean rig. Falls back to the drawn pose when no clean rig was captured this frame.
    bClean = CG_AdsCleanRig(cOrg, rigAxis);
    if (bClean && parent) {
        vec3_t d;
        VectorSubtract(model->origin, parent->origin, d);
        for (i = 0; i < 3; i++) {
            lo[i] = DotProduct(d, parent->axis[i]);
        }
        for (k = 0; k < 3; k++) {
            for (i = 0; i < 3; i++) {
                lax[k][i] = DotProduct(model->axis[k], parent->axis[i]);
            }
        }
        VectorCopy(cOrg, G);
        for (i = 0; i < 3; i++) {
            VectorMA(G, lo[i], rigAxis[i], G);
        }
        for (k = 0; k < 3; k++) {
            VectorClear(cAxis[k]);
            for (i = 0; i < 3; i++) {
                VectorMA(cAxis[k], lax[k][i], rigAxis[i], cAxis[k]);
            }
        }
    } else {
        VectorCopy(model->origin, G);
        AxisCopy(model->axis, cAxis);
    }
    AdsSightWorld(s->F, scale, G, cAxis, Fw);
    AdsSightWorld(s->R, scale, G, cAxis, Rw);

    // Newton on (pitch, yaw) about the grip, from the current (hand-tuned) orientation
    AdsSightResid(Fw, Rw, G, E, cam, 0, 0, s->delta, &r00, &r10);
    r0 = r00;
    r1 = r10;
    for (it = 0; it < 8 && (fabs(r0) > 1e-7f || fabs(r1) > 1e-7f); it++) {
        const float h = 0.05f;
        float       j00, j01, j10, j11, e0, e1, det, da, db;
        AdsSightResid(Fw, Rw, G, E, cam, a + h, b, s->delta, &e0, &e1);
        j00 = (e0 - r0) / h;
        j10 = (e1 - r1) / h;
        AdsSightResid(Fw, Rw, G, E, cam, a, b + h, s->delta, &e0, &e1);
        j01 = (e0 - r0) / h;
        j11 = (e1 - r1) / h;
        det = j00 * j11 - j01 * j10;
        if (fabs(det) < 1e-12f) {
            break;
        }
        da = (-r0 * j11 + r1 * j01) / det;
        db = (-r1 * j00 + r0 * j10) / det;
        if (da > 10.0f) { da = 10.0f; } else if (da < -10.0f) { da = -10.0f; }
        if (db > 10.0f) { db = 10.0f; } else if (db < -10.0f) { db = -10.0f; }
        a += da;
        b += db;
        AdsSightResid(Fw, Rw, G, E, cam, a, b, s->delta, &r0, &r1);
    }
    if (a > 45.0f || a < -45.0f || b > 45.0f || b < -45.0f) {
        return; // a pathological pose (the gun is not in front of the eye): leave the table alone
    }

    // the screen shift that puts the aligned aim point on the centre, from the CURRENT weapon fov
    AdsSightRotPoint(Fw, G, cam, a, b, Fs);
    AdsSightProj(Fs, E, cam, &kl, &ku);
    tanWx = (float)tan(DEG2RAD(cg_fAdsWeaponFov * 0.5f));
    tanWy = tanWx * (float)cg.refdef.height / (float)(cg.refdef.width > 0 ? cg.refdef.width : 1);
    if (tanWx > 0.01f && tanWy > 0.01f) {
        shx = pSx->value * kl / tanWx;
        shy = pSy->value * ku / tanWy;
    }

    s_vmhSolveA = (iMode == 1) ? a * fPose : 0.0f; // HZM coop [weaponview 2026-10-04] probe: the gun-only correction applied
    s_vmhSolveB = (iMode == 1) ? b * fPose : 0.0f;
    s_vmhSolveT = cg.time;
    if (iMode == 1) {
        vec3_t v;
        for (k = 0; k < 3; k++) {
            AdsSightRotDir(model->axis[k], cam, a * fPose, b * fPose, v);
            VectorCopy(v, model->axis[k]);
        }
        cgi.Cvar_Set("r_weaponshiftx", va("%g", shx * fPose));
        cgi.Cvar_Set("r_weaponshifty", va("%g", shy * fPose));
    }

    if (pDbg->integer && cg.time - s_iLastPrint >= 200) {
        // predicted screen position (pixels from centre, +right +down) of F and R in the picture that is
        // actually drawn this frame: mode 1 = after the solve, mode 2 = the shipped picture untouched
        float  fl, fu, rl, ru, curSx, curSy, fpx, fpy, rpx, rpy, hw, hh;
        vec3_t F2, R2;
        s_iLastPrint = cg.time;
        if (iMode == 1) {
            AdsSightRotPoint(Fw, G, cam, a * fPose, b * fPose, F2);
            AdsSightRotPoint(Rw, G, cam, a * fPose, b * fPose, R2);
            curSx = shx * fPose;
            curSy = shy * fPose;
        } else {
            // the picture actually drawn: the gun where CG_AttachEntity (and any table rotation) left it
            AdsSightWorld(s->F, scale, model->origin, model->axis, F2);
            AdsSightWorld(s->R, scale, model->origin, model->axis, R2);
            curSx = cgi.Cvar_Get("r_weaponshiftx", "0", 0)->value;
            curSy = cgi.Cvar_Get("r_weaponshifty", "0", 0)->value;
        }
        AdsSightProj(F2, E, cam, &fl, &fu);
        AdsSightProj(R2, E, cam, &rl, &ru);
        hw  = cg.refdef.width * 0.5f;
        hh  = cg.refdef.height * 0.5f;
        fpx = (-fl / tanWx + pSx->value * curSx) * hw;
        fpy = (-fu / tanWy + pSy->value * curSy) * hh;
        rpx = (-rl / tanWx + pSx->value * curSx) * hw;
        rpy = (-ru / tanWy + pSy->value * curSy) * hh;
        cgi.Printf(
            "^~^~^ ADSSIGHT mode=%d wpn='%s' tiki='%s' clean=%d pose=%.3f pmf=0x%x lean=%.1f pitch=%.2f "
            "res0=(%.3f %.3f)mrad res=(%.4f %.4f)mrad d=(%.3f %.3f)deg shift=(%.4f %.4f) wfov=%.2f "
            "F=(%.2f %.2f)px R=(%.2f %.2f)px res=%dx%d\n",
            pSolve->integer, wpn ? wpn : "", tikiName, (int)bClean, fPose, cg.predicted_player_state.pm_flags,
            cg.predicted_player_state.fLeanAngle, cg.refdefViewAngles[PITCH], r00 * 1000.0f, r10 * 1000.0f,
            r0 * 1000.0f, r1 * 1000.0f, a, b, shx, shy, cg_fAdsWeaponFov, fpx, fpy, rpx, rpy, cg.refdef.width,
            cg.refdef.height
        );
    }
}

// HZM coop [ironsights 2026-09-28] PER-FRAME TRACE of the DRAWN gun (cg_adsSightDebug 2), in every state - hip, the
// transitions, fire, reload - and in both modes, so smoothness can be measured frame by frame: screen position (px
// from the centre, +right +down) of the aim feature F, the rear feature R and the grip G, as the renderer draws them
// (weapon fov + the NDC shift in force this frame). Called after every gun-level rotation (droop, lag, inspect).
static void CG_AdsSightTrace(refEntity_t *model)
{
    static cvar_t    *pDbg = NULL, *pSx = NULL, *pSy = NULL, *pShx = NULL, *pShy = NULL;
    const adsSight_t *s;
    vec3_t            cam[3], E, P[3], d;
    float             scale, tanWx, tanWy, hw, hh, px[3], py[3], shx, shy, f;
    int               i, k;

    if (!pDbg) {
        pDbg = cgi.Cvar_Get("cg_adsSightDebug", "0", 0);
        pSx  = cgi.Cvar_Get("cg_adsSightSignX", "-1", 0);
        pSy  = cgi.Cvar_Get("cg_adsSightSignY", "1", 0);
        pShx = cgi.Cvar_Get("r_weaponshiftx", "0", 0);
        pShy = cgi.Cvar_Get("r_weaponshifty", "0", 0);
    }
    if (pDbg->integer < 1 || !model->tiki) {
        return;
    }
    if (pDbg->integer == 1) {           // static sweeps: one line per 200 ms is enough
        static int s_iLastT = 0;
        if (cg.time - s_iLastT < 200 && cg.time >= s_iLastT) {
            return;
        }
        s_iLastT = cg.time;
    }
    s = CG_FindAdsSight(cgi.TIKI_Name(model->tiki));
    if (!s) {
        return;
    }
    AnglesToAxis(cg.refdefViewAngles, cam);
    VectorCopy(cg.refdef.vieworg, E);
    scale = (model->scale > 0.0f) ? model->scale : 1.0f;
    AdsSightWorld(s->F, scale, model->origin, model->axis, P[0]);
    AdsSightWorld(s->R, scale, model->origin, model->axis, P[1]);
    VectorCopy(model->origin, P[2]);
    tanWx = (float)tan(DEG2RAD(cg_fAdsWeaponFov * 0.5f));
    tanWy = tanWx * (float)cg.refdef.height / (float)(cg.refdef.width > 0 ? cg.refdef.width : 1);
    hw    = cg.refdef.width * 0.5f;
    hh    = cg.refdef.height * 0.5f;
    shx   = pShx->value;
    shy   = pShy->value;
    for (i = 0; i < 3; i++) {
        VectorSubtract(P[i], E, d);
        f = DotProduct(d, cam[0]);
        if (f < 0.05f) {
            f = 0.05f;
        }
        px[i] = (-DotProduct(d, cam[1]) / f / tanWx + pSx->value * shx) * hw;
        py[i] = (-DotProduct(d, cam[2]) / f / tanWy + pSy->value * shy) * hh;
    }
    // ANGLES of the drawn gun vs the view (degrees): sight line R->F, bore (model +X), cant (gun up vs screen up),
    // and eye relief (eye -> rear sight along the view, units) [user 2026-09-28: no visible yaw or cant]
    {
        vec3_t sl, bo, up, pr;
        float  sy, sp, by, bp, ct, rel;
        VectorSubtract(P[0], P[1], sl);
        VectorNormalize(sl);
        VectorCopy(model->axis[0], bo);
        VectorNormalize(bo);
        VectorClear(up);
        for (k = 0; k < 3; k++) {
            VectorMA(up, s->U[k], model->axis[k], up);
        }
        VectorMA(up, -DotProduct(up, cam[0]), cam[0], pr);
        sy  = RAD2DEG(atan2(DotProduct(sl, cam[1]), DotProduct(sl, cam[0])));
        sp  = RAD2DEG(atan2(DotProduct(sl, cam[2]), DotProduct(sl, cam[0])));
        by  = RAD2DEG(atan2(DotProduct(bo, cam[1]), DotProduct(bo, cam[0])));
        bp  = RAD2DEG(atan2(DotProduct(bo, cam[2]), DotProduct(bo, cam[0])));
        ct  = RAD2DEG(atan2(DotProduct(pr, cam[1]), DotProduct(pr, cam[2])));
        VectorSubtract(P[1], E, d);
        rel = DotProduct(d, cam[0]);
        cgi.Printf("^~^~^ ADSFRAME t=%d ft=%d pose=%.4f w=%.4f gate=%.4f anim=%d pmf=0x%x lean=%.2f "
                   "F=(%.3f %.3f) R=(%.3f %.3f) G=(%.3f %.3f) wfov=%.3f sh=(%.4f %.4f) "
                   "sight=(%.3f %.3f) bore=(%.3f %.3f) cant=%.3f relief=%.3f clip=%d ammo=%d\n",
                   cg.time, cg.frametime, CG_AdsPoseFactor(), CG_AdsRigWeight(), CG_AdsAnimGate(),
                   cg.snap ? cg.snap->ps.iViewModelAnim : -1, cg.predicted_player_state.pm_flags,
                   cg.predicted_player_state.fLeanAngle, px[0], py[0], px[1], py[1], px[2], py[2], cg_fAdsWeaponFov,
                   shx, shy, sy, sp, by, bp, ct, rel,
                   // HZM coop [harness] rounds in the gun / in reserve as this client knows them (break-off runs count rounds)
                   cg.snap ? cg.snap->ps.stats[STAT_CLIPAMMO] : -1, cg.snap ? cg.snap->ps.stats[STAT_AMMO] : -1);
    }
}

/*
HZM coop [weaponview 2026-10-04] HANDS-ON-GUN PROBE (cg_vmHandDebug 1: one ^~^~^ VMH line per first-person frame).
"it's still glitchy when you pull bolts back, reload, and go in and out of ads in various stances". Per frame, for the
local first-person weapon on either hand tag: the view anim and crossblend state, the ADS/rig weights, the gun-only
correction the sight solve applied (a, b deg about the grip) and the NDC shift, the GUN in the camera frame, and both
HANDS (Bip01 L/R Hand) in the frame of the gun AS ATTACHED (before any gun-only rotation: gA) and AS DRAWN (gD). A
hand that leaves the gun shows as gD drifting from gA (a gun-only layer) or as gA itself jumping (a crossblend / a tag
switch). Analysis: docs/proposals/weaponview_2026-10-04/tools/vmh_analyze.py.
*/
/*
HZM coop [weaponview 2026-10-04] F5 HAND-OFF CROSSFADE. Retail bolt and rifle-reload clips carry `weaponcommand mainhand
attachtohand offhand` (and back): the SERVER moves the gun from tag_weapon_right to tag_weapon_left and back. The two tags
coincide only inside the clip's own hand-off frames (kar98_rechamber frame 0-5: 0.0-0.05 u); the switch lands while the
view model is still CROSSBLENDING out of the aim/idle pose, whose tag_weapon_left sits ~14 u up the fore-end - so the gun
jumped 13-16 u forward out of both hands at every bolt pull and rifle reload (measured, run wv1vis: kar98 14.8 u, Mosin
15.6, Lee-Enfield 12.2, Springfield 13.2), and the Garand's quick R->L->R double hand-off jumped twice. Now the gun is
faded from where the OLD tag holds it to where the new one does, keyed to the incoming clip's own crossblend weight (so
the gun belongs to whichever authored pose dominates the screen), or over 120 ms if no crossblend is running; a switch
back mid-fade reverses the fade from where it is. Origin lerp, axes nlerp + re-orthonormalised.
*/
#define VMTAG_SLOTS 4
static void CG_VmTagHandoff(refEntity_t *model, const refEntity_t *pre, refEntity_t *parent, dtiki_t *tiki, int iTagNum,
                            entityState_t *s1)
{
    static int   s_ent[VMTAG_SLOTS] = {-1, -1, -1, -1}, s_tag[VMTAG_SLOTS], s_from[VMTAG_SLOTS], s_sw[VMTAG_SLOTS],
                 s_seen[VMTAG_SLOTS], s_key[VMTAG_SLOTS];
    static float s_f[VMTAG_SLOTS], s_f0[VMTAG_SLOTS], s_w0[VMTAG_SLOTS];
    refEntity_t  tmp;
    vec3_t       a0, a2;
    float        f, w;
    int          k, slot = -1, oldest = 0;

    for (k = 0; k < VMTAG_SLOTS; k++) {
        if (s_ent[k] == s1->number) {
            slot = k;
            break;
        }
        if (s_seen[k] < s_seen[oldest]) {
            oldest = k;
        }
    }
    if (slot < 0) {
        slot         = oldest;
        s_ent[slot]  = s1->number;
        s_tag[slot]  = iTagNum;
        s_from[slot] = -1;
        s_seen[slot] = cg.time;
        return;
    }
    w = CG_VMCurWeight();
    if (cg.time < s_seen[slot] || cg.time - s_seen[slot] > 250) {
        s_from[slot] = -1; // not drawn for a while: no history
    } else if (iTagNum != s_tag[slot] && cg.time - g_iCoopVmTagSnap >= 0 && cg.time - g_iCoopVmTagSnap < 60) {
        s_from[slot] = -1; // HZM coop [adsbolt] ADS released mid-bolt: both tags hold the gun, no fade needed
    } else if (iTagNum != s_tag[slot] && CG_VMAdsBoltSolo()) {
        // HZM coop [ads rifles 2026-10-12] a hand-over inside an aimed bolt clip that is alone on screen (the gun
        // going to the off hand once the clip has blended in, CG_VMAdsTagRight): both tags hold the gun, no fade - a
        // fade would keep 120 ms of the travelling hand's between-frame jitter in the gun.
        s_from[slot] = -1;
    } else if (iTagNum != s_tag[slot] && CG_AdsPoseFactor() > 0.5f
               && iTagNum == cgi.Tag_NumForName(tiki, "tag_weapon_right")) {
        // HZM coop [ads rifles 2026-10-12] back on the MAIN hand while AIMING: no fade. The hand-over at the end of a
        // reload (`last weaponcommand mainhand attachtohand mainhand`) arrives while the view crossblends into the aim
        // pose, whose tag_weapon_left sits ~16 u up the fore-end - fading from that tag swung the rifle out to the
        // right and back for ~0.2 s after every aimed Kar98 reload (run ra2, capture frames 218-236). The right tag
        // holds the gun in both poses of that blend (the clip's last frames and the aim pose), so the snap is exact.
        s_from[slot] = -1;
    } else if (iTagNum != s_tag[slot]) {
        // a switch back while still fading reverses the fade from where the gun is now
        s_f0[slot]   = (s_from[slot] == iTagNum) ? 1.0f - s_f[slot] : 0.0f;
        s_from[slot] = s_tag[slot];
        s_sw[slot]   = cg.time;
        s_key[slot]  = (w < 0.98f) ? 1 : 0;
        s_w0[slot]   = w;
        s_f[slot]    = s_f0[slot];
    }
    s_tag[slot]  = iTagNum;
    s_seen[slot] = cg.time;
    if (s_from[slot] < 0 || CG_VmHandFix() < 0.5f) {
        return;
    }
    if (s_key[slot]) {
        f = (w - s_w0[slot]) / (1.0f - s_w0[slot] + 0.0001f); // the incoming clip's share, renormalised from the switch
    } else {
        f = (cg.time - s_sw[slot]) / 120.0f;
        f = (f >= 1.0f) ? 1.0f : (f <= 0.0f ? 0.0f : f * f * (3.0f - 2.0f * f));
    }
    f = s_f0[slot] + (1.0f - s_f0[slot]) * f;
    if (f < s_f[slot]) {
        f = s_f[slot]; // never back up (a new clip restarting the crossblend mid-fade)
    }
    if (f >= 0.999f || cg.time - s_sw[slot] > 500) {
        s_from[slot] = -1;
        s_f[slot]    = 1.0f;
        return;
    }
    s_f[slot] = f;
    tmp       = *pre;
    CG_AttachEntity(&tmp, parent, tiki, s_from[slot] & TAG_MASK, s1->attach_use_angles, s1->attach_offset);
    for (k = 0; k < 3; k++) {
        model->origin[k] = tmp.origin[k] + (model->origin[k] - tmp.origin[k]) * f;
        a0[k]            = tmp.axis[0][k] + (model->axis[0][k] - tmp.axis[0][k]) * f;
        a2[k]            = tmp.axis[2][k] + (model->axis[2][k] - tmp.axis[2][k]) * f;
    }
    VectorCopy(model->origin, model->oldorigin);
    VectorNormalize(a0);
    VectorMA(a2, -DotProduct(a2, a0), a0, a2);
    VectorNormalize(a2);
    VectorCopy(a0, model->axis[0]);
    VectorCopy(a2, model->axis[2]);
    CrossProduct(a2, a0, model->axis[1]);
}

static void CG_VmHandTrace(refEntity_t *model, refEntity_t *parent, const char *szTag, vec3_t attAxis[3], const vec3_t attOrg)
{
    static cvar_t *pDbg = NULL;
    static int     s_iL = -2, s_iR = -2;
    static void   *s_pTiki = NULL;
    vec3_t         cam[3], E, d, H[2], hA[2], hD[2], gc, fw;
    orientation_t  or;
    int            i, k, tags[2];
    float          wsum = 0.0f;

    if (!pDbg) {
        pDbg = cgi.Cvar_Get("cg_vmHandDebug", "0", 0);
    }
    if (!pDbg->integer || !parent || !parent->tiki || !model->tiki) {
        return;
    }
    if (s_pTiki != (void *)parent->tiki) {
        s_iL    = cgi.Tag_NumForName(parent->tiki, "Bip01 L Hand");
        s_iR    = cgi.Tag_NumForName(parent->tiki, "Bip01 R Hand");
        s_pTiki = (void *)parent->tiki;
    }
    tags[0] = s_iL;
    tags[1] = s_iR;
    for (k = 0; k < 2; k++) {
        VectorCopy(parent->origin, H[k]);
        if (tags[k] >= 0) {
            or = cgi.TIKI_Orientation(parent, tags[k]);
            for (i = 0; i < 3; i++) {
                VectorMA(H[k], or.origin[i], parent->axis[i], H[k]);
            }
        }
        VectorSubtract(H[k], attOrg, d);
        for (i = 0; i < 3; i++) {
            hA[k][i] = DotProduct(d, attAxis[i]);
        }
        VectorSubtract(H[k], model->origin, d);
        for (i = 0; i < 3; i++) {
            hD[k][i] = DotProduct(d, model->axis[i]);
        }
    }
    AnglesToAxis(cg.refdefViewAngles, cam);
    VectorCopy(cg.refdef.vieworg, E);
    VectorSubtract(model->origin, E, d);
    for (i = 0; i < 3; i++) {
        gc[i] = DotProduct(d, cam[i]);
    }
    // drawn gun axes in the camera frame: forward yaw/pitch, and the up axis' roll about the view
    fw[0] = RAD2DEG(atan2(DotProduct(model->axis[0], cam[1]), DotProduct(model->axis[0], cam[0])));
    fw[1] = RAD2DEG(atan2(DotProduct(model->axis[0], cam[2]), DotProduct(model->axis[0], cam[0])));
    fw[2] = RAD2DEG(atan2(DotProduct(model->axis[2], cam[1]), DotProduct(model->axis[2], cam[2])));
    for (i = 0; i < MAX_FRAMEINFOS; i++) {
        wsum += cgi.anim->g_VMFrameInfo[i].weight;
    }
    cgi.Printf("^~^~^ VMH mdl=%s t=%d ft=%d anim=%d chg=%d xb=%d xbd=%d slot=%d ws=%.3f tag=%c pose=%.4f w=%.4f gate=%.4f "
               "sa=%.3f sb=%.3f st=%d sh=(%.4f %.4f) pmf=0x%x lean=%.2f vh=%d "
               "g=(%.3f %.3f %.3f) ga=(%.3f %.3f %.3f) LA=(%.3f %.3f %.3f) RA=(%.3f %.3f %.3f) "
               "LD=(%.3f %.3f %.3f) RD=(%.3f %.3f %.3f) vo=(%.2f %.2f %.2f) va=(%.2f %.2f %.2f) pmt=%d\n",
               cgi.TIKI_Name(model->tiki), cg.time, cg.frametime, cg.snap ? cg.snap->ps.iViewModelAnim : -1,
               cg.snap ? cg.snap->ps.iViewModelAnimChanged : -1, (int)cgi.anim->g_bCrossblending,
               cgi.anim->g_iCurrentVMDuration, cgi.anim->g_iCurrentVMAnimSlot, wsum,
               (szTag && !Q_stricmp(szTag, "tag_weapon_left")) ? 'L' : 'R', CG_AdsPoseFactor(), CG_AdsRigWeight(),
               CG_AdsAnimGate(), (cg.time == s_vmhSolveT) ? s_vmhSolveA : 0.0f, (cg.time == s_vmhSolveT) ? s_vmhSolveB : 0.0f,
               (cg.time == s_vmhSolveT) ? 1 : 0, cgi.Cvar_Get("r_weaponshiftx", "0", 0)->value,
               cgi.Cvar_Get("r_weaponshifty", "0", 0)->value, cg.predicted_player_state.pm_flags,
               cg.predicted_player_state.fLeanAngle, cg.predicted_player_state.viewheight, gc[0], gc[1], gc[2], fw[0],
               fw[1], fw[2], hA[0][0], hA[0][1], hA[0][2], hA[1][0], hA[1][1], hA[1][2], hD[0][0], hD[0][1], hD[0][2],
               hD[1][0], hD[1][1], hD[1][2], E[0], E[1], E[2], cg.refdefViewAngles[0], cg.refdefViewAngles[1],
               cg.refdefViewAngles[2], cg.predicted_player_state.pm_type);
}

/*
===============
CG_ModelAnim
===============
*/
/*
=================================================================================================
HZM coop [user 2026-08-21] PROCEDURAL FINGER LIFE.

"make the right hand fingers sometimes move to grip stronger, rest off the trigger and just
animate them in general and make them not seem so static all of the time. randomize it."

They are not just static-LOOKING - they are literally static. Measuring every finger channel across
197 base-game viewmodel animations found idle_rifle and fire_rifle_stand at 0.00000 variance on all
30 finger channels: the grip is a frozen baked pose, and even firing only moves the wrist. So there
is no animation here to fight, and nothing to author over.

HOW IT WORKS. refEntity_t::bone_tag / bone_quat are per-bone override slots, applied client-side
through cgi.ForceUpdatePose -> skeletor_c::SetPose. The blend is ADDITIVE - the animation evaluates
first and the controller quaternion post-multiplies (skeletorbones.cpp) - and it PROPAGATES TO
CHILDREN, so one controller on Bip01 R Finger1 curls that whole finger. Rotation is about the bone's
own origin, in MODEL space (same convention as the stock head/torso controllers).

WHY THIS IS SAFE FOR THE ADS WORK. tag_weapon_right is a SIBLING of the fingers - both hang off
Bip01 R Hand - not a descendant. Finger rotation therefore cannot move the weapon and cannot disturb
the per-gun sight alignment in s_adsGunTune. Server hitboxes are untouched too: TIKI_GetSkeletor
caches per (entnum, tiki) and the FPS tiki differs from the world tiki, so the viewmodel has its own
skeletor. (Note: _research/ragdoll_r13_spec.md bans bone_quat writes because a SHARED skeletor would
deflect SV_TraceDeep hitboxes. That reasoning is about world entities; this is viewmodel-only, so it
is a deliberate documented exception rather than an oversight.)

SLOTS ARE SCARCE. NUM_BONE_CONTROLLERS is 5, hardcoded, and raising it means editing the exe and
breaking the protocol. HEAD_TAG/TORSO_TAG/ARMS_TAG are 0/1/2, and ARMS_TAG carries view pitch into
the viewmodel - clobbering it would break arm pitch. So this NEVER takes a slot the engine is
already using: it copies the incoming array and fills only entries whose bone_tag is < 0, in
priority order. If only two are free, the trigger finger and the grip still get them.

INDEX SPACE TRAP. Bone indices must be resolved against the FPS TIKI, not reused from
s1->bone_tag - those were computed on the world tiki, a merged multi-skd model with a completely
different bone table.

garandhand (Garand / Springfield / KAR98 / KAR98 Sniper) is a rigid mesh with NO finger bones, so on
those four the left hand cannot move. This only drives the RIGHT hand, which always can.
=================================================================================================
*/
// HZM coop [user 2026-08-22] viewmodel-only controller budget - see CoopFingerLife.
#define COOP_VM_BONE_CONTROLLERS 8
#define COOP_FINGER_SLOTS 6

static void CoopFingerLife(refEntity_t *pModel)
{
    static cvar_t *pOn = NULL, *pAmt = NULL, *pAxis = NULL, *pRest = NULL;
    static int     s_iTag[COOP_FINGER_SLOTS];
    static qboolean s_bTags = qfalse;
    static int     s_iTiki  = 0;
    static int     s_iHeadTag = -1;   // the one slot we may borrow while inert
    // HZM coop [user 2026-08-22] COOP_VM_BONE_CONTROLLERS, not NUM_BONE_CONTROLLERS. The
    // networked 5 is a WIRE size (entityState_t sizes three arrays by it, two of them
    // hand-enumerated netfields), so raising THAT is a protocol change costing every entity
    // forever to benefit one local model. The VIEWMODEL is not networked: refEntity_t carries
    // POINTERS, and the skeletor stores controllers per-bone with no structural limit - the
    // old cap was a hardcoded 5 in its read loop, now the caller's count.
    static vec3_t  s_vAng[COOP_VM_BONE_CONTROLLERS];
    static vec4_t  s_qOut[COOP_VM_BONE_CONTROLLERS];
    static int     s_iTagOut[COOP_VM_BONE_CONTROLLERS];
    static float   s_fPhase   = 0.0f;   // integrated, never time*frequency
    static float   s_fGrip    = 0.0f;   // eased 0..1 grip event magnitude
    static float   s_fGripDir = 1.0f;   // +1 = squeeze tighter, -1 = loosen / stretch out
    static int     s_iGripAt  = 0;      // when the next squeeze fires
    static int     s_iLast    = 0;
    static unsigned s_seed    = 2463534242u;
    static float   s_fFade    = 0.0f;   // master, fades out where the anim owns the fingers

    // INTERLEAVED BY HAND. Controller slots are scarce (5 total, ARMS_TAG already holds one), and
    // this fills only the ones the engine left free - so the order decides what survives when there
    // are just two. Trigger finger first because it is the one the eye tracks, then the left index
    // so BOTH hands get life before either gets a second finger.
    //
    // [user 2026-08-21] "Can we do anything with the left hands fingers?" - yes: lefthand (374 verts)
    // is weighted to all 15 left finger bones. No detection needed for the four rifles that swap in
    // garandhand instead, because that mesh has NO finger weights at all - writing the controller is
    // simply a no-op there rather than something that needs gating.
    const char *kNames[COOP_FINGER_SLOTS] = {
        "Bip01 R Finger1",  // right index / trigger - the one that reads
        "Bip01 L Finger1",  // left index            - support-hand life
        "Bip01 R Finger2",  // right middle          - grip
        "Bip01 L Finger2",  // left middle           - grip
        "Bip01 R Finger0",  // right thumb           - slow drift
        "Bip01 L Finger0"   // left thumb            - slow drift, out of phase
    };
    float fDt, fAmt, fTrig, fWantFade;
    int   i, iSlot, iAnim;

    if (!pOn)   { pOn   = cgi.Cvar_Get("coop_fingerLife", "1", CVAR_ARCHIVE); }
    if (!pAmt)  { pAmt  = cgi.Cvar_Get("coop_fingerAmount", "1.0", CVAR_ARCHIVE); }
    if (!pRest) { pRest = cgi.Cvar_Get("coop_fingerTrigRest", "3.5", CVAR_ARCHIVE); }
    // [user 2026-08-21] "fingeraxis2 looks best" - ROLL is the curl axis on this rig. Confirmed by
    // eye, not derived: which model-space axis curls a finger is a property of how the skeleton was
    // authored and there is no way to know it without looking.
    if (!pAxis) { pAxis = cgi.Cvar_Get("coop_fingerAxis", "2", CVAR_ARCHIVE); }

    if (pOn->integer <= 0 || !pModel->tiki || !cg.snap) {
        return;
    }

    // resolve bone indices ONCE per model - and re-resolve if the tiki changed
    if (!s_bTags || s_iTiki != (int)(size_t)pModel->tiki) {
        for (i = 0; i < COOP_FINGER_SLOTS; i++) {
            s_iTag[i] = cgi.Tag_NumForName(pModel->tiki, (char *)kNames[i]);
        }
        s_iHeadTag = cgi.Tag_NumForName(pModel->tiki, "Bip01 Head");
        s_iTiki = (int)(size_t)pModel->tiki;
        s_bTags = qtrue;
    }

    // ---- timing ---------------------------------------------------------------------------
    fDt = (cg.time - s_iLast) / 1000.0f;
    if (s_iLast == 0 || fDt < 0.0f || fDt > 0.25f) {
        fDt = 0.0f;                      // first frame, or a hitch / 3P gap: advance nothing
    }
    s_iLast = cg.time;

    // A reload, pullout or putaway DOES animate the fingers (36 of 36 reload anims do). Fade the
    // override out there so it cannot fight authored motion, and back in when idle owns them again.
    iAnim     = cg.snap->ps.iViewModelAnim;
    fWantFade = (iAnim == VM_ANIM_RELOAD || iAnim == VM_ANIM_RELOAD_SINGLE
                 || iAnim == VM_ANIM_RELOAD_END || iAnim == VM_ANIM_PULLOUT
                 || iAnim == VM_ANIM_PUTAWAY || iAnim == VM_ANIM_RECHAMBER)
                    ? 0.0f : 1.0f;
    s_fFade += (fWantFade - s_fFade) * (fDt * 6.0f > 1.0f ? 1.0f : fDt * 6.0f);

    // integrated phase for the idle drift - never cg.time * frequency (bug-1983/1984/1985)
    s_fPhase += fDt * 1.35f;
    if (s_fPhase > 62831.85f) { s_fPhase -= 62831.85f; }

    // ---- randomised grip re-settle -----------------------------------------------------------
    // Fires every 4-11s, ramps in fast and relaxes slowly, so it reads as adjusting a hold rather
    // than as a pulse. The interval is re-rolled each time, so it never settles into a visible loop.
    if (s_iGripAt == 0) {
        s_iGripAt = cg.time + 3000;
    }
    if (cg.time >= s_iGripAt) {
        s_seed ^= s_seed << 13;
        s_seed ^= s_seed >> 17;
        s_seed ^= s_seed << 5;
        s_iGripAt = cg.time + 4000 + (int)(s_seed % 7000u);
        s_fGrip   = 1.0f;
        // [user 2026-08-21] "sorta squeezing the grip that the hand is holding or
        // loosening/stretching fingers occassionally makes sense" - so the event has a DIRECTION,
        // re-rolled each time. Squeeze is the common case; a stretch is the occasional shake-out.
        // Biased 2:1 toward squeezing, because a hand that keeps splaying open reads as nervous
        // rather than as adjusting a hold.
        s_fGripDir = ((s_seed >> 11) % 3u) ? 1.0f : -1.0f;
    }
    if (s_fGrip > 0.0f) {
        s_fGrip -= fDt * (s_fGripDir > 0.0f ? 1.7f : 1.15f);   // squeeze ~600ms, stretch ~870ms
        if (s_fGrip < 0.0f) { s_fGrip = 0.0f; }
    }

    // ---- trigger discipline ------------------------------------------------------------------
    // At rest the index finger lies OFF the trigger (extended); it curls on as the weapon comes up,
    // driven by the same eased ADS pose factor the sight alignment uses, so finger and gun are one
    // motion rather than two. Firing adds a short extra squeeze.
    fTrig = 1.0f - CG_AdsPoseFactor();    // 1 = resting off the trigger, 0 = on it
    if (iAnim == VM_ANIM_FIRE || iAnim == VM_ANIM_FIRE_SECONDARY) {
        fTrig = -0.35f;                   // past neutral: pulled through
    }

    fAmt = pAmt->value * s_fFade;
    if (fAmt <= 0.001f) {
        return;                           // nothing to add - leave the incoming controllers alone
    }

    // ---- build the output arrays -------------------------------------------------------------
    // Copy what the engine already set, then fill ONLY free entries. This is what keeps ARMS_TAG
    // (view pitch into the viewmodel) intact.
    for (i = 0; i < COOP_VM_BONE_CONTROLLERS; i++) {
        // only the first NUM_BONE_CONTROLLERS can hold anything the engine set up; the extra
        // entries start empty and exist purely for the fingers to claim
        s_iTagOut[i] = (pModel->bone_tag && i < NUM_BONE_CONTROLLERS) ? pModel->bone_tag[i] : -1;
        if (pModel->bone_quat && i < NUM_BONE_CONTROLLERS) {
            s_qOut[i][0] = pModel->bone_quat[i][0];
            s_qOut[i][1] = pModel->bone_quat[i][1];
            s_qOut[i][2] = pModel->bone_quat[i][2];
            s_qOut[i][3] = pModel->bone_quat[i][3];
        } else {
            s_qOut[i][0] = 0.0f; s_qOut[i][1] = 0.0f; s_qOut[i][2] = 0.0f; s_qOut[i][3] = 1.0f;
        }
    }

    iSlot = 0;
    for (i = 0; i < COOP_FINGER_SLOTS; i++) {
        float fDeg;
        int   iAxis;

        if (s_iTag[i] < 0) {
            continue;                     // this rig has no such bone
        }
        // [user 2026-08-21] BORROWING AN INERT SLOT, so the left hand can move at all.
        //
        // A live probe (ADSSLOT) showed all four other controllers hold REAL bones on the FPS rig -
        // Head, Spine2, Spine1 and Pelvis - not the meaningless world-model leftovers I had assumed,
        // so taking one blindly would break a working controller. But two facts narrow it:
        //   * a controller whose quaternion is IDENTITY is applying no rotation - it is doing nothing
        //   * Bip01 Head has NO geometry under it on the first-person model, which draws arms,
        //     sleeves, hands and the weapon; there is no head to mis-rotate even if it were used
        // So borrow the HEAD slot only while it is inert, and yield it back the instant it is not.
        // Spine1 (arm pitch) and Pelvis (skeleton root - rotating it would move everything) are
        // never touched regardless of what their quats say.
        while (iSlot < COOP_VM_BONE_CONTROLLERS) {
            qboolean bFree = (s_iTagOut[iSlot] < 0) ? qtrue : qfalse;

            if (!bFree && s_iHeadTag >= 0 && s_iTagOut[iSlot] == s_iHeadTag) {
                float qw = s_qOut[iSlot][3];
                float qx = s_qOut[iSlot][0], qy = s_qOut[iSlot][1], qz = s_qOut[iSlot][2];

                if (qx > -0.001f && qx < 0.001f && qy > -0.001f && qy < 0.001f
                    && qz > -0.001f && qz < 0.001f && (qw > 0.999f || qw < -0.999f)) {
                    bFree = qtrue;        // head controller is inert this frame - safe to borrow
                }
            }
            if (bFree) {
                break;
            }
            iSlot++;
        }
        if (iSlot >= COOP_VM_BONE_CONTROLLERS) {
            break;                        // out of slots - the remaining fingers simply stay still
        }

        switch (i) {
        case 0:  // RIGHT index / trigger
            // [user 2026-08-21] "might need to even have it further inside the trigger area versus
            // coming out cause it looks just a tad weird with a pistol." The first pass swung 9
            // degrees OUT at rest, which reads as pointing away from the weapon rather than resting
            // inside the guard. coop_fingerTrigRest is that resting angle, and it is deliberately
            // small - NEGATIVE values curl further in, past neutral, if you want it tucked.
            fDeg = fTrig * pRest->value + s_fGrip * 2.0f;
            break;
        case 1:  // LEFT index - the support hand is where a stretch reads naturally
            fDeg = s_fGrip * s_fGripDir * 5.5f + (float)sin(s_fPhase + 0.8f) * 1.0f;
            break;
        case 2:  // right middle - grip squeeze plus a little drift
            fDeg = s_fGrip * 6.0f + (float)sin(s_fPhase) * 0.9f;
            break;
        case 3:  // left middle - trails the left index slightly so the hand rolls through the
                 // gesture finger by finger instead of clenching as one block
            fDeg = s_fGrip * s_fGripDir * 6.0f + (float)sin(s_fPhase - 0.9f) * 0.8f;
            break;
        case 4:  // right thumb - slow, out of phase so a hand never moves as one block
            fDeg = (float)sin(s_fPhase * 0.63f + 1.9f) * 1.4f + s_fGrip * 2.5f;
            break;
        default: // left thumb - follows the hand, at about a third the travel
            fDeg = (float)sin(s_fPhase * 0.55f + 3.4f) * 1.3f + s_fGrip * s_fGripDir * 2.2f;
            break;
        }
        fDeg *= fAmt;

        // Which model-space axis curls a finger is a property of how the rig was built, so it is
        // tunable rather than guessed: 0 = pitch, 1 = yaw, 2 = roll. If fingers splay sideways
        // instead of curling, change coop_fingerAxis.
        iAxis = pAxis->integer;
        if (iAxis < 0 || iAxis > 2) { iAxis = 0; }

        s_vAng[iSlot][0] = 0.0f;
        s_vAng[iSlot][1] = 0.0f;
        s_vAng[iSlot][2] = 0.0f;
        s_vAng[iSlot][iAxis] = fDeg;

        EulerToQuat(s_vAng[iSlot], s_qOut[iSlot]);
        s_iTagOut[iSlot] = s_iTag[i];
        iSlot++;
    }

    pModel->bone_tag   = s_iTagOut;
    pModel->bone_quat  = s_qOut;
    pModel->bone_count = COOP_VM_BONE_CONTROLLERS;
}

int g_iCoopSurfMask = 0;   // HZM coop surface probe: 2 bits per surface (exists, hidden)

/*
===============
CoopFpBodyBuild

HZM coop [user 2026-09-13, bug-2569] FULL-BODY FIRST PERSON - PROTOTYPE, off by default (cg_fpBody 0).

Builds two render-local copies of the local player's WORLD model while it still is the world model (the caller is the
first-person branch, before the _fps swap): pDraw with the head, hands and base-model helmet hidden and no shadow, and
pShadow with every surface, drawn only into shadow and portal views. Returns qfalse when the body must not be drawn -
anywhere the camera would sit inside it. Nothing here writes game, network or coop state.

See the caller in CG_ModelAnim for the submit order, which is the one thing that can break the sight alignments.
===============
*/
static qboolean s_coopFpMirrorOnly; // [reflections 2026-11-11] this frame's copies exist for the mirror view alone

static qboolean CoopFpBodyBuild(centity_t *cent, const refEntity_t *pModel, refEntity_t *pDraw, refEntity_t *pShadow)
{
    static cvar_t *pOn = NULL, *pBack = NULL, *pHide = NULL, *pDebug = NULL, *pReflect = NULL;
    static int     s_fpTag[NUM_BONE_CONTROLLERS];
    static vec4_t  s_fpQuat[NUM_BONE_CONTROLLERS];
    static void   *s_lastDebugTiki = NULL;
    const entityState_t *s1 = &cent->currentState;
    int            pmf, i, n;
    vec3_t         vFwd;
    float          fBack;
    char           buf[512];
    char          *p, *tok;

    if (!pOn) {
        pOn    = cgi.Cvar_Get("cg_fpBody", "0", CVAR_ARCHIVE);
        pBack  = cgi.Cvar_Get("cg_fpBodyBack", "10", CVAR_ARCHIVE);
        pHide  = cgi.Cvar_Get("cg_fpBodyHide", "head hand us_helmet us_helmet_inside bob_helmet_camo inside outside", CVAR_ARCHIVE);
        pDebug = cgi.Cvar_Get("cg_fpBodyDebug", "0", CVAR_ARCHIVE);
        pReflect = cgi.Cvar_Get("r_hzmReflect", "-1", 0); // the renderer's own registration (tr_hzm_reflect.c), same default
    }
    // [reflections 2026-11-11] r_hzmReflect 2 renders one mirrored view a frame for the nearest window pane.
    // In first person the player's model IS the view rig, so there is no body in the world for that view to
    // show. With the full-body prototype off, the full copy alone is built and submitted (RF_THIRD_PERSON: the renderer
    // draws it only into that view; RF_NOSHADOW: nobody's shadows change). It carries no weapon: the gun is the view rig's.
    // [2026-12-03] -1 (AUTO) is Real + You on gl2 now (tr_hzm_reflect.c HZM_REFLECT_AUTO); gl1 has no mirrored view, so no copy there
    s_coopFpMirrorOnly = (!pOn->integer && (pReflect->integer >= 2 || (pReflect->integer < 0 && CG_HZM_RendererIsGl2()))) ? qtrue : qfalse;
    if ((!pOn->integer && !s_coopFpMirrorOnly) || !pModel->tiki || !cg.snap) {
        return qfalse;
    }

    // OFF wherever the camera would sit inside the body. Predicted pm_flags, like the camera (bug-2049 lockstep).
    pmf = cg.predicted_player_state.pm_flags;
    if (cg.snap->ps.stats[STAT_HEALTH] <= 0 || (s1->eFlags & EF_DEAD)) { return qfalse; }
    if (cg.snap->ps.stats[STAT_INZOOM]) { return qfalse; }
    if (pmf & (PMF_TURRET | PMF_VIEW_PRONE | PMF_CAMERA_VIEW | PMF_COOP_COVER)) { return qfalse; }
    if (s1->eFlags & EF_CLIMBWALL) { return qfalse; }

    *pDraw   = *pModel;
    *pShadow = *pModel;

    // 1. OWN BONE CONTROLLERS. pModel's point at s1's, into which PmoveAdjustAngleSettings_Client has just written the
    //    full view pitch on the spine - reused, the chest folds into the camera when you look down. -1 = no override,
    //    so the body stands in the pose its own animation gives it. Static: the renderer re-poses from these at
    //    render time (tr_model.cpp:1089-1091), after this function has returned.
    for (i = 0; i < NUM_BONE_CONTROLLERS; i++) {
        s_fpTag[i] = -1;
        s_fpQuat[i][0] = 0.0f;
        s_fpQuat[i][1] = 0.0f;
        s_fpQuat[i][2] = 0.0f;
        s_fpQuat[i][3] = 1.0f;
    }
    pDraw->bone_tag    = s_fpTag;
    pDraw->bone_quat   = s_fpQuat;
    pDraw->bone_count  = 0;
    pShadow->bone_tag   = s_fpTag;
    pShadow->bone_quat  = s_fpQuat;
    pShadow->bone_count = 0;

    // pull both back along the body's yaw so the collar sits behind the eye rather than in the near plane
    fBack = pBack->value;
    VectorCopy(pModel->axis[0], vFwd);
    vFwd[2] = 0.0f;
    if (VectorNormalize(vFwd) > 0.0f && fBack != 0.0f) {
        VectorMA(pDraw->origin, -fBack, vFwd, pDraw->origin);
        VectorMA(pDraw->oldorigin, -fBack, vFwd, pDraw->oldorigin);
        VectorMA(pDraw->lightingOrigin, -fBack, vFwd, pDraw->lightingOrigin);
        VectorCopy(pDraw->origin, pShadow->origin);
        VectorCopy(pDraw->oldorigin, pShadow->oldorigin);
        VectorCopy(pDraw->lightingOrigin, pShadow->lightingOrigin);
    }

    // 2. HIDE the head, hands and the base model's own helmet on the drawn copy only. Render-local surface bits,
    //    the same mechanism as the garand hand below; the networked skin/glove bits already in the array are kept.
    Q_strncpyz(buf, pHide->string, sizeof(buf));
    p = buf;
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\t') { p++; }
        if (!*p) { break; }
        tok = p;
        while (*p && *p != ' ' && *p != ',' && *p != '\t') { p++; }
        if (*p) { *p++ = 0; }
        n = cgi.Surface_NameToNum(pDraw->tiki, tok);
        if (n >= 0 && n < MAX_MODEL_SURFACES) {
            pDraw->surfaces[n] |= MDL_SURFACE_NODRAW;
        }
    }

    // 3. FLAGS. The drawn copy: a normal world-depth model with no shadow (its shadow would be headless). The shadow
    //    copy: RF_THIRD_PERSON, which the renderer draws only into shadow and portal views - so it also restores the
    //    local player's first-person shadow and mirror reflection.
    pDraw->renderfx &= ~(RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DEPTHHACK);
    pDraw->renderfx |= RF_NOSHADOW;
    pShadow->renderfx &= ~(RF_FIRST_PERSON | RF_DEPTHHACK | RF_NOSHADOW);
    pShadow->renderfx |= RF_THIRD_PERSON;
    if (s_coopFpMirrorOnly) {
        pShadow->renderfx |= RF_NOSHADOW;
    }

    cgi.ForceUpdatePose(pDraw);
    cgi.ForceUpdatePose(pShadow);

    // DEBUG, once per model: which torso/arm surfaces this model has (the shoulder question), and where the eyes bone
    // sits against the camera's viewheight (how far back the body wants to be).
    if (pDebug->integer && s_lastDebugTiki != (void *)pDraw->tiki) {
        static const char *kProbe[] = {
            "head", "hand", "sleeve", "shirt", "us_top", "us_top_c", "wehrmact_tunic", "wehrmact_tunic_c",
            "gear", "armband", "pants", "ranger_pants", "wehrmact_pants", "us_helmet", "inside", "outside"
        };
        int tagEyes;
        s_lastDebugTiki = (void *)pDraw->tiki;
        cgi.Printf("^~^~^ FPBODY model=%s\n", cgi.TIKI_Name(pDraw->tiki));
        for (i = 0; i < (int)(sizeof(kProbe) / sizeof(kProbe[0])); i++) {
            n = cgi.Surface_NameToNum(pDraw->tiki, kProbe[i]);
            if (n >= 0) {
                cgi.Printf("^~^~^ FPBODY surface %-18s #%d %s\n", kProbe[i], n,
                           (pDraw->surfaces[n] & MDL_SURFACE_NODRAW) ? "HIDDEN" : "drawn");
            }
        }
        tagEyes = cgi.Tag_NumForName(pDraw->tiki, "eyes bone");
        if (tagEyes >= 0) {
            orientation_t oEyes = cgi.TIKI_Orientation(pDraw, tagEyes);
            cgi.Printf("^~^~^ FPBODY eyes bone z=%.1f viewheight=%d back=%.1f\n", oEyes.origin[2],
                       cg.predicted_player_state.viewheight, fBack);
        }
    }
    return qtrue;
}

// HZM coop [aircraft 2026-10-05] cg_hzm_aircraft.c
float CG_HZM_AircraftPitch(const centity_t *cent, float fPitch);
void  CG_HZM_AircraftView(const centity_t *cent, refEntity_t *model);

/*
 * HZM coop [haze-muzzle 2026-10-25] WHERE THE GUN FIRE SHIMMER SITS. The localized gunfire heat haze (r_ppMuzzleHeat) used
 * to be drawn around a FIXED screen point, so it hung over the iron sights in ADS. This projects the RENDERED view-weapon's
 * barrel tag (tag_barrel; the gun's forward extent when a model has none) to normalized screen UV each frame, with the
 * same projection the gun itself is drawn with (r_weaponfovx when the renderer swaps it in for the depth-hack layer), and
 * cg_view.c publishes the result as r_ppMuzzleX/Y/Radius. Read back through CG_CoopMuzzleHazePoint.
 */
static float s_fMzU, s_fMzV, s_fMzR;
static int   s_iMzTime = -100000;

qboolean CG_CoopMuzzleHazePoint(float *u, float *v, float *r)
{
    if (cg.time - s_iMzTime > 120 || cg.time < s_iMzTime) {
        return qfalse;
    }
    *u = s_fMzU;
    *v = s_fMzV;
    *r = s_fMzR;
    return qtrue;
}


/*
 * [v1.10.53] user 2026-11-01: braced guns rest "flush by their bipod" on the surface. The first-person gun is drawn with
 * its own projection (r_weaponfovx), so a world-space match would not line up on screen: this measures, on SCREEN, how far
 * the bipod foot of the rendered view-weapon is above the support's top edge (coop_braceTop from the server, at the brace
 * rest distance) and hands cg_view.c the EYE drop that puts the top edge on the foot (the ADS solve keeps the gun on the
 * eye, so the eye settles to the cover, as a soldier does). Feedback, one frame late, eased there. The foot is a point in the weapon's frame, measured from each model's own vertices (lowest front point:
 * MG42 folded bipod, BAR bipod, .30 cal jacket), as an offset from tag_barrel along the weapon axes.
 */
static float s_fBpErr;
static int   s_iBpTime = -100000;

qboolean CG_CoopBipodErr(float *err)
{
    if (cg.time - s_iBpTime > 150 || cg.time < s_iBpTime) {
        return qfalse;
    }
    *err = s_fBpErr;
    return qtrue;
}

static void CG_CoopBipodProbe(const refEntity_t *model)
{
    extern float   CG_CoopBrace(void);
    static cvar_t *pTop = NULL, *pRest = NULL, *pWFov = NULL, *pOn = NULL;
    static void   *s_pTiki = NULL;
    static int     s_iTag  = -1;
    static float   s_fDx = 0.0f, s_fDz = 0.0f;
    refEntity_t   *pm = (refEntity_t *)model;
    vec3_t         vFoot, vTop, vD, vFlat;
    float          fF, fU, fF2, fU2, tyW, tyG, fWant;
    const char    *mdl;
    int            j;

    if (!pTop) {
        pTop  = cgi.Cvar_Get("coop_braceTop", "0", 0);
        pRest = cgi.Cvar_Get("coop_braceRest", "0", 0);
        pWFov = cgi.Cvar_Get("r_weaponfovx", "0", 0);
        pOn   = cgi.Cvar_Get("coop_braceFlush", "1", 0);
    }
    if (!pOn->integer || CG_CoopBrace() <= 0.0f || pTop->integer <= 0 || cg.renderingThirdPerson
        || cg.snap->ps.stats[STAT_INZOOM] || cg.refdef.width <= 0) {
        return;
    }
    if (model->tiki != s_pTiki) {
        s_pTiki = model->tiki;
        s_iTag  = cgi.Tag_NumForName(model->tiki, "tag_barrel");
        mdl     = cgi.TIKI_Name(model->tiki);
        // measured offsets, tag_barrel -> lowest front point, in scaled model units (gen: scratchpad bipod scan)
        s_fDx = 0.0f; s_fDz = 0.0f;
        if (mdl && strstr(mdl, "mg42portable"))      { s_fDx = -11.1f; s_fDz = -4.5f; }
        else if (mdl && strstr(mdl, "30calportable")) { s_fDx = -2.7f;  s_fDz = -1.3f; }
        else if (mdl && strstr(mdl, "bar_bar1918."))  { s_fDx = -10.0f; s_fDz = -3.0f; }   // [v1.10.64] the Lewis gun (its own gun now)
        else if (mdl && strstr(mdl, "bar"))           { s_fDx = -9.1f;  s_fDz = -1.5f; }
        else if (mdl && (strstr(mdl, "breda") || strstr(mdl, "bren") || strstr(mdl, "fg42") || strstr(mdl, "mg34")
                         || strstr(mdl, "dp28") || strstr(mdl, "vickers"))) {   // [v1.10.64] + DP-28, Vickers-Berthier
            s_fDx = -10.0f; s_fDz = -3.0f;
        }
    }
    if (s_iTag < 0 || (s_fDx == 0.0f && s_fDz == 0.0f)) {
        return; // no bipod to rest on
    }
    {
        orientation_t o = cgi.TIKI_Orientation(pm, s_iTag);
        VectorCopy(model->origin, vFoot);
        for (j = 0; j < 3; j++) {
            VectorMA(vFoot, o.origin[j], model->axis[j], vFoot);
        }
        VectorMA(vFoot, s_fDx, model->axis[0], vFoot);
        VectorMA(vFoot, s_fDz, model->axis[2], vFoot);
    }
    // the support's top edge, straight ahead (flat yaw) at the rest distance, at the published height
    VectorSet(vFlat, cg.refdef.viewaxis[0][0], cg.refdef.viewaxis[0][1], 0.0f);
    VectorNormalize(vFlat);
    VectorCopy(cg.predicted_player_state.origin, vTop);
    VectorMA(vTop, (float)pRest->integer + 4.0f, vFlat, vTop);
    vTop[2] = cg.predicted_player_state.origin[2] + (float)pTop->integer;

    VectorSubtract(vFoot, cg.refdef.vieworg, vD);
    fF = DotProduct(vD, cg.refdef.viewaxis[0]);
    fU = DotProduct(vD, cg.refdef.viewaxis[2]);
    VectorSubtract(vTop, cg.refdef.vieworg, vD);
    fF2 = DotProduct(vD, cg.refdef.viewaxis[0]);
    fU2 = DotProduct(vD, cg.refdef.viewaxis[2]);
    if (fF < 2.0f || fF2 < 2.0f) {
        return;
    }
    tyW = (float)tan(DEG2RAD(cg.refdef.fov_y * 0.5f));
    tyG = tyW;
    if (pWFov->value > 1.0f && fabs(pWFov->value - cg.refdef.fov_x) > 0.05f) {
        float tw = (float)tan(DEG2RAD(cg.refdef.fov_x * 0.5f));
        float tx = (float)tan(DEG2RAD(pWFov->value * 0.5f));
        tyG      = (tw != 0.0f) ? tx * (tyW / tw) : tyW;
    }
    // The ADS sight solve pins the gun to the eye, so it is the EYE that moves (as a soldier settles to his cover):
    // the eye drop that puts the top edge on the foot's screen height. Foot: screen y = (fU/fF)/tyG. Top after the
    // eye drops by d: ((fU2 + d)/fF2)/tyW. Equal when d = fU * (fF2/fF) * (tyW/tyG) - fU2.
    fWant    = fU * (fF2 / fF) * (tyW / tyG);
    s_fBpErr = fWant - fU2;
    s_iBpTime = cg.time;
    {
        static cvar_t *pDbg = NULL;
        static int     s_iNextDbg = 0;
        if (!pDbg) { pDbg = cgi.Cvar_Get("coop_braceFlushDbg", "0", 0); }
        if (pDbg->integer && cg.time >= s_iNextDbg) {
            s_iNextDbg = cg.time + 250;
            cgi.Printf("^~^~^ BIPOD err %.2f foot f %.1f u %.2f top f %.1f u %.1f rest %d top %d\n", s_fBpErr, fF, fU, fF2,
                       fU2, pRest->integer, pTop->integer);
        }
    }
}

static void CG_CoopMuzzleHazeProbe(const refEntity_t *model)
{
    static cvar_t *pWFov = NULL, *pDbg = NULL;
    static void   *s_pTiki = NULL;
    static int     s_iTag  = -1;
    refEntity_t   *pm = (refEntity_t *)model;
    vec3_t         vP, vD, vTagWorld;
    float          fwd, lft, up, fFovX, fFovY, tx, ty, sx, sy, R, depthScale;
    int            j;

    if (!pWFov) {
        pWFov = cgi.Cvar_Get("r_weaponfovx", "0", 0);
        pDbg  = cgi.Cvar_Get("coop_muzzleHazeDbg", "0", 0);
    }
    if (cg.renderingThirdPerson || cg.snap->ps.stats[STAT_INZOOM] || CG_HzmScopeActive() || cg.refdef.width <= 0) {
        return;
    }
    if (model->tiki != s_pTiki) {
        s_pTiki = model->tiki;
        s_iTag  = cgi.Tag_NumForName(model->tiki, "tag_barrel");
    }
    if (s_iTag >= 0) {
        orientation_t o = cgi.TIKI_Orientation(pm, s_iTag);
        VectorCopy(model->origin, vTagWorld);
        for (j = 0; j < 3; j++) {
            VectorMA(vTagWorld, o.origin[j], model->axis[j], vTagWorld);
        }
    } else {
        return; // not a gun (arms, mags, gear): no barrel tag
    }

    VectorSubtract(vTagWorld, cg.refdef.vieworg, vD);
    fwd = DotProduct(vD, cg.refdef.viewaxis[0]);
    lft = DotProduct(vD, cg.refdef.viewaxis[1]);
    up  = DotProduct(vD, cg.refdef.viewaxis[2]);
    if (fwd < 2.0f) {
        return; // behind / inside the camera
    }
    fFovX = cg.refdef.fov_x;
    fFovY = cg.refdef.fov_y;
    if (pWFov->value > 1.0f && fabs(pWFov->value - fFovX) > 0.05f) {
        float tw = (float)tan(DEG2RAD(fFovX * 0.5f)), th = (float)tan(DEG2RAD(fFovY * 0.5f));
        tx = (float)tan(DEG2RAD(pWFov->value * 0.5f));
        ty = (tw != 0.0f) ? tx * (th / tw) : th; // renderer keeps the world aspect for the weapon projection
    } else {
        tx = (float)tan(DEG2RAD(fFovX * 0.5f));
        ty = (float)tan(DEG2RAD(fFovY * 0.5f));
    }
    if (tx < 0.05f || ty < 0.05f) {
        return;
    }
    sx = -lft / (fwd * tx);
    sy = up / (fwd * ty);
    if (sx < -0.97f || sx > 0.97f || sy < -0.97f || sy > 0.97f) {
        return; // off-screen: no shimmer at the edge
    }
    depthScale = 40.0f / fwd;
    if (depthScale < 0.6f) { depthScale = 0.6f; } else if (depthScale > 2.0f) { depthScale = 2.0f; }
    R = depthScale * (0.84f / tx); // a SCALE on the user's r_ppMuzzleRadius (the menu slider), not a radius
    s_fMzU    = 0.5f + 0.5f * sx;
    s_fMzV    = 0.5f + 0.5f * sy + 0.015f * R; // origin a hair above the muzzle; the shader only rises UP from here
    s_fMzR    = R;
    s_iMzTime = cg.time;
    if (pDbg->integer) {
        static int s_iNext = 0;
        if (cg.time >= s_iNext) {
            s_iNext = cg.time + 400;
            cgi.Printf("^~^~^ MUZZLEHAZE uv=(%.3f %.3f) r=%.3f fwd=%.1f fov=%.1f\n", s_fMzU, s_fMzV, R, fwd, tx);
        }
    }
}

// HZM coop [demofix probe] what the demo_probe command reports: when each entity was last submitted,
// last missed its parent, last fell back to its own origin
int g_dfAdded[MAX_GENTITIES], g_dfMiss[MAX_GENTITIES], g_dfFallback[MAX_GENTITIES];
vec3_t g_dfDrawOrg[MAX_GENTITIES];
refEntity_t g_dfLastRef[2];   // the last submitted refEntity of the two entities demo_probe watches
int         g_dfWatch[2] = {-1, -1};

/*
 * [eafull r9 2026-12-06] (EA FIDELITY C334) the Dying Breath Panzer's running gear. The disc tank turns its 16 road
 * wheels and 4 sprockets and scrolls its tread loops by the distance it drives (its sheet's treadWheel / tread joints,
 * TREAD_LEFTShape / RIGHTShape scroll 1.35). The converter (eaprops._build_panzer) puts each wheel on its own rotation
 * bone with one-turn clips "ea_wheels_<n>" (one per wheel radius; 33 frames, 0..360 deg; length = circumference / 100
 * units) and gives the tread loops a tcMod scroll shader in the same clock. Here, per frame, the hull's signed distance
 * along its own forward axis (lerped origin) sets those clips' times (free top frameInfo slots) and the entity's
 * shaderTime (the renderers scroll entity shaders on floatTime - shaderTime), so both follow the ground covered, not the
 * clock: a standing tank's gear and treads stand still. Only on coop_ea_ maps; coop_eaTreads 0 = off (treads frozen).
 */
#define EA_TREAD_SLOTS 8
#define EA_TREAD_CLIPS 4
static struct {
    int      num;
    int      seen;
    dtiki_t *tiki;
    vec3_t   org;
    double   dist;
} s_eaTread[EA_TREAD_SLOTS];

static void CG_EaTankTreads(centity_t *cent, refEntity_t *model)
{
    static cvar_t  *on;
    static dtiki_t *lastTiki;
    static int      clip[EA_TREAD_CLIPS], nclip;
    int             i, k, slot, free_;
    vec3_t          d;

    if (!model->tiki || !cgs.mapname[0] || !strstr(cgs.mapname, "coop_ea_")) {
        return;
    }
    if (model->tiki != lastTiki) {
        lastTiki = model->tiki;
        nclip    = 0;
        for (k = 0; k < EA_TREAD_CLIPS; k++) {
            int a = cgi.Anim_NumForName(model->tiki, va("ea_wheels_%d", k));
            if (a >= 0) {
                clip[nclip++] = a;
            }
        }
    }
    if (!nclip) {
        return;
    }
    if (!on) {
        on = cgi.Cvar_Get("coop_eaTreads", "1", 0);
    }
    if (!on->integer) {
        model->shaderTime = cg.time / 1000.0; // the tread scroll stands still
        return;
    }

    slot = -1;
    free_ = -1;
    for (i = 0; i < EA_TREAD_SLOTS; i++) {
        if (s_eaTread[i].num == cent->currentState.number && s_eaTread[i].tiki == model->tiki
            && cg.time >= s_eaTread[i].seen && cg.time - s_eaTread[i].seen < 1000) {
            slot = i;
            break;
        }
        if (free_ < 0 || s_eaTread[i].seen < s_eaTread[free_].seen) {
            free_ = i;
        }
    }
    if (slot < 0) {
        slot                     = free_;
        s_eaTread[slot].num      = cent->currentState.number;
        s_eaTread[slot].tiki     = model->tiki;
        s_eaTread[slot].dist     = 0;
        VectorCopy(model->origin, s_eaTread[slot].org);
    }
    VectorSubtract(model->origin, s_eaTread[slot].org, d);
    if (VectorLength(d) < 256.0f) {
        s_eaTread[slot].dist += DotProduct(d, model->axis[0]);
    }
    VectorCopy(model->origin, s_eaTread[slot].org);
    s_eaTread[slot].seen = cg.time;

    // the clock both the wheel clips and the tread shader run on: distance / 100 units
    {
        double t = s_eaTread[slot].dist / 100.0;
        int    fi = MAX_FRAMEINFOS - 1;

        for (k = 0; k < nclip; k++) {
            int    nf  = cgi.Anim_NumFrames(model->tiki, clip[k]);
            double per = (nf - 1) * cgi.Anim_Frametime(model->tiki, clip[k]);
            double ct;

            if (nf < 2 || per <= 0) {
                continue;
            }
            while (fi >= 0 && model->frameInfo[fi].weight) {
                fi--;
            }
            if (fi < 0) {
                break;
            }
            ct = fmod(t, per);
            if (ct < 0) {
                ct += per;
            }
            model->frameInfo[fi].index  = clip[k];
            model->frameInfo[fi].time   = (float)ct;
            model->frameInfo[fi].weight = 1.0f;
            fi--;
        }
        model->shaderTime = cg.time / 1000.0 - fmod(t, 1000.0);
        if (on->integer == 2) { // QA: the clock and the slots used, once a second per tank
            static int lastPrint[EA_TREAD_SLOTS];
            if (cg.time - lastPrint[slot] > 1000 || cg.time < lastPrint[slot]) {
                lastPrint[slot] = cg.time;
                cgi.Printf("EATREADS ent %d dist %.1f clips %d slot %d t %.3f\n", cent->currentState.number, s_eaTread[slot].dist, nclip, fi + 1, t);
            }
        }
    }
}

void CG_ModelAnim(centity_t *cent, qboolean bDoShaderTime)
{
    vec3_t hzmPoseShift; // HZM [omahawater] how far the swell has moved this model from its entity's place
    entityState_t *s1;
    entityState_t *sNext = NULL;
    refEntity_t    model;
    int            i;
    vec3_t         vMins, vMaxs, vTmp;
    const char    *szTagName;
    int            iAnimFlags;
    qboolean       bThirdPerson = qfalse;
    int            hzmBleedKind = 0;     // [omahawater] a floating body's blood message of this frame, sent once its pose is known
    float          hzmBleedZ = 0.0f;
    qboolean       bCoopHideDraw = qfalse; // HZM coop - process commands/sounds but do not render [219]
    qboolean       bCoopFpBody   = qfalse; // HZM coop [bug-2569] full-body first-person copies built this frame
    qboolean       bDemoPipBody  = qfalse; // HZM coop [demo-pip] the first-person player's body for the demo's corner view only
    static refEntity_t s_demoPipBody;
    qboolean       bCoopHandGun  = qfalse; // [scopehold] this entity is the gun in the first-person hands (either weapon tag)
    qboolean       bCoopDustVeil = qfalse; // HZM coop [bug-2963] dust-storm veil: camera-locked in every view mode
    static refEntity_t s_coopFpBodyDraw;   // static: refEntity_t is large and CG_ModelAnim is not re-entrant
    static refEntity_t s_coopFpBodyShadow;

    s1 = &cent->currentState;

    // HZM coop [bug-14726] the see-through squad order previews (men and sandbags) are markers in the world: hidden with the
    // editor's "Head icons"
    if (s1->modelindex > 0 && !CG_DemoShowIcons()) {
        const char *mdl = CG_ConfigString(CS_MODELS + s1->modelindex);
        if (Q_stristr(mdl, "coop/sqghost") || Q_stristr(mdl, "coop/sqbags_ghost")) {
            bCoopHideDraw = qtrue;
        }
    }

    // HZM coop - STAGED ADS: first person is forced only when the ADS system asks for it (instant for
    // first-person players / cg_adsShoulder 0; for third-person players the over-the-shoulder aim stage
    // KEEPS the body drawn, and the wheel-up handoff flips this in LOCKSTEP with cg.renderingThirdPerson
    // in cg_view.c - both sides must use CG_AdsForceFirstPerson or you get the camera-in-body bug).
    bThirdPerson |= (cg_3rd_person->integer && !CG_AdsForceFirstPerson()) ? qtrue : qfalse;
    // HZM coop (bug-1234) - the bug-1217 DBNO LOCKSTEP THAT USED TO SIT HERE IS REVERTED.
    // It forced bThirdPerson = qfalse for the whole downed state on the theory that the body
    // draw had to match cg_view.c's camera force. That reasoning was sound in the abstract and
    // WRONG for this project: the user could go third person while downed, deliberately, and
    // relied on it - so the 'fix' removed a working feature to prevent a problem nobody had.
    // If a camera-in-head artefact ever does appear while downed, fix it on the CAMERA side in
    // cg_view.c, where the player still keeps the choice, not by force-hiding their body here.
    // HZM coop - IN COVER auto-3P: draw the own body whenever the cover view force is active
    // (lockstep with cg_view.c renderingThirdPerson - turret-camera-regression rule 2)
    // [user 2026-08-20] cover must not outrank the ADS first-person handoff - lockstep with the
    // matching change in cg_view.c (turret-camera-regression rule 2: if the camera goes first
    // person and the body draw does not, the camera sits inside the drawn head).
    if (CG_CoopCoverForce3P()) { bThirdPerson = qtrue; } // [cover v3] the camera's own decider (lockstep)
    // Fixed in OPM
    //  Draw world model body when in camera
    bThirdPerson |= (cg.snap->ps.pm_flags & PMF_CAMERA_VIEW && !(cg.snap->ps.pm_flags & PMF_TURRET));
    // HZM coop [241] - NATIVE ZOOM lockstep: the camera side (cg_view.c) forces FIRST person while
    // scoped (STAT_INZOOM, turrets exempt) - the body draw must match or the 1P camera sits inside
    // the still-drawn head ("sniper scope looks at the back of the player's head"). This is exactly
    // the lockstep rule from the comment above, applied to the zoom term.
    if (cg.snap->ps.stats[STAT_INZOOM] && !(cg.snap->ps.pm_flags & PMF_TURRET)) {
        bThirdPerson = qfalse;
    }
    // HZM MP - Third Person OFF (host realism toggle). MP only; inert in coop. Force the own-body draw to
    // first person so it stays in LOCKSTEP with the matching camera force in cg_view.c (else the 1P camera
    // sits inside the still-drawn head). Last 3P decision here, mirroring the camera side. Reads the stable
    // serverinfo copy, so it cannot diverge between the two sites the way the pm_flags sources can (bug-2049).
    if (CG_MpRealismOffActive(MPREALISM_NO3P)) {
        bThirdPerson = qfalse;
    }
    // HZM coop - demo editor free camera: the recorded player is a full third-person character from any
    // angle - never the first-person arms, never hidden (lockstep with CG_CalcViewValues)
    if (CG_DemoCamActive()) {
        bThirdPerson = qtrue;
    }
    // HZM coop - REMOVED the 3rd-person MG42 experiment's `bThirdPerson |= PMF_TURRET` line. It force-drew
    // your own body in 3rd person on EVERY turret (MG42 nest, jeep .30cal, halftrack), overriding the
    // upstream line above (which deliberately excludes turrets so the mounted view stays clean first-person).
    // The cg_view.c half of that experiment was reverted but this half was missed = the "camera stuck in my
    // body" regression. Restored to stock: turrets are first person, own body not drawn.

    /* HZM coop [user 2026-08-22, bug-2049] THE LOCKSTEP PROBE, and it is deliberately placed
       OUTSIDE every bThirdPerson branch. Three probes today were blind because they sat INSIDE
       the condition they needed to observe - SKIP-DRAW was gated on !bThirdPerson, the wall-cover
       probe registered its cvar only inside the wallValid branch. A probe belongs outside the
       branch it measures.
       WHAT THIS TESTS. The whole first-person viewmodel branch is wrapped in `if (!bThirdPerson)`
       (~line 2303), so when this flag flips true the gun AND both hands vanish together and the
       world body is drawn instead - which from a first-person camera is nothing where the gun was.
       That is the reported symptom exactly, and no existing probe can see it.
       The flag is decided here from cg.snap->ps.pm_flags (line ~1720). The CAMERA decides the same
       thing at cg_view.c:4820 from cg.predicted_player_state.pm_flags. Both sites carry comments
       insisting they are in lockstep; they read DIFFERENT SOURCES. cg.snap advances at snapshot
       rate, predicted_player_state every render frame. On any frame they disagree about
       PMF_COOP_COVER the camera stays first person while the viewmodel is not drawn.
       PMF_COOP_COVER started toggling far more often today, because wall cover was re-enabled -
       which is why the flicker started when it did. Recording both sources settles it. */
    {
        static int  s_iLastTP  = -1;
        static int  s_iLastSnap = -1;
        static int  s_iLastPred = -1;
        static cvar_t *s_pTrace = NULL;

        if (s1->number == cg.snap->ps.clientNum) {
            int iSnapCover = (cg.snap->ps.pm_flags & PMF_COOP_COVER) ? 1 : 0;
            int iPredCover = (cg.predicted_player_state.pm_flags & PMF_COOP_COVER) ? 1 : 0;

            if (!s_pTrace) { s_pTrace = cgi.Cvar_Get("coop_gunVisTrace", "0", CVAR_ARCHIVE); }
            if (s_pTrace->integer
                && (s_iLastTP != (int)bThirdPerson || s_iLastSnap != iSnapCover
                    || s_iLastPred != iPredCover)) {
                s_iLastTP   = (int)bThirdPerson;
                s_iLastSnap = iSnapCover;
                s_iLastPred = iPredCover;
                cgi.Printf("^~^~^ GUNVIS t=%d LOCKSTEP 3p=%d snapCover=%d predCover=%d "
                           "agree=%d adsFP=%d snapFlags=0x%x predFlags=0x%x\n",
                           cg.time, (int)bThirdPerson, iSnapCover, iPredCover,
                           (iSnapCover == iPredCover) ? 1 : 0,
                           CG_AdsForceFirstPerson() ? 1 : 0,
                           cg.snap->ps.pm_flags, cg.predicted_player_state.pm_flags);
            }
        }
    }

    if ((cg.snap->ps.pm_flags & PMF_INTERMISSION) && s1->number == cg.snap->ps.clientNum && !bThirdPerson) {
        // Don't render the first-person model during intermission
        return;
    }

    memset(&model, 0, sizeof(model));

    if (cent->interpolate) {
        sNext = &cent->nextState;
    }

    // add loop sound only if it is not attached, and never another player's private 2D one -
    // see CG_LoopSoundIsForeignLocal (cg_ents.c). This is the site the Omaha heartbeat runs
    // through: the body is hidden for the whole beat, and that is fine, because the RF_DONTDRAW
    // gate is further down at the R_AddRefEntityToScene call - a hidden entity still sounds.
    if (s1->loopSound && (s1->parent == ENTITYNUM_NONE) && !CG_LoopSoundIsForeignLocal(s1)) {
        cgi.S_AddLoopingSound(
            cent->lerpOrigin,
            vec3_origin,
            cgs.sound_precache[s1->loopSound],
            s1->loopSoundVolume,
            s1->loopSoundMinDist,
            s1->loopSoundMaxDist,
            CG_HZM_AircraftPitch(cent, s1->loopSoundPitch), // HZM coop [aircraft] Doppler
            s1->loopSoundFlags & ~LOOPSOUND_FLAG_HZM_AIRCRAFT
        );
    }

    if (cent->tikiLoopSound && (s1->parent == ENTITYNUM_NONE)) {
        cgi.S_AddLoopingSound(
            cent->lerpOrigin,
            vec3_origin,
            cent->tikiLoopSound,
            cent->tikiLoopSoundVolume,
            cent->tikiLoopSoundMinDist,
            cent->tikiLoopSoundMaxDist,
            cent->tikiLoopSoundPitch,
            cent->tikiLoopSoundFlags
        );
    }

    if (s1->renderfx & RF_SKYORIGIN) {
        AnglesToAxis(cent->lerpAngles, cg.sky_axis);
        VectorCopy(cent->lerpOrigin, cg.sky_origin);
    }

    // if set to invisible, skip
    if (!s1->modelindex) {
        return;
    }

    // set the entity number
    model.entityNumber = s1->number;

    // take the results of CL_InterpolateEntities
    VectorCopy(cent->lerpOrigin, model.origin);
    VectorCopy(cent->lerpOrigin, model.oldorigin);

    IntegerToBoundingBox(s1->solid, vMins, vMaxs);
    // calculate the light origin
    VectorAdd(vMins, vMaxs, vTmp);
    VectorMA(model.origin, 0.5, vTmp, model.lightingOrigin);
    // HZM coop [dismember-51] a severed limb piece is the whole body model posed so only the limb shows; its origin
    // is the hidden body's root (often under the floor or in rubble), and it is SOLID_NOT so s.solid gives no box:
    // the light grid was sampled there and the piece drew pure black. The game sends the piece's own lighting point
    // in origin2 (s.surfaces[30] bit 0 = KEEP piece).
    if ((s1->surfaces[30] & 0x01) && (s1->origin2[0] != 0 || s1->origin2[1] != 0 || s1->origin2[2] != 0)) {
        VectorCopy(s1->origin2, model.lightingOrigin);
        model.renderfx |= RF_LIGHTING_ORIGIN;
    }
    // HZM coop [dismember-66, user rule "realistic, never through the map"] a corpse or a severed piece resting on a
    // nodraw clip slab that lies UNDER the drawn terrain (m5l1a rubble banks: the collision skips those terrain squares
    // and the slab is ~20 u lower) drew sunk into the ground: the corpse a black smudge, the piece gone. Draw it on the
    // drawn surface instead: lift by up to 32 u to the terrain height at its rest point. The server rest point is kept.
    {
        static cvar_t *pDbg0 = NULL;
        static int     s_seen0[MAX_GENTITIES];
        if (!pDbg0) {
            pDbg0 = cgi.Cvar_Get("cg_hzmPieceDbg", "0", 0);
        }
        if (pDbg0->integer && s1->number >= MAX_CLIENTS && s_seen0[s1->number] != 1 + cg.time / 3000
            && (s1->surfaces[30] || s1->origin2[0] != 0)) {
            s_seen0[s1->number] = 1 + cg.time / 3000;
            cgi.Printf("PIECEDBG0 ent=%d et=%d s30=%x o2=(%.0f %.0f %.0f) fx=%x\n", s1->number, s1->eType, s1->surfaces[30],
                       s1->origin2[0], s1->origin2[1], s1->origin2[2], s1->eFlags);
        }
    }
    if ((s1->eFlags & EF_DEAD) || (s1->surfaces[30] & 0x01)) {
        float lift = CG_DrawnTerrainLift(s1, model.origin);
        {
            static cvar_t *pDbg = NULL;
            if (!pDbg) {
                pDbg = cgi.Cvar_Get("cg_hzmPieceDbg", "0", 0);
            }
            static int s_seen[MAX_GENTITIES];
            if (pDbg->integer && s_seen[s1->number] != 1 + cg.time / 3000) {
                s_seen[s1->number] = 1 + cg.time / 3000;
                cgi.Printf("PIECEDBG s30=%x ent=%d org=(%.0f %.0f %.0f) o2=(%.0f %.0f %.0f) lift=%.1f fx=%x rfx=%x hide=%d\n", s1->surfaces[30], s1->number,
                           model.origin[0], model.origin[1], model.origin[2], s1->origin2[0], s1->origin2[1], s1->origin2[2],
                           lift, s1->eFlags, model.renderfx, model.hModel == 0);
            }
        }
        if (lift > 0) {
            model.origin[2] += lift;
            model.oldorigin[2] += lift;
            model.lightingOrigin[2] += lift;
        }
    }
    // HZM [omahawater, phase 2] THE DEAD IN OMAHA'S SURF. A man killed in the water came to rest on the sea bed, up to 56 u
    // under a surface that is no longer glass (the gl2 beach water is opaque offshore): out of sight. The dead float: a few
    // seconds after the kill the body comes up to lie awash, and rises and falls with the 6.25 s swell, its phase running
    // shoreward like the waves. Drawn only, like the terrain lift above: the server rest point is kept. Only with the
    // reworked Omaha water (gl2, r_hzmWaterOmaha / r_hzmWaterSurf not 0), so the shipped look keeps its bodies on the bed.
    // cg_hzmSurfBodies 0 = off.
    {
    static int s_deadT[MAX_GENTITIES];     // cg.time an entity was first seen dead, 0 while it lives
    if (s1->number >= 0 && s1->number < MAX_GENTITIES && !(s1->eFlags & EF_DEAD)) {
        s_deadT[s1->number] = 0;
    } else if (s1->number >= 0 && s1->number < MAX_GENTITIES && strstr(cgs.mapname, "m3l1a")) {
        static cvar_t *pOn = NULL, *pRen, *pOm, *pSf;
        if (!pOn) {
            pOn  = cgi.Cvar_Get("cg_hzmSurfBodies", "1", 0);
            pRen = cgi.Cvar_Get("cl_renderer", "", 0);
            pOm  = cgi.Cvar_Get("r_hzmWaterOmaha", "-1", 0);
            pSf  = cgi.Cvar_Get("r_hzmWaterSurf", "-1", 0);
        }
        if (s_deadT[s1->number] <= 0 || cg.time < s_deadT[s1->number] || cg.time - s_deadT[s1->number] > 600000) {
            s_deadT[s1->number] = cg.time;
        }
        // a man killed in the water bleeds into it: a cloud starts where he fell and is fed for 20 s (the water pass
        // spreads it, drifts it and thins it: tr_hzm_water.c HZM_WaterBloodAdd; it takes only hits at the beach water).
        // However he died - most of Omaha's dead are scripted kills that send no flesh impact.
        {
            float by  = model.origin[1];
            float bwz = (by <= -2160.0f) ? -520.0f : -520.0f + 41.0f * (by + 2160.0f) / 1392.0f;
            float bd  = bwz - model.origin[2];
            int   a1  = (cg.time - s_deadT[s1->number]) / 4000;
            int   a0  = (cg.time - cg.frametime - s_deadT[s1->number]) / 4000;
            // [2026-12-21] sent from the body's chest, not its origin, once the pose is set (below, before the model is
            // added): the death animation lays a man down up to a body length and a half from where he stood, and the
            // cloud lay that far beside him. After the 20 s of bleeding the cloud is held on the body for another
            // 36 s (kind 3: no more blood, the cloud's centre is pulled to him), or the 1.4 u/s drift carried it off.
            if (bd > -8.0f && bd < 90.0f && a1 <= 14 && (a1 != a0 || s_deadT[s1->number] == cg.time)) {
                hzmBleedKind = a1 <= 5 ? 2 : 3;
                hzmBleedZ    = bwz;
            }
        }
        if (pOn->integer && pOm->integer != 0 && pSf->integer != 0 && strstr(pRen->string, "opengl2")
            && model.origin[1] > -7000.0f && model.origin[1] < -900.0f) {
            float y   = model.origin[1];
            float wz  = (y <= -2160.0f) ? -520.0f : -520.0f + 41.0f * (y + 2160.0f) / 1392.0f;
            float d   = wz - model.origin[2];
            float age = (cg.time - s_deadT[s1->number]) * 0.001f;
            if (d > 14.0f && d < 80.0f && age > 2.5f && !(CG_HzmSwellOn(NULL) && ((s1->surfaces[30] & 0x01) || CG_HzmInHull(model.origin)))) {
                float k  = (age - 2.5f) / 4.0f;
                float up;
                k  = k > 1.0f ? 1.0f : k;
                k  = k * k * (3.0f - 2.0f * k);
                up = (d - 11.0f) * k + 2.6f * k * (float)sin(6.2831853 * (cg.time / 6250.0 - (double)y / 1900.0) + s1->number * 0.7);
                if (CG_HzmSwellOn(NULL)) {
                    // the swell has real height: the body lies awash on that surface, not on a swell of its own
                    float sg = k * CG_HzmBodySurge(model.origin[0], y, d);     // and is carried forward and back with it

                    up = (d - 11.0f) * k + k * CG_HzmSwellEta(model.origin[0], y + sg);
                    model.origin[1] += sg;
                    model.oldorigin[1] += sg;
                    model.lightingOrigin[1] += sg;
                }
                model.origin[2] += up;
                model.oldorigin[2] += up;
                model.lightingOrigin[2] += up;
            }
        }
    }
    }
    // HZM [omahawater 2026-12-22] THE RIDE: a living man standing in deep enough water is drawn up with the crest that
    // passes him (cg_view.c CG_HzmSwellRide; drawn only). Players and soldiers; not what is bound to something (a man in
    // a boat, a gunner), and whatever he carries follows him (attachments are placed from the drawn parent).
    // A man who dies on a crest sinks back with it instead of dropping in one frame (the lift eases out).
    if (s1->number == cg.snap->ps.clientNum) {
        cg_hzmOwnLift = 0.0f;
    }
    if (s1->number >= 0 && s1->number < MAX_GENTITIES && s1->parent == ENTITYNUM_NONE
        && (s1->eType == ET_PLAYER || s1->eType == ET_MODELANIM || s1->eType == ET_MODELANIM_SKEL) && CG_HzmSwellOn(NULL)) {
        qboolean man = (s1->eType == ET_PLAYER) ? qtrue : qfalse;

        if (!man && s1->modelindex > 0) {
            dtiki_t *tk = cgi.R_Model_GetHandle(cgs.model_draw[s1->modelindex]);
            man = (tk && tk->name && strstr(tk->name, "models/human/")) ? qtrue : qfalse;
        }
        if (man) {
            float up = CG_HzmSwellRide(s1->number, model.origin, (s1->eFlags & EF_DEAD) ? qfalse : qtrue, model.origin[2] + 94.0f);
            if (s1->number == cg.snap->ps.clientNum) {
                cg_hzmOwnLift = up;     // CG_OffsetFirstPersonView puts his eye there too
            }
            if (s1->eType == ET_PLAYER && s1->number != cg.snap->ps.clientNum) {
                // cg_hzmSwellDbg: how high the other players are drawn on this machine
                static cvar_t *pMan = NULL;
                static int     s_manNext[MAX_CLIENTS];

                if (!pMan) {
                    pMan = cgi.Cvar_Get("cg_hzmSwellDbg", "0", 0);
                }
                if (pMan->integer && s1->number < MAX_CLIENTS && (cg.time >= s_manNext[s1->number] || cg.time < s_manNext[s1->number] - 1000)) {
                    s_manNext[s1->number] = cg.time - cg.time % 100 + 100;
                    cgi.Printf("^~^~^ SWELLMAN t=%d ent %d at %.0f %.0f feet %.1f eta %.2f lift %.2f\n", cg.time, s1->number, model.origin[0], model.origin[1],
                               model.origin[2], CG_HzmSwellEta(model.origin[0], model.origin[1]), up);
                }
            }
            if (up > 0.0f) {
                model.origin[2] += up;
                model.oldorigin[2] += up;
                model.lightingOrigin[2] += up;
            }
        }
    }
    // calculate the radius
    VectorSubtract(vMins, vMaxs, vTmp);
    model.radius = VectorLength(vTmp) * 0.5;

    // HZM coop - demo editor: under the free camera the recorded player is a body like any other, so his
    // bone controllers (head / torso aim) are slerped between snapshots too; the raw ones step at the
    // snapshot rate when you watch him from outside.
    if (s1->number == cg.snap->ps.clientNum && !CG_DemoCamActive()) {
        if (!bThirdPerson) {
            PmoveAdjustAngleSettings_Client(
                cg.refdefViewAngles, cent->lerpAngles, &cg.predicted_player_state, &cent->currentState
            );
        }

        model.bone_quat = s1->bone_quat;
        model.bone_tag  = s1->bone_tag;
    } else {
        for (i = 0; i < NUM_BONE_CONTROLLERS; i++) {
            if (s1->bone_tag[i] >= 0) {
                if ((cent->interpolate) && (cent->nextState.bone_tag[i] == s1->bone_tag[i])) {
                    SlerpQuaternion(
                        s1->bone_quat[i], cent->nextState.bone_quat[i], cg.frameInterpolation, cent->bone_quat[i]
                    );
                } else {
                    cent->bone_quat[i][0] = s1->bone_quat[i][0];
                    cent->bone_quat[i][1] = s1->bone_quat[i][1];
                    cent->bone_quat[i][2] = s1->bone_quat[i][2];
                    cent->bone_quat[i][3] = s1->bone_quat[i][3];
                }
            }
        }

        model.bone_quat = cent->bone_quat;
        model.bone_tag  = s1->bone_tag;
    }

    // convert angles to axis
    AnglesToAxis(cent->lerpAngles, model.axis);

    // HZM [omahawater 2026-12-22] a landing craft on the sand, whatever is aboard her, and light things afloat are drawn
    // where the swell has them (cg_hzmfloat.c). The emitters below take the entity's own place: they get the same shift.
    VectorClear(hzmPoseShift);
    if (CG_HzmSwellOn(NULL)) {
        vec3_t was;

        VectorCopy(model.origin, was);
        if (CG_HzmFloatPose(cent, &model)) {
            VectorSubtract(model.origin, was, hzmPoseShift);
        }
    }

    // copy shader specific data
    if (s1->shader_data[0]) {
        model.shader_data[0] = s1->shader_data[0];
    } else {
        model.shader_data[0] = s1->tag_num;
    }

    if (s1->shader_data[1]) {
        model.shader_data[1] = s1->shader_data[1];
    } else {
        model.shader_data[1] = s1->skinNum;
    }

    if (bDoShaderTime) {
        if (cent->interpolate) {
            model.shaderTime =
                s1->shader_time + (sNext->shader_time - s1->shader_time) * cg.frameInterpolation + cg.time / 1000.0;
        } else {
            model.shaderTime = cg.time / 1000.0 + s1->shader_time;
        }
    }

    // Interpolated state variables
    if (cent->interpolate) {
        model.scale = s1->scale + cg.frameInterpolation * (cent->nextState.scale - s1->scale);
    } else {
        model.scale = s1->scale;
    }

    model.hOldModel = 0;
    model.tiki      = cgi.R_Model_GetHandle(cgs.model_draw[s1->modelindex]);

    if (s1->number != cg.snap->ps.clientNum && (s1->eType == ET_PLAYER || (s1->eFlags & EF_DEAD))) {
        if (cg_forceModel->integer && cg_forceModelAllowed) {
            //CG_UpdateForceModels();

            if (s1->eFlags & EF_AXIS) {
                model.hModel = cg.hAxisPlayerModelHandle;
                model.tiki   = cg.pAxisPlayerModel;
            } else {
                model.hModel = cg.hAlliedPlayerModelHandle;
                model.tiki   = cg.pAlliedPlayerModel;
            }

            if (model.hModel && model.tiki) {
                model.hOldModel = cgs.model_draw[s1->modelindex];
            } else {
                // fallback to non-forced model
                model.tiki   = cgi.R_Model_GetHandle(cgs.model_draw[s1->modelindex]);
                model.hModel = cgs.model_draw[s1->modelindex];
            }
        } else {
            model.hModel = cgs.model_draw[s1->modelindex];
        }

        if (!model.hModel || !model.tiki) {
            // Use a model in case it still doesn't exist
            if (s1->eFlags & EF_AXIS) {
                model.hModel = cgi.R_RegisterModel(CG_GetPlayerModelTiki(dm_playergermanmodel->resetString));
            } else {
                model.hModel = cgi.R_RegisterModel(CG_GetPlayerModelTiki(dm_playermodel->resetString));
            }
            model.tiki      = cgi.R_Model_GetHandle(model.hModel);
            model.hOldModel = cgs.model_draw[s1->modelindex];
        }
    } else {
        model.hModel = cgs.model_draw[s1->modelindex];
    }

    if (!model.tiki) {
        // still no model
        return;
    }

    // set skin
    model.skinNum = s1->skinNum;
    model.renderfx |= s1->renderfx;
    cgi.TIKI_SetEyeTargetPos(model.tiki, model.entityNumber, s1->eyeVector);

    CG_InterpolateAnimParms(s1, sNext, &model);
    // HZM coop [revolver chambers 2026-10-13] ANOTHER PLAYER'S GUN. Only the local player's held gun counted its
    // coop_round<N> heads (below); every other one drew all six at all times, also through that player's whole
    // one-by-one reload. Another client is not told the clip count, but it sees the rows the gun plays, so the count
    // is taken from them: outside a reload all heads (as the local gun); in `reload` all until the cases are dumped
    // (0.70 s), then none; in `reload_single` one more each time the loop restarts (latched like the local gun);
    // in `reload_end` the loops that were played. A reload with rounds left reads low by those rounds while it
    // lasts. coop_vmRoundOthers 0 = all six as before, 2 = print; coop_vmRoundSurfaces 2 = TEST, the local gun is
    // driven by this estimate too (what another player sees of it). Inert without a coop_round1 surface.
    if (model.tiki && cg.snap && s1->parent != ENTITYNUM_NONE) {
        static cvar_t *pRnd = NULL, *pOth = NULL;
        if (!pRnd) {
            pRnd = cgi.Cvar_Get("coop_vmRoundSurfaces", "1", 0);
            pOth = cgi.Cvar_Get("coop_vmRoundOthers", "1", 0);
        }
        if (pRnd->integer && pOth->integer && (s1->parent != cg.snap->ps.clientNum || pRnd->integer == 2)
            && cgi.Surface_NameToNum(model.tiki, "coop_round1") >= 0) {
            static struct {
                int   ent, seen, est, shown, printed;
                float loopT;
            } s_o[4];
            static const char *const s_oAnim[3] = {"reload", "reload_single", "reload_end"};
            int      iA[3], n, q, slot = -1, oldest = 0, show;
            float    tOpen = -1.0f, tLoop = -1.0f;
            qboolean bEnd = qfalse;
            for (q = 0; q < 3; q++) {
                iA[q] = cgi.Anim_NumForName(model.tiki, s_oAnim[q]);
            }
            for (n = 0; n < MAX_FRAMEINFOS; n++) {
                if (!model.frameInfo[n].weight || model.frameInfo[n].index < 0) {
                    continue;
                }
                if (model.frameInfo[n].index == iA[0]) {
                    tOpen = model.frameInfo[n].time;
                } else if (model.frameInfo[n].index == iA[1]) {
                    tLoop = model.frameInfo[n].time;
                } else if (model.frameInfo[n].index == iA[2]) {
                    bEnd = qtrue;
                }
            }
            for (n = 0; n < 4; n++) {
                if (s_o[n].ent == s1->number + 1) {
                    slot = n;
                }
                if (s_o[n].seen < s_o[oldest].seen) {
                    oldest = n;
                }
            }
            if (slot < 0 || cg.time - s_o[slot].seen > 500 || cg.time < s_o[slot].seen) {
                if (slot < 0) {
                    slot = oldest;
                }
                s_o[slot].ent     = s1->number + 1;
                s_o[slot].est     = 0;
                s_o[slot].shown   = 0;
                s_o[slot].loopT   = -1.0f;
                s_o[slot].printed = -2;
            }
            s_o[slot].seen = cg.time;
            if (tLoop >= 0.0f) {
                if (s_o[slot].loopT < 0.0f) {
                    s_o[slot].shown = s_o[slot].est; // the loop starts
                } else if (tLoop < s_o[slot].loopT - 0.1f) {
                    s_o[slot].est++; // it restarts: the round seated in the pass that just ended counts now
                    s_o[slot].shown = s_o[slot].est;
                }
                s_o[slot].loopT = tLoop;
                show            = s_o[slot].shown;
            } else if (bEnd) {
                if (s_o[slot].loopT >= 0.0f) {
                    s_o[slot].est++; // the last pass's round
                    s_o[slot].loopT = -1.0f;
                }
                show = s_o[slot].est;
            } else if (tOpen >= 0.0f) {
                s_o[slot].est   = 0;
                s_o[slot].loopT = -1.0f;
                show            = tOpen < 0.70f ? 99 : 0;
            } else {
                s_o[slot].est   = 0;
                s_o[slot].loopT = -1.0f;
                show            = 99;
            }
            if (pOth->integer == 2 && show != s_o[slot].printed) {
                cgi.Printf("^~^~^ ROUNDOTHER ent %d parent %d show %d (open %.2f loop %.2f end %d) t %d\n", s1->number, s1->parent,
                           show, tOpen, tLoop, (int)bEnd, cg.time);
                s_o[slot].printed = show;
            }
            s_coopRoundShow = show;
            s_coopRoundEnt  = s1->number;
        }
    }
    // HZM coop [aimed reload 2026-10-12] THE GUN'S OWN ANIMATION IN AN AIMED RELOAD (user: "functioning slides,
    // bolts"; "on a reload with a round chambered there is no slide action"). The retail gun clips snap the slide /
    // bolt back on the first frame of EVERY reload. When the local player's held gun starts its `reload` while
    // aiming, it shows `reload_ads_loaded` (rounds still in the gun: the action does not move) or
    // `reload_ads_empty` (locked back from the first frame, runs forward when released) instead, if its tik has
    // them. Decided HERE on the first frame `reload` shows, so that frame's entry commands (the sound) are already
    // the shown animation's. Same length as `reload`; the server still runs `reload` (surface / ammo commands).
    // Client-only, display only. Matches the view-model code's choice of the hands' `_ads` clip (same inputs).
    // HZM coop [other players' gun anims 2026-10-19] ANOTHER player's gun: fire / reload played locally (see CG_CoopNoteOtherShot).
    // coop_vmAdsOthers 0 = off, 2 = print the aim changes.
    if (model.tiki && cg.snap && s1->parent != ENTITYNUM_NONE && s1->parent < MAX_CLIENTS && s1->parent != cg.snap->ps.clientNum) {
        static cvar_t *pAdsOthers = NULL;
        static int     s_lastAim[MAX_CLIENTS];
        if (!pAdsOthers) {
            pAdsOthers = cgi.Cvar_Get("coop_vmAdsOthers", "1", 0);
        }
        if (pAdsOthers->integer) {
            int      pl   = s1->parent;
            qboolean bHeld = qfalse; // only the gun in his HAND (tag_weapon_*), not the ones slung / holstered
            qboolean bAim;
            {
                dtiki_t *pPt = cg_entities[pl].currentState.modelindex > 0 ? cgi.R_Model_GetHandle(cgs.model_draw[cg_entities[pl].currentState.modelindex]) : NULL;
                const char *szHT = pPt ? cgi.Tag_NameForNum(pPt, s1->tag_num & TAG_MASK) : NULL;
                bHeld = (szHT && strstr(szHT, "weapon")) ? qtrue : qfalse;
            }
            if (!bHeld) {
                goto coopOthersDone;
            }
            bAim = CoopPlayerEntAimed(pl);
            qboolean bRel = CoopPlayerEntReloading(pl);
            int      iOver = -1;
            float    tOver = 0.0f;

            if (pAdsOthers->integer > 1 && s_lastAim[pl] != (int)bAim + 1) {
                s_lastAim[pl] = (int)bAim + 1;
                cgi.Printf("^~^~^ ADSOTHER player=%d aimed=%d gun=%s\n", pl, (int)bAim, cgi.TIKI_Name(model.tiki));
            }
            if (bRel && !s_otherRelWas[pl]) {
                s_otherRelT[pl] = cg.time;
            }
            s_otherRelWas[pl] = bRel;
            if (bRel) {
                int iR = cgi.Anim_NumForName(model.tiki, (bAim && cgi.Anim_NumForName(model.tiki, "reload_ads_loaded") != -1) ? "reload_ads_loaded" : "reload");
                if (iR != -1) {
                    float el = (cg.time - s_otherRelT[pl]) / 1000.0f;
                    if (el >= 0.0f && el < cgi.Anim_Time(model.tiki, iR)) {
                        iOver = iR;
                        tOver = el;
                    }
                }
            } else if (cg.time - s_otherShotT[pl] >= 0 && cg.time - s_otherShotT[pl] < 3000) {
                int iF = cgi.Anim_NumForName(model.tiki, (bAim && cgi.Anim_NumForName(model.tiki, "fire_ads") != -1) ? "fire_ads" : "fire");
                if (iF != -1) {
                    float el = (cg.time - s_otherShotT[pl]) / 1000.0f;
                    if (el < cgi.Anim_Time(model.tiki, iF)) {
                        iOver = iF;
                        tOver = el;
                    }
                }
            }
            if (iOver != -1) {
                int kk;
                for (kk = 1; kk < MAX_FRAMEINFOS; kk++) {
                    model.frameInfo[kk].weight = 0.0f;
                }
                model.frameInfo[0].index  = iOver;
                model.frameInfo[0].time   = tOver;
                model.frameInfo[0].weight = 1.0f;
                if (pAdsOthers->integer > 1) {
                    static int s_pt = 0;
                    if (cg.time - s_pt > 100) {
                        s_pt = cg.time;
                        cgi.Printf("^~^~^ ADSOTHER play player=%d %s t=%.3f aimed=%d gun=%s\n", pl, cgi.Anim_NameForNum(model.tiki, iOver), tOver,
                                   (int)bAim, cgi.TIKI_Name(model.tiki));
                    }
                }
            }
coopOthersDone:;
        }
    }
    if (model.tiki && cg.snap && s1->parent == cg.snap->ps.clientNum && s1->parent != ENTITYNUM_NONE) {
        static cvar_t *pAimedGun  = NULL;
        static int     s_lastEnt  = -1;
        static int     s_lastSeen = 0;
        static int     s_choice   = 0; // 0 none, 1 aimed loaded, 2 aimed empty, 3 hip empty
        int            iRel, iSwap, k;
        qboolean       bPlaying = qfalse;
        if (!pAimedGun) {
            pAimedGun = cgi.Cvar_Get("coop_vmAimedReloadGun", "1", 0);
        }
        // HZM coop [server probe 2026-10-13] coop_vmSrvProbe 1 (default 0, test harness only): what the SERVER says
        // about the local player's guns, stamped with the snapshot's server time - one `ps` line per snapshot in
        // which the clip / reserve ammo / hands' animation id changed, one `went` line per snapshot in which a weapon
        // entity's own newest animation changed or restarted. Read from the snapshot before any client swap: the
        // dedicated-server timing comparison (bug-3736).
        {
            static cvar_t *pProbe = NULL;
            static int     s_pT = 0, s_pClip = -999, s_pAmmo = -999, s_pVma = -999, s_pChg = -999;
            static int     s_wEnt[16], s_wAnim[16], s_wT[16], s_wNext = 0;
            static float   s_wAnimT[16];
            if (!pProbe) {
                pProbe = cgi.Cvar_Get("coop_vmSrvProbe", "0", 0);
            }
            if (pProbe->integer) {
                int   kk, w = -1, best = -1;
                float bt = 9999.0f;
                if (cg.snap->serverTime != s_pT) {
                    if (cg.snap->ps.stats[STAT_CLIPAMMO] != s_pClip || cg.snap->ps.stats[STAT_AMMO] != s_pAmmo
                        || cg.snap->ps.iViewModelAnim != s_pVma || cg.snap->ps.iViewModelAnimChanged != s_pChg) {
                        cgi.Printf("SRVPROBE st %d ps clip %d ammo %d vma %d chg %d\n", cg.snap->serverTime,
                                   cg.snap->ps.stats[STAT_CLIPAMMO], cg.snap->ps.stats[STAT_AMMO],
                                   cg.snap->ps.iViewModelAnim, cg.snap->ps.iViewModelAnimChanged);
                    }
                    s_pT    = cg.snap->serverTime;
                    s_pClip = cg.snap->ps.stats[STAT_CLIPAMMO];
                    s_pAmmo = cg.snap->ps.stats[STAT_AMMO];
                    s_pVma  = cg.snap->ps.iViewModelAnim;
                    s_pChg  = cg.snap->ps.iViewModelAnimChanged;
                }
                for (kk = 0; kk < 16; kk++) {
                    if (s_wEnt[kk] == s1->number) {
                        w = kk;
                    }
                }
                if (w < 0) {
                    w           = s_wNext;
                    s_wNext     = (s_wNext + 1) % 16;
                    s_wEnt[w]   = s1->number;
                    s_wAnim[w]  = -999;
                    s_wT[w]     = 0;
                    s_wAnimT[w] = 0.0f;
                }
                if (cg.snap->serverTime != s_wT[w]) {
                    for (kk = 0; kk < MAX_FRAMEINFOS; kk++) {
                        if (s1->frameInfo[kk].weight && s1->frameInfo[kk].time < bt) {
                            bt   = s1->frameInfo[kk].time;
                            best = s1->frameInfo[kk].index;
                        }
                    }
                    if (best != s_wAnim[w] || bt < s_wAnimT[w]) {
                        cgi.Printf("SRVPROBE st %d went %d wanim %s t %.3f\n", cg.snap->serverTime, s1->number,
                                   best >= 0 ? cgi.Anim_NameForNum(model.tiki, best) : "-", bt);
                    }
                    s_wT[w]     = cg.snap->serverTime;
                    s_wAnim[w]  = best;
                    s_wAnimT[w] = bt;
                }
            }
        }
        // HZM coop [revolver chambers 2026-10-12] ONE HEAD PER CHAMBER (S&W M10; any gun whose mesh has surfaces
        // coop_round1..N): the local player's held gun draws coop_round<N> iff N <= rounds in the gun. Outside a
        // reload every head is drawn (a fired case looks like a live round from behind). In the reload: an EMPTIED
        // gun keeps all of them until its cases are dumped (0.70 s into the opening clip = the tik's dump frame),
        // then the count is the clip's; in the one-round loop the count is LATCHED and taken again when the loop
        // restarts - the gun's loop clip turns the cylinder one chamber over its last frames, so the new head
        // appears once its chamber has left the feed position, and the pattern is continuous across the restart.
        // Client-only, first-person and local third-person only. coop_vmRoundSurfaces 0 = draw them all.
        {
            static cvar_t *pRounds   = NULL;
            static int     s_rndEnt  = -1, s_rndShown = 0, s_rndSeen = 0;
            static float   s_rndLoopT = -1.0f;
            int            sn1;
            if (!pRounds) {
                pRounds = cgi.Cvar_Get("coop_vmRoundSurfaces", "1", 0);
            }
            // 2 = TEST: the local gun is driven by the other-player estimate above (pistol lane 2026-10-13)
            sn1 = (pRounds->integer && pRounds->integer != 2) ? cgi.Surface_NameToNum(model.tiki, "coop_round1") : -1;
            if (sn1 >= 0) {
                static const char *const s_rndAnim[7] = {"reload", "reload_ads_loaded", "reload_ads_empty", "reload_single",
                                                         "reload_single_ads", "reload_end", "reload_end_ads"};
                int   iA[7], n, q, clip = cg.snap->ps.stats[STAT_CLIPAMMO], show;
                float tOpen = -1.0f, tLoop = -1.0f;
                qboolean bEnd = qfalse;
                for (q = 0; q < 7; q++) {
                    iA[q] = cgi.Anim_NumForName(model.tiki, s_rndAnim[q]);
                }
                for (n = 0; n < MAX_FRAMEINFOS; n++) {
                    if (!model.frameInfo[n].weight || model.frameInfo[n].index < 0) {
                        continue;
                    }
                    for (q = 0; q < 7; q++) {
                        if (model.frameInfo[n].index != iA[q]) {
                            continue;
                        }
                        if (q < 3) {
                            tOpen = model.frameInfo[n].time;
                        } else if (q < 5) {
                            tLoop = model.frameInfo[n].time;
                        } else {
                            bEnd = qtrue;
                        }
                    }
                }
                if (s_rndEnt != s1->number || cg.time - s_rndSeen > 500 || cg.time < s_rndSeen) {
                    s_rndShown = clip;
                    s_rndLoopT = -1.0f;
                }
                s_rndEnt  = s1->number;
                s_rndSeen = cg.time;
                if (tLoop >= 0.0f) {
                    if (s_rndLoopT < 0.0f || tLoop < s_rndLoopT - 0.1f) {
                        s_rndShown = clip; // the loop starts / restarts: the round seated last time counts now
                    }
                    s_rndLoopT = tLoop;
                    show       = s_rndShown;
                } else {
                    s_rndLoopT = -1.0f;
                    s_rndShown = clip;
                    if (tOpen >= 0.0f) {
                        show = (clip == 0 && tOpen < 0.70f) ? 99 : clip;
                    } else {
                        show = bEnd ? clip : 99;
                    }
                }
                // applied further down, AFTER model.surfaces is copied from the entity state (it would be overwritten here)
                s_coopRoundShow = show;
                s_coopRoundEnt  = s1->number;
            }
        }
        iRel = pAimedGun->integer ? cgi.Anim_NumForName(model.tiki, "reload") : -1;
        // HZM coop [stress reload 2026-10-25] the server plays `reload_s` / `reload_m` for a stressed / fumbled reload
        // (Weapon::StartReloading): from here on that row stands where `reload` stands, and the client clips below
        // are the variant's (`reload_empty_s` ...) - see CoopVarRow.
        s_coopRowVar = 0;
        if (pAimedGun->integer) {
            int iVs = cgi.Anim_NumForName(model.tiki, "reload_s"), iVm = cgi.Anim_NumForName(model.tiki, "reload_m");
            for (k = 0; k < MAX_FRAMEINFOS; k++) {
                if (!model.frameInfo[k].weight) {
                    continue;
                }
                if (iVs != -1 && model.frameInfo[k].index == iVs) {
                    iRel = iVs;
                    s_coopRowVar = 1;
                    break;
                }
                if (iVm != -1 && model.frameInfo[k].index == iVm) {
                    iRel = iVm;
                    s_coopRowVar = 2;
                    break;
                }
            }
        }
        for (k = 0; k < MAX_FRAMEINFOS && iRel != -1; k++) {
            if (model.frameInfo[k].weight && model.frameInfo[k].index == iRel) {
                bPlaying = qtrue;
            }
        }
        // HZM coop [aimed per-shot cycle 2026-10-12] the same for `fire` -> `fire_ads` (a hand-cycled gun: the slide
        // is racked after the shot) while aiming with rounds left; the last round leaves the slide to idle_empty
        {
            static int s_fireEnt = -1, s_fireSeen = 0, s_fireChoice = 0;
            int        iFire = pAimedGun->integer ? cgi.Anim_NumForName(model.tiki, "fire") : -1;
            qboolean   bFire  = qfalse;
            float      fFireT = 999.0f; // the newest fire animation's time: small = a shot has just started
            int        iFireSlot = -1;
            for (k = 0; k < MAX_FRAMEINFOS && iFire != -1; k++) {
                if (model.frameInfo[k].weight && model.frameInfo[k].index == iFire) {
                    bFire = qtrue;
                    if (model.frameInfo[k].time < fFireT) {
                        fFireT    = model.frameInfo[k].time;
                        iFireSlot = k;
                    }
                }
            }
            if (bFire) {
                int iFireAds;
                if (s_fireEnt != s1->number || cg.time - s_fireSeen > 250 || cg.time < s_fireSeen || fFireT < 0.08f) {
                    s_fireChoice = (CG_AimingDownSights() && cg.snap->ps.stats[STAT_CLIPAMMO] > 0) ? 1 : 0;
                    // HZM coop [fire_last 2026-10-13] the shot that empties the gun: `fire_last` when the tik has it (the
                    // action stays open - Luger toggle - instead of shutting until the server's idle_empty)
                    {
                        static cvar_t *pFireLast = NULL;
                        if (!pFireLast) {
                            pFireLast = cgi.Cvar_Get("coop_vmFireLast", "1", 0);
                        }
                        if (pFireLast->integer && cg.snap->ps.stats[STAT_MAXCLIPAMMO] > 0
                            && cg.snap->ps.stats[STAT_CLIPAMMO] == 0 && cgi.Anim_NumForName(model.tiki, "fire_last") != -1) {
                            s_fireChoice = 2;
                        }
                    }
                }
                s_fireEnt  = s1->number;
                s_fireSeen = cg.time;
                iFireAds   = s_fireChoice ? cgi.Anim_NumForName(model.tiki, s_fireChoice == 2 ? "fire_last" : "fire_ads") : -1;
                for (k = 0; k < MAX_FRAMEINFOS && iFireAds != -1; k++) {
                    if (model.frameInfo[k].weight && model.frameInfo[k].index == iFire) {
                        model.frameInfo[k].index = iFireAds;
                    }
                }
                CoopGunLatchSee(s1->number, model.tiki, 2, iFireSlot, iFire, iFireAds, fFireT);
            }
        }
        // HZM coop [aimed revolver close 2026-10-12] the same for `reload_end` -> `reload_end_ads` and `reload_single`
        // -> `reload_single_ads`: an aimed revolver reload works the action LOW, under the centre of the screen, and
        // then comes back up on the sights - the gun's own close has to be over earlier than in the hip clip, and a
        // case thrown for the hip view would fly through the aim. Chosen when the animation (or a new loop of it)
        // starts; same length as the hip clip, the server still runs the hip row.
        {
            // HZM coop [ads rifles 2026-10-12] ...and `rechamber` -> `rechamber_ads` (a bolt rifle's between-shot cycle):
            // with the rifle LOCKED on the sights the retail full stroke brings the bolt to 0.0-0.9 u from the eye (the
            // cocking piece / the handle balloon over the lower middle of the picture); the aimed clip stops the bolt
            // short of the eye. Shown exactly when the HANDS play the aimed bolt clip (CG_VMAdsBoltClip - the hand
            // rides that clip's bolt), decided in the row's first 0.12 s (the bolt does not move before 0.2 s).
            static const char *const s_rows[3][2] = {
                {"reload_end",    "reload_end_ads"   },
                {"reload_single", "reload_single_ads"},
                {"rechamber",     "rechamber_ads"    }
            };
            static int s_rowEnt[3] = {-1, -1, -1}, s_rowSeen[3] = {0, 0, 0}, s_rowChoice[3] = {0, 0, 0};
            int        r;
            for (r = 0; r < 3; r++) {
                int      iRow  = pAimedGun->integer ? cgi.Anim_NumForName(model.tiki, s_rows[r][0]) : -1;
                qboolean bRow  = qfalse;
                float    fRowT = 999.0f;
                int      iRowAds;
                for (k = 0; k < MAX_FRAMEINFOS && iRow != -1; k++) {
                    if (model.frameInfo[k].weight && model.frameInfo[k].index == iRow) {
                        bRow = qtrue;
                        if (model.frameInfo[k].time < fRowT) {
                            fRowT = model.frameInfo[k].time;
                        }
                    }
                }
                if (!bRow) {
                    continue;
                }
                if (s_rowEnt[r] != s1->number || cg.time - s_rowSeen[r] > 250 || cg.time < s_rowSeen[r] || fRowT < 0.05f) {
                    s_rowChoice[r] = (r != 2 && CG_AimingDownSights()) ? 1 : 0;
                }
                if (r == 2 && fRowT < 0.12f && CG_VMAdsBoltClip()) {
                    s_rowChoice[r] = 1;
                }
                s_rowEnt[r]  = s1->number;
                s_rowSeen[r] = cg.time;
                iRowAds      = s_rowChoice[r] ? cgi.Anim_NumForName(model.tiki, s_rows[r][1]) : -1;
                // HZM coop [heavy lane 2026-10-13, shotgun] rounds were left when the reload started: the gun's end
                // row without the pump (and without its sound), hip and aimed alike, when the tik has it
                if (r == 0 && !CG_CoopReloadFromEmpty()) {
                    int iLoaded = cgi.Anim_NumForName(model.tiki, "reload_end_loaded");
                    if (iLoaded != -1) {
                        iRowAds = iLoaded;
                    }
                }
                for (k = 0; k < MAX_FRAMEINFOS && iRowAds != -1; k++) {
                    if (model.frameInfo[k].weight && model.frameInfo[k].index == iRow) {
                        model.frameInfo[k].index = iRowAds;
                    }
                }
            }
        }
        if (bPlaying) {
            if (s_lastEnt != s1->number || cg.time - s_lastSeen > 250 || cg.time < s_lastSeen) {
                // a new reload of this gun: choose once
                s_choice = 0;
                if (cg.snap->ps.stats[STAT_MAXCLIPAMMO] > 0) {
                    qboolean bEmpty = (cg.snap->ps.stats[STAT_CLIPAMMO] == 0) ? qtrue : qfalse;
                    if (CG_AimingDownSights()) {
                        s_choice = bEmpty ? 2 : 1;
                    } else if (bEmpty) {
                        s_choice = 3; // hip, empty: `reload_empty` (guns whose retail reload has no slide channel)
                    }
                }
            }
            s_lastEnt  = s1->number;
            s_lastSeen = cg.time;
            iSwap      = s_choice ? CoopVarRow(model.tiki, s_choice == 2 ? "reload_ads_empty"
                                                                        : (s_choice == 3 ? "reload_empty" : "reload_ads_loaded"), s_coopRowVar)
                                  : -1;
            {
                int   iRelSlot = -1;
                float fRelT    = 999.0f;
                for (k = 0; k < MAX_FRAMEINFOS; k++) {
                    if (model.frameInfo[k].weight && model.frameInfo[k].index == iRel
                        && model.frameInfo[k].time < fRelT) {
                        fRelT    = model.frameInfo[k].time;
                        iRelSlot = k;
                    }
                }
                for (k = 0; k < MAX_FRAMEINFOS && iSwap != -1; k++) {
                    if (model.frameInfo[k].weight && model.frameInfo[k].index == iRel) {
                        model.frameInfo[k].index = iSwap;
                    }
                }
                CoopGunLatchSee(s1->number, model.tiki, 1, iRelSlot, iRel, iSwap, fRelT);
            }
        }
        // HZM coop [client clip clock 2026-10-13] SECOND START: a server `reload` row of one frame (Welrod: 0.03 s)
        // can begin and end between two snapshots and then never shows here. The hands' reload does show (the
        // player state holds VM_ANIM_RELOAD for the whole reload, and the torso animation starts the weapon's row
        // on its first frame), so when the hands have been in a new reload for 60 ms and the held gun has no clock
        // yet, the clip is started on the hands' start time - same choice rules, only for a clip longer than the
        // server's row, only for the gun in the hand (tag_weapon_right / _left).
        {
            static int s_hT = 0, s_hVma = -1, s_hChg = -1, s_hClip = 0, s_hStart = 0, s_hChoice = 0;
            int        vma = cg.snap->ps.iViewModelAnim;
            if (cg.time != s_hT) { // once per frame, whichever of the player's guns comes through here first
                if (vma == VM_ANIM_RELOAD && (s_hVma != VM_ANIM_RELOAD || cg.snap->ps.iViewModelAnimChanged != s_hChg)) {
                    qboolean bEmpty = (cg.snap->ps.stats[STAT_CLIPAMMO] == 0 || s_hClip == 0) ? qtrue : qfalse;
                    s_hStart  = cg.time;
                    s_hChoice = 0;
                    if (cg.snap->ps.stats[STAT_MAXCLIPAMMO] > 0) {
                        if (CG_AimingDownSights()) {
                            s_hChoice = bEmpty ? 2 : 1;
                        } else if (bEmpty) {
                            s_hChoice = 3;
                        }
                    }
                }
                s_hT    = cg.time;
                s_hVma  = vma;
                s_hChg  = cg.snap->ps.iViewModelAnimChanged;
                s_hClip = cg.snap->ps.stats[STAT_CLIPAMMO];
            }
            if (iRel != -1 && !bPlaying && cg.pLastPlayerWorldModel && vma == VM_ANIM_RELOAD && s_hChoice
                && cg.time - s_hStart >= 60 && cg.time - s_hStart < 400
                && !(s_coopGunLatch.ent == s1->number && s_coopGunLatch.kind == 1
                     && s_coopGunLatch.start >= s_hStart - 300)) {
                const char *szTag = cgi.Tag_NameForNum(cg.pLastPlayerWorldModel, s1->tag_num & TAG_MASK);
                int         iClip = CoopVarRow(model.tiki, s_hChoice == 2 ? "reload_ads_empty"
                                                                     : (s_hChoice == 3 ? "reload_empty" : "reload_ads_loaded"), CG_CoopReloadVar());
                if (iClip != -1 && szTag && (!Q_stricmp(szTag, "tag_weapon_right") || !Q_stricmp(szTag, "tag_weapon_left"))) {
                    int iSlot = 0;
                    for (k = 0; k < MAX_FRAMEINFOS; k++) {
                        if (model.frameInfo[k].weight) {
                            iSlot = k;
                            break;
                        }
                    }
                    CoopGunLatchSee(s1->number, model.tiki, 1, iSlot, iRel, iClip, (float)(cg.time - s_hStart) / 1000.0f);
                }
            }
        }
        CoopGunLatchApply(s1->number, &model);
    }

    // HZM coop [dbshotgun 2026-10-12, merged with integ-ads 2026-10-13] the LOCAL player's held gun, the ONE-SHELL
    // row on an EMPTY clip: `reload_single` -> `reload_single_first` when the gun's tik has that row and the clip is
    // empty as the row (or a new loop of it) starts - the double-barrel shotgun loads the LEFT chamber first, then
    // the right. Same length as the row it stands in for; the server and other players still see the plain row. No
    // tik with this row = no change. The OPENING row (`reload` -> `reload_empty` at the hip, `reload_ads_empty`
    // while aiming: one fired case thrown out or both) is the block above (the aimed-reload block of integ-ads):
    // the double barrel's tiks carry both names for its one clip. This block no longer touches `reload`.
    if (cg.snap && s1->parent == cg.snap->ps.clientNum && cg.snap->ps.stats[STAT_MAXCLIPAMMO] > 0) {
        static const char *const s_dbsRows[1][2] = {
            {"reload_single", "reload_single_first"}
        };
        static int s_dbsEnt[1] = {-1}, s_dbsSeen[1] = {0}, s_dbsChoice[1] = {0};
        int        r, k;

        for (r = 0; r < 1; r++) {
            int      iAlt = cgi.Anim_NumForName(model.tiki, s_dbsRows[r][1]);
            int      iRow;
            qboolean bRow = qfalse;
            float    fT   = 999.0f;

            if (iAlt == -1) {
                continue;
            }
            iRow = cgi.Anim_NumForName(model.tiki, s_dbsRows[r][0]);
            for (k = 0; k < MAX_FRAMEINFOS && iRow != -1; k++) {
                if (model.frameInfo[k].weight && model.frameInfo[k].index == iRow) {
                    bRow = qtrue;
                    if (model.frameInfo[k].time < fT) {
                        fT = model.frameInfo[k].time;
                    }
                }
            }
            if (!bRow) {
                continue;
            }
            if (s_dbsEnt[r] != s1->number || cg.time - s_dbsSeen[r] > 250 || cg.time < s_dbsSeen[r] || fT < 0.05f) {
                s_dbsChoice[r] = (cg.snap->ps.stats[STAT_CLIPAMMO] == 0) ? 1 : 0;
            }
            s_dbsEnt[r]  = s1->number;
            s_dbsSeen[r] = cg.time;
            for (k = 0; k < MAX_FRAMEINFOS && s_dbsChoice[r]; k++) {
                if (model.frameInfo[k].weight && model.frameInfo[k].index == iRow) {
                    model.frameInfo[k].index = iAlt;
                }
            }
        }
    }

    if (cent->currentState.parent != ENTITYNUM_NONE) {
        int          iTagNum;
        refEntity_t *parent;
        dtiki_t     *tiki;

        parent = cgi.R_GetRenderEntity(cent->currentState.parent);
        if (!parent) {
            g_dfMiss[s1->number] = cg.time;
            if (developer->integer > 1) {
                cgi.DPrintf("CG_ModelAnim: Could not find parent entity\n");
            }

            return;
        }

        // HZM coop - a mounted turret's FIRST-PERSON overlay gun (<model>_viewmodel.tik,
        // attached to the local player's "eyes bone" by TurretGun::P_CreateViewModel) must
        // never DRAW in third person - attached to the visible body it renders skewered
        // through the head (jeep .30cal report). DRAW-only skip: the early-return version
        // also killed the viewmodel's client frame commands = the owner's FIRE SOUND went
        // silent in 3P (bug-315). First person keeps it (it IS the gun view).
        if (s1->parent == cg.snap->ps.clientNum && bThirdPerson && model.tiki) {
            const char *szTikiName = cgi.TIKI_Name(model.tiki);
            if (szTikiName && strstr(szTikiName, "_viewmodel")) {
                bCoopHideDraw = qtrue;
            }
        }

        // HZM coop [2026-09-26, bug-2963] DUST STORM VEIL (coop_mod/duststorm.scr). The per-player sand sheet
        // models/emitters/coop_dustveil_*.tik rides the local player's "eyes bone" exactly as retail e1l1's
        // storm.scr sheet does - but stock code puts an eyes-bone child on the CAMERA only in first person. In
        // third person, in cover (auto-3P) and under every script camera the branch below glues it to the BODY's
        // head, so the closed sheet cube became a tan bubble on your own head and no veil at all (the bug-301
        // turret-viewmodel class). The veil always takes the camera-locked path instead: CG_AttachEyeEntity reads
        // only cg.refdef (the FINAL camera origin + angles) and never the tag. Keyed on the model NAME so no other
        // entity can reach it, and only on the eyes bone (resolved against the parent's WORLD model, which is what
        // the server computed tag_num from - pLastPlayerWorldModel is only filled in first person). Zoom and
        // cg_drawviewmodel 0 still hide it through the view-model hider further down, exactly like retail (scoped
        // view = fog only).
        if (s1->parent == cg.snap->ps.clientNum && model.tiki) {
            const char *szVeilName = cgi.TIKI_Name(model.tiki);
            if (szVeilName && strstr(szVeilName, "coop_dustveil")) {
                dtiki_t    *pVeilTagTiki = cgi.R_Model_GetHandle(cgs.model_draw[cg_entities[s1->parent].currentState.modelindex]);
                const char *szVeilTag    = pVeilTagTiki ? cgi.Tag_NameForNum(pVeilTagTiki, s1->tag_num & TAG_MASK) : NULL;
                bCoopDustVeil = qtrue;
                if (szVeilTag && Q_stricmp(szVeilTag, "eyes bone")) {
                    bCoopDustVeil = qfalse; // a coop_dustveil model on any other tag keeps the stock handling
                }
            }
        }

        if (bCoopDustVeil) {
            CG_AttachEyeEntity(&model, parent, cg.pPlayerFPSModel, 0, s1->attach_use_angles, s1->attach_offset);
        } else if (s1->parent != cg.snap->ps.clientNum || bThirdPerson) {
            // attach the model to the world model

            // Fixed in OPM
            //  Added checks to make sure the old model's tiki is valid
            if (parent->hOldModel && (tiki = cgi.R_Model_GetHandle(parent->hOldModel))) {
                szTagName = cgi.Tag_NameForNum(tiki, s1->tag_num & TAG_MASK);
                // Fixed in OPM
                //  Added checks to make sure the tag name is valid
                if (szTagName) {
                    tiki    = cgi.R_Model_GetHandle(parent->hModel);
                    iTagNum = cgi.Tag_NumForName(tiki, szTagName);
                } else {
                    iTagNum = 0;
                }
            } else {
                tiki    = cgi.R_Model_GetHandle(parent->hModel);
                iTagNum = s1->tag_num;
            }

            CG_AttachEntity(&model, parent, tiki, iTagNum & TAG_MASK, s1->attach_use_angles, s1->attach_offset);
        } else {
            tiki = cg.pPlayerFPSModel;

            // attach to the first person model
            if (cg.pLastPlayerWorldModel) {
                szTagName = cgi.Tag_NameForNum(cg.pLastPlayerWorldModel, s1->tag_num & TAG_MASK);
            } else {
                szTagName = cgi.Tag_NameForNum(tiki, s1->tag_num & TAG_MASK);
            }

            if (!Q_stricmp(szTagName, "eyes bone")) {
                iTagNum = cgi.Tag_NumForName(tiki, szTagName);
                CG_AttachEyeEntity(&model, parent, tiki, iTagNum & TAG_MASK, s1->attach_use_angles, s1->attach_offset);
            } else if (!Q_stricmp(szTagName, "tag_weapon_right") || !Q_stricmp(szTagName, "tag_weapon_left")) {
                vec3_t vVmhAttAxis[3], vVmhAttOrg; // HZM coop [weaponview 2026-10-04] the gun as attached (probe)
                if (parent->renderfx & RF_FIRST_PERSON) {
                    CG_AdsByoFpModel(&model); // [flgerguns 2026-12-22] a disc gun's first-person stand-in (fpmodel row)
                }
                if (CG_VMAmmoPropEarly(model.tiki)) {
                    return; // HZM coop [adsprop 2026-10-05] not yet: the reload view clip has not taken over
                }
                refEntity_t mVmPre = model;        // HZM coop [weaponview] F5: the gun before any attach (hand-off fade)
                // HZM coop [adsbolt] an aimed bolt clip keys BOTH weapon tags on the gun; following the server's
                // attachtohand offhand would drag the gun through the left tag blended in from the aim pose.
                if (!Q_stricmp(szTagName, "tag_weapon_left") && cg.snap && s1->parent == cg.snap->ps.clientNum
                    && (parent->renderfx & RF_FIRST_PERSON) && CG_VMAdsTagRight()) {
                    szTagName = "tag_weapon_right";
                }
                iTagNum = cgi.Tag_NumForName(tiki, szTagName);
                CG_AttachEntity(&model, parent, tiki, iTagNum & TAG_MASK, s1->attach_use_angles, s1->attach_offset);
                CG_VmTagHandoff(&model, &mVmPre, parent, tiki, iTagNum, s1);
                bCoopHandGun = qtrue;
                AxisCopy(model.axis, vVmhAttAxis);
                VectorCopy(model.origin, vVmhAttOrg);

                // HZM coop: ADS iron-sight aim. A screen shift (r_weaponshift) moves the whole gun
                // uniformly, so it cannot line the REAR aperture up with the FRONT post; rotating the
                // weapon about tag_weapon (near the grip) tilts/angles the barrel so both sights fall on
                // the aim line. cg_adsPitch (up/down) + cg_adsYaw (left/right), live-tunable, ADS only.
                // [user 2026-08-20] "if the animation could be smoother coming out of ads for all
                // guns that would be ideal". The per-gun sight rotation used to be a hard on/off -
                // full alignment the instant ADS engaged, gone the instant it released - so the gun
                // SNAPPED at both ends regardless of how smoothly the zoom eased. Ease a 0..1 pose
                // factor and scale every angle by it: at 1 the sight picture is identical to before,
                // at 0 the block does not run at all, and in between the gun rotates into and out of
                // alignment. Out is deliberately gentler than in - coming down off the sights is a
                // relax, not a snap.
                // [user 2026-08-20] the ease now lives in cg_view.c (CG_AdsFactorAdvance) and is
                // advanced unconditionally once per frame. It used to be advanced HERE, inside the
                // first-person weapon-tag branch - which does not run in third person, in cover, on
                // a cutscene camera, or while dead - so the pose froze and was then re-applied at
                // full strength on the first frame this branch ran again.
                // HZM coop [user 2026-09-04] QUICK-DRAW SIDEARM. Everything from here to the close
                // of this block sits inside the single `tag_weapon_right || tag_weapon_left` arm
                // above with NO per-tag check, and takes its tune from activeItems[1] - the block's
                // own comment says "model.origin was set from tag_weapon_right". It was written when
                // exactly one weapon could ever reach it. With a long gun parked on tag_weapon_left,
                // aiming the PISTOL would swing the parked rifle by the PISTOL's sight rotation (the
                // pistol rows of s_adsGunTune[] carry -8.0 to -10.0 degrees of crouch yaw: Colt 45
                // -8.5, Walther P38 -9.5, Webley -10.0, Nagant -10.0, Beretta -8.5, Hi-Standard
                // -8.0) on a lever arm the length of a Garand. The -34.5/-38.5/-43.0 figures are the
                // RIFLE and shotgun rows, and they belong to the other half of this argument below -
                // do not attribute them to the pistol.
                //
                // GATED ON THE FEATURE BEING ACTIVE, NOT ON THE TAG - AND THAT IS THE WHOLE POINT.
                // "the tag is not tag_weapon_right" is NOT a quick-draw signal and never was:
                //   retail runs `weaponcommand mainhand attachtohand offhand` at frame 1 of
                //     rifle_reload, kar98_reload, springfield_reload_start and all four
                //     kar98/springfield *_rechamber clips, which puts THE PLAYER'S OWN RIFLE on
                //     tag_weapon_left for 1.5-3.3 s of every reload and every bolt cycle; and
                //   the reload MAGAZINE is a separate networked Animate attached by a frame command
                //     (bug-2241; 22 such props, entity.cpp CoopIsMagazineProp), drawn in first
                //     person by this very branch. THE COUNT IS 22, THE PLACEMENT IS NOT UNIFORM -
                //     measured across every models/player/base/anims_*.txt and human_*.tik in the
                //     retail paks: FOURTEEN attach to tag_weapon_left (bar, colt, g43,
                //     it_w_beretta, it_w_moschetto, mp40, mp44, p38, ppsh, silencedpistol, sten,
                //     svt, thompson, uk_w_l42a1), SEVEN to tag_weapon_RIGHT (enfield_clip1,
                //     it_w_breda, it_w_carcano, kar98_clip_reload, nagant_pistol_shell,
                //     springfield_clip_reload, uk_w_vickers) and ONE - enfield_clip2 - to the bone
                //     "Bip01 R Hand" rather than to a weapon tag at all. So a tag-keyed guard would
                //     miss the seven right-tag clips entirely while still stripping the fourteen.
                // CG_AimingDownSights (cg_view.c) keys purely on the ADS button plus the brace mount,
                // with no reload or rechamber test, so "during ADS" is not a narrow window. A
                // tag-keyed guard would therefore delete up to ~38.5 degrees of authored per-gun
                // sight rotation from the player's own rifle through every reload and every bolt
                // cycle taken with the aim button held or while braced, and from the fourteen
                // left-tag magazine props - for a player who has never pressed the key. coop_qdrawOn
                // makes it genuinely inert instead of merely small: at coop_qdraw 0 the server never
                // publishes 1, the cvar stays 0, the guard never fires and no rotation is lost. The
                // residue in this function is one cached Cvar_Get and one integer test - inert, not
                // byte-identical; sidearm.md section 6 enumerates every coop_qdraw 0 delta honestly.
                //
                // coop_qdrawOn is published per player, change-only, by Player::TickCoopSidearm on
                // the stufftext bus - the same wire and the same shape as coop_braceMounted
                // (fgame/player.cpp:15194), read back the same way CG_AimingDownSights (cg_view.c:4659)
                // reads that one - its `cgi.Cvar_Get("coop_braceMounted", "0", 0)` at :4692.
                // `set coop_*` is auto-allowed by CG_IsVariableAllowed
                // (cg_servercmds_filter.cpp:169-172), so it needs no whitelist entry. This branch is
                // the LOCAL player's first-person attachment only - it is the `} else {` arm of
                // `if (s1->parent != cg.snap->ps.clientNum || bThirdPerson)`, i.e. the inverse of the
                // world-model path, reached through the tag whitelist. In cg_modelanim.c TODAY those
                // are :1999 (the gate), :2020 (this arm) and :2033 (the whitelist) - grep the
                // conditions rather than trusting the numbers, bug-2462 moved this file ~50 lines on
                // 2026-09-04. Either way a per-player cvar is exactly the right scope.
                //
                // ZERO THE POSE FACTOR - NEVER `return`. A return here also skips the loop sound,
                // CG_UpdateEntityEmitters, CG_ProcessEntityCommands and the cent->animLast*/
                // usageIndexLast bookkeeping at the tail of this function, so the commands then fire
                // out of step; and cg_adsHideOffHand deliberately SHOWS the left hand during a
                // reload, so the player would watch a bare hand mime seating a magazine that is not
                // there. THAT IS bug-315 EXACTLY, which is why bCoopHideDraw (:1712) exists in this
                // file rather than an early return.
                //
                // THE DROOP (bug-2458), THE LAG (bug-2459) AND THE IDLE-INSPECT ROLL (bug-2462)
                // BELOW ARE NOT AFFECTED, AND MUST NOT BE. THREE blocks sit outside the
                // `if (s_fAdsPose > 0.001f)` gate today, not two - all three landed in this file on
                // 2026-09-04 - and none of them can be reached by zeroing this file-static:
                //   the droop reads CG_CoopDroopAngle(), which applies its own ADS cancel
                //     (`fTgt *= (1.0f - CG_AdsPoseFactor());`, cg_view.c:4650);
                //   the lag reads CG_CoopLagAngles(), which does the same (:4599); and
                //   the inspect roll reads CG_CoopInspectRoll() (cg_view.c:4621), which reads
                //     NEITHER s_fAdsPose NOR CG_AdsPoseFactor() - its body is `return s_inspPubRoll;`
                //     and its own comment says "No cg.time cache and no ADS scale here". It is
                //     untouched for a different reason from the other two: not because it cancels
                //     the pose itself, but because it never consults it at all. The recorded
                //     consequence, the same class as the droop/heft note below: the PARKED rifle
                //     also picks up the idle-inspect roll about its own grip.
                // So zeroing s_fAdsPose cannot reach any of the three: no double-application, and no
                // silent disabling. What DOES change with a gun parked on the left tag is that each
                // attached weapon entity runs this branch once, so the parked gun gets its OWN droop
                // and lag rotation about its own grip. That is correct rather than doubled - the two
                // guns are two entities - but note the magnitudes come from the shared once-per-frame
                // integrators, which are keyed to the EQUIPPED weapon: during a draw CoopGunHeft()
                // reads the PISTOL's published weight (coop_gunHeft, cg_view.c:7013), so the parked
                // rifle droops by a pistol's heft, not a rifle's. It is a small visual understatement
                // on a gun that is deliberately out of the way, and it is not worth a second
                // per-entity heft channel; recorded here so nobody re-derives it in playtest.
                //
                // s_fAdsPose is re-assigned at the top of this block on every call and read only
                // inside the `if (s_fAdsPose > 0.001f)` gate below (the `fAdsPitch *= s_fAdsPose;`
                // trio and the `fCrouchMix` line, :2073-2126 before this insertion), so writing 0
                // cannot leak to another entity or another frame.
                //
                // If hiding the parked gun specifically is ever wanted, gate it on a signal that
                // identifies THE PARKED GUN - e.g. Player::TickCoopSidearm setting RF_DONTDRAW on
                // m_pCoopQDrawPrimary server-side, which the existing `cgi.R_AddRefEntityToScene(&model,
                // s1->parent);` guard (:2847) already honours - never on "the tag is not
                // tag_weapon_right".
                s_fAdsPose = CG_AdsPoseFactor();
                if (cgi.Cvar_Get("cg_adsAnimGateTable", "1", CVAR_ARCHIVE)->integer) {
                    s_fAdsPose *= CG_AdsAnimGate(); // HZM coop [ironsights 2026-09-28] reload/switch while aimed: ease the table rotation out
                }
                {
                    static cvar_t *pCoopQDrawOn = NULL;

                    if (!pCoopQDrawOn) {
                        pCoopQDrawOn = cgi.Cvar_Get("coop_qdrawOn", "0", 0);
                    }
                    if (pCoopQDrawOn->integer && Q_stricmp(szTagName, "tag_weapon_right")) {
                        s_fAdsPose = 0.0f;
                    }
                }
                if (s_fAdsPose > 0.001f) {
                    vec3_t      vAdsA, vAdsB;
                    const char *adsWpn   = "";
                    const adsGunTune_t *adsT;
                    qboolean    tune   = (cg_adsTune && cg_adsTune->integer) ? qtrue : qfalse;
                    qboolean    ducked = (cg.predicted_player_state.pm_flags & PMF_DUCKED) ? qtrue : qfalse;
                    float       fAdsPitch, fAdsYaw, fAdsRoll;

                    if (cg.snap->ps.activeItems[1] >= 0) {
                        adsWpn = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
                    }
                    // Per-gun ADS sight values are BAKED in s_adsGunTune (CG_FindAdsTune). TUNE MODE
                    // (cg_adsTune 1) ignores the table and uses the global cg_ads* cvars so the held gun can
                    // be dialled live; any gun NOT in the table also falls back to those globals.
                    adsT      = tune ? NULL : CG_FindAdsTune(adsWpn);
                    // HZM coop [ironsights 2026-09-28] the rig solve moved hands AND gun onto the sight line;
                    // a gun-only rotation on top would pull the gun out of the support hand again
                    if (CG_AdsRigSolveOwns()) {
                        static const adsGunTune_t s_adsZeroTuneM = {"", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
                        adsT = &s_adsZeroTuneM;
                    }
                    fAdsPitch = adsT ? adsT->sPitch : (cg_adsPitch ? cg_adsPitch->value : 0.0f);
                    fAdsYaw   = adsT ? adsT->sYaw   : (cg_adsYaw   ? cg_adsYaw->value   : 0.0f);
                    fAdsRoll  = adsT ? adsT->sRoll  : (cg_adsRoll  ? cg_adsRoll->value  : 0.0f);
                    fAdsPitch *= s_fAdsPose; // scaled by the eased pose: full at 1, nothing at 0
                    fAdsYaw   *= s_fAdsPose;
                    fAdsRoll  *= s_fAdsPose;

                    // [weight 6] MUZZLE DROOP rides in on the same pitch term. This is the one place
                    // in the pipeline where the rotation pivot is the GRIP rather than the player's
                    // feet - model.origin was set from tag_weapon_right by CG_AttachEntity - so a
                    // heavy barrel can drop while the hands stay put, which is exactly what the cue
                    // is, and it needs no positional compensation at all. Added rather than replacing
                    // so the per-gun ADS tune is untouched; the droop is already zero under ADS.
                    // [vet] NOT folded into fAdsPitch: this whole block is gated on the ADS pose
                    // being non-zero, while the droop is defined as (1 - ads) - the two conditions
                    // are exact complements, so the droop could only ever apply in the state it was
                    // written to stay out of, and never in the hip-fire state it was written for.
                    // Applied separately below, outside that gate.

                    // pitch: rotate forward + up about the left axis (tilt muzzle up/down)
                    if (fAdsPitch != 0.0f) {
                        RotatePointAroundVector(vAdsA, model.axis[1], model.axis[0], fAdsPitch);
                        RotatePointAroundVector(vAdsB, model.axis[1], model.axis[2], fAdsPitch);
                        VectorCopy(vAdsA, model.axis[0]);
                        VectorCopy(vAdsB, model.axis[2]);
                    }
                    // yaw: rotate forward + left about the up axis (angle muzzle left/right)
                    if (fAdsYaw != 0.0f) {
                        RotatePointAroundVector(vAdsA, model.axis[2], model.axis[0], fAdsYaw);
                        RotatePointAroundVector(vAdsB, model.axis[2], model.axis[1], fAdsYaw);
                        VectorCopy(vAdsA, model.axis[0]);
                        VectorCopy(vAdsB, model.axis[1]);
                    }
                    // roll: rotate up + left about the forward axis (un-tilt the gun) - standing
                    if (fAdsRoll != 0.0f) {
                        RotatePointAroundVector(vAdsA, model.axis[0], model.axis[1], fAdsRoll);
                        RotatePointAroundVector(vAdsB, model.axis[0], model.axis[2], fAdsRoll);
                        VectorCopy(vAdsA, model.axis[1]);
                        VectorCopy(vAdsB, model.axis[2]);
                    }

                    // CROUCH-only EXTRA correction (added on top of the standing rotation): the crouch pose
                    // hunches the body and carries the gun off the standing sight line. Per-gun crouch values
                    // come from the table; tune mode / un-tabled guns fall back to the cg_adsCrouch* cvars.
                    // [user 2026-08-20] THE ADS JOLT. These three were applied at FULL STRENGTH,
                    // never multiplied by s_fAdsPose, for the whole ~0.73s ease-out - and then
                    // vanished in a single frame when the enclosing gate (> 0.001f) closed. The
                    // values are not small: cYaw is -38.5 on the M1 Garand, -34.5 on the KAR98,
                    // -43.0 on the shotgun. Crouched, that is the entire per-gun sight correction
                    // snapping off at once, which is exactly the reported "gun may be way to the
                    // right aiming up ... so it snaps back into its non ADS position".
                    // Now scaled by BOTH the ADS factor and the eased crouch blend, so the pose
                    // is continuous when aiming in/out AND when crouching/standing while aimed.
                    // The guard also has to admit the blend-OUT frames after PMF_DUCKED clears,
                    // or standing up while aimed would still cut the correction off at once.
                    if (ducked || CG_AdsCrouchBlend() > 0.001f) {
                        float fCrouchMix = s_fAdsPose * CG_AdsCrouchBlend();
                        float cp = (adsT ? adsT->cPitch : (cg_adsCrouchPitch ? cg_adsCrouchPitch->value : 0.0f)) * fCrouchMix;
                        float cy = (adsT ? adsT->cYaw   : (cg_adsCrouchYaw   ? cg_adsCrouchYaw->value   : 0.0f)) * fCrouchMix;
                        float cr = (adsT ? adsT->cRoll  : (cg_adsCrouchRoll  ? cg_adsCrouchRoll->value  : 0.0f)) * fCrouchMix;
                        if (cp != 0.0f) {
                            RotatePointAroundVector(vAdsA, model.axis[1], model.axis[0], cp);
                            RotatePointAroundVector(vAdsB, model.axis[1], model.axis[2], cp);
                            VectorCopy(vAdsA, model.axis[0]);
                            VectorCopy(vAdsB, model.axis[2]);
                        }
                        if (cy != 0.0f) {
                            RotatePointAroundVector(vAdsA, model.axis[2], model.axis[0], cy);
                            RotatePointAroundVector(vAdsB, model.axis[2], model.axis[1], cy);
                            VectorCopy(vAdsA, model.axis[0]);
                            VectorCopy(vAdsB, model.axis[1]);
                        }
                        if (cr != 0.0f) {
                            RotatePointAroundVector(vAdsA, model.axis[0], model.axis[1], cr);
                            RotatePointAroundVector(vAdsB, model.axis[0], model.axis[2], cr);
                            VectorCopy(vAdsA, model.axis[1]);
                            VectorCopy(vAdsB, model.axis[2]);
                        }
                    }
                    // HZM coop [ironsights 2026-09-28] exact per-frame sight alignment on top of the
                    // hand-tuned rotation above (which stays the starting pose); see CG_AdsSightSolve
                    CG_AdsSightSolve(&model, parent, s_fAdsPose, adsWpn);
                }

                // [weight 6, user 2026-09-04, bug-2458] MUZZLE DROOP - NOW GENUINELY OUTSIDE THE ADS GATE.
                //
                // This block used to sit INSIDE `if (s_fAdsPose > 0.001f)` above, while the angle it reads
                // is scaled by `(1.0f - CG_AdsPoseFactor())` in CG_CoopDroopAngle (cg_view.c:4382). Those
                // are exact complements, so it could only ever be non-zero during the brief ADS transition -
                // and was being multiplied toward zero even there. A Panzerschreck and a Luger drooped
                // identically at hip carry because both drooped by nothing. The comment on the block already
                // claimed it lived outside the gate; only the braces were never moved. TRAPS T23.
                //
                // STILL INSIDE THE tag_weapon_right BRANCH, DELIBERATELY. model.origin has been set from
                // tag_weapon_right by CG_AttachEntity, so the pivot is the GRIP. Applying this to pREnt->axis
                // instead is bug-2142: the first-person player entity's origin is at the FEET, so the rotation
                // swings the whole rig on a ~60-unit lever and adds a parasitic forward shove about twice the
                // intended drop - and never touches pREnt->origin, so the feel budget cannot see it.
                {
                    float fDroop = CG_CoopDroopAngle();
                    if (fDroop > 0.01f) {
                        vec3_t vDrA, vDrB;
                        RotatePointAroundVector(vDrA, model.axis[1], model.axis[0], -fDroop);
                        RotatePointAroundVector(vDrB, model.axis[1], model.axis[2], -fDroop);
                        VectorCopy(vDrA, model.axis[0]);
                        VectorCopy(vDrB, model.axis[2]);
                    }
                }

                // [weight 7, user 2026-09-04, bug-2459] ROTATIONAL WEAPON LAG - the swing the spring never had.
                //
                // The lag spring's output was spent entirely on translation, which reads as DRAG. This adds the
                // rotation about the GRIP that reads as MASS ON A LEVER - the muzzle swinging off the view axis
                // on a fast turn and settling back, which is the whole difference between a Panzerschreck and a
                // Luger rather than merely a slower one.
                //
                // SAME PIVOT AS THE DROOP ABOVE, and for the same reason: model.origin came from
                // tag_weapon_right, so this turns the gun about the hand. On pREnt->axis it would instead swing
                // the whole rig about the player's FEET (bug-2142). CG_CoopLagAngles already applies the ADS
                // cancel and the degree clamp, so there is nothing to bound here.
                //
                // Yaw turns forward+left about UP; pitch turns forward+up about LEFT - the same axis the droop
                // uses, so the two compose rather than fight.
                {
                    float          fLagYaw = 0.0f, fLagPitch = 0.0f;
                    static cvar_t *pLagBodyM = NULL;
                    float          fGunShare;
                    CG_CoopLagAngles(&fLagYaw, &fLagPitch);
                    // [user 2026-09-06, bug-2502] the BODY now carries cg_weaponLagBody of the swing about the
                    // same grip (cg_view.c, the lag block), and the gun inherits that through tag_weapon_right;
                    // only the remainder is applied to the gun alone here, so the hands stay on the fore-grip.
                    if (!pLagBodyM) {
                        pLagBodyM = cgi.Cvar_Get("cg_weaponLagBody", "1", CVAR_ARCHIVE);
                    }
                    fGunShare = 1.0f - pLagBodyM->value;
                    if (fGunShare < 0.0f) { fGunShare = 0.0f; }
                    if (fGunShare > 1.0f) { fGunShare = 1.0f; }
                    fLagYaw   *= fGunShare;
                    fLagPitch *= fGunShare;
                    if (fLagYaw > 0.01f || fLagYaw < -0.01f) {
                        vec3_t vLgA, vLgB;
                        RotatePointAroundVector(vLgA, model.axis[2], model.axis[0], fLagYaw);
                        RotatePointAroundVector(vLgB, model.axis[2], model.axis[1], fLagYaw);
                        VectorCopy(vLgA, model.axis[0]);
                        VectorCopy(vLgB, model.axis[1]);
                    }
                    if (fLagPitch > 0.01f || fLagPitch < -0.01f) {
                        vec3_t vLgA, vLgB;
                        RotatePointAroundVector(vLgA, model.axis[1], model.axis[0], fLagPitch);
                        RotatePointAroundVector(vLgB, model.axis[1], model.axis[2], fLagPitch);
                        VectorCopy(vLgA, model.axis[0]);
                        VectorCopy(vLgB, model.axis[2]);
                    }
                }

                // [weight 8, bug-2462 / bug-13807] IDLE INSPECT - the gun's own share of the roll, at the grip.
                //
                // cg_view.c slides and turns the arms and the gun together about the grip; this adds the last 12 degrees of roll
                // to the gun alone. model.origin came from tag_weapon_right and model.axis[0] is the barrel, so the receiver
                // turns in the hand and nothing moves toward the lens. Same pivot and same branch as the droop and the lag above:
                // it can never touch a teammate's weapon and writes only model.axis.
                {
                    float fInspRoll = CG_CoopInspectRoll();
                    if (fInspRoll > 0.01f || fInspRoll < -0.01f) {
                        vec3_t vInA, vInB;
                        RotatePointAroundVector(vInA, model.axis[0], model.axis[1], fInspRoll);
                        RotatePointAroundVector(vInB, model.axis[0], model.axis[2], fInspRoll);
                        VectorCopy(vInA, model.axis[1]);
                        VectorCopy(vInB, model.axis[2]);
                    }
                }

                // HZM coop [ads rifles 2026-10-12] also for the held gun on the OFF hand tag (an aimed bolt cycle or
                // reload rides it now): the probe went silent for the whole clip. The parked primary stays excluded.
                if (!Q_stricmp(szTagName, "tag_weapon_right") || !CG_CoopQDrawIsParked(s1)) {
                    CG_AdsSightTrace(&model); // HZM coop [ironsights 2026-09-28] cg_adsSightDebug 2: per-frame drawn-sight trace
                }
                if (!CG_CoopQDrawIsParked(s1)) {
                    CG_VmHandTrace(&model, parent, szTagName, vVmhAttAxis, vVmhAttOrg); // HZM coop [weaponview] cg_vmHandDebug
                }

                // HZM coop [user 2026-09-05] THE PARKED PRIMARY. Last statement in the branch on
                // purpose: the ADS, droop, lag and inspect blocks above all rotate model.axis about
                // model.origin, and the parked gun is not being aimed, drooped, lagged or inspected -
                // it is being carried. Overriding here means its pose is exactly the two cvars and
                // nothing else, which is what makes it tunable in one pass instead of six.
                // CG_CoopQDrawIsParked keys on the ENTITY NUMBER, so a reload magazine prop riding the
                // same tag on the same parent is never touched.
                // AND the tag: the parked primary is on tag_weapon_left by construction
                // (weapon.cpp attachToTag_offhand), while coop_qdrawOn is never cleared client-side
                // on a map change - so a stale entnum from a draw that was active when the last
                // map ended could otherwise match the HELD rifle on tag_weapon_right for the frames
                // before the server's first publish from the -1 seed.
                CG_QDMotion_Note(s1->number, szTagName, CG_CoopQDrawIsParked(s1)); // HZM coop [quick-draw motion] probe
                if (CG_CoopQDrawIsParked(s1) && !Q_stricmp(szTagName, "tag_weapon_left")) {
                    // HZM coop [user 2026-10-05] quick-draw motion (cg_qdrawmotion.c); coop_qdrawMotion 0 = the shipped pose
                    if (!CG_QDMotion_Park(&model, s1->number)) {
                        CG_CoopQDrawParkInView(&model, s1->number);
                    }
                } else if (!Q_stricmp(szTagName, "tag_weapon_right")) {
                    CG_QDMotion_SampleHeld(&model, s1->number); // HZM coop [quick-draw motion] where the primary was in the hands
                }
            } else {
                // Don't show the model at all
                return;
            }
        }

        if (s1->loopSound && !CG_LoopSoundIsForeignLocal(s1)) {
            cgi.S_AddLoopingSound(
                model.origin,
                vec3_origin,
                cgs.sound_precache[s1->loopSound],
                s1->loopSoundVolume,
                s1->loopSoundMinDist,
                s1->loopSoundMaxDist,
                s1->loopSoundPitch,
                s1->loopSoundFlags
            );
        }

        if (cent->tikiLoopSound) {
            cgi.S_AddLoopingSound(
                cent->lerpOrigin,
                vec3_origin,
                cent->tikiLoopSound,
                cent->tikiLoopSoundVolume,
                cent->tikiLoopSoundMinDist,
                cent->tikiLoopSoundMaxDist,
                cent->tikiLoopSoundPitch,
                cent->tikiLoopSoundFlags
            );
        }

        // set the attached model to have the same render FX
        // HZM coop (bug-1217) - RF_THIRD_PERSON was written TWICE in both masks where
        // RF_FIRST_PERSON belongs. The pair means "the child's view-visibility is EXACTLY the
        // parent's": line 1 drops whatever the child was carrying, line 2 takes the parent's.
        // With the typo the first-person bit could never be DROPPED, only inherited. Restores the
        // intended semantics; verified bit-for-bit inert on today's data, so this is a latent-only
        // correctness fix - nothing in fgame ever sets RF_FIRST_PERSON (the renderEffects script
        // token table in entity.cpp has no name for it), and both CG_AttachEntity and
        // CG_AttachEyeEntity already OR the parent's copy in (RF_FIRST_PERSON is deliberately NOT
        // in RF_FLAGS_NOT_INHERITED), so child == parent either way for every entity that exists.
        model.renderfx &= ~(RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DEPTHHACK);
        model.renderfx |= parent->renderfx & (RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DEPTHHACK);
        // HZM coop [bug-2963] the dust veil sits a few units from the camera in EVERY view mode, so it always
        // draws as the first-person layer (through the eyes only - never into a mirror, portal or shadow view)
        // and depth-hacked - exactly the pair it inherits from the arms model in first person. In third person
        // the parent is the world body, which carries neither, and walls near a chase camera would cut into it.
        if (bCoopDustVeil) {
            model.renderfx &= ~RF_THIRD_PERSON;
            model.renderfx |= RF_FIRST_PERSON | RF_DEPTHHACK;
        }
    }

    for (i = 0; i < 3; i++) {
        model.shaderRGBA[i] = cent->color[i] * 255;
    }
    model.shaderRGBA[3] = s1->alpha * 255;

    // set surfaces
    memcpy(model.surfaces, s1->surfaces, MAX_MODEL_SURFACES);
    // HZM coop [revolver chambers 2026-10-12] the held gun's coop_round<N> heads: the count decided above
    if (s_coopRoundShow >= 0 && s_coopRoundEnt == s1->number && model.tiki) {
        int n;
        for (n = 1; n <= 12; n++) {
            char nm[24];
            int  sn;
            Com_sprintf(nm, sizeof(nm), "coop_round%d", n);
            sn = cgi.Surface_NameToNum(model.tiki, nm);
            if (sn < 0) {
                break;
            }
            if (n <= s_coopRoundShow) {
                model.surfaces[sn] &= ~MDL_SURFACE_NODRAW;
            } else {
                model.surfaces[sn] |= MDL_SURFACE_NODRAW;
            }
        }
    }
    s_coopRoundShow = -1;
    // HZM coop [2026-09-25] vehicle headlights (Phase H): on a managed vehicle, hide the retail beam surface and the
    // retail corona on its lamp tags (cg_view.c CG_CoopHeadlights draws the replacement). Inert while
    // cg_hzmHeadlights is off - every entity is then submitted exactly as before.
    CG_CoopHeadlightsModel(cent, &model);

    // HZM coop (bug-1208) - THIS IS A VIEW-MODEL HIDER, so it must not run in third person.
    // The stock parenthesisation was `((!cg_drawviewmodel->integer && !bThirdPerson) || STAT_INZOOM)`:
    // !bThirdPerson guarded ONLY the cg_drawviewmodel clause, so the STAT_INZOOM clause fired
    // unconditionally and nodraw'd EVERY surface of EVERY entity attached to the local player even
    // while the 3rd-person body was on screen - the switcher helmet (attached to "Bip01 Head",
    // coop_mod/helmet.scr), holstered weapons, gear, all of it. Reachable because zoom normally
    // forces first person (see the STAT_INZOOM term where bThirdPerson is computed) EXCEPT on a
    // turret: PMF_TURRET is exempt there, and VehicleTurretGun force-zooms its gunner purely to pin
    // the fov (fgame/player.cpp ToggleZoom), so mounting any MG42 / jeep .30cal / halftrack in 3rd
    // person stripped the player's helmet and every other attached prop.
    // Hoisting !bThirdPerson out is bit-IDENTICAL in first person (it is already true there), so the
    // viewmodel/zoom behaviour this block exists for is unchanged; it simply stops firing in 3P,
    // where there is no viewmodel to hide.
    if (!(s1->renderfx & RF_ALWAYSDRAW) && s1->parent != ENTITYNUM_NONE && s1->parent == cg.snap->ps.clientNum
        && !bThirdPerson && (!cg_drawviewmodel->integer
                             // HZM coop - demo clean shot hides the gun, except through a scope (the lens is on it)
                             || (CG_DemoHudMode() == 3 && !cg.snap->ps.stats[STAT_INZOOM] && !CG_HzmScopeActive())
                             || (!CG_HzmScopeRaiseOwns() && (cg.snap->ps.stats[STAT_INZOOM] || CG_HzmScopeActive())))) { // [bug-3462] and through the scope-out ease; [scopes1025] the raised rifle stays
        // hide all surfaces while zooming or if the viewmodel shouldn't be shown
        for (i = 0; i < MAX_MODEL_SURFACES; i++) {
            model.surfaces[i] |= MDL_SURFACE_NODRAW;
        }
        CoopGunVisNote(&s_coopGunVis, 1, "HIDE-WEAPON", (s1->eFlags & EF_UNARMED) ? 1 : 0);
    } else if (s1->parent == cg.snap->ps.clientNum && s1->parent != ENTITYNUM_NONE) {
        CoopGunVisNote(&s_coopGunVis, 0, "SHOW-WEAPON", (s1->eFlags & EF_UNARMED) ? 1 : 0);
    }

    if (!(s1->renderfx & RF_DONTDRAW) && !bCoopHideDraw && (model.renderfx & RF_SHADOW)) {
        // add the shadow
        CG_EntityShadow(cent, &model);
    }

    iAnimFlags = 0;

    // combine anim flags from all frame infos
    for (i = 0; i < MAX_FRAMEINFOS; i++) {
        if (model.frameInfo[i].weight && model.frameInfo[i].index >= 0) {
            iAnimFlags |= cgi.Anim_Flags(model.tiki, model.frameInfo[i].index);
        }
    }

    if (iAnimFlags & TAF_AUTOSTEPS) {
        int iTagNum;
        // Automatically calculate the footsteps sounds

        if (cent->bFootOnGround_Right) {
            iTagNum = cgi.Tag_NumForName(model.tiki, "Bip01 R Foot");
            if (iTagNum >= 0) {
                cent->bFootOnGround_Right = cgi.TIKI_IsOnGround(&model, iTagNum, 13.653847f);
            } else {
                cent->bFootOnGround_Right = qtrue;
            }
        } else {
            iTagNum = cgi.Tag_NumForName(model.tiki, "Bip01 R Foot");
            if (iTagNum >= 0) {
                if (cgi.TIKI_IsOnGround(&model, iTagNum, 13.461539f)) {
                    CG_Footstep(
                        "Bip01 R Foot",
                        cent,
                        &model,
                        (iAnimFlags & TAF_AUTOSTEPS_RUNNING),
                        (iAnimFlags & TAF_AUTOSTEPS_EQUIPMENT)
                    );
                    cent->bFootOnGround_Right = qtrue;
                }
            } else {
                cent->bFootOnGround_Right = qtrue;
            }
        }

        if (cent->bFootOnGround_Left) {
            iTagNum = cgi.Tag_NumForName(model.tiki, "Bip01 L Foot");
            if (iTagNum >= 0) {
                cent->bFootOnGround_Left = cgi.TIKI_IsOnGround(&model, iTagNum, 13.653847f);
            } else {
                cent->bFootOnGround_Left = qtrue;
            }
        } else {
            iTagNum = cgi.Tag_NumForName(model.tiki, "Bip01 L Foot");
            if (iTagNum >= 0) {
                if (cgi.TIKI_IsOnGround(&model, iTagNum, 13.461539f)) {
                    CG_Footstep(
                        "Bip01 L Foot",
                        cent,
                        &model,
                        (iAnimFlags & TAF_AUTOSTEPS_RUNNING),
                        (iAnimFlags & TAF_AUTOSTEPS_EQUIPMENT)
                    );

                    cent->bFootOnGround_Left = qtrue;
                }
            } else {
                cent->bFootOnGround_Left = qtrue;
            }
        }
    } else {
        cent->bFootOnGround_Left  = qtrue;
        cent->bFootOnGround_Right = qtrue;
    }

    if (cent->currentState.eType == ET_PLAYER && !(cent->currentState.eFlags & EF_DEAD)) {
        CG_PlayerTeamIcon(&model, &cent->currentState);
    }


    if ((cent->currentState.eType == ET_MODELANIM || cent->currentState.eType == ET_MODELANIM_SKEL)
        && (cent->currentState.renderfx & RF_COOP_BOSS)
        && !(cent->currentState.eFlags & EF_DEAD)) {
        int iconType;
        /* The officer is additionally tagged "+additivedynamiclight" (RF_ADDITIVE_DLIGHT)
         * by the coop script as an officer marker. That bit is NOT set by default on
         * sentients (RF_SHADOW_PRECISE is -> it put the eagle over every actor AND player),
         * has no visual effect without an attached dlight, and the stock game.dll already
         * supports the token (a brand-new renderfx token would need an fgame rebuild this
         * build tree can't produce). It gets the eagle icon. */
        if (cent->currentState.renderfx & RF_ADDITIVE_DLIGHT) {
            iconType = 2; /* officer -> Reichsadler eagle */
        } else if (cent->currentState.renderfx & RF_LIGHTSTYLE_DLIGHT) {
            /* HZM coop [user 2026-08-21] SURRENDERED OVERRIDE: "the allied icon (same as
             * paratroopers) once they surrender". A surrendered german is still team german
             * until converted, so EF_AXIS is still set and the branch below would give him
             * the swastika - the opposite of what the icon must say ("this one is yours").
             * Script signals with +lightstyledynamiclight, the same reuse trick as the
             * officer's additive bit: visually inert without an attached dlight, and only
             * ever applied to map light entities otherwise - which can never carry
             * RF_COOP_BOSS, so this combination is unambiguous. Conversion removes the bit
             * and flips the team, after which the star draws through the normal path. */
            /* [user 2026-10-05] now its OWN icon: the star and a Balkenkreuz split diagonally,
             * "this one is surrendering" rather than "this one is ours" - he becomes ours when
             * recruited, which clears the bit and flips EF_AXIS, so the plain star takes over. */
            iconType = 3; /* surrendered -> star|cross badge, despite EF_AXIS */
        } else if (cent->currentState.eFlags & EF_AXIS) {
            iconType = 1; /* axis -> swastika */
        } else {
            iconType = 0; /* ally -> star */
        }
        CG_ActorOverheadIcon(&model, iconType);
    }

    if (s1->number == cg.snap->ps.clientNum) {
        if ((!cg.bFPSModelLastFrame && !bThirdPerson) || (cg.bFPSModelLastFrame && bThirdPerson)) {
            // reset the animations when toggling 3rd person
            for (i = 0; i < MAX_FRAMEINFOS; i++) {
                cent->animLast[i] = -1;
            }

            cent->animLastWeight = 0;
            cent->usageIndexLast = 0;

            cg.bFPSModelLastFrame = !bThirdPerson;
        }

        // player footsteps, walking/falling
        if (cg.bFPSOnGround != cg.predicted_player_state.walking) {
            cg.bFPSOnGround = cg.predicted_player_state.walking;
            if (cg.predicted_player_state.walking) {
                {
                    // [2026-08-21] TIERED VOLUME. Was a hardcoded 1.0 for every landing. Reads the
                    // shared severity latch so it agrees with the camera dip and the weapon dip on
                    // the same frame; falls back to a normal-strength landing if the latch is cold
                    // (this hook also runs in third person and while dead, where the first-person
                    // detector does not advance, so it must never go silent just because the latch
                    // has nothing for it).
                    float fSev = CG_GetLandingSeverity();
                    float fVol = (fSev > 0.0f) ? (0.55f + fSev * 0.65f) : 1.0f;
                    CG_LandingSound(cent, &model, fVol, 1);
                }
            } else {
                if (cent->iNextLandTime < cg.time) {
                    CG_Footstep(0, cent, &model, 1, 1);
                }

                cent->iNextLandTime = cg.time + 200;
            }
        }

        if (!bThirdPerson) {
            // first person view

            if (!(cg.predicted_player_state.pm_flags & PMF_CAMERA_VIEW)
                && (cg.snap->ps.stats[STAT_HEALTH] <= 0 || cg_animationviewmodel->integer)) {
                // use world position for this case
                CG_OffsetFirstPersonView(&model, qtrue);
            }

            // HZM coop [user 2026-09-13, bug-2569] FULL-BODY FIRST PERSON (prototype, cg_fpBody). Built HERE, while
            // `model` is still the world model with the server's animation and the networked surface bits - the lines
            // below swap it to the arms-only _fps tiki and wipe those bits. Submitted after the rig; see there.
            bCoopFpBody = CoopFpBodyBuild(cent, &model, &s_coopFpBodyDraw, &s_coopFpBodyShadow);
            bDemoPipBody = CG_DemoPipBody(cent, &model, &s_demoPipBody); // [demo-pip] seen from a teammate's eyes in the corner

            if (!cg.pLastPlayerWorldModel || cg.pLastPlayerWorldModel != model.tiki) {
                qhandle_t hModel;
                char      fpsname[128];

                COM_StripExtension(model.tiki->a->name, fpsname, sizeof(fpsname));
                {
                    // HZM coop [bug-14439] the hatless twin (<skin>_nohat, bug-1545) has no arms of its own: it wears the
                    // sleeves of <skin>. Without this every uniform of the Armory got the US jacket of american_army.
                    size_t iLen = strlen(fpsname);
                    if (iLen > 6 && !Q_stricmp(fpsname + iLen - 6, "_nohat")) {
                        fpsname[iLen - 6] = 0;
                    }
                }
                Q_strcat(fpsname, sizeof(fpsname), "_fps.tik");

                // (some uniforms have no arms: ask first, a failed registration prints an error)
                hModel = cgi.FS_ReadFile(fpsname, NULL, qtrue) > 0 ? cgi.R_RegisterModel(fpsname) : 0;
                if (hModel) {
                    cg.hPlayerFPSModelHandle = hModel;
                    cg.pPlayerFPSModel       = cgi.R_Model_GetHandle(hModel);
                    if (!cg.pPlayerFPSModel) {
                        cg.pPlayerFPSModel = model.tiki;
                    }
                } else {
                    if (cg.snap->ps.stats[STAT_TEAM] == TEAM_AXIS) {
                        hModel = cgi.R_RegisterModel(CG_GetPlayerLocalModelTiki(dm_playergermanmodel->resetString));
                    } else {
                        hModel = cgi.R_RegisterModel(CG_GetPlayerLocalModelTiki(dm_playermodel->resetString));
                    }

                    if (hModel) {
                        cg.hPlayerFPSModelHandle = hModel;
                        cg.pPlayerFPSModel       = cgi.R_Model_GetHandle(hModel);

                        if (!cg.pPlayerFPSModel) {
                            cg.pPlayerFPSModel = model.tiki;
                        }
                    } else {
                        cg.hPlayerFPSModelHandle = cgs.model_draw[s1->modelindex];
                        cg.pPlayerFPSModel       = model.tiki;
                    }
                }

                cg.pLastPlayerWorldModel = model.tiki;
            }

            model.tiki   = cg.pPlayerFPSModel;
            model.hModel = cg.hPlayerFPSModelHandle;
            memset(model.surfaces, 0, sizeof(model.surfaces));

            // HZM coop [user 2026-08-23, bug-2080] RE-APPLY THE ARMORY GLOVE IN FIRST PERSON.
            //
            // The memset directly above is why 1P needs its own line at all. The third-person glove
            // rides in the player entity's per-surface bits, but this function swaps to a DIFFERENT
            // tiki (<skin>_fps.tik) whose surface indices do not correspond, so it clears the array
            // wholesale - correctly. Without re-applying here, a player would see gloved hands on
            // their own body in third person and bare hands down the sights, which is worse than
            // having no gloves at all.
            //
            // The index arrives as coop_gloveIdx, a plain integer with no embedded quote, which the
            // server pushes on change. The whole coop_ namespace is prefix-allowed by
            // cg_servercmds_filter.cpp:173, so the wire is the same proven one coop_coverSide uses.
            //
            // Bit layout must match MDL_SURFACE_SKININDEX in q_shared.h exactly: bits 0-1 carry the
            // low two, bit 6 the high one. Writing the composed byte rather than calling the macro
            // in reverse keeps the two definitions adjacent in review.
            {
                static cvar_t *pGloveIdx = NULL;
                int            g;

                if (!pGloveIdx) {
                    pGloveIdx = cgi.Cvar_Get("coop_gloveIdx", "0", 0);
                }
                g = pGloveIdx->integer;
                // HZM-MP-BEGIN(mp_glove_cvar)
                // E3 [MP armories slice 2, plan 4] - in an MP session, read the MP glove cvar
                // instead of coop_gloveIdx. gloves.scr stuffs coop_gloveIdx only on change, so an
                // MP write would stick into the next coop map. coop_mp_glove is MP-only and zeroed
                // when the MP session ends. Coop never sets coop_mp_session, so the coop path is
                // byte-for-byte identical to what it was before this block.
                {
                    static cvar_t *pMpSession = NULL;
                    static cvar_t *pMpGlove   = NULL;
                    if (!pMpSession) {
                        pMpSession = cgi.Cvar_Get("coop_mp_session", "0", 0);
                    }
                    if (pMpSession->integer == 1) {
                        if (!pMpGlove) {
                            pMpGlove = cgi.Cvar_Get("coop_mp_glove", "0", 0);
                        }
                        g = pMpGlove->integer;
                    }
                }
                // HZM-MP-END(mp_glove_cvar)
                if (g > 0 && g <= 7 && model.tiki) {
                    static const char *kHandSurfaces[3] = {"triggerhand", "lefthand", "garandhand"};
                    int                bits             = (g & 3) | ((g & 4) << 4);
                    int                i;

                    for (i = 0; i < 3; i++) {
                        int sn = cgi.Surface_NameToNum(model.tiki, kHandSurfaces[i]);
                        if (sn >= 0 && sn < MAX_MODEL_SURFACES) {
                            model.surfaces[sn] = (byte)bits;
                        }
                    }
                }
            }

            CG_ViewModelAnimation(&model);
            model.renderfx |= RF_FRAMELERP;
            // must run BEFORE ForceUpdatePose - that is what applies the bone controllers - and
            // AFTER the tiki has been swapped to the FPS model, so the bone indices resolve against
            // the right skeleton.
            CoopFingerLife(&model);
            cgi.ForceUpdatePose(&model);

            if ((cent->currentState.eFlags & EF_UNARMED) || cg_drawviewmodel->integer <= 1
                || (!CG_HzmScopeRaiseOwns() && cg.snap->ps.stats[STAT_INZOOM]) || cg.snap->ps.stats[STAT_HEALTH] <= 0
                || (!CG_HzmScopeRaiseOwns() && CG_HzmScopeActive())
                || (CG_DemoHudMode() == 3 && !CG_DemoCamActive())) { // HZM coop - demo clean shot: no arms either; [bug-3462] the gun stays down while the scope view eases out; [scopes1025] PiP raise keeps it
                // unarmed or zooming, hide the arms
                CoopGunVisNote(&s_coopArmsVis, 1, "HIDE-ARMS", (cent->currentState.eFlags & EF_UNARMED) ? 1 : 0);
                for (i = 0; i < MAX_MODEL_SURFACES; i++) {
                    model.surfaces[i] |= MDL_SURFACE_NODRAW;
                }
            } else {
                CoopGunVisNote(&s_coopArmsVis, 0, "SHOW-ARMS", (cent->currentState.eFlags & EF_UNARMED) ? 1 : 0);
                // show/hide the garand hand depending if it's a rifle or not
                // so the hand can hold the rifle correctly

                const char *weaponstring = "";
                int         iSurfaceNum;

                if (cg.snap->ps.activeItems[1] >= 0) {
                    weaponstring = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
                }

                // [user 2026-08-21] VARIANT-SAFE. A skin variant is named "<Base Gun> (<Finish>)",
                // so a whole-string compare against a base name misses all 247 of them. This is the
                // fourth site to need it, after the ADS tune, the viewmodel anim prefix and the
                // third-person magazine - so it is worth stating the rule plainly: ANY comparison
                // against a weapon name must strip the suffix first.
                {
                    char vbase[64];
                    if (CoopStripSkinSuffix(weaponstring, vbase, sizeof(vbase))) {
                        weaponstring = vbase;
                    }
                }
                if (!Q_stricmp(weaponstring, "M1 Garand") || !Q_stricmp(weaponstring, "Springfield '03 Sniper")
                    || !Q_stricmp(weaponstring, "Mauser KAR 98K") || !Q_stricmp(weaponstring, "KAR98 - Sniper")) {
                    // show the garand hands

                    iSurfaceNum = cgi.Surface_NameToNum(model.tiki, "lefthand");
                    if (iSurfaceNum >= 0) {
                        model.surfaces[iSurfaceNum] |= MDL_SURFACE_NODRAW;
                    }

                    iSurfaceNum = cgi.Surface_NameToNum(model.tiki, "garandhand");
                    if (iSurfaceNum >= 0) {
                        model.surfaces[iSurfaceNum] &= ~MDL_SURFACE_NODRAW;
                    }
                } else {
                    // hide the garand hands

                    iSurfaceNum = cgi.Surface_NameToNum(model.tiki, "garandhand");
                    if (iSurfaceNum >= 0) {
                        model.surfaces[iSurfaceNum] |= MDL_SURFACE_NODRAW;
                    }

                    iSurfaceNum = cgi.Surface_NameToNum(model.tiki, "lefthand");
                    if (iSurfaceNum >= 0) {
                        model.surfaces[iSurfaceNum] &= ~MDL_SURFACE_NODRAW;
                    }
                }

                // HZM coop - ADS off-hand HIDE. The raised aim poses bake the support (off) hand for a
                // different gun's foregrip, so on many weapons it hovers off the gun while aiming. Instead
                // of re-posing every weapon, just HIDE the support hand while aiming down the sights (the
                // trigger hand + gun stay, sight alignment + tuning unchanged). Covers both the normal
                // "lefthand" and the rifle "garandhand" support surfaces. Toggle: cg_adsHideOffHand 0.
                // ONLY while the steady aim pose (VM_ANIM_CHARGE) is playing - during a bolt rechamber,
                // reload, or weapon switch the vm anim changes away from charge, so the support hand
                // re-appears to work the bolt / magazine (bolt rifles like the Kar98 need this).
                {
                    // [user 2026-08-21] "my shoulders seem to jump in first person where I am coming
                    // out of ADS and after reloading" - and, almost certainly, the long-running
                    // "leaving ADS is a jolt" report as well.
                    //
                    // THE JOLT WAS NEVER MOTION. A live trace showed the camera perfectly still
                    // (dPos 0.00 on every frame of the transition) and the ADS pose factor decaying
                    // as a clean exponential. Nothing moved. What changed was GEOMETRY: this block
                    // NODRAWs a whole arm and the sleeve, and the gate was CG_AimingDownSights(),
                    // which is the raw BUTTON state. Release the button and the arm reappears in a
                    // single frame while the pose still has ~350ms of travel left - an arm popping
                    // into existence mid-transition, which no amount of camera or blend smoothing
                    // could ever have fixed. That is why nine fixes aimed at motion did nothing.
                    //
                    // Gate on the EASED pose factor instead, with hysteresis: hide once the weapon is
                    // genuinely up (>0.80) and do not restore until it is nearly back down (<0.12).
                    // The pop still exists - MDL_SURFACE_NODRAW is binary and a surface cannot fade -
                    // but it now happens when the arm is back where it belongs and mostly occluded by
                    // the weapon, instead of at the most visible moment of the whole animation.
                    //
                    // The anim condition stays: during a bolt rechamber, reload or switch the vm anim
                    // leaves charge and the support hand MUST return to work the bolt (Kar98 et al).
                    // That pop is motivated by an action on screen, so it reads as intent.
                    // [user 2026-08-21] "my left hand disappears with the thompson when I go down
                    // ADS" - then, importantly: "I had specifically enabled that for specific weapons
                    // when in ADS before specifically... it was waaaay back when we did ads tuning."
                    //
                    // The record backs that up. autoexec.cfg documents cg_adsHideOffHand 1 as a
                    // DELIBERATE global default: "the raised aim poses bake the off-hand for a
                    // different gun's foregrip, so on many weapons it hovers off the gun; hiding it
                    // leaves a clean trigger-hand + gun sight picture."
                    //
                    // A first pass here made it opt-IN with an empty default, which silently disabled
                    // a working feature on every weapon to fix one. Inverted: this is now an opt-OUT.
                    // Hiding stays on by default exactly as tuned, and only the named weapons keep
                    // their support hand. Add one when its hand looks correct without hiding:
                    //     cg_adsHideOffHandSkip "Thompson,Sten Gun"
                    cvar_t *pHideOff  = cgi.Cvar_Get("cg_adsHideOffHand", "1", CVAR_ARCHIVE);
                    cvar_t *pHideSkip = cgi.Cvar_Get("cg_adsHideOffHandSkip", "Thompson", CVAR_ARCHIVE);
                    static qboolean s_bOffHandHidden = qfalse;
                    float           fAdsPose         = CG_AdsPoseFactor();
                    qboolean        bSkipThisGun     = qfalse;
                    qboolean        bHandBusy        = qfalse;

                    if (pHideSkip && pHideSkip->string && pHideSkip->string[0]
                        && cg.snap->ps.activeItems[1] >= 0) {
                        const char *pszWeap = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
                        char        szBase[64];

                        // variant-safe: a skin variant is "<Base Gun> (<Finish>)", so a raw compare
                        // would miss every one of them.
                        if (CoopStripSkinSuffix(pszWeap, szBase, sizeof(szBase))) {
                            pszWeap = szBase;
                        }
                        if (pszWeap && pszWeap[0] && strstr(pHideSkip->string, pszWeap)) {
                            bSkipThisGun = qtrue;
                        }
                    }

                    if (fAdsPose > 0.80f) {
                        s_bOffHandHidden = qtrue;
                    } else if (fAdsPose < 0.12f) {
                        s_bOffHandHidden = qfalse;
                    }
                    // [user 2026-08-21, MEASURED] THE SHOULDER POP.
                    //
                    // This used to require iViewModelAnim == VM_ANIM_CHARGE. A live trace killed that:
                    //     t=46275  vmanim=2  pose=0.547   <- aiming
                    //     t=46992  vmanim=1  pose=0.549   <- vmanim ALREADY back to idle
                    // The server flips the anim index to IDLE the instant the aim button is released,
                    // while the eased pose factor still has half its travel left. So the CHARGE term
                    // went false at pose ~0.55 and an entire arm plus the sleeve popped back into
                    // existence mid-transition - which is why the pose-based hysteresis added earlier
                    // did nothing at all: the anim term was overriding it every time. The same term
                    // fires the moment a reload starts, which is the other event the user reported.
                    //
                    // The anim check does earn its place - the support hand MUST come back to work a
                    // bolt or a magazine - so test for THAT rather than for CHARGE. Returning to idle
                    // is not a reason to un-hide; starting a reload is. The pose hysteresis now
                    // actually governs the transition, so the hand reappears at pose < 0.12, with the
                    // weapon back at the hip where the change is least visible.
                    {
                        // [user 2026-08-21] "on one of the loads the hand didnt even pull the
                        // slide/rail back on the stg44" - this read cg.snap->ps.iViewModelAnim, the
                        // SERVER's value. The coop idle flourish injects `rechamber` CLIENT-side, so
                        // the server still says IDLE, bHandBusy stayed false, and the support hand
                        // remained hidden while a bolt-pull animation played: the gesture with no
                        // hand performing it. Read what is actually PLAYING (g_iLastVMAnim, which the
                        // flourish writes) and fall back to the server value if the anim system has
                        // not been initialised yet.
                        int iVA = (cgi.anim && cgi.anim->g_iLastVMAnim >= 0)
                                      ? cgi.anim->g_iLastVMAnim : cg.snap->ps.iViewModelAnim;

                        bHandBusy = (iVA == VM_ANIM_RELOAD || iVA == VM_ANIM_RELOAD_SINGLE
                                     || iVA == VM_ANIM_RELOAD_END || iVA == VM_ANIM_RECHAMBER
                                     || iVA == VM_ANIM_PULLOUT || iVA == VM_ANIM_PUTAWAY)
                                        ? qtrue : qfalse;
                    }
                    if (pHideOff && pHideOff->integer && !bSkipThisGun && s_bOffHandHidden
                        && !bHandBusy
                        && !(CG_AdsRigSolveOwns() && !cgi.Cvar_Get("cg_adsHideOffHandRig", "0", CVAR_ARCHIVE)->integer)) {
                        iSurfaceNum = cgi.Surface_NameToNum(model.tiki, "lefthand");
                        if (iSurfaceNum >= 0) {
                            model.surfaces[iSurfaceNum] |= MDL_SURFACE_NODRAW;
                        }
                        iSurfaceNum = cgi.Surface_NameToNum(model.tiki, "garandhand");
                        if (iSurfaceNum >= 0) {
                            model.surfaces[iSurfaceNum] |= MDL_SURFACE_NODRAW;
                        }
                        // also hide the off-arm: "viewsleeves" is the forearm/sleeve geometry that was
                        // left dangling once the support hand was hidden. Leaves trigger hand + gun only.
                        iSurfaceNum = cgi.Surface_NameToNum(model.tiki, "viewsleeves");
                        if (iSurfaceNum >= 0) {
                            model.surfaces[iSurfaceNum] |= MDL_SURFACE_NODRAW;
                        }
                    }
                }
            }

            if (!(s1->eFlags & EF_CLIMBWALL)) {
                // when the player is not climbing ladders show the entity
                model.renderfx |= RF_DEPTHHACK;
            }

            if (!(cg.predicted_player_state.pm_flags & PMF_CAMERA_VIEW)) {
                if (cg.snap->ps.stats[STAT_HEALTH] > 0 && !cg_animationviewmodel->integer) {
                    CG_OffsetFirstPersonView(&model, qfalse);
                    CG_QDMotion_ViewModel(&model); // HZM coop [quick-draw motion] pistol raise / primary regrip
                }

                AnglesToAxis(cg.refdefViewAngles, cg.refdef.viewaxis);
            }

            model.renderfx &= ~(RF_FIRST_PERSON | RF_THIRD_PERSON);
            // set the first person render flag
            model.renderfx |= RF_FIRST_PERSON;

            {   // HZM coop - dev-only close viewmodel camera: cg_vmDbgF / cg_vmDbgR / cg_vmDbgU move the gun + hands along the view axes (all 0 = off).
                // cg_vmDbgFix 1 (cg_view.c) also zeroes the weapon view kick and cg_adsRecoil is zeroed by the harness.
                static cvar_t *pDF = NULL, *pDR = NULL, *pDU = NULL;
                if (!pDF) {
                    pDF = cgi.Cvar_Get("cg_vmDbgF", "0", 0);
                    pDR = cgi.Cvar_Get("cg_vmDbgR", "0", 0);
                    pDU = cgi.Cvar_Get("cg_vmDbgU", "0", 0);
                }
                if (pDF->value != 0.0f || pDR->value != 0.0f || pDU->value != 0.0f) {
                    VectorMA(model.origin, pDF->value, cg.refdef.viewaxis[0], model.origin);
                    VectorMA(model.origin, -pDR->value, cg.refdef.viewaxis[1], model.origin);
                    VectorMA(model.origin, pDU->value, cg.refdef.viewaxis[2], model.origin);
                }
            }
        }
    }

    model.reType = RT_MODEL;
    /* [user 2026-08-22, bug-2049] Record whether the LOCAL player's first-person model is
       actually submitted this frame. Edge-triggered like the other two, and scoped to the local
       player in first person so it can never spam on world entities. renderfx is printed raw
       because RF_DONTDRAW is set by the script `hide` command - if that bit is the one set, the
       question becomes WHO hid the player, which is a script search rather than an engine one. */
    if (s1->number == cg.snap->ps.clientNum && !bThirdPerson) {
        int bSkipped = ((s1->renderfx & RF_DONTDRAW) || bCoopHideDraw) ? 1 : 0;

        if (s_coopDrawVis != bSkipped) {
            if (!s_pGunVis) { s_pGunVis = cgi.Cvar_Get("coop_gunVisTrace", "0", CVAR_ARCHIVE); }
            if (s_pGunVis->integer) {
                cgi.Printf("^~^~^ GUNVIS t=%d %s renderfx=0x%x dontdraw=%d hidedraw=%d "
                           "inzoom=%d unarmed=%d health=%d pmflags=0x%x\n",
                           cg.time, bSkipped ? "SKIP-DRAW" : "DO-DRAW",
                           s1->renderfx,
                           (s1->renderfx & RF_DONTDRAW) ? 1 : 0,
                           bCoopHideDraw ? 1 : 0,
                           cg.snap ? cg.snap->ps.stats[STAT_INZOOM] : -1,
                           (s1->eFlags & EF_UNARMED) ? 1 : 0,
                           cg.snap ? cg.snap->ps.stats[STAT_HEALTH] : -1,
                           cg.snap ? cg.snap->ps.pm_flags : 0);
            }
            s_coopDrawVis = bSkipped;
        }
    }
    if (!(s1->renderfx & RF_DONTDRAW) && !bCoopHideDraw) {
        cgi.R_Model_GetHandle(model.hModel);
        if (VectorCompare(model.origin, vec3_origin)) {
            g_dfFallback[s1->number] = cg.time;
            VectorCopy(s1->origin, model.origin);
            AngleVectors(s1->angles, model.axis[0], model.axis[1], model.axis[2]);
        }

        // HZM coop [user 2026-08-20] BLOOD ON THE GUN. Darken the weapon toward a dried red-brown
        // in proportion to how much blood it has picked up at knife range. This is a TINT, not a
        // decal: a decal cannot be projected onto the view weapon, which renders in its own
        // projection, and per-gun bloodied textures would mean authoring art for all 69 weapons.
        // Only the first-person weapon is tinted - the third-person model other players see is
        // untouched, so this is purely local flavour and cannot desync anything.
        // [2026-08-21] MULTIPLY into whatever colour the entity already carries rather than
        // overwriting it - the previous version stomped cent->color, which other systems set.
        // Also excluded on a turret: vehicleturret.cpp sets RF_DEPTHHACK on the turret viewmodel
        // too, and that is not the player's weapon.
        if ((model.renderfx & RF_DEPTHHACK) && CG_GunBlood() > 0.01f && cg.snap
            && !(cg.snap->ps.pm_flags & PMF_TURRET)) {
            float b = CG_GunBlood();
            if (b > 1.0f) { b = 1.0f; }
            model.shaderRGBA[0] = (byte)(model.shaderRGBA[0] * (1.0f - 0.16f * b));
            model.shaderRGBA[1] = (byte)(model.shaderRGBA[1] * (1.0f - 0.59f * b));
            model.shaderRGBA[2] = (byte)(model.shaderRGBA[2] * (1.0f - 0.63f * b));
        }

        // add to refresh list
        // HZM coop [user 2026-08-21] SURFACE PROBE. Publish which of the hand/sleeve surfaces are
        // actually NODRAW at SUBMIT time - after every system that writes them has had its say.
        // Two of them do: the retail garand-hand swap (which SHOWS lefthand or garandhand by weapon)
        // and the coop ADS off-hand hide (which hides lefthand, garandhand AND viewsleeves). The
        // reported "shoulders jump" is not motion - the camera measured dead still and the bones
        // moved ~1 unit - so geometry appearing is the remaining candidate, and this records exactly
        // which surface flips and at what ADS pose.
        {
            static const char *kProbeSurf[5] = {"lefthand", "garandhand", "viewsleeves",
                                                "triggerhand", "sleeves"};
            int p;

            g_iCoopSurfMask = 0;
            for (p = 0; p < 5; p++) {
                int sn = cgi.Surface_NameToNum(model.tiki, kProbeSurf[p]);
                if (sn >= 0) {
                    g_iCoopSurfMask |= (1 << (p * 2));                       /* exists */
                    if (model.surfaces[sn] & MDL_SURFACE_NODRAW) {
                        g_iCoopSurfMask |= (1 << (p * 2 + 1));               /* hidden */
                    }
                }
            }
        }
        CG_EaTankTreads(cent, &model); // [eafull r9] (EA FIDELITY C334) Panzer wheels / treads by distance
        CG_HZM_AircraftView(cent, &model); // HZM coop [aircraft 2026-10-05] fog see-through, debug log
        if (cg.snap && s1->parent == cg.snap->ps.clientNum && (model.renderfx & RF_FIRST_PERSON) && model.tiki) {
            CG_CoopMuzzleHazeProbe(&model); // HZM coop [haze-muzzle 2026-10-25] where the barrel is on screen
            CG_CoopBipodProbe(&model);      // [v1.10.53] bipod foot vs the support's top (braced)
            if (bCoopHandGun) {
                CG_HzmScopeEyeHide(&model);  // [scopehold] the ZF4 eyecup that covers the glass at the eye (G43 Sniper, StG44 Scoped)
                CG_ScopeOcularGun(&model);   // [scopehold] the lens centre from the RIFLE as drawn (it rides the left hand through a bolt / reload)
            }
        }
        CG_DemoFxOutline(cent, &model); // HZM coop [demo-fx] demo outlines (B): after the corner view's body copy, so that stays plain
        g_dfAdded[s1->number] = cg.time;
        VectorCopy(model.origin, g_dfDrawOrg[s1->number]);
        if (s1->number == g_dfWatch[0]) {
            g_dfLastRef[0] = model;
        } else if (s1->number == g_dfWatch[1]) {
            g_dfLastRef[1] = model;
        }
        if (s1->surfaces[30] & 0x01) {
            // [dismember-74] the DRAWN pose of a limb piece, for the drawn-vs-rest check against the server's LIMBREST:
            // the cut joint and the next joint down the limb as the renderer will place them (same table as the game's
            // s_coopLimbRoot / nextName). Logged once per 3 s per piece under cg_hzmPieceDbg.
            static cvar_t     *pPose = NULL;
            static int         s_poseSeen[MAX_GENTITIES];
            static const char *const s_root[12] = {"Bip01 R UpperArm", "Bip01 R Forearm", "Bip01 L UpperArm", "Bip01 L Forearm",
                                                   "Bip01 R Thigh",    "Bip01 R Calf",    "Bip01 L Thigh",    "Bip01 L Calf",
                                                   "Bip01 R Hand",     "Bip01 L Hand",    "Bip01 R Foot",     "Bip01 L Foot"};
            if (!pPose) {
                pPose = cgi.Cvar_Get("cg_hzmPieceDbg", "0", 0);
            }
            if (pPose->integer && model.tiki && s_poseSeen[s1->number] != 1 + cg.time / 3000) {
                int         cut = (s1->surfaces[30] >> 4) & 0xf, side = cut < 8 ? cut / 2 : cut - 8, tR, tN = -1, k;
                const char *nn  = NULL;
                vec3_t      pr, pn, ax;

                s_poseSeen[s1->number] = 1 + cg.time / 3000;
                if (cut < 12) {
                    nn = cut < 8 ? ((cut & 1) ? s_root[8 + side] : s_root[cut + 1]) : NULL;
                    if (cut >= 10) {
                        nn = side == 2 ? "Bip01 R Toe0" : "Bip01 L Toe0";
                    }
                    tR = cgi.Tag_NumForName(model.tiki, s_root[cut]);
                    if (nn) {
                        tN = cgi.Tag_NumForName(model.tiki, nn);
                    }
                    if (tR >= 0) {
                        orientation_t oR = cgi.TIKI_Orientation(&model, tR), oN;
                        VectorCopy(model.origin, pr);
                        for (k = 0; k < 3; k++) {
                            VectorMA(pr, oR.origin[k] * model.scale, model.axis[k], pr);
                        }
                        VectorClear(ax);
                        if (tN >= 0) {
                            oN = cgi.TIKI_Orientation(&model, tN);
                            VectorCopy(model.origin, pn);
                            for (k = 0; k < 3; k++) {
                                VectorMA(pn, oN.origin[k] * model.scale, model.axis[k], pn);
                            }
                            VectorSubtract(pn, pr, ax);
                            VectorNormalize(ax);
                        }
                        cgi.Printf("PIECEPOSE ent=%d cut=%d tilt=%.0f axis=(%.2f %.2f %.2f) joint=(%.1f %.1f %.1f) org=(%.1f %.1f %.1f)\n",
                                   s1->number, cut, RAD2DEG(asin(fabs(ax[2]) > 1.0f ? 1.0f : fabs(ax[2]))), ax[0], ax[1], ax[2],
                                   pr[0], pr[1], pr[2], model.origin[0], model.origin[1], model.origin[2]);
                    }
                }
            }
        }
        if (hzmBleedKind) {
            vec3_t bp;
            int    kB, iSp = cgi.Tag_NumForName(model.tiki, "Bip01 Spine1");
            VectorCopy(model.origin, bp);
            if (iSp >= 0) {
                orientation_t oSp = cgi.TIKI_Orientation(&model, iSp);
                for (kB = 0; kB < 3; kB++) {
                    VectorMA(bp, oSp.origin[kB] * model.scale, model.axis[kB], bp);
                }
            }
            bp[2] = hzmBleedZ;
            void CG_HZMWaterHitEnt(const vec3_t pos, int kind, int ent);     // cg_view.c (not in cg_local.h: that would rebuild every file)
            CG_HZMWaterHitEnt(bp, hzmBleedKind, s1->number);
        }
        cgi.R_AddRefEntityToScene(&model, s1->parent);
        if (bCoopHandGun && cg.snap && s1->parent == cg.snap->ps.clientNum && (model.renderfx & RF_FIRST_PERSON)) {
            void CG_Engrave_AddToGun(const refEntity_t *gun);
            CG_Engrave_AddToGun(&model); // HZM coop [engraving] the player's words on the gun in hand (cg_engrave.c)
        } else if (model.tiki && !(model.renderfx & (RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DONTDRAW))) {
            void CG_Engrave_AddToWorldGun(const refEntity_t *gun, int owner);
            CG_Engrave_AddToWorldGun(&model, s1->parent); // HZM coop [bug-14037] the emblem of a finish on every other gun
        }

        // HZM coop [bug-2569] THE BODY COPIES GO IN AFTER THE RIG, AND ONLY WITH IT. RE_GetRenderEntity returns the FIRST
        // refEntity with this entity number (tr_scene.c:1038-1040) and CG_AttachEntity takes the weapon's tag pose from
        // it (:992-1000). Submitted first, the gun, the magazines and the parked sidearm would all attach to the WORLD
        // body and every row of s_adsGunTune would be wrong. Parent ENTITYNUM_NONE: neither copy is anyone's parent.
        if (bDemoPipBody) {
            cgi.R_AddRefEntityToScene(&s_demoPipBody, ENTITYNUM_NONE); // [demo-pip] RF_HZM_PIPONLY: the corner view only
        }
        if (bCoopFpBody) {
            static cvar_t *pFpShadow = NULL;
            if (!pFpShadow) {
                pFpShadow = cgi.Cvar_Get("cg_fpBodyShadow", "1", CVAR_ARCHIVE);
            }
            if (!s_coopFpMirrorOnly) {
                cgi.R_AddRefEntityToScene(&s_coopFpBodyDraw, ENTITYNUM_NONE);
            }
            if (pFpShadow->integer || s_coopFpMirrorOnly) {
                cgi.R_AddRefEntityToScene(&s_coopFpBodyShadow, ENTITYNUM_NONE);
            }
        }
    }

    if (hzmPoseShift[0] != 0.0f || hzmPoseShift[1] != 0.0f || hzmPoseShift[2] != 0.0f) {
        // HZM [omahawater] fire and smoke aboard a hull the swell lifts go with her
        vec3_t keep;

        VectorCopy(cent->lerpOrigin, keep);
        VectorAdd(cent->lerpOrigin, hzmPoseShift, cent->lerpOrigin);
        CG_UpdateEntityEmitters(s1->number, &model, cent);
        VectorCopy(keep, cent->lerpOrigin);
    } else {
        CG_UpdateEntityEmitters(s1->number, &model, cent);
    }

    // HZM coop [225] - the hidden 1P viewmodel still processes its frame commands for the FIRE
    // SOUND (bug-315 kept them), but its VISUAL commands (tagdlight + tagspawnlinked muzzle
    // flash) spawned at the player's eyes-bone gun - "the burst comes from the left" while the
    // real turret flashes at its own barrel (shot0020). Mute non-sound commands for the whole
    // command dispatch below when this entity is the draw-skipped viewmodel.
    cg_bCoopMuteVisualCmds = bCoopHideDraw;

    if (s1->usageIndex == cent->usageIndexLast) {
        // process the exit commands of the last animations
        for (i = 0; i < MAX_FRAMEINFOS; i++) {
            if ((cent->animLastWeight >> i) & 1) {
                if (!model.frameInfo[i].weight || model.frameInfo[i].index != cent->animLast[i]) {
                    CG_ProcessEntityCommands(TIKI_FRAME_EXIT, cent->animLast[i], s1->number, &model, cent);
                }
            }
        }
    }

    for (i = 0; i < MAX_FRAMEINFOS; i++) {
        // process the entry commands of the current anim
        if (model.frameInfo[i].weight) {
            if (!((cent->animLastWeight >> i) & 1) || model.frameInfo[i].index != cent->animLast[i]) {
                CG_ProcessEntityCommands(TIKI_FRAME_ENTRY, model.frameInfo[i].index, s1->number, &model, cent);
                if (cent->animLastTimes[i] == -1) {
                    cent->animLast[i]      = model.frameInfo[i].index;
                    cent->animLastTimes[i] = model.frameInfo[i].time;
                } else {
                    cent->animLastTimes[i] = 0;
                }
            }

            CG_ClientCommands(&model, cent, i);
        }

        cent->animLastTimes[i] = model.frameInfo[i].time;
        cent->animLast[i]      = model.frameInfo[i].index;

        if (model.frameInfo[i].weight) {
            cent->animLastWeight |= 1 << i;
        } else {
            cent->animLastWeight &= ~(1 << i);
        }
    }

    cg_bCoopMuteVisualCmds = qfalse; // HZM coop [225] - never leak the mute past this entity

    cent->usageIndexLast = cent->currentState.usageIndex;
}
