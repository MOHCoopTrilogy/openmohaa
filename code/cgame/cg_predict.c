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
// this file generates cg.predicted_player_state by either
// interpolating between snapshots from the server or locally predicting
// ahead the client's movement. It also handles local physics interaction,
// like fragments bouncing off walls
//
// ADDITIONS:
// - CG_InterpolatePlayerState() footer: Interpolate the lean angles

#include "cg_local.h"

static pmove_t cg_pmove;

static int        cg_numSolidEntities;
static centity_t *cg_solidEntities[MAX_ENTITIES_IN_SNAPSHOT];
static int        cg_numTriggerEntities;

// static	centity_t	*cg_triggerEntities[MAX_ENTITIES_IN_SNAPSHOT];

/*
====================
CG_BuildSolidList

When a new cg.snap has been set, this function builds a sublist
of the entities that are actually solid, to make for more
efficient collision detection
====================
*/
void CG_BuildSolidList(void)
{
    int            i;
    centity_t     *cent;
    snapshot_t    *snap;
    entityState_t *ent;

    cg_numSolidEntities   = 0;
    cg_numTriggerEntities = 0;

    if (cg.nextSnap && !cg.nextFrameTeleport && !cg.thisFrameTeleport) {
        snap = cg.nextSnap;
    } else {
        snap = cg.snap;
    }

    for (i = 0; i < snap->numEntities; i++) {
        cent = &cg_entities[snap->entities[i].number];
        ent  = &cent->currentState;

        if (ent->eType == ET_ITEM || ent->eType == ET_PUSH_TRIGGER || ent->eType == ET_TELEPORT_TRIGGER) {
            /*
                           cg_triggerEntities[cg_numTriggerEntities] = cent;
                           cg_numTriggerEntities++;
            */
            continue;
        }

        if (cent->nextState.solid) {
            cg_solidEntities[cg_numSolidEntities] = cent;
            cg_numSolidEntities++;
            continue;
        }
    }
}

int CG_GetBrushEntitiesInBounds(int iMaxEnts, centity_t** pEntList, const vec3_t vMins, const vec3_t vMaxs)
{
    int i;
    int iEntCount;
    clipHandle_t cmodel;
    vec3_t vEntMins, vEntMaxs;
    centity_t* cent;

    iEntCount = 0;
    for (i = 0; i < cg_numSolidEntities; i++) {
        cent = cg_solidEntities[i];
        if (cent->currentState.solid != SOLID_BMODEL) {
            continue;
        }

        cmodel = cgi.CM_InlineModel(cent->currentState.modelindex);
        cgi.R_GetInlineModelBounds(cmodel, vEntMins, vEntMaxs);
        if (cent->lerpAngles[0] || cent->lerpAngles[1] || cent->lerpAngles[2]) {
            CalculateRotatedBounds(cent->lerpAngles, vEntMins, vEntMaxs);
        }

        VectorAdd(vEntMins, cent->lerpOrigin, vEntMins);
        VectorAdd(vEntMaxs, cent->lerpOrigin, vEntMaxs);

        if (vEntMins[0] <= vMaxs[0] && vEntMaxs[0] >= vMins[0]
            && vEntMins[1] <= vMaxs[1] && vEntMaxs[1] >= vMins[1]
            && vEntMins[2] <= vMaxs[2] && vEntMaxs[2] >= vMins[2]) {
            pEntList[iEntCount++] = cent;
            if (iEntCount >= iMaxEnts) {
                return iEntCount;
            }
        }
    }

    return iEntCount;
}

