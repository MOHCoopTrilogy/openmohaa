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

// actor_machinegunner.cpp

#include "actor.h"
#include "weapturret.h"
#include "bg_local.h"

// [user 2026-08-07] coop_mgStay 1 (default) keeps a machinegunner on his emplacement until he dies.
// Set coop_mgStay 0 for exact retail behaviour, where he abandons it once he has seen you.
static cvar_t *mg_stay = NULL;

// True when this actor is manning a turret and must not be pulled off it.
// Callers outside this file need it too - BecomeTurretGuy() is reachable from actor.cpp's
// movement code, and it does not merely stand him up: it REWRITES the think map
// (SetThink(THINKSTATE_ATTACK, THINK_TURRET)), so one call anywhere ends the machinegunner
// behaviour permanently and no guard inside Think_MachineGunner_TurretGun will ever run again.
bool Actor::CoopMannedTurretHold(void)
{
    if (!mg_stay) {
        mg_stay = gi.Cvar_Get("coop_mgStay", "1", 0);
    }
    if (!mg_stay || !mg_stay->integer) {
        return false;
    }
    return m_pTurret != NULL && m_pTurret->GetOwner() == this;
}

void Actor::InitMachineGunner(GlobalFuncs_t *func)
{
    func->BeginState        = &Actor::Begin_MachineGunner;
    func->EndState          = &Actor::End_MachineGunner;
    func->ThinkState        = &Actor::Think_MachineGunner;
    func->IsState           = &Actor::IsMachineGunnerState;
    func->FinishedAnimation = &Actor::FinishedAnimation_MachineGunner;
}

bool Actor::IsMachineGunnerState(int state)
{
    return true;
}

void Actor::Begin_MachineGunner(void)
{
    m_csMood     = STRING_ALERT;
    m_csIdleMood = STRING_NERVOUS;

    if (gi.Cvar_Get("sv_hzmMgHandLog", "0", 0)->integer >= 3) {
        Com_Printf(
            "^~^~^ MGTHINK actor %d gunner think begins t %.3f gun %d owner %d\n", entnum, level.time,
            m_pTurret ? m_pTurret->entnum : -1, m_pTurret && m_pTurret->GetOwner() ? m_pTurret->GetOwner()->entnum : -1
        );
    }

    if (!m_pTurret) {
        Com_Printf(
            "^~^~^ Actor (entnum %d, radnum %d, targetname '%s') has no turret specified\n",
            entnum,
            radnum,
            targetname.c_str()
        );

        return;
    }

    Sentient *pOwner;
    m_pTurret->m_bHadOwner = true;
    pOwner                 = m_pTurret->GetOwner();
    if (m_pTurret->GetOwner()) {
        Com_Printf(
            "^~^~^ Actor (entnum %d, radnum %d, targetname '%s') cannot use turret (entnum %d, radnum %d, "
            "targetname '%s')"
            " since it is already being used by Actor (entnum %d, radnum %d, targetname '%s')\n",
            entnum,
            radnum,
            targetname.c_str(),
            m_pTurret->entnum,
            m_pTurret->radnum,
            m_pTurret->targetname.c_str(),
            m_pTurret->GetOwner()->entnum,
            m_pTurret->GetOwner()->radnum,
            m_pTurret->GetOwner()->targetname.c_str()
        );
    } else {
        Holster();

        m_pTurret->TurretBeginUsed(this);
        TransitionState(ACTOR_STATE_MACHINE_GUNNER_READY);
    }
}

void Actor::End_MachineGunner(void)
{
    // HZM coop [bug-3052] leaving the gun hands him his weapon back on purpose - end any script hold
    CoopReleaseScriptHolster("mgend");

    if (!GetWeapon(WEAPON_MAIN)) {
        giveItem("models/weapons/mp40.tik");
    }

    Unholster();
    if (m_pTurret) {
        m_pTurret->m_bHadOwner = true;
        if (m_pTurret->GetOwner() == this) {
            m_pTurret->TurretEndUsed();
        }
    }
}

