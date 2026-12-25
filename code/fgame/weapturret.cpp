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
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110EV_DEFAULT301  USA
===========================================================================
*/

// weapturret.cpp: MOH Turret. Usable by sentients and monsters.
//

#include "g_phys.h"
#include "weapturret.h"
#include "vehicleturret.h"
#include "player.h"
#include "../script/scriptexception.h"

Event EV_Turret_IdleCheckOffset
(
    "idleCheckOffset",
    EV_DEFAULT,
    "v",
    "offset",
    "Sets the offset to trace to for collision checking when idling",
    EV_NORMAL
);
Event EV_Turret_P_ViewOffset
(
    "viewOffset",
    EV_DEFAULT,
    "v",
    "offset",
    "Sets the view offset to use for the turret",
    EV_NORMAL
);
Event EV_Turret_MaxIdlePitch
(
    "maxIdlePitch",
    EV_DEFAULT,
    "f",
    "offset",
    "Sets the offset to trace to for collision checking when idling",
    EV_NORMAL
);
Event EV_Turret_MaxIdleYaw
(
    "maxIdleYaw",
    EV_DEFAULT,
    "f",
    "offset",
    "Sets the offset to trace to for collision checking when idling",
    EV_NORMAL
);
Event EV_Turret_P_SetPlayerUsable
(
    "setPlayerUsable",
    EV_DEFAULT,
    "i",
    "state",
    "Sets whether the turret can be used by players. 0 means no, 1 means yes.",
    EV_NORMAL
);
Event EV_Turret_AI_SetAimTarget
(
    "setAimTarget",
    EV_DEFAULT,
    "S",
    "target",
    "Makes the turret aim at an entity",
    EV_NORMAL
);
Event EV_Turret_AI_SetAimOffset
(
    "setAimOffset",
    EV_DEFAULT,
    "v",
    "offset",
    "Makes the turret aim with specified offset",
    EV_NORMAL
);
Event EV_Turret_AI_ClearAimTarget
(
    "clearAimTarget",
    EV_DEFAULT,
    "S",
    "target",
    "Makes the turret aim at an entity",
    EV_NORMAL
);
Event EV_Turret_AI_StartFiring
(
    "startFiring",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the turret start shooting",
    EV_NORMAL
);
Event EV_Turret_AI_StopFiring
(
    "stopFiring",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the turret stop shooting",
    EV_NORMAL
);
Event EV_Turret_AI_TurnSpeed
(
    "turnSpeed",
    EV_DEFAULT,
    "f",
    "speed",
    "Sets the turret's turn speed",
    EV_NORMAL
);
Event EV_Turret_AI_PitchSpeed
(
    "pitchSpeed",
    EV_DEFAULT,
    "f",
    "speed",
    "Sets the turret's pitch speed",
    EV_NORMAL
);
Event EV_Turret_PitchCaps
(
    "pitchCaps",
    EV_DEFAULT,
    "v",
    "caps",
    "Sets the pitch caps for the turret. First number is upward cap, second is downward cap, and the third just makes "
    "it "
    "nice little vector",
    EV_NORMAL
);
Event EV_Turret_MaxYawOffset
(
    "maxYawOffset",
    EV_DEFAULT,
    "f",
    "maxoffset",
    "Sets the max yaw offset from the turrets central facing direction",
    EV_NORMAL
);
Event EV_Turret_YawCenter
(
    "yawCenter",
    EV_DEFAULT,
    "f",
    "yaw",
    "Sets the yaw for the center of the turret's turning arc",
    EV_NORMAL
);
Event EV_Turret_P_UserDistance
(
    "userdistance",
    EV_DEFAULT,
    "f",
    "dist",
    "Sets the distance the user should be placed at while using this turret",
    EV_NORMAL
);
Event EV_Turret_P_ViewJitter
(
    "viewjitter",
    EV_DEFAULT,
    "f",
    "amount",
    "Sets the amount that the owner's view should be jittered when fired",
    EV_NORMAL
);
Event EV_Turret_EventDoJitter
(
    "dojitter",
    EV_DEFAULT,
    "F",
    "jitterAmount",
    "Apply the jitter without firing",
    EV_NORMAL
);
Event EV_Turret_AI_BurstFireSettings
(
    "burstFireSettings",
    EV_DEFAULT,
    "ffff",
    "mintime maxtime mindelay maxdelay",
    "Sets the settings for burst mode firing",
    EV_NORMAL
);
Event EV_Turret_Enter
(
    "turretenter",
    EV_DEFAULT,
    "eS",
    "turret driver_anim",
    "Called when someone gets into a turret.",
    EV_NORMAL
);
Event EV_Turret_Exit
(
    "turretexit",
    EV_DEFAULT,
    "e",
    "turret",
    "Called when driver gets out of the turret.",
    EV_NORMAL
);
Event EV_Turret_P_SetThread
(
    "setthread",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the thread called when a player uses the turret",
    EV_NORMAL
);
Event EV_Turret_AI_SetTargetType
(
    "targettype",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the target type to be none, any, or player",
    EV_NORMAL
);
Event EV_Turret_AI_SetTargetType2
(
    "targettype",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the target type to be none any, or player",
    EV_SETTER
);
Event EV_Turret_AI_GetTargetType
(
    "targettype",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the target type",
    EV_GETTER
);
Event EV_Turret_AI_ConvergeTime
(
    "convergeTime",
    EV_DEFAULT,
    "f",
    "time",
    "Sets the convergence time",
    EV_NORMAL
);
Event EV_Turret_AI_SuppressTime
(
    "suppressTime",
    EV_DEFAULT,
    "f",
    "time",
    "Sets the suppression time",
    EV_NORMAL
);
Event EV_Turret_AI_SuppressWaitTime
(
    "suppressWaitTime",
    EV_DEFAULT,
    "f",
    "time",
    "Sets the suppression wait nonfiring time before turret returns to default position",
    EV_NORMAL
);
Event EV_Turret_AI_SuppressWidth
(
    "suppressWidth",
    EV_DEFAULT,
    "f",
    "radius",
    "Sets the horizontal radius of suppression fire",
    EV_NORMAL
);
Event EV_Turret_AI_SuppressHeight
(
    "suppressHeight",
    EV_DEFAULT,
    "f",
    "radius",
    "Sets the vertical radius of suppression fire",
    EV_NORMAL
);
Event EV_Turret_SetUsable
(
    "setusable",
    EV_DEFAULT,
    "i",
    "state",
    "Sets whether the turret can be used as a weapon. 0 means no, 1 means yes.",
    EV_NORMAL
);
Event EV_Turret_AI_SetBulletSpread
(
    "aibulletspread",
    EV_DEFAULT,
    "ff",
    "bulletSpreadX bulletSpreadY",
    "Set the spread of the bullets in the x and y axis",
    EV_NORMAL
);
Event EV_Turret_SetMaxUseAngle
(
    "maxuseangle",
    EV_DEFAULT,
    "f",
    "maxuseangle",
    "Set max use angle to allow player to mount the turret.",
    EV_NORMAL
);
Event EV_Turret_SetStartYaw
(
    "startyaw",
    EV_DEFAULT,
    "f",
    "startyaw",
    "Sets the yaw to be used as the center of our allowed turn arc.",
    EV_NORMAL
);
Event EV_Turret_P_SetViewAngles
(
    "psetviewangles",
    EV_DEFAULT,
    "v",
    "offset",
    "Sets the view angles.",
    EV_NORMAL
);

static cvar_t *pTurretCameras = NULL;

/* [HZM coop 2026-08-16, bug-1825] finite belt for an emplaced MG. -1 = unlimited (default). */
Event EV_Turret_CoopAmmo
(
    "coopammo",
    EV_DEFAULT,
    "i",
    "rounds",
    "HZM coop: rounds left in the belt (-1 = unlimited)",
    EV_NORMAL
);


/*
===============
TurretGun::EventCoopAmmo   [HZM coop 2026-08-16, bug-1825]
===============
*/
void TurretGun::EventCoopAmmo(Event *ev)
{
    m_iCoopAmmo = ev->GetInteger(1);
}

/*
HZM coop [2026-10-12, left gun] the per-gun belt / heat / rest commands - see weapturret.h. Every one
is an ordinary event, so it can be given from script (`local.gun coopheatrates 40 8 25 2`) or from the
server block of a tik.
*/
Event EV_Turret_CoopGetAmmo
(
    "coopammo",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: rounds left in the belt (-1 = unlimited)",
    EV_GETTER
);
Event EV_Turret_CoopGetHeat
(
    "coopheat",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: barrel heat, 0 (cold) to 100 (cooked)",
    EV_GETTER
);
Event EV_Turret_CoopGetOverheated
(
    "coopoverheated",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: 1 while the gun is cooked and cooling down",
    EV_GETTER
);
Event EV_Turret_CoopNoResupply
(
    "coopnoresupply",
    EV_DEFAULT,
    "i",
    "state",
    "HZM coop: 1 = nothing refills this gun's belt; the empty line is 'Belt empty' in the event feed",
    EV_NORMAL
);
Event EV_Turret_CoopDrySound
(
    "coopdrysound",
    EV_DEFAULT,
    "s",
    "alias",
    "HZM coop: sound alias played once per trigger pull on an empty belt",
    EV_NORMAL
);
Event EV_Turret_CoopAiBelt
(
    "coopaibelt",
    EV_DEFAULT,
    "i",
    "state",
    "HZM coop: 1 = an AI gunner fires at the gun's own firedelay, his shots come off the belt and he stops firing at 0",
    EV_NORMAL
);
Event EV_Turret_CoopFlMgScripted
(
    "coop_flmgscripted",
    EV_DEFAULT,
    "i",
    "state",
    "HZM coop [flmg99]: 1 = an AI gunner's rounds leave only on coop_flmgshot (a Frontline disc soldier's fire clip "
    "marks); the burst state still runs (it picks his fire / idle anim script), no AI heat. 0 = as before",
    EV_NORMAL
);
Event EV_Turret_CoopFlMgShot
(
    "coop_flmgshot",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop [flmg99]: one AI round now (coop_flmgscripted guns with a live actor gunner only; else nothing)",
    EV_NORMAL
);
Event EV_Turret_CoopHeatRates
(
    "coopheatrates",
    EV_DEFAULT,
    "ffffF",
    "heat bleed cool lock hot",
    "HZM coop: heat per second of fire, bleed per second between bursts, cooling per second while cooked, seconds "
    "the gun is dead after a cook-off, heat per second of fire while cooked (default 2.5 x heat). "
    "The MG42's are 50 8 25 2 125.",
    EV_NORMAL
);
Event EV_Turret_CoopRestPitch
(
    "cooprestpitch",
    EV_DEFAULT,
    "f",
    "pitch",
    "HZM coop: unmanned, the gun eases to this pitch (0 level, positive muzzle down) instead of dropping its butt",
    EV_NORMAL
);
// HZM coop [eng102-mg 2026-12-05] the Frontline disc gunner's hand hold (FL FIDELITY AN61)
Event EV_Turret_CoopHandGrip
(
    "coop_mghandgrip",
    EV_DEFAULT,
    "VV",
    "offset angles",
    "HZM coop [eng102-mg]: the gun's frame in its holder's tag_weapon_right frame (offset in the tag's axes, angles of "
    "the gun's axes in the tag's frame): a held gun snaps to it (the disc rule: its grip node on his hand). No "
    "arguments = none: the gun keeps the offset it had from the hand at the 0xc808 frame",
    EV_NORMAL
);
Event EV_Turret_CoopHandReset
(
    "coop_mghandreset",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop [eng102-mg]: the disc RESETMMG - the hold off and the gun back to its mount pose (where it was at its "
    "first hold); nothing when it was never held",
    EV_NORMAL
);
Event EV_Turret_CoopHandHeld
(
    "coop_mghandheld",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop [eng102-mg]: 1 while a gunner's hand holds this gun, else 0",
    EV_GETTER
);

static int HZM_MgHandMode()
{
    // 0 = the hold never runs; 1 = a gun with a grip (coop_mghandgrip: the disc rule, its grip node on his hand) is
    // carried whole, one without turns on its mount; 2 = every held gun is placed whole by the hand
    static cvar_t *cv = NULL;
    if (!cv) {
        cv = gi.Cvar_Get("sv_hzmMgHand", "1", 0);
    }
    return cv->integer;
}

static bool HZM_MgHandLog()
{
    static cvar_t *cv = NULL;
    if (!cv) {
        cv = gi.Cvar_Get("sv_hzmMgHandLog", "0", 0);
    }
    return cv->integer != 0;
}

bool TurretGun::CoopHandPinned() const
{
    return !m_bCoopHandGripSet && HZM_MgHandMode() != 2;
}

bool TurretGun::CoopHandHolds(Entity *pActor) const
{
    return m_bCoopHand && pActor && m_pCoopHandActor == pActor && HZM_MgHandMode() != 0;
}

void TurretGun::CoopHandSeat(Entity *pActor, float fYaw, Vector& vOut) const
{
    float s = sin(DEG2RAD(fYaw));
    float c = cos(DEG2RAD(fYaw));

    vOut    = m_vCoopHandRestOrigin;
    vOut[0] += c * m_vCoopHandSeat[0] - s * m_vCoopHandSeat[1];
    vOut[1] += s * m_vCoopHandSeat[0] + c * m_vCoopHandSeat[1];
    vOut[2] = pActor->origin[2];
}

void TurretGun::CoopHandSet(Entity *pActor, bool bOn)
{
    int           iTag;
    orientation_t tor;
    vec3_t        gax[3];
    Vector        d;
    float         s, c;
    int           i, j;

    if (!bOn) {
        if (!m_bCoopHand || (pActor && m_pCoopHandActor != pActor)) {
            return;
        }
        m_bCoopHand       = false;
        m_bCoopHandAimSet = false;
        m_pCoopHandActor  = NULL;
        if (HZM_MgHandLog()) {
            gi.Printf(
                "^~^~^ MGHAND gun %d off (0xc809) actor %d t %.2f origin %.1f %.1f %.1f angles %.1f %.1f %.1f\n",
                entnum,
                pActor ? pActor->entnum : -1,
                level.time,
                origin[0],
                origin[1],
                origin[2],
                angles[0],
                angles[1],
                angles[2]
            );
        }
        if (m_bCoopHandGripSet && m_bCoopHandRest) {
            // a carried gun: his leave clip sets it down here - our grip is not the disc's to the unit, so it eases
            // onto its mount from this frame rather than hang where the hand let go until RESETMMG
            m_vCoopHandSettleOrg = origin;
            m_vCoopHandSettleAng = angles;
            m_fCoopHandSettle    = level.time;
        }
        return;
    }

    if (!pActor || !pActor->edict->tiki || HZM_MgHandMode() == 0) {
        return;
    }
    if (m_bCoopHand && m_pCoopHandActor == pActor) {
        return; // the disc sets the same byte again (777 carries five 0xc808)
    }
    if (owner && owner != pActor) {
        return; // a player or another gunner has it
    }
    iTag = gi.Tag_NumForName(pActor->edict->tiki, "tag_weapon_right");
    if (iTag < 0) {
        return;
    }
    if (!m_bCoopHandRest) {
        m_vCoopHandRestOrigin = origin;
        m_vCoopHandRestAngles = angles;
        m_bCoopHandRest       = true;
    }

    pActor->GetTag(iTag, &tor);
    if (!m_bCoopHandGripSet) {
        // the offset the gun has from the hand at this frame
        AnglesToAxis(angles, gax);
        d = origin - Vector(tor.origin);
        for (i = 0; i < 3; i++) {
            m_vCoopHandGripPos[i] = DotProduct(d, tor.axis[i]);
            for (j = 0; j < 3; j++) {
                m_mCoopHandGrip[j][i] = DotProduct(gax[j], tor.axis[i]);
            }
        }
    }

    // where he stands from the pivot, in his own yaw frame (the disc ATTACHTOWAYPOINT keeps him there)
    d                 = pActor->origin - m_vCoopHandRestOrigin;
    s                 = sin(DEG2RAD(pActor->angles[1]));
    c                 = cos(DEG2RAD(pActor->angles[1]));
    m_vCoopHandSeat   = Vector(c * d[0] + s * d[1], -s * d[0] + c * d[1], 0);
    m_vCoopHandAim    = angles;
    m_bCoopHandAimSet = true;
    m_iCoopHandTag    = iTag;
    m_pCoopHandActor  = pActor;
    m_bCoopHand       = true;
    m_fCoopHandLog    = 0;
    m_fCoopHandSettle = -1;

    if (HZM_MgHandLog()) {
        gi.Printf(
            "^~^~^ MGHAND gun %d on (0xc808) actor %d t %.2f mode %d grip %s %.1f %.1f %.1f seat %.1f %.1f hand %.1f %.1f "
            "%.1f gun %.1f %.1f %.1f\n",
            entnum,
            pActor->entnum,
            level.time,
            HZM_MgHandMode(),
            m_bCoopHandGripSet ? "snap" : "kept",
            m_vCoopHandGripPos[0],
            m_vCoopHandGripPos[1],
            m_vCoopHandGripPos[2],
            m_vCoopHandSeat[0],
            m_vCoopHandSeat[1],
            tor.origin[0],
            tor.origin[1],
            tor.origin[2],
            origin[0],
            origin[1],
            origin[2]
        );
    }
}

void TurretGun::CoopHandReset()
{
    if (m_bCoopHand) {
        CoopHandSet(m_pCoopHandActor, false);
    }
    m_bCoopHand      = false;
    m_pCoopHandActor = NULL;
    if (!m_bCoopHandRest || m_fCoopHandSettle >= 0) {
        return;
    }
    if ((origin - m_vCoopHandRestOrigin).length() > 1.0f
        || fabs(AngleSubtract(angles[1], m_vCoopHandRestAngles[1])) > 1.0f
        || fabs(AngleSubtract(angles[0], m_vCoopHandRestAngles[0])) > 1.0f
        || fabs(AngleSubtract(angles[2], m_vCoopHandRestAngles[2])) > 1.0f) {
        // a gun let go of off its mount eases back over 0.5 s (a snap reads as a pop on every client)
        m_vCoopHandSettleOrg = origin;
        m_vCoopHandSettleAng = angles;
        m_fCoopHandSettle    = level.time;
    } else {
        m_fCoopHandSettle = -1;
        setOrigin(m_vCoopHandRestOrigin);
        setAngles(m_vCoopHandRestAngles);
    }
    if (HZM_MgHandLog()) {
        gi.Printf(
            "^~^~^ MGHAND gun %d reset (RESETMMG) t %.2f %s %.1fu\n",
            entnum,
            level.time,
            m_fCoopHandSettle >= 0 ? "easing back" : "on its mount",
            (origin - m_vCoopHandRestOrigin).length()
        );
    }
}

void TurretGun::CoopHandSettle()
{
    float  f;
    Vector a;
    int    i;

    if (m_fCoopHandSettle < 0 || !m_bCoopHandRest) {
        return;
    }
    f = (level.time - m_fCoopHandSettle) / 0.5f;
    if (f >= 1.0f) {
        m_fCoopHandSettle = -1;
        setOrigin(m_vCoopHandRestOrigin);
        setAngles(m_vCoopHandRestAngles);
        if (HZM_MgHandLog()) {
            gi.Printf("^~^~^ MGHAND gun %d on its mount t %.2f\n", entnum, level.time);
        }
        return;
    }
    f = f * f * (3.0f - 2.0f * f);
    for (i = 0; i < 3; i++) {
        a[i] = m_vCoopHandSettleAng[i] + AngleSubtract(m_vCoopHandRestAngles[i], m_vCoopHandSettleAng[i]) * f;
    }
    setOrigin(m_vCoopHandSettleOrg + (m_vCoopHandRestOrigin - m_vCoopHandSettleOrg) * f);
    setAngles(a);
}

void TurretGun::CoopHandThink()
{
    Entity       *pActor;
    orientation_t tor;
    vec3_t        gax[3];
    vec3_t        ang;
    Vector        org;
    int           i, j, iMode;

    if (!m_bCoopHand) {
        return;
    }
    pActor = m_pCoopHandActor;
    iMode  = HZM_MgHandMode();
    if (!iMode || !pActor || !pActor->edict->tiki || (owner && owner != pActor)) {
        // the holder is gone or someone else took the gun: it stays where the hand left it
        CoopHandSet(pActor, false);
        m_bCoopHand      = false;
        m_pCoopHandActor = NULL;
        return;
    }
    pActor->GetTag(m_iCoopHandTag, &tor);
    org = Vector(tor.origin);
    for (i = 0; i < 3; i++) {
        VectorMA(org, m_vCoopHandGripPos[i], tor.axis[i], org);
        VectorClear(gax[i]);
        for (j = 0; j < 3; j++) {
            VectorMA(gax[i], m_mCoopHandGrip[i][j], tor.axis[j], gax[i]);
        }
    }
    MatrixToEulerAngles(gax, ang);
    if (CoopHandPinned()) {
        org = m_vCoopHandRestOrigin; // the hand turns the gun on its mount
    }
    setOrigin(org);
    setAngles(Vector(ang));

    if (HZM_MgHandLog() && level.time >= m_fCoopHandLog) {
        m_fCoopHandLog = level.time + (gi.Cvar_Get("sv_hzmMgHandLog", "0", 0)->integer >= 2 ? 0.0f : 0.5f); // 2 = every frame
        gi.Printf(
            "^~^~^ MGHAND gun %d follow actor %d t %.2f anim %d off-pivot %.1f angles %.1f %.1f %.1f aim %.1f %.1f\n",
            entnum,
            pActor->entnum,
            level.time,
            pActor->IsSubclassOfAnimate() ? static_cast<Animate *>(pActor)->CurrentAnim(0) : -1,
            (org - m_vCoopHandRestOrigin).length(),
            ang[0],
            ang[1],
            ang[2],
            m_vCoopHandAim[0],
            m_vCoopHandAim[1]
        );
        if (gi.Cvar_Get("sv_hzmMgHandLog", "0", 0)->integer >= 3 && pActor->IsSubclassOfAnimate()) { // 3 = his clips too
            Animate *pAnim = static_cast<Animate *>(pActor);
            for (i = 0; i < MAX_FRAMEINFOS; i++) {
                if (pActor->edict->s.frameInfo[i].weight > 0.01f && pAnim->CurrentAnim(i) >= 0) {
                    gi.Printf(
                        "^~^~^ MGCLIP actor %d t %.2f slot %d %s w %.2f at %.2f\n", pActor->entnum, level.time, i, pAnim->AnimName(i),
                        pActor->edict->s.frameInfo[i].weight, pActor->edict->s.frameInfo[i].time
                    );
                }
            }
        }
    }
}

void TurretGun::EventCoopHandGrip(Event *ev)
{
    vec3_t ax[3];
    int    i, j;

    if (ev->NumArgs() < 2) {
        m_bCoopHandGripSet = false;
        return;
    }
    m_vCoopHandGripPos = ev->GetVector(1);
    AnglesToAxis(ev->GetVector(2), ax);
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            m_mCoopHandGrip[i][j] = ax[i][j];
        }
    }
    m_bCoopHandGripSet = true;
}