/*
====================
CG_ClipMoveToEntities

====================
*/
void CG_ClipMoveToEntities(
    const vec3_t start,
    const vec3_t mins,
    const vec3_t maxs,
    const vec3_t end,
    int          skipNumber,
    int          mask,
    trace_t     *tr,
    qboolean     cylinder
)
{
    int            i;
    trace_t        trace;
    entityState_t *ent;
    clipHandle_t   cmodel;
    vec3_t         bmins, bmaxs;
    vec3_t         origin, angles;
    centity_t     *cent;

    for (i = 0; i < cg_numSolidEntities; i++) {
        cent = cg_solidEntities[i];
        ent  = &cent->currentState;

        if (ent->number == skipNumber) {
            continue;
        }

        // HZM coop (player report 51C05C): a dead actor is CONTENTS_WEAPONCLIP on the server (Actor::BecomeCorpse), but
        // the snapshot only carries its box and every box is clipped as CONTENTS_BBOX here, so a joiner's prediction
        // ran into bodies the server let him walk through. Same rule as the server's: only masks with weaponclip hit it.
        if ((ent->eFlags & EF_DEAD) && ent->number >= MAX_CLIENTS && ent->solid != SOLID_BMODEL
            && !(mask & CONTENTS_WEAPONCLIP)) {
            continue;
        }

        if (ent->solid == SOLID_BMODEL) {
            // special value for bmodel
            cmodel = cgi.CM_InlineModel(ent->modelindex);
            if (!cmodel) {
                continue;
            }
        } else {
            IntegerToBoundingBox(ent->solid, bmins, bmaxs);
            cmodel = cgi.CM_TempBoxModel(bmins, bmaxs, CONTENTS_BBOX);
        }

        VectorCopy(cent->lerpOrigin, origin);
        if (ent->eFlags & EF_LINKANGLES) {
            VectorCopy(cent->lerpAngles, angles);
        } else {
            VectorClear(angles);
        }

        cgi.CM_TransformedBoxTrace(&trace, start, end, mins, maxs, cmodel, mask, origin, angles, cylinder);

        if (trace.allsolid || trace.fraction < tr->fraction) {
            trace.entityNum = ent->number;
            *tr             = trace;
        } else if (trace.startsolid) {
            tr->startsolid = qtrue;
        }
    }
}

void CG_ShowTrace(trace_t *trace, int passent, const char *reason)
{
    char text[1024];

    assert(reason);
    assert(trace);

    Com_sprintf(
        text,
        sizeof(text),
        "%0.2f : Pass (%d) Frac %f Hit (%d): '%s'\n",
        (float)cg.time / 1000.0f,
        passent,
        trace->fraction,
        trace->entityNum,
        reason ? reason : ""
    );

    if (cg_traceinfo->integer == 3) {
        cgi.DebugPrintf(text);
    } else {
        cgi.DPrintf(text);
    }
}

/*
================
CG_Trace
================
*/
void CG_Trace(
    trace_t     *result,
    const vec3_t start,
    const vec3_t mins,
    const vec3_t maxs,
    const vec3_t end,
    int          skipNumber,
    int          mask,
    qboolean     cylinder,
    qboolean     cliptoentities,
    const char  *description
)
{
    trace_t t;

    cgi.CM_BoxTrace(&t, start, end, mins, maxs, 0, mask, cylinder);
    t.entityNum = t.fraction != 1.0 ? ENTITYNUM_WORLD : ENTITYNUM_NONE;

    // If starting in a solid make sure the world is set as the entitynum

    if (t.startsolid) {
        t.entityNum = ENTITYNUM_WORLD;
    }

    if (cliptoentities) {
        // check all other solid models
        CG_ClipMoveToEntities(start, mins, maxs, end, skipNumber, mask, &t, cylinder);
    }

    *result = t;

    if (cg_traceinfo->integer) {
        CG_ShowTrace(result, skipNumber, description);
    }
}

/*
================
CG_PlayerTrace
================
*/
void CG_PlayerTrace(
    trace_t     *result,
    const vec3_t start,
    const vec3_t mins,
    const vec3_t maxs,
    const vec3_t end,
    int          skipNumber,
    int          mask,
    qboolean     cylinder,
    qboolean     tracedeep
)
{
    CG_Trace(result, start, mins, maxs, end, skipNumber, mask, cylinder, qtrue, "PlayerTrace");
}

