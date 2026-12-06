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

// weapturret.h: MOH Turret. Usable by sentients and monsters.
//

#pragma once

#include "weapon.h"
#include "camera.h"

extern Event EV_Turret_Enter;
extern Event EV_Turret_Exit;
extern Event EV_Turret_AI_TurnSpeed;
extern Event EV_Turret_SetMaxUseAngle;

typedef enum {
    TURRETAISTATE_DEFAULT,
    TURRETAISTATE_TRACK,
    TURRETAISTATE_SUPPRESS,
    TURRETAISTATE_SUPPRESS_WAIT
} turretaistate_e;

typedef enum {
    TURRETFIRESTATE_NONE,
    TURRETFIRESTATE_BEGIN_FIRE,
    TURRETFIRESTATE_WARMING,
    TURRETFIRESTATE_READY,
    TURRETFIRESTATE_FIRING
} turretfiringstate_e;

#define FAKEBULLETS 1

// HZM coop (bug-1950): AI turret tuning trio, shared with VehicleTurretGun - vehicle-mounted
// AI gunners bypassed all three (own fire/aim path), leaving them laser-accurate at full damage.
float HZM_AiTurretDamageScale();
float HZM_AiTurretSpreadBonus();
float HZM_AiTurretAimOffset();

class TurretGun : public Weapon
{
    friend class Vehicle;

protected:
    bool              m_bFakeBullets;
    bool              m_bPlayerUsable;
    bool              m_bUsable;
    bool              m_bRestable;
    Vector            m_vIdleCheckOffset;
    Vector            m_vViewOffset;
    float             m_fMaxIdlePitch;
    float             m_fMaxIdleYaw;
    Vector            m_vUserViewAng;
    Vector            m_vUserLastCmdAng;
    float             m_fIdlePitchSpeed;
    float             m_fTurnSpeed;
    float             m_fAIPitchSpeed;
    float             m_fPitchUpCap;
    float             m_fPitchDownCap;
    float             m_fStartYaw;
    float             m_fMaxYawOffset;
    float             m_fUserDistance;
    float             m_fMinBurstTime;
    float             m_fMaxBurstTime;
    float             m_fMinBurstDelay;
    float             m_fMaxBurstDelay;
    float             m_fFireToggleTime;
    int               m_iFiring;
    // HZM coop: MG overheat (player-mounted turrets only)
    float             m_fHeat;                 // seconds of continuous fire accumulated
    bool              m_bOverheated;           // true while locked out / cooling down
    bool              m_bFiringBeforeOverheat; // HZM coop - AI was firing when it cooked; resume when cool
    float             m_fAiHeatCeiling;        // HZM coop - this gunner's own overheat point, re-rolled per burst
    float             m_fAiResumeAt;           // HZM coop - heat level he is willing to resume firing at
    float             m_fOverheatLockUntil;    // HZM coop - hard no-fire floor after a cook-off
    /* [HZM coop 2026-08-16, bug-1825] BELT AMMO. -1 = unlimited (the retail behaviour and the
       default, so nothing changes on any map that does not ask for it). Set from script with
       `<turret> coopammo <rounds>`; the m3l3 church defense gives each MG42 a finite belt so a
       fixed gun cannot trivialise a five-minute hold, and the deployable ammo box tops it back up.
       Decremented per shot in the same firing branches the overheat model uses. */
    int               m_iCoopAmmo;
    /* [HZM coop 2026-10-12, left gun] PER-GUN belt / heat / rest settings, all off or at the MG42's
       numbers unless a script (or a tik) sets them - so no gun that does not ask changes. Made for
       the .30 cal a paratrooper leaves behind (coop_mod/parasquad.scr), which is a found weapon:
       nothing refills it, it is air cooled, and it sits on a bipod.
         coopnoresupply 1      the empty-belt line is "Belt empty" in the event feed (no "resupply")
         coopdrysound <alias>  played once per trigger pull on an empty belt
         coopaibelt 1          an AI gunner fires real rounds: at the gun's own firedelay (not one a
                               server frame), off the belt; at 0 he stops firing
         coopheatrates h b c l [hot]   heat/s firing, bleed/s between bursts, cool/s while cooked,
                               seconds dead after a cook-off, heat/s firing while cooked (2.5 x h)
         cooprestpitch <deg>   unmanned, the gun eases to this pitch instead of dropping its butt
       Getters: .coopammo  .coopheat (0..100)  .coopoverheated (0/1) */
    bool              m_bCoopNoResupply;
    bool              m_bCoopAiBelt;
    bool              m_bCoopFlMgScripted; // HZM coop [flmg99] AI rounds only on coop_flmgshot (FL disc clip marks)
    float             m_fCoopAiRofDebt;   // HZM coop [real rof] trigger time owed to an AI gunner's next round
    bool              m_bCoopDryLatch;  // the empty click / line was given for this trigger pull
    str               m_sCoopDrySound;
    float             m_fCoopHeatRate;
    float             m_fCoopBleedRate;
    float             m_fCoopCoolRate;
    float             m_fCoopLockTime;
    float             m_fCoopHotRate;
    float             m_fCoopUserCrouch; // [low gun] the AI crouch weight of the player's seat, set per mount
    bool              m_bCoopRest;
    float             m_fCoopRestPitch;
    bool              m_bAiBurstAuto;  // HZM coop - this turret's burst cadence is auto-rolled for an AI gunner
    int               m_iAiAimOffTime;  // HZM coop - when the AI aim wander is next re-rolled
    Vector            m_vAiAimOff;      // HZM coop - current AI aim error, world units
    float             m_fOverheatRecoverTime;  // level.time at which the gun becomes usable again
    int               m_iIdleHitCount;
    CameraPtr         m_pUserCamera;
    float             m_fViewJitter;
    float             m_fCurrViewJitter;
    Vector            m_vAIBulletSpread[MAX_FIREMODES];
    int               m_iTargetType;
    SentientPtr       m_pAIEnemy;
    Vector            m_Aim_offset;
    SafePtr<Animate>  m_pViewModel;
    ScriptThreadLabel m_UseThread;

public:
    bool m_bHadOwner;