void Actor::ThinkHoldGun_TurretGun(void)
{
    Vector  vForward;
    vec3_t  new_angles;
    vec3_t  offset;
    vec3_t  newOrigin;
    float   right;
    float   heightDiff;
    float   machine_gunner_hands_up_stand;
    float   temp;
    trace_t trace;
    Vector  end;

    if (m_State != ACTOR_STATE_MACHINE_GUNNER_READY) {
        DesiredAnimation(ANIM_MODE_FROZEN, STRING_ANIM_MG42_RELOAD_SCR);
        m_bAnimScriptSet = false;
    } else if (m_pTurret->IsFiring()) {
        if (m_pTurret->aim_target == G_GetEntity(0)) {
            m_bNoSurprise = true;
        }

        DesiredAnimation(ANIM_MODE_FROZEN, STRING_ANIM_MG42_SHOOT_SCR);
    } else {
        DesiredAnimation(ANIM_MODE_FROZEN, STRING_ANIM_MG42_IDLE_SCR);
    }

    CheckUnregister();
    StopTurning();

    // HZM coop [eng102-mg 2026-12-05] his hand holds the gun (FL FIDELITY AN61): the gun follows the hand, so he must
    // not follow the gun (that loop would spin him by the clip's own hand yaw). He faces the AI's own aim and keeps
    // the place he had at the 0xc808 frame (the disc ATTACHTOWAYPOINT): turned about the pivot with that aim when the
    // gun stays on its mount, in place when he carries it
    if (m_pTurret->CoopHandHolds(this)) {
        Vector vSeat;

        VectorSet(new_angles, 0, m_pTurret->m_bCoopHandAimSet ? m_pTurret->m_vCoopHandAim[1] : angles[1], 0);
        setAngles(new_angles);
        if (m_pTurret->CoopHandPinned()) {
            m_pTurret->CoopHandSeat(this, new_angles[1], vSeat);
            if ((vSeat - origin).lengthXY() > 0.25f) {
                SafeSetOrigin(vSeat);
            }
        }
        UpdateAimMotion();
        UpdateAnim();
        VectorClear(velocity);
        UpdateBoneControllers();
        UpdateFootsteps();
        return;
    }

    VectorSet(new_angles, 0, m_pTurret->angles[1], 0);
    setAngles(new_angles);

    VectorScale(m_pTurret->orientation[0], -39, offset);
    VectorAdd(m_pTurret->origin, offset, newOrigin);

    if (m_State == ACTOR_STATE_MACHINE_GUNNER_RELOADING) {
        heightDiff = 71.6f;
    } else {
        heightDiff = 71.8f;
    }
    // HZM coop [2026-11-15] turretseat: the actor's own seat, as a shift from the stock one (62.4 back / 71.8 down
    // standing) so the stock crouch and reload terms below still apply. Unset = exactly the stock seat.
    if (m_bHzmGunSeat) {
        VectorScale2D(m_pTurret->orientation[0], 62.4f - m_fHzmGunSeatBack, offset);
        VectorAdd2D(newOrigin, offset, newOrigin);
        heightDiff += m_fHzmGunSeatDown - 71.8f;
    }

    newOrigin[2] -= heightDiff;
    machine_gunner_hands_up_stand = origin[2] - newOrigin[2];

    if (machine_gunner_hands_up_stand < 0) {
        if (m_State == ACTOR_STATE_MACHINE_GUNNER_RELOADING) {
            m_fCrouchWeight = 0;

            // HZM coop [trace101 2026-12-04] the reload tilt puts the gun's butt (39u back along it) at the gunner's
            // hands: with a turretseat the hands are heightDiff over his origin, not the stock 71.6. The stock height
            // here tipped a Frontline nest gun (seat ~46u under the pivot) to +31..+68 deg pitch for every reload
            // (take test trace101/out/take_t2, r0); unset seat: heightDiff is 71.6, the stock code exactly
            temp = (origin[2] + (m_bHzmGunSeat ? heightDiff : 71.6f) - m_pTurret->origin[2]) / 39.0f;
            if (temp >= -1.0 && temp <= 1.0) {
                m_pTurret->angles[0] = RAD2DEG(atan(temp / sqrt(temp * -temp + 1)));
                m_pTurret->setAngles(m_pTurret->angles);
            }
        } else {
            m_fCrouchWeight = machine_gunner_hands_up_stand / 17.1f;
            if (m_fCrouchWeight < -1.0f) {
                m_fCrouchWeight = -1.0f;
            }
        }

        VectorScale2D(orientation[0], -(23.4 - m_fCrouchWeight * 9.3), offset);
        VectorAdd2D(newOrigin, offset, newOrigin);
        VectorScale2D(orientation[1], 10.3 + m_fCrouchWeight * 2.6, offset);
        VectorAdd2D(newOrigin, offset, newOrigin);
    } else {
        m_fCrouchWeight = machine_gunner_hands_up_stand / (heightDiff - 38.7);
        if (m_fCrouchWeight > 1.0) {
            m_fCrouchWeight = 1.0;
        }

        VectorScale2D(orientation[0], -(23.4 - m_fCrouchWeight * 3.0), offset);
        VectorAdd2D(newOrigin, offset, newOrigin);
        VectorScale2D(orientation[1], 10.3 - m_fCrouchWeight * 1.6, offset);
        VectorAdd2D(newOrigin, offset, newOrigin);
    }

    if (m_fCrouchWeight >= 0.5) {
        m_csCurrentPosition = STRING_CROUCH;
    } else {
        m_csCurrentPosition = STRING_STAND;
    }

    UpdateAimMotion();
    UpdateAnim();

    newOrigin[2] = origin[2] + 18.0;

    end[0] = newOrigin[0];
    end[1] = newOrigin[1];
    end[2] = origin[2] - 94.0;
    trace  = G_Trace(newOrigin, MINS, MAXS, end, this, MASK_PATHSOLID, qfalse, "Actor::ThinkHoldGun_TurretGun");

    if (trace.fraction != 1.0 && !trace.startsolid && !trace.allsolid && trace.ent) {
        SafeSetOrigin(trace.endpos);
    }

    VectorClear(velocity);
    UpdateBoneControllers();
    UpdateFootsteps();
}

