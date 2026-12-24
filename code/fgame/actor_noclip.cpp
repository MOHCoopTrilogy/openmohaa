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

// actor_noclip.cpp

#include "actor.h"

/*
===============
CoopNoClipPlayerInWay

[bug-14044] This move has no collision, so it could set a man down inside a player; a player who starts in a solid gets
no move at all and stands there until one of them dies. True when the step from vFrom to vTo brings the man's box into
(or deeper into) the box of a living player. A step that leads out of him is always allowed. g_hzmNoClipPlayer 0 = as before.
===============
*/
static bool CoopNoClipPlayerInWay(Actor *self, const Vector& vFrom, const Vector& vTo)
{
    static cvar_t *s_on = NULL;
    int            i;

    if (!s_on) {
        s_on = gi.Cvar_Get("g_hzmNoClipPlayer", "1", 0);
    }
    if (!s_on->integer) {
        return false;
    }

    for (i = 0; i < game.maxclients; i++) {
        gentity_t *ed = &g_entities[i];
        Entity    *ent;
        Vector     vOld, vNew;

        if (!ed->inuse || !ed->entity || !ed->client) {
            continue;
        }
        ent = ed->entity;
        if (ent->deadflag || ent->getSolidType() == SOLID_NOT) {
            continue; // dead, or watching
        }
        // one unit of air, so that he is not left touching either
        if (vTo[0] + self->mins[0] - 1 >= ent->origin[0] + ent->maxs[0] || vTo[0] + self->maxs[0] + 1 <= ent->origin[0] + ent->mins[0]
            || vTo[1] + self->mins[1] - 1 >= ent->origin[1] + ent->maxs[1] || vTo[1] + self->maxs[1] + 1 <= ent->origin[1] + ent->mins[1]
            || vTo[2] + self->mins[2] >= ent->origin[2] + ent->maxs[2] || vTo[2] + self->maxs[2] <= ent->origin[2] + ent->mins[2]) {
            continue;
        }
        vOld = vFrom - ent->origin;
        vNew = vTo - ent->origin;
        if (vNew.lengthXYSquared() > vOld.lengthXYSquared()) {
            continue; // on his way out
        }
        return true;
    }

    return false;
}

void Actor::InitNoClip(GlobalFuncs_t *func)
{
    func->ThinkState = &Actor::Think_NoClip;
    func->IsState    = &Actor::IsIdleState;
}

void Actor::Think_NoClip(void)
{
    float  frame_dist;
    vec3_t frame_offset;
    float  total_dist;
    vec3_t total_offset;
    Vector newOrigin;
    bool   done = false;

    m_pszDebugState = "";

    ContinueAnimationAllowNoPath();

    CheckUnregister();
    UpdateAngles();
    UpdateAnim();

    VectorSubtract(m_NoClipDest, origin, total_offset);
    total_dist = VectorNormalize2(total_offset, frame_offset);
    frame_dist = VectorLength(frame_delta);

    if (frame_dist > m_maxspeed * level.frametime) {
        frame_dist = m_maxspeed * level.frametime;
    }

    if (frame_dist < total_dist) {
        VectorScale(frame_offset, frame_dist, frame_offset);
        VectorAdd(origin, frame_offset, newOrigin);
    } else {
        VectorCopy(m_NoClipDest, newOrigin);
        done = true;
    }

    if (CoopNoClipPlayerInWay(this, origin, newOrigin)) {
        // he waits where he is; the player is free to walk on
        VectorClear(velocity);
        UpdateBoneControllers();
        return;
    }

    SafeSetOrigin(newOrigin);

    velocity[0] = frame_offset[0] / level.frametime;
    velocity[1] = frame_offset[1] / level.frametime;
    velocity[2] = frame_offset[2] / level.frametime;

    if (VectorLengthSquared(velocity) < 1) {
        VectorClear(velocity);
        done = true;
    }
    groundentity = NULL;

    if (done) {
        Com_Printf("(entnum %d, radnum %d) failsafe finished\n", entnum, radnum);
        EndCurrentThinkState();
    }

    UpdateBoneControllers();
    UpdateFootsteps();
}