    // HZM coop [eng102-mg 2026-12-05] the Frontline disc gunner holds the gun (FL FIDELITY AN57): his clip's 0xc808 /
    // 0xc809 markers (tik frame commands coop_mghand 1 / 0 on the Actor) set / clear a hand hold; while held the gun is
    // placed from his tag_weapon_right every frame (the disc: soldier vt 0x138 / 0x13c set byte +0x4540, the body
    // update at XBE 0x69003 puts the gun's grip node 0x4c83c769 on his rt_hand attach frame). Inert unless a frame
    // command or script turns it on; sv_hzmMgHand 0 = never. Not archived (coop is MP; the script sets it again).
    SafePtr<Entity> m_pCoopHandActor;   // the holder (an Actor), NULL = not held
    bool            m_bCoopHand;        // the hold is on (0xc808 seen, no 0xc809 since)
    bool            m_bCoopHandRest;    // m_vCoopHandRest* hold the mount pose (taken at the first hold)
    bool            m_bCoopHandGripSet; // coop_mghandgrip given: snap to that grip (the disc rule); else the offset
                                        // is taken at the 0xc808 frame
    bool            m_bCoopHandAimSet;  // m_vCoopHandAim is the AI's own gun aim this hold
    int             m_iCoopHandTag;     // the holder's tag number (tag_weapon_right)
    Vector          m_vCoopHandRestOrigin;
    Vector          m_vCoopHandRestAngles;
    Vector          m_vCoopHandGripPos; // the grip frame in the tag's frame: gun = tag * grip
    float           m_mCoopHandGrip[3][3];
    Vector          m_vCoopHandAim;     // the AI gunner's own aim (what TurretGun's AI think turned the gun to)
    Vector          m_vCoopHandSeat;    // the holder's origin from the pivot in his yaw frame, taken at the hold
    float           m_fCoopHandLog;     // next sv_hzmMgHandLog line
    float           m_fCoopHandSettle;  // RESETMMG start time while the gun eases back onto its mount, -1 = not
    Vector          m_vCoopHandSettleOrg;
    Vector          m_vCoopHandSettleAng;