void TurretGun::EventCoopHandReset(Event *ev)
{
    CoopHandReset();
}

void TurretGun::EventCoopHandHeld(Event *ev)
{
    ev->AddInteger(m_bCoopHand ? 1 : 0);
}

void TurretGun::EventCoopGetAmmo(Event *ev)
{
    ev->AddInteger(m_iCoopAmmo);
}

void TurretGun::EventCoopGetHeat(Event *ev)
{
    ev->AddFloat(m_fHeat);
}

void TurretGun::EventCoopGetOverheated(Event *ev)
{
    ev->AddInteger(m_bOverheated ? 1 : 0);
}

void TurretGun::EventCoopNoResupply(Event *ev)
{
    m_bCoopNoResupply = ev->GetInteger(1) != 0;
}

void TurretGun::EventCoopDrySound(Event *ev)
{
    m_sCoopDrySound = ev->GetString(1);
}

void TurretGun::EventCoopAiBelt(Event *ev)
{
    m_bCoopAiBelt = ev->GetInteger(1) != 0;
}

void TurretGun::EventCoopHeatRates(Event *ev)
{
    float fHeat  = ev->GetFloat(1);
    float fBleed = ev->GetFloat(2);
    float fCool  = ev->GetFloat(3);
    float fLock  = ev->GetFloat(4);

    // a gun that cannot cool, or cooks in under a fifth of a second, is a typo
    if (fHeat < 1.0f || fHeat > 500.0f || fBleed < 0.0f || fCool < 1.0f || fLock < 0.0f) {
        ScriptError("coopheatrates: heat 1..500, bleed >= 0, cool >= 1, lock >= 0");
        return;
    }
    m_fCoopHeatRate  = fHeat;
    m_fCoopBleedRate = fBleed;
    m_fCoopCoolRate  = fCool;
    m_fCoopLockTime  = fLock;
    m_fCoopHotRate   = (ev->NumArgs() > 4) ? ev->GetFloat(5) : fHeat * 2.5f;
    if (m_fCoopHotRate < fHeat) {
        m_fCoopHotRate = fHeat;
    }
}

// HZM coop [flmg99 2026-12-03] a Frontline disc gunner (anim/fl_mg.scr, FL FIDELITY AN44): the disc fires the gun on
// the fire clip's 0xc804 marks (event 125 -> bi_1a(gun)), not on a burst timer. Scripted: AI_DoFiring keeps its burst
// state (IsFiring picks mg42_shoot.scr / mg42_idle.scr) and its aim, but its own rounds and heat are off; each mark
// sends coop_flmgshot. Only an AI owner is affected: a player on the gun runs P_ThinkActive as always.
void TurretGun::EventCoopFlMgScripted(Event *ev)
{
    m_bCoopFlMgScripted = ev->GetInteger(1) != 0;
    if (m_bCoopFlMgScripted) {
        m_bOverheated = false;
        m_fHeat       = 0.0f;
    }
}

void TurretGun::EventCoopFlMgShot(Event *ev)
{
    float  fSavedDamage;
    Vector vSavedSpread;
    float  fBonus;

    if (!m_bCoopFlMgScripted || !owner || !owner->IsSubclassOfActor() || owner->IsDead()) {
        return;
    }
    // the same AI scale as every AI round (coop_mg42AiDamage, coop spread bonus), for this shot only
    fSavedDamage               = bulletdamage[FIRE_PRIMARY];
    bulletdamage[FIRE_PRIMARY] = fSavedDamage * HZM_AiTurretDamageScale();
    vSavedSpread               = m_vAIBulletSpread[FIRE_PRIMARY];
    fBonus                     = HZM_AiTurretSpreadBonus();
    m_vAIBulletSpread[FIRE_PRIMARY][0] += fBonus;
    m_vAIBulletSpread[FIRE_PRIMARY][1] += fBonus;
    Fire(FIRE_PRIMARY);
    m_vAIBulletSpread[FIRE_PRIMARY] = vSavedSpread;
    bulletdamage[FIRE_PRIMARY]      = fSavedDamage;
}

void TurretGun::EventCoopRestPitch(Event *ev)
{
    m_fCoopRestPitch = Q_clamp_float(ev->GetFloat(1), -80.0f, 80.0f);
    m_bCoopRest      = true;
}

/*
An AI gunner's shots come off the belt (coopaibelt 1). Counted at the shot itself: AI_DoFiring calls
Fire() every frame it is in a burst, and the round leaves on the fire animation's `shoot` entry, so
Fire() calls are not rounds. A player's rounds are counted where they always were (P_ThinkActive).
*/
void TurretGun::CoopShoot(Event *ev)
{
    float fBefore = m_fLastFireTime;

    Weapon::Shoot(ev);

    if (m_bCoopAiBelt && m_iCoopAmmo > 0 && owner && owner->IsSubclassOfActor() && m_fLastFireTime != fBefore) {
        m_iCoopAmmo--;
    }
}

/*
The trigger on an empty belt. Once per pull: the click (a gun that has one), and for a gun nothing
refills the line "Belt empty" in the event feed (the gunner's own line; a cgame without the feed, or
Hardcore, gets it as a centre print). Any other belted gun keeps its "resupply from an ammo box"
centre print.
*/
void TurretGun::CoopDryPull()
{
    Player *pOwner = NULL;

    if (owner && owner->IsSubclassOfPlayer()) {
        pOwner = static_cast<Player *>(owner.Pointer());
    }
    // a gun the ammo box refills keeps its line as it always was: the centre print, sent again on
    // every frame the trigger is held, so it stays up for as long as he holds it (bug-1825)
    if (pOwner && !m_bCoopNoResupply) {
        gi.centerprintf(pOwner->edict, "BELT EMPTY - resupply from an ammo box");
    }

    if (m_bCoopDryLatch) {
        return;
    }
    m_bCoopDryLatch = true;

    if (m_sCoopDrySound.length()) {
        Sound(m_sCoopDrySound, CHAN_WEAPON);
    }
    if (pOwner && m_bCoopNoResupply && !G_CoopFeedPrint(pOwner->edict - g_entities, 2, "mgbelt", "Belt empty", true)) {
        gi.centerprintf(pOwner->edict, "Belt empty");
    }
}

/*
cooprestpitch: nobody on the gun, it settles on its rest. Retail lets the butt drop until it meets
the ground or 80 degrees (ThinkIdle below) - right for a pintle mount with a free butt, wrong for a
gun standing on a bipod on a sandbag 40 u up, where the butt swings through to the trace and the
barrel is left pointing at the sky. Eased from either side: fast while far, never under 12 degrees a
second, so it arrives. Returns true when it has dealt with this frame.
*/
/*
HZM coop [2026-10-12, low gun] Is the gun low for the man behind it? The AI's own test: Actor::
ThinkHoldGun_TurretGun gives a gunner whose feet are h under the gun the crouch weight (71.8 - h) /
33.1 and crouches him at 0.5 and over - a gun under 55.25 u. The player's feet are on the ground he
is held on (P_ThinkActive: m_fUserDistance behind the gun). The weight is kept for his seat.
*/
bool TurretGun::CoopUserLow(Entity *pUser)
{
    Vector  vForward, vPos, vEnd, vMins, vMaxs;
    trace_t trace;

    m_fCoopUserCrouch = 0.0f;
    if (!pUser) {
        return false;
    }
    Vector(0, angles[1], 0).AngleVectorsLeft(&vForward);
    vPos    = origin - vForward * m_fUserDistance;
    vEnd    = vPos;
    vEnd[2] -= 80.0f;
    vMins    = pUser->mins;
    vMaxs    = pUser->maxs;
    vMaxs[2] = pUser->mins[2] + 4.0f;

    trace = G_Trace(vPos, vMins, vMaxs, vEnd, pUser, MASK_PLAYERSOLID, qtrue, "TurretGun::CoopUserLow");
    if (trace.allsolid || trace.startsolid || trace.fraction == 1.0f) {
        return false;
    }
    m_fCoopUserCrouch = (71.8f - (origin[2] - trace.endpos[2])) / 33.1f;
    if (m_fCoopUserCrouch > 1.0f) {
        m_fCoopUserCrouch = 1.0f;
    }
    if (m_fCoopUserCrouch < 0.5f) {
        m_fCoopUserCrouch = 0.0f;
        return false;
    }
    return true;
}

