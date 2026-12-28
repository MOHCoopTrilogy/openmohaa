/*
===========================================================================
Copyright (C) 2024 the OpenMoHAA team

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
// player.h: Class definition of the player.

#pragma once

#include "g_local.h"
#include "vector.h"
#include "entity.h"
#include "weapon.h"
#include "sentient.h"
#include "navigate.h"
#include "misc.h"
#include "bspline.h"
#include "camera.h"
#include "specialfx.h"
#include "characterstate.h"
#include "actor.h"
#include "vehicle.h"
#include "dm_manager.h"
#include "scriptdelegate.h"

extern Event EV_Player_EndLevel;
extern Event EV_Player_GiveCheat;
extern Event EV_Player_GodCheat;
extern Event EV_Player_NoTargetCheat;
extern Event EV_Player_NoClipCheat;
extern Event EV_Player_GameVersion;
extern Event EV_Player_CoopProf;   // HZM: client -> server profile mirror chunk
extern Event EV_Player_Fov;
extern Event EV_Player_WhatIs;
extern Event EV_Player_Respawn;
extern Event EV_Player_WatchActor;
extern Event EV_Player_StopWatchingActor;
extern Event EV_Player_DoStats;
extern Event EV_Player_EnterIntermission;
extern Event EV_GetViewangles;
extern Event EV_SetViewangles;
extern Event EV_Player_AutoJoinDMTeam;
extern Event EV_Player_JoinDMTeam;
extern Event EV_Player_Respawn;
extern Event EV_Player_PrimaryDMWeapon;
extern Event EV_Player_StuffText;

enum painDirection_t {
    PAIN_NONE,
    PAIN_FRONT,
    PAIN_LEFT,
    PAIN_RIGHT,
    PAIN_REAR
};

typedef enum {
    ANIMSLOT_PAIN     = 4,
    ANIMSLOT_TESTANIM = 7
} playerAnimSlot_t;

typedef enum {
    PVT_NONE_SET,
    PVT_ALLIED_START,
    PVT_ALLIED_AIRBORNE,
    PVT_ALLIED_MANON,
    PVT_ALLIED_SAS,
    PVT_ALLIED_PILOT,
    PVT_ALLIED_ARMY,
    PVT_ALLIED_RANGER,
    PVT_ALLIED_AMERICAN,
    PVT_ALLIED_BRITISH,
    PVT_ALLIED_RUSSIAN,
    PVT_ALLIED_END,
    PVT_AXIS_START,
    PVT_AXIS_AXIS1,
    PVT_AXIS_GERMAN = PVT_AXIS_AXIS1,
    PVT_AXIS_AXIS2,
    PVT_AXIS_ITALIAN = PVT_AXIS_AXIS2,
    PVT_AXIS_AXIS3,
    PVT_AXIS_AXIS4,
    PVT_AXIS_AXIS5,
    PVT_AXIS_END
} voicetype_t;

typedef enum jailstate_e {
    JAILSTATE_NONE,
    JAILSTATE_ESCAPE,
    JAILSTATE_ASSIST_ESCAPE
} jailstate_t;

typedef enum nationality_e {
    NA_NONE,
    NA_AMERICAN,
    NA_BRITISH,
    NA_RUSSIAN,
    NA_GERMAN,
    NA_ITALIAN
} nationality_t;

typedef void (Player::*movecontrolfunc_t)(void);

typedef struct vma_s {
    str   name;
    float speed;
} vma_t;

#define MAX_SPEED_MULTIPLIERS 4
#define MAX_ANIM_SLOT         16
#define MAX_TRAILS            2

class Player : public Sentient
{
    friend class Camera;
    friend class Vehicle;
    friend class TurretGun;
    friend class VehicleTurretGun;

private:
    static Condition<Player> m_conditions[];
    static movecontrolfunc_t MoveStartFuncs[];

    StateMap *statemap_Legs;
    StateMap *statemap_Torso;

    State *currentState_Legs;
    State *currentState_Torso;

    str   last_torso_anim_name;
    str   last_leg_anim_name;
    str   partAnim[2];
    int   m_iPartSlot[2];
    float m_fPartBlends[2];
    str   partOldAnim[2];
    float partBlendMult[2];
    str   m_sPainAnim;
    float m_fPainBlend;

    bool                     animdone_Legs;
    bool                     animdone_Torso;
    bool                     animdone_Pain;
    Container<Conditional *> legs_conditionals;
    Container<Conditional *> torso_conditionals;
    Conditional             *m_pLegsPainCond;
    Conditional             *m_pTorsoPainCond;

    float m_fLastDeltaTime;

    movecontrol_t movecontrol;
    int           m_iMovePosFlags;
    int           last_camera_type;

    Vector oldvelocity;
    Vector old_v_angle;
    Vector oldorigin;
    float  animspeed;
    float  airspeed;
    Vector m_vPushVelocity;

    // blend
    float    blend[4];
    float    fov;
    float    selectedfov;
    qboolean m_iInZoomMode;

    // aiming direction
    Vector v_angle;

    int buttons;
    int new_buttons;
    int server_new_buttons;
    float m_fCoopSpecFireTime; // [bug-14067] when a spectator last pressed Fire (Player::EventGetPrimaryFireHeld)

    float respawn_time;
    // HZM coop - Hardcore respawn waves (user 2026-09-25): a dead player respawns on the next shared 20s wave, never
    // sooner than 5s. 0 = no hold. Seeded in the constructor (player memory is not zeroed); not archived.
    float m_fCoopWaveAt;
    int   m_iCoopWaveShown;
    int   last_attack_button;

    // damage blend
    float  damage_blood;
    float  damage_alpha;
    Vector damage_blend;
    Vector damage_from;
    Vector damage_angles;
    float  damage_count;
    float  damage_yaw;
    float  next_painsound_time;
    str    waitForState;

    SafePtr<Camera> camera;
    SafePtr<Camera> actor_camera;
    SimpleActorPtr  actor_to_watch;

    qboolean actor_camera_right;
    qboolean starting_actor_camera_right;

    // music stuff
    int   music_current_mood;
    int   music_fallback_mood;
    float music_current_volume;
    float music_saved_volume;
    float music_volume_fade_time;

    int   reverb_type;
    float reverb_level;

    qboolean        gibbed;
    float           pain;
    painDirection_t pain_dir;
    meansOfDeath_t  pain_type;
    int             pain_location;
    bool            take_pain;
    int             nextpaintime;
    float           m_fMineDist;
    float           m_fMineCheckTime;
    str             m_sDmPrimary;
    bool            m_bIsInJail;
    bool            knockdown;

    bool   canfall;
    bool   falling;
    int    feetfalling;
    Vector falldir;

    bool mediumimpact;
    bool hardimpact;

    qboolean music_forced;

    usercmd_t  last_ucmd;

    // HZM coop [user 2026-08-17] - SERVER-SIDE breath-hold budget. The client already runs this
    // state machine in cg_view.c to steady the ADS sway; this mirror exists so the ACCURACY bonus
    // in Weapon::Fire expires at the same moment the sway comes back, instead of lasting as long
    // as the key is held. Same cvars and same rules as the client so the two stay aligned.
    int        m_iCoopBreathRemainMs;   // ms of breath left (-1 = uninitialised)
    int        m_iCoopBreathCooldownMs; // level.time*1000 when the recharge ends (0 = not recharging)
    int        m_iCoopBreathLastMs;     // last update stamp, for dt
    qboolean   m_bCoopBreathSteady;     // is breath actively steadying THIS frame
    usereyes_t last_eyeinfo;

    // movement variables
    float  animheight;
    Vector yaw_forward;
    Vector yaw_left;

    SafePtr<Entity> atobject;
    float           atobject_dist;
    Vector          atobject_dir;

    SafePtr<Entity> toucheduseanim;
    int             useanim_numloops;
    SafePtr<Entity> useitem_in_use;

    float move_left_vel;
    float move_right_vel;
    float move_backward_vel;
    float move_forward_vel;
    float move_up_vel;
    float move_down_vel;
    int   moveresult;

    float damage_multiplier;

    //
    // Talking
    //
    voicetype_t m_voiceType;
    float       m_fTalkTime;

    int num_deaths;
    int num_kills;
    int num_won_matches;
    int num_lost_matches;
    int num_team_kills;
    int m_iLastNumTeamKills;

    bool m_bTempSpectator;
    bool m_bSpectator;
    bool m_bSpectatorSwitching;
    bool m_bAllowFighting;
    bool m_bReady;
    int  m_iPlayerSpectating;

    teamtype_t             dm_team;
    class SafePtr<DM_Team> current_team;
    float                  m_fTeamSelectTime;
    class PlayerStart     *m_pLastSpawnpoint;

    //
    // Vote
    ///
    bool  voted;
    int   votecount;
    float m_fLastVoteTime;
    float m_fNextVoteOptionTime;

    float           m_fWeapSelectTime;
    float           fAttackerDispTime;
    SafePtr<Entity> pAttackerDistPointer;

    int         m_iInfoClient;
    int         m_iInfoClientHealth;
    // HZM coop [objpos 2026-12-15] a compass target of this player's own (coop_objpos), over the level's objective location
    Vector      m_vHzmObjPos;
    qboolean    m_bHzmObjPos;
    float       m_fInfoClientTime;
    bool        m_bDeathSpectator;
    jailstate_t m_jailstate;

#ifdef OPM_FEATURES
    bool m_bShowingHint;
#endif

public:
    MulticastDelegate<void(const str& text)> delegate_stufftext;
    MulticastDelegate<void()>                delegate_spawned;

    static ScriptDelegate scriptDelegate_connected;
    static ScriptDelegate scriptDelegate_disconnecting;
    static ScriptDelegate scriptDelegate_spawned;
    static ScriptDelegate scriptDelegate_damage;
    static ScriptDelegate scriptDelegate_kill;
    static ScriptDelegate scriptDelegate_textMessage;

public:
    int m_iNumObjectives;
    int m_iObjectivesCompleted;

    str m_sPerferredWeaponOverride;

    float  m_fHealRate;
    float  m_fRecoilTarget;   // HZM coop - accumulated view-recoil pitch (deg) from firing, decays to 0
    float  m_fRecoilApplied;  // HZM coop - recoil pitch currently folded into delta_angles (for recovery)
    Vector m_vViewPos;
    Vector m_vViewAng;
    Vector mvTrail[MAX_TRAILS];
    Vector mvTrailEyes[MAX_TRAILS];
    int    mCurTrailOrigin;
    int    mLastTrailTime;
    int    m_iNumHitsTaken;
    int    m_iNumEnemiesKilled;
    int    m_iNumObjectsDestroyed;
    int    m_iNumShotsFired;
    int    m_iNumHits;
    int    m_iNumHeadShots;
    int    m_iNumTorsoShots;
    int    m_iNumLeftLegShots;
    int    m_iNumRightLegShots;
    int    m_iNumGroinShots;
    int    m_iNumLeftArmShots;
    int    m_iNumRightArmShots;

    float m_fLastSprintTime;
    // HZM coop - SPRINT stamina (seconds of sprint remaining). Drains while sprinting, regens otherwise.
    // m_bCoopSprinting = the per-frame "is actually sprinting right now" flag (set in ClientMove).
    float m_fCoopStamina;
    // HZM coop [user 2026-08-25] SERVER-SIDE STRESS. cgame already computes a stress scalar
    // (CG_FeelStressAdvance) but it is explicitly cosmetic-only and CANNOT be used for gameplay: its
    // stamina term is a client re-simulation the code itself documents as 'known to diverge', and a
    // client number must never decide where a bullet goes. This is the authoritative mirror.
    float m_fCoopStressSupp;  // near-miss suppression 0..1, spiked by BulletAttack, decays
    float m_fCoopStress;      // eased composite 0..1
    int   m_iCoopReloadVar;   // HZM coop [stress reload] the reload variant picked at the torso state entry: 0 calm, 1 stress, 2 mishap
    int   m_iCoopSuppHits;    // near-miss events since the last probe print
    bool  m_bCoopSprinting;
    bool  m_bCoopCrouchSprint;   // [crouch sprint 2026-12-25] sprinting while already crouched (set in TickSprint)
    bool  m_bCoopSprintUpright;  // upright sprint with the crouch key up when he last stood on the ground: a press now is a slide
    bool  m_bCoopSlideArm;       // the crouch key went down out of an upright sprint and is still held
    // HZM coop [bug-3372] EXHAUSTION LATCH: set the moment the pool hits 0, cleared only once it has
    // refilled to coop_sprintReArm AND the sprint key has been released since - so an empty pool ends the
    // sprint state (3P SPRINT_FORWARD, 1P gun-lower) instead of flapping at 0 while Shift is held.
    bool  m_bCoopSprintSpent;
    bool  m_bCoopSprintSpentRel; // sprint key seen released since the latch was set
    float m_fCoopSprintProbeTime; // SPRINTPROBE rate limiter (coop_sprintProbe)
    float m_fCoopSprintLast;      // TickSprint elapsed-time stamp (it runs per usercmd - TRAPS, first entry)
    // HZM coop [user 2026-08-24] SPRINT-TO-SLIDE. Modelled on the sprint above, which is a pure
    // ps.speed change - no bbox surgery, so it cannot wedge the player in geometry. The duck is
    // the ENGINE's own, because holding crouch is what triggers the slide in the first place.
    // HZM coop [user 2026-08-24] QUICK GRENADE - bind g "+coopnade".
    // Throw without hand-selecting the grenade; hold to charge (further) and cook (shorter fuse).
    // Rides the engine's OWN charge mechanic (Sentient::ChargeWeapon / ReleaseFireWeapon ->
    // Weapon::ReleaseFire -> charge_fraction), so distance, the overcook warning and blowing up in
    // your hand are all stock behaviour. This adds only the select-throw-restore sequencing.
    int   m_iCoopNadeState;  // 0 idle, 1 selecting, 2 charging, 3 thrown/restoring
    bool  m_bCoopNadeHeld;   // is the key still physically down
    float m_fCoopNadeT0;     // level.time the request began - timeout guard
    float m_fCoopNadeThrow;  // level.time the throw fired, for the restore delay
    // HZM coop [user 2026-09-04] QUICK-DRAW SIDEARM - bind h "+coopsidearm".
    // Hold to shove the long gun onto the left-hand tag and draw the pistol in ~0.25 s, fire one
    // clip, then pay for it: the primary comes back with a charged return delay and still needs
    // the reload you skipped. A panic button, not a DPS increase.
    //
    // THE SLOT INVERSION IS THE DESIGN. The PISTOL goes in WEAPON_MAIN and the long gun is PARKED
    // in WEAPON_OFFHAND (attachToTag_offhand = "tag_weapon_left", weapon.cpp:1140). It has to be
    // that way round: player.cpp:9018 reads GetActiveWeapon(WEAPON_MAIN) ONCE and drives
    // activeItems[1] (the first-person arm prefix), STAT_EQUIPPED_WEAPON, STAT_AMMO, STAT_CLIPAMMO
    // and STAT_CROSSHAIR (:9186) off it - so "the crosshair would need to respect the handgun"
    // costs no code at all, and would be unfixable the other way round.
    //
    // NOT ARCHIVED, on purpose. The recovery point is the ungated stranded-slot sweep at the top
    // of TickCoopSidearm, which runs AFTER Sentient::Archive has restored the slots and therefore
    // cannot lose the ordering race a Player::Init hook would.
    bool            m_bCoopQDrawActive;
    bool            m_bCoopQDrawHeld;
    float           m_fCoopQDrawT0;
    float           m_fCoopQDrawCool;   // level.time before which re-entry is refused
    SafePtr<Weapon> m_pCoopQDrawPrimary;
    SafePtr<Weapon> m_pCoopQDrawPistol;
    // Change-only publish latch for coop_qdrawOn, seeded to -1 so the first frame always sends.
    // The CLIENT cannot see activeWeaponList, so the cgame ADS guard and the handling foley have no
    // other way to know a draw is up - and without it that guard would have to key on the weapon
    // TAG, which is not inert (tag_weapon_left carries the player's own rifle through every reload
    // and every bolt cycle). Same wire and same shape as m_iCoopBraceMountedSent (player.cpp:15194).
    int             m_iCoopQDrawSent;
    // HZM coop [user 2026-08-24] HEAD TRACKING + TORSO COUNTER-ROTATION.
    // Both ride bone controllers the player ALREADY registers but never drives
    // (player.cpp SetControllerTag HEAD_TAG/TORSO_TAG) - so neither costs a slot, which matters
    // because NUM_BONE_CONTROLLERS is 5, hardcoded, and four are already claimed (bug-2013).
    // HZM coop [user 2026-08-24] PRONE. Hold crouch to go prone.
    // The ENGINE only owns the decision and the guards; the statemap owns height, pose and
    // moveposflags, because that is the MOHAA architecture - `height prone` and
    // `moveposflags prone` are statemap COMMANDS, and the .st reaches them via the COOP_PRONE
    // condition registered below.
    bool  m_bCoopProne;        // is prone right now
    bool  m_bCoopCrawlNoFire;  // crawling fast enough that firing is stripped (hysteresis latch)
    // HZM coop [user 2026-08-26] MP3-style prone fluidity (P1): body yaw EASES toward view yaw
    // instead of snapping, and the legs play the shipped turn anims while it catches up.
    float m_fCoopProneBodyYaw; // eased body yaw while prone (synced to angles[YAW] when not prone)
    int   m_iCoopProneTurnDir; // +1 turning left, -1 turning right, 0 settled (25/5 deg hysteresis)
    float m_fCoopProneRollEnd; // level.time the evasive roll window closes (0 = not rolling)
    int   m_iCoopProneRollDir; // +1 rolling left, -1 rolling right
    int   m_iCoopProneLeanPrev; // last frame's lean-button bits, for edge detection
    // HZM coop [user 2026-08-26] P2 - ROLL ONTO YOUR BACK. Aiming into the rear hemisphere while
    // ADS is held flips you supine; aim returning toward your feet flips you back.
    bool  m_bCoopSupine;       // lying on back (real state; coop_supineTest still forces the pose)
    float m_fCoopSupineFlip;   // level.time the flip transition window closes
    int   m_iCoopSupineFlipDir;// +1 flipping over the left shoulder, -1 the right
    bool  m_bCoopDiedSupine;   // died lying on the back - routes KILLED_SUPINE (spec A8)
    float m_fCoopProneExitAt;  // crouch-press exit from supine defers the stand until this time (A5)
    float m_fCoopProneYawTarget;// this frame's eased-yaw target (view, or view+180 supine) - A3
    // HZM coop [user 2026-08-27] GUN BRACING - the gun is physically supported by geometry
    // (corner lean, crate/sill/sandbag, cover peek). Envelope, not a bool: the ~0.2s ramp IS
    // the feel of the weapon settling onto the surface.
    float m_fCoopBrace;       // 0..1 eased support envelope (server truth; mirrored to cgame)
    float m_fCoopBraceDwell;  // seconds of continuous eligibility (enter dwell)
    float m_fCoopBraceHold;   // level.time until which a lost support still counts (exit grace)
    int   m_iCoopBraceSent;   // last published 0-100, change-only stufftext
    int    m_iCoopBraceMountedSent;  // change-only publish of the BINARY mount state (bug: ADS lag)
    int    m_iCoopDaylightSent;      // change-only publish of the time-of-day grade scalar
    float  m_fCoopHitMarkNext;       // hit-marker throttle: collapses a shotgun's pellets into one
    int    m_iCoopHsCueSent;         // headshot cue counter, published to THIS client only
    bool  m_bCoopBraceStill;  // stillness hysteresis latch (20 in / 35 out)
    bool  m_bCoopBraceAvail;  // a support surface is there RIGHT NOW - drives the mount prompt
    bool  m_bCoopBraceMounted;// player COMMITTED with Use. Only this drives the effects.
    int   m_iCoopBraceAvailSent; // last published prompt state, change-only
    bool  m_bCoopBraceUsePrev;   // Use edge tracker (toggle on press, not on hold)
    // HZM coop [user 2026-10-05] USE-TO-LOOT (TickCoopLoot). Constructor-seeded, not archived.
    SafePtr<Entity> m_pCoopLootTarget; // what the crosshair is on: a dropped enemy gun or an enemy body
    int    m_iCoopLootKind;       // 0 none, 1 gun not owned, 2 gun owned, 3 owned + ammo full, 4 not owned + full, 5 body
    float  m_fCoopLootScanTime;   // level.time of the last target selection (once per server frame)
    bool   m_bCoopLootUsePrev;    // Use last frame, after the 150 ms release grace
    float  m_fCoopLootLastHeld;   // level.time the key was last really down
    bool   m_bCoopLootHeld;       // this press belongs to loot: Use is stripped until the key is released
    bool   m_bCoopLootDone;       // ...and it has already acted or been cancelled
    SafePtr<Entity> m_pCoopLootHoldEnt; // the target the press started on
    float  m_fCoopLootPressTime;  // when it started
    float  m_fCoopLootSeenTime;   // when that target was last the selected one (0.25 s loss grace)
    Vector m_vCoopLootStart;      // body search: where the player stood ...
    float  m_fCoopLootStartHealth;// ... and the health they had (any damage cancels)
    int    m_iCoopLootTSent;      // last published coop_lootT / coop_lootH, change-only
    int    m_iCoopLootHSent;
    float  m_fCoopLootProbeNext;  // coop_lootProbe: once-a-second target line
    float  m_fCoopLootFakeUntil;  // coop_lootProbe: the harness holds Use for this player until then
    bool  m_bCoopProneKeyBlock;  // crouch must be released before it can arm prone again
    float  m_fCoopReadyUpAt;     // trigger is dead until this time - the sprint-out ready-up
    int    m_iCoopGunHeftSent;   // change-only publish of the active weapon's handling weight
    float  m_fCoopStaminaHold;   // level.time until which stamina will not refill
    bool   m_bCoopJumpPrev;      // jump edge tracker for the stamina cost
    Vector m_vCoopRecoilOwed;    // recoil applied and not yet handed back
    float  m_fCoopRecoilRecenter;// the firing weapon's authored recentre speed
    float  m_fCoopRecoilLast;    // level.time of the last recovery step (ClientThink is per-usercmd)
    float  m_fCoopStressLast;    // ditto for the stress envelope
    float  m_fCoopBraceLast;     // ditto for the brace envelope
    float  m_fCoopRecoilMinDecay;// the authored decay floor - the cgame defaults it to 12 deg/s
    float  m_fCoopRecoilMaxDecay;// and its ceiling, 25 deg/s
    // HZM coop [recoil] the per-gun recoil PATTERN (coop_recoilPattern 1, Weapon::CoopApplyPatternKick)
    float  m_fCoopRecoilHeat;    // shot index into the pattern; decays after the trigger is released
    float  m_fCoopRecoilShotT;   // level.time of the last patterned shot
    float  m_fCoopRecoilHold;    // level.time until which recovery waits (the burst is still running)
    float  m_fCoopRecoilRet;     // the patterned gun's recovered fraction (replaces coop_recoilRecover)
    bool   m_bCoopRecoilPat;     // the owed recoil came from a pattern: pull-down compensation is live
    int    m_iCoopRecoilPatSent; // change-only publish of coop_recoilPatOn (the cgame's camera-kick trim)
    float  m_fCoopRecoilPatSentT;// level.time of the next refresh of that publish
    Vector m_vCoopRecoilViewLast;// view angles as the recoil code last left them - the delta is the player's own pull
    const void *m_pCoopRecoilPatRow; // which pattern row the heat belongs to (a weapon swap restarts it)
    float m_fCoopBraceRest;      // distance to the support surface - where the weapon rests
    int   m_iCoopBraceRestSent;  // change-only publish of the above
    float m_fCoopBraceTop;       // [v1.10.53] height of the support's top above the feet (0 = no top: side / lean brace)
    int   m_iCoopBraceTopSent;   // change-only publish of the above
    float m_fCoopBraceYaw;       // aim yaw latched at mount - the centre of the pivot arc
    int   m_iCoopBraceYawSent;   // last published arc centre, change-only
    bool  m_bCoopSupineArmsOn;  // ARMS/PELVIS controllers currently re-pointed at the clavicles
    float m_fCoopSupineRefYaw; // belly facing latched at flip time - the supine exit reference
    str   m_sCoopHiddenTorso;  // torso anim currently weight-hidden - covers its crossblend-out tail (pass2)
    bool  m_bCoopProneWant;    // hold satisfied - the statemap may enter prone
    float m_fCoopCrouchHeld;   // level.time the crouch key went down (0 = not held)
    float m_fCoopCrouchUp;     // level.time the key was first seen UP (jitter grace, 0 = down)
    float m_fCoopProneEnter;   // level.time prone began - blocks an instant re-toggle
    // HZM coop [bug-3560] a prone request is never refused silently (Player::CoopProneSay), a crouch
    // press made while already crouched is held back from the statemap until it is known to be a tap
    // or a prone hold (Player::CoopCrouchSignal), and a prone flag the body never followed is dropped
    float m_fCoopProneAskT;      // level.time the crouch key went down in a state that blocks prone (0 = up)
    float m_fCoopProneReqT;      // level.time this press's hold matured (0 = not yet)
    int   m_iCoopProneWhySaid;   // refusal reason already reported for this press (0 = none)
    bool  m_bCoopProneCueSaid;   // the player has had his one on-screen cue for this press
    float m_fCoopProneUnconfT;   // level.time m_bCoopProne was first seen without the prone hull (0 = confirmed)
    bool  m_bCoopCrouchRawPrev;  // the crouch key last think (edge detection)
    bool  m_bCoopCrouchDefer;    // this press began crouched: withheld from the statemap while it may become prone
    bool  m_bCoopCrouchEat;      // this press was spent getting up from prone: the statemap never sees it
    float m_fCoopCrouchPulseEnd; // a withheld press released early is shown to the statemap until this time
    float m_fCoopHeadYaw;    // current head yaw offset, degrees, eased
    float m_fCoopHeadPitch;  // current head pitch offset
    float m_fCoopTorsoLag;   // current torso yaw lag, degrees
    float m_fCoopPrevViewYaw;
    float m_fCoopSlideEnd;  // level.time the slide ends (0 = not sliding)
    float m_fCoopSlideNext; // earliest level.time a new slide may begin (anti-spam cooldown)
    bool  m_bCoopSliding;   // per-frame 'is sliding right now', read by the ClientMove speed chain
    // HZM coop [user 2026-08-02] - LOW-HEALTH LIMP (bug-1291). m_bCoopLimping is the per-frame "is
    // limping right now" flag, set in TickLimp and read by BOTH the COOP_LIMPING statemap conditional
    // (3P body) and the ClientMove speed clamp. m_iCoopLimpSent is the last coop_limpView value
    // stuffed to the OWNING client (-1 = never sent) so the camera limp is driven by the SERVER's
    // decision rather than each client recomputing a threshold - same channel dbno.scr uses for
    // coop_dbnoView, and the reason a server admin turning coop_limp off actually turns it off
    // everywhere instead of only on the body.
    bool  m_bCoopLimping;
    bool  m_bCoopWounded; // HZM coop - bug-1324: health-fraction test WITHOUT the ground term; gates sprint
    int   m_iCoopLimpSent;
    // HZM coop - VAULT: a monotonically increasing counter, stuffed to the owning client as
    // coop_vaultView on every successful vault. A COUNTER rather than a 0/1 flag because the vault
    // is an INSTANT - a single-frame velocity assignment with no server-side duration - so there is
    // no "off" state to send. cgame edge-detects the change and owns the envelope, which means one
    // reliable command per vault instead of two, and no risk of a stuck "on".
    int   m_iCoopVaultSent;
    // HZM coop - client is in the 3P over-the-shoulder AIM stage (a pure client concept: cg_adsStage
    // cvar + camera envelopes), mirrored to the server via the u_shoulderaim userinfo key so the
    // aimed-walk slowdown applies ONLY to the shoulder stage (FP irons keep normal ADS speed).
    bool  m_bCoopShoulderAim;
    bool  m_bCoopView3p; // HZM coop - client renders third person (u_view3p userinfo mirror; manned-turret world-gun visibility)
    bool  m_bCoopGearLoop; // HZM coop - gear-rattle loop currently playing (follows sprint state)
    // HZM coop - seconds of CONTINUOUS sprinting so far (accumulates while sprinting, resets to 0 the moment
    // sprint stops). On the stop transition, if it reached coop_sprintBreathTime we play an out-of-breath pant.
    float m_fCoopSprintDur;
    // HZM coop - TAKE COVER [214]. Script requests the pose via the coop_setcover event (bind ->
    // name-append bus 26 -> coop_mod/takecover.scr); TickCoopCover() validates it per frame with
    // world traces (standing back-to-wall / crouched low-front) and feeds the results to the
    // COOP_COVER / COOP_COVER_LOW / COOP_BLINDFIRE statemap conditions. The engine - not the
    // statemap or script - is the single authority for dropping out (movement, jump, death,
    // mount, geometry gone), so the .st "!" exits restore the default states cleanly.
    // HZM coop [user 08-02]: DBNO state published to the engine so turret/vehicle mount can
    // refuse a downed player. Mirrors the coop_setcover setter directly below.
    bool  m_bCoopDbno;
    bool  m_bCoopReviveSafe;     // [getup 2026-12-25] no damage while he gets up
    int   m_iCoopReviveSafeWas;  // what takedamage is afterwards
    bool  m_bCoopDbnoHelped;     // [downed 2026-12-25] he is being revived (coop_setdbno 2): stays / turns on his back
    bool  m_bCoopDbnoOneByOne;   // downed and loading a revolver round by round: that is done on the back
    float m_fCoopDbnoArmT;       // pistol up until this time: fire, aim or a reload while downed
    float m_fCoopDbnoPitch;      // eased share of the view pitch his spine takes while downed
    // HZM coop [user 2026-10-05] BLEED-OUT RING: the script's countdown, published on the player's own
    // entityState (beam_entnum, unused on ET_PLAYER) so the downed player AND teammates can draw it. See
    // Player::TickCoopBleed for the packing and the self-expiring lease.
    float m_fCoopBleedLeft;
    float m_fCoopBleedTotal;
    float m_fCoopBleedStamp;
    bool  m_bCoopBleedPaused;
    bool  m_bCoopBleedBcast;
    int   m_iCoopBleedFlare;
    bool  m_bCoopCoverRequested; // player asked for cover (toggled by coop_setcover)
    bool  m_bCoopCoverWall;      // requested + standing back-to-wall pose valid this frame
    bool  m_bCoopCoverLow;       // requested + crouched low-cover pose valid this frame
    bool  m_bCoopBlindfire;      // covered + fire held + blindfire-capable weapon this frame
    int   m_iCoopCoverSent;      // HZM coop - last coop_coverView value sent (change-only)
    int   m_iCoopBfButtons;      // HZM coop - last frame's buttons, for semi-auto blindfire edges
    bool  m_bCoopBfShotDone;     // HZM coop - a semi-auto blindfire round already went out this press
    // [cover v3.2, user 2026-11-02] POSE-GATED BLIND FIRE: a "fire" frame that comes before the muzzle is round
    // the corner / over the top is HELD and released by TickCoopCover the moment the barrel clears
    bool      m_bCoopBfPending;
    int       m_iCoopBfPendNum;
    firemode_t m_eCoopBfPendMode;
    float     m_fCoopBfPendT;
    float     m_fCoopBfEdgeT;       // semi-auto press edge (held until the fire pose starts)
    float     m_fCoopBfPoseT;       // when the blind-fire pose (legs COVER_*_FIRE) was entered
    float     m_fCoopBfClearAt;     // [coverlook] legs anim time the barrel first cleared in this fire clip (-1 = not yet)
    int       m_iCoopBfPoseShots;   // [coverlook] rounds fired since the pose was entered
    int       m_iCoopCoverThrow;    // [coverlook2] 1 = a cover throw pose is pending (COOP_COVER_THROW), 0 = none
    int       m_iCoopThrowKind;     // [coverlook2] 1 = ReleaseFireWeapon (grenade in hand), 2 = CoopDirectThrow
    float     m_fCoopThrowT0;       // [coverlook2] level.time the throw was asked for
    float     m_fCoopThrowPeak;     // [coverlook2] best hand "out past the cover" metric so far
    float     m_fCoopThrowMin;      // [coverlook2] lowest metric so far (the wind-up)
    Vector    m_vCoopThrowHand;     // [coverlook2] the hand at the release frame (CoopCoverThrowSolve's origin)
    bool      m_bCoopThrowHandOk;   // [coverlook2] m_vCoopThrowHand is the origin for the throw being released now
    int       m_iCoopThrowBtn;      // [coverlook2] last buttons seen by the grenade-in-hand fire edge
    bool      m_bCoopBfLogged;      // the first-shot probe line for this pose went out
    bool   m_bCoopNavRec;        // HZM coop - nav node recording active
    Vector m_vCoopNavLast;       // last node dropped
    int    m_iCoopNavCount;
    Vector m_vCoopCoverNormal;   // anchored cover OUT normal (wall: away from wall; low: back at player) [215]
    // [user 2026-08-22] 1 = opening LEFT, -1 = RIGHT, **0 = NONE/unknown**. The 0 is the whole
    // point: before Phase 1 this had no unknown value, initialised to 1, and its only writers sat
    // inside the disabled wall-cover block - so it read "opening LEFT" forever and any consumer
    // that trusted it aimed into the wall (bug-2028, the never-closed half of bug-305).
    int    m_iCoopCoverSide;
    float  m_fCoopCoverEdge;     // measured distance to the committed side's edge, 0 = none
    int    m_iCoopCoverSideWant; // solver output, before hysteresis
    float  m_fCoopCoverSideDwell;// seconds the solver has wanted Want instead of the committed side
    float  m_fCoopCoverLastYaw;  // for the "still swinging the mouse" reset
    int    m_iCoopCoverSideSent; // last side published to this client (change-only stufftext)
    bool   m_bCoopCoverPeek;     // RMB peek-aim from cover (real aiming, cover held) [215]
    // HZM coop [user 2026-11-01] cover v3 (TickCoopCover / CoopCoverBodyYaw / bg_pmove PM_CoopCoverMove)
    bool   m_bCoopCoverAutoReq;   // the live request came from auto-cover, not the key
    int    m_iCoopCoverSideW;     // open side in WORLD frame from the pmove pack (+1 = +T, wall-left)
    int    m_iCoopCoverMoveDir;   // body-relative slide: 1 left, -1 right, 0 still (statemap move states)
    Vector m_vCoopCoverAutoWish;  // last non-zero move direction (auto wall cover = walked INTO it)
    float  m_fCoopCoverAutoWishT; // ...and when
    float  m_fCoopCoverBodyYaw;   // eased body yaw while covered / handing back after
    bool   m_bCoopCoverYawOn;
    int    m_iCoopCoverDbg;
    float  m_fCoopCoverX;
    SafePtr<Weapon> m_pCoopBfOffhand;  // cover v3: the weapon moved to the left hand for right-corner blind fire
    float  m_fCoopBfOffhandUntil;
    float  m_fCoopCoverVaultT;
    float  m_fCoopCoverExitUntil; // cover v3.2: the step-away pack (COOPCOVER_TYPE_EXIT) expires
    float  m_fCoopCoverLeanW;          // cover v3.2: eased -1..1 lean toward the open edge (body frame, +1 = left)         // cover v3.2: jump pressed in LOW cover at this time = vault over it
    float m_fCoopLeanCheek; // [bug-14861] 0..1, aiming while leaning to the right
    Vector m_vCoopCoverVaultDir;       // ...toward the obstacle      // ...held until this time (bridges the fire clip's ping-pong through COVER_WALL)       // last pmove cover-move verdict (probe)     // body yaw is owned by cover (until it has caught up with the view)
    float  m_fCoopVehTurretTime; // level.time stamp while manning a VEHICLE turret (jeep .30cal pose) [219]
    // HZM coop [2026-10-12, low gun] on a ground turret whose gun is low he crouches behind it: the hull and
    // the two view heights he had when he took the gun, put back exactly when he leaves it (ExitTurret)
    bool   m_bCoopTurretLow;
    float  m_fCoopTurretSaveMaxsZ;
    int    m_iCoopTurretSaveView;
    int    m_iCoopTurretSavePsView;
    float  m_fCoopProbeTime;     // GUNNERPROBE diagnostic throttle [221 - REMOVE after bug-309 closes]
    int    m_iCoopSpeedBase;     // SPEEDPROBE: ps.speed before the ADS/weapon mults [222 - REMOVE with probe]
    int    m_iCoopVarCoverLast;  // last coop_incover entity-var value pushed to script (change-gated) [235]
    int    m_iCoopCoverTypeLast;  // last coop_incover entity-var value pushed to script (change-gated) [235]
    // HZM coop - LOBBY INPUT bridge: while in the pre-mission lobby, read A/D (rightmove) + F (BUTTON_USE)
    // from the usercmd and publish self.coop_lobbyInput (31=next uniform, 32=prev, 33=ready) so the lobby
    // script reacts with NO client key binds - works for every client (host + remote), nothing to restore.
    bool   m_bCoopLobbyInputOn;   // enabled by the coop_lobbyinput script event for the duration of the lobby
    int    m_iCoopLobbyRightPrev; // sign of last frame's rightmove (0/-1/1) for one-action-per-tap edge detect
    bool   m_bCoopLobbyUsePrev;   // BUTTON_USE state last frame (F press edge)
    // HZM coop - LOBBY CURSOR bridge: derive a screen cursor from usercmd view-angle deltas + read the left
    // mouse button, so the lobby (and future loadout / skill-tree UIs) can have CLICKABLE buttons.
    bool   m_bCoopLobbyCursorOn;  // enabled by the coop_lobbycursor script event
    bool   m_bCoopLobbyCurInit;   // seed prev-angles on the first frame so the cursor doesn't jump
    int    m_iCoopLobbyYawPrev;   // last frame's ucmd yaw (short) for the delta
    int    m_iCoopLobbyPitchPrev; // last frame's ucmd pitch (short) for the delta
    float  m_fCoopLobbyCurX;      // cursor position, virtual 640x480
    float  m_fCoopLobbyCurY;
    bool   m_bCoopLobbyAtkPrev;   // BUTTON_ATTACKLEFT last frame (left-click press edge)
    // HZM coop - BOT COMBAT DRIVE (dev/test only, coop_botInput): server-side usercmd injection so a
    // connected client auto-aims + fires + advances on the nearest visible German. Lets the 4 test
    // clients hold a real firefight UNATTENDED (the AI genuinely engages them - real bullets, LOS,
    // retaliation - which the script damage-sim can't produce). Cvar default 0 = pure vanilla.
    SafePtr<Sentient> m_pCoopBotTarget;   // cached target enemy (revalidated on the retarget tick)
    int               m_iCoopBotRetarget; // level.inttime of the next allowed target rescan (ms)
    Vector m_vCoopCoverBaseOrg;  // pose position at cover entry (peek slides away from it and back) [216]
    float  m_fCoopPeekFrac;      // 0..1 eased peek step-out fraction [216]
    float m_fCoopCoverBadTime;   // level.time the pose first went invalid (grace before drop)
    float m_fCoopCoverAutoDwell; // HZM coop [user 2026-08-09] AUTO COVER: seconds spent crouched+still while uncovered
    float m_fCoopCoverAutoRetry; // HZM coop [user 2026-08-09] AUTO COVER: earliest level.time for the next auto attempt
    float m_fCoopCoverAutoLast;  // HZM coop [bug-3560] level.time of the last dwell step (ClientThink is per-usercmd)
    // HZM coop [covaware 2026-12-22] what auto cover knows about the fight (CoopCoverAutoJudge). Not archived.
    float  m_fCoopCovDangerT;    // level.time a hostile last hit him or put a round past him
    Vector m_vCoopCovDangerPos;  // ...and where that came from
    bool   m_bCoopCovDangerDir;  // m_vCoopCovDangerPos is real (a shell has no direction)
    SafePtr<Sentient> m_pCoopCovDanger;
    float  m_fCoopCovFireT;      // level.time of his own last shot
    float  m_fCoopCovSeenT;      // level.time he last had a living enemy in view (the glance)...
    SafePtr<Sentient> m_pCoopCovSeen;
    float  m_fCoopCovGlanceT;    // next glance
    int    m_iCoopCovGlance;     // round robin over the enemies in front of him
    float  m_fCoopCovUseT;       // level.time the Use key was last down
    bool   m_bCoopCovLeft;       // he left cover at m_vCoopCovLeft and has not moved away from it yet
    Vector m_vCoopCovLeft;
    bool  m_bHasJumped;
    float m_fLastInvulnerableTime;
    int   m_iInvulnerableTimeRemaining;
    float m_fInvulnerableTimeElapsed;
    float m_fSpawnTimeLeft;
    bool  m_bWaitingForRespawn;
    bool  m_bShouldRespawn;

    //
    // Added in OPM
    //
    str               m_sVision;    // current vision
    str               m_sStateFile; // custom statefile
    bool              m_bFrozen;    // if player is frozen
    float             speed_multiplier[MAX_SPEED_MULTIPLIERS];
    ScriptThreadLabel m_killedLabel;
    bool              m_bConnected;
    str               m_lastcommand;

    //
    // View model animation
    //
    bool                animDoneVM;
    con_map<str, vma_t> vmalist;
    str                 m_sVMAcurrent;
    str                 m_sVMcurrent;
    float               m_fVMAtime;
    dtiki_t            *m_fpsTiki;

private:
    int m_iInstantMessageTime;
    int m_iTextChatTime;

public:
    qboolean CondTrue(Conditional& condition);
    qboolean CondChance(Conditional& condition);
    qboolean CondHealth(Conditional& condition);
    qboolean CondPain(Conditional& condition);
    qboolean CondBlocked(Conditional& condition);
    qboolean CondOnGround(Conditional& condition);
    qboolean CondHasWeapon(Conditional& condition);
    qboolean CondNewWeapon(Conditional& condition);
    qboolean CondImmediateSwitch(Conditional& condition);
    qboolean CondUseWeapon(Conditional& condition);
    qboolean CondUseWeaponClass(Conditional& condition);
    qboolean CondWeaponActive(Conditional& condition);
    qboolean CondWeaponClassActive(Conditional& condition);
    qboolean CondWeaponCurrentFireAnim(Conditional& condition); // mohaas
    qboolean CondWeaponReadyToFire(Conditional& condition);
    qboolean CondWeaponClassReadyToFire(Conditional& condition);
    qboolean CondUsingVehicle(Conditional& condition);
    qboolean CondVehicleType(Conditional& condition);
    qboolean CondIsPassenger(Conditional& condition);
    qboolean CondIsDriver(Conditional& condition);
    qboolean CondUsingTurret(Conditional& condition);
    qboolean CondIsEscaping(Conditional& condition);        // mohaab
    qboolean CondAbleToDefuse(Conditional& condition);      // mohaab
    qboolean CondCanPlaceLandmine(Conditional& condition);  // mohaab
    qboolean CondOnLandmine(Conditional& condition);        // mohaab
    qboolean CondNearLandmine(Conditional& condition);      // mohaab
    void     MeasureLandmineDistances();                    // mohaab
    qboolean CondIsAssistingEscape(Conditional& condition); // mohaab
    qboolean CondTurretType(Conditional& condition);
    qboolean CondWeaponReadyToFireNoSound(Conditional& condition);
    qboolean CondPutAwayMain(Conditional& condition);
    qboolean CondPutAwayOffHand(Conditional& condition);
    qboolean CondAnyWeaponActive(Conditional& condition);
    qboolean CondAttackBlocked(Conditional& condition);
    qboolean CondBlockDelay(Conditional& condition);
    qboolean CondMuzzleClear(Conditional& condition);
    qboolean CondWeaponHasAmmo(Conditional& condition);
    qboolean CondWeaponHasAmmoInClip(Conditional& condition);
    qboolean CondReload(Conditional& condition);
    qboolean CondWeaponsHolstered(Conditional& condition);
    qboolean CondWeaponIsItem(Conditional& condition);
    qboolean CondNewWeaponIsItem(Conditional& condition);
    qboolean CondSemiAuto(Conditional& condition);
    qboolean CondMinChargeTime(Conditional& condition);
    qboolean CondMaxChargeTime(Conditional& condition);
    qboolean CondPositionType(Conditional& condition);
    qboolean CondMovementType(Conditional& condition);
    qboolean CondRun(Conditional& condition);
    qboolean CondUse(Conditional& condition);
    qboolean CondTurnLeft(Conditional& condition);
    qboolean CondTurnRight(Conditional& condition);
    qboolean CondForward(Conditional& condition);
    qboolean CondBackward(Conditional& condition);
    qboolean CondStrafeLeft(Conditional& condition);
    qboolean CondStrafeRight(Conditional& condition);
    qboolean CondJump(Conditional& condition);
    qboolean CondCrouch(Conditional& condition);
    qboolean CondJumpFlip(Conditional& condition);
    qboolean CondAnimDoneLegs(Conditional& condition);
    qboolean CondAnimDoneTorso(Conditional& condition);
    qboolean CondActionAnimDone(Conditional& condition);
    qboolean CondCanTurn(Conditional& condition);
    qboolean CondLeftVelocity(Conditional& condition);
    qboolean CondRightVelocity(Conditional& condition);
    qboolean CondBackwardVelocity(Conditional& condition);
    qboolean CondForwardVelocity(Conditional& condition);
    qboolean CondUpVelocity(Conditional& condition);
    qboolean CondDownVelocity(Conditional& condition);
    qboolean CondHasVelocity(Conditional& condition);
    qboolean Cond22DegreeSlope(Conditional& condition);
    qboolean Cond45DegreeSlope(Conditional& condition);
    qboolean CondRightLegHigh(Conditional& condition);
    qboolean CondLeftLegHigh(Conditional& condition);
    qboolean CondCanFall(Conditional& condition);
    qboolean CondAtDoor(Conditional& condition);
    qboolean CondFalling(Conditional& condition);
    qboolean CondMediumImpact(Conditional& condition);
    qboolean CondHardImpact(Conditional& condition);
    qboolean CondDead(Conditional& condition);
    qboolean CondPainType(Conditional& condition);
    qboolean CondPainDirection(Conditional& condition);
    qboolean CondPainLocation(Conditional& condition);
    qboolean CondPainThreshold(Conditional& condition);
    qboolean CondKnockDown(Conditional& condition);
    qboolean CondLegsState(Conditional& condition);
    qboolean CondTorsoState(Conditional& condition);
    qboolean CondAtUseAnim(Conditional& condition);
    qboolean CondTouchUseAnim(Conditional& condition);
    qboolean CondUseAnimFinished(Conditional& condition);
    qboolean CondAtUseObject(Conditional& condition);
    qboolean CondLoopUseObject(Conditional& condition);
    qboolean CondPush(Conditional& condition);
    qboolean CondPull(Conditional& condition);
    qboolean CondLadder(Conditional& condition);
    qboolean CondLookingUp(Conditional& condition);
    qboolean CondTopOfLadder(Conditional& condition);
    qboolean CondOnLadder(Conditional& condition);
    qboolean CondCanClimbUpLadder(Conditional& condition);
    qboolean CondCanClimbDownLadder(Conditional& condition);
    qboolean CondCanGetOffLadderTop(Conditional& condition);
    qboolean CondCanGetOffLadderBottom(Conditional& condition);
    qboolean CondCanStand(Conditional& condition);
    qboolean CondFacingUpSlope(Conditional& condition);
    qboolean CondFacingDownSlope(Conditional& condition);
    qboolean CondSolidForward(Conditional& condition);
    qboolean CondStateName(Conditional& condition);
    qboolean CondGroundEntity(Conditional& condition);
    qboolean CondCheckHeight(Conditional& condition);
    qboolean CondViewInWater(Conditional& condition);
    qboolean CondDuckedViewInWater(Conditional& condition);
    qboolean CondCheckMovementSpeed(Conditional& condition); // mohaas
    qboolean CondAttackPrimary(Conditional& condition);
    qboolean CondAttackSecondary(Conditional& condition);
    qboolean CondAttackButtonPrimary(Conditional& condition);
    qboolean CondAttackButtonSecondary(Conditional& condition);
    qboolean CondCoopAds(Conditional& condition); // HZM coop - aim down sights (dedicated bind)
    qboolean CondCoopDownedArmed(Conditional& condition);  // HZM coop - downed, pistol up
    qboolean CondCoopDownedOnBack(Conditional& condition); // HZM coop - downed, has to lie on his back
    qboolean CondCoopDowned(Conditional& condition);    // HZM coop - down but not out (m_bCoopDbno)
    qboolean CondCoopCrouchSprint(Conditional& condition); // HZM coop - sprinting crouched, not sliding
    qboolean CondCoopSprinting(Conditional& condition); // HZM coop - sprinting this frame (legs statemap)
    qboolean CondCoopProne(Conditional& condition);     // HZM coop - prone this frame (legs/torso statemap)
    qboolean CondCoopSupine(Conditional& condition);
    qboolean CondCoopBraced(Conditional& condition);    // HZM coop - weapon mounted on a surface    // HZM coop - lying on back (prototype)
    qboolean CondCoopProneTurnL(Conditional& condition); // HZM coop - prone body catching up leftward
    qboolean CondCoopProneTurnR(Conditional& condition); // HZM coop - prone body catching up rightward
    qboolean CondCoopProneRollL(Conditional& condition); // HZM coop - evasive roll window, left
    qboolean CondCoopProneRollR(Conditional& condition); // HZM coop - evasive roll window, right
    qboolean CondCoopSupineFlipL(Conditional& condition); // HZM coop - supine flip window, left
    qboolean CondCoopSupineFlipR(Conditional& condition); // HZM coop - supine flip window, right
    qboolean CondCoopDiedSupine(Conditional& condition); // died on the back (spec A8)
    qboolean CondCoopLimping(Conditional& condition);   // HZM coop - low-health limp this frame (legs statemap)
    qboolean CondCoopCover(Conditional& condition);     // HZM coop - standing back-to-wall cover pose valid (TickCoopCover)
    qboolean CondCoopCoverLow(Conditional& condition);  // HZM coop - crouched low-cover pose valid (TickCoopCover)
    qboolean CondCoopCoverPeek(Conditional& condition);      // HZM coop - RMB peek-aim from cover [215]
    qboolean CondCoopShoulderAim(Conditional& condition);    // HZM coop - 3P shoulder-aim stage live [231]
    qboolean CondCoopCoverOpenRight(Conditional& condition); // HZM coop - opening is RIGHT of the wall pose [215]
    qboolean CondCoopCoverMoveLeft(Conditional& condition);  // HZM coop cover v3 - sliding to the body's left
    qboolean CondCoopCoverMoveRight(Conditional& condition);
    qboolean CondCoopCoverBfOffhand(Conditional& condition); // HZM coop cover v3 - the model has tag_weapon_left // HZM coop cover v3 - sliding to the body's right
    qboolean CondCoopTurretLow(Conditional& condition);       // HZM coop - on a ground turret whose gun is low (crouched manning pose)
    qboolean CondCoopOnTurret(Conditional& condition);        // HZM coop - raw m_pTurret check (manning pose; vanilla edges need !HAS_WEAPON) [216]
    qboolean CondCoopBlindfire(Conditional& condition); // HZM coop - covered + fire held -> blind-fire states

    //
    // Added in OPM
    //====
    qboolean CondClientCommand(Conditional& condition);
    qboolean CondVariable(Conditional& condition);
    qboolean CondAnimDoneVM(Conditional& condition);
    qboolean CondVMAnim(Conditional& condition);
    //====

    // movecontrol functions
    void StartPush(void);
    void StartClimbLadder(void);
    void StartUseAnim(void);
    void StartLoopUseAnim(void);
    void SetupUseObject(void);

    void StartUseObject(Event *ev);
    void FinishUseObject(Event *ev);
    void FinishUseAnim(Event *ev);
    void Turn(Event *ev);
    void TurnUpdate(Event *ev);
    void TurnLegs(Event *ev);

    CLASS_PROTOTYPE(Player);

    Player();
    ~Player();
    void Init(void);

    void InitSound(void);
    void InitEdict(void);
    void InitClient(void);
    void InitPhysics(void);
    void InitPowerups(void);
    void InitWorldEffects(void);
    void InitMaxAmmo(void);
    void InitWeapons(void);
    void InitView(void);
    void InitModel(void);
    void InitState(void);
    void InitHealth(void);
    void InitInventory(void);
    void InitDeathmatch(void);
    void InitStats(void);
    //=======
    // Added in 2.30
    bool QueryLandminesAllowed() const;
    void EnsurePlayerHasAllowedWeapons();
    void EquipWeapons();
    //=======
    void EquipWeapons_ver8();
    void ChooseSpawnPoint(void);

    void EndLevel(Event *ev);
    void Respawn(Event *ev);

    void SetDeltaAngles(void) override;
    void setAngles(Vector ang) override;
    void SetViewangles(Event *ev);
    void GetViewangles(Event *ev);

    void DoUse(Event *ev);
    void Obituary(Entity *attacker, Entity *inflictor, int meansofdeath, int iLocation);
    void Killed(Event *ev) override;
    void Dead(Event *ev);
    void Pain(Event *ev);

    // ladder stuff
    void AttachToLadder(Event *ev);
    void UnattachFromLadder(Event *ev);
    void TweakLadderPos(Event *ev);
    void EnsureOverLadder(Event *ev);
    void EnsureForwardOffLadder(Event *ev);
    void TouchStuff(pmove_t *pm);

    //====
    // Added in 2.30
    void EventForceLandmineMeasure(Event *ev) override;
    str  GetCurrentDMWeaponType() const;
    //====

    void     GetMoveInfo(pmove_t *pm);
    void     SetMoveInfo(pmove_t *pm, usercmd_t *ucmd);
    pmtype_t GetMovePlayerMoveType(void);
    void     ClientMove(usercmd_t *ucmd);
    void     VehicleMove(usercmd_t *ucmd);
    void     TurretMove(usercmd_t *ucmd);
    void     CheckMoveFlags(void);
    void     ClientInactivityTimer(void);
    void     ClientThink(void) override;
    void     UpdateEnemies(void);

    void InitLegsStateTable(void);
    void InitTorsoStateTable(void);
    void LoadStateTable(void);
    void ResetState(Event *ev);
    void EvaluateState(State *forceTorso = NULL, State *forceLegs = NULL);

    void     CheckGround(void) override;
    void     UpdateViewAngles(usercmd_t *cmd);
    qboolean AnimMove(Vector& move, Vector *endpos = NULL);
    qboolean TestMove(Vector& pos, Vector *endpos = NULL);
    qboolean CheckMove(Vector& move, Vector *endpos = NULL);

    float CheckMoveDist(Vector& delta);
    float TestMoveDist(Vector& pos);

    void EndAnim_Legs(Event *ev);
    void EndAnim_Torso(Event *ev);
    void EndAnim_Pain(Event *ev);
    void SetPartAnim(const char *anim, bodypart_t slot = legs);
    void StopPartAnimating(bodypart_t part);
    void PausePartAnim(bodypart_t part);
    int  CurrentPartAnim(bodypart_t part) const;
    void AdjustAnimBlends(void);
    void PlayerAnimDelta(float *vDelta);
    void TouchedUseAnim(Entity *ent);

    void SelectPreviousItem(Event *ev);
    void SelectNextItem(Event *ev);
    void SelectPreviousWeapon(Event *ev);
    void SelectNextWeapon(Event *ev);
    void DropCurrentWeapon(Event *ev);
    void PlayerReload(Event *ev);
    void EventCorrectWeaponAttachments(Event *ev);

    void GiveCheat(Event *ev);
    void GiveWeaponCheat(Event *ev);
    void GiveAllCheat(Event *ev);
    void GiveNewWeaponsCheat(Event *ev); // Added in 2.0
    void GodCheat(Event *ev);
    void FullHeal(Event *ev);
    void NoTargetCheat(Event *ev);
    void NoclipCheat(Event *ev);
    void Kill(Event *ev);
    void SpawnEntity(Event *ev);
    void EventCoopTalk(Event *ev); // HZM coop [squadatk]
    void SpawnActor(Event *ev);
    void ListInventoryEvent(Event *ev);
    void EventGetIsEscaping(Event *ev);
    void EventJailEscapeStop(Event *ev);
    void EventJailAssistEscape(Event *ev);
    void EventJailEscape(Event *ev);
    void EventTeleport(Event *ev);
    void EventFace(Event *ev);
    void EventCoord(Event *ev);
    void EventTestAnim(Event *ev);

    void GameVersion(Event *ev);
    void EventCoopProf(Event *ev);   // HZM: reassemble the client profile mirror
    str  m_sCoopProf;                // HZM: accumulated chunks, published as coop_profdata

    void EventSetSelectedFov(Event *ev);
    void SetSelectedFov(float newFov);
    void GetPlayerView(Vector *pos, Vector *angle);

    float CalcRoll(void);
    void  WorldEffects(void);
    void  AddBlend(float r, float g, float b, float a);
    void  CalcBlend(void) override;
    void  DamageFeedback(void);

    void CopyStats(Player *player);
    void UpdateStats(void);
    void UpdateMusic(void);
    void UpdateReverb(void);
    void UpdateMisc(void);

    void SetReverb(str type, float level);
    void SetReverb(int type, float level);
    void SetReverb(Event *ev);

    Camera *CurrentCamera(void);
    void    SetCamera(Camera *ent, float switchTime);
    void    CameraCut(void);
    void    CameraCut(Camera *ent);

    void SetPlayerView(
        Camera *camera,
        Vector  position,
        float   cameraoffset,
        Vector  ang,
        Vector  vel,
        float   camerablend[4],
        float   camerafov
    );
    void SetupView(void);

    void ProcessPmoveEvents(int event);

    void PlayerAngles(void);
    void FinishMove(void);
    void EndFrame(void) override;

    void   TestThread(Event *ev);
    Vector EyePosition(void) override;
    Vector GunTarget(bool bNoCollision, const vec3_t position, const vec3_t forward) override;

    void GotKill(Event *ev);
    void SetPowerupTimer(Event *ev);
    void UpdatePowerupTimer(Event *ev);

    void WhatIs(Event *ev);
    void ActorInfo(Event *ev);
    void Taunt(Event *ev);

    void ChangeMusic(const char *current, const char *fallback, qboolean force);
    void ChangeMusicVolume(float volume, float fade_time);
    void RestoreMusicVolume(float fade_time);

    void Archive(Archiver& arc) override;
    void ArchivePersistantData(Archiver& arc);

    void KillEnt(Event *ev);
    void RemoveEnt(Event *ev);
    void KillClass(Event *ev);
    void RemoveClass(Event *ev);

    void addOrigin(Vector org) override;

    void Jump(Event *ev);
    void JumpXY(Event *ev);

    void SetViewAngles(Vector angles) override;
    void AddViewRecoil(float fPitch); // HZM coop - add an upward view-recoil kick (deg) on weapon fire
    void SetTargetViewAngles(Vector angles) override;

    Vector GetViewAngles(void) override { return v_angle; };

    // HZM coop - expose the last command buttons so server-side weapon code can detect aim/breath input.
    int GetLastButtons(void) const { return last_ucmd.buttons; };
    // HZM coop [user 2026-08-17] - true only while the breath is actually steadying (ADS + walk key
    // AND budget remaining AND not recharging). Weapon::Fire reads this for the accuracy bonus.
    qboolean IsCoopBreathSteady(void) const { return m_bCoopBreathSteady; };
    void     TickCoopBreath(void);

    void  SetFov(float newFov);
    float GetFov() const;

    void     ToggleZoom(int iZoom);
    void     ZoomOff(void);
    void     ZoomOffEvent(Event *ev);
    qboolean IsZoomed(void);
    void     SafeZoomed(Event *ev);
    void     DumpState(Event *ev);
    void     ForceLegsState(Event *ev);
    void     ForceTorsoState(Event *ev);

    Vector GetAngleToTarget(Entity *ent, str tag, float yawclamp, float pitchclamp, Vector baseangles);

    void AutoAim(void);
    void AcquireTarget(void);
    void RemoveTarget(Entity *ent_to_remove);

    void DebugWeaponTags(int controller_tag, Weapon *weapon, str weapon_tagname);
    void NextPainTime(Event *ev);
    void SetTakePain(Event *ev);

    void SetMouthAngle(Event *ev);

    void EnterVehicle(Event *ev);
    void ExitVehicle(Event *ev);
    void EnterTurret(TurretGun *ent);
    void EnterTurret(Event *ev);
    void ExitTurret(void);
    void ExitTurret(Event *ev);
    void Holster(Event *ev);
    void HolsterToggle(Event *ev);
    void CoopLobbyPose(Event *ev);   // HZM coop lobby: freeze player as a parade-rest mannequin
    void CoopReloadPick(Event *ev);  // HZM coop [stress reload] torso state entry: pick calm / stress / mishap for this reload
    qboolean CondCoopReloadVar(Conditional& condition); // HZM coop [stress reload] COOP_RELOAD_VAR <0|1|2>
    void CoopLobbyUnpose(Event *ev); // HZM coop lobby: release the mannequin freeze
    void CoopLegsAnimStart(Event *ev); // HZM coop emotes: start the legs clip part-way (coop_legsanimstart)
    void CoopObjPos(Event *ev);        // HZM coop [objpos]: this player's own compass target
    void CoopObjPosClear(Event *ev);   // HZM coop [objpos]: back to the level's objective location
    void CoopLobbyRepose(Event *ev); // HZM coop lobby: atomically swap the frozen idle pose
    void CoopLobbyCycleAnim(Event *ev); // HZM coop lobby DEV: cycle candidate idle poses to ID one
    void CoopLobbyHoldPose(Event *ev);  // HZM coop lobby: per-frame re-assert of the hands-on-hips pose
    void CoopLobbyInput(Event *ev);     // HZM coop lobby: enable/disable reading A/D/F from the usercmd
    void TickCoopLobbyInput(void);      // HZM coop lobby: per-frame A/D/F -> self.coop_lobbyInput (no binds)
    void CoopLobbyCursor(Event *ev);    // HZM coop lobby: enable/disable the mouse-cursor bridge
    void TickCoopLobbyCursor(void);     // HZM coop lobby: per-frame mouse -> self.coop_lobbyCurX/Y + coop_lobbyClick

    void            RemoveFromVehiclesAndTurretsInternal(void); // Added in 2.30
    void            RemoveFromVehiclesAndTurrets(void);
    void            WatchActor(Event *ev);
    void            StopWatchingActor(Event *ev);
    painDirection_t Pain_string_to_int(str pain);

    inline Vector GetVAngles(void) { return v_angle; }

    void GetStateAnims(Container<const char *> *c) override;
    void VelocityModified(void) override;
    int  GetKnockback(int original_knockback, qboolean blocked);
    int  GetMoveResult(void);
    void ReceivedItem(Item *item) override;
    void RemovedItem(Item *item) override;
    void AmmoAmountChanged(Ammo *ammo, int inclip = 0) override;

    void WaitForState(Event *ev);
    void SkipCinematic(Event *ev);
    void SetDamageMultiplier(Event *ev);
    void LogStats(Event *ev);
    void Loaded(void);
    void PlayerShowModel(Event *ev);
    void showModel(void) override;
    void ResetHaveItem(Event *ev);
    void ModifyHeight(Event *ev);
    void ModifyHeightFloat(Event *ev); // Added in mohaab 2.40
    void SetMovePosFlags(Event *ev);
    void GetPositionForScript(Event *ev);
    void GetMovementForScript(Event *ev);
    void EventStuffText(Event *ev);
    void EventSetVoiceType(Event *ev);
    void GetTeamDialogPrefix(str& outPrefix);
    void PlayInstantMessageSound(const char *name);
    void EventDMMessage(Event *ev);
    //====
    // Added in 2.30
    str GetBattleLanguageCondition() const;
    str GetBattleLanguageDirection() const;
    str GetBattleLanguageLocation() const;
    str GetBattleLanguageLocalFolks();
    str GetBattleLanguageWeapon() const;
    str GetBattleLanguageDistance() const;
    str GetBattleLanguageDistanceMeters(float dist) const;
    str GetBattleLanguageDistanceFeet(float dist) const;
    str GetBattleLanguageTarget() const;
    str TranslateBattleLanguageTokens(const char *string);
    //====
    void       EventIPrint(Event *ev);
    void       EventGetUseHeld(Event *ev);
    void       EventGetCoopPushing(Event *ev);
    void       EventGetCoopUseBusy(Event *ev); // HZM coop [squadgun]
    void       EventGetFireHeld(Event *ev);
    void       EventGetPrimaryFireHeld(Event *ev);
    void       EventGetSecondaryFireHeld(Event *ev);
    void       EventGetCoopAdsHeld(Event *ev); // HZM coop - aim-down-sights button held (for ads.scr move slowdown)
    void       EventCoopKillWall(Event *ev);   // HZM coop - wall probe v5: live kill of aimed invisible brush (killwall)
    void       EventCoopMarkWall(Event *ev);   // HZM coop - wall probe v5: forensic aim-trace report (markwall)
    void       EventCoopSetDbno(Event *ev);    // HZM coop [user 08-02] - DBNO state on/off (coop_setdbno, from dbno.scr)
    void       EventCoopSetBleed(Event *ev);   // HZM coop [user 2026-10-05] - bleed-out countdown (coop_setbleed, dbno.scr)
    void       EventCoopBleedFlare(Event *ev); // HZM coop [user 2026-10-05] - crawl-penalty flare (coop_bleedflare)
    void       CoopBleedClear(void);
    void       TickCoopBleed(void);
    void       EventCoopSetCover(Event *ev);   // HZM coop - take-cover request on/off (coop_setcover, from takecover.scr)
    void       EventGetCoopCover(Event *ev);   // HZM coop - cover state getter (coop_incover: 0/1/2/3)
    void       Score(Event *ev);
    void       Join_DM_Team(Event *ev);
    void       Auto_Join_DM_Team(Event *ev);
    void       Leave_DM_Team(Event *ev);
    teamtype_t GetTeam() const;
    void       SetTeam(teamtype_t team);
    bool       IsSpectator(void);
    void       BeginFight(void);
    void       EndFight(void);
    void       Spectator(void);
    void       Spectator(Event *ev);
    void       SetPlayerSpectate(bool bNext);
    void       SetPlayerSpectateRandom(void); // Added in 2.0
    bool       IsValidSpectatePlayer(Player *pPlayer);
    bool       CoopSpecHold(void); // HZM coop [joincard 2026-11-08] coop_specHold: follow a live player, else hold still
    void       GetSpectateFollowOrientation(Player *pPlayer, Vector& vPos, Vector& vAng);
    void       UpdateStatus(const char *s);
    void       SetDM_Team(DM_Team *team);
    DM_Team   *GetDM_Team();
    void       WarpToPoint(Entity *spawnpoint);

    void ArmorDamage(Event *ev) override;
    void HUDPrint(const char *s);
    void Disconnect(void);

    // team stuff
    int  GetNumKills() const;
    int  GetNumDeaths() const;
    void AddKills(int num);
    void AddDeaths(int num);
    void CallVote(Event *ev);
    void Vote(Event *ev);
    void RetrieveVoteOptions(Event *ev); // Added in 2.0
    void EventPrimaryDMWeapon(Event *ev);
    void EventSecondaryDMWeapon(Event *ev);
    void ResetScore();
    void DeadBody(Event *ev);
    void Gib();
    void WonMatch(void);
    void LostMatch(void);
    int  GetMatchesWon() const;
    int  GetMatchesLost() const;

    //====
    // Added in 2.30
    void GetIsSpectator(Event *ev);
    void EventSetInJail(Event *ev);
    bool IsInJail() const;
    void EventGetInJail(Event *ev);
    void GetNationalityPrefix(Event *ev);
    //====
    void GetIsDisguised(Event *ev);
    void GetHasDisguise(Event *ev);
    void SetHasDisguise(Event *ev);
    void SetObjectiveCount(Event *ev);

    void EventDMDeathDrop(Event *ev);
    void EventStopwatch(Event *ev);
    void KilledPlayerInDeathmatch(Player *killed, meansOfDeath_t meansofdeath);
    void SetStopwatch(int iDuration, stopWatchType_t type = SWT_NORMAL);
    void BeginTempSpectator(void);
    void EndSpectator(void);

    PlayerStart *GetLastSpawnpoint() const { return m_pLastSpawnpoint; }

    void Stats(Event *ev);
    void ArmWithWeapons(Event *ev);              // Added in 2.30
    void EventGetCurrentDMWeaponType(Event *ev); // Added in 2.30
    void PhysicsOn(Event *ev);
    void PhysicsOff(Event *ev);

    void Think() override;
    void PostAnimate(void) override; // HZM coop [bug-3372] sprint legs clip rate follows coop_sprintMult
    bool IsReady(void) const;

    void EventGetReady(Event *ev);
    void EventSetReady(Event *ev);
    void EventSetNotReady(Event *ev);
    void EventGetDMTeam(Event *ev);
    void EventGetNetName(Event *ev); // Added in 2.30
    void EventSetViewModelAnim(Event *ev);
    void EventEnterIntermission(Event *ev);
    void EventSetPerferredWeapon(Event *ev);

    bool BlocksAIMovement();

    //====
    // Added in 2.0
    void  TickSprint();
    void  TickSlide(); // HZM coop - sprint + crouch = a slide (must run AFTER TickSprint)
    void  TickCoopNade();  // HZM coop - quick-grenade state machine
    void  TickCoopSidearm(); // HZM coop - quick-draw sidearm (MUST run after TickCoopNade)
    void  CoopDirectThrow(); // HZM coop - throw with NO weapon switch (coop_quickNade 2)
    void  TickCoopLook();  // HZM coop - head tracking + torso counter-rotation
    bool  CoopMpRealismOff(int iBit); // HZM MP - host realism toggle active for this bit (g_mpRealismOff; MP only, 0 in coop)
    void  TickCoopProne(); // HZM coop - hold-crouch prone state machine
    void  CoopCrouchSignal();                                       // HZM coop [bug-3560] what the statemap is shown of the crouch key
    void  CoopProneSay(int iWhy, qboolean bCue, qboolean bWaiting); // HZM coop [bug-3560] report a refused / waiting prone request
    void  TickCoopStress(); // HZM coop - server-side stress envelope
    void  TickCoopFoley();  // HZM coop [sndhooks101] step stop + stance-change sounds of the disc missions
    int   m_iCoopFoleyStance;   // 0 stand, 1 crouch, 2 prone; -1 = unknown
    bool  m_bCoopFoleyMoving;   // was walking / running on the ground
    float m_fCoopFoleyMoveT;    // level.time the current walk began
    float  CoopBraceBonus();   // brace envelope as the STABILITY bonus sees it (prone scaled)
    float CoopActiveHeft();   // HZM coop - the active weapon's 0..1 weight, one shared accessor
    float CoopStaminaDelay(); // HZM coop - one refill delay shared by every spend
    void  TickCoopRecoil(); // HZM coop - return the authored recoil over time
    void  CoopResetRecoilPattern(); // HZM coop [recoil] clear the pattern state (death, respawn)
    void  CoopAddRecoil(float fPitch, float fYaw, qboolean bVee, float fPitchClamp, float fYawClamp,
                        float fRecenter, float fMinDecay, float fMaxDecay);
    void TickCoopBrace();   // HZM coop - gun bracing against geometry
    void  CoopAddSuppression(float amount); // HZM coop - a round cracked past this player
    float CoopStress() const { return m_fCoopStress; }
    int   CoopReloadVar() const { return m_iCoopReloadVar; } // HZM coop [stress reload] read by Weapon::StartReloading
    void  CoopReloadClear() { m_iCoopReloadVar = 0; }
    void  ApplyCoopBoneOffsets(); // HZM coop - MUST run after PmoveAdjustAngleSettings (bug-2101)
    void  CoopProneBodyYaw(vec3_t vAngles); // HZM coop - P1 fluidity: rate-limited prone body yaw
    void  CoopNadeDown();  // HZM coop - '+coopnade' pressed
    void  CoopNadeUp();    // HZM coop - '-coopnade' released
    // HZM coop [user 2026-09-04] QUICK-DRAW SIDEARM. Down/Up only record the key state and attempt
    // entry; every EXIT decision is made in the tick, so a tap released before the draw has even
    // finished still gives you the magazine instead of being swallowed.
    // szWhy is the TRACE reason only - `coop_qdraw 1` prints the REFUSE lines (rate-limited) and
    // `coop_qdraw 2` adds ENTER/EXIT/RETURN. Twenty separate guards can refuse entry, and a
    // feature that silently refuses for twenty different reasons is the project's single most
    // expensive bug shape (TRAPS T3, "we built X and it does nothing"). The reason is recorded at
    // the guard itself, so the trace and the decision cannot disagree. THIS COUNT IS DERIVED, not
    // typed: the fixer counts the QDRAW_REFUSE(" sites and writes the word in - see sidearm.py.
    void     CoopQDrawDown();
    void     CoopQDrawUp();
    qboolean CoopQDrawEnter();
    void     CoopQDrawExit(qboolean bDead, const char *szWhy = "unknown");
    void     CoopQDrawPose(Weapon *pPrimary);
    // Returns FALSE if it did nothing, which is the only honest answer when statemap_Torso has no
    // STAND state to force: EvaluateState(NULL, NULL) is an ORDINARY evaluation, not a forced one,
    // and RELOAD_* has no row that releases on a weapon change - so a silently-degraded call would
    // leave the player firing a pistol inside a rifle reload animation. The caller refuses instead.
    qboolean CoopQDrawCancelReload(Weapon *pPrimary);
    qboolean CoopQDrawPerRoundReload(void);
    qboolean CoopQDrawTorsoReloading(void);
    float GetRunSpeed() const;
    // HZM coop - is the player currently sprinting this frame (read by cgame-independent consumers if needed)
    bool  IsCoopSprinting() const { return m_bCoopSprinting; }
    // HZM coop [user 2026-08-02] - LOW-HEALTH LIMP: decides m_bCoopLimping and stuffs coop_limpView
    // to the owning client. Called from ClientMove immediately BEFORE TickSprint, because TickSprint
    // reads m_bCoopLimping to suppress sprinting while wounded.
    void  TickLimp();
    void  EventCoopLimpTest(Event *ev);   // HZM coop DEV - set health to a fraction of max
    bool  IsCoopLimping() const { return m_bCoopLimping; }
    // HZM coop - TAKE COVER: per-frame pose validation (called from ClientThink next to TickSprint)
    void  SendCoopCoverView();   // HZM coop - mirror cover state to the owning client
    void  EventCoopNavRec(Event *ev);
    void  EventCoopNavNode(Event *ev);
    void  EventCoopNavBuild(Event *ev);
    void  CoopNavDropNode(const Vector& pos, int flags = 0);
    void  CoopNavRebuild(void);
    void  TickCoopNavRec(void);
    bool  m_bCoopNavFull;   // MAX_PATHNODES hit - warn once, then drop silently
    // HZM 2026-08-11 (bug-1712): swallow the click that spawned you, until it is released.
    bool  m_bFireLockUntilRelease;
    // HZM [user 2026-08-12] last FIREPROBE line, so the probe prints on change not per frame
    char  m_szCoopFireLast[512];
    void  TickCoopCover();
    void  CoopCoverClear(float fRetryDelay); // HZM coop cover v3 - drop every cover flag + the pack
    // HZM coop [covaware 2026-12-22] AUTO cover only where a person would take it (coop_coverAutoAware)
    bool  CoopCoverHostile(Sentient *pSent);
    void  CoopCoverDangerFrom(Entity *pFrom, int mod); // a hit or a near miss (ArmorDamage, BulletAttack)
    void  CoopCoverOwnShot() { m_fCoopCovFireT = level.time; }
    void  CoopCoverGlance();
    bool  CoopCoverAutoJudge(bool bWall, const Vector& vN, trace_t& face);
    void  CoopCoverBodyYaw(vec3_t vAngles);  // HZM coop cover v3 - body to the wall, view stays free
    void  CoopCoverOffhandTick();            // HZM coop cover v3 - right-corner blind fire: gun to the left hand and back
    bool  CoopCoverHasOffhandTag();
    // HZM coop - BOT COMBAT DRIVE (dev/test, coop_botInput): overwrite this frame's usercmd (aim +
    // fire + advance on the nearest visible German) so a connected client fights unattended. No-op
    // unless coop_botInput is set; never enabled in shipped cfgs.
    void  CoopBotDrive(usercmd_t *ucmd);
    void  CoopAimAssist(usercmd_t *ucmd);   // coop-only opt-in aim magnetism (never PvP)
    // HZM coop - read by Weapon::Shoot (blind-fire spread penalty) and Weapon::GetMuzzlePosition
    // (raise the fire origin over low cover while blind-firing)
    bool  IsCoopBlindfiring() const { return m_bCoopBlindfire; }
    bool  IsCoopDbno() const { return m_bCoopDbno; }   // HZM coop [user 08-02]
    float CoopBraceEnv() const { return m_fCoopBrace; } // HZM coop - 0..1 gun-brace envelope
    bool  IsCoopCoverLow() const { return m_bCoopCoverLow; }
    bool  IsCoopCoverPeek() const { return m_bCoopCoverPeek; }   // HZM coop - RMB aimed peek
    // HZM coop - one-shot-per-click gate for semi-auto blind fire. The COVER_*_FIRE animation
    // carries several "fire" frame commands, so limiting the STATE does not limit the shots -
    // Weapon::Shoot asks this and drops the extras.
    bool  CoopBlindfireAllowShot();
    bool  CoopBfInPose() const;
    bool  CoopCoverThrowActive() const;                                   // [coverlook] in cover, not popped out
    bool  CoopCoverThrowSolve(float gravMul, float fuse, Vector& vStart, Vector& vVel); // [coverlook] grenade to the cue point
    void  CoopCoverThrowApply(class Projectile *pr);                        // [coverlook] re-launch a spawned grenade
    bool  StartCoopCoverThrow(int kind);                                     // [coverlook2] play the cover throw pose
    void  TickCoopCoverThrow();                                              // [coverlook2] release at the hand's peak
    bool  CoopThrowInPose() const;                                           // [coverlook2] legs in COVER_*_THROW
    qboolean CondCoopCoverThrow(Conditional& condition);                     // [coverlook2] COOP_COVER_THROW
    qboolean CondCoopCoverAtEdge(Conditional& condition);                    // [coverlook2] COOP_COVER_ATEDGE
    bool  CoopBfMuzzleClear(float *pPast, int *pKind);
    bool  IsCoopCoverWall() const { return m_bCoopCoverWall; }
    int   GetCoopCoverSide() const { return m_iCoopCoverSide; }
    float GetCoopCoverEdge() const { return m_fCoopCoverEdge; } // measured edge distance, 0 = none
    const Vector& GetCoopCoverNormal() const { return m_vCoopCoverNormal; }
    void  FireWeapon(int number, firemode_t mode) override;
    void  SetInvulnerable();
    void  TickInvulnerable();
    void  SetVulnerable();
    bool  IsInvulnerable();
    void  CancelInvulnerable();
    void  NoDamageEvent(Event *ev); // bug-14281
    void  TakeDamageEvent(Event *ev);     // [getup 2026-12-25]
    void  EventCoopReviveSafe(Event *ev); // [getup 2026-12-25] coop_revivesafe
    void  InitInvulnerable();
    void  TickTeamSpawn();
    bool  ShouldForceSpectatorOnDeath() const;
    bool  HasVehicle() const override;
    void  setContentsSolid() override;
    void  UserSelectWeapon(bool bWait);
    void  PickWeaponEvent(Event *ev);
    bool  AllowTeamRespawn() const;
    void  EventUseWeaponClass(Event *ev) override;
    void  EventAddKills(Event *ev);
    bool  CanKnockback(float minHealth) const;
    //====

    //====
    // Added in 2.30
    void EventKillAxis(Event *ev);
    void EventGetTurret(Event *ev);
    void EventGetVehicle(Event *ev);
    //====

    void FindAlias(str& output, str name, AliasListNode_t **node);

    bool HasVotedYes() const;
    bool HasVotedNo() const;

    //=============================
    // Added in OPM
    //=============================

    void     ResetClient();
    qboolean CheckCanSwitchTeam(teamtype_t team);

    qboolean     ViewModelAnim(str anim, qboolean force_restart, qboolean bFullAnim);
    virtual void Spawned(void);

    void AddDeaths(Event *ev);
    void AdminRights(Event *ev);
    void BindWeap(Event *ev);
    void Dive(Event *ev);
    void EventSetTeam(Event *ev);
    void FreezeControls(Event *ev);
    void GetConnState(Event *ev);
    void GetDamageMultiplier(Event *ev);
    void GetKills(Event *ev);
    // HZM-MP-BEGIN(mp_getlasthitmod_decl)
    void GetLastHitMod(Event *ev);
    // HZM-MP-END(mp_getlasthitmod_decl)
    void GetDeaths(Event *ev);
    void GetKillHandler(Event *ev);
    void GetMoveSpeedScale(Event *ev);
    void GetLegsState(Event *ev);
    void GetStateFile(Event *ev);
    void GetTorsoState(Event *ev);
    // HZM [user 2026-09-25] the state NAMES, for the bots (BotController::HealThink watches the script's COOP_SELFHEAL)
    const char *GetTorsoStateName() const { return currentState_Torso ? currentState_Torso->getName() : ""; }
    const char *GetLegsStateName() const { return currentState_Legs ? currentState_Legs->getName() : ""; }
    void GetUserInfo(Event *ev);
    void Inventory(Event *ev);
    void InventorySet(Event *ev);
    void IsAdmin(Event *ev);
    void JoinDMTeamReal(Event *ev);
    void JoinDMTeam(Event *ev);
    void CoopSafeSpot(Event *ev);
    void LeanLeftHeld(Event *ev);
    void LeanRightHeld(Event *ev);
    void PlayLocalSound(Event *ev);
    void RunHeld(Event *ev);
    void SecFireHeld(Event *ev);
    void SetAnimSpeed(Event *ev);
    void SetKillHandler(Event *ev);
    void SetSpeed(Event *ev);
    void SetStateFile(Event *ev);
    void HideEntity(Event *ev);
    void ShowEntity(Event *ev);
    void StopLocalSound(Event *ev);
    void Userinfo(Event *ev);

    void InitModelFps();
    void ThinkFPS();
    void EventGetViewModelAnim(Event *ev);
    void EventGetViewModelAnimFinished(Event *ev);
    void EventGetViewModelAnimValid(Event *ev);

#ifdef OPM_FEATURES
    void EventEarthquake(Event *ev);
    void SetClientFlag(Event *ev);
    void SetEntityShader(Event *ev);
    void SetLocalSoundRate(Event *ev);
    void SetVMASpeed(Event *ev);
    void VisionGetNaked(Event *ev);
    void VisionSetBlur(Event *ev);
    void VisionSetNaked(Event *ev);
#endif

    void     Postthink() override;
    void     GibEvent(Event *ev);
    qboolean canUse();
    qboolean canUse(Entity *entity, bool requiresLookAt);
    int      getUseableEntities(int *touch, int maxcount, bool requiresLookAt = true);
    bool     CoopBraceUseTargetInView(); // [user 2026-09-27] USE first, brace second (TickCoopBrace)
    // HZM coop [user 2026-10-05] use-to-loot: enemy guns, their ammo and body search on the Use key
    void     TickCoopLoot();
    void     CoopLootSelect(float fRange, float fCone, bool bSearchOn);
    int      CoopLootKindOf(Entity *pEnt);
    bool     CoopLootOwns(Weapon *pWeap);
    bool     CoopLootUseElsewhere();
    void     CoopLootPublish(int iT, int iH);
    void     CoopLootSearchDone(Actor *pBody);
    void     CoopLootForceSearch(Event *ev);
    void     CoopLootFakeUse(Event *ev);
};

inline void Player::Archive(Archiver& arc)
{
    str tempStr;

    Sentient::Archive(arc);

    arc.ArchiveInteger(&m_iPartSlot[0]);
    arc.ArchiveInteger(&m_iPartSlot[1]);

    arc.ArchiveFloat(&m_fPartBlends[0]);
    arc.ArchiveFloat(&m_fPartBlends[1]);
    arc.ArchiveFloat(&partBlendMult[0]);
    arc.ArchiveFloat(&partBlendMult[1]);

    arc.ArchiveString(&last_torso_anim_name);
    arc.ArchiveString(&last_leg_anim_name);
    arc.ArchiveString(&partAnim[0]);
    arc.ArchiveString(&partAnim[1]);
    arc.ArchiveString(&partOldAnim[0]);
    arc.ArchiveString(&partOldAnim[1]);

    arc.ArchiveString(&m_sPerferredWeaponOverride);

    arc.ArchiveBool(&animdone_Legs);
    arc.ArchiveBool(&animdone_Torso);

    arc.ArchiveInteger(&m_iMovePosFlags);
    ArchiveEnum(movecontrol, movecontrol_t);
    arc.ArchiveInteger(&last_camera_type);

    arc.ArchiveVector(&oldvelocity);
    arc.ArchiveVector(&old_v_angle);
    arc.ArchiveVector(&oldorigin);
    arc.ArchiveFloat(&animspeed);
    arc.ArchiveFloat(&airspeed);

    arc.ArchiveVector(&m_vPushVelocity);

    arc.ArchiveRaw(blend, sizeof(blend));
    arc.ArchiveFloat(&fov);
    arc.ArchiveFloat(&selectedfov);
    arc.ArchiveInteger(&m_iInZoomMode);

    arc.ArchiveVector(&v_angle);
    arc.ArchiveVector(&m_vViewPos);
    arc.ArchiveVector(&m_vViewAng);

    arc.ArchiveInteger(&buttons);
    arc.ArchiveInteger(&new_buttons);
    arc.ArchiveInteger(&server_new_buttons);
    arc.ArchiveFloat(&respawn_time);

    arc.ArchiveInteger(&last_attack_button);

    arc.ArchiveFloat(&damage_blood);
    arc.ArchiveFloat(&damage_alpha);
    arc.ArchiveVector(&damage_blend);
    arc.ArchiveVector(&damage_from);
    arc.ArchiveVector(&damage_angles);
    arc.ArchiveFloat(&damage_count);
    arc.ArchiveFloat(&next_painsound_time);

    arc.ArchiveSafePointer(&camera);
    arc.ArchiveSafePointer(&actor_camera);
    arc.ArchiveSafePointer(&actor_to_watch);

    arc.ArchiveBoolean(&actor_camera_right);
    arc.ArchiveBoolean(&starting_actor_camera_right);

    arc.ArchiveInteger(&music_current_mood);
    arc.ArchiveInteger(&music_fallback_mood);

    arc.ArchiveFloat(&music_current_volume);
    arc.ArchiveFloat(&music_saved_volume);
    arc.ArchiveFloat(&music_volume_fade_time);

    arc.ArchiveInteger(&reverb_type);
    arc.ArchiveFloat(&reverb_level);

    arc.ArchiveBoolean(&gibbed);
    arc.ArchiveFloat(&pain);

    ArchiveEnum(pain_dir, painDirection_t);
    ArchiveEnum(pain_type, meansOfDeath_t);

    arc.ArchiveInteger(&pain_location);
    arc.ArchiveBool(&take_pain);
    arc.ArchiveInteger(&nextpaintime);

    arc.ArchiveFloat(&m_fHealRate);

    arc.ArchiveBool(&knockdown);
    arc.ArchiveBool(&canfall);
    arc.ArchiveBool(&falling);

    arc.ArchiveInteger(&feetfalling);
    arc.ArchiveVector(&falldir);

    arc.ArchiveBool(&mediumimpact);
    arc.ArchiveBool(&hardimpact);

    arc.ArchiveBoolean(&music_forced);

    arc.ArchiveRaw(&last_ucmd, sizeof(usercmd_t));
    arc.ArchiveRaw(&last_eyeinfo, sizeof(usereyes_t));

    arc.ArchiveFloat(&animheight);

    arc.ArchiveVector(&yaw_forward);
    arc.ArchiveVector(&yaw_left);

    arc.ArchiveSafePointer(&atobject);
    arc.ArchiveFloat(&atobject_dist);
    arc.ArchiveVector(&atobject_dir);

    arc.ArchiveSafePointer(&toucheduseanim);
    arc.ArchiveInteger(&useanim_numloops);
    arc.ArchiveSafePointer(&useitem_in_use);

    arc.ArchiveFloat(&move_left_vel);
    arc.ArchiveFloat(&move_right_vel);
    arc.ArchiveFloat(&move_backward_vel);
    arc.ArchiveFloat(&move_forward_vel);
    arc.ArchiveFloat(&move_up_vel);
    arc.ArchiveFloat(&move_down_vel);
    arc.ArchiveInteger(&moveresult);

    arc.ArchiveFloat(&damage_multiplier);

    arc.ArchiveString(&waitForState);
    arc.ArchiveInteger(&m_iNumObjectives);
    arc.ArchiveInteger(&m_iObjectivesCompleted);

    for (int i = 0; i < MAX_TRAILS; i++) {
        arc.ArchiveVector(&mvTrail[i]);
    }

    for (int i = 0; i < MAX_TRAILS; i++) {
        arc.ArchiveVector(&mvTrailEyes[i]);
    }

    arc.ArchiveInteger(&mCurTrailOrigin);
    arc.ArchiveInteger(&mLastTrailTime);

    arc.ArchiveInteger(&m_iNumHitsTaken);
    arc.ArchiveInteger(&m_iNumEnemiesKilled);
    arc.ArchiveInteger(&m_iNumObjectsDestroyed);
    arc.ArchiveInteger(&m_iNumShotsFired);
    arc.ArchiveInteger(&m_iNumHits);
    arc.ArchiveInteger(&m_iNumHeadShots);
    arc.ArchiveInteger(&m_iNumTorsoShots);
    arc.ArchiveInteger(&m_iNumLeftLegShots);
    arc.ArchiveInteger(&m_iNumRightLegShots);
    arc.ArchiveInteger(&m_iNumGroinShots);
    arc.ArchiveInteger(&m_iNumLeftArmShots);
    arc.ArchiveInteger(&m_iNumRightArmShots);

    // Added in 2.30
    //====
    ArchiveEnum(m_jailstate, jailstate_t);
    arc.ArchiveString(&m_sDmPrimary);
    arc.ArchiveBool(&m_bIsInJail);
    //====

    arc.ArchiveFloat(&m_fLastDeltaTime);

    // Added in 2.0
    //====
    arc.ArchiveFloat(&m_fLastSprintTime);
    arc.ArchiveBool(&m_bHasJumped);
    //====

    if (arc.Saving()) {
        if (currentState_Legs) {
            tempStr = currentState_Legs->getName();
        } else {
            tempStr = "NULL";
        }
        arc.ArchiveString(&tempStr);

        if (currentState_Torso) {
            tempStr = currentState_Torso->getName();
        } else {
            tempStr = "NULL";
        }
        arc.ArchiveString(&tempStr);
    } else {
        statemap_Legs = GetStatemap(
            str(g_statefile->string) + "_Legs.st", (Condition<Class> *)m_conditions, &legs_conditionals, false
        );
        statemap_Torso = GetStatemap(
            str(g_statefile->string) + "_Torso.st", (Condition<Class> *)m_conditions, &torso_conditionals, false
        );

        arc.ArchiveString(&tempStr);
        if (tempStr != "NULL") {
            currentState_Legs = statemap_Legs->FindState(tempStr);
        } else {
            currentState_Legs = NULL;
        }
        arc.ArchiveString(&tempStr);
        if (tempStr != "NULL") {
            currentState_Torso = statemap_Torso->FindState(tempStr);
        } else {
            currentState_Torso = NULL;
        }

        for (int i = 1; i <= legs_conditionals.NumObjects(); i++) {
            Conditional *c = legs_conditionals.ObjectAt(i);

            if (Q_stricmp(c->getName(), "PAIN") && !c->parmList.NumObjects()) {
                m_pLegsPainCond = c;
                break;
            }
        }

        for (int i = 1; i <= torso_conditionals.NumObjects(); i++) {
            Conditional *c = torso_conditionals.ObjectAt(i);

            if (Q_stricmp(c->getName(), "PAIN") && !c->parmList.NumObjects()) {
                m_pTorsoPainCond = c;
                break;
            }
        }
    }

    if (arc.Loading()) {
        UpdateWeapons();
        SetViewAngles(v_angle);
    }

    //
    // Added in OPM
    //
    arc.ArchiveBool(&m_bFrozen);

    for (int i = 0; i < MAX_SPEED_MULTIPLIERS; i++) {
        arc.ArchiveFloat(&speed_multiplier[i]);
    }

    if (arc.Loading()) {
        InitModelFps();
    }

    arc.ArchiveBool(&animDoneVM);
    arc.ArchiveFloat(&m_fVMAtime);
}

inline Camera *Player::CurrentCamera(void)
{
    return camera;
}

inline void Player::CameraCut(void)
{
    //
    // toggle the camera cut bit
    //
    client->ps.camera_flags = ((client->ps.camera_flags & CF_CAMERA_CUT_BIT) ^ CF_CAMERA_CUT_BIT)
                            | (client->ps.camera_flags & ~CF_CAMERA_CUT_BIT);
}

inline void Player::CameraCut(Camera *ent)
{
    if (ent == camera) {
        // if the camera we are currently looking through cut, than toggle the cut bits
        CameraCut();
    }
}

inline void Player::SetCamera(Camera *ent, float switchTime)
{
    camera                 = ent;
    client->ps.camera_time = switchTime;
    if (switchTime <= 0.0f) {
        CameraCut();
    }
}