void Actor::Think_MachineGunner_TurretGun(void)
{
    Entity *player;

    if (!m_bEnableEnemy) {
        ThinkHoldGun_TurretGun();
        return;
    }

    if (level.inttime < m_iEnemyCheckTime + 200) {
        ThinkHoldGun_TurretGun();
        return;
    }

    UpdateEnemyInternal();

    if (m_Team == TEAM_AMERICAN) {
        // Added in 2.30
        ThinkHoldGun_TurretGun();
        return;
    }

    // HZM coop [user 08-02]: this is the "MG42 gunners get up and wander off unarmed" bug.
    // Retail hardcoded G_GetEntity(0) - the SP player, i.e. the listen HOST - and shipped the
    // "// FIXME: Add support for multiple players" note above it. The gunner therefore decided
    // whether to keep manning the MG purely from where ONE player stood: the moment the host
    // stepped outside the turret's yaw/pitch arc, BecomeTurretGuy() ran and the gunner
    // abandoned a perfectly good gun - even with three other players pinned down directly in
    // front of it. It looked like a consequence of the overheat only because both land in the
    // same 2-4s window of sustained fire; this file has no HZM markers at all and the overheat
    // is not involved.
    // Same defect class already fixed for actor_idle.cpp (bug-621) and actor.cpp:3357/3381
    // (bug-242); this copies that idiom.
    // Two distinct needs: (a) keep holding the gun if ANY living player is inside the arc,
    // and (b) use the NEAREST living player for the sight-trace and grenade decisions below.
    {
        // Sentient, not Player: Player is an incomplete type in this TU, and this is exactly
        // what the sibling fix in actor_idle.cpp uses. Sentient carries IsDead()/origin/centroid
        // and the sight-trace cast below already expects a Sentient.
        Sentient *pNearest    = NULL;
        float     fBestDistSq = 1e30f;
        bool      bAnyInArc   = false;
        int       i;

        for (i = 0; i < game.maxclients; i++) {
            gentity_t *ed = &g_entities[i];
            if (!ed->inuse || !ed->entity || !ed->client) {
                continue;
            }
            Sentient *pl = static_cast<Sentient *>(ed->entity);
            if (pl->IsDead()) {
                continue;
            }
            // [user 2026-08-07] "No he should never ditch the gun."
            // Retail decides whether to KEEP the emplacement with AI_CanTarget, which is an AIMING
            // test against the turret's pitch caps - and the shipped nests set those to about a
            // 25-degree window (m3l1b's BSP: "pitchcaps" "-15 10 0"). A player barely off the
            // barrel's height therefore read as unengageable and the gunner walked away from a
            // working MG the instant he spotted anyone. Under coop_mgStay he holds it, full stop:
            // he fires whenever the gun can bear and otherwise stays at his post. Killing a manned
            // MG is now a shooting problem, not something you solve by standing at the wrong angle.
            if (!mg_stay) {
                mg_stay = gi.Cvar_Get("coop_mgStay", "1", 0);
            }
            if ((mg_stay && mg_stay->integer) || m_pTurret->AI_CanTarget(pl->centroid)) {
                bAnyInArc = true;
            }
            float fDistSq = (pl->origin - origin).lengthSquared();
            if (fDistSq < fBestDistSq) {
                fBestDistSq = fDistSq;
                pNearest    = pl;
            }
        }

        player = pNearest;

        // Fixed in OPM - no living player at all (everyone dead / still connecting)
        if (!player) {
            return;
        }

        if (bAnyInArc) {
            ThinkHoldGun_TurretGun();
            return;
        }
    }

    if (m_pGrenade && rand() / 21474836.f <= m_fGrenadeAwareness) {
        BecomeTurretGuy();
        return;
    }

    if (!G_SightTrace(
            EyePosition(),
            vec_zero,
            vec_zero,
            static_cast<Sentient *>(player)->EyePosition(),
            this,
            player,
            MASK_CANSEE,
            qfalse,
            "Actor::Think_MachineGunner"
        )) {
        ThinkHoldGun_TurretGun();
        return;
    }

    if (m_ThinkStates[THINKLEVEL_IDLE] != THINKSTATE_IDLE) {
        BecomeTurretGuy();
        return;
    }

    if (m_Enemy && !(m_Enemy->flags & FL_NOTARGET) && !EnemyIsDisguised() && m_PotentialEnemies.IsEnemyConfirmed()) {
        BecomeTurretGuy();
        return;
    }

    if (m_Enemy && m_iCuriousTime || (m_Enemy && !EnemyIsDisguised() && !m_PotentialEnemies.IsEnemyConfirmed())) {
        m_iCuriousAnimHint = 6;
        BecomeTurretGuy();
        return;
    }

    ThinkHoldGun_TurretGun();
}