bool TurretGun::CoopThinkRest()
{
    float fDiff, fStep;

    if (!m_bCoopRest) {
        return false;
    }
    if (angles[0] > 180) {
        angles[0] -= 360;
    }
    fDiff = m_fCoopRestPitch - angles[0];
    if (fDiff == 0.0f) {
        return true;
    }
    fStep = Q_max(fabs(fDiff) * 5.0f, 12.0f) * level.frametime;
    if (fabs(fDiff) <= fStep) {
        angles[0] = m_fCoopRestPitch;
    } else {
        angles[0] += (fDiff > 0.0f) ? fStep : -fStep;
    }
    m_fIdlePitchSpeed = 0;
    m_iIdleHitCount   = 0;
    setAngles(angles);
    return true;
}

CLASS_DECLARATION(Weapon, TurretGun, NULL) {
    {&EV_Trigger_Effect,              NULL                                   },
    {&EV_Item_DropToFloor,            &TurretGun::PlaceTurret                },
    {&EV_Item_Pickup,                 NULL                                   },
    {&EV_Weapon_Shoot,                &TurretGun::CoopShoot                  },
    {&EV_Use,                         &TurretGun::TurretUsed                 },
    {&EV_Turret_P_SetPlayerUsable,    &TurretGun::P_SetPlayerUsable          },
    {&EV_Turret_CoopAmmo,             &TurretGun::EventCoopAmmo              },
    {&EV_Turret_CoopGetAmmo,          &TurretGun::EventCoopGetAmmo           },
    {&EV_Turret_CoopGetHeat,          &TurretGun::EventCoopGetHeat           },
    {&EV_Turret_CoopGetOverheated,    &TurretGun::EventCoopGetOverheated     },
    {&EV_Turret_CoopNoResupply,       &TurretGun::EventCoopNoResupply        },
    {&EV_Turret_CoopDrySound,         &TurretGun::EventCoopDrySound          },
    {&EV_Turret_CoopAiBelt,           &TurretGun::EventCoopAiBelt            },
    {&EV_Turret_CoopFlMgScripted,     &TurretGun::EventCoopFlMgScripted      },
    {&EV_Turret_CoopFlMgShot,         &TurretGun::EventCoopFlMgShot          },
    {&EV_Turret_CoopHeatRates,        &TurretGun::EventCoopHeatRates         },
    {&EV_Turret_CoopRestPitch,        &TurretGun::EventCoopRestPitch         },
    {&EV_Turret_CoopHandGrip,         &TurretGun::EventCoopHandGrip          }, // HZM coop [eng102-mg]
    {&EV_Turret_CoopHandReset,        &TurretGun::EventCoopHandReset         }, // HZM coop [eng102-mg]
    {&EV_Turret_CoopHandHeld,         &TurretGun::EventCoopHandHeld          }, // HZM coop [eng102-mg]
    {&EV_Turret_SetUsable,            &TurretGun::EventSetUsable             },
    {&EV_Turret_IdleCheckOffset,      &TurretGun::SetIdleCheckOffset         },
    {&EV_Turret_P_ViewOffset,         &TurretGun::P_SetViewOffset            },
    {&EV_Turret_MaxIdlePitch,         &TurretGun::EventMaxIdlePitch          },
    {&EV_Turret_MaxIdleYaw,           &TurretGun::EventMaxIdleYaw            },
    {&EV_Turret_AI_SetAimTarget,      &TurretGun::AI_EventSetAimTarget       },
    {&EV_Turret_AI_SetAimOffset,      &TurretGun::AI_EventSetAimOffset       },
    {&EV_Turret_AI_ClearAimTarget,    &TurretGun::AI_EventClearAimTarget     },
    {&EV_Turret_AI_StartFiring,       &TurretGun::AI_EventStartFiring        },
    {&EV_Turret_AI_StopFiring,        &TurretGun::AI_EventStopFiring         },
    {&EV_Turret_AI_TurnSpeed,         &TurretGun::AI_EventTurnSpeed          },
    {&EV_Turret_AI_PitchSpeed,        &TurretGun::AI_EventPitchSpeed         },
    {&EV_Turret_PitchCaps,            &TurretGun::EventPitchCaps             },
    {&EV_Turret_MaxYawOffset,         &TurretGun::EventMaxYawOffset          },
    {&EV_Turret_YawCenter,            &TurretGun::EventYawCenter             },
    {&EV_Turret_P_UserDistance,       &TurretGun::P_EventUserDistance        },
    {&EV_Turret_P_ViewJitter,         &TurretGun::P_EventViewJitter          },
    {&EV_Turret_EventDoJitter,        &TurretGun::P_EventDoJitter            },
    {&EV_Turret_AI_BurstFireSettings, &TurretGun::AI_EventBurstFireSettings  },
    {&EV_Turret_P_SetThread,          &TurretGun::EventSetThread             },
    {&EV_Turret_SetMaxUseAngle,       &TurretGun::P_SetMaxUseAngle           },
    {&EV_Turret_SetStartYaw,          &TurretGun::P_SetStartYaw              },
    {&EV_Turret_P_SetViewAngles,      &TurretGun::P_SetViewAnglesForTurret   },
    {&EV_SetViewangles,               &TurretGun::P_SetViewangles            },
    {&EV_GetViewangles,               &TurretGun::P_GetViewangles            },
    {&EV_Turret_AI_SetTargetType,     &TurretGun::AI_EventSetTargetType      },
    {&EV_Turret_AI_SetTargetType2,    &TurretGun::AI_EventSetTargetType      },
    {&EV_Turret_AI_GetTargetType,     &TurretGun::AI_EventGetTargetType      },
    {&EV_Turret_AI_ConvergeTime,      &TurretGun::AI_EventSetConvergeTime    },
    {&EV_Turret_AI_SuppressTime,      &TurretGun::AI_EventSetSuppressTime    },
    {&EV_Turret_AI_SuppressWaitTime,  &TurretGun::AI_EventSetSuppressWaitTime},
    {&EV_Turret_AI_SuppressWidth,     &TurretGun::AI_EventSetSuppressWidth   },
    {&EV_Turret_AI_SuppressHeight,    &TurretGun::AI_EventSetSuppressHeight  },
    {&EV_Turret_AI_SetBulletSpread,   &TurretGun::AI_EventSetBulletSpread    },
    {NULL,                            NULL                                   }
};

TurretGun::TurretGun()
{
    entflags |= ECF_TURRET;

    AddWaitTill(STRING_ONTARGET);

    // HZM coop [2026-10-12, left gun] per-gun belt / heat / rest settings: off, and the MG42's
    // numbers. Set before the savegame return - none of them is archived, and these defaults are
    // the retail-equivalent behaviour.
    m_bCoopNoResupply = false;
    m_bCoopAiBelt     = false;
    m_bCoopFlMgScripted = false; // HZM coop [flmg99]
    m_bCoopHand        = false; // HZM coop [eng102-mg] the disc hand hold: off
    m_bCoopHandRest    = false;
    m_bCoopHandGripSet = false;
    m_bCoopHandAimSet  = false;
    m_iCoopHandTag     = -1;
    m_fCoopHandLog     = 0;
    m_fCoopHandSettle  = -1;
    m_fCoopAiRofDebt  = 1.0f;
    m_bCoopDryLatch   = false;
    m_fCoopHeatRate   = 50.0f;
    m_fCoopBleedRate  = 8.0f;
    m_fCoopCoolRate   = 25.0f;
    m_fCoopLockTime   = 2.0f;
    m_fCoopHotRate    = 125.0f;
    m_bCoopRest       = false;
    m_fCoopUserCrouch = 0.0f;
    m_fCoopRestPitch  = 0.0f;

    if (LoadingSavegame) {
        return;
    }

    // turrets must not respawn
    // it can't be picked up
    setRespawn(qfalse);

    // allow monsters to use the turret
    respondto = TRIGGER_PLAYERS | TRIGGER_MONSTERS;

    // set the clipmask
    edict->clipmask = MASK_AUTOCALCLIFE;

    // make the turret already usable
    m_bUsable       = true;
    m_bPlayerUsable = true;
    m_bRestable     = true;

    // set the fakebullets
    m_bFakeBullets = (spawnflags & FAKEBULLETS);

    m_fIdlePitchSpeed = 0;
    m_iIdleHitCount   = 0;
    m_fMaxIdlePitch   = -80;
    m_fMaxIdleYaw     = 180;

    // set the size
    setSize(Vector(-16, -16, -8), Vector(16, 16, 32));

    // setup the turret angles cap
    m_fTurnSpeed    = 180;
    m_fAIPitchSpeed = 180;
    m_fPitchUpCap   = -45;
    m_fPitchDownCap = 45;
    m_fMaxYawOffset = 180;
    m_fUserDistance = 64;

    // set the idle angles
    m_vIdleCheckOffset = Vector(-56, 0, 0);

    // set the burst time
    m_fMinBurstTime = 0;
    m_fMaxBurstTime = 0;
    // set the burst delay
    m_fMinBurstDelay = 0;
    m_fMaxBurstDelay = 0;

    m_fFireToggleTime = level.time;
    m_iFiring         = TURRETFIRESTATE_NONE;
    m_iTargetType     = 0;

    m_iCoopAmmo = -1;   // [HZM coop bug-1825] unlimited unless a script sets a belt
    m_bAiBurstAuto = false;   // HZM coop bug-1843
    m_iAiAimOffTime = 0;      // HZM coop bug-1851
    m_vAiAimOff     = vec_zero;
    // HZM coop: MG overheat state
    m_fHeat                = 0;
    m_bOverheated          = false;
    m_fAiHeatCeiling       = 0.0f;   // HZM coop - rolled lazily on first AI burst
    m_fAiResumeAt          = 0.0f;
    m_fOverheatLockUntil   = 0.0f;
    m_bFiringBeforeOverheat = false;   // HZM coop - AI resume-after-cooldown latch
    m_fOverheatRecoverTime = 0;

    // set the camera
    m_pUserCamera = NULL;

    // setup the view jitter
    m_fViewJitter     = 0;
    m_fCurrViewJitter = 0;
    // turret doesn't have an owner when spawning
    m_bHadOwner  = false;
    m_pViewModel = NULL;

    m_iAIState        = TURRETAISTATE_DEFAULT;
    m_fAIConvergeTime = g_turret_convergetime->value;
    if (m_fAIConvergeTime < 0) {
        m_fAIConvergeTime = 0;
    }

    m_iAISuppressTime = g_turret_suppresstime->value * 1000;
    if (m_iAISuppressTime < 0) {
        m_iAISuppressTime = 0;
    }

    m_iAISuppressWaitTime = g_turret_suppresswaittime->value * 1000;
    if (m_iAISuppressWaitTime < 0) {
        m_iAISuppressWaitTime = 0;
    }

    m_iAILastTrackTime     = 0;
    m_iAIStartSuppressTime = 0;
    VectorClear(m_vDesiredTargetAngles);
    m_fAIDesiredTargetSpeed = 0;
    VectorClear(m_vAIDesiredTargetPosition);
    VectorClear(m_vAITargetPosition);
    VectorClear(m_vAICurrentTargetPosition);
    VectorClear(m_vAITargetSpeed);
    m_iAINextSuppressTime = 0;
    m_fAISuppressWidth    = 256;
    m_fAISuppressHeight   = 64;
    VectorClear(m_vMuzzlePosition);
    fire_delay[FIRE_PRIMARY] = 0.05f;
    m_fMaxUseAngle           = 80;
}

TurretGun::~TurretGun()
{
    Unregister(STRING_ONTARGET);

    //
    // Added in OPM:
    //  Remove the user camera if any.
    //
    if (m_pUserCamera) {
        RemoveUserCamera();
    }

    //
    // Added in OPM:
    //  Remove the view model.
    //
    if (m_pViewModel) {
        m_pViewModel->Delete();
        m_pViewModel = NULL;
    }

    //
    // Added in OPM:
    //  Detach the owner from the turret.
    //
    if (owner && owner->IsSubclassOfPlayer()) {
        Player *player = static_cast<Player *>(owner.Pointer());
        player->ExitTurret();
    }

    entflags &= ~ECF_TURRET;
}

void TurretGun::PlaceTurret(Event *ev)
{
    // Don't make the turret solid
    setSolidType(SOLID_NOT);

    // The turret shouldn't move
    setMoveType(MOVETYPE_NONE);

    showModel();

    m_fStartYaw  = angles[1];
    groundentity = NULL;

    if (m_bFakeBullets) {
        firetype[FIRE_PRIMARY] = FT_FAKEBULLET;
    }

    flags |= FL_THINK;
}

void TurretGun::ThinkIdle(void)
{
    Vector  vDir, vNewAngles, vEnd;
    trace_t trace;

    if (!m_bRestable) {
        return;
    }

    // HZM coop [2026-10-12, left gun] a gun with a rest pitch settles on it
    if (CoopThinkRest()) {
        return;
    }

    if (angles[0] > 180) {
        angles[0] -= 360;
    }

    if (angles[0] <= m_fMaxIdlePitch) {
        m_fIdlePitchSpeed = 0;
        m_iIdleHitCount   = 0;
        angles[0]         = m_fMaxIdlePitch;
        setAngles(angles);
        return;
    }

    if (m_iIdleHitCount >= 2) {
        return;
    }

    m_fIdlePitchSpeed -= level.frametime * 300.0f;

    vNewAngles = Vector(Q_max(angles[0] + level.frametime * m_fIdlePitchSpeed, m_fMaxIdlePitch), angles[1], angles[2]);

    vNewAngles.AngleVectorsLeft(&vDir);
    vEnd = origin + vDir * m_vIdleCheckOffset[0];

    trace = G_Trace(origin, vec_zero, vec_zero, vEnd, this, edict->clipmask, false, "TurretGun::Think");

    if (trace.fraction == 1.0f) {
        setAngles(vNewAngles);
        m_iIdleHitCount = 0;
        return;
    }

    int iTry;
    for (iTry = 3; iTry > 0; iTry--) {
        vNewAngles[0] = angles[0] + level.frametime * m_fIdlePitchSpeed * iTry * 0.25f;
        if (vNewAngles[0] < m_fMaxIdlePitch) {
            continue;
        }

        vNewAngles.AngleVectorsLeft(&vDir);
        vEnd = origin + vDir * m_vIdleCheckOffset[0];

        trace = G_Trace(origin, vec_zero, vec_zero, vEnd, this, edict->clipmask, false, "TurretGun::Think");

        if (trace.fraction == 1) {
            setAngles(vNewAngles);

            m_iIdleHitCount = 0;
            m_fIdlePitchSpeed *= 0.25f * iTry;
            break;
        }
    }

    if (!iTry) {
        m_fIdlePitchSpeed = 0;

        Entity *ent = G_GetEntity(trace.entityNum);

        if (ent && ent == world) {
            m_iIdleHitCount++;
        } else {
            m_iIdleHitCount = 0;
        }
    }
}