    void CoopHandSet(Entity *pActor, bool bOn); // 0xc808 (bOn) / 0xc809 from the holder's clip
    void CoopHandReset();                       // the disc RESETMMG: back to the mount pose
    bool CoopHandHolds(Entity *pActor) const;   // is pActor holding this gun now?
    bool CoopHandPinned() const;                // the hold turns the gun on its mount (no grip given)
    void CoopHandThink();                       // per frame after the gun's own think
    void CoopHandSettle();                      // per frame while RESETMMG eases the gun back onto its mount
    void CoopHandSeat(Entity *pActor, float fYaw, Vector &vOut) const; // where the holder stands at yaw fYaw
    void EventCoopHandGrip(Event *ev);
    void EventCoopHandReset(Event *ev);
    void EventCoopHandHeld(Event *ev);

private:
    int    m_iAIState;
    float  m_fAIConvergeTime;
    int    m_iAISuppressTime;
    int    m_iAISuppressWaitTime;
    int    m_iAILastTrackTime;
    int    m_iAIStartSuppressTime;
    vec3_t m_vDesiredTargetAngles;
    float  m_fAIDesiredTargetSpeed;
    vec3_t m_vAIDesiredTargetPosition;
    vec3_t m_vAITargetPosition;
    vec3_t m_vAICurrentTargetPosition;
    vec3_t m_vAITargetSpeed;
    int    m_iAINextSuppressTime;
    float  m_fAISuppressWidth;
    float  m_fAISuppressHeight;
    Vector m_vMuzzlePosition;
    float  m_fMaxUseAngle;

protected:
    void         ThinkIdle();
    void         P_SetTargetAngles(Vector        &vTargAngles);
    virtual void P_ThinkActive();

public:
    CLASS_PROTOTYPE(TurretGun);

    TurretGun();
    virtual ~TurretGun();

    // added in 2.0
    //====
    void AI_SetTargetAngles(vec3_t vTargAngles, float speed);
    void AI_SetDesiredTargetAngles(const vec3_t angles, float speed);
    void AI_DoTargetNone();
    void AI_MoveToDefaultPosition();
    void AI_DoTargetAutoDefault();
    void AI_StartDefault();
    void AI_StartSuppress();
    void AI_StartSuppressWait();
    void AI_StartTrack();
    void AI_DoTargetAutoTrack();
    void AI_DoSuppressionAiming();
    void AI_DoTargetAutoSuppress();
    void AI_DoTargetAutoSuppressWait();
    void AI_DoTargetAuto();
    void AI_DoAiming();
    void AI_DoFiring();
    void AI_ThinkActive();
    //====

    void Think() override;

    void PlaceTurret(Event *ev);

    virtual void P_UserAim(usercmd_t *ucmd);
    qboolean     UserAim(usercmd_t *ucmd);
    virtual void TurretBeginUsed(Sentient *pEnt);
    virtual void P_TurretBeginUsed(Player *pEnt);
    virtual void AI_TurretBeginUsed(Sentient *pEnt); // added in 2.0
    virtual void TurretEndUsed();
    virtual void P_TurretEndUsed();
    virtual void AI_TurretEndUsed(); // added in 2.0
    void         RemoveUserCamera(); // added in 2.0
    virtual void TurretUsed(Sentient *pEnt);
    virtual void P_TurretUsed(Player *player);