void Actor::Think_MachineGunner(void)
{
    if (!RequireThink()) {
        return;
    }

    // [user 2026-08-07] THE actual reason "he gets off the MG42 as soon as I get close".
    // It is not proximity and not the firing arc - it is TOUCHING him. Actor::GetMoveInfo sets
    // m_bNoPlayerCollision and flips the actor to SOLID_NOT the moment the player overlaps him,
    // purely so the player cannot get stuck inside an AI (actor.cpp ~3838). This think then read
    // that same flag as "not manning the gun" and fell through to BecomeTurretGuy(), which
    // rewrites the think map - so a momentary shoulder-barge ended his machinegunner behaviour
    // for the rest of the map. Going briefly non-solid is unrelated to whether he is on the gun,
    // and he is stationary anyway, so under coop_mgStay it must not knock him off.
    if (m_pTurret && m_pTurret->GetOwner() == this && (!m_bNoPlayerCollision || CoopMannedTurretHold())) {
        UpdateEyeOrigin();
        Think_MachineGunner_TurretGun();
    } else {
        BecomeTurretGuy();
    }
}

void Actor::FinishedAnimation_MachineGunner(void)
{
    if (!m_bAnimScriptSet && m_State == ACTOR_STATE_MACHINE_GUNNER_RELOADING) {
        TransitionState(ACTOR_STATE_MACHINE_GUNNER_READY, 0);
        Unregister(STRING_ANIMDONE);
    }
}

bool Actor::MachineGunner_CanSee(Entity *ent, float fov, float vision_distance)
{
    float delta[2];

    delta[0] = ent->centroid[0] - centroid[0];
    delta[1] = ent->centroid[1] - centroid[1];
    if ((vision_distance <= 0.0f)
        || (delta[0] * delta[0] + delta[1] * delta[1]) <= (vision_distance * vision_distance)) {
        if (gi.AreasConnected(edict->r.areanum, ent->edict->r.areanum)
            && ((fov <= 0.0f || fov >= 360.0f) || (FovCheck(delta, cos(fov * (0.5 * M_PI / 180.0)))))) {
            return G_SightTrace(
                centroid,
                vec_zero,
                vec_zero,
                ent->centroid,
                m_pTurret,
                ent,
                MASK_CANSEE,
                0,
                "Actor::MachineGunner_CanSee"
            );
        }
    }

    return false;
}