/*
================
CG_PointContents
================
*/
int CG_PointContents(const vec3_t point, int passEntityNum)
{
    int            i;
    entityState_t *ent;
    centity_t     *cent;
    clipHandle_t   cmodel;
    int            contents;

    contents = cgi.CM_PointContents(point, 0);

    for (i = 0; i < cg_numSolidEntities; i++) {
        cent = cg_solidEntities[i];

        ent = &cent->currentState;

        if (ent->number == passEntityNum) {
            continue;
        }

        if (ent->solid != SOLID_BMODEL) { // special value for bmodel
            continue;
        }

        cmodel = cgi.CM_InlineModel(ent->modelindex);
        if (!cmodel) {
            continue;
        }

        contents |= cgi.CM_TransformedPointContents(point, cmodel, ent->origin, ent->angles);
    }

    return contents;
}

/*
HZM coop [nij31 FIDELITY NB59, user 2026-12-10] converted disc maps (maps/coop_fl_*, maps/coop_ea_*) are seen through
the disc's own vertical field of view: 52.5 degrees (gpu_s31 projection), i.e. fov 66.65 on the 4:3 basis the Hor+ code
below widens for the screen's aspect. Every camera fov at or above that becomes it; a narrower one is a zoom (scope,
binoculars, turret) and passes through, so the lerp into a zoom starts from the disc fov. The player's own fov cvar /
userinfo is never written, so a stock map (or a reconnect) has their fov again with nothing to restore.
cg_hzmDiscFov: the 4:3-basis fov (default 66.65), 0 = the player's fov on disc maps too.
*/
static float CG_HzmDiscFov(float fov)
{
    static cvar_t *cv = NULL;
    if (!cv) {
        cv = cgi.Cvar_Get("cg_hzmDiscFov", "66.65", CVAR_ARCHIVE);
    }
    static char last[MAX_QPATH];
    int disc = cv->value > 0.0f && (strstr(cgs.mapname, "maps/coop_fl_") || strstr(cgs.mapname, "maps/coop_ea_"));
    if (Q_stricmp(last, cgs.mapname)) {
        Q_strncpyz(last, cgs.mapname, sizeof(last));
        cgi.Printf("^~^~^ HZMDISCFOV %s disc=%d fov %g -> %g\n", cgs.mapname, disc, fov, disc && fov >= cv->value ? cv->value : fov);
    }
    if (!disc) {
        return fov;
    }
    return fov >= cv->value ? cv->value : fov;
}