    void TurretUsed(Event *ev);
    void P_SetPlayerUsable(Event *ev);
    void EventSetUsable(Event *ev); // added in 2.0
    void P_SetViewOffset(Event *ev);
    void EventCoopAmmo(Event *ev);   // HZM coop bug-1825
    // HZM coop [2026-10-12, left gun]
    void EventCoopGetAmmo(Event *ev);
    void EventCoopGetHeat(Event *ev);
    void EventCoopGetOverheated(Event *ev);
    void EventCoopNoResupply(Event *ev);
    void EventCoopDrySound(Event *ev);
    void EventCoopAiBelt(Event *ev);
    void EventCoopFlMgScripted(Event *ev); // HZM coop [flmg99]
    void EventCoopFlMgShot(Event *ev);     // HZM coop [flmg99]
    void EventCoopHeatRates(Event *ev);
    void EventCoopRestPitch(Event *ev);
    void CoopShoot(Event *ev);
    void CoopDryPull();
    bool CoopUserLow(Entity *pUser);   // [low gun] would an AI gunner crouch at this gun?
    float CoopUserCrouch() const { return m_fCoopUserCrouch; }
    bool CoopThinkRest();
    void EventMaxIdlePitch(Event *ev); // added in 2.0
    void EventMaxIdleYaw(Event *ev);   // added in 2.0
    void SetIdleCheckOffset(Event *ev);
    bool IsFiring();
    void CalcFiringViewJitter();
    void P_ApplyFiringViewJitter(Vector& vAng);
    void AI_TurnSpeed(float speed);
    void AI_PitchSpeed(float speed);
    void PitchCaps(float upcap, float downcap);
    void MaxYawOffset(float max);
    void YawCenter(float center);
    void P_UserDistance(float dist);
    void AI_BurstFireSettings(float min_bursttime, float max_bursttime, float min_burstdelay, float max_burstdelay);
    void AI_EventSetAimTarget(Event *ev);
    void AI_EventSetAimOffset(Event *ev);
    void AI_EventClearAimTarget(Event *ev);
    void AI_EventStartFiring(Event *ev);
    void AI_EventStopFiring(Event *ev);
    void AI_EventTurnSpeed(Event *ev);
    void AI_EventPitchSpeed(Event *ev); // added in 2.0
    void EventPitchCaps(Event *ev);
    void EventMaxYawOffset(Event *ev);
    void EventYawCenter(Event *ev);
    void P_EventUserDistance(Event *ev);
    void P_EventViewJitter(Event *ev);
    void P_EventDoJitter(Event *ev); // added in 2.0
    void AI_EventBurstFireSettings(Event *ev);
    void P_EventSetThread(Event *ev);
    void P_SetMaxUseAngle(Event *ev); // added in 2.0
    void P_SetStartYaw(Event *ev);    // added in 2.0
    void P_SetViewangles(Event *ev);
    void P_SetViewAnglesForTurret(Event *ev);
    void P_GetViewangles(Event *ev);
    void P_CreateViewModel();
    void P_DeleteViewModel();

    qboolean AI_SetWeaponAnim(const char *anim, Event *ev = NULL);
    qboolean P_SetWeaponAnim(const char *anim, Event *ev = NULL);
    qboolean SetWeaponAnim(const char *anim, Event *ev = NULL) override;
    void     AI_StopWeaponAnim();
    void     P_StopWeaponAnim();
    void     StopWeaponAnim() override;

    bool          AI_CanTarget(const vec3_t org);
    virtual float FireDelay(firemode_t mode) override;
    virtual void  SetFireDelay(Event *ev) override; // added in 2.0
    void          ShowInfo(float fDot, float fDist) override;

    // added in 2.0
    //====
    void AI_EventSetTargetType(Event *ev);
    void AI_EventGetTargetType(Event *ev);
    void AI_EventSetConvergeTime(Event *ev);
    void AI_EventSetSuppressTime(Event *ev);
    void AI_EventSetSuppressWaitTime(Event *ev);
    void AI_EventSetSuppressWidth(Event *ev);
    void AI_EventSetSuppressHeight(Event *ev);
    void AI_EventSetBulletSpread(Event *ev);
    // HZM coop [user 2026-08-19] bug-1940 probe accessors (m_vAIBulletSpread is the ONE
    // dispersion input an AI-manned turret has; the probe in Weapon::Shoot prints it)
    float GetAIBulletSpreadX(void) { return m_vAIBulletSpread[FIRE_PRIMARY].x; }
    float GetAIBulletSpreadY(void) { return m_vAIBulletSpread[FIRE_PRIMARY].y; }
    void GetMuzzlePosition(
        vec3_t position, vec3_t vBarrelPos = NULL, vec3_t forward = NULL, vec3_t right = NULL, vec3_t up = NULL
    ) override;
    Vector EyePosition();
    void   setAngles(Vector ang) override;
    //====

    const Vector& GetUserViewAngles() const;
    void SetUserViewAngles(const Vector& vAngles);

    void Archive(Archiver& arc) override;
};
