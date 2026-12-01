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

// actor_badplace.cpp

#include "actor.h"

void Actor::InitBadPlace(GlobalFuncs_t *func)
{
    func->ThinkState                 = &Actor::Think_BadPlace;
    func->BeginState                 = &Actor::Begin_BadPlace;
    func->EndState                   = &Actor::End_BadPlace;
    func->ResumeState                = &Actor::Begin_BadPlace;
    func->SuspendState               = &Actor::End_BadPlace;
    func->PassesTransitionConditions = &Actor::PassesTransitionConditions_BadPlace;
    func->IsState                    = &Actor::IsBadPlaceState;
}

void Actor::Begin_BadPlace(void)
{
    DoForceActivate();

    m_csMood     = STRING_ALERT;
    m_csIdleMood = STRING_NERVOUS;

    // HZM coop [bug-11952] the index is taken when the AI_EVENT_BADPLACE broadcast reaches him (UpdateBadPlaces) and
    // read here on a later think - and ResumeState is this function too. A removebadplace / expiry in between shifts
    // level.m_badPlaces (Container::RemoveObjectAt), and an actor the broadcast missed (radius from the map origin,
    // area not connected, ignorebadplaces) keeps his old number. Re-resolve it; out of range -> no badplace, no path.
    if (m_iBadPlaceIndex < 1 || m_iBadPlaceIndex > level.m_badPlaces.NumObjects()) {
        m_iBadPlaceIndex = level.GetNearestBadPlace(origin, 64, 1 << m_Team);
    }
    if (!m_iBadPlaceIndex) {
        ClearPath();
        return;
    }

    badplace_t& badplace = level.m_badPlaces.ObjectAt(m_iBadPlaceIndex);

    FindPathAway(badplace.m_vOrigin, origin - badplace.m_vOrigin, badplace.m_fRadius + 64);
}

void Actor::End_BadPlace(void)
{
    m_iBadPlaceIndex = 0;
}

void Actor::Think_BadPlace(void)
{
    if (m_bEnableEnemy) {
        UpdateEnemy(200);
    }

    m_pszDebugState = "";
    NoPoint();

    if (!PathExists() || PathComplete() || !m_iBadPlaceIndex) {
        m_iBadPlaceIndex = 0;
        if (!m_Enemy || (m_Enemy->flags & FL_NOTARGET)) {
            SetThinkState(THINKSTATE_IDLE, THINKLEVEL_IDLE);
        } else {
            SetThinkState(THINKSTATE_ATTACK, THINKLEVEL_IDLE);
        }
        // HZM coop [bug-11952] stock went on to the PATH run anims below with NO path (FindPathAway found no way out of
        // the fire, or the path was cleared): DoMove -> MovePath -> ActorPath::UpdatePos -> PathLookAhead read through
        // m_pathpos == NULL (0xC0000005, t1l2 fire spread mode 2, 3 / 3 runs). Stand this frame; the new think runs next
        if (!PathExists()) {
            if (m_Enemy) {
                m_pszDebugState = "badplace_nopath_aim";
                FaceEnemyOrMotion(m_iStateTime);
                Anim_Aim();
            } else {
                m_pszDebugState = "badplace_nopath";
                Anim_Stand();
            }
            PostThink(false);
            return;
        }
    }

    if (m_Enemy) {
        m_pszDebugState = "badplace_shoot";
        FaceEnemyOrMotion(m_iStateTime);
        Anim_RunAwayFiring(ANIM_MODE_PATH);
    } else {
        m_pszDebugState = "badplace_run";
        FaceMotion();
        Anim_RunToInOpen(ANIM_MODE_PATH);
    }

    PostThink(false);
}