/*
========================
CG_InterpolatePlayerStateCamera

Generates cg.predicted_player_state by interpolating between
cg.snap->player_state and cg.nextFrame->player_state
========================
*/
static void CG_InterpolatePlayerStateCamera(void)
{
    float       f;
    int         i;
    snapshot_t *prev, *next;

    prev = cg.snap;
    next = cg.nextSnap;

    //
    // copy in the current ones if nothing else
    //
    VectorCopy(cg.predicted_player_state.camera_angles, cg.camera_angles);
    VectorCopy(cg.predicted_player_state.camera_origin, cg.camera_origin);

    //
    // Added in OPM
    //  Use the specified fov specified by the server
    //  when zooming
    //
    if (cg.predicted_player_state.stats[STAT_INZOOM]) {
        cg.camera_fov = CG_HzmDiscFov(cg.predicted_player_state.fov);
    } else if (cg.predicted_player_state.fov > 0) {
        // HZM coop - honor the server-applied fov (the "fov" userinfo cvar the video-options slider
        // archives, clamped 80-160 in G_ClientUserinfoChanged) OUTSIDE zoom too. Upstream OPM only
        // trusted ps.fov while zoomed and pinned everything else to cg_fov (80), so the slider never
        // changed the live first-person view. Zoom/turret fovs still come through the branch above.
        cg.camera_fov = CG_HzmDiscFov(cg.predicted_player_state.fov);
    } else {
        cg.camera_fov = CG_HzmDiscFov(cg_fov->value);
    }

    // if the next frame is a teleport, we can't lerp to it
    if (cg.nextFrameCameraCut) {
        return;
    }

    if (!next || next->serverTime <= prev->serverTime) {
        return;
    }

    f = (float)(cg.time - prev->serverTime) / (next->serverTime - prev->serverTime);

    if (cg.predicted_player_state.stats[STAT_INZOOM]) {
        // interpolate fov
        cg.camera_fov = CG_HzmDiscFov(prev->ps.fov) + f * (CG_HzmDiscFov(next->ps.fov) - CG_HzmDiscFov(prev->ps.fov));
    } else if (cg.predicted_player_state.fov > 0) {
        // HZM coop - same server-fov honor as above for the interpolated path
        cg.camera_fov = CG_HzmDiscFov(prev->ps.fov) + f * (CG_HzmDiscFov(next->ps.fov) - CG_HzmDiscFov(prev->ps.fov));
    } else {
        cg.camera_fov = CG_HzmDiscFov(cg_fov->value);
    }

    if (!(cg.snap->ps.pm_flags & PMF_CAMERA_VIEW)) {
        return;
    }

    // Added in 2.0
    if (cg.predicted_player_state.camera_flags & CF_CAMERA_ANGLES_TURRETMODE) {
        VectorCopy(cg.nextSnap->ps.camera_origin, cg.camera_origin);
        VectorCopy(cg.nextSnap->ps.camera_angles, cg.camera_angles);
        return;
    }

    for (i = 0; i < 3; i++) {
        cg.camera_origin[i] = prev->ps.camera_origin[i] + f * (next->ps.camera_origin[i] - prev->ps.camera_origin[i]);
        cg.camera_angles[i] = LerpAngle(prev->ps.camera_angles[i], next->ps.camera_angles[i], f);
    }
}

/*
========================
CG_InterpolatePlayerState

Generates cg.predicted_player_state by interpolating between
cg.snap->player_state and cg.nextFrame->player_state
========================
*/
static void CG_InterpolatePlayerState(qboolean grabAngles)
{
    float          f;
    int            i;
    playerState_t *out;
    snapshot_t    *prev, *next;

    out  = &cg.predicted_player_state;
    prev = cg.snap;
    next = cg.nextSnap;

    *out = cg.snap->ps;

    // interpolate the camera if necessary
    CG_InterpolatePlayerStateCamera();

    // if we are still allowing local input, short circuit the view angles
    if (grabAngles) {
        usercmd_t cmd;
        int       cmdNum;

        cmdNum = cgi.GetCurrentCmdNumber();
        cgi.GetUserCmd(cmdNum, &cmd);

        PM_UpdateViewAngles(out, &cmd);
    }

    // if the next frame is a teleport, we can't lerp to it
    if (cg.nextFrameTeleport) {
        return;
    }

    if (!next || next->serverTime <= prev->serverTime) {
        return;
    }

    f = cg.frameInterpolation;

    for (i = 0; i < 3; i++) {
        out->origin[i] = prev->ps.origin[i] + f * (next->ps.origin[i] - prev->ps.origin[i]);
        if (!grabAngles) {
            out->viewangles[i] = LerpAngle(prev->ps.viewangles[i], next->ps.viewangles[i], f);
        }
        out->velocity[i] = prev->ps.velocity[i] + f * (next->ps.velocity[i] - prev->ps.velocity[i]);
    }

    // interpolate the lean angle
    out->fLeanAngle = LerpAngle(prev->ps.fLeanAngle, next->ps.fLeanAngle, f);
}