void TurretGun::AI_SetTargetAngles(vec3_t vTargAngles, float speed)
{
    float fDiff;
    float fPitchDiff, fYawDiff;
    float fTurnYawSpeed;
    float fTurnPitchSpeed;

    if (vTargAngles[0] > 180.0f) {
        vTargAngles[0] -= 360.0f;
    } else if (vTargAngles[0] < -180.0f) {
        vTargAngles[0] += 360.0f;
    }

    if (vTargAngles[0] < m_fPitchUpCap) {
        vTargAngles[0] = m_fPitchUpCap;
    } else if (vTargAngles[0] > m_fPitchDownCap) {
        vTargAngles[0] = m_fPitchDownCap;
    }

    fDiff = AngleSubtract(vTargAngles[1], m_fStartYaw);
    if (fDiff > m_fMaxYawOffset) {
        vTargAngles[1] = m_fStartYaw + m_fMaxYawOffset;
    } else if (fDiff < -m_fMaxYawOffset) {
        vTargAngles[1] = m_fStartYaw - m_fMaxYawOffset;
    }

    fYawDiff   = AngleSubtract(vTargAngles[1], angles[1]);
    fPitchDiff = AngleSubtract(vTargAngles[0], angles[0]);

    if (speed == 0) {
        fTurnYawSpeed   = m_fTurnSpeed * level.frametime;
        fTurnPitchSpeed = m_fAIPitchSpeed * level.frametime;
    } else {
        float pitchFrameSpeed, yawFrameSpeed;

        // pitch
        pitchFrameSpeed = fabs(fPitchDiff) / speed;
        if (pitchFrameSpeed > 720) {
            pitchFrameSpeed = 720;
        }
        fTurnPitchSpeed = pitchFrameSpeed * level.frametime;

        // yaw
        yawFrameSpeed = fabs(fYawDiff) / speed;
        if (yawFrameSpeed > 720) {
            yawFrameSpeed = 720;
        }
        fTurnYawSpeed = yawFrameSpeed * level.frametime;
    }

    if (fabs(fPitchDiff) < fTurnPitchSpeed) {
        angles[0] = vTargAngles[0];
    } else if (fPitchDiff > 0) {
        angles[0] += fTurnPitchSpeed;
    } else {
        angles[0] -= fTurnPitchSpeed;
    }

    if (fabs(fYawDiff) < fTurnYawSpeed) {
        angles[1] = vTargAngles[1];
    } else if (fYawDiff > 0) {
        angles[1] += fTurnYawSpeed;
    } else {
        angles[1] -= fTurnYawSpeed;
    }

    setAngles(angles);

    if (fabs(fDiff) < 2) {
        Unregister(STRING_ONTARGET);
    }
}

void TurretGun::AI_SetDesiredTargetAngles(const vec3_t angles, float speed)
{
    VectorCopy(angles, m_vDesiredTargetAngles);
    m_fAIDesiredTargetSpeed = speed;
}

void TurretGun::P_SetTargetAngles(Vector& vTargAngles)
{
    float fDiff;

    if (vTargAngles[0] > 180.0f) {
        vTargAngles[0] -= 360.0f;
    } else if (vTargAngles[0] < -180.0f) {
        vTargAngles[0] += 360.0f;
    }

    if (vTargAngles[0] < m_fPitchUpCap) {
        vTargAngles[0] = m_fPitchUpCap;
    } else if (vTargAngles[0] > m_fPitchDownCap) {
        vTargAngles[0] = m_fPitchDownCap;
    }

    fDiff = AngleSubtract(m_fPitchDownCap, angles[0]);
    if (fabs(fDiff) >= 180) {
        if (fDiff > 0.0f) {
            angles[0] += 180;
        } else {
            angles[0] -= 180;
        }
    } else {
        angles[0] = vTargAngles[0];
    }

    fDiff = AngleSubtract(vTargAngles[1], m_fStartYaw);
    if (fDiff > m_fMaxYawOffset) {
        fDiff = m_fMaxYawOffset;
    } else if (fDiff < -m_fMaxYawOffset) {
        fDiff = -m_fMaxYawOffset;
    }
    vTargAngles[1] = m_fStartYaw + fDiff;

    fDiff = AngleSubtract(vTargAngles[1], angles[1]);

    if (fabs(fDiff) >= 180) {
        if (fDiff > 0.0f) {
            angles[1] += 180;
        } else {
            angles[1] -= 180;
        }
    } else {
        angles[1] = vTargAngles[1];
    }

    setAngles(angles);
}

bool TurretGun::AI_CanTarget(const vec3_t pos)
{
    vec3_t delta;
    Vector vAngles;
    float  ang;
    float  yawCap;

    VectorSubtract(pos, origin, delta);
    vectoangles(delta, vAngles);

    ang = AngleSubtract(vAngles[1], m_fStartYaw);

    if (vAngles[0] > 180) {
        vAngles[0] -= 360;
    } else if (vAngles[0] < -180) {
        vAngles[0] += 360;
    }

    if (vAngles[0] < m_fPitchUpCap || vAngles[0] > m_fPitchDownCap) {
        return false;
    }

    yawCap = AngleSubtract(vAngles[1], m_fStartYaw);
    if (yawCap > m_fMaxYawOffset) {
        return false;
    } else if (yawCap < -m_fMaxYawOffset) {
        return false;
    }

    return true;
}

void TurretGun::P_ThinkActive(void)
{
    Player *player;
    float   fDiff;
    Vector  vTarg;
    Vector  vTargAngles;
    Vector  vAngles;
    Vector  vPos;
    Vector  vEnd;
    Vector  vForward;
    Vector  vMins;
    Vector  vMaxs;
    trace_t trace;

    // HZM coop - third-person gunner must SEE the world gun (mirror of the vehicleturret
    // UpdateRemoteControl sync; the 1P eyes-bone viewmodel is skipped client-side in 3P)
    if (m_pViewModel && owner && owner->IsSubclassOfPlayer()) {
        if (static_cast<Player *>(owner.Pointer())->m_bCoopView3p) {
            edict->r.svFlags &= ~SVF_NOTSINGLECLIENT;
        } else {
            edict->r.svFlags |= SVF_NOTSINGLECLIENT;
        }
    }

    // Limit the pitch
    if (m_vUserViewAng[0] < m_fPitchUpCap) {
        m_vUserViewAng[0] = m_fPitchUpCap;
    } else if (m_vUserViewAng[0] > m_fPitchDownCap) {
        m_vUserViewAng[0] = m_fPitchDownCap;
    }

    //
    // Limit the yaw
    //

    fDiff = AngleSubtract(m_vUserViewAng[1], m_fStartYaw);
    fDiff = Q_clamp_float(fDiff, -m_fMaxYawOffset, m_fMaxYawOffset);

    m_vUserViewAng[1] = m_fStartYaw + fDiff;

    // Set the user's view angles
    owner->SetViewAngles(m_vUserViewAng);

    //
    // Set the weapon angles to make it point straight
    // to the user's target
    //

    vTarg       = owner->GunTarget(false) - origin;
    vTargAngles = vTarg.toAngles();
    P_SetTargetAngles(vTargAngles);

    // HZM coop [sofix 2026-12-23] diagnostic, off by default: the gun a player holds, one line a server frame
    if (HZM_MgHandLog()) {
        gi.Printf(
            "^~^~^ MGUSER gun %d player %d t %.3f fire %d view %.2f %.2f target %.0fu gun %.2f %.2f %.2f jitter %.2f model %d at %.3f\n",
            entnum,
            owner->entnum,
            level.time,
            (int)m_iFiring,
            m_vUserViewAng[0],
            m_vUserViewAng[1],
            vTarg.length(),
            angles[0],
            angles[1],
            angles[2],
            m_fCurrViewJitter,
            m_pViewModel ? m_pViewModel->CurrentAnim(m_iAnimSlot) : -1,
            m_pViewModel ? m_pViewModel->edict->s.frameInfo[m_iAnimSlot].time : -1.0f
        );
    }

    // Handle firing -- HZM coop: MG OVERHEAT. Sustained fire builds heat; at the cap the gun overheats
    // and is locked out for a 10s cooldown (steam hiss + an "OVERHEATED" centerprint to the gunner).
    // Heat bleeds off while not firing so short bursts are fine.
    // HZM coop: MG42 HEAT METER - a continuous heat CYCLE (0..100), not a fixed timer. Heat builds the
    // more you fire and bleeds off while idle; at 100 the gun overheats (cooldown sound + lockout) and
    // the meter visibly drops while locked, becoming ready again once it cools back to 0. The value is
    // mirrored to the gunner's STAT_MGHEAT so cgame draws the red heat bar.
    // [user 2026-08-07] Overheat is no longer a hard lockout. You may keep firing while the red bar
    // drains - the gun just cooks itself far faster, so nursing it is a real choice instead of a
    // forced wait. Cooling still runs underneath, so laying off is always the faster way back to a
    // cold gun.
    // [user 2026-08-07] HARD FLOOR: for the first 2s after a cook-off the gun is dead no matter
    // what the trigger says. Firing through the cooldown (below) only becomes available after that,
    // so overheating always costs a real beat instead of being something you can hold straight
    // through. Cooling still runs during the lock.
    // [2026-10-12, left gun] The five rates are per gun (coopheatrates); the defaults are the
    // numbers that stood here: 50 heat, 8 bleed, 25 cool, 2 s lock, 125 hot.
    //
    // [bug-3639] The trigger on an EMPTY belt is taken here, before the heat branches, for every
    // belted gun: the gun is simply not firing, so the barrel cools. It used to be tested inside
    // the firing branches, after the frame's heat had been added - and P_UserAim raises m_iFiring
    // again on every command while the button is down - so a held trigger heated an empty MG42 to
    // a cook-off (measured: heat 98.75 with the belt at 0). CoopDryPull gives the line and the click.
    if (m_iCoopAmmo == 0 && m_iFiring != TURRETFIRESTATE_NONE) {
        CoopDryPull();
        m_iFiring = TURRETFIRESTATE_NONE;
    }

    if (m_bOverheated && level.time < m_fOverheatLockUntil) {
        m_iFiring = TURRETFIRESTATE_NONE;
        m_fHeat -= m_fCoopCoolRate * level.frametime;
        if (m_fHeat < 0.0f) {
            m_fHeat = 0.0f;
        }
    } else if (m_bOverheated && m_iFiring != TURRETFIRESTATE_NONE) {
        // firing WHILE hot: cool at the normal rate but pour heat back in ~2.5x as fast, so a hot
        // gun re-pegs in well under a second of held trigger.
        m_iFiring = TURRETFIRESTATE_FIRING;
        m_fHeat -= m_fCoopCoolRate * level.frametime;
        m_fHeat += m_fCoopHotRate * level.frametime;

        if (ReadyToFire(FIRE_PRIMARY)) {
            // [HZM coop bug-1825] finite belt. -1 keeps the retail unlimited behaviour. (An empty
            // belt never gets here: bug-3639, above.)
            Fire(FIRE_PRIMARY);
            m_fCurrViewJitter = m_fViewJitter;
            if (m_iCoopAmmo > 0) {
                m_iCoopAmmo--;
            }
        }

        if (m_fHeat >= 100.0f) {
            m_fHeat = 100.0f;
            // already overheated - re-pegging just holds it there, no second steam hiss
        }
    } else if (m_bOverheated) {
        // hot but off the trigger: the meter drops until the gun is cold again
        m_iFiring = TURRETFIRESTATE_NONE;
        m_fHeat -= m_fCoopCoolRate * level.frametime;
        if (m_fHeat <= 0.0f) {
            m_fHeat       = 0.0f;
            m_bOverheated = false;
            // (no "MG ready" centerprint - the heat bar communicates the state)
        }
    } else if (m_iFiring != TURRETFIRESTATE_NONE) {
        m_iFiring = TURRETFIRESTATE_FIRING;
        m_fHeat += m_fCoopHeatRate * level.frametime; // MG42: ~2.0s of sustained fire to reach full (overheats readily)

        if (ReadyToFire(FIRE_PRIMARY)) {
            // [HZM coop bug-1825] finite belt. -1 keeps the retail unlimited behaviour. (An empty
            // belt never gets here: bug-3639, above.)
            Fire(FIRE_PRIMARY);
            m_fCurrViewJitter = m_fViewJitter;
            if (m_iCoopAmmo > 0) {
                m_iCoopAmmo--;
            }
        }

        if (m_fHeat >= 100.0f) {
            m_fHeat       = 100.0f;
            m_bOverheated = true;
            m_fOverheatLockUntil = level.time + m_fCoopLockTime;   // [user 2026-08-07] 2s dead-gun floor
            m_iFiring     = TURRETFIRESTATE_NONE;
            Sound("coop_mg_overheat");
            // HZM coop [sndhooks101] a disc gun's own overheat stop (European Assault WpnFire_PC_MG42_Overheat_END):
            // "<model>_overheat", beside the mod's steam hiss
            {
                str sHeat = G_CoopModelBase(this) + "_overheat";

                if (G_CoopSndHooks() && G_CoopAliasExists(sHeat.c_str())) {
                    Sound(sHeat, CHAN_AUTO);
                }
            }
            // (no "OVERHEATED" centerprint - the red heat bar communicates the state)
        }
    } else {
        // bleed off heat when not firing (slow, so bursts still accumulate toward overheat)
        m_fHeat -= m_fCoopBleedRate * level.frametime;
        if (m_fHeat < 0.0f) {
            m_fHeat = 0.0f;
        }
    }

    // mirror the heat (0..100) to the gunner's HUD so cgame can draw the red heat meter
    if (owner && owner->IsSubclassOfPlayer()) {
        // [user 2026-08-17] The HUD needs the BELT COUNT next to the heat bar, and there is no stat
        // slot left for it - STAT_LAST_STAT is index 32 and MAX_STATS is 32, so STAT_MGHEAT took the
        // last one. Raising MAX_STATS is a protocol constant (ships four binaries, TRAPS T4), so pack
        // both into the one short instead. Stats go over the wire as MSG_WriteShort = 16 bits, and a
        // signed short caps at 32767:
        //     value = beltField | (heat6 << 9)     beltField 0..511, heat6 0..63
        //     max    = 511 + (63 << 9) = 32767      - exactly fits, sign bit stays clear
        // Belt keeps FULL precision because it is read as a number; heat is quantised to 63 steps
        // because it only drives a 70px bar (~1.1px per step - invisible).
        // beltField 0 means "no belt / unlimited" so the HUD draws no number; 1..511 is ammo 0..510.
        {
            int heat6 = (int)(m_fHeat * 63.0f / 100.0f);
            int beltField;
            if (heat6 < 0) { heat6 = 0; } else if (heat6 > 63) { heat6 = 63; }
            if (m_iCoopAmmo < 0) {
                beltField = 0;
            } else {
                beltField = (m_iCoopAmmo > 510) ? 511 : m_iCoopAmmo + 1;
            }
            static_cast<Player *>(owner.Pointer())->client->ps.stats[STAT_MGHEAT] =
                beltField | (heat6 << 9);
        }
    }

    //
    // Setup the camera
    //

    player  = static_cast<Player *>(owner.Pointer());
    vAngles = m_vUserViewAng;

    if (!m_pUserCamera) {
        m_pUserCamera = new Camera;
    }

    P_ApplyFiringViewJitter(vAngles);

    // Mounted-turret camera (STOCK): camera at the gun, offset by the weapon's OWN TIKI viewOffset
    // (m_vViewOffset, e.g. mg42_gun_fake = "-42 0 10") - PER-GUN, so every turret uses its own correct eye
    // position. coop_turretTune 0 (default) = exactly this stock per-gun behavior (safe for ALL turrets).
    // coop_turretTune 1 = TEMPORARY live override (coop_turretView Fwd/Up/Side) to dial in ONE gun's framing
    // in real time; once it looks right we BAKE those numbers into that gun's .tik viewOffset and set
    // coop_turretTune back to 0 - so the final state is per-gun, never a permanent global override.
    m_pUserCamera->setOrigin(origin);
    m_pUserCamera->setAngles(vAngles);
    {
        static cvar_t *pTune = NULL, *pF = NULL, *pU = NULL, *pS = NULL;
        if (!pTune) {
            pTune = gi.Cvar_Get("coop_turretTune",     "0",   CVAR_ARCHIVE);
            pF    = gi.Cvar_Get("coop_turretViewFwd",  "-20", CVAR_ARCHIVE); // + toward muzzle / - behind
            pU    = gi.Cvar_Get("coop_turretViewUp",   "16",  CVAR_ARCHIVE); // raise to the gun's sight line
            pS    = gi.Cvar_Get("coop_turretViewSide", "0",   CVAR_ARCHIVE);
        }
        if (pTune->integer) {
            m_pUserCamera->SetPositionOffset(Vector(pF->value, pS->value, pU->value));
        } else {
            m_pUserCamera->SetPositionOffset(m_vViewOffset);
        }
    }

    owner->client->ps.camera_flags |= CF_CAMERA_ANGLES_TURRETMODE;

    if (!player->IsZoomed()) {
        player->ToggleZoom(80);
    }

    //
    // Position the player appropriately
    // so it looks like they're holding the turret
    //

    Vector(0, angles[1], 0).AngleVectorsLeft(&vForward);

    vPos = origin - vForward * m_fUserDistance;
    // HZM coop [2026-10-12, low gun] crouched behind a low gun he is held on the AI gunner's crouched seat
    // (Actor::ThinkHoldGun_TurretGun: 62.4 - 3.0 w back, 10.3 - 1.6 w to the left, for 64 u of user
    // distance), which is where the crouched clips put the hands on the gun. Standing: as it was.
    if (player->m_bCoopTurretLow) {
        Vector vLeft;

        Vector(0, angles[1], 0).AngleVectorsLeft(NULL, &vLeft);
        vPos = origin - vForward * (m_fUserDistance - 1.6f - 3.0f * m_fCoopUserCrouch)
             + vLeft * (10.3f - 1.6f * m_fCoopUserCrouch);
    }
    vPos[2] -= 16.0f;

    vEnd = vPos;
    vEnd[2] -= 64.0f;

    vMins    = owner->mins;
    vMaxs    = owner->maxs;
    vMaxs[2] = owner->mins[2] + 4.0f;

    trace = G_Trace(vPos, vMins, vMaxs, vEnd, owner, MASK_PLAYERSOLID, qtrue, "TurretGun::P_ThinkActive 1");

    vPos = trace.endpos;

    //
    // Test position, to avoid positioning the player inside a solid object
    //
    trace = G_Trace(vPos, owner->mins, owner->maxs, vPos, owner, MASK_PLAYERSOLID, qtrue, "TurretGun::P_ThinkActive 2");

    if (!trace.allsolid && !trace.startsolid) {
        owner->setOrigin(vPos);
    }
}

