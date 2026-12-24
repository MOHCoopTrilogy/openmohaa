/*
===========================================================================
Copyright (C) 2015 the OpenMoHAA team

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

// sentient.h: Base class of entity that can carry other entities, and use weapons.
//

#pragma once

#include "g_local.h"
#include "container.h"
#include "animate.h"
#include "vehicle.h"

extern Event EV_Sentient_Attack;
extern Event EV_Sentient_CoopAiRofShot; // HZM coop [real rof]
extern Event EV_Sentient_Charge;
extern Event EV_Sentient_ReleaseAttack;
extern Event EV_Sentient_GiveWeapon;
extern Event EV_Sentient_GiveAmmo;
extern Event EV_Sentient_GiveArmor;
extern Event EV_Sentient_GiveItem;
extern Event EV_Sentient_GiveTargetname;
extern Event EV_Sentient_GiveInventoryItem;
extern Event EV_Sentient_GiveHealth;
extern Event EV_Sentient_SetBloodModel;
extern Event EV_Sentient_UselessCheck;
extern Event EV_Sentient_TurnOffShadow;
extern Event EV_Sentient_TurnOnShadow;
extern Event EV_Sentient_UpdateOffsetColor;
extern Event EV_Sentient_JumpXY;
extern Event EV_Sentient_MeleeAttackStart;
extern Event EV_Sentient_MeleeAttackEnd;
extern Event EV_Sentient_BlockStart;
extern Event EV_Sentient_BlockEnd;
extern Event EV_Sentient_SetMouthAngle;
extern Event EV_Sentient_SpawnBloodyGibs;
extern Event EV_Sentient_StopOnFire;
extern Event EV_Sentient_UseItem;
extern Event EV_Sentient_UseLastWeapon;
extern Event EV_Sentient_UseWeaponClass;
extern Event EV_Sentient_ToggleItemUse;
extern Event EV_Sentient_DontDropWeapons;
extern Event EV_Sentient_ForceDropWeapon;
extern Event EV_Sentient_ForceDropHealth;
extern Event EV_Sentient_GetForceDropHealth;
extern Event EV_Sentient_GetForceDropWeapon;

// Shutup compiler
class Weapon;
class Item;
class InventoryItem;
class Ammo;
class Vehicle;
class VehicleTank;
class TurretGun;

#define MAX_ACTIVE_WEAPONS     NUM_ACTIVE_WEAPONS
#define MAX_DAMAGE_MULTIPLIERS 19

#define TEAM_GERMAN            0
#define TEAM_AMERICAN          1

#define THREATBIAS_IGNOREME    0xFFFFE4C7

typedef SafePtr<Weapon> WeaponPtr;

class ActiveWeapon : public Class
{
public:
    WeaponPtr    weapon;
    weaponhand_t hand;
    ActiveWeapon();
    void Archive(Archiver& arc);
};

// HZM coop [dismember C2] one wall-blood spatter mark at a trace end (the CoopWallBloodFx layout: spread type 0 mist,
// 1 streak, 2 splash, 3 drip; laid along dir projected on the surface; runs = cgame runs down a wall). False = budget.
bool G_CoopBloodMark(const Vector& end, const Vector& normal, const Vector& dir, int type, float radius, int runs);

class Sentient : public Animate
{
protected:
    Container<int>     inventory;
    Container<Ammo *>  ammo_inventory;
    float              LMRF;
    WeaponPtr          newWeapon;
    int                poweruptype;
    int                poweruptimer;
    Vector             offset_color;
    Vector             offset_delta;
    float              charge_start_time;
    str                blood_model;
    SafePtr<Weapon>    activeWeaponList[MAX_ACTIVE_WEAPONS];
    ActiveWeapon       newActiveWeapon;
    WeaponPtr          holsteredWeapon;
    bool               weapons_holstered_by_code;
    ActiveWeapon       lastActiveWeapon;
    float              m_fDamageMultipliers[MAX_DAMAGE_MULTIPLIERS];
    SafePtr<Vehicle>   m_pVehicle;
    SafePtr<TurretGun> m_pTurret;
    SafePtr<Entity>    m_pLadder;
    str                m_sHelmetSurface1;
    str                m_sHelmetSurface2;
    str                m_sHelmetTiki;
    float              m_fHelmetSpeed;
    bool               m_bDontDropWeapons;
    // HZM coop [flplay98 2026-12-03] `dontdropweapons 2`: as dontdropweapons, but the gun in his hand at death STAYS in
    // his hand on the corpse (not deleted, not dropped as a pickup). Not archived (multiplayer only; no saves)
    bool               m_bHzmKeepWeaponsOnCorpse;

    virtual void EventTake(Event *ev);
    virtual void EventGiveAmmo(Event *ev);
    void         EventGetAmmo(Event *ev);	// HZM coop - script ammo getter (exact-ammo respawn)
    void         EventSetAmmo(Event *ev);	// HZM coop - script ammo setter, exact (exact-ammo respawn)
    virtual void EventGiveItem(Event *ev);
    void         EventGiveDynItem(Event *ev);
    void         SetBloodModel(Event *ev);
    void         EventUseItem(Event *ev);
    virtual void EventUseWeaponClass(Event *ev);
    virtual void EventGiveTargetname(Event *ev);

    void         EventGerman(Event *ev);
    void         EventAmerican(Event *ev);
    void         EventGetTeam(Event *ev);
    virtual void ClearEnemies();
    void         EventGetThreatBias(Event *ev);
    void         EventSetThreatBias(Event *ev);
    void         SetDamageMult(Event *ev);
    void SetupHelmet(str sHelmetTiki, float fSpeed, float fDamageMult, str sHelmetSurface1, str sHelmetSurface2);
    void EventSetupHelmet(Event *ev);
    void EventPopHelmet(Event *ev);
    bool WearingHelmet(void);
    int  CheckHitLocation(int iLocation);

    virtual void     ArmorDamage(Event *ev);
    virtual qboolean CanBlock(int meansofdeath, qboolean full_block);
    void             AddBloodSpurt(Vector direction);
    void             TryDropBloodTrail(void); // HZM coop - wounded+moving AI drip ground blood splats
    void             CoopAuditHeldWeapon(void); // HZM coop - bug-2546: an active weapon must be in a hand
    void             DropBloodPool(void);     // HZM coop - persistent blood pool under a killed sentient
    const char      *CoopGoreKeepsAliveWhy(void);
    // [goreface, user 2026-12-22 "obliterates their face"] the head stages; 4 = the face destroyed. See the script event
    // "coop_headstage". headgear: 1 = the helmet or cap comes off first, 0 = it stays on. Returns true if the head took it.
    bool             CoopGoreHeadStage(int stage, Entity *attacker, const Vector& dir, int headgear);
    void             EventCoopHeadStage(Event *ev);
    int              CoopGoreHeadPlace(const Vector& at, float *side = NULL); // 0 jaw, 1 / 2 cheeks, 3 brow, 4 crown, 5 back of the skull
    void             CoopGoreHeadOpen(int place, int depth); // one place opened to depth 0 skin, 1 bone, 2 broken open
    void             CoopGoreHeadHit(Entity *attacker, float dist, const Vector& position, int meansofdeath, int location,
                                     qboolean corpse); // the progressive head damage: one round
    bool             CoopGoreKeepsAlive(void); // [gore109 ally parity] a mission NPC that must not die / a German boss
    void             DropBloodPoolNow(bool settled); // [gore109 pools] the pool itself (settled = from the lying torso)
    void             CoopGoreTryDripAttach(qboolean corpse); // HZM coop - gore tier 2: attach looping drip FX
    void             EventCoopGorePoolGrow(Event *ev);
    void             EventCoopLimbPoolGrow(Event *ev);       // [dismember-60] the pool spreading under a fresh stump       // HZM coop - gore tier 2: growing corpse pool step
    void             CoopGoreUpdateSkinTier(void);           // HZM coop - gore tier 1: flip blood-skin bits
    void             EventCoopGoreReset(Event *ev);          // HZM coop - gore tier 1: script heal hook
    void             CoopGoreTryGibSkins(int meansofdeath, Entity *inflictor); // HZM coop - gore tier 1e: extreme explosion-death skins (index 3)
    void             EventCoopGoreGibMark(Event *ev);        // HZM coop - gore tier 1e: script mark for scripted blasts
    void             EventCoopGoreDecapMark(Event *ev);      // HZM coop [user 2026-09-03] - script-forced decapitation (authored set piece)
    void             EventCoopBlastShield(Event *ev);        // HZM coop - bug-1586: mission-critical blast immunity
    void             CoopGoreTryArtery(int location, int meansofdeath, const Vector &position, Entity *attacker); // HZM coop [gore phase A] artery spurt + bleed-out
    void             CoopArteryEnterStage(int stage);        // HZM coop [gore phase A] heartbeat stage machine
    void             CoopArteryOnDeath(void);                // HZM coop [gore phase A] pressure drops when the heart stops
    void             CoopArteryStop(void);                   // HZM coop [gore phase A] remove the jet, orphan queued beats
    void             CoopArteryPulse(void);                  // HZM coop [gore phase A] one heartbeat: flip the jet's anim, queue the next
    void             EventCoopArteryBeat(Event *ev);         // HZM coop [gore phase A] queued heartbeat stage change
    void             CoopGoreTryWoundProp(int location, int meansofdeath, const Vector &position); // HZM coop - gore tier 3: wound prop at the hit point (bug-735: entry-point attach)
    void             CoopHeadshotKillFx(const Vector &pos, const Vector &dir); // HZM coop - guaranteed burst+wall-splat on a confirmed headshot kill
    void             CoopWallBloodFx(Entity *attacker, int location, int meansofdeath, const Vector &pos, const Vector &dir, float damage); // HZM coop [user 2026-11-29] wall spatter behind a bullet body hit
    void             CoopLimbDamage(Entity *attacker, Entity *inflictor, float damage, const Vector &position, int meansofdeath, int location, qboolean corpse); // HZM coop [dismember C1] the weapon rule table
    void             CoopLimbCut(int bits, Entity *attacker, int meansofdeath, qboolean corpse); // HZM coop [dismember C1] apply a cut (s.surfaces[31])
    void             CoopLimbThrow(int cut, int prev, qboolean corpse); // HZM coop [dismember C2] the piece flies
    void             CoopWaistSplit(Entity *attacker, int meansofdeath, qboolean corpse); // HZM coop [dismember C3] torso off at the waist
    void             CoopNeckSplit(int meansofdeath); // HZM coop [C3 decap] the head off as a limb cut (torn, bloody, both ends)
    void             CoopGoreBloodBurst(int bits); // HZM coop [dismember C2] ground splash + wall spatter of a cut / blast
    int              CoopLimbBits(void); // HZM coop [dismember C1] all 12 cut bits (s.surfaces[31] + [30] bits 4-7)
    int              CoopLimbIndexForPos(const Vector &pos); // HZM coop [dismember C1] a corpse hit -> the nearest limb segment
    void             CoopChunkAdd(const Vector &from, const Vector &near, int size, int nth); // HZM coop [dismember C2] a crater byte (s.surfaces[25..29])
    void             CoopLimbAttachDrip(int cut, qboolean corpse); // HZM coop [dismember C1] the stump ooze
    void             CoopLimbCleanAttachments(int bits);       // HZM coop [dismember C1] drop the gun / hide props riding the lost limb
    void             CoopLimbOpenStump(int cut, Entity *attacker, int meansofdeath); // HZM coop [dismember C1] the artery jet on the stump
    void             CoopGoreDisfigureHead(void);             // HZM coop [user 2026-08-17] - headshot kill: force the HEAD surface to the gib-tier face
    void             CoopGoreThrowChunks(const Vector &pos, const Vector &dir, int n, const char *pszTik, float fScale); // HZM coop [user 2026-08-19] budgeted meat-chunk spray
    void             CoopGoreHeadshotExtras(const Vector &pos, const Vector &dir); // HZM coop [user 2026-08-19] brain chunks + dangling eyeball
    void             CoopGoreDeathKinetics(const Vector &pos, const Vector &dir, float fDamage, int mod, Entity *inflictor); // HZM coop [user 2026-08-19] corpse impulse + explosion decap/chunks
    void             CoopGoreTryDecapitate(int meansofdeath, Entity *inflictor, int location = HITLOC_GENERAL); // HZM coop [user 2026-08-17] - blast/shotgun decapitation
    void             CoopGoreCorpseDamage(Event *ev); // HZM coop [user 2026-08-20] bug-1975 - the DEAD half of ArmorDamage: gore only, no health/pain/death
    qboolean         ShouldBleed(int meansofdeath, qboolean dead);
    qboolean         ShouldGib(int meansofdeath, float damage);
    str              GetBloodSpurtName(void);
    str              GetBloodSplatName(void);
    float            GetBloodSplatSize(void);
    str              GetGibName(void);
    virtual void     TurnOffShadow(Event *ev);
    virtual void     TurnOnShadow(Event *ev);
    virtual void     WeaponKnockedFromHands(void);

    void         EventDropItems(Event *ev);
    void         EventDontDropWeapons(Event *ev);
    void         EventHzmSetAlpha(Event *ev); // [flplay98] alpha: a corpse's kept gun fades with the body
    void         EventForceDropWeapon(Event *ev);
    void         EventForceDropHealth(Event *ev);
    void         EventGetForceDropWeapon(Event *ev);
    void         EventGetForceDropHealth(Event *ev);
    void         DetachAllActiveWeapons(void);
    void         AttachAllActiveWeapons(void);
    qboolean     WeaponsOut(void);
    qboolean     IsActiveWeapon(Weapon *weapon);
    void         ActivateWeapon(Weapon *weapon, weaponhand_t hand);
    void         ActivateLastActiveWeapon(void);
    void         EventActivateLastActiveWeapon(Event *ev);
    void         EventToggleItemUse(Event *ev);
    void         DeactivateWeapon(Weapon *weapon);
    void         DeactivateWeapon(weaponhand_t hand);
    void         CheckAnimations(Event *ev);
    void         ChargeWeapon(weaponhand_t hand, firemode_t mode);
    virtual void FireWeapon(int number, firemode_t mode);
    void         ReleaseFireWeapon(int number, firemode_t mode);
    void         Link();
    void         Unlink();

public:
    // HZM [bot room-clear step 2] read-only: when the current weapon charge (a cooking grenade) began, 0 = not charging
    float GetChargeStartTime() const { return charge_start_time; }
    Vector            mTargetPos;
    float             mAccuracy;
    SafePtr<Sentient> m_pNextSquadMate;
    SafePtr<Sentient> m_pPrevSquadMate;
    Sentient         *m_NextSentient;
    Sentient         *m_PrevSentient;
    int               m_Team;
    int               m_iAttackerCount;
    SafePtr<Entity>   m_pLastAttacker;
    SafePtr<Sentient> m_Enemy;
    float             m_fPlayerSightLevel;
    bool              m_bIsDisguised;
    bool              m_bHasDisguise;
    bool              m_bOvercookDied;
    float             m_fCoopAiFireLast;  // HZM coop [real rof] level.time of the last animation 'fire' command
    int               m_iCoopAiBurstN;    // rounds fired (or queued) in the current AI burst
    float             m_fCoopAiRofCredit; // trigger time not yet spent on a round (carried between anim fires)
    int               m_iCoopAiBurstOv;   // HZM coop [eatactic] rounds per burst for this man (0 = the gun's row)
    float             m_fCoopAiDelayOv;   // HZM coop [eatactic] seconds between his rounds (0 = the gun's row)
    int               m_ShowPapersTime;
    int               m_iLastHitTime;
    int               m_iThreatBias;
    bool              m_bIsAnimal;
    Vector            gunoffset;
    Vector            eyeposition;
    int               viewheight;
    Vector            m_vViewVariation;
    int               means_of_death;
    bool              in_melee_attack;
    bool              in_block;
    bool              in_stun;
    bool              on_fire;
    float             on_fire_stop_time;
    float             next_catch_on_fire_time;
    int               on_fire_tagnums[3];
    SafePtr<Entity>   fire_owner;
    bool              attack_blocked;
    float             attack_blocked_time;
    float             max_mouth_angle;
    int               max_gibs;
    float             next_bleed_time;
    float             m_fCoopBloodSeverity;    // HZM coop [user 07-29] 0..1 wound severity, scales the blood-trail gates
    float             m_fNextBloodTrailTime;   // HZM coop - blood-trail throttle (time gate)
    float             m_fCoopWeapAuditTime;    // HZM coop - bug-2546: held-weapon audit throttle
    Vector            m_vLastBloodTrailOrigin; // HZM coop - blood-trail throttle (distance gate)
    float             m_fCoopGoreDamage;       // HZM coop - gore tier 2: ACCUMULATED applied damage (aihandler
                                               // fakes AI health at 5000, so gore tiers key on damage taken,
                                               // never on health fraction - see CoopGoreTryDripAttach)
    SafePtr<Entity>   m_pCoopDripEmitter;      // HZM coop - gore tier 2: attached looping drip FX (NULL = none)
    int               m_iCoopGoreSkinTier;     // HZM coop - gore tier 1: current blood-skin index (0/1/2;
                                               // 3 = gore tier 1e extreme explosion-death corpse, terminal)
    qboolean          m_bCoopGoreGibMark;      // HZM coop - gore tier 1e: script flagged us inside a scripted blast
    qboolean          m_bCoopBlastShield;      // HZM coop - bug-1586: opt-in immunity to world-attributed blasts
    float             m_fCoopGoreGibMarkTime;  // HZM coop - gore tier 1e: level.time the script mark expires
    qboolean          m_bCoopGoreDecapForce;   // HZM coop [user 2026-09-03]: a script demanded THIS death take the head off
    float             m_fCoopGoreDecapForceTime; // HZM coop [user 2026-09-03]: level.time the forced-decap mark expires
    float             m_fCoopLastMagEject;       // HZM coop [user 2026-09-04]: level.time of this sentient's last
                                                 // ejected magazine, paired with the key below
    int               m_iCoopLastMagKey;         // HZM coop [user 2026-09-04]: hash of that magazine's model name.
                                                 // The pair is a SAME-MODEL debounce, not an owner debounce, and
                                                 // the difference matters in both directions. enfield_reload
                                                 // attaches TWO DIFFERENT clip props on the same frame 30
                                                 // (anims_rifle.txt: enfield_clip1 to tag_weapon_right and
                                                 // enfield_clip2 to "Bip01 R Hand") and both are genuinely
                                                 // discarded, so an owner debounce would wrongly eat one; while
                                                 // springfield_reload_loop and nagantrev_reload_loop re-attach the
                                                 // SAME prop once per ROUND, so no debounce at all would put 5-7
                                                 // props on the floor per reload.
    // HZM coop [user 2026-09-04] MAGAZINE EJECT. PUBLIC on purpose: Entity::AttachModelEvent calls
    // CoopEjectMagazine from outside the class, so it cannot sit in the protected block up at
    // line 96 where EventPopHelmet and the rest of the helmet code lives. One implementation, two
    // callers: AttachModelEvent for players (and for the five AI weapons whose own human_*.tik
    // does carry an attachmodel notetrack - beretta, carcano, moschetto, vickers, piat), and the
    // coop_ejectmag script event from anim/reload.scr for every other actor, whose reload
    // animations carry no notetrack at all.
    void CoopEjectMagazine(const char *pszTik, const char *pszTag, int iSkinBits);
    void EventCoopEjectMag(Event *ev);
    void EventCoopEjectCases(Event *ev); // HZM coop [reload audit phase B] spent cases
    void              CoopGoreHeal(float amount); // HZM coop - gore tier 1: healed -> reduce gore, retier
    Vector            m_vCoopPoolPos;          // HZM coop - gore tier 2: floor point of the growing corpse pool
    Vector            m_vCoopPoolNormal;       // HZM coop - gore tier 2: floor normal of the growing corpse pool
    int               m_iCoopPoolGen;          // HZM coop - gore tier 2 (bug-817): this pool's start ordinal;
                                               // only the 6 newest chains keep creeping (decal-budget cap)
    SafePtr<Entity>   m_pCoopWoundProp[12];    // HZM coop - gore tier 3: attached hit-location wound props
                                               // [user 2026-08-17] 4 -> 12. Four meant an SMG burst left four
                                               // holes and then nothing; see CoopGoreTryWoundProp.
    int               m_iCoopWoundNext;        // HZM coop [user 2026-08-17] - round-robin recycle cursor
                                               // (slot count = COOP_GORE_MAX_WOUNDPROPS in sentient.cpp;
                                               // SafePtr auto-NULLs when a prop is freed with its body)
    qboolean          m_bCoopHeadGore;         // HZM coop [user 2026-08-17] - a confirmed headshot KILL has
                                               // disfigured this corpse's head surface; the body tier loop
                                               // must never walk it back down
    SafePtr<Entity>   m_pCoopArtery;           // HZM coop [gore phase A] attached pulsing artery jet (NULL = none)
    SafePtr<Entity>   m_pCoopArteryAttacker;   // HZM coop [gore phase A] who opened it - credited with the bleed-out kill
    int               m_iCoopArteryStage;      // HZM coop [gore phase A] 0 none, 1 strong, 2 mid, 3 weak, 4 bleed-out
    int               m_iCoopArteryDir;        // HZM coop [gore phase A] jet side: 0..3 = bone-local +Y/-Y/+Z/-Z
    int               m_iCoopArteryMod;        // HZM coop [gore phase A] means of death of the opening hit
    int               m_iCoopArteryTeam;       // [gore109 ally parity] his team when the artery opened (a recruit changes it)
    int               m_iCoopArteryLoc;        // HZM coop [gore phase A] hit location of the opening hit (the bleed-out dies of it)
    int               m_iCoopArteryGen;       // HZM coop [gore phase A] beat generation - stale queued beats are ignored
    qboolean          m_bCoopArteryDying;      // HZM coop [gore phase A] victim is dead: weak beats, then stop
    int               m_iCoopArteryNext;       // HZM coop [gore phase A] stage entered when this one ends
    int               m_iCoopArteryFlip;       // HZM coop [gore phase A] a/b anim toggle - one flip per heartbeat
    float             m_fCoopArteryStageEnd;   // HZM coop [gore phase A] level.time the current stage ends
    int               m_iCoopHeadScore;         // HZM coop [goreface] how much this head has taken (CoopGoreHeadHit)
    float             m_fCoopHeadSide;          // HZM coop [goreface] which side of the head took it: + his left, - his right, by points
    int               m_iCoopHeadShotFrame;     // HZM coop [goreface] a shotgun blast counts once
    float             m_fCoopLimbPool[12];      // HZM coop [dismember C1] per-joint damage pool (decays; a cut at coop_limbPool)
    float             m_fCoopLimbPoolTime[12];  // HZM coop [dismember C1] level.time the pool was last touched
    qboolean          m_bCoopLimbDying;        // HZM coop [dismember C1] the DYING state runs (coop_mod/dismember.scr::dying)
    qboolean          m_bCoopArteryScripted;   // HZM coop [dismember C1] a stump jet: its clock is the dying script's, it never kills
    int               m_iCoopLimbClass;        // [dismember-52] 0 bullet / shotgun, 1 grenade, 2 shell / rocket / artillery: launch scale
    int               m_iCoopShotFrame;        // [dismember-53] the frame of the last shotgun cut, and the limbs (bit per chain) it took
    int               m_iCoopShotChains;
    qboolean          m_bCoopLimbBlast;        // HZM coop [dismember C2] this cut came from a blast (pieces fly from m_vCoopLimbFrom)
    float             m_fCoopLimbPush;         // HZM coop [dismember C2] 0..1 how hard the pieces are thrown
    Vector            m_vCoopLimbFrom;         // HZM coop [dismember C2] blast centre or shooter: the pieces fly away from it
    qboolean          m_bCoopLimbFatal;        // HZM coop [dismember C1] this cut kills on the spot (direct hit / two limbs)
    SafePtr<Entity>   m_pCoopLimbDrip[2];      // HZM coop [dismember C1] stump drip emitters (budgeted)
    float             m_fCoopLimbBleedT;       // HZM coop [dismember C1] seconds this stump bleeds (artery T and the script's clock)
    bool              m_bForceDropHealth;
    bool              m_bForceDropWeapon;
    bool m_bCoopSidearmSwap;   // HZM coop - already swapped to a sidearm once (hand shot)

    bool m_bFootOnGround_Right;
    bool m_bFootOnGround_Left;
    //
    // Added in OPM
    //
    int iNextLandTime;

    CLASS_PROTOTYPE(Sentient);

    Sentient();
    virtual ~Sentient();
    virtual Vector EyePosition(void);

    virtual void   SetViewAngles(Vector angles);
    virtual void   SetTargetViewAngles(Vector angles);
    virtual Vector GetViewAngles(void);
    void           AddViewVariation(const Vector& vVariation);
    void           SetMinViewVariation(const Vector& vVariation);
    void           SetHolsteredByCode(bool holstered);
    bool           CanSee(Entity *ent, float fov, float vision_distance, bool bNoEnts) override;
    bool           CanSee(const Vector& org, float fov, float vision_distance, bool bNoEnts) override;
    virtual Vector GunPosition(void);
    virtual Vector GunTarget(bool bNoCollision = false, const vec3_t position = NULL, const vec3_t forward = NULL);
    void           ReloadWeapon(Event *ev);
    void           FireWeapon(Event *ev);
    bool           CoopAiRofFire(int number);       // HZM coop [real rof] an AI's anim 'fire' at the gun's real rate
    void           EventCoopAiRofShot(Event *ev);   // HZM coop [real rof] one queued round of that burst
    void           StopFireWeapon(Event *ev);
    void           ChargeWeapon(Event *ev);
    virtual void   EventForceLandmineMeasure(Event *ev);
    void           EventSetWeaponIdleState(Event *ev);
    void           EventPingForMines(Event *ev);
    void           ReleaseFireWeapon(Event *ev);
    void           ChangeWeapon(Weapon *weapon, weaponhand_t hand);
    Weapon        *GetActiveWeapon(weaponhand_t hand) const;
    Weapon        *WorstWeapon(Weapon *ignore = NULL, qboolean bGetItem = false, int iIgnoreClass = 0);
    Weapon        *BestWeapon(Weapon *ignore = NULL, qboolean bGetItem = false, int iIgnoreClass = 0);
    Weapon        *NextWeapon(Weapon *weapon);
    Weapon        *PreviousWeapon(Weapon *weapon);
    void           useWeapon(const char *weaponname, weaponhand_t hand = WEAPON_MAIN);
    void           useWeapon(Weapon *weapon, weaponhand_t hand = WEAPON_MAIN);
    void           EventUseWeapon(Event *ev);
    void           EventDeactivateWeapon(Event *ev);
    int            NumWeapons(void);
    int            AmmoCount(str ammo_type);
    int            MaxAmmoCount(str ammo_type);
    int            AmmoIndex(str ammo_type);
    int            UseAmmo(str ammo_type, int amount);
    void           GiveAmmo(str type, int amount, int max_amount = -1);
    Ammo          *FindAmmoByName(str name);
    Item          *giveItem(str itemname, int amount = 1);
    void           takeItem(const char *itemname);
    void           takeAmmoType(const char *ammoname);
    void           AddItem(Item *object);
    void           PruneStaleInventory(void); // HZM bug-924: heal stale/freed slots instead of skipping them
    void           RemoveItem(Item *object);
    void           RemoveWeapons(void);
    Weapon        *GetWeapon(int index);
    Item          *FindItemByClassName(const char *classname);
    Item          *FindItemByModelname(const char *modelname);
    Item          *FindItemByExternalName(const char *externalname);
    Item          *FindItem(const char *itemname);
    void           FreeInventory(void);
    void           EventFreeInventory(Event *ev);
    qboolean       HasItem(const char *itemname);
    qboolean       HasWeaponClass(int iWeaponClass);
    qboolean       HasPrimaryWeapon(void);
    qboolean       HasSecondaryWeapon(void);
    int            NumInventoryItems(void);
    Item          *NextItem(Item *item);
    Item          *PrevItem(Item *item);
    virtual void   DropInventoryItems(void);
    void           ListInventory(void);

    qboolean PowerupActive(void);

    void             setModel(const char *mdl);
    void             Archive(Archiver& arc) override;
    void             ArchivePersistantData(Archiver& arc);
    void             DoubleArmor(void);
    virtual qboolean DoGib(int meansofdeath, Entity *inflictor);
    void             JumpXY(Event *ev);
    void             MeleeAttackStart(Event *ev);
    void             MeleeAttackEnd(Event *ev);
    void             BlockStart(Event *ev);
    void             BlockEnd(Event *ev);
    void             StunStart(Event *ev);
    void             StunEnd(Event *ev);
    void             SetAttackBlocked(bool blocked);
    virtual void     ReceivedItem(Item *item);
    virtual void     RemovedItem(Item *item);
    virtual void     AmmoAmountChanged(Ammo *ammo, int inclip = 0);
    void             AmmoAmountInClipChanged(str ammo_type, int amount);

    void         SetMaxMouthAngle(Event *ev);
    void         TryLightOnFire(int meansofdeath, Entity *attacker);
    void         OnFire(Event *ev);
    void         StopOnFire(Event *ev);
    void         SpawnBloodyGibs(Event *ev);
    void         SetMaxGibs(Event *ev);
    virtual void GetStateAnims(Container<const char *> *c);
    void         SpawnEffect(str modelname, Vector pos);

    bool         IsNewActiveWeapon(void);
    Weapon      *GetNewActiveWeapon(void);
    weaponhand_t GetNewActiveWeaponHand(void);
    void         ClearNewActiveWeapon(void);
    void         SetNewActiveWeapon(Weapon *weapon, weaponhand_t hand);
    void         Holster(qboolean putaway);
    void         SafeHolster(qboolean putaway);
    void         ActivateNewWeapon(void);
    void         UpdateCoopHolsteredWeapons(void); // HZM coop - weapons-on-back persistence
    void         ActivateNewWeapon(Event *ev);
    void         UpdateWeapons(void);
    VehicleTank *GetVehicleTank(void);
    void         UpdateFootsteps(void);
    qboolean     AIDontFace() const override;
    void         PutawayWeapon(Event *ev);
    void         WeaponCommand(Event *ev);
    //
    // Squad stuff
    //
    void AssertValidSquad();
    bool IsTeamMate(Sentient *pOther);
    void JoinNearbySquads(float fJoinRadius = 1024.0f);
    void MergeWithSquad(Sentient *pFriendly);
    void DisbandSquadMate(Sentient *pExFriendly);
    bool IsSquadMate(Sentient *pFriendly);

    virtual bool IsDisabled() const; // Added in 2.30

    Vehicle *GetVehicle() const;
    void     SetVehicle(Vehicle *pVehicle);

    TurretGun *GetTurret() const;
    void       SetTurret(TurretGun *pTurret);

    Entity *GetLadder() const; // Added in OPM

    //
    // Custom openmohaa stuff
    //
    void GetActiveWeap(Event *ev);
    void CoopHasItem(Event *ev); // HZM coop bug-2027: non-perturbing inventory query
    void GetNewActiveWeaponOld(Event *ev);
    void GetNewActiveWeapon(Event *ev);
    void GetNewActiveWeaponHand(Event *ev);
    void EventClientLanding(Event *ev);

    void FootstepMain(trace_t *trace, int iRunning, int iEquipment);
    void Footstep(const char *szTagName, int iRunning, int iEquipment);
    void LandingSound(float volume, int iEquipment);

    const Container<int>&    getInventory() const;
    const Container<Ammo *>& getAmmoInventory() const;
};

typedef SafePtr<Sentient> SentientPtr;

extern Container<Sentient *> SentientList;

// [dismember-66] a blood trace that landed on a nodraw clip slab under the DRAWN terrain is moved up onto it
void G_CoopDrawnFloor(trace_t& tr);