/*
========================
CG_LockRiderOriginToVehicle

HZM coop: a player GLUED into a coop vehicle seat (PMF_NO_MOVE) has its origin interpolated INDEPENDENTLY of
the vehicle it rides. The two interpolations don't agree frame-for-frame (the per-snapshot seat offset wobbles
from server glue/attach update ordering), so the vehicle appears to hitch relative to the rider's otherwise
smooth camera - the "truck steps forward in little jumps" stutter. Native occupants (turret slot) don't have
this because they're rendered locked to the vehicle's own transform (proven: the cannon seat is buttery smooth
while the glued bed seat stutters on the same vehicle).

Fix: peg the rider's rendered origin to the ridden vehicle's OWN smooth interpolated origin plus a fixed
per-snapshot seat offset, so the vehicle has zero relative motion in view (exactly like a native occupant).
The vehicle is found by proximity (nearest ET_VEHICLE within a seat's reach), so no server/networking change
is needed and it's self-contained to the client. View ANGLES are left untouched (free look preserved). Only
affects glued/pinned riders; a no-op for everyone else.
========================
*/
static void CG_LockRiderOriginToVehicle(void)
{
    int   i, best = -1;
    float bestDist2 = 250.0f * 250.0f; // only lock within ~250u of a vehicle (the seat is close to it)
    float f         = cg.frameInterpolation;

    if (!(cg.snap->ps.pm_flags & PMF_NO_MOVE)) {
        return; // only glued/pinned riders are affected
    }

    // find the ridden vehicle: the nearest ET_VEHICLE to the rider in the current snapshot
    for (i = 0; i < cg.snap->numEntities; i++) {
        entityState_t *es = &cg.snap->entities[i];
        vec3_t         d;
        float          dist2;

        if (es->eType != ET_VEHICLE) {
            continue;
        }
        VectorSubtract(es->origin, cg.snap->ps.origin, d);
        dist2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (dist2 < bestDist2) {
            bestDist2 = dist2;
            best      = es->number;
        }
    }

    if (best < 0) {
        return; // not riding a vehicle - leave the normal interpolated origin alone
    }

    {
        centity_t *veh = &cg_entities[best];
        vec3_t     vehLerp, offset;

        // the vehicle's OWN smooth interpolated origin (this is provably smooth)
        if (veh->interpolate) {
            for (i = 0; i < 3; i++) {
                vehLerp[i] =
                    veh->currentState.origin[i] + f * (veh->nextState.origin[i] - veh->currentState.origin[i]);
            }
        } else {
            VectorCopy(veh->currentState.origin, vehLerp);
        }

        // fixed seat offset captured at the current snapshot (rider snap origin - vehicle snap origin), then
        // lock the rider to the vehicle's smooth lerp + that offset -> no per-frame relative hitch
        VectorSubtract(cg.snap->ps.origin, veh->currentState.origin, offset);
        VectorAdd(vehLerp, offset, cg.predicted_player_state.origin);
    }
}