void TurretGun::AI_DoTargetNone()
{
    vec3_t desiredAngles;
    vec3_t delta;

    if (!aim_target) {
        return;
    }

    VectorSubtract(aim_target->centroid, origin, delta);
    VectorAdd(delta, m_Aim_offset, delta);
    vectoangles(delta, desiredAngles);
    AI_SetTargetAngles(desiredAngles, 0);
}

void TurretGun::AI_MoveToDefaultPosition()
{
    vec3_t desiredAngles;
    // get the first client number
    Entity *pEnt = G_GetEntity(0);
    if (pEnt) {
        vec3_t delta;

        VectorSubtract(pEnt->centroid, origin, delta);
        vectoangles(delta, desiredAngles);
    } else {
        desiredAngles[0] = 0;
    }

    desiredAngles[1] = m_fStartYaw;
    desiredAngles[2] = 0;
    AI_SetDesiredTargetAngles(desiredAngles, 0);
}

void TurretGun::AI_DoTargetAutoDefault()
{
    m_iFiring = TURRETFIRESTATE_NONE;
    if (owner->m_Enemy) {
        Actor *actor = static_cast<Actor *>(owner.Pointer());
        if (actor->CanSeeEnemy(200)) {
            AI_StartTrack();
        } else {
            AI_MoveToDefaultPosition();
        }
    }
}

void TurretGun::AI_StartDefault()
{
    m_iFiring  = TURRETFIRESTATE_NONE;
    m_iAIState = TURRETAISTATE_DEFAULT;
}

void TurretGun::AI_StartSuppress()
{
    m_iAIStartSuppressTime = level.inttime;
    m_iAIState             = TURRETAISTATE_SUPPRESS;
    VectorCopy(m_vAIDesiredTargetPosition, m_vAITargetPosition);
    VectorClear(m_vAICurrentTargetPosition);
    VectorClear(m_vAITargetSpeed);
    m_iAINextSuppressTime = 0;
}

void TurretGun::AI_StartSuppressWait()
{
    m_iAIStartSuppressTime = level.inttime;
    m_iAIState             = TURRETAISTATE_SUPPRESS_WAIT;
}

void TurretGun::AI_StartTrack()
{
    if (m_iAIState == TURRETAISTATE_DEFAULT) {
        m_iAILastTrackTime = level.inttime;
    }
    m_iAIState = TURRETAISTATE_TRACK;
}

// HZM coop bug-1851 - defined further down, next to its sibling AI turret cvars
float HZM_AiTurretAimOffset();

void TurretGun::AI_DoTargetAutoTrack()
{
    Actor *actor;
    Vector end;
    Vector delta;
    vec3_t desiredAngles;
    float  turnSpeed;

    if (!owner->m_Enemy) {
        AI_StartDefault();
        return;
    }

    if (owner->m_Enemy != m_pAIEnemy) {
        if (m_pAIEnemy) {
            m_iAILastTrackTime = level.inttime;
        }
        m_pAIEnemy = owner->m_Enemy;
    }

    actor = static_cast<Actor *>(owner.Pointer());
    if (!actor->CanSeeEnemy(0)) {
        AI_StartSuppress();
        return;
    }

    if (m_iFiring == TURRETFIRESTATE_NONE) {
        m_iFiring = TURRETFIRESTATE_BEGIN_FIRE;
    }

    end = owner->m_Enemy->centroid;
    if (!G_SightTrace(
            m_vMuzzlePosition,
            vec_zero,
            vec_zero,
            end,
            this,
            owner->m_Enemy,
            MASK_AITURRET,
            qfalse,
            "TurretGun::AI_DoTargetAutoTrack"
        )) {
        end = owner->m_Enemy->EyePosition();
    }

    // HZM coop bug-1851: aim WANDER. Re-rolled every 0.7-1.6s so a burst walks across the target
    // instead of being nailed to its centre, and the gunner corrects between bursts like a person.
    // Only for an actor-held gun - a player aims for himself.
    if (owner && owner->IsSubclassOfActor()) {
        float fOff = HZM_AiTurretAimOffset();
        if (fOff > 0.0f) {
            if (level.inttime >= m_iAiAimOffTime) {
                float fRange = (end - origin).length() / 1000.0f;
                if (fRange < 0.35f) {
                    fRange = 0.35f;
                }
                m_iAiAimOffTime = level.inttime + 700 + (rand() % 900);
                m_vAiAimOff[0]  = (random() * 2.0f - 1.0f) * fOff * fRange;
                m_vAiAimOff[1]  = (random() * 2.0f - 1.0f) * fOff * fRange;
                // less vertical than lateral - a nest walks its fire sideways, it does not spray at the sky
                m_vAiAimOff[2]  = (random() * 2.0f - 1.0f) * fOff * fRange * 0.4f;
            }
            end += m_vAiAimOff;
        }
    }

    VectorCopy(end, m_vAIDesiredTargetPosition);
    delta = m_vAIDesiredTargetPosition - origin;
    vectoangles(delta, desiredAngles);

    turnSpeed = m_fAIConvergeTime - (level.inttime - m_iAILastTrackTime) / 1000;
    if (turnSpeed < 0) {
        turnSpeed = 0;
    }

    AI_SetDesiredTargetAngles(desiredAngles, turnSpeed);
}

void TurretGun::AI_DoSuppressionAiming()
{
    float  suppressRatio;
    float  suppressTimeRatio;
    float  height;
    float  length;
    vec2_t dir;
    vec3_t deltaPos;
    vec2_t speedxy;
    vec3_t desiredAngles;

    suppressRatio = m_fAISuppressHeight / m_fAISuppressWidth;

    if (level.inttime >= m_iAINextSuppressTime) {
        suppressTimeRatio = this->m_fAISuppressWidth / 250.0;
        dir[0]            = m_vAIDesiredTargetPosition[1] - origin[1];
        dir[1]            = m_vAIDesiredTargetPosition[0] - origin[0];
        VectorNormalize2D(dir);

        m_iAINextSuppressTime = level.inttime + (((random() + 1) / 2 * suppressTimeRatio) * 1000);

        VectorSubtract(m_vAITargetPosition, m_vAIDesiredTargetPosition, deltaPos);

        //
        // calculate the speed at which the AI should turn
        //
        speedxy[0] = DotProduct2D(deltaPos, dir);
        speedxy[1] = deltaPos[2];
        VectorNormalize2D(speedxy);

        speedxy[0] += crandom() / 2.0;
        speedxy[1] += crandom() / 2.0;
        VectorNormalize2D(speedxy);

        speedxy[0] = 250 / (suppressTimeRatio * 0.5) * speedxy[0];
        speedxy[1] = 250 / (suppressTimeRatio * 0.5) * speedxy[1];
        speedxy[1] *= suppressRatio;
        m_vAITargetSpeed[0] = speedxy[0] * dir[0];
        m_vAITargetSpeed[1] = speedxy[0] * dir[1];
        m_vAITargetSpeed[1] = speedxy[1];
    }

    VectorMA(m_vAICurrentTargetPosition, level.frametime, m_vAITargetSpeed, m_vAICurrentTargetPosition);

    height = suppressRatio * 250;
    if (m_vAICurrentTargetPosition[2] > height) {
        m_vAICurrentTargetPosition[2] = height;
    } else if (m_vAICurrentTargetPosition[2] < -height) {
        m_vAICurrentTargetPosition[2] = -height;
    }

    length = VectorLength2D(m_vAICurrentTargetPosition);
    if (length > 250) {
        VectorScale2D(m_vAICurrentTargetPosition, 250 / length, m_vAICurrentTargetPosition);
    }

    VectorSubtract(m_vAIDesiredTargetPosition, m_vAITargetPosition, deltaPos);
    VectorMA(deltaPos, level.frametime, m_vAICurrentTargetPosition, deltaPos);

    if (deltaPos[2] > m_fAISuppressHeight) {
        deltaPos[2]           = m_fAISuppressHeight;
        m_iAINextSuppressTime = 0;
    } else if (deltaPos[2] < -m_fAISuppressHeight) {
        deltaPos[2]           = -m_fAISuppressHeight;
        m_iAINextSuppressTime = 0;
    }

    length = VectorLength2D(deltaPos);
    if (length > m_fAISuppressWidth) {
        VectorScale(deltaPos, m_fAISuppressWidth / length, deltaPos);
        m_iAINextSuppressTime = 0;
    }

    // calculate the target angles
    VectorAdd(m_vAITargetPosition, deltaPos, m_vAIDesiredTargetPosition);
    VectorSubtract(m_vAIDesiredTargetPosition, origin, deltaPos);

    // set the desired angles
    vectoangles(deltaPos, desiredAngles);
    AI_SetDesiredTargetAngles(desiredAngles, 0);
}

void TurretGun::AI_DoTargetAutoSuppress()
{
    Actor *actor;

    if (!owner->m_Enemy) {
        AI_StartDefault();
        return;
    }

    actor = static_cast<Actor *>(owner.Pointer());
    if (actor->CanSeeEnemy(200)) {
        AI_StartTrack();
        return;
    }

    if (level.inttime >= m_iAISuppressTime + m_iAIStartSuppressTime) {
        AI_StartSuppressWait();
        return;
    }

    if (m_iFiring == TURRETFIRESTATE_NONE) {
        m_iFiring = TURRETFIRESTATE_BEGIN_FIRE;
    }
    AI_DoSuppressionAiming();
}

void TurretGun::AI_DoTargetAutoSuppressWait()
{
    m_iFiring = TURRETFIRESTATE_NONE;
    Actor *actor;

    if (!owner->m_Enemy) {
        AI_StartDefault();
        return;
    }

    actor = static_cast<Actor *>(owner.Pointer());
    if (actor->CanSeeEnemy(200)) {
        AI_StartTrack();
        return;
    }

    if (level.inttime >= m_iAISuppressWaitTime + m_iAIStartSuppressTime) {
        AI_StartDefault();
        return;
    }

    AI_DoSuppressionAiming();
}

void TurretGun::AI_DoTargetAuto()
{
    if (!owner) {
        return;
    }

    GetMuzzlePosition(m_vMuzzlePosition, NULL, NULL, NULL, NULL);

    switch (m_iAIState) {
    case TURRETAISTATE_DEFAULT:
        AI_DoTargetAutoDefault();
        break;
    case TURRETAISTATE_TRACK:
        AI_DoTargetAutoTrack();
        break;
    case TURRETAISTATE_SUPPRESS:
        AI_DoTargetAutoSuppress();
        break;
    case TURRETAISTATE_SUPPRESS_WAIT:
        AI_DoTargetAutoSuppressWait();
        break;
    default:
        break;
    }

    AI_SetTargetAngles(m_vDesiredTargetAngles, m_fAIDesiredTargetSpeed);
}

void TurretGun::AI_DoAiming()
{
    switch (m_iTargetType) {
    case 0:
        AI_DoTargetNone();
        break;
    case 1:
        AI_DoTargetAuto();
        break;
    default:
        break;
    }
}

// HZM coop: AI gunners hit far softer than the TIK bulletdamage - coop_mg42AiDamage is the
// PERCENT of TIK damage an AI-manned turret deals (default 40, live-tunable, clamped 0..200).
float HZM_AiTurretDamageScale()
{
    cvar_t *cv = gi.Cvar_Get("coop_mg42AiDamage", "40", 0);
    float   f  = cv->value / 100.0f;
    if (f < 0.0f) {
        f = 0.0f;
    }
    if (f > 2.0f) {
        f = 2.0f;
    }
    return f;
}

// HZM coop [user 07-29/30]: AI turret ACCURACY. g_turret_spread is declared (gamecvars.cpp:246),
// registered with a default of 16 (:637) and then READ BY NOTHING - grep the whole tree. So AI
// turrets have always fired with whatever spread the TIK carries. mg42_gun.tik ships with
// `bulletspread 40 40`, not 0 as first assumed - so a FLOOR (the original design here) is a no-op
// unless the floor value exceeds the TIK's own spread, which the initial default of 45 barely did.
// That is why coop_mg42AiDamage alone (already at 40%) never fixed the feel - 40% of a near-certain
// hit is still a near-certain hit - and why the first spread fix (a floor of 45 against a TIK
// spread of 40) was practically invisible too.
//
// coop_mg42AiSpread is now an ADDITIVE bonus on top of whatever the TIK already carries, applied
// only to AI-fired shots - so it always widens the cone regardless of the TIK's baseline. Default
// 60 on top of the TIK's 40 roughly triples MG42 cone area (spread scales the cone edge, not area,
// so 100 vs 40 is a much bigger practical change than the numbers alone suggest). Player-manned
// turrets are untouched - the restore below runs on every path.
float HZM_AiTurretSpreadBonus()
{
    cvar_t *cv = gi.Cvar_Get("coop_mg42AiSpread", "180", 0);
    float   f  = cv->value;
    if (f < 0.0f) {
        f = 0.0f;
    }
    if (f > 400.0f) {
        f = 400.0f;
    }
    return f;
}

// HZM coop [user 2026-08-16] bug-1851: AI turret AIM ERROR, in world units per 1000u of range.
// SPREAD AND ACCURACY ARE NOT THE SAME THING, which is why widening the cone barely helped: spread
// scatters bullets around wherever the gun points, but AI_DoTargetAutoTrack points it at the
// enemy's centroid EXACTLY, every frame, so a wider cone is still centred on the player's chest.
// Real MG42 nests miss because they are aimed slightly wrong - global/mg42_active.scr models that
// for scripted nests with randomint aim offsets and nothing did it for AI-manned turrets.
// Scaled by range so the ANGULAR error is constant: 120 means +-120u at 1000u out.
float HZM_AiTurretAimOffset()
{
    static cvar_t *cv = NULL;
    if (!cv) {
        cv = gi.Cvar_Get("coop_mg42AiAimOff", "100", 0);   // 100 = the value the user tuned to in play
    }
    if (!cv) {
        return 0.0f;
    }
    if (cv->value < 0.0f) {
        return 0.0f;
    }
    if (cv->value > 600.0f) {
        return 600.0f;
    }
    return cv->value;
}

// HZM coop [user 2026-08-16] bug-1843: master switch for sporadic AI burst fire.
// 1 = on, 0 = the old behaviour (continuous fire, broken only by the overheat cycle).
static bool HZM_AiTurretBurstEnabled()
{
    static cvar_t *cv = NULL;
    if (!cv) {
        cv = gi.Cvar_Get("coop_mg42AiBurst", "1", 0);
    }
    return !cv || cv->integer != 0;
}

// HZM coop [user 08-02]: master switch for the AI turret heat cycle. 1 = on (shipping
// behaviour), 0 = AI turrets never overheat. Exists mainly so the heat cycle can be
// bisected away in one console command when diagnosing MG42 gunner behaviour.
static bool HZM_AiTurretOverheatEnabled()
{
    cvar_t *cv = gi.Cvar_Get("coop_mg42AiOverheat", "1", 0);
    return cv->integer != 0;
}

void TurretGun::AI_DoFiring()
{
    float  minBurstTime, maxBurstTime;
    float  minBurstDelay, maxBurstDelay;
    float  fSavedDamage;
    Vector vSavedSpread;
    float  fRofScale;

    // HZM coop [2026-10-12, left gun] coopaibelt: his rounds come off the belt (CoopShoot), and on
    // an empty belt the gun does not fire whatever the tracker or a script startfiring asks. The
    // heat below then only cools. The script reads .coopammo to decide what he does next.
    if (m_bCoopAiBelt && m_iCoopAmmo == 0) {
        m_iFiring               = TURRETFIRESTATE_NONE;
        m_bFiringBeforeOverheat = false;
    }

    // HZM coop: AI-manned turrets run the SAME heat cycle as player-manned ones (P_ThinkActive
    // above): ~2s of sustained fire cooks the barrel, then a lockout while it cools (25/s),
    // slow bleed (8/s) between bursts. The 3D steam sound doubles as the player's cue that the
    // enemy gun is down - that is the window to advance.
    // HZM coop [user 08-02]: coop_mg42AiOverheat 0 disables the AI heat cycle entirely.
    // Added because there was previously NO way to switch this off, which made the whole
    // "gunners overheat then wander off" report untestable by bisection - with this, one
    // console command separates the heat cycle from the (unrelated) abandon-the-gun bug
    // fixed in actor_machinegunner.cpp.
    if (!HZM_AiTurretOverheatEnabled() || m_bCoopFlMgScripted) { // HZM coop [flmg99] scripted: no AI heat
        m_bOverheated = false;
        m_fHeat       = 0.0f;
    } else
    if (m_bOverheated) {
        m_iFiring = TURRETFIRESTATE_NONE;
        m_fHeat -= m_fCoopCoolRate * level.frametime;
        // [user 2026-08-07] Resume at a RANDOM low heat rather than exactly 0. Gunners used to peg
        // to 100, wait out the identical cooldown and peg again - a metronome. Now each one comes
        // back on at his own point, so a nest of them drifts out of phase instead of firing in step.
        if (m_fHeat <= m_fAiResumeAt) {
            m_fHeat       = m_fAiResumeAt;
            m_bOverheated = false;
            m_fAiHeatCeiling = 0.0f;   // re-roll his ceiling for the next burst
            // HZM coop [user 08-02]: RESUME FIRING after the lockout. The scripted MG42 nests
            // (global/mg42_active.scr, used on m3l1a/b, m3l3, m4l1/2/3, m6l1a/b/c, m6l2a,
            // t2l1, t2l2) issue "startfiring" exactly once and then latch self.isfiring = 1.
            // We clear m_iFiring behind the script's back on overheat, and nothing ever
            // re-issues startfiring - so the gun went silent and only recovered ~6.5s later
            // via mg42_active.scr's FAKE RELOAD path, playing a reload the designer never
            // intended. Restoring the fire state here closes that desync at the source.
            if (m_bFiringBeforeOverheat) {
                m_bFiringBeforeOverheat = false;
                // [2026-09-05, bug-2473] ...and only for a LIVE owner. A machinegunner's death is a
                // SuspendState, not an EndState, so the corpse keeps the gun until it is removed
                // (up to 5s on the coop flank crews), and a resume here re-armed it from under the
                // body - a stopfiring from script cannot hold against this write.
                if (owner && owner->IsSubclassOfActor() && !owner->IsDead()) {
                    m_iFiring = TURRETFIRESTATE_BEGIN_FIRE;
                }
            }
        }
        return;
    }
    if (m_iFiring == TURRETFIRESTATE_FIRING) {
        // [user 2026-08-07] Each gunner cooks off at his OWN ceiling (55..95) rather than always
        // running the barrel to a flat 100, and picks a fresh resume point (0..35) for the far side.
        // Combined, the fire/pause rhythm stops being identical every cycle and between gunners.
        if (m_fAiHeatCeiling <= 0.0f) {
            m_fAiHeatCeiling = 55.0f + 40.0f * random();
            m_fAiResumeAt    = 35.0f * random();
        }
        m_fHeat += m_fCoopHeatRate * level.frametime;
        if (m_fHeat >= m_fAiHeatCeiling) {
            m_fHeat       = 100.0f;
            m_bOverheated = true;
            m_fOverheatLockUntil = level.time + m_fCoopLockTime;   // [user 2026-08-07] 2s dead-gun floor
            m_iFiring     = TURRETFIRESTATE_NONE;
            m_bFiringBeforeOverheat = true;   // HZM coop - remember to resume, see above
            Sound("coop_mg_overheat");
            return;
        }
    } else if (m_fHeat > 0.0f) {
        m_fHeat -= m_fCoopBleedRate * level.frametime;
        if (m_fHeat < 0.0f) {
            m_fHeat = 0.0f;
        }
    }

    if (g_target_game == target_game_e::TG_MOH) {
        //
        // Removed in 2.0
        //  The fire delay is always constant on 1.11 and below
        //
        if (m_iFiring == TURRETFIRESTATE_BEGIN_FIRE) {
            m_iFiring = TURRETFIRESTATE_FIRING;
        }

        if (IsFiring() && ReadyToFire(FIRE_PRIMARY) && !m_bCoopFlMgScripted) { // HZM coop [flmg99]
            // HZM coop: scale the AI's bullet damage for this shot only (restore right after -
            // the same turret TIK is used player-manned, which keeps full damage)
            fSavedDamage               = bulletdamage[FIRE_PRIMARY];
            bulletdamage[FIRE_PRIMARY] = fSavedDamage * HZM_AiTurretDamageScale();
            vSavedSpread               = m_vAIBulletSpread[FIRE_PRIMARY];
            {
                // HZM coop [user 2026-08-19] bug-1940: this bonus used to add to bulletspread[] -
                // which an ACTOR-owned turret's fire path NEVER READS (weapon.cpp FT_BULLET computes
                // vSpread only for owner->client; the (max+base)/2 fallback is unmanned-only). The
                // one real AI dispersion input is m_vAIBulletSpread, consumed at the muzzle
                // (GetMuzzlePosition, crandom * spread / bulletrange). Every prior spread tune -
                // script bulletspread 120/300x4 AND this cvar - was a provable no-op for AI fire.
                float fBonus = HZM_AiTurretSpreadBonus();
                m_vAIBulletSpread[FIRE_PRIMARY][0] += fBonus;
                m_vAIBulletSpread[FIRE_PRIMARY][1] += fBonus;
            }
            Fire(FIRE_PRIMARY);
            m_vAIBulletSpread[FIRE_PRIMARY] = vSavedSpread;
            bulletdamage[FIRE_PRIMARY] = fSavedDamage;
        }

        return;
    }

    // HZM coop [user 2026-08-16] bug-1843: SPORADIC AI FIRE. Retail leaves the burst params at 0
    // for these nests, which collapses the state machine below to continuous fire - so the ONLY
    // thing that ever stopped an AI gun was the overheat cycle. That is a metronome: the ceiling
    // rolls 55..95 and heat climbs 50/s, i.e. EVERY burst is 1.1-1.9s and always runs to a cook-off,
    // then a 2.6-4.0s cooldown, forever, with every gun in a nest doing the same thing.
    // User: "all enemies on mg42's should be kinda sporadic with their shooting so they arent
    // shooting until overheat... pause... over and over, it should vary greatly how they shoot it."
    // So give an AI gunner a real cadence, RE-ROLLED at the start of every burst: the length is
    // squared-biased, which makes most bursts short taps and only the occasional one run long
    // enough to actually cook the barrel. Maps that set their own burst values are left alone.
    if (owner && owner->IsSubclassOfActor() && HZM_AiTurretBurstEnabled()) {
        qboolean bRoll = qfalse;

        // [user 2026-08-16] "they still seem to just hold down fire until they cant any longer due
        // to overheating" - the first version only rolled while in BEGIN_FIRE, which can never be
        // reached: the FIRING case below only returns to BEGIN_FIRE `if (m_fMaxBurstTime > 0)`, and
        // m_fMaxBurstTime is exactly what the roll was supposed to set. So the machine latched in
        // FIRING forever and the overheat stayed the only thing that ever stopped the gun. Roll
        // ONCE on the first AI shot to break the deadlock, then re-roll per burst as intended.
        if (!m_bAiBurstAuto && m_fMaxBurstTime <= 0.0f) {
            m_bAiBurstAuto = true;
            bRoll          = qtrue;
        }
        if (m_bAiBurstAuto && m_iFiring == TURRETFIRESTATE_BEGIN_FIRE && m_fFireToggleTime < level.time) {
            bRoll = qtrue;
        }

        if (bRoll) {
            float fLong      = random();
            m_fMinBurstTime  = 0.18f;
            m_fMaxBurstTime  = 0.30f + 2.30f * fLong * fLong;
            m_fMinBurstDelay = 0.25f;
            m_fMaxBurstDelay = 0.70f + 2.80f * random();
        }
    }

    minBurstTime  = m_fMinBurstTime;
    maxBurstTime  = m_fMaxBurstTime;
    minBurstDelay = m_fMinBurstDelay;
    maxBurstDelay = m_fMaxBurstDelay;

    if (!maxBurstTime) {
        // Added in OPM
        //  default values if not set
        maxBurstTime = minBurstTime = 0.001f;
        maxBurstDelay = minBurstDelay = fire_delay[FIRE_PRIMARY] / 10.f;
    }

    switch (m_iFiring) {
    case TURRETFIRESTATE_BEGIN_FIRE:
        if (m_fMaxBurstTime > 0) {
            if (m_fFireToggleTime < level.time) {
                m_iFiring         = TURRETFIRESTATE_FIRING;
                m_fFireToggleTime = level.time + m_fMinBurstTime + (m_fMaxBurstTime - m_fMinBurstTime) * random();
            }
        } else {
            m_iFiring = TURRETFIRESTATE_FIRING;
        }
        break;
    case TURRETFIRESTATE_FIRING:
        // HZM coop [2026-10-12, left gun] This case calls Fire() EVERY SERVER FRAME of a burst, and
        // Fire() has no fire-delay test - so an AI gunner's cyclic rate is sv_fps, 40 rounds a
        // second on a live server whatever the tik's firedelay says (measured: 250 -> 172 in 2 s on
        // the .30 cal, firedelay 0.09). The maps' MG42 nests were tuned at that rate and keep it. A
        // gun whose AI rounds are counted (coopaibelt) fires them at its own firedelay, like the
        // player on it does: a counted belt at four times the gun's rate is gone in six seconds.
        if (m_bCoopFlMgScripted) {
            goto coop_rof_skip; // HZM coop [flmg99] the rounds come from coop_flmgshot; the burst timing below still runs
        }
        if (m_bCoopAiBelt && !ReadyToFire(FIRE_PRIMARY, qfalse)) {
            if (m_fMaxBurstTime > 0 && m_fFireToggleTime < level.time) {
                m_iFiring         = TURRETFIRESTATE_BEGIN_FIRE;
                m_fFireToggleTime = level.time + m_fMinBurstDelay + (m_fMaxBurstDelay - m_fMinBurstDelay) * random();
            }
            break;
        }
        // HZM coop [real rof, user 2026-11-10] "MG42 gunners firing short bursts at the real rate". This case fires every
        // server frame - 40 rounds a second, 2,400 rpm, twice an MG 42 and nearly five times an M1919. With a row in
        // coop_mod/weapon_rof.txt (generated: mg42_gun 1200, 30cal 500 ...) an AI gunner's burst runs at the gun's real
        // rate instead: trigger time accrues every frame and a round leaves each time a full real interval is owed.
        // The nests were tuned at 40 a second, so each real round carries the rounds it replaces (frame rate / real rate,
        // capped x2.5): an MG 42 nest keeps today's lethality in half the rounds; a .30 cal, slower for real, gets
        // somewhat less dangerous. The burst / pause rhythm above is unchanged. coop_realRof 0 = every frame, as before.
        fRofScale = 1.0f;
        if (!m_bCoopAiBelt && owner && owner->IsSubclassOfActor() && level.frametime > 0.0f) {
            const coopRof_s *rof = CoopRof();
            if (rof && rof->delay > level.frametime) {
                m_fCoopAiRofDebt += level.frametime;
                if (m_fCoopAiRofDebt + 0.0005f < rof->delay) {
                    goto coop_rof_skip;    // no round this frame; the burst timing below still runs
                }
                m_fCoopAiRofDebt -= rof->delay;
                if (m_fCoopAiRofDebt > rof->delay) {
                    m_fCoopAiRofDebt = rof->delay;
                }
                fRofScale = rof->delay / level.frametime;
                if (fRofScale > 2.5f) {
                    fRofScale = 2.5f;
                }
            }
        }
        // HZM coop: AI damage scale for this shot only (see TG_MOH path above)
        fSavedDamage               = bulletdamage[FIRE_PRIMARY];
        bulletdamage[FIRE_PRIMARY] = fSavedDamage * HZM_AiTurretDamageScale() * fRofScale;
        vSavedSpread               = m_vAIBulletSpread[FIRE_PRIMARY];
        {
            // HZM coop [user 2026-08-19] bug-1940: this bonus used to add to bulletspread[] -
            // which an ACTOR-owned turret's fire path NEVER READS (weapon.cpp FT_BULLET computes
            // vSpread only for owner->client; the (max+base)/2 fallback is unmanned-only). The
            // one real AI dispersion input is m_vAIBulletSpread, consumed at the muzzle
            // (GetMuzzlePosition, crandom * spread / bulletrange). Every prior spread tune -
            // script bulletspread 120/300x4 AND this cvar - was a provable no-op for AI fire.
            float fBonus = HZM_AiTurretSpreadBonus();
            m_vAIBulletSpread[FIRE_PRIMARY][0] += fBonus;
            m_vAIBulletSpread[FIRE_PRIMARY][1] += fBonus;
        }
        Fire(FIRE_PRIMARY);
        m_vAIBulletSpread[FIRE_PRIMARY] = vSavedSpread;
        bulletdamage[FIRE_PRIMARY] = fSavedDamage;
    coop_rof_skip:

        if (m_fMaxBurstTime > 0) {
            if (m_fFireToggleTime < level.time) {
                m_iFiring         = TURRETFIRESTATE_BEGIN_FIRE;
                m_fCoopAiRofDebt  = 1.0f; // [real rof] the next burst's first round leaves at once
                m_fFireToggleTime = level.time + m_fMinBurstDelay + (m_fMaxBurstDelay - m_fMinBurstDelay) * random();
            }
        }
        break;
    default:
        break;
    }
}

void TurretGun::AI_ThinkActive()
{
    if (!g_ai->integer) {
        return;
    }

    AI_DoAiming();
    AI_DoFiring();
}