/*
=================
CG_PredictPlayerState

Generates cg.predicted_player_state for the current cg.time
cg.predicted_player_state is guaranteed to be valid after exiting.

For demo playback, this will be an interpolation between two valid
playerState_t.

For normal gameplay, it will be the result of predicted usercmd_t on
top of the most recent playerState_t received from the server.

Each new snapshot will usually have one or more new usercmd over the last,
but we simulate all unacknowledged commands each time, not just the new ones.
This means that on an internet connection, quite a few pmoves may be issued
each frame.

OPTIMIZE: don't re-simulate unless the newly arrived snapshot playerState_t
differs from the predicted one.  Would require saving all intermediate
playerState_t during prediction.

We detect prediction errors and allow them to be decayed off over several frames
to ease the jerk.
=================
*/
void CG_PredictPlayerState(void)
{
    int           cmdNum, current;
    playerState_t oldPlayerState;
    qboolean      moved;
    usercmd_t     latestCmd;

    cg.hyperspace = qfalse; // will be set if touching a trigger_teleport

    // if this is the first frame we must guarantee
    // predicted_player_state is valid even if there is some
    // other error condition
    if (!cg.validPPS) {
        cg.validPPS               = qtrue;
        cg.predicted_player_state = cg.snap->ps;
    }

    // demo playback just copies the moves
    if (cg.demoPlayback || (cg.snap->ps.pm_flags & PMF_NO_PREDICTION) || (cg.snap->ps.pm_flags & PMF_FROZEN)) {
        CG_InterpolatePlayerState(qfalse);
        // HZM coop: lock a glued vehicle rider's origin to the ridden vehicle's own smooth interpolation so
        // the vehicle doesn't hitch in view (matches native occupant smoothness). No-op unless PMF_NO_MOVE.
        CG_LockRiderOriginToVehicle();
        return;
    }

    // non-predicting local movement will grab the latest angles
    // FIXME
    //  Noclip is jittery for some reason, so I'm disabling prediction while
    //  noclipping
    if (cg_nopredict->integer || cg_synchronousClients->integer || (cg.snap->ps.pm_type == PM_NOCLIP)) {
        CG_InterpolatePlayerState(qtrue);
        return;
    }

    // prepare for pmove
    cg_pmove.ps            = &cg.predicted_player_state;
    cg_pmove.trace         = CG_PlayerTrace;
    cg_pmove.pointcontents = CG_PointContents;

    if (cg_pmove.ps->pm_type == PM_DEAD) {
        cg_pmove.tracemask = MASK_PLAYERSOLID & ~CONTENTS_BODY;
    } else {
        cg_pmove.tracemask = MASK_PLAYERSOLID;
    }

    // HZM coop bug-950: mirror the server's coop_clipStripZones strip in PREDICTION.
    // The server pmove (player.cpp) drops PLAYERCLIP|FENCE inside per-map strip zones,
    // but prediction kept the stock mask - the client predicted the invisible wall and
    // fought the server about it (mushy still-there walls inside covered zones). On a
    // listen host the cvar lives in the shared store, so read it here too.
    {
        static cvar_t *cz         = NULL;
        static int     zparse     = -1;
        static int     zcount     = 0;
        static float   zb[16][6];

        if (!cz) {
            cz = cgi.Cvar_Get("coop_clipStripZones", "", 0);
        }
        if (cz->modificationCount != zparse) {
            zparse = cz->modificationCount;
            zcount = 0;
            const char *s = cz->string;
            while (s && *s && zcount < 16) {
                float b[6];
                if (sscanf(s, "%f %f %f %f %f %f", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) {
                    break;
                }
                memcpy(zb[zcount], b, sizeof(b));
                zcount++;
                s = strchr(s, ';');
                if (s) {
                    s++;
                }
            }
        }
        {
            const float *o = cg_pmove.ps->origin;
            int          zi;
            for (zi = 0; zi < zcount; zi++) {
                const float *b = zb[zi];
                if (o[0] >= b[0] && o[1] >= b[1] && o[0] <= b[2] && o[1] <= b[3] && o[2] >= b[4] && o[2] <= b[5]) {
                    cg_pmove.tracemask &= ~(CONTENTS_PLAYERCLIP | CONTENTS_FENCE);
                    break;
                }
            }
        }
    }

    cg_pmove.noFootsteps = (cgs.dmflags & DF_NO_FOOTSTEPS) > 0;
    if (cg_protocol >= PROTOCOL_MOHTA_MIN) {
        // Leaning while moving is allowed in mohta and mohtt only with a specific dm flag bit set
        cg_pmove.alwaysAllowLean = (cgs.dmflags & DF_ALLOW_LEAN_MOVEMENT) ? qtrue : qfalse;

        cg_pmove.leanMax = 45.f;
        cg_pmove.leanAdd = 6.f;
        cg_pmove.leanRecoverSpeed = 8.5f;
        cg_pmove.leanSpeed = 2.f;

        // HZM coop [user 2026-08-22] WALL-COVER LEAN (Phase 2), client half. Paired with the
        // block in player.cpp - both must compute the same thing or prediction fights the
        // server. PMF_COOP_COVER is replicated; the SIDE is not a netfield (there is no free
        // pmove bit - 0..15 are all allocated and net_pm_flags is a hard 16-bit field), so the
        // server stuffs coop_coverSide on change and the predictor reads it here.
        {
            static cvar_t *pLean = NULL, *pLeanMax = NULL, *pSide = NULL;

            // [user 2026-08-30] MUST match player.cpp's default, which is "1" (it was flipped on
            // 2026-08-23 - "I am good with coop lean cover on"). This half was left at "0". Both
            // halves call the SAME engine Cvar_Get, so on a listen host it was first-caller-wins,
            // and on a dedicated server the remote client got 0 while the server ran 1 - the
            // predictor then computed no lean against a server that did, which is the judder the
            // block comment above warns about. Not seeded in any cfg, so the default IS the value.
            if (!pLean)    { pLean    = cgi.Cvar_Get("coop_coverLean",    "1",  CVAR_ARCHIVE); }
            if (!pLeanMax) { pLeanMax = cgi.Cvar_Get("coop_coverLeanMax", "28", CVAR_ARCHIVE); }
            if (!pSide)    { pSide    = cgi.Cvar_Get("coop_coverSide",    "0",  0); }

            // [user 2026-11-01] COVER v3: the lean is retired on BOTH halves (player.cpp SetMoveInfo says why).
            // This half leaned whenever a side was known while the server leaned only on a peek, so the
            // predicted view tilted and snapped back on every snapshot in cover. The cvars stay registered so
            // an archived value does not resurrect anything.
            (void)pLean;
            (void)pLeanMax;
            (void)pSide;
            cg_pmove.coopCoverLeanSide = 0;
            cg_pmove.coopCoverLeanMax  = 0.0f;
        }
    } else {
        cg_pmove.alwaysAllowLean = qtrue;
        if (cgs.gametype != GT_SINGLE_PLAYER) {
            cg_pmove.leanMax = 40.f;
        } else {
            // Don't allow lean in single-player, like in the original game
            cg_pmove.leanMax = 0;
        }

        cg_pmove.leanAdd = 10.f;
        cg_pmove.leanRecoverSpeed = 15.f;
        cg_pmove.leanSpeed = 4.f;
    }

    // HZM coop [user 2026-11-01] cover v3: predict the cover glide exactly as the server runs it (bg_pmove.cpp
    // PM_CoopCoverMove). Always 1 here - the predictor only ever runs for the local human.
    cg_pmove.coopCoverGlide = 1;
    cg_pmove.protocol = cg_protocol;

    // save the state before the pmove so we can detect transitions
    oldPlayerState = cg.predicted_player_state;

    current = cgi.GetCurrentCmdNumber();

    // get the latest command so we can know which commands are from previous
    // map_restarts
    cgi.GetUserCmd(current, &latestCmd);

    // get the most recent information we have, even if
    // the server time is beyond our current cg.time,
    // because predicted player positions are going to
    // be ahead of everything else anyway
    // Added in OPM: prediction check
    //  Don't use the next snapshot if the prediction is about to be disabled
    //  this prevent "blinking" issues like when entering a vehicle turret gun
    //  where arms would be seen shortly
    if (cg.nextSnap && !cg.nextFrameTeleport && !cg.thisFrameTeleport && !(cg.nextSnap->ps.pm_flags & PMF_NO_PREDICTION)) {
        cg.predicted_player_state = cg.nextSnap->ps;
        cg.physicsTime            = cg.nextSnap->serverTime;
    } else {
        cg.predicted_player_state = cg.snap->ps;
        cg.physicsTime            = cg.snap->serverTime;
    }

    if (pmove_msec->integer >= 8) {
        if (pmove_msec->integer > 33) {
            cgi.Cvar_Set("pmove_msec", "33");
        }
    } else {
        cgi.Cvar_Set("pmove_msec", "8");
    }

    cg_pmove.pmove_fixed = pmove_fixed->integer;
    cg_pmove.pmove_msec  = pmove_msec->integer;

    // run cmds
    moved = qfalse;
    for (cmdNum = current - CMD_BACKUP + 1; cmdNum <= current; cmdNum++) {
        // get the command
        cgi.GetUserCmd(cmdNum, &cg_pmove.cmd);

        if (cg_pmove.pmove_fixed) {
            PM_UpdateViewAngles(cg_pmove.ps, &cg_pmove.cmd);
        }

        // don't do anything if the time is before the snapshot player time
        if (cg_pmove.cmd.serverTime <= cg.predicted_player_state.commandTime) {
            continue;
        }

        // don't do anything if the command was from a previous map_restart
        if (cg_pmove.cmd.serverTime > latestCmd.serverTime) {
            continue;
        }

        // check for a prediction error from last frame
        // on a lan, this will often be the exact value
        // from the snapshot, but on a wan we will have
        // to predict several commands to get to the point
        // we want to compare
        if (cg.predicted_player_state.commandTime == oldPlayerState.commandTime) {
            if (cg.thisFrameTeleport) {
                // a teleport will not cause an error decay
                VectorClear(cg.predictedError);
                cg.thisFrameTeleport = qfalse;
                if (cg_showmiss->integer) {
                    cgi.Printf("PredictionTeleport\n");
                }
            }
        }

        // if our feet are falling, don't try to move
        if (cg_pmove.ps->feetfalling && (cg_pmove.waterlevel < 2)) {
            cg_pmove.cmd.forwardmove = 0;
            cg_pmove.cmd.rightmove   = 0;
        }

        if (cg_pmove.pmove_fixed) {
            cg_pmove.cmd.serverTime =
                pmove_msec->integer * ((cg_pmove.cmd.serverTime + pmove_msec->integer - 1) / pmove_msec->integer);
        }

        Pmove(&cg_pmove);

        moved = qtrue;

        // add push trigger movement effects
        // CG_TouchTriggerPrediction();
    }

    if (cg_showmiss->integer > 1) {
        cgi.Printf("[%i : %i] ", cg_pmove.cmd.serverTime, cg.time);
    }

    // interpolate the camera if necessary
    CG_InterpolatePlayerStateCamera();

    // Interpolate the player position
    if (cg.predicted_player_state.groundEntityNum != ENTITYNUM_WORLD) {
        centity_t *cent;
        vec3_t     offset;

        cent = &cg_entities[cg.predicted_player_state.groundEntityNum];

        if (cent->interpolate) {
            float f;

            f = cg.frameInterpolation - 1.0;

            offset[0] = (cent->nextState.origin[0]
                         - cg_entities[cg.predicted_player_state.groundEntityNum].currentState.origin[0])
                      * f;
            offset[1] = (cent->nextState.origin[1]
                         - cg_entities[cg.predicted_player_state.groundEntityNum].currentState.origin[1])
                      * f;
            offset[2] = (cent->nextState.origin[2]
                         - cg_entities[cg.predicted_player_state.groundEntityNum].currentState.origin[2])
                      * f;

            cg.predicted_player_state.origin[0] += offset[0];
            cg.predicted_player_state.origin[1] += offset[1];
            cg.predicted_player_state.origin[2] += offset[2];
        }
    }

    // adjust for the movement of the groundentity

    if (!moved) {
        if (cg_showmiss->integer) {
            cgi.Printf("not moved\n");
        }
        return;
    }

    // fire events and other transition triggered things
    CG_TransitionPlayerState(&cg.predicted_player_state, &oldPlayerState);
}