void TurretGun::Think(void)
{
    if (m_bCoopHand && m_bCoopHandAimSet) {
        setAngles(m_vCoopHandAim); // HZM coop [eng102-mg] the AI aims from its own last aim, not from the hand's
    }

    if (!owner && (m_bHadOwner || !aim_target)) {
        // HZM coop: keep cooling the barrel while UNMANNED (and clear any overheat lockout) so the heat
        // does not freeze when a player dismounts - it cools on its own (~7s from full) whether or not
        // anyone picks it back up. m_fHeat persists across dismount; the HUD stat is what gets zeroed.
        if (m_fHeat > 0.0f) {
            m_fHeat -= 15.0f * level.frametime;
            if (m_fHeat <= 0.0f) {
                m_fHeat       = 0.0f;
                m_bOverheated = false;
            }
        }
        ThinkIdle();
    } else if (owner && owner->IsSubclassOfPlayer()) {
        P_ThinkActive();
    } else {
        AI_ThinkActive();
    }

    // HZM coop [eng102-mg] a hand-held gun: the AI's own aim (turned from where the AI left it, not from the hand)
    // is kept for the holder's body yaw, then the hand places the gun
    if (m_bCoopHand) {
        m_vCoopHandAim    = angles;
        m_bCoopHandAimSet = true;
        if (m_bCoopHandRest) {
            // [bug-13817] the disc gunner leaves the gun for a man more than 30 deg off it; until he does (he looks every
            // 0.5 s) the gun must not swing after that man - it turned up to 90 deg, through its own sandbags
            float fOff = AngleSubtract(m_vCoopHandAim[1], m_vCoopHandRestAngles[1]);

            if (fOff > 30.0f || fOff < -30.0f) {
                m_vCoopHandAim[1] = m_vCoopHandRestAngles[1] + (fOff > 0 ? 30.0f : -30.0f);
            }
        }
        CoopHandThink();
    } else if (m_fCoopHandSettle >= 0) {
        CoopHandSettle();
    }
}

void TurretGun::P_UserAim(usercmd_t *ucmd)
{
    Vector vNewCmdAng;

    vNewCmdAng = Vector(SHORT2ANGLE(ucmd->angles[0]), SHORT2ANGLE(ucmd->angles[1]), SHORT2ANGLE(ucmd->angles[2]));

    if (m_vUserLastCmdAng[0] || m_vUserLastCmdAng[1] || m_vUserLastCmdAng[2]) {
        m_vUserViewAng[0] += AngleSubtract(vNewCmdAng[0], m_vUserLastCmdAng[0]);
        m_vUserViewAng[1] += AngleSubtract(vNewCmdAng[1], m_vUserLastCmdAng[1]);
        m_vUserViewAng[2] += AngleSubtract(vNewCmdAng[2], m_vUserLastCmdAng[2]);
    }

    m_vUserLastCmdAng = vNewCmdAng;

    if (ucmd->buttons & BUTTON_ATTACKLEFT) {
        if (m_iFiring == TURRETFIRESTATE_NONE) {
            m_iFiring = TURRETFIRESTATE_BEGIN_FIRE;
        }
    } else {
        m_iFiring       = TURRETFIRESTATE_NONE;
        m_bCoopDryLatch = false;   // HZM coop [left gun] trigger released: the next pull clicks again
    }

    flags |= FL_THINK;
}

qboolean TurretGun::UserAim(usercmd_t *ucmd)
{
    P_UserAim(ucmd);
    return qtrue;
}

void TurretGun::P_SetViewangles(Event *ev)
{
    m_vUserViewAng = ev->GetVector(1);
}

void TurretGun::P_SetViewAnglesForTurret(Event *ev)
{
    m_vUserViewAng = ev->GetVector(1);
}

void TurretGun::P_GetViewangles(Event *ev)
{
    ev->AddVector(m_vUserViewAng);
}

void TurretGun::AI_TurretBeginUsed(Sentient *pEnt)
{
    owner = pEnt;

    edict->r.ownerNum = pEnt->entnum;
    m_bHadOwner       = true;

    if (sPickupSound.length()) { // HZM coop [sofix 2026-12-23] a gun without one (the disc guns) is no missing sound
        Sound(sPickupSound);
    }

    current_attachToTag = "";
    ForceIdle();
}

void TurretGun::P_TurretBeginUsed(Player *pEnt)
{
    Player *player;

    if (!pTurretCameras) {
        pTurretCameras = gi.Cvar_Get("g_turretcameras", "1", 0);
    }

    owner = pEnt;

    edict->r.ownerNum = pEnt->entnum;
    m_bHadOwner       = true;
    m_bCoopDryLatch   = false;   // HZM coop [left gun]

    if (sPickupSound.length()) { // HZM coop [sofix 2026-12-23] a gun without one (the disc guns) is no missing sound
        Sound(sPickupSound);
    }
    // HZM coop [sndhooks101] the player's own mount sound (European Assault WpnMount_PC_MG42): "<model>_mount", the
    // player only - the original has no mount sound for an AI gunner
    {
        str sMount = G_CoopModelBase(this) + "_mount";

        if (G_CoopSndHooks() && G_CoopAliasExists(sMount.c_str())) {
            Sound(sMount, CHAN_AUTO);
        }
    }

    if (m_vUserViewAng[0] > 180.0f) {
        m_vUserViewAng[0] -= 360.0f;
    }

    m_vUserLastCmdAng = vec_zero;

    player = static_cast<Player *>(owner.Pointer());
    player->EnterTurret(this);

    if (!m_pUserCamera) {
        m_pUserCamera = new Camera;
    }

    m_pUserCamera->setOrigin(origin);
    m_pUserCamera->setAngles(angles);

    if (pTurretCameras->integer) {
        player->SetCamera(m_pUserCamera, 0.5f);
    }

    current_attachToTag = "";
    ForceIdle();
    P_CreateViewModel();
}

void TurretGun::TurretBeginUsed(Sentient *pEnt)
{
    AI_TurretBeginUsed(pEnt);
}

void TurretGun::AI_TurretEndUsed()
{
    owner             = NULL;
    edict->r.ownerNum = ENTITYNUM_NONE;

    m_fIdlePitchSpeed = 0;
    m_iIdleHitCount   = 0;
    m_iFiring         = TURRETFIRESTATE_NONE;
}

void TurretGun::RemoveUserCamera()
{
    if (!m_pUserCamera) {
        return;
    }

    if (owner && owner->IsSubclassOfPlayer()) {
        Player *player = static_cast<Player *>(owner.Pointer());

        player->SetCamera(NULL, 1.0f);
        player->ZoomOff();
        player->client->ps.camera_flags &= ~CF_CAMERA_ANGLES_TURRETMODE;
        player->client->ps.stats[STAT_MGHEAT] = 0; // HZM coop - clear the heat meter when leaving the turret
    }

    m_pUserCamera->PostEvent(EV_Remove, 0);
    m_pUserCamera = NULL;
}

void TurretGun::P_TurretEndUsed()
{
    Player *player = (Player *)owner.Pointer();
    float   yawCap;

    if (m_pUserCamera) {
        player->SetCamera(NULL, 1.0f);
        player->ZoomOff();
        player->client->ps.camera_flags &= ~CF_CAMERA_ANGLES_TURRETMODE;
    }

    player->ExitTurret();
    P_DeleteViewModel();

    owner             = NULL;
    edict->r.ownerNum = ENTITYNUM_NONE;

    m_fIdlePitchSpeed = 0;
    m_iIdleHitCount   = 0;
    m_iFiring         = TURRETFIRESTATE_NONE;

    yawCap = AngleSubtract(angles[1], m_fStartYaw);
    if (yawCap > m_fMaxIdleYaw) {
        yawCap = m_fMaxIdleYaw;
    } else if (yawCap < -m_fMaxIdleYaw) {
        yawCap = -m_fMaxIdleYaw;
    }

    angles[1] = m_fStartYaw + yawCap;
    setAngles(angles);
}

void TurretGun::TurretEndUsed(void)
{
    AI_TurretEndUsed();
}

void TurretGun::P_TurretUsed(Player *player)
{
    if (player == owner) {
        if ((!m_bPlayerUsable || !m_bUsable) && owner->health > 0.0f) {
            return;
        }
    }

    if (owner) {
        if (owner == player) {
            P_TurretEndUsed();
            m_iFiring = TURRETFIRESTATE_NONE;
        }
    } else {
        // HZM coop [user 08-02]: refuse to MOUNT while down-but-not-out. A DBNO player could
        // previously man paks, cannons, flaks and MG42s while crawling. This is the single mount
        // branch for TurretGun, and PortableTurret::P_TurretUsed falls through to it, so one check
        // covers every hand-placed turret type.
        if (player->IsCoopDbno()) {
            return;
        }

        m_vUserViewAng = player->GetViewAngles();

        if (fabs(AngleSubtract(m_vUserViewAng[1], angles[1])) <= m_fMaxUseAngle) {
            if (player->charge_start_time) {
                return;
            }

            P_TurretBeginUsed(player);

            flags &= ~FL_THINK;
            m_iFiring = TURRETFIRESTATE_NONE;
            m_UseThread.Execute(this);
        }
    }
}

void TurretGun::TurretUsed(Sentient *pEnt)
{
    P_TurretUsed(static_cast<Player *>(pEnt));
}

void TurretGun::TurretUsed(Event *ev)
{
    Entity *pEnt = ev->GetEntity(1);

    if (!pEnt || !pEnt->IsSubclassOfPlayer()) {
        ScriptError("Bad entity trying to use turret");
        return;
    }

    if (m_bUsable && m_bPlayerUsable) {
        // Make the sentient use the turret
        P_TurretUsed(static_cast<Player *>(pEnt));
    }
}

void TurretGun::P_SetPlayerUsable(Event *ev)
{
    if (ev->GetInteger(1)) {
        m_bPlayerUsable = true;
    } else {
        m_bPlayerUsable = false;
    }
}

void TurretGun::EventSetUsable(Event *ev)
{
    if (ev->GetInteger(1)) {
        m_bUsable   = true;
        m_bRestable = true;
    } else {
        m_bUsable   = false;
        m_bRestable = false;
    }
}

void TurretGun::P_SetViewOffset(Event *ev)
{
    m_vViewOffset = ev->GetVector(1);
}

void TurretGun::EventMaxIdlePitch(Event *ev)
{
    m_fMaxIdlePitch = ev->GetFloat(1);
}

void TurretGun::EventMaxIdleYaw(Event *ev)
{
    m_fMaxIdleYaw = ev->GetFloat(1);
}

void TurretGun::SetIdleCheckOffset(Event *ev)
{
    m_vIdleCheckOffset = ev->GetVector(1);
}

void TurretGun::AI_EventSetAimTarget(Event *ev)
{
    aim_target = ev->GetEntity(1);
}

void TurretGun::AI_EventSetAimOffset(Event *ev)
{
    m_Aim_offset = ev->GetVector(1);
}

void TurretGun::AI_EventClearAimTarget(Event *ev)
{
    aim_target = NULL;

    // Clear idle values
    m_fIdlePitchSpeed = 0;
    m_iIdleHitCount   = 0;
}

void TurretGun::AI_EventStartFiring(Event *ev)
{
    if (m_iFiring == TURRETFIRESTATE_NONE) {
        m_iFiring = TURRETFIRESTATE_BEGIN_FIRE;
    }
}

void TurretGun::AI_EventStopFiring(Event *ev)
{
    m_iFiring = TURRETFIRESTATE_NONE;
}

void TurretGun::AI_EventTurnSpeed(Event *ev)
{
    AI_TurnSpeed(ev->GetFloat(1));
}

void TurretGun::AI_EventPitchSpeed(Event *ev)
{
    AI_PitchSpeed(ev->GetFloat(1));
}

void TurretGun::EventPitchCaps(Event *ev)
{
    Vector caps = ev->GetVector(1);
    PitchCaps(caps[0], caps[1]);
}

void TurretGun::EventMaxYawOffset(Event *ev)
{
    MaxYawOffset(ev->GetFloat(1));
}

void TurretGun::EventYawCenter(Event *ev)
{
    YawCenter(ev->GetFloat(1));
}

void TurretGun::P_EventUserDistance(Event *ev)
{
    P_UserDistance(ev->GetFloat(1));
}

void TurretGun::P_EventViewJitter(Event *ev)
{
    m_fViewJitter = ev->GetFloat(1);
}

void TurretGun::P_EventDoJitter(Event *ev)
{
    if (ev->NumArgs() > 0) {
        m_fCurrViewJitter = ev->GetFloat(1);
    } else {
        m_fCurrViewJitter = m_fViewJitter;
    }
}

void TurretGun::AI_EventBurstFireSettings(Event *ev)
{
    if (ev->NumArgs() < 4) {
        return;
    }

    AI_BurstFireSettings(ev->GetFloat(1), ev->GetFloat(2), ev->GetFloat(3), ev->GetFloat(4));
}

bool TurretGun::IsFiring(void)
{
    return m_iFiring == TURRETFIRESTATE_FIRING;
}

void TurretGun::P_ApplyFiringViewJitter(Vector& vAng)
{
    if (m_fCurrViewJitter > 0) {
        // HZM coop [mg-recoil, user 2026-11-02] coop_turretJitter scales the manned gun's camera shake (the TIK viewjitter,
        // 0.75 deg on every MG42 / .30 cal emplacement, re-armed by every round, so a burst is a constant +-0.75 deg
        // shake in pitch, yaw and roll). It never moved the aim - the bullets follow m_vUserViewAng - so this is purely
        // how violent a sandbagged gun looks. One scale for TurretGun and VehicleTurretGun (both call this).
        static cvar_t *pJit = NULL;
        float          fJ;
        if (!pJit) { pJit = gi.Cvar_Get("coop_turretJitter", "0.35", 0); }
        fJ = m_fCurrViewJitter * Q_clamp_float(pJit->value, 0.0f, 2.0f);
        vAng[0] += G_CRandom() * fJ;
        vAng[1] += G_CRandom() * fJ;
        vAng[2] += G_CRandom() * fJ * 0.8;

        // decrease the jittering over time
        m_fCurrViewJitter -= level.frametime * 6;
        if (m_fCurrViewJitter < 0) {
            m_fCurrViewJitter = 0;
        }
    }
}

void TurretGun::AI_TurnSpeed(float speed)
{
    m_fTurnSpeed = speed;
}

void TurretGun::AI_PitchSpeed(float speed)
{
    m_fAIPitchSpeed = speed;
}

void TurretGun::PitchCaps(float upcap, float downcap)
{
    m_fPitchUpCap   = upcap;
    m_fPitchDownCap = downcap;

    if (upcap > downcap) {
        m_fPitchUpCap   = -30.0f;
        m_fPitchDownCap = 10.0f;
    }
}

void TurretGun::MaxYawOffset(float max)
{
    m_fMaxYawOffset = max;
    if (max < 0.0f) {
        m_fMaxYawOffset = 0.0f;
    } else if (max > 180.0f) {
        m_fMaxYawOffset = 180.0f;
    }
}

void TurretGun::YawCenter(float center)
{
    m_fStartYaw = center;
}

void TurretGun::P_UserDistance(float dist)
{
    m_fUserDistance = dist;
}

void TurretGun::AI_BurstFireSettings(
    float min_bursttime, float max_bursttime, float min_burstdelay, float max_burstdelay
)
{
    m_fMinBurstTime  = min_bursttime;
    m_fMaxBurstTime  = max_bursttime;
    m_fMinBurstDelay = min_burstdelay;
    m_fMaxBurstDelay = max_burstdelay;
}

void TurretGun::P_EventSetThread(Event *ev)
{
    if (ev->IsFromScript()) {
        m_UseThread.SetThread(ev->GetValue(1));
    } else {
        m_UseThread.Set(ev->GetString(1));
    }
}

void TurretGun::P_SetMaxUseAngle(Event *ev)
{
    m_fMaxUseAngle = ev->GetFloat(1);
}

void TurretGun::P_SetStartYaw(Event *ev)
{
    m_fStartYaw = ev->GetFloat(1);
}

void TurretGun::P_CreateViewModel(void)
{
    char newmodel[MAX_STRING_TOKENS];
    int  tagnum;

    if (!pTurretCameras) {
        pTurretCameras = gi.Cvar_Get("g_turretcameras", "1", 0);
    }

    if (!pTurretCameras->integer) {
        // no camera
        return;
    }

    m_pViewModel = new Animate;

    COM_StripExtension(model.c_str(), newmodel, sizeof(newmodel));
    strcat(newmodel, "_viewmodel.tik");

    m_pViewModel->setScale(edict->s.scale);
    m_pViewModel->detach_at_death = qtrue;
    m_pViewModel->setModel(newmodel);
    m_pViewModel->edict->s.renderfx |= RF_ALWAYSDRAW;

    if (!m_pViewModel->edict->tiki) {
        m_pViewModel->Delete();
        m_pViewModel = NULL;

        warning("CreateViewModel", "Couldn't find turret view model tiki %s", newmodel);
        return;
    }

    // Get the eyes bone
    tagnum = gi.Tag_NumForName(owner->edict->tiki, "eyes bone");
    if (tagnum < 0) {
        warning("CreateViewModel", "Tag eyes bone not found");
    } else if (!m_pViewModel->attach(owner->entnum, tagnum)) {
        warning("CreateViewModel", "Could not attach model %s", newmodel);
        P_DeleteViewModel();
        return;
    }

    m_pViewModel->NewAnim("idle");

    // Make the world model invisible to the owner
    edict->r.svFlags |= SVF_NOTSINGLECLIENT;
    edict->r.singleClient |= owner->edict->s.number;

    // Make the viewmodel visible only to the owner
    m_pViewModel->edict->r.svFlags |= SVF_SINGLECLIENT;
    m_pViewModel->edict->r.singleClient |= owner->edict->s.number;
}

void TurretGun::P_DeleteViewModel(void)
{
    if (!m_pViewModel) {
        return;
    }

    m_pViewModel->Delete();
    m_pViewModel = NULL;

    edict->r.svFlags &= ~SVF_NOTSINGLECLIENT;
}

void TurretGun::Archive(Archiver& arc)
{
    Weapon::Archive(arc);

    arc.ArchiveBool(&m_bFakeBullets);
    arc.ArchiveBool(&m_bPlayerUsable);

    arc.ArchiveFloat(&m_fIdlePitchSpeed);
    arc.ArchiveInteger(&m_iIdleHitCount);
    arc.ArchiveVector(&m_vIdleCheckOffset);
    arc.ArchiveFloat(&m_fMaxIdlePitch);
    arc.ArchiveFloat(&m_fMaxIdleYaw);
    arc.ArchiveVector(&m_vViewOffset);

    arc.ArchiveFloat(&m_fTurnSpeed);
    arc.ArchiveFloat(&m_fAIPitchSpeed);
    arc.ArchiveFloat(&m_fPitchUpCap);
    arc.ArchiveFloat(&m_fPitchDownCap);
    arc.ArchiveFloat(&m_fStartYaw);
    arc.ArchiveFloat(&m_fMaxYawOffset);
    arc.ArchiveFloat(&m_fUserDistance);

    arc.ArchiveFloat(&m_fMinBurstTime);
    arc.ArchiveFloat(&m_fMaxBurstTime);
    arc.ArchiveFloat(&m_fMinBurstDelay);
    arc.ArchiveFloat(&m_fMaxBurstDelay);

    arc.ArchiveFloat(&m_fFireToggleTime);
    arc.ArchiveInteger(&m_iFiring);
    arc.ArchiveBool(&m_bFiringBeforeOverheat);   // HZM coop - travels with m_iFiring
    arc.ArchiveVector(&m_vUserViewAng);
    arc.ArchiveSafePointer(&m_pUserCamera);

    arc.ArchiveFloat(&m_fViewJitter);
    arc.ArchiveFloat(&m_fCurrViewJitter);

    arc.ArchiveVector(&m_Aim_offset);
    arc.ArchiveVector(&m_vAIBulletSpread[FIRE_PRIMARY]);
    arc.ArchiveVector(&m_vAIBulletSpread[FIRE_SECONDARY]);
    arc.ArchiveSafePointer(&m_pViewModel);
    arc.ArchiveBool(&m_bUsable);

    m_UseThread.Archive(arc);

    arc.ArchiveBool(&m_bHadOwner);
    arc.ArchiveBool(&m_bRestable);

    arc.ArchiveVector(&m_vUserLastCmdAng);
    arc.ArchiveInteger(&m_iTargetType);
    arc.ArchiveInteger(&m_iAIState);
    arc.ArchiveFloat(&m_fAIConvergeTime);
    arc.ArchiveInteger(&m_iAISuppressTime);
    arc.ArchiveInteger(&m_iAISuppressWaitTime);
    arc.ArchiveInteger(&m_iAILastTrackTime);
    arc.ArchiveInteger(&m_iAIStartSuppressTime);
    arc.ArchiveVec3(m_vDesiredTargetAngles);
    arc.ArchiveFloat(&m_fAIDesiredTargetSpeed);
    arc.ArchiveSafePointer(&m_pAIEnemy);
    arc.ArchiveVec3(m_vAIDesiredTargetPosition);
    arc.ArchiveVec3(m_vAITargetPosition);
    arc.ArchiveVec3(m_vAICurrentTargetPosition);
    arc.ArchiveVec3(m_vAITargetSpeed);
    arc.ArchiveInteger(&m_iAINextSuppressTime);
    arc.ArchiveFloat(&m_fAISuppressWidth);
    arc.ArchiveFloat(&m_fAISuppressHeight);
    arc.ArchiveVec3(m_vMuzzlePosition);
    arc.ArchiveFloat(&m_fMaxUseAngle);

    //
    // Added in 2.30
    //  Clear the last command angles when loading
    //  otherwise it would cause the player to face (0,0,0) when loading
    if (arc.Loading()) {
        m_vUserLastCmdAng = vec_zero;
    }
}

qboolean TurretGun::AI_SetWeaponAnim(const char *anim, Event *ev)
{
    return Weapon::SetWeaponAnim(anim, ev);
}

qboolean TurretGun::P_SetWeaponAnim(const char *anim, Event *ev)
{
    int slot;
    int animnum;

    if (!Weapon::SetWeaponAnim(anim, ev)) {
        return qfalse;
    }

    if (!m_pViewModel) {
        return qtrue;
    }

    slot = (m_iAnimSlot + 3) & 3;

    animnum = gi.Anim_NumForName(m_pViewModel->edict->tiki, anim);
    if (animnum < 0) {
        return qtrue;
    }

    m_pViewModel->StopAnimating(slot);
    m_pViewModel->RestartAnimSlot(slot);

    m_pViewModel->edict->s.frameInfo[slot].index = gi.Anim_NumForName(m_pViewModel->edict->tiki, "idle");

    m_pViewModel->NewAnim(animnum, m_iAnimSlot);
    m_pViewModel->SetOnceType(m_iAnimSlot);
    m_pViewModel->RestartAnimSlot(m_iAnimSlot);

    return qtrue;
}

qboolean TurretGun::SetWeaponAnim(const char *anim, Event *ev)
{
    if (owner && owner->IsSubclassOfPlayer()) {
        return P_SetWeaponAnim(anim, ev);
    } else {
        return AI_SetWeaponAnim(anim, ev);
    }
}

void TurretGun::AI_StopWeaponAnim()
{
    Weapon::StopWeaponAnim();
}

void TurretGun::P_StopWeaponAnim()
{
    if (m_pViewModel) {
        m_pViewModel->RestartAnimSlot(m_iAnimSlot);
        m_pViewModel->StopAnimating(m_iAnimSlot);
        m_pViewModel->StartAnimSlot(m_iAnimSlot, gi.Anim_NumForName(m_pViewModel->edict->tiki, "idle"), 1);
    }

    Weapon::StopWeaponAnim();
}

void TurretGun::StopWeaponAnim(void)
{
    if (owner && owner->IsSubclassOfPlayer()) {
        P_StopWeaponAnim();
    } else {
        AI_StopWeaponAnim();
    }
}

float TurretGun::FireDelay(firemode_t mode)
{
    if (g_target_game == target_game_e::TG_MOH) {
        //
        // Removed in 2.0
        //
        //  On 1.11 and below, the firedelay for players is always 0.06.
        //  Some maps like m1l1 sets the turret firedelay higher for AI
        if (owner && owner->IsSubclassOfPlayer()) {
            return 0.06f;
        }
    }

    return fire_delay[mode];
}

void TurretGun::SetFireDelay(Event *ev)
{
    fire_delay[FIRE_PRIMARY] = ev->GetFloat(1);
}

void TurretGun::ShowInfo(float fDot, float fDist)
{
    if (fDot <= 0.90f && (fDot <= 0.0f || fDist >= 256.0f)) {
        return;
    }

    if (fDist >= 2048.0f || fDist <= 64.0f) {
        return;
    }

    G_DebugString(
        origin + Vector(0, 0, maxs[2] + 56.0f), 1.0f, 1.0f, 1.0f, 1.0f, "%d:%d:%s", entnum, radnum, targetname.c_str()
    );
    G_DebugString(
        origin + Vector(0, 0, maxs[2] + 38.0f),
        1.0f,
        1.0f,
        1.0f,
        1.0f,
        "aim_target: %d",
        aim_target ? aim_target->entnum : -1
    );
    G_DebugString(
        origin + Vector(0, 0, maxs[2] + 20.0f), 1.0f, 1.0f, 1.0f, 1.0f, "owner: %d", owner ? owner->entnum : -1
    );
}

void TurretGun::AI_EventSetTargetType(Event *ev)
{
    int targettype;

    switch (ev->GetConstString(1)) {
    case STRING_DISGUISE_NONE:
        targettype = 0;
        break;
    case STRING_AUTO:
        targettype = 1;
        break;
    default:
        ScriptError("Unknown targettype '%s'", ev->GetString(1).c_str());
        break;
    }

    if (targettype != m_iTargetType) {
        m_iFiring     = TURRETFIRESTATE_NONE;
        m_iTargetType = targettype;
    }
}

void TurretGun::AI_EventGetTargetType(Event *ev)
{
    switch (m_iTargetType) {
    case 0:
        ev->AddConstString(STRING_DISGUISE_NONE);
    case 1:
        ev->AddConstString(STRING_AUTO);
        break;
    default:
        break;
    }
}

void TurretGun::AI_EventSetConvergeTime(Event *ev)
{
    float value = ev->GetFloat(1);
    if (value <= 0) {
        ScriptError("negative value %f not allowed", value);
    }

    m_fAIConvergeTime = value;
}

void TurretGun::AI_EventSetSuppressTime(Event *ev)
{
    float value = ev->GetFloat(1);
    if (value <= 0) {
        ScriptError("negative value %f not allowed", value);
    }

    m_iAISuppressTime = value * 1000;
}

void TurretGun::AI_EventSetSuppressWaitTime(Event *ev)
{
    float value = ev->GetFloat(1);
    if (value <= 0) {
        ScriptError("negative value %f not allowed", value);
    }

    m_iAISuppressWaitTime = value * 1000;
}

void TurretGun::AI_EventSetSuppressWidth(Event *ev)
{
    float value = ev->GetFloat(1);
    if (value <= 0) {
        ScriptError("nonpositive value %f not allowed", value);
    }

    m_fAISuppressWidth = value;
}

void TurretGun::AI_EventSetSuppressHeight(Event *ev)
{
    float value = ev->GetFloat(1);
    if (value <= 0) {
        ScriptError("nonpositive value %f not allowed", value);
    }

    m_fAISuppressHeight = value;
}

void TurretGun::AI_EventSetBulletSpread(Event *ev)
{
    m_vAIBulletSpread[firemodeindex].x = ev->GetFloat(1);
    m_vAIBulletSpread[firemodeindex].y = ev->GetFloat(1);
}

void TurretGun::GetMuzzlePosition(vec3_t position, vec3_t vBarrelPos, vec3_t forward, vec3_t right, vec3_t up)
{
    Vector        delta;
    Vector        aim_angles;
    Sentient     *viewer;
    orientation_t barrel_or;
    vec3_t        weap_axis[3];
    float         mat[3][3];
    int           i;

    viewer = owner;
    if (!viewer && IsSubclassOfVehicleTurretGun()) {
        VehicleTurretGun *vehTurret = static_cast<VehicleTurretGun *>(this);
        viewer                      = vehTurret->GetRemoteOwner();
    }

    if (!viewer) {
        if (forward || right || up) {
            AngleVectors(angles, forward, right, up);
        }

        VectorCopy(origin, position);

        if (GetRawTag(GetTagBarrel(), &barrel_or)) {
            AnglesToAxis(angles, weap_axis);

            for (i = 0; i < 3; i++) {
                VectorMA(position, barrel_or.origin[i], weap_axis[i], position);
            }
        }

        if (vBarrelPos) {
            VectorCopy(position, vBarrelPos);
        }
    } else if (viewer->IsSubclassOfPlayer()) {
        VectorCopy(origin, position);

        if (GetRawTag(GetTagBarrel(), &barrel_or)) {
            AnglesToAxis(angles, weap_axis);

            for (i = 0; i < 3; i++) {
                VectorMA(position, barrel_or.origin[i], weap_axis[i], position);
            }
        }

        if (vBarrelPos) {
            VectorCopy(position, vBarrelPos);
        }

        delta      = viewer->GunTarget(false, position) - position;
        aim_angles = delta.toAngles();

        if (IsSubclassOfVehicleTurretGun()) {
            vec3_t ang;

            MatrixMultiply(barrel_or.axis, weap_axis, mat);
            vectoangles(mat[0], ang);

            for (i = 0; i < 2; i++) {
                float diff;

                diff = AngleSubtract(aim_angles[i], ang[i]);
                if (diff > 90) {
                    aim_angles[i] = ang[i];
                } else if (diff > 20) {
                    aim_angles[i] = ang[i] + 20;
                } else if (diff < -20) {
                    if (diff >= -90) {
                        aim_angles[i] = ang[i] - 20;
                    } else {
                        aim_angles[i] = ang[i];
                    }
                }
            }
        }

        if (forward || right || up) {
            AngleVectors(aim_angles, forward, right, up);
        }
    } else {
        VectorCopy(origin, position);

        if (GetRawTag(GetTagBarrel(), &barrel_or)) {
            AnglesToAxis(angles, weap_axis);

            for (i = 0; i < 3; i++) {
                VectorMA(position, barrel_or.origin[i], weap_axis[i], position);
            }
        }

        if (vBarrelPos) {
            VectorCopy(position, vBarrelPos);
        }

        if (forward || right || up) {
            float spread_x, spread_y;

            AngleVectors(angles, forward, right, up);

            spread_x = crandom() * m_vAIBulletSpread[FIRE_PRIMARY].x / bulletrange[FIRE_PRIMARY];
            spread_y = crandom() * m_vAIBulletSpread[FIRE_PRIMARY].y / bulletrange[FIRE_PRIMARY];

            VectorMA(forward, spread_x, right, forward);
            VectorMA(forward, spread_y, up, forward);
        }
    }
}

Vector TurretGun::EyePosition()
{
    return m_vMuzzlePosition;
}

void TurretGun::setAngles(Vector ang)
{
    Entity::setAngles(ang);

    VectorCopy(ang, m_vDesiredTargetAngles);
}

void TurretGun::CalcFiringViewJitter(void)
{
    if (owner && owner->IsSubclassOfPlayer()) {
        m_fCurrViewJitter = m_fViewJitter;
    }
}

const Vector& TurretGun::GetUserViewAngles() const
{
    return m_vUserViewAng;
}

void TurretGun::SetUserViewAngles(const Vector& vAngles)
{
    m_vUserViewAng = vAngles;
}
