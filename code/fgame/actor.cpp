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

// actor.cpp: Base class for character AI.

#include "g_local.h"
#include "actor.h"
#include "scriptthread.h"
#include "scriptclass.h"
#include "doors.h"
#include "gibs.h"
#include "misc.h"
#include "specialfx.h"
#include "object.h"
#include "scriptslave.h"
#include "explosion.h"
#include "misc.h"
#include "playerstart.h"
#include "characterstate.h"
#include "weaputils.h"
#include "player.h"
#include "bg_local.h"
#include "weapturret.h"
#include "sentient.h"
#include "g_phys.h"
#include "debuglines.h"
#include "scriptexception.h"
#include "parm.h"
#include "../qcommon/tiki.h"
#include "smokesprite.h"

#include <cmath>
#include "g_hzmdiag.h" // HZM coop [sofix] sv_hzmHitchLog

extern Vector PLAYER_BASE_MIN;
extern Vector PLAYER_BASE_MAX;

bool bEntinfoInit = false;

cvar_t *g_showinfo;

const char *gAmericanVoices[] = {"a", "c", "h"};
const char *gGermanVoices[]   = {"a", "c", "d"};

static const float DEFAULT_NEARBY_SQUAD_DIST = 1024;
static const float MIN_BADPLACE_UPDATE_DIST  = 256;

Event EV_Actor_SetGun
(
    "gun",
    EV_DEFAULT,
    "s",
    "s",
    "specifies the gun to use",
    EV_NORMAL
);
Event EV_Actor_SetGun2
(
    "gun",
    EV_DEFAULT,
    "s",
    "s",
    "specifies the gun to use",
    EV_SETTER
);
Event EV_Actor_GetGun
(
    "gun",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets the gun to being used",
    EV_GETTER
);
Event EV_Actor_WeaponInternal
(
    "weapon_internal",
    EV_DEFAULT,
    "s",
    "s",
    "internal use",
    EV_NORMAL
);
Event EV_Actor_TestAnim
(
    "testanim",
    EV_DEFAULT,
    NULL,
    NULL,
    "",
    EV_NORMAL
);
Event EV_Actor_GetGunOff
(
    "gunoff",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get the angle in degrees between the barrel of the gun the Actor holds and the line to his target, -1 without a gun "
    "or a target",
    EV_GETTER
);
Event EV_Actor_DistToEnemy
(
    "distancetoenemy",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get the distance from the Actor to its enemy",
    EV_GETTER
);
Event EV_Actor_MoveTo
(
    "moveto",
    EV_DEFAULT,
    "ss",
    "anim dest",
    "Specify the location to move to, with animation anim.",
    EV_NORMAL
);
Event EV_Actor_WalkTo
(
    "walkto",
    EV_DEFAULT,
    "s",
    "dest",
    "Specify the location to walk to.",
    EV_NORMAL
);
Event EV_Actor_RunTo
(
    "runto",
    EV_DEFAULT,
    "s",
    "dest",
    "Specify the location to run to.",
    EV_NORMAL
);
Event EV_Actor_CrouchTo
(
    "crouchto",
    EV_DEFAULT,
    "s",
    "dest",
    "Specify the location to crouch to.",
    EV_NORMAL
);
Event EV_Actor_CrawlTo
(
    "crawlto",
    EV_DEFAULT,
    "s",
    "dest",
    "Specify the location to crawl to.",
    EV_NORMAL
);
Event EV_Actor_AimAt
(
    "aimat",
    EV_DEFAULT,
    "s",
    "target",
    "Specify the target to aim at.",
    EV_NORMAL
);
Event EV_Actor_Follow
(
    "follow",
    EV_DEFAULT,
    "e",
    "entity",
    "Specify the entity to follow.",
    EV_NORMAL
);
Event EV_Actor_DeathEmbalm
(
    "deathembalm",
    EV_DEFAULT,
    NULL,
    NULL,
    "preps the dead actor for turning nonsolid gradually over time",
    EV_NORMAL
);
Event EV_Actor_Anim
(
    "anim",
    EV_DEFAULT,
    "s",
    "name",
    "Play animation.",
    EV_NORMAL
);
Event EV_Actor_Anim_Scripted
(
    "anim_scripted",
    EV_DEFAULT,
    "s",
    "name",
    "Play scripted animation.",
    EV_NORMAL
);
Event EV_Actor_Anim_Noclip
(
    "anim_noclip",
    EV_DEFAULT,
    "s",
    "name",
    "Play noclip animation.",
    EV_NORMAL
);
Event EV_Actor_Anim_Attached
(
    "anim_attached",
    EV_DEFAULT,
    "s",
    "name",
    "Play attached animation.",
    EV_NORMAL
);
Event EV_Actor_AnimLoop
(
    "animloop",
    EV_DEFAULT,
    "s",
    "name",
    "Loop animation.",
    EV_NORMAL
);
Event EV_Actor_AnimScript
(
    "animscript",
    EV_DEFAULT,
    "s",
    "name",
    "Play the animation script",
    EV_NORMAL
);
Event EV_Actor_AnimScript_Scripted
(
    "animscript_scripted",
    EV_DEFAULT,
    "s",
    "name",
    "Play the scripted animation script",
    EV_NORMAL
);
Event EV_Actor_AnimScript_Noclip
(
    "animscript_noclip",
    EV_DEFAULT,
    "s",
    "name",
    "Play the noclip animation script",
    EV_NORMAL
);
// Added in 2.0
//====
Event EV_Actor_AnimScript_Attached
(
    "animscript_attached",
    EV_DEFAULT,
    "s",
    "name",
    "Play a noclip animation even when attached",
    EV_NORMAL
);
//====
Event EV_Actor_Reload_mg42
(
    "reload_mg42",
    EV_DEFAULT,
    NULL,
    NULL,
    "Reload the mg42 - only used by machinegunner",
    EV_NORMAL
);
Event EV_Actor_Dumb
(
    "dumb",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make Actor dumb.",
    EV_NORMAL
);
Event EV_Actor_Physics_On
(
    "physics_on",
    EV_DEFAULT,
    NULL,
    NULL,
    "turn physics on.",
    EV_NORMAL
);
Event EV_Actor_Physics_Off
(
    "physics_off",
    EV_DEFAULT,
    NULL,
    NULL,
    "turn physics off.",
    EV_NORMAL
);
Event EV_Actor_SetAnim
(
    "setanim",
    EV_DEFAULT,
    "sifs",
    "anim slot weight flagged",
    "Set animation slot",
    EV_NORMAL
);
Event EV_Actor_SetAnimLength
(
    "setanimlength",
    EV_DEFAULT,
    "f",
    "time",
    "Set the maximum time an animation will play",
    EV_NORMAL
);
Event EV_Actor_EndActionAnim
(
    "endactionanim",
    EV_DEFAULT,
    "",
    "",
    "End any aiming/action animation which is currently playing",
    EV_NORMAL
);
Event EV_Actor_SetMotionAnim
(
    "setmotionanim",
    EV_DEFAULT,
    "s",
    "anim",
    "Set motion animation (handler scripts only)",
    EV_NORMAL
);
Event EV_Actor_SetAimMotionAnim
(
    "setaimmotionanim",
    EV_DEFAULT,
    "ss",
    "anim_crouch anim_stand",
    "Set aim motion animation (handler scripts only)",
    EV_NORMAL
);
Event EV_Actor_SetActionAnim
(
    "setactionanim",
    EV_DEFAULT,
    "sff",
    "base_anim lower_limit upper_limit",
    "Set the base action animation and range that they cover",
    EV_NORMAL
);
Event EV_Actor_UpperAnim
(
    "upperanim",
    EV_DEFAULT,
    "s",
    "anim",
    "Set the upper body animation",
    EV_NORMAL
);
Event EV_Actor_SetUpperAnim
(
    "setupperanim",
    EV_DEFAULT,
    "s",
    "anim",
    "Set the upper body animation - used by animation script only",
    EV_NORMAL
);
Event EV_Actor_SetCrossblendTime
(
    "blendtime",
    EV_DEFAULT,
    NULL,
    NULL,
    "Set the crossblend time to something other than the default, in seconds",
    EV_SETTER
);
Event EV_Actor_GetCrossblendTime
(
    "blendtime",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get the crossblend time",
    EV_GETTER
);
Event EV_Actor_SetPosition
(
    "position",
    EV_DEFAULT,
    NULL,
    NULL,
    "The Position the Actor wants to be and should animate towards",
    EV_SETTER
);
Event EV_Actor_GetPosition
(
    "position",
    EV_DEFAULT,
    NULL,
    NULL,
    "The Position the Actor wants to be and should animate towards",
    EV_GETTER
);
Event EV_Actor_SetEmotion
(
    "emotion",
    EV_DEFAULT,
    NULL,
    NULL,
    "The method of setting the facial expression of the Actor",
    EV_SETTER
);
Event EV_Actor_SetAnimFinal
(
    "animfinal",
    EV_DEFAULT,
    NULL,
    NULL,
    "Whether the animation was successfully finished",
    EV_SETTER
);
Event EV_Actor_GetWeaponType
(
    "weapontype",
    EV_DEFAULT,
    NULL,
    NULL,
    "The Weapon Type of the Actor",
    EV_GETTER
);
Event EV_Actor_GetWeaponGroup
(
    "weapongroup",
    EV_DEFAULT,
    NULL,
    NULL,
    "Specifies weapon animation set to use in anim scripts",
    EV_GETTER
);
Event EV_Entity_Start
(
    "entitystart",
    EV_DEFAULT,
    NULL,
    NULL,
    "Initialize a Actor.",
    EV_NORMAL
);
Event EV_Actor_HeadLookLimit
(
    "headlooklimit",
    EV_DEFAULT,
    "fI",
    "yaw_limit notorso",
    "HZM coop: how far the head turns for a look (degrees either way, 60 = stock, max 170); notorso 1 keeps the body "
    "(torso controller) out of the look, so only the head turns. -1 = no look controllers at all (the clips own the "
    "head and body).",
    EV_NORMAL
);
Event EV_Actor_LookAt
(
    "lookat",
    EV_DEFAULT,
    "e",
    "entity",
    "The actor will look at this entity.",
    EV_NORMAL
);
Event EV_Actor_EyesLookAt
(
    "eyeslookat",
    EV_DEFAULT,
    "e",
    "entity",
    "The actor will look at this entity.",
    EV_NORMAL
);
Event EV_Actor_PointAt
(
    "pointat",
    EV_DEFAULT,
    "e",
    "entity",
    "The actor will point at this entity.",
    EV_NORMAL
);
Event EV_Actor_TurnTo
(
    "turnto",
    EV_DEFAULT,
    "e",
    "entity",
    "The actor will turn to this entity.",
    EV_NORMAL
);
Event EV_Actor_SetTurnDoneError
(
    "turndoneerror",
    EV_DEFAULT,
    "f",
    "error",
    "The error amount that turndone will occur for the turnto command.",
    EV_NORMAL
);
Event EV_Actor_SetTurnDoneError2
(
    "turndoneerror",
    EV_DEFAULT,
    "f",
    "error",
    "The error amount that turndone will occur for the turnto command.",
    EV_SETTER
);
Event EV_Actor_GetTurnDoneError
(
    "turndoneerror",
    EV_DEFAULT,
    NULL,
    NULL,
    "The error amount that turndone will occur for the turnto command.",
    EV_GETTER
);
Event EV_Actor_IdleSayAnim
(
    "idlesay",
    EV_DEFAULT,
    "s",
    "animation",
    "The name of an idle dialog animation to play",
    EV_NORMAL
);
Event EV_Actor_SayAnim
(
    "say",
    EV_DEFAULT,
    "s",
    "animation",
    "The name of a dialog animation to play",
    EV_NORMAL
);
Event EV_Actor_SetSayAnim
(
    "setsay",
    EV_DEFAULT,
    "s",
    "animation",
    "The name of a dialog animation to play - used by animation script only",
    EV_NORMAL
);
Event EV_Actor_DamagePuff
(
    "damagepuff",
    EV_DEFAULT,
    "vv",
    "position direction",
    "Spawns a puff of 'blood' smoke at the specified location in the specified direction.",
    EV_NORMAL
);
Event EV_Actor_SetAngleYawSpeed
(
    "turnspeed",
    EV_DEFAULT,
    "f",
    "speed",
    "The turn speed of the actor.",
    EV_SETTER
);
Event EV_Actor_SetAngleYawSpeed2
(
    "turnspeed",
    EV_DEFAULT,
    "f",
    "speed",
    "The turn speed of the actor.",
    EV_NORMAL
);
Event EV_Actor_GetAngleYawSpeed
(
    "turnspeed",
    EV_DEFAULT,
    NULL,
    NULL,
    "The turn speed of the actor.",
    EV_GETTER
);
Event EV_Actor_SetAimTarget
(
    "setaimtarget",
    EV_DEFAULT,
    "ei",
    "entity bMakeEnemy",
    "Sets the primary weapon's aim target. if you pass a 1 for p2, the target will become the current enemy...",
    EV_NORMAL
);
Event EV_Actor_ReadyToFire
(
    "ReadyToFire",
    EV_DEFAULT,
    NULL,
    NULL,
    "Returns if ready to fire",
    EV_RETURN
);
Event EV_Actor_AIOff
(
    "ai_off",
    EV_DEFAULT,
    NULL,
    NULL,
    "Turns the AI off for this actor.",
    EV_NORMAL
);
Event EV_Actor_AIOn
(
    "ai_on",
    EV_DEFAULT,
    NULL,
    NULL,
    "Turns the AI on for this actor.",
    EV_NORMAL
);
Event EV_Actor_GetSight
(
    "sight",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the vision distance of the actor.",
    EV_GETTER
);
Event EV_Actor_SetSight
(
    "sight",
    EV_DEFAULT,
    "f",
    "max_sight_range",
    "Sets the vision distance of the actor.",
    EV_SETTER
);
Event EV_Actor_SetSight2
(
    "sight",
    EV_DEFAULT,
    "f",
    "max_sight_range",
    "Sets the vision distance of the actor.",
    EV_NORMAL
);
Event EV_Actor_GetHearing
(
    "hearing",
    EV_DEFAULT,
    "f",
    "radius",
    "The hearing radius of the actor",
    EV_GETTER
);
Event EV_Actor_SetHearing
(
    "hearing",
    EV_DEFAULT,
    "f",
    "radius",
    "The hearing radius of the actor",
    EV_NORMAL
);
Event EV_Actor_SetHearing2
(
    "hearing",
    EV_DEFAULT,
    "f",
    "radius",
    "The hearing radius of the actor",
    EV_SETTER
);
Event EV_Actor_GetFov
(
    "fov",
    EV_DEFAULT,
    NULL,
    NULL,
    "The fov angle of the actor",
    EV_GETTER
);
Event EV_Actor_SetFov
(
    "fov",
    EV_DEFAULT,
    "f",
    "angle",
    "The fov angle of the actor",
    EV_NORMAL
);
Event EV_Actor_SetFov2
(
    "fov",
    EV_DEFAULT,
    "f",
    "angle",
    "The fov angle of the actor",
    EV_SETTER
);
Event EV_Actor_SetTypeIdle
(
    "type_idle",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the idle type of the actor.",
    EV_NORMAL
);
Event EV_Actor_SetTypeIdle2
(
    "type_idle",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the idle type of the actor.",
    EV_SETTER
);
Event EV_Actor_GetTypeIdle
(
    "type_idle",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the idle type of the actor.",
    EV_GETTER
);
Event EV_Actor_SetTypeAttack
(
    "type_attack",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the attack type of the actor.",
    EV_NORMAL
);
Event EV_Actor_SetTypeAttack2
(
    "type_attack",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the attack type of the actor.",
    EV_SETTER
);
Event EV_Actor_GetTypeAttack
(
    "type_attack",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the attack type of the actor.",
    EV_GETTER
);
Event EV_Actor_SetTypeDisguise
(
    "type_disguise",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the disguise type of the actor.",
    EV_NORMAL
);
Event EV_Actor_SetTypeDisguise2
(
    "type_disguise",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the disguise type of the actor.",
    EV_SETTER
);
Event EV_Actor_GetTypeDisguise
(
    "type_disguise",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the disguise type of the actor.",
    EV_GETTER
);
Event EV_Actor_SetDisguiseLevel
(
    "disguise_level",
    EV_DEFAULT,
    "i",
    "value",
    "Sets the disguise level of the actor. May be 1 or 2",
    EV_NORMAL
);
Event EV_Actor_SetDisguiseLevel2
(
    "disguise_level",
    EV_DEFAULT,
    "i",
    "value",
    "Sets the disguise level of the actor. May be 1 or 2",
    EV_SETTER
);
Event EV_Actor_GetDisguiseLevel
(
    "disguise_level",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the disguise level of the actor. May be 1 or 2",
    EV_GETTER
);
Event EV_Actor_SetTypeGrenade
(
    "type_grenade",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the grenade type of the actor.",
    EV_NORMAL
);
Event EV_Actor_SetTypeGrenade2
(
    "type_grenade",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the grenade type of the actor.",
    EV_SETTER
);
Event EV_Actor_GetTypeGrenade
(
    "type_grenade",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the grenade type of the actor.",
    EV_GETTER
);
Event EV_Actor_SetTypePain
(
    "type_pain",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the pain type of the actor.",
    EV_NORMAL
);
Event EV_Actor_SetTypePain2
(
    "type_pain",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the pain type of the actor.",
    EV_SETTER
);
Event EV_Actor_SetTypeKilled
(
    "type_killed",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the killed type of the actor.",
    EV_NORMAL
);
Event EV_Actor_SetTypeKilled2
(
    "type_killed",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the killed type of the actor.",
    EV_SETTER
);
Event EV_Actor_SetTypeCurious
(
    "type_curious",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the curious type of the actor.",
    EV_NORMAL
);
Event EV_Actor_SetTypeCurious2
(
    "type_curious",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the curious type of the actor.",
    EV_SETTER
);
Event EV_Actor_SetAIProneProbability
(
    "aipronechance",
    EV_DEFAULT,
    "f",
    "value",
    "Sets the probability of the actor going prone (not implemented).",
    EV_NORMAL
);
Event EV_Actor_SetAIProneProbability2
(
    "aipronechance",
    EV_DEFAULT,
    "f",
    "value",
    "Sets the probability of the actor going prone (not implemented).",
    EV_SETTER
);
Event EV_Actor_SetAICrouchProbability
(
    "aicrouchchance",
    EV_DEFAULT,
    "f",
    "value",
    "Sets the probability of the actor crouching (not implemented).",
    EV_NORMAL
);
Event EV_Actor_SetAICrouchProbability2
(
    "aicrouchchance",
    EV_DEFAULT,
    "f",
    "value",
    "Sets the probability of the actor crouching (not implemented).",
    EV_SETTER
);
Event EV_Actor_SetPatrolPath
(
    "patrolpath",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the patrol path for the actor (must have type set to patrol for effect)",
    EV_NORMAL
);
Event EV_Actor_SetPatrolPath2
(
    "patrolpath",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the patrol path for the actor (must have type set to patrol for effect)",
    EV_SETTER
);
Event EV_Actor_GetPatrolPath
(
    "patrolpath",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the name of the patrol path for the actor (must have type set to patrol for effect)",
    EV_GETTER
);
Event EV_Actor_SetPatrolWaitTrigger
(
    "waittrigger",
    EV_DEFAULT,
    "b",
    "bool",
    "If true, patrol guys and running men wait until triggered to move",
    EV_NORMAL
);
Event EV_Actor_SetPatrolWaitTrigger2
(
    "waittrigger",
    EV_DEFAULT,
    "b",
    "bool",
    "If true, patrol guys and running men wait until triggered to move",
    EV_SETTER
);
Event EV_Actor_GetPatrolWaitTrigger
(
    "waittrigger",
    EV_DEFAULT,
    NULL,
    NULL,
    "If true, patrol guys and running men wait until triggered to move",
    EV_GETTER
);
Event EV_Actor_SetAlarmNode
(
    "alarmnode",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the alarm node for the actor (must have type set to alarm for effect)",
    EV_NORMAL
);
Event EV_Actor_SetAlarmNode2
(
    "alarmnode",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the alarm node for the actor (must have type set to alarm for effect)",
    EV_SETTER
);
Event EV_Actor_GetAlarmNode
(
    "alarmnode",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the name of the alarm node for the actor (must have type set to alarm for effect)",
    EV_GETTER
);
// Added in 2.30
//====
Event EV_Actor_SetPreAlarmThread
(
    "prealarmthread",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the pre alarm thread for the actor (must have type set to alarm for effect)",
    EV_NORMAL
);
Event EV_Actor_SetPreAlarmThread2
(
    "prealarmthread",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the pre alarm thread for the actor (must have type set to alarm for effect)",
    EV_SETTER
);
//====
Event EV_Actor_SetAlarmThread
(
    "alarmthread",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the alarm thread for the actor (must have type set to alarm for effect)",
    EV_NORMAL
);
Event EV_Actor_SetAlarmThread2
(
    "alarmthread",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the alarm thread for the actor (must have type set to alarm for effect)",
    EV_SETTER
);
Event EV_Actor_GetAlarmThread
(
    "alarmthread",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the name of the alarm thread for the actor (must have type set to alarm for effect)",
    EV_GETTER
);
Event EV_Actor_SetDisguiseAcceptThread
(
    "disguise_accept_thread",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the thread for the actor to start when accepting papers",
    EV_NORMAL
);
Event EV_Actor_SetDisguiseAcceptThread2
(
    "disguise_accept_thread",
    EV_DEFAULT,
    "s",
    "value",
    "Sets the name of the thread for the actor to start when accepting papers",
    EV_SETTER
);
Event EV_Actor_GetDisguiseAcceptThread
(
    "disguise_accept_thread",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the name of the thread for the actor to start when accepting papers",
    EV_GETTER
);
Event EV_Actor_SetAccuracy
(
    "accuracy",
    EV_DEFAULT,
    "f",
    "value",
    "Set percent to hit",
    EV_NORMAL
);
Event EV_Actor_SetAccuracy2
(
    "accuracy",
    EV_DEFAULT,
    "f",
    "value",
    "Set percent to hit",
    EV_SETTER
);
Event EV_Actor_GetAccuracy
(
    "accuracy",
    EV_DEFAULT,
    NULL,
    NULL,
    "Set percent to hit",
    EV_GETTER
);
Event EV_Actor_SetMinDistance
(
    "mindist",
    EV_DEFAULT,
    "f",
    "distance",
    "Sets the minimum distance the AI tries to keep between itself and the player",
    EV_NORMAL
);
Event EV_Actor_SetMinDistance2
(
    "mindist",
    EV_DEFAULT,
    "f",
    "distance",
    "Sets the minimum distance the AI tries to keep between itself and the player",
    EV_SETTER
);
Event EV_Actor_GetMinDistance
(
    "mindist",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the minimum distance the AI tries to keep between itself and the player",
    EV_GETTER
);
Event EV_Actor_SetMaxDistance
(
    "maxdist",
    EV_DEFAULT,
    "f",
    "distance",
    "Sets the maximum distance the AI tries to allow between itself and the player",
    EV_NORMAL
);
Event EV_Actor_SetMaxDistance2
(
    "maxdist",
    EV_DEFAULT,
    "f",
    "distance",
    "Sets the maximum distance the AI tries to allow between itself and the player",
    EV_SETTER
);
Event EV_Actor_GetMaxDistance
(
    "maxdist",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the maximum distance the AI tries to keep between itself and the player",
    EV_GETTER
);
Event EV_Actor_GetLeash
(
    "leash",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the maximum distance the AI will wander from its leash home",
    EV_GETTER
);
Event EV_Actor_SetLeash
(
    "leash",
    EV_DEFAULT,
    "f",
    "distance",
    "Sets the maximum distance the AI will wander from its leash home",
    EV_SETTER
);
// [eafull r5, EA FIDELITY C317] HZM cover leash
Event EV_Actor_GetCoverLeash
(
    "coverleash",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM: gets the distance from coverhome within which the AI picks cover (0 = the leash)",
    EV_GETTER
);
Event EV_Actor_SetCoverLeash
(
    "coverleash",
    EV_DEFAULT,
    "f",
    "distance",
    "HZM: sets the distance from coverhome within which the AI picks cover (0 = the leash)",
    EV_SETTER
);
Event EV_Actor_GetCoverHome
(
    "coverhome",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM: gets the centre of the cover leash",
    EV_GETTER
);
Event EV_Actor_SetCoverHome
(
    "coverhome",
    EV_DEFAULT,
    "v",
    "origin",
    "HZM: sets the centre of the cover leash",
    EV_SETTER
);
Event EV_Actor_SetLeash2
(
    "leash",
    EV_DEFAULT,
    "f",
    "distance",
    "Sets the maximum distance the AI will wander from its leash home",
    EV_NORMAL
);
Event EV_Actor_GetInterval
(
    "interval",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the distance AI tries to keep between squadmates while moving.",
    EV_GETTER
);
Event EV_Actor_SetInterval
(
    "interval",
    EV_DEFAULT,
    "f",
    "distance",
    "Sets the distance AI tries to keep between squadmates while moving.",
    EV_SETTER
);
Event EV_Actor_SetInterval2
(
    "interval",
    EV_DEFAULT,
    "f",
    "distance",
    "Sets the distance AI tries to keep between squadmates while moving.",
    EV_NORMAL
);
Event EV_Actor_GetRunAnim
(
    "GetRunAnim",
    EV_DEFAULT,
    NULL,
    NULL,
    "Internal usage",
    EV_RETURN
);
Event EV_Actor_GetWalkAnim
(
    "GetWalkAnim",
    EV_DEFAULT,
    NULL,
    NULL,
    "Internal usage",
    EV_RETURN
);
Event EV_Actor_GetAnimName
(
    "animname",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the animname.",
    EV_GETTER
);
Event EV_Actor_SetAnimName
(
    "animname",
    EV_DEFAULT,
    NULL,
    NULL,
    "Sets the animname.",
    EV_SETTER
);
Event EV_Actor_SetDisguiseRange
(
    "disguise_range",
    EV_DEFAULT,
    "f",
    "range_in_units",
    "Sets the maximum distance for disguise behavior to get triggered",
    EV_SETTER
);
Event EV_Actor_SetDisguiseRange2
(
    "disguise_range",
    EV_DEFAULT,
    "f",
    "range_in_units",
    "Sets the maximum distance for disguise behavior to get triggered",
    EV_NORMAL
);
Event EV_Actor_GetDisguiseRange
(
    "disguise_range",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the maximum distance for disguise behavior to get triggered",
    EV_GETTER
);
Event EV_Actor_SetDisguisePeriod
(
    "disguise_period",
    EV_DEFAULT,
    "f",
    "period_in_seconds",
    "Sets the time between the end of one disguise behavior and start of the next",
    EV_SETTER
);
Event EV_Actor_SetDisguisePeriod2
(
    "disguise_period",
    EV_DEFAULT,
    "f",
    "period_in_seconds",
    "Sets the time between the end of one disguise behavior and start of the next",
    EV_NORMAL
);
Event EV_Actor_GetDisguisePeriod
(
    "disguise_period",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the time between the end of one disguise behavior and start of the next",
    EV_GETTER
);
Event EV_Actor_AttackPlayer
(
    "attackplayer",
    EV_DEFAULT,
    NULL,
    NULL,
    "Force Actor to attack the player",
    EV_NORMAL
);
// HZM coop: like attackplayer but for an arbitrary sentient. Needed so allied AI
// (paratroopers) can be handed officer-wave enemies: waves are hard-locked onto players
// and never damage AI, so the damage-driven notice path never fires on either side.
Event EV_Actor_AttackEntity
(
    "attackentity",
    EV_DEFAULT,
    "e",
    "target",
    "Force Actor to attack the given sentient",
    EV_NORMAL
);
/* [HZM coop 2026-08-15, bug-1815] BOUNDING OVERWATCH permission slip.
   Script (aisquad.scr) grants a short window in which this actor may relocate between cover.
   The engine's cover relocation (bug-1813) is otherwise a per-actor timer with an effectively
   random phase, so a squad can relocate all at once - leaving a lull with nobody firing - or a
   man can break cover while the player has the angle. With coop_aiBound on, the engine relocates
   only inside a granted window, so the SQUAD decides who moves and who keeps shooting. */
// HZM coop [sqattack 2026-11-24] the squad ATTACK command (coop_mod/squadcmd.scr): fight this target for N seconds
// (0 or no target = clear). While it lasts the target is his enemy; when it is out of sight but he has a line to the
// cover in front of it (a standing eye's trace reaches over half way), he stays in the attack and fires at its spot -
// suppression - instead of the turret think's retarget / reposition. Never set by anything else: behaviour unchanged.
Event EV_Actor_CoopAttackOrder
(
    "coop_attackorder",
    EV_DEFAULT,
    "eF",
    "target seconds",
    "HZM coop: squad attack order on target for seconds (default 20; 0 clears)",
    EV_NORMAL
);
// HZM coop [eatactic 2026-11-24] Dying Breath FixedFire: 1 = the turret think never side-steps (coop_mod/eatactic.scr)
Event EV_Actor_CoopFixedFire
(
    "coop_fixedfire",
    EV_DEFAULT,
    "i",
    "on",
    "HZM coop: 1 = no turret side-steps (the EA disc FixedFire soldier holds his spot); 0 = stock",
    EV_NORMAL
);
// HZM coop [eatactic 2026-11-24] the original's cover side-step and NPC burst (coop_mod/eatactic.scr, anim/ea_cover.scr);
// both only on a man with coop_fixedfire set (the EA disc map's soldiers)
Event EV_Actor_CoopCoverSlide
(
    "coop_coverslide",
    EV_DEFAULT,
    "vff",
    "dir dist speed",
    "HZM coop: slide dist units along dir at speed u/s under the playing animation (EA disc cover side-step)",
    EV_NORMAL
);
Event EV_Actor_GetCoopCoverSlide
(
    "coop_coverslide",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: units of the current cover slide still to go (0 = none)",
    EV_GETTER
);
Event EV_Actor_CoopEaBurst
(
    "coop_eaburst",
    EV_DEFAULT,
    "if",
    "rounds interval",
    "HZM coop: rounds per burst and seconds between rounds for this man (0 0 = the gun's real-rate row)",
    EV_NORMAL
);
Event EV_Actor_CoopDiscGrenade
(
    "coop_discgrenade",
    EV_DEFAULT,
    "ii",
    "lefthand straightkick",
    "HZM coop: a disc soldier throws a grenade back from his left hand / kicks it straight ahead (0 0 = stock)",
    EV_NORMAL
);
Event EV_Actor_CoopFlStop
(
    "coop_flstop",
    EV_DEFAULT,
    "ff",
    "dist secs",
    "HZM coop: a disc soldier's path-goal stop starts dist units out, lasts secs and moves by the stop clip (0 0 = stock)",
    EV_NORMAL
);
Event EV_Actor_CoopDevShot
(
    "coop_devshot",
    EV_DEFAULT,
    "vv",
    "start end",
    "HZM coop TEST ONLY (developer 1) [flfull]: a bullet's own trace (MASK_SHOT_TRIG, the exe's deep hit test) from start "
    "to end; returns the hit location when it strikes this actor, -3 when it strikes something else, -4 nothing",
    EV_RETURN
);
Event EV_Actor_CoopDevGrenade
(
    "coop_devgrenade",
    EV_DEFAULT,
    "v",
    "pos",
    "HZM coop TEST ONLY (developer 1): this actor's live grenade appears at pos, nearly still",
    EV_NORMAL
);
// HZM coop [squadghost 2026-11-30] the squad commands' path probe WITHOUT moving the man: the length of the path the
// engine would give him from where he stands to dest (the same PathSearch call a runto makes, into a scratch ActorPath),
// 0 = no path. Before this, coop_mod/squadcmd.scr::walkDist had to runto the spot and read pathdist 0.3 s later - which
// set him walking and cost 0.3 s a probe, so the cover picker could not run for the hold-to-preview ghosts. ROM cvar
// sv_hzmSqGhost 1 tells a script this game.dll has it (coop_mod/sqgheng.scr is the only caller).
Event EV_Actor_CoopPathLen
(
    "coop_pathlen",
    EV_DEFAULT,
    "v",
    "dest",
    "HZM coop: length of the path from this actor to dest, 0 = none (his own path is not touched)",
    EV_RETURN
);
Event EV_Actor_GetCoopOrderState
(
    "coop_orderstate",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: 0 no attack order, 1 fighting the target in sight, 2 suppressing its spot, 3 no line to it",
    EV_GETTER
);
Event EV_Actor_CoopRelocateOk
(
    "coop_relocateok",
    EV_DEFAULT,
    "f",
    "seconds",
    "HZM coop: permit cover relocation for the next N seconds (bounding overwatch)",
    EV_NORMAL
);

// HZM coop [user 2026-08-24, bug-2091] COUNT A CONVERTED MAN AS DEAD, WITHOUT KILLING HIM.
//
// Maps gate objectives on a PER-ACTOR `local.self waittill death` (m3l1b.scr:1671-1697 threads one
// per bunker defender, each incrementing level.clear_bunker / level.clear_farbunker_gunner).
// Recruiting such an actor removed a body the map was still waiting to see die, and the softlock
// was ABSOLUTE: Sentient::TakeDamage filters same-team damage in every gametype (sentient.cpp:1705),
// so once he is american the player cannot kill him by any means to release the waiter.
//
// bug-2088 could not fix this - it repaired the ARRAY-counting objectives
// (level.coop_actorArray["german"]), which is a different mechanism. Both now work.
//
// `Unregister` is exactly what wakes a `waittill`, and it is what the real death path already uses
// (Actor::Killed :5505, Actor::Remove :12229). Calling it alone releases every waiter without
// touching health, deadflag, think state, the corpse, gore or score - he keeps fighting for you.
//
// Idempotent by construction: each map watcher does `waittill death` -> `++` -> `end`, so it is
// gone after the first release and a genuine death later finds no waiter to double-count.
Event EV_Actor_CoopCountAsDead
(
    "coop_countasdead",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: release every `waittill death` waiter on this actor WITHOUT killing him, so an "
    "objective that counts per-actor deaths still completes after he is recruited (bug-2091)",
    EV_NORMAL
);
Event EV_Actor_SetSoundAwareness
(
    "sound_awareness",
    EV_DEFAULT,
    "f",
    "awareness_percent",
    "sets the awareness of sounds in 0-100 percent chance of hearing a sound withinhalf of the sound's radius' fades "
    "to z"
    "ero outside sound's radius",
    EV_NORMAL
);
Event EV_Actor_SetSoundAwareness2
(
    "sound_awareness",
    EV_DEFAULT,
    "f",
    "awareness_percent",
    "sets the awareness of sounds in 0-100 percent chance of hearing a sound withinhalf of the sound's radius' fades "
    "to z"
    "ero outside sound's radius",
    EV_SETTER
);
Event EV_Actor_GetSoundAwareness
(
    "sound_awareness",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets the awareness of sounds in 0-100 percent chance of hearing a sound withinhalf of the sound's radius' fades "
    "to z"
    "ero outside sound's radius",
    EV_GETTER
);
Event EV_Actor_SetGrenadeAwareness
(
    "gren_awareness",
    EV_DEFAULT,
    "f",
    "awareness_percent",
    "sets the awareness of grenades in 0-100 percent chance of responding to a grenadewhen the AI sees it (applied "
    "once e"
    "very 0.4 seconds)",
    EV_NORMAL
);
Event EV_Actor_SetGrenadeAwareness2
(
    "gren_awareness",
    EV_DEFAULT,
    "f",
    "awareness_percent",
    "sets the awareness of grenades in 0-100 percent chance of responding to a grenadewhen the AI sees it (applied "
    "once e"
    "very 0.4 seconds)",
    EV_SETTER
);
Event EV_Actor_GetGrenadeAwareness
(
    "gren_awareness",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets the awareness of grenades in 0-100 percent chance of responding to a grenadewhen the AI sees it (applied "
    "once e"
    "very 0.4 seconds)",
    EV_GETTER
);
Event EV_Actor_SetTurret
(
    "turret",
    EV_DEFAULT,
    "s",
    "turret",
    "Sets the turret of the actor.",
    EV_NORMAL
);
Event EV_Actor_SetTurret2
(
    "turret",
    EV_DEFAULT,
    "s",
    "turret",
    "Sets the turret of the actor.",
    EV_SETTER
);
Event EV_Actor_GetTurret
(
    "turret",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the turret of the actor.",
    EV_GETTER
);
Event EV_Actor_AttachGrenade
(
    "attachgrenade",
    EV_DEFAULT,
    NULL,
    NULL,
    "Used only by grenade return animations to tell the code when to attach the grenade to the actor",
    EV_NORMAL
);
Event EV_Actor_DetachGrenade
(
    "detachgrenade",
    EV_DEFAULT,
    NULL,
    NULL,
    "Used only by grenade return animations to tell the code when to throw the grenade",
    EV_NORMAL
);
Event EV_Actor_FireGrenade
(
    "fire_grenade",
    EV_DEFAULT,
    NULL,
    NULL,
    "Used only by grenade throw animations to tell the code when to throw a grenade",
    EV_NORMAL
);
Event EV_Actor_EnableEnemy
(
    "enableEnemy",
    EV_DEFAULT,
    NULL,
    NULL,
    "sets enableEnemy variable",
    EV_SETTER
);
Event EV_Actor_EnablePain
(
    "enablePain",
    EV_DEFAULT,
    NULL,
    NULL,
    "sets enablePain variable",
    EV_SETTER
);
Event EV_Actor_SetPainHandler
(
    "painhandler",
    EV_DEFAULT,
    NULL,
    NULL,
    "Sets the current script that will handle pain events",
    EV_SETTER
);
Event EV_Actor_GetPainHandler
(
    "painhandler",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the current script that will handle pain events",
    EV_GETTER
);
Event EV_Actor_SetDeathHandler
(
    "deathhandler",
    EV_DEFAULT,
    NULL,
    NULL,
    "Sets the current script that will handle death events",
    EV_SETTER
);
Event EV_Actor_GetDeathHandler
(
    "deathhandler",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the current script that will handle death events",
    EV_GETTER
);
Event EV_Actor_SetAttackHandler
(
    "attackhandler",
    EV_DEFAULT,
    NULL,
    NULL,
    "Sets the current script that will handle attack events",
    EV_SETTER
);
Event EV_Actor_GetAttackHandler
(
    "attackhandler",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the current script that will handle attack events",
    EV_GETTER
);
Event EV_Actor_SetAmmoGrenade
(
    "ammo_grenade",
    EV_DEFAULT,
    "i",
    "grenade_count",
    "Gives the AI some grenades",
    EV_NORMAL
);
Event EV_Actor_SetAmmoGrenade2
(
    "ammo_grenade",
    EV_DEFAULT,
    "i",
    "grenade_count",
    "Gives the AI some grenades",
    EV_SETTER
);
Event EV_Actor_GetAmmoGrenade
(
    "ammo_grenade",
    EV_DEFAULT,
    NULL,
    NULL,
    "Returns how many grenades an AI has",
    EV_GETTER
);
Event EV_Actor_SetMood
(
    "mood",
    EV_DEFAULT,
    "s",
    "new_mood",
    "sets the AI mood... must be 'bored', 'nervous', 'curious', or 'alert'.",
    EV_SETTER
);
Event EV_Actor_GetMood
(
    "mood",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets the AI mood: 'bored', 'nervous', 'curious', or 'alert'.",
    EV_GETTER
);
Event EV_Actor_SetHeadModel
(
    "headmodel",
    EV_DEFAULT,
    "s",
    "headmodel",
    "sets the head model",
    EV_NORMAL
);
Event EV_Actor_GetHeadModel
(
    "headmodel",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets the head model",
    EV_GETTER
);
Event EV_Actor_SetHeadSkin
(
    "headskin",
    EV_DEFAULT,
    "s",
    "headskin",
    "sets the head skin",
    EV_NORMAL
);
Event EV_Actor_GetHeadSkin
(
    "headskin",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets the head skin",
    EV_GETTER
);
Event EV_Actor_ShareEnemy
(
    "share_enemy",
    EV_DEFAULT,
    NULL,
    NULL,
    "internal code use only - shares an AI's enemy with his squad mates.",
    EV_NORMAL
);
Event EV_Actor_ShareGrenade
(
    "share_grenade",
    EV_DEFAULT,
    NULL,
    NULL,
    "internal code use only - shares an AI's grenade with his squad mates.",
    EV_NORMAL
);
Event EV_Actor_InterruptPoint
(
    "interrupt_point",
    EV_DEFAULT,
    NULL,
    NULL,
    "hint from animation scripts to AI code that now is a good time to switch animations",
    EV_NORMAL
);
Event EV_Actor_SetNoIdle
(
    "no_idle",
    EV_DEFAULT,
    NULL,
    NULL,
    "Specifies if the actor will not go into idle after playing an animation",
    EV_SETTER
);
Event EV_Actor_GetNoIdle
(
    "no_idle",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets if the actor will not go into idle after playing an animation",
    EV_GETTER
);
Event EV_Actor_GetEnemy
(
    "enemy",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get the actor's current enemy",
    EV_GETTER
);
Event EV_Actor_GetMaxNoticeTimeScale
(
    "noticescale",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get the max multiplier in time to notice an enemy (default 100, half as big notices twice as fast)",
    EV_GETTER
);
Event EV_Actor_SetMaxNoticeTimeScale
(
    "noticescale",
    EV_DEFAULT,
    "f",
    "multiplier",
    "Set the max multiplier in time to notice an enemy (default 100, half as big notices twice as fast)",
    EV_SETTER
);
Event EV_Actor_SetMaxNoticeTimeScale2
(
    "noticescale",
    EV_DEFAULT,
    "f",
    "multiplier",
    "Set the max multiplier in time to notice an enemy (default 100, half as big notices twice as fast)",
    EV_NORMAL
);
Event EV_Actor_GetFixedLeash(
    "fixedleash",
    EV_DEFAULT,
    NULL,
    NULL,
    "if non-zero, the leash will never auto-reset; if zero, the leash may auto-reset",
    EV_GETTER
);
Event EV_Actor_SetFixedLeash(
    "fixedleash",
    EV_DEFAULT,
    "f",
    "multiplier",
    "if non-zero, the leash will never auto-reset; if zero, the leash may auto-reset",
    EV_SETTER
);
Event EV_Actor_SetFixedLeash2(
    "fixedleash",
    EV_DEFAULT,
    "f",
    "multiplier",
    "if non-zero, the leash will never auto-reset; if zero, the leash may auto-reset",
    EV_NORMAL
);
// HZM coop [eawire S53]: the decoded EA disc tactic takes cover only through its own choice of point
Event EV_Actor_GetNoForcedCover(
    "noforcedcover",
    EV_DEFAULT,
    NULL,
    NULL,
    "1 if the engine never switches this actor's attack think to cover by itself",
    EV_GETTER
);
Event EV_Actor_SetNoForcedCover(
    "noforcedcover",
    EV_DEFAULT,
    "b",
    "on",
    "if non-zero, the engine never switches this actor's attack think to cover by itself (turret become-cover, suppression cover); default 0",
    EV_SETTER
);
Event EV_Actor_SetNoForcedCover2(
    "noforcedcover",
    EV_DEFAULT,
    "b",
    "on",
    "if non-zero, the engine never switches this actor's attack think to cover by itself (turret become-cover, suppression cover); default 0",
    EV_NORMAL
);
Event EV_Actor_Holster
(
    "holster",
    EV_DEFAULT,
    "i",
    "holster",
    "If non-zero, affects offhand. Holster weapon",
    EV_NORMAL
);
Event EV_Actor_Unholster
(
    "unholster",
    EV_DEFAULT,
    "i",
    "holster",
    "If non-zero, affects offhand. Unholster weapon",
    EV_NORMAL
);
Event EV_Actor_IsEnemyVisible
(
    "is_enemy_visible",
    EV_DEFAULT,
    NULL,
    NULL,
    "0 if the enemy is not currently visible, 1 if he is",
    EV_NORMAL
);
Event EV_Actor_GetEnemyVisibleChangeTime
(
    "enemy_visible_change_time",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get the last time whether or not the enemy is visible changed, in seconds",
    EV_NORMAL
);
// HZM coop [fl110 bug-13692] the spot his attack thinks aim at when the enemy is out of sight (the Frontline turn to
// the enemy turns him there: coop_mod anim/fl_walk.scr mvturn)
Event EV_Actor_GetCoopLastEnemyPos
(
    "coop_lastenemypos",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: the enemy position his attack thinks aim at (m_vLastEnemyPos)",
    EV_GETTER
);
Event EV_Actor_GetLastEnemyVisibleTime
(
    "last_enemy_visible_time",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get the last time the enemy was visible, in seconds",
    EV_NORMAL
);
Event EV_Actor_SetFallHeight
(
    "fallheight",
    EV_DEFAULT,
    "f",
    "height",
    "Set the fallheight",
    EV_SETTER
);
Event EV_Actor_SetFallHeight2
(
    "fallheight",
    EV_DEFAULT,
    "f",
    "height",
    "Set the fallheight",
    EV_NORMAL
);
Event EV_Actor_GetFallHeight
(
    "fallheight",
    EV_DEFAULT,
    NULL,
    NULL,
    "Set the fallheight",
    EV_GETTER
);
Event EV_Actor_CanMoveTo(
    "canmoveto",
    EV_DEFAULT,
    "v",
    "position",
    "returns a boolean if the AI can move to a point; for use in anim scripts",
    EV_RETURN
);
Event EV_Actor_MoveDir
(
    "movedir",
    EV_DEFAULT,
    NULL,
    NULL,
    "Returns a unit vector pointing in the current direction of motion, or zero if not moving.This still has meaning "
    "if v"
    "elocity is zero but the AI is starting to move on a path.",
    EV_GETTER
);
Event EV_Actor_ResetLeash
(
    "resetleash",
    EV_DEFAULT,
    NULL,
    NULL,
    "resets the AI's leash to their current position",
    EV_NORMAL
);
Event EV_Actor_IntervalDir
(
    "intervaldir",
    EV_DEFAULT,
    NULL,
    NULL,
    "the direction the AI would like to move to maintain its interval",
    EV_GETTER
);
Event EV_Actor_Tether
(
    "tether",
    EV_DEFAULT,
    "e",
    "entity",
    "the entity to which the AI's leash should be tethered",
    EV_NORMAL
);
// HZM coop [user 2026-08-26] GETTER for enableEnemy (bug-2117 hunt). Actors were RUNNING TO players
// and standing there: probe read near=3 nearSee=2 nearEnemy=0 - they see the player and never acquire.
// Three coop systems set enableEnemy 0 temporarily (aimaneuver runto, aisquad bounding, aihandler heal
// retreat) and each promises to restore it; a missed restore leaves exactly this symptom. The flag had
// NO getter, and the standing rule from the notarget saga (bug-2064, TRAPS T3) is: a flag with no
// getter cannot be debugged - add the getter FIRST, then measure. EV_GETTER lives in its own command
// list (scriptmaster.cpp:616), so sharing the EV_NORMAL setter's name cannot collide.
Event EV_Actor_GetEnableEnemy(
    "enableEnemy",
    EV_DEFAULT,
    NULL,
    NULL,
    "Returns 1 when this actor may acquire enemies (m_bEnableEnemy), else 0.",
    EV_GETTER
);
Event EV_Actor_GetThinkState(
    "thinkstate",
    EV_DEFAULT,
    NULL,
    NULL,
    "current ai think state; can be void, idle, pain, killed, attack, curious, disguise, or grenade.",
    EV_GETTER
);
Event EV_Actor_GetEnemyShareRange
(
    "enemysharerange",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets the range outside which the AI will not receive notification that a teammate has a new enemy",
    EV_GETTER
);
Event EV_Actor_SetEnemyShareRange
(
    "enemysharerange",
    EV_DEFAULT,
    "f",
    "range",
    "sets the range outside which the AI will not receive notification that a teammate has a new enemy",
    EV_SETTER
);
Event EV_Actor_SetEnemyShareRange2
(
    "enemysharerange",
    EV_DEFAULT,
    "f",
    "range",
    "sets the range outside which the AI will not receive notification that a teammate has a new enemy",
    EV_NORMAL
);
Event EV_Actor_SetWeapon
(
    "weapon",
    EV_DEFAULT,
    "s",
    "weapon_modelname",
    "Sets the weapon.",
    EV_SETTER
);
Event EV_Actor_GetWeapon
(
    "weapon",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the weapon.",
    EV_GETTER
);
Event EV_Actor_GetVoiceType
(
    "voicetype",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the voice type",
    EV_GETTER
);
Event EV_Actor_SetVoiceType
(
    "voicetype",
    EV_DEFAULT,
    NULL,
    NULL,
    "Set voicetype to magic letter postfix",
    EV_NORMAL
);
Event EV_Actor_SetVoiceType2
(
    "voicetype",
    EV_DEFAULT,
    NULL,
    NULL,
    "Set voicetype to magic letter postfix",
    EV_SETTER
);
Event EV_Actor_KickDir
(
    "kickdir",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the direction the AI wants to kick",
    EV_GETTER
);
Event EV_Actor_GetNoLongPain
(
    "nolongpain",
    EV_DEFAULT,
    NULL,
    NULL,
    "Returns 1 if long pain is not allowed, or 0 if long pain is allowed.",
    EV_GETTER
);
Event EV_Actor_SetNoLongPain
(
    "nolongpain",
    EV_DEFAULT,
    "i",
    "allow",
    "Set to 1 if long pain is not allowed, or 0 if long pain is allowed.",
    EV_SETTER
);
Event EV_Actor_SetNoLongPain2
(
    "nolongpain",
    EV_DEFAULT,
    "i",
    "allow",
    "Set to 1 if long pain is not allowed, or 0 if long pain is allowed.",
    EV_NORMAL
);
Event EV_Actor_GetFavoriteEnemy
(
    "favoriteenemy",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets this AI's favorite enemy",
    EV_GETTER
);
Event EV_Actor_SetFavoriteEnemy
(
    "favoriteenemy",
    EV_DEFAULT,
    "e",
    "ai_or_player",
    "Gets this AI's favorite enemy",
    EV_SETTER
);
Event EV_Actor_SetFavoriteEnemy2
(
    "favoriteenemy",
    EV_DEFAULT,
    "e",
    "ai_or_player",
    "Gets this AI's favorite enemy",
    EV_NORMAL
);
Event EV_Actor_GetMumble
(
    "mumble",
    EV_DEFAULT,
    NULL,
    NULL,
    "Returns 1 if this guy is allowed to mumble, or 0 if he is not",
    EV_GETTER
);
Event EV_Actor_SetMumble
(
    "mumble",
    EV_DEFAULT,
    "i",
    "can_mumble",
    "Set to 1 if this guy is allowed to mumble, or 0 if he is not",
    EV_SETTER
);
Event EV_Actor_SetMumble2
(
    "mumble",
    EV_DEFAULT,
    "i",
    "can_mumble",
    "Set to 1 if this guy is allowed to mumble, or 0 if he is not",
    EV_NORMAL
);
Event EV_Actor_GetBreathSteam
(
    "breathsteam",
    EV_DEFAULT,
    NULL,
    NULL,
    "Returns 1 if this guy is allowed to have steamy breath, or 0 if he is not",
    EV_GETTER
);
Event EV_Actor_SetBreathSteam
(
    "breathsteam",
    EV_DEFAULT,
    "i",
    "can_breathe_out",
    "Set to 1 if this guy is allowed to have steamy breath, or 0 if he is not",
    EV_SETTER
);
Event EV_Actor_SetBreathSteam2
(
    "breathsteam",
    EV_DEFAULT,
    "i",
    "can_breathe_out",
    "Set to 1 if this guy is allowed to have steamy breath, or 0 if he is not",
    EV_NORMAL
);
Event EV_Actor_SetNextBreathTime
(
    "nextbreathtime",
    EV_DEFAULT,
    "f",
    "time_in_sec",
    "Sets the next time the guy will breath out",
    EV_NORMAL
);
Event EV_Actor_CalcGrenadeToss
(
    "calcgrenadetoss",
    EV_DEFAULT,
    "v",
    "target_position",
    "Called to calculate a grenade toss.  Must be called before a grenade throwing animation.\n"
    "Returns the name of the script to call with animscript if the toss can succeed, or  if the toss won't work.\n"
    "Should be called infrequently, and never during the middle of a grenade toss.",
    EV_RETURN
);
Event EV_Actor_CalcGrenadeToss2
(
    "calcgrenadetoss2",
    EV_DEFAULT,
    "vf",
    "target_position speed",
    "Called to calculate a grenade toss.  Must be called before a grenade throwing animation.\n"
    "Returns the name of the script to call with animscript if the toss can succeed, or  if the toss won't work.\n"
    "Should be called infrequently, and never during the middle of a grenade toss.\n"
    " The speed parameter is optional.  Pass a speed if you just want to override and throw no matter what...",
    EV_RETURN
);
Event EV_Actor_GetNoSurprise
(
    "nosurprise",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets whether or not this guy is allowed to play a surprised animation when first encountering an enemy.\n",
    EV_GETTER
);
Event EV_Actor_SetNoSurprise
(
    "nosurprise",
    EV_DEFAULT,
    "i",
    "nosurprise",
    "set to 0 to allow this guy to play a surprised animation when first encountering an enemy.\n",
    EV_SETTER
);
Event EV_Actor_SetNoSurprise2
(
    "nosurprise",
    EV_DEFAULT,
    "i",
    "nosurprise",
    "set to 0 to allow this guy to play a surprised animation when first encountering an enemy.\n",
    EV_NORMAL
);
Event EV_Actor_GetSilent
(
    "silent",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets whether or not this guy is allowed to say stuff besides pain and death sounds",
    EV_GETTER
);
Event EV_Actor_SetSilent
(
    "silent",
    EV_DEFAULT,
    "i",
    "silent",
    "set to 0 to prevent this guy from saying stuff besides pain and death sounds.\n",
    EV_SETTER
);
Event EV_Actor_SetSilent2
(
    "silent",
    EV_DEFAULT,
    "i",
    "silent",
    "set to 0 to prevent this guy from saying stuff besides pain and death sounds.\n",
    EV_NORMAL
);
Event EV_Actor_GetAvoidPlayer
(
    "avoidplayer",
    EV_DEFAULT,
    NULL,
    NULL,
    "is 0 if this AI won't automatically get out of the way, non-zero if he will\n",
    EV_GETTER
);
Event EV_Actor_SetAvoidPlayer
(
    "avoidplayer",
    EV_DEFAULT,
    "i",
    "allowavoid",
    "set to 0 if this AI shouldn't automatically get out of the way, non-zero if he should.\n",
    EV_SETTER
);
Event EV_Actor_SetAvoidPlayer2
(
    "avoidplayer",
    EV_DEFAULT,
    "i",
    "allowavoid",
    "set to 0 if this AI shouldn't automatically get out of the way, non-zero if he should.\n",
    EV_NORMAL
);
Event EV_Actor_SetMoveDoneRadius
(
    "movedoneradius",
    EV_DEFAULT,
    "f",
    "radius",
    "Set the waittill movedone radius, default 0 means don't use manual radius",
    EV_SETTER
);
Event EV_Actor_GetMoveDoneRadius
(
    "movedoneradius",
    EV_DEFAULT,
    "f",
    "radius",
    "Set the waittill movedone radius, default 0 means don't use manual radius",
    EV_GETTER
);
Event EV_Actor_BeDead(
    "bedead",
    EV_DEFAULT,
    NULL,
    NULL,
    "Forces the actor to be instantly and totally dead; no death animation is played",
    EV_NORMAL
);
Event EV_Actor_GetLookAroundAngle
(
    "lookaroundangle",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets the angle in degrees left or right of center that the AI will look around while patrolling",
    EV_GETTER
);
Event EV_Actor_SetLookAroundAngle
(
    "lookaroundangle",
    EV_DEFAULT,
    "f",
    "angle",
    "gets the angle in degrees left or right of center that the AI will look around while patrolling",
    EV_SETTER
);
Event EV_Actor_SetLookAroundAngle2
(
    "lookaroundangle",
    EV_DEFAULT,
    "f",
    "angle",
    "gets the angle in degrees left or right of center that the AI will look around while patrolling",
    EV_NORMAL
);
Event EV_Actor_HasCompleteLookahead
(
    "hascompletelookahead",
    EV_DEFAULT,
    NULL,
    NULL,
    "returns true if there are no corners to turn on the rest of the AI's current path",
    EV_GETTER
);
// HZM coop [ealoco-eng 2026-12-03] read-only path getters for the disc soldiers' own starts / stops / turns in motion
// (anim/ea_loco.scr, EA FIDELITY C119 / C121): pathdist is the path's TOTAL length, fixed when the path is made
Event EV_Actor_CoopPathDistLeft
(
    "pathdistleft",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: the distance (2D) left along the current path to its goal; 0 with no path or a completed one",
    EV_GETTER
);
Event EV_Actor_CoopNextCorner
(
    "nextcorner",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: the next point of the current path ahead of the actor (the goal on the last leg); his origin with no path",
    EV_GETTER
);
Event EV_Actor_CoopCornerAfter
(
    "cornerafter",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: the path point after nextcorner (the goal when nextcorner is the goal or the last corner); his origin with no path",
    EV_GETTER
);
Event EV_Actor_CoopPathGoalStop
(
    "pathgoalstop",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: 1 while the path-goal slowdown (or the coop_flstop stop) runs, else 0",
    EV_GETTER
);
// HZM coop [eng102 2026-12-05] the Frontline blast throw (anim/fl_blast.scr, FL FIDELITY AN60): an airborne dying body
Event EV_Actor_CoopAirLaunch
(
    "coop_airlaunch",
    EV_DEFAULT,
    "vF",
    "velocity gravity",
    "HZM coop: launch him as an airborne body (units / s; gravity units / s^2, default sv_gravity). DoMove carries him "
    "until he lands on a floor (plane normal z > 0.8); coopairstate reports it. coop_flBlastThrow 0 = refused",
    EV_NORMAL
);
Event EV_Actor_CoopAirStop
(
    "coop_airstop",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: end an airborne launch where he is (coopairstate 3)",
    EV_NORMAL
);
Event EV_Actor_GetCoopAirState
(
    "coopairstate",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: 0 none, 1 airborne, 2 airborne after a wall / object hit, 3 landed",
    EV_GETTER
);
Event EV_Actor_GetCoopGrenState
(
    "coopgrenstate",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop [flfull]: his grenade think's state - -1 not in the grenade think, else eGrenadeState (0 flee, 1 throw acquire, 2 throw, 3 kick acquire, 4 kick, 5 martyr acquire, 6 martyr, 7 unk, 8 / 9 flee success / fail)",
    EV_GETTER
);
Event EV_Actor_GetCoopGrenPos
(
    "coopgrenpos",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop [flfull]: where the grenade his grenade think reacts to lies (m_vGrenadePos; ( 0 0 0 ) outside the think)",
    EV_GETTER
);
Event EV_Actor_PathDist
(
    "pathdist",
    EV_DEFAULT,
    NULL,
    NULL,
    "returns total distance along current path to the path goal",
    EV_GETTER
);
Event EV_Actor_CanShootEnemyFrom
(
    "canshootenemyfrom",
    EV_DEFAULT,
    "v",
    "shootOrigin",
    "Determines if it would be possible to shoot the sentient's enemy from the given position.",
    EV_RETURN
);
Event EV_Actor_CanShoot
(
    "canshoot",
    EV_DEFAULT,
    "v",
    "shootOrigin",
    "Determines if it would be possible to shoot the sentient's enemy from the given position.",
    EV_RETURN
);
Event EV_Actor_GetInReload
(
    "inreload",
    EV_DEFAULT,
    NULL,
    NULL,
    "returns non-zero if the AI is in a reload",
    EV_GETTER
);
Event EV_Actor_SetInReload
(
    "inreload",
    EV_DEFAULT,
    "i",
    "reloading",
    "set to non-zero to indicate the AI is in a reload",
    EV_SETTER
);
Event EV_Actor_SetReloadCover(
    "setreloadcover",
    EV_DEFAULT,
    NULL,
    NULL,
    "do this command to let the ai know it needs to reload; used to reload while going to cover",
    EV_NORMAL
);
Event EV_Actor_BreakSpecial
(
    "breakspecial",
    EV_DEFAULT,
    NULL,
    NULL,
    "tell ai to break special attack",
    EV_NORMAL
);
// HZM coop [2026-11-15] per-actor machine-gunner seat (converted European Assault crews stand closer to their guns
// than MOHAA's fixed seat; behind a trailer wall or a window sill the stock seat hid the gunner)
Event EV_Actor_SetTurretSeat
(
    "turretseat",
    EV_DEFAULT,
    "FF",
    "back down",
    "Where this actor stands at a turret: back = units behind the gun (stock 62.4 standing), down = units below its\n"
    "origin (stock 71.8). The crouch / reload adjustments of the stock seat still apply on top. With no arguments, or\n"
    "a negative back, the stock seat is used again.",
    EV_NORMAL
);
// HZM coop [eng102-mg 2026-12-05] a Frontline disc gunner's hand hold (FL FIDELITY AN61): the converter writes the
// clip markers 0xc808 / 0xc809 as these frame commands (the disc: event 226 / 227 -> bi_ff / bi_100)
Event EV_Actor_CoopMgHand
(
    "coop_mghand",
    EV_DEFAULT,
    "I",
    "on",
    "HZM coop [eng102-mg]: 1 (0xc808) = his hand holds the gun given by coop_mghandgun: it follows his "
    "tag_weapon_right; 0 (0xc809) = he lets go, the gun stays where it is. Nothing without a gun or with "
    "sv_hzmMgHand 0",
    EV_NORMAL
);
Event EV_Actor_CoopMgHandGun
(
    "coop_mghandgun",
    EV_DEFAULT,
    "E",
    "gun",
    "HZM coop [eng102-mg]: the gun his hand will hold on his clips' 0xc808 markers (the disc bi_fd); none = no gun "
    "(bi_fe: a hold he has is let go, the gun stays where it is)",
    EV_NORMAL
);
// HZM coop [flgroups 2026-12-01] a Frontline balcony man turns to face his target even when that faces a wall
Event EV_Actor_SetNoFaceWall
(
    "coop_nofacewall",
    EV_DEFAULT,
    "i",
    "on",
    "1 = this actor's think never turns him away from a wall he faces (DontFaceWall skipped), 0 = stock",
    EV_NORMAL
);
// HZM coop [flface 2026-12-02] the Frontline face layer: a disc character's expression / blink / breathing clip in
// the two frame slots the Actor never uses (14 / 15), cross-faded, adding to the lip-sync clip in the say slot
Event EV_Actor_CoopFaceAnim
(
    "coop_faceanim",
    EV_DEFAULT,
    "SF",
    "anim fadetime",
    "Plays anim (morph channels only) as this actor's face layer in frame slots 14 / 15, cross-faded from the previous\n"
    "face over fadetime seconds (default 0.1). Its morph weights add to the say slot's. No anim or \"\" = no face.",
    EV_NORMAL
);
Event EV_Actor_SetBalconyHeight
(
    "balconyheight",
    EV_DEFAULT,
    "f",
    "height",
    "minimum height a balcony guy must fall to do special balcony death",
    EV_NORMAL
);
Event EV_Actor_SetBalconyHeight2
(
    "balconyheight",
    EV_DEFAULT,
    "f",
    "height",
    "minimum height a balcony guy must fall to do special balcony death",
    EV_SETTER
);
Event EV_Actor_GetBalconyHeight
(
    "balconyheight",
    EV_DEFAULT,
    NULL,
    NULL,
    "minimum height a balcony guy must fall to do special balcony death",
    EV_GETTER
);
//
// Added in 2.0
//====
Event EV_Actor_SetVisibilityThreshold
(
    "nonvislevel",
    EV_DEFAULT,
    NULL,
    NULL,
    "visibility level in range 0-1 below which an enemy is treated as non-visible",
    EV_NORMAL
);
Event EV_Actor_SetVisibilityThreshold2
(
    "nonvislevel",
    EV_DEFAULT,
    NULL,
    NULL,
    "visibility level in range 0-1 below which an enemy is treated as non-visible",
    EV_SETTER
);
Event EV_Actor_GetVisibilityThreshold
(
    "nonvislevel",
    EV_DEFAULT,
    NULL,
    NULL,
    "visibility level in range 0-1 below which an enemy is treated as non-visible",
    EV_GETTER
);
Event EV_Actor_SetDefaultVisibilityThreshold
(
    "defaultnonvislevel",
    EV_DEFAULT,
    NULL,
    NULL,
    "updates the default value for 'nonvislevel'",
    EV_NORMAL
);
Event EV_Actor_SetSuppressChance
(
    "suppresschance",
    EV_DEFAULT,
    NULL,
    NULL,
    "sets the percent chance of doing suppressing fire when appropriate (0-100)",
    EV_NORMAL
);
Event EV_Actor_SetSuppressChance2
(
    "suppresschance",
    EV_DEFAULT,
    NULL,
    NULL,
    "sets the percent chance of doing suppressing fire when appropriate (0-100)",
    EV_SETTER
);
Event EV_Actor_GetSuppressChance
(
    "suppresschance",
    EV_DEFAULT,
    NULL,
    NULL,
    "sets the percent chance of doing suppressing fire when appropriate (0-100)",
    EV_GETTER
);
Event EV_Actor_SetIgnoreBadPlace
(
    "ignorebadplaces",
    EV_DEFAULT,
    "i",
    "ignore",
    "sets whether or not this AI guy will ignore bad places (0 = not suicidal)",
    EV_NORMAL
);
Event EV_Actor_SetIgnoreBadPlace2
(
    "ignorebadplaces",
    EV_DEFAULT,
    "i",
    "ignore",
    "sets whether or not this AI guy will ignore bad places (0 = not suicidal)",
    EV_SETTER
);
Event EV_Actor_GetIgnoreBadPlace
(
    "ignorebadplaces",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets whether or not this AI guy will ignore bad places (0 = not suicidal)",
    EV_GETTER
);
Event EV_Actor_FindEnemy
(
    "findenemy",
    EV_DEFAULT,
    NULL,
    NULL,
    "Finds the best enemy to target",
    EV_RETURN
);
Event EV_Actor_DisableEnemySwitch
(
    "enemyswitchdisable",
    EV_DEFAULT,
    NULL,
    NULL,
    "Disable enemy switching...",
    EV_NORMAL
);
Event EV_Actor_EnableEnemySwitch
(
    "enemyswitchenable",
    EV_DEFAULT,
    NULL,
    NULL,
    "Enable enemy switching...",
    EV_NORMAL
);
Event EV_Actor_SetRunAnimRate
(
    "runanimrate",
    EV_DEFAULT,
    "f",
    "multiplier",
    "Set the rate at which the run animation plays back",
    EV_SETTER
);
Event EV_Actor_SetRunAnimRate2
(
    "runanimrate",
    EV_DEFAULT,
    "f",
    "multiplier",
    "Set the rate at which the run animation plays back",
    EV_NORMAL
);
Event EV_Actor_GetRunAnimRate
(
    "runanimrate",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get the rate at which the run animation plays back",
    EV_GETTER
);
//====
//
// Added in 2.30
//====
Event EV_Actor_SetNationality
(
    "nationality",
    EV_DEFAULT,
    "s",
    "nationality",
    "Set the nationality of an actor. Valid entries are default, ger, it, usa, uk, and ussr.",
    EV_NORMAL
);
Event EV_Actor_SetNationality2
(
    "nationality",
    EV_DEFAULT,
    "s",
    "nationality",
    "Set the nationality of an actor. Valid entries are default, ger, it, usa, uk, and ussr.",
    EV_SETTER
);
Event EV_Actor_GetNationality
(
    "nationality",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get the nationality of an actor. Return values are ger, it, usa, uk, ussr and unset.",
    EV_GETTER
);
Event EV_Actor_WriteStats
(
    "writestats",
    EV_DEFAULT,
    NULL,
    NULL,
    "Used internally to write stats to a CSV file.",
    EV_NORMAL
);
Event EV_Actor_CuriousOff
(
    "curiousoff",
    EV_DEFAULT,
    NULL,
    NULL,
    "Turn off an actor's curious state",
    EV_NORMAL
);
Event EV_Actor_CuriousOn
(
    "curiouson",
    EV_DEFAULT,
    NULL,
    NULL,
    "Turn on an actor's curious state",
    EV_NORMAL
);
//====

CLASS_DECLARATION(SimpleActor, Actor, "Actor") {
    {&EV_Entity_Start,                        &Actor::EventStart                        },
    {&EV_Actor_MoveTo,                        &Actor::MoveTo                            },
    {&EV_Actor_WalkTo,                        &Actor::WalkTo                            },
    {&EV_Actor_RunTo,                         &Actor::RunTo                             },
    {&EV_Actor_CrouchTo,                      &Actor::CrouchTo                          },
    {&EV_Actor_CrawlTo,                       &Actor::CrawlTo                           },
    {&EV_Actor_AimAt,                         &Actor::AimAt                             },
    {&EV_Pain,                                &Actor::EventPain                         },
    {&EV_Killed,                              &Actor::EventKilled                       },
    {&EV_Actor_DeathEmbalm,                   &Actor::DeathEmbalm                       },
    {&EV_Actor_Anim,                          &Actor::PlayAnimation                     },
    {&EV_Actor_AnimLoop,                      &Actor::PlayAnimation                     },
    {&EV_Actor_Anim_Scripted,                 &Actor::PlayScriptedAnimation             },
    {&EV_Actor_Anim_Noclip,                   &Actor::PlayNoclipAnimation               },
    {&EV_Actor_Anim_Attached,                 &Actor::PlayAttachedAnimation             },
    {&EV_Actor_AnimScript,                    &Actor::EventAnimScript                   },
    {&EV_Actor_AnimScript_Scripted,           &Actor::EventAnimScript_Scripted          },
    {&EV_Actor_AnimScript_Noclip,             &Actor::EventAnimScript_Noclip            },
    // Added in 2.0
    //====
    {&EV_Actor_AnimScript_Attached,           &Actor::EventAnimScript_Attached          },
    //====
    {&EV_Actor_Reload_mg42,                   &Actor::EventReload_mg42                  },
    {&EV_Actor_Dumb,                          &Actor::Dumb                              },
    {&EV_Actor_Physics_On,                    &Actor::PhysicsOn                         },
    {&EV_Actor_Physics_Off,                   &Actor::PhysicsOff                        },
    {&EV_Actor_SetAnim,                       &Actor::EventSetAnim                      },
    {&EV_Actor_SetAnimLength,                 &SimpleActor::EventSetAnimLength          },
    {&EV_Actor_EndActionAnim,                 &Actor::EventEndActionAnim                },
    {&EV_Actor_SetMotionAnim,                 &Actor::EventSetMotionAnim                },
    {&EV_Actor_SetAimMotionAnim,              &Actor::EventSetAimMotionAnim             },
    {&EV_Actor_SetActionAnim,                 &Actor::EventSetActionAnim                },
    {&EV_Actor_UpperAnim,                     &Actor::EventUpperAnim                    },
    {&EV_Actor_SetUpperAnim,                  &Actor::EventSetUpperAnim                 },
    {&EV_Actor_SetCrossblendTime,             &SimpleActor::EventSetCrossblendTime      },
    {&EV_Actor_GetCrossblendTime,             &SimpleActor::EventGetCrossblendTime      },
    {&EV_Actor_GetPosition,                   &SimpleActor::EventGetPosition            },
    {&EV_Actor_SetPosition,                   &SimpleActor::EventSetPosition            },
    {&EV_Actor_SetEmotion,                    &SimpleActor::EventSetEmotion             },
    {&EV_Actor_SetAnimFinal,                  &SimpleActor::EventSetAnimFinal           },
    {&EV_Actor_GetWeaponType,                 &SimpleActor::EventGetWeaponType          },
    {&EV_Actor_GetWeaponGroup,                &SimpleActor::EventGetWeaponGroup         },
    {&EV_Actor_LookAt,                        &Actor::EventLookAt                       },
    {&EV_Actor_HeadLookLimit,                 &Actor::EventHeadLookLimit                },
    {&EV_Actor_EyesLookAt,                    &Actor::EventEyesLookAt                   },
    {&EV_Actor_PointAt,                       &Actor::EventPointAt                      },
    {&EV_Actor_TurnTo,                        &Actor::EventTurnTo                       },
    {&EV_Actor_SetTurnDoneError,              &Actor::EventSetTurnDoneError             },
    {&EV_Actor_SetTurnDoneError2,             &Actor::EventSetTurnDoneError             },
    {&EV_Actor_GetTurnDoneError,              &Actor::EventGetTurnDoneError             },
    {&EV_Actor_IdleSayAnim,                   &Actor::EventIdleSayAnim                  },
    {&EV_Actor_SayAnim,                       &Actor::EventSayAnim                      },
    {&EV_Actor_SetSayAnim,                    &Actor::EventSetSayAnim                   },
    {&EV_Sentient_UseItem,                    &Actor::EventGiveWeapon                   },
    {&EV_Sentient_GiveWeapon,                 &Actor::EventGiveWeapon                   },
    {&EV_Actor_SetWeapon,                     &Actor::EventGiveWeapon                   },
    {&EV_Actor_GetWeapon,                     &Actor::EventGetWeapon                    },
    {&EV_Actor_SetGun,                        &Actor::EventGiveWeapon                   },
    {&EV_Actor_SetGun2,                       &Actor::EventGiveWeapon                   },
    {&EV_Actor_GetGun,                        &Actor::EventGetWeapon                    },
    {&EV_Actor_WeaponInternal,                &Actor::EventGiveWeaponInternal           },
    {&EV_Actor_DamagePuff,                    &Actor::EventDamagePuff                   },
    {&EV_Actor_SetAngleYawSpeed,              &Actor::EventSetAngleYawSpeed             },
    {&EV_Actor_SetAngleYawSpeed2,             &Actor::EventSetAngleYawSpeed             },
    {&EV_Actor_GetAngleYawSpeed,              &Actor::EventGetAngleYawSpeed             },
    {&EV_Actor_SetAimTarget,                  &Actor::EventSetAimTarget                 },
    {&EV_Actor_ReadyToFire,                   &Actor::ReadyToFire                       },
    {&EV_Actor_AIOn,                          &SimpleActor::EventAIOn                   },
    {&EV_Actor_AIOff,                         &SimpleActor::EventAIOff                  },
    {&EV_DeathSinkStart,                      &Actor::DeathSinkStart                    },
    {&EV_Actor_GetSight,                      &Actor::EventGetSight                     },
    {&EV_Actor_SetSight,                      &Actor::EventSetSight                     },
    {&EV_Actor_SetSight2,                     &Actor::EventSetSight                     },
    {&EV_Actor_GetHearing,                    &Actor::EventGetHearing                   },
    {&EV_Actor_SetHearing,                    &Actor::EventSetHearing                   },
    {&EV_Actor_SetHearing2,                   &Actor::EventSetHearing                   },
    {&EV_Actor_SetFov,                        &Actor::EventSetFov                       },
    {&EV_Actor_SetFov2,                       &Actor::EventSetFov                       },
    {&EV_Actor_GetFov,                        &Actor::EventGetFov                       },
    {&EV_Actor_GetGunOff,                     &Actor::EventGetGunOff                 },
    {&EV_Actor_DistToEnemy,                   &Actor::EventDistToEnemy                  },
    {&EV_Actor_SetPatrolPath,                 &Actor::EventSetPatrolPath                },
    {&EV_Actor_SetPatrolPath2,                &Actor::EventSetPatrolPath                },
    {&EV_Actor_GetPatrolPath,                 &Actor::EventGetPatrolPath                },
    {&EV_Actor_SetPatrolWaitTrigger,          &Actor::EventSetPatrolWaitTrigger         },
    {&EV_Actor_SetPatrolWaitTrigger2,         &Actor::EventSetPatrolWaitTrigger         },
    {&EV_Actor_GetPatrolWaitTrigger,          &Actor::EventGetPatrolWaitTrigger         },
    {&EV_Actor_SetAccuracy,                   &Actor::EventSetAccuracy                  },
    {&EV_Actor_SetAccuracy2,                  &Actor::EventSetAccuracy                  },
    {&EV_Actor_GetAccuracy,                   &Actor::EventGetAccuracy                  },
    {&EV_Actor_SetTypeIdle,                   &Actor::EventSetTypeIdle                  },
    {&EV_Actor_SetTypeIdle2,                  &Actor::EventSetTypeIdle                  },
    {&EV_Actor_GetTypeIdle,                   &Actor::EventGetTypeIdle                  },
    {&EV_Actor_SetTypeAttack,                 &Actor::EventSetTypeAttack                },
    {&EV_Actor_SetTypeAttack2,                &Actor::EventSetTypeAttack                },
    {&EV_Actor_GetTypeAttack,                 &Actor::EventGetTypeAttack                },
    {&EV_Actor_SetTypeDisguise,               &Actor::EventSetTypeDisguise              },
    {&EV_Actor_SetTypeDisguise2,              &Actor::EventSetTypeDisguise              },
    {&EV_Actor_GetTypeDisguise,               &Actor::EventGetTypeDisguise              },
    {&EV_Actor_SetDisguiseLevel,              &Actor::EventSetDisguiseLevel             },
    {&EV_Actor_SetDisguiseLevel2,             &Actor::EventSetDisguiseLevel             },
    {&EV_Actor_GetDisguiseLevel,              &Actor::EventGetDisguiseLevel             },
    {&EV_Actor_SetTypeGrenade,                &Actor::EventSetTypeGrenade               },
    {&EV_Actor_SetTypeGrenade2,               &Actor::EventSetTypeGrenade               },
    {&EV_Actor_GetTypeGrenade,                &Actor::EventGetTypeGrenade               },
    {&EV_Actor_SetTypePain,                   &Actor::EventSetTypePain                  },
    {&EV_Actor_SetTypePain2,                  &Actor::EventSetTypePain                  },
    {&EV_Actor_SetTypeKilled,                 &Actor::EventSetTypeKilled                },
    {&EV_Actor_SetTypeKilled2,                &Actor::EventSetTypeKilled                },
    {&EV_Actor_SetTypeCurious,                &Actor::EventSetTypeCurious               },
    {&EV_Actor_SetTypeCurious2,               &Actor::EventSetTypeCurious               },
    {&EV_Actor_SetAIProneProbability,         &Actor::EventSetAIProneProbability        },
    {&EV_Actor_SetAIProneProbability2,        &Actor::EventSetAIProneProbability        },
    {&EV_Actor_SetAICrouchProbability,        &Actor::EventSetAICrouchProbability       },
    {&EV_Actor_SetAICrouchProbability2,       &Actor::EventSetAICrouchProbability       },
    {&EV_Actor_SetMinDistance,                &Actor::EventSetMinDistance               },
    {&EV_Actor_SetMinDistance2,               &Actor::EventSetMinDistance               },
    {&EV_Actor_GetMinDistance,                &Actor::EventGetMinDistance               },
    {&EV_Actor_SetMaxDistance,                &Actor::EventSetMaxDistance               },
    {&EV_Actor_SetMaxDistance2,               &Actor::EventSetMaxDistance               },
    {&EV_Actor_GetMaxDistance,                &Actor::EventGetMaxDistance               },
    {&EV_Actor_GetLeash,                      &Actor::EventGetLeash                     },
    {&EV_Actor_SetLeash,                      &Actor::EventSetLeash                     },
    {&EV_Actor_SetLeash2,                     &Actor::EventSetLeash                     },
    {&EV_Actor_GetCoverLeash,                 &Actor::EventGetCoverLeash                },
    {&EV_Actor_SetCoverLeash,                 &Actor::EventSetCoverLeash                },
    {&EV_Actor_GetCoverHome,                  &Actor::EventGetCoverHome                 },
    {&EV_Actor_SetCoverHome,                  &Actor::EventSetCoverHome                 },
    {&EV_Actor_GetInterval,                   &Actor::EventGetInterval                  },
    {&EV_Actor_SetInterval,                   &Actor::EventSetInterval                  },
    {&EV_Actor_SetInterval2,                  &Actor::EventSetInterval                  },
    {&EV_Actor_GetRunAnim,                    &Actor::EventGetRunAnim                   },
    {&EV_Actor_GetWalkAnim,                   &Actor::EventGetWalkAnim                  },
    {&EV_Actor_GetAnimName,                   &Actor::EventGetAnimName                  },
    {&EV_Actor_SetAnimName,                   &Actor::EventSetAnimName                  },
    {&EV_Actor_SetDisguiseRange,              &Actor::EventSetDisguiseRange             },
    {&EV_Actor_SetDisguiseRange2,             &Actor::EventSetDisguiseRange             },
    {&EV_Actor_GetDisguiseRange,              &Actor::EventGetDisguiseRange             },
    {&EV_Actor_SetDisguisePeriod,             &Actor::EventSetDisguisePeriod            },
    {&EV_Actor_SetDisguisePeriod2,            &Actor::EventSetDisguisePeriod            },
    {&EV_Actor_GetDisguisePeriod,             &Actor::EventGetDisguisePeriod            },
    {&EV_Actor_SetDisguiseAcceptThread,       &Actor::EventSetDisguiseAcceptThread      },
    {&EV_Actor_SetDisguiseAcceptThread2,      &Actor::EventSetDisguiseAcceptThread      },
    {&EV_Actor_GetDisguiseAcceptThread,       &Actor::EventGetDisguiseAcceptThread      },
    {&EV_Actor_AttackPlayer,                  &Actor::EventAttackPlayer                 },
    {&EV_Actor_AttackEntity,                  &Actor::EventAttackEntity                 },
    {&EV_Actor_CoopRelocateOk,                &Actor::EventCoopRelocateOk                },
    {&EV_Actor_CoopAttackOrder,               &Actor::EventCoopAttackOrder               },
    {&EV_Actor_CoopFixedFire,                 &Actor::EventCoopFixedFire                 },
    {&EV_Actor_CoopCoverSlide,                &Actor::EventCoopCoverSlide                },
    {&EV_Actor_GetCoopCoverSlide,             &Actor::EventGetCoopCoverSlide             },
    {&EV_Actor_CoopEaBurst,                   &Actor::EventCoopEaBurst                   },
    {&EV_Actor_CoopDiscGrenade,               &Actor::EventCoopDiscGrenade               },
    {&EV_Actor_CoopFlStop,                    &Actor::EventCoopFlStop                    },
    {&EV_Actor_CoopDevGrenade,                &Actor::EventCoopDevGrenade                },
    {&EV_Actor_CoopDevShot,                   &Actor::EventCoopDevShot                   },
    {&EV_Actor_GetCoopOrderState,             &Actor::EventGetCoopOrderState             },
    {&EV_Actor_CoopPathLen,                   &Actor::EventCoopPathLen                   },
    {&EV_Actor_CoopCountAsDead,               &Actor::EventCoopCountAsDead               },
    {&EV_Actor_SetAlarmNode,                  &Actor::EventSetAlarmNode                 },
    {&EV_Actor_SetAlarmNode2,                 &Actor::EventSetAlarmNode                 },
    {&EV_Actor_GetAlarmNode,                  &Actor::EventGetAlarmNode                 },
    // Added in 2.30
    //====
    {&EV_Actor_SetPreAlarmThread,             &Actor::EventSetPreAlarmThread            },
    {&EV_Actor_SetPreAlarmThread2,            &Actor::EventSetPreAlarmThread            },
    //====
    {&EV_Actor_SetAlarmThread,                &Actor::EventSetAlarmThread               },
    {&EV_Actor_SetAlarmThread2,               &Actor::EventSetAlarmThread               },
    {&EV_Actor_GetAlarmThread,                &Actor::EventGetAlarmThread               },
    {&EV_Actor_SetSoundAwareness,             &Actor::EventSetSoundAwareness            },
    {&EV_Actor_SetSoundAwareness2,            &Actor::EventSetSoundAwareness            },
    {&EV_Actor_GetSoundAwareness,             &Actor::EventGetSoundAwareness            },
    {&EV_Actor_SetGrenadeAwareness,           &Actor::EventSetGrenadeAwareness          },
    {&EV_Actor_SetGrenadeAwareness2,          &Actor::EventSetGrenadeAwareness          },
    {&EV_Actor_GetGrenadeAwareness,           &Actor::EventGetGrenadeAwareness          },
    {&EV_Actor_SetTurret,                     &Actor::EventSetTurret                    },
    {&EV_Actor_SetTurret2,                    &Actor::EventSetTurret                    },
    {&EV_Actor_GetTurret,                     &Actor::EventGetTurret                    },
    {&EV_Actor_AttachGrenade,                 &Actor::Grenade_EventAttach               },
    {&EV_Actor_DetachGrenade,                 &Actor::Grenade_EventDetach               },
    {&EV_Actor_FireGrenade,                   &Actor::Grenade_EventFire                 },
    {&EV_Actor_EnableEnemy,                   &Actor::EventEnableEnemy                  },
    {&EV_Actor_EnablePain,                    &Actor::EventEnablePain                   },
    {&EV_Activate,                            &Actor::EventActivate                     },
    {&EV_Actor_GetAmmoGrenade,                &Actor::EventGetAmmoGrenade               },
    {&EV_Actor_SetAmmoGrenade,                &Actor::EventSetAmmoGrenade               },
    {&EV_Actor_SetAmmoGrenade2,               &Actor::EventSetAmmoGrenade               },
    {&EV_Actor_GetMood,                       &Actor::EventGetMood                      },
    {&EV_Actor_SetMood,                       &Actor::EventSetMood                      },
    {&EV_Actor_ShareEnemy,                    &Actor::EventShareEnemy                   },
    {&EV_Actor_ShareGrenade,                  &Actor::EventShareGrenade                 },
    {&EV_Actor_InterruptPoint,                &Actor::EventInterruptPoint               },
    // Added in 2.0
    //====
    {&EV_Actor_GetVisibilityThreshold,        &Actor::EventGetVisibilityThreshold       },
    {&EV_Actor_SetVisibilityThreshold,        &Actor::EventSetVisibilityThreshold       },
    {&EV_Actor_SetVisibilityThreshold2,       &Actor::EventSetVisibilityThreshold       },
    {&EV_Actor_SetDefaultVisibilityThreshold, &Actor::EventSetDefaultVisibilityThreshold},
    {&EV_Actor_GetSuppressChance,             &Actor::EventGetSuppressChance            },
    {&EV_Actor_SetSuppressChance,             &Actor::EventSetSuppressChance            },
    {&EV_Actor_SetSuppressChance2,            &Actor::EventSetSuppressChance            },
    //====
    {&EV_Actor_GetPainHandler,                &Actor::EventGetPainHandler               },
    {&EV_Actor_SetPainHandler,                &Actor::EventSetPainHandler               },
    {&EV_Actor_GetDeathHandler,               &Actor::EventGetDeathHandler              },
    {&EV_Actor_SetDeathHandler,               &Actor::EventSetDeathHandler              },
    {&EV_Actor_GetAttackHandler,              &Actor::EventGetAttackHandler             },
    {&EV_Actor_SetAttackHandler,              &Actor::EventSetAttackHandler             },
    {&EV_Actor_SetHeadModel,                  &Actor::EventSetHeadModel                 },
    {&EV_Actor_GetHeadModel,                  &Actor::EventGetHeadModel                 },
    {&EV_Actor_SetHeadSkin,                   &Actor::EventSetHeadSkin                  },
    {&EV_Actor_GetHeadSkin,                   &Actor::EventGetHeadSkin                  },
    {&EV_Actor_SetNoIdle,                     &Actor::EventSetNoIdle                    },
    {&EV_Actor_GetNoIdle,                     &Actor::EventGetNoIdle                    },
    {&EV_Actor_GetEnemy,                      &Actor::EventGetEnemy                     },
    {&EV_Actor_GetMaxNoticeTimeScale,         &Actor::EventGetMaxNoticeTimeScale        },
    {&EV_Actor_SetMaxNoticeTimeScale,         &Actor::EventSetMaxNoticeTimeScale        },
    {&EV_Actor_SetMaxNoticeTimeScale2,        &Actor::EventSetMaxNoticeTimeScale        },
    {&EV_Actor_GetFixedLeash,                 &Actor::EventGetFixedLeash                },
    {&EV_Actor_SetFixedLeash,                 &Actor::EventSetFixedLeash                },
    {&EV_Actor_SetFixedLeash2,                &Actor::EventSetFixedLeash                },
    {&EV_Actor_GetNoForcedCover,              &Actor::EventGetNoForcedCover             },
    {&EV_Actor_SetNoForcedCover,              &Actor::EventSetNoForcedCover             },
    {&EV_Actor_SetNoForcedCover2,             &Actor::EventSetNoForcedCover             },
    {&EV_Actor_Holster,                       &Actor::EventHolster                      },
    {&EV_Actor_Unholster,                     &Actor::EventUnholster                    },
    {&EV_SoundDone,                           &Actor::EventSoundDone                    },
    {&EV_Sound,                               &Actor::EventSound                        },
    {&EV_Actor_IsEnemyVisible,                &Actor::EventIsEnemyVisible               },
    {&EV_Actor_GetEnemyVisibleChangeTime,     &Actor::EventGetEnemyVisibleChangeTime    },
    {&EV_Actor_GetCoopLastEnemyPos,           &Actor::EventGetCoopLastEnemyPos          },
    {&EV_Actor_GetLastEnemyVisibleTime,       &Actor::EventGetLastEnemyVisibleTime      },
    {&EV_Actor_SetFallHeight,                 &Actor::EventSetFallHeight                },
    {&EV_Actor_GetFallHeight,                 &Actor::EventGetFallHeight                },
    {&EV_Actor_CanMoveTo,                     &Actor::EventCanMoveTo                    },
    {&EV_Actor_MoveDir,                       &Actor::EventMoveDir                      },
    {&EV_Actor_IntervalDir,                   &Actor::EventIntervalDir                  },
    {&EV_Actor_ResetLeash,                    &Actor::EventResetLeash                   },
    {&EV_Actor_Tether,                        &Actor::EventTether                       },
    {&EV_Actor_GetThinkState,                 &Actor::EventGetThinkState                },
    {&EV_Actor_GetEnableEnemy,                &Actor::EventGetEnableEnemy               }, // HZM coop bug-2117
    {&EV_Actor_GetEnemyShareRange,            &Actor::EventGetEnemyShareRange           },
    {&EV_Actor_SetEnemyShareRange,            &Actor::EventSetEnemyShareRange           },
    {&EV_Actor_SetEnemyShareRange2,           &Actor::EventSetEnemyShareRange           },
    {&EV_Actor_GetVoiceType,                  &Actor::GetVoiceType                      },
    {&EV_Actor_SetVoiceType,                  &Actor::SetVoiceType                      },
    {&EV_Actor_SetVoiceType2,                 &Actor::SetVoiceType                      },
    {&EV_Remove,                              &Actor::Remove                            },
    {&EV_Delete,                              &Actor::Remove                            },
    {&EV_ScriptRemove,                        &Actor::Remove                            },
    {&EV_Actor_KickDir,                       &Actor::EventGetKickDir                   },
    {&EV_Actor_GetNoLongPain,                 &Actor::EventGetNoLongPain                },
    {&EV_Actor_SetNoLongPain,                 &Actor::EventSetNoLongPain                },
    {&EV_Actor_SetNoLongPain2,                &Actor::EventSetNoLongPain                },
    {&EV_Actor_GetFavoriteEnemy,              &Actor::EventGetFavoriteEnemy             },
    {&EV_Actor_SetFavoriteEnemy,              &Actor::EventSetFavoriteEnemy             },
    {&EV_Actor_SetFavoriteEnemy2,             &Actor::EventSetFavoriteEnemy             },
    {&EV_Actor_GetMumble,                     &Actor::EventGetMumble                    },
    {&EV_Actor_SetMumble,                     &Actor::EventSetMumble                    },
    {&EV_Actor_SetMumble2,                    &Actor::EventSetMumble                    },
    // Removed in 2.0
    //====
    //{&EV_Actor_GetBreathSteam,                &Actor::EventGetBreathSteam                     },
    //{&EV_Actor_SetBreathSteam,                &Actor::EventSetBreathSteam                     },
    //{&EV_Actor_SetBreathSteam2,               &Actor::EventSetBreathSteam                     },
    //====
    {&EV_Actor_CalcGrenadeToss,               &Actor::EventCalcGrenadeToss              },
    {&EV_Actor_CalcGrenadeToss2,              &Actor::EventCalcGrenadeToss2             },
    {&EV_Actor_GetNoSurprise,                 &Actor::EventGetNoSurprise                },
    {&EV_Actor_SetNoSurprise,                 &Actor::EventSetNoSurprise                },
    {&EV_Actor_SetNoSurprise2,                &Actor::EventSetNoSurprise                },
    {&EV_Actor_GetSilent,                     &Actor::EventGetSilent                    },
    {&EV_Actor_SetSilent,                     &Actor::EventSetSilent                    },
    {&EV_Actor_SetSilent2,                    &Actor::EventSetSilent                    },
    {&EV_Actor_GetAvoidPlayer,                &Actor::EventGetAvoidPlayer               },
    {&EV_Actor_SetAvoidPlayer,                &Actor::EventSetAvoidPlayer               },
    {&EV_Actor_SetAvoidPlayer2,               &Actor::EventSetAvoidPlayer               },
    {&EV_Actor_SetMoveDoneRadius,             &Actor::EventSetMoveDoneRadius            },
    {&EV_Actor_GetMoveDoneRadius,             &Actor::EventGetMoveDoneRadius            },
    {&EV_Actor_BeDead,                        &Actor::EventBeDead                       },
    {&EV_Actor_GetLookAroundAngle,            &Actor::EventGetLookAroundAngle           },
    {&EV_Actor_SetLookAroundAngle,            &Actor::EventSetLookAroundAngle           },
    {&EV_Actor_SetLookAroundAngle2,           &Actor::EventSetLookAroundAngle           },
    {&EV_Actor_HasCompleteLookahead,          &Actor::EventHasCompleteLookahead         },
    {&EV_Actor_PathDist,                      &Actor::EventPathDist                     },
    {&EV_Actor_CoopPathDistLeft,              &Actor::EventCoopPathDistLeft             },
    {&EV_Actor_CoopNextCorner,                &Actor::EventCoopNextCorner               },
    {&EV_Actor_CoopCornerAfter,               &Actor::EventCoopCornerAfter              },
    {&EV_Actor_CoopPathGoalStop,              &Actor::EventCoopPathGoalStop             },
    {&EV_Actor_CoopAirLaunch,                 &Actor::EventCoopAirLaunch                },
    {&EV_Actor_CoopAirStop,                   &Actor::EventCoopAirStop                  },
    {&EV_Actor_GetCoopAirState,               &Actor::EventGetCoopAirState              },
    {&EV_Actor_GetCoopGrenState,              &Actor::EventGetCoopGrenState             },
    {&EV_Actor_GetCoopGrenPos,                &Actor::EventGetCoopGrenPos               },
    {&EV_Actor_CanShootEnemyFrom,             &Actor::EventCanShootEnemyFrom            },
    {&EV_Actor_CanShoot,                      &Actor::EventCanShoot                     },
    {&EV_Actor_GetInReload,                   &Actor::EventGetInReload                  },
    {&EV_Actor_SetInReload,                   &Actor::EventSetInReload                  },
    {&EV_Actor_SetReloadCover,                &Actor::EventSetReloadCover               },
    {&EV_Actor_BreakSpecial,                  &Actor::EventBreakSpecial                 },
    {&EV_Actor_SetBalconyHeight,              &Actor::EventSetBalconyHeight             },
    {&EV_Actor_SetTurretSeat,                 &Actor::EventSetTurretSeat                },
    {&EV_Actor_SetNoFaceWall,                 &Actor::EventSetNoFaceWall                }, // HZM coop [flgroups]
    {&EV_Actor_CoopMgHand,                    &Actor::EventCoopMgHand                   }, // HZM coop [eng102-mg]
    {&EV_Actor_CoopMgHandGun,                 &Actor::EventCoopMgHandGun                }, // HZM coop [eng102-mg]
    {&EV_Actor_CoopFaceAnim,                  &Actor::EventCoopFaceAnim                 }, // HZM coop [flface]
    {&EV_Actor_SetBalconyHeight2,             &Actor::EventSetBalconyHeight             },
    {&EV_Actor_GetBalconyHeight,              &Actor::EventGetBalconyHeight             },
    // Removed in 2.0
    //====
    //{&EV_CanSee,                              &Actor::CanSee                            },
    //====
    // Added in 2.0
    //====
    {&EV_Actor_SetIgnoreBadPlace,             &Actor::EventSetIgnoreBadPlace            },
    {&EV_Actor_SetIgnoreBadPlace2,            &Actor::EventSetIgnoreBadPlace            },
    {&EV_Actor_GetIgnoreBadPlace,             &Actor::EventGetIgnoreBadPlace            },
    {&EV_Actor_FindEnemy,                     &Actor::EventFindEnemy                    },
    {&EV_Actor_EnableEnemySwitch,             &Actor::EventEnableEnemySwitch            },
    {&EV_Actor_DisableEnemySwitch,            &Actor::EventDisableEnemySwitch           },
    {&EV_Actor_SetRunAnimRate,                &Actor::EventSetRunAnimRate               },
    {&EV_Actor_SetRunAnimRate2,               &Actor::EventSetRunAnimRate               },
    {&EV_Actor_GetRunAnimRate,                &Actor::EventGetRunAnimRate               },
    //====
    // Added in 2.30
    //====
    {&EV_Stop,                                &Actor::Landed                            },
    {&EV_Actor_SetNationality,                &Actor::SetNationality                    },
    {&EV_Actor_SetNationality2,               &Actor::SetNationality                    },
    {&EV_Actor_GetNationality,                &Actor::GetNationality                    },
    {&EV_Actor_WriteStats,                    &Actor::EventWriteStats                   },
    {&EV_Actor_CuriousOff,                    &Actor::EventCuriousOff                   },
    {&EV_Actor_CuriousOn,                     &Actor::EventCuriousOn                    },
    //====
    {NULL,                                    NULL                                      }
};

Actor::GlobalFuncs_t Actor::GlobalFuncs[NUM_THINKS];
const_str            Actor::m_csThinkNames[NUM_THINKS] = {
    STRING_VOID,
    STRING_TURRET,
    STRING_COVER,
    STRING_PATROL,
    STRING_RUNNER,
    STRING_PAIN,
    STRING_KILLED,
    STRING_MOVETO,
    STRING_IDLE,
    STRING_CURIOUS,
    STRING_DISGUISE_SALUTE,
    STRING_DISGUISE_SENTRY,
    STRING_DISGUISE_OFFICER,
    STRING_DISGUISE_ROVER,
    STRING_DISGUISE_NONE,
    STRING_ALARM,
    STRING_GRENADE,
    STRING_MACHINEGUNNER,
    STRING_DOG_IDLE,
    STRING_DOG_ATTACK,
    STRING_DOG_CURIOUS,
    STRING_DOG_GRENADE,
    STRING_ANIM,
    STRING_ANIM_CURIOUS,
    STRING_AIM,
    STRING_BALCONY_IDLE,
    STRING_BALCONY_CURIOUS,
    STRING_BALCONY_ATTACK,
    STRING_BALCONY_DISGUISE,
    STRING_BALCONY_GRENADE,
    STRING_BALCONY_PAIN,
    STRING_BALCONY_KILLED,
    STRING_WEAPONLESS,
    STRING_NOCLIP,
    STRING_DEAD,
    // Added in 2.0
    STRING_BADPLACE,
    // Added in 2.30
    STRING_RUNANDSHOOT
};
const_str Actor::m_csThinkStateNames[NUM_THINKSTATES] = {
    STRING_VOID,
    STRING_IDLE,
    STRING_PAIN,
    STRING_KILLED,
    STRING_ATTACK,
    STRING_CURIOUS,
    STRING_DISGUISE,
    // [2026-09-05, bug-2484] BADPLACE before GRENADE, matching eThinkState (actor.h): the two were
    // swapped here, so the script getter `thinkstate` (EventGetThinkState indexes this table by
    // m_ThinkState) reported "badplace" for an actor throwing a grenade and "grenade" for one
    // fleeing a bad spot. Nothing in the trilogy scripts had ever compared against either string.
    STRING_BADPLACE, // Added in 2.0
    STRING_GRENADE,
    STRING_NOCLIP
};

SafePtr<Actor> Actor::mBodyQueue[MAX_BODYQUEUE];
int            Actor::mCurBody;

/*
===============
Actor::Actor

Constructor
===============
*/
Actor::Actor()
    : mVoiceType(-1)
{
    entflags |= ECF_ACTOR;

    // HZM coop - bug-790 (4th "blood pool not visible" report, FIRST with coop_goreDebug evidence):
    // qconsole 07-18 shows 58/58 GOREPOOL lines "BLOCKED no blood_model" (and every AI GORESKIN too) -
    // zero pools stamped, zero client receives. Root cause: MOHAA human/dog TIKs never issue the
    // FAKK-era blood_model command, so GetBloodSplatName() returned empty for EVERY Actor and all
    // sentient-side gore (pool, tier skins, drips, wound props, blood trail) silently no-opped behind
    // the "non-flesh doesn't bleed" gates. Players only pass because Player::Postthink lazily defaults
    // the same field. Every Actor in this game IS flesh (humans + dogs), so default red blood here; a
    // TIK/script blood_model command still overrides (green/blue bleeders stay possible). The vanilla
    // ShouldBleed/AddBloodSpurt damage-path calls are commented out upstream, so this ONLY opens the
    // coop gore gates - no retail behavior changes.
    blood_model = "fx_bspurt.tik";

    // HZM coop - headshot-kill burst FX: register its tik on the spawn path so the first
    // headshot kill never pays a mid-combat model registration (bug-866 precache lesson).
    // CacheResource is an idempotent index lookup after the first call.
    CacheResource("models/fx/bh_human_uniform_hard.tik");

    m_pszDebugState = "";
    m_pFallPath     = NULL;
    m_iOriginTime   = -1;

    // HZM coop [bug-3052] script-holster hold. Seeded ahead of the savegame return: Actor memory is not
    // zeroed, and these are deliberately not archived (a loaded actor simply starts unheld).
    m_bCoopHoldDisc           = true; // HZM coop [sofix 2026-12-23]
    m_fCoopHoldSince          = 0;
    m_bCoopScriptHolster      = false;
    m_bCoopScriptHolsterHad   = false;
    m_fCoopScriptHolsterTime  = 0;
    m_iCoopScriptHolsterHeals = 0;

    if (LoadingSavegame) {
        return;
    }

    m_PainState            = 500;
    m_iEnemyShowPapersTime = 0;
    m_eGrenadeState        = eGrenadeState::AI_GRENSTATE_FLEE;

    edict->s.eType = ET_MODELANIM;
    edict->r.svFlags |= SVF_MONSTER;
    edict->r.ownerNum = ENTITYNUM_NONE;
    edict->clipmask   = MASK_MONSTERSOLID;
    setMoveType(MOVETYPE_WALK);

    mass = 175;
    flags |= FL_THINK;
    flags &= ~FL_ANIMATE;

    setContentsSolid();
    setSolidType(SOLID_BBOX);

    m_fFov     = 90.0f;
    takedamage = DAMAGE_AIM;
    m_fFovDot  = cos(DEG2RAD(m_fFov / 2.0));

    m_eAnimMode = ANIM_MODE_NONE;
    Anim_Emotion(EMOTION_NONE);

    m_bDoPhysics     = true;
    path_failed_time = 0;

    health     = 100;
    max_health = 100;

    m_fAngleYawSpeed      = 360;
    m_fHeadMaxTurnSpeed   = 520;
    m_fHeadLookYawLimit   = 60;
    m_bHeadLookNoTorso    = false;
    m_bHeadLookOff        = false;
    m_bHeadAnglesAchieved = true;
    VectorClear(m_vHeadDesiredAngles);

    m_fLUpperArmTurnSpeed      = 360;
    m_bLUpperArmAnglesAchieved = true;
    VectorClear(m_vLUpperArmDesiredAngles);

    m_fTorsoMaxTurnSpeed     = 120;
    m_fTorsoCurrentTurnSpeed = 0;
    m_bTorsoAnglesAchieved   = true;
    VectorClear(m_vTorsoDesiredAngles);

    m_pLookEntity  = NULL;
    m_pPointEntity = NULL;
    m_pTurnEntity  = NULL;

    VectorClear(edict->s.eyeVector);

    m_bDoAI                 = true;
    m_bTurretNoInitialCover = false;
    m_bThink                = false;
    m_fSight                = world->m_fAIVisionDistance;
    m_fHearing              = 2048;
    m_PainTime              = 0;
    m_bNoLongPain           = false;
    hit_obstacle_time       = 0;
    VectorClear2D(obstacle_vel);

    m_bLockThinkState  = false;
    m_bAutoAvoidPlayer = true;
    m_bIsCurious       = true;

    m_fSuppressTime    = 0; // HZM coop - reactive suppression timer (set by nearby incoming fire)

    InitThinkStates();
    SetThinkState(THINKSTATE_IDLE, THINKLEVEL_IDLE);

    m_fMinDistance        = 128;
    m_fMinDistanceSquared = Square(m_fMinDistance);
    m_fMaxDistance        = 1024;
    m_fMaxDistanceSquared = Square(m_fMaxDistance);
    m_fMaxDistanceWant    = m_fMaxDistance; // [HZM item 7]
    m_fMinDistanceFogCut  = 0;
    m_bEngageLogged       = false;
    m_fLeash              = 512;
    m_fLeashSquared       = Square(m_fLeash);
    m_fCoverLeash         = 0;
    m_fCoverLeashSquared  = 0;
    m_vCoverHome          = vec_zero;

    m_iEyeUpdateTime = level.inttime;
    if (m_iEyeUpdateTime < 1000) {
        m_iEyeUpdateTime = 1000;
    }
    m_iEyeUpdateTime += rand() % 100 + 100;

    m_vIntervalDir       = vec_zero;
    m_iIntervalDirTime   = 0;
    edict->r.lastNetTime = -10000000;

    m_bNewEnemy               = false;
    m_iEnemyCheckTime         = 0;
    m_iEnemyChangeTime        = 0;
    m_bEnemyIsDisguised       = false;
    m_bEnemyVisible           = false;
    m_iEnemyVisibleCheckTime  = 0;
    m_iEnemyVisibleChangeTime = 0;
    m_iLastEnemyVisibleTime   = 0;
    m_fVisibilityAlpha        = 0;
    m_fVisibilityThreshold    = 0.5f;
    m_bHasVisibilityThreshold = false;

    m_bEnemyInFOV         = false;
    m_iEnemyFovCheckTime  = 0;
    m_iEnemyFovChangeTime = 0;
    m_iIgnoreSoundsMask   = 0;

    m_State      = -1;
    m_iStateTime = 0;
    m_iCoopJinkTime = 0;
    m_pCoopOrderTarget = NULL; // HZM coop [sqattack]
    m_iCoopOrderUntil  = 0;
    m_iCoopOrderShots  = 0;
    m_bCoopFixedFire   = false; // HZM coop [eatactic]
    m_vCoopSlideDir[0] = m_vCoopSlideDir[1] = 0.0f;
    m_fCoopSlideLeft   = 0.0f;
    m_fCoopSlideSpeed  = 0.0f;
    m_bCoopAir         = false; // HZM coop [eng102] blast throw
    m_iCoopAirState    = 0;
    m_vCoopAirVel      = vec_zero;
    m_fCoopAirGrav     = 0.0f;
    m_fCoopAirStart    = 0.0f;
    m_bCoopGrenLeftHand = false; // HZM coop [anim-eng]
    m_bCoopStraightKick = false;
    m_fCoopStopDist     = 0.0f; // HZM coop [animgaps-7]
    m_fCoopStopTime     = 0.0f;

    m_iGunPositionCheckTime   = 0;
    m_vLastEnemyPos           = vec3_origin;
    m_iLastEnemyPosChangeTime = 0;
    m_vScriptGoal             = vec3_origin;
    m_bScriptGoalValid        = false;
    m_iNextWatchStepTime      = 0;

    m_iCuriousTime  = 0;
    m_iCuriousLevel = 0;
    SetCuriousAnimHint(0);

    m_bNoSurprise = false;
    memset(&m_pPotentialCoverNode, 0, sizeof(m_pPotentialCoverNode));
    m_iPotentialCoverCount = 0;
    m_pCoverNode           = NULL;
    m_iCoopCoverClaimTime  = 0;   // [HZM coop bug-1813] cover-relocation stamp
    m_iCoopReloAllow       = 0;   // [HZM coop bug-1815] bounding-overwatch permission expiry
    m_iCoopBoundOwnedUntil = 0;   // [HZM coop 2026-08-30] squad-brain ownership expiry (0 = nobody owns me)
    m_iCoopBoundDenyLog    = 0;   // [HZM coop 2026-08-30] BOUNDGATE deny print rate limit
    m_iCoopCoverThinkLast  = 0;   // [HZM coop bug-10935] last cover think, for the slept-in-COVER_SHOOT gap
    m_iCoopLootState       = 0;   // [HZM coop 2026-10-05] use-to-loot: body not searched
    m_iCoopLootLock        = -1;
    m_fCoopLootLockTime    = 0.0f;

    m_csSpecialAttack       = STRING_NULL;
    m_bNeedReload           = false;
    m_bInReload             = false;
    m_bFaceEnemy            = true;
    m_sCurrentPathNodeIndex = -1;

    m_iNextDisguiseTime       = 1;
    m_iDisguisePeriod         = 30000;
    m_fMaxDisguiseDistSquared = Square(256);
    m_iDisguiseLevel          = 1;

    m_patrolCurrentNode   = NULL;
    m_csPatrolCurrentAnim = STRING_ANIM_RUN_SCR;
    m_bPatrolWaitTrigger  = false;
    m_fInterval           = 128;
    m_iSquadStandTime     = 0;
    m_aimNode             = NULL;

    m_vHome       = vec3_origin;
    m_bFixedLeash = false;
    m_bHzmNoForcedCover = false;
    m_pTetherEnt  = NULL;

    m_pGrenade          = NULL;
    m_vGrenadePos       = vec3_origin;
    m_iFirstGrenadeTime = 0;
    m_bGrenadeBounced   = false;
    m_eGrenadeMode      = AI_GREN_TOSS_NONE;
    m_vGrenadeVel       = vec_zero;
    m_vKickDir          = vec_zero;

    m_fSoundAwareness     = 100;
    m_fGrenadeAwareness   = 20;
    m_fMaxNoticeTimeScale = 1.0f;
    m_fNoticeTimeScale    = 1.0f;

    m_iCanShootCheckTime  = 0;
    m_bCanShootEnemy      = false;
    m_bEnableEnemy        = true;
    m_bDesiredEnableEnemy = true;
    m_bEnablePain         = true;

    m_csAnimScript   = STRING_ANIM_IDLE_SCR;
    m_bAnimScriptSet = false;
    m_AnimMode       = ANIM_MODE_NORMAL;
    m_csAnimName     = STRING_EMPTY;
    m_csSayAnim      = STRING_EMPTY;
    m_csUpperAnim    = STRING_EMPTY;

    m_fRunAnimRate     = 1;
    m_fDfwRequestedYaw = 0;
    m_fDfwDerivedYaw   = 0;
    m_vDfwPos          = vec_zero;
    m_fDfwTime         = 0;

    m_AlarmNode = NULL;

    m_iWallDodgeTimeout = 0;
    m_WallDir           = 0;
    VectorClear2D(m_PrevObstacleNormal);

    m_csHeadModel      = STRING_EMPTY;
    m_csHeadSkin       = STRING_EMPTY;
    m_bNoIdleAfterAnim = false;
    m_csWeapon         = STRING_EMPTY;
    m_csLoadOut        = STRING_EMPTY;
    m_csCoopClothes    = STRING_EMPTY;

    m_fMaxShareDistSquared = 0;
    m_iRunHomeTime         = 0;
    m_iSuppressChance      = 50;

    m_bBreathSteam = false;

    m_fMoveDoneRadiusSquared = 0;

    m_bForceAttackPlayer = false;

    m_iLookFlags            = 0;
    m_iNextLookTime         = 0;
    m_fLookAroundFov        = 45;
    m_bHasDesiredLookDest   = false;
    m_bHasDesiredLookAngles = false;

    m_eDontFaceWallMode   = 0;
    m_iLastFaceDecideTime = 0;
    m_iOriginTime         = -1;
    m_fTurnDoneError      = 0;

    m_fBalconyHeight     = 128;
    m_bHzmGunSeat        = false;
    m_bHzmNoDfw          = false; // HZM coop [flgroups]
    m_iHzmFaceSlot       = -1;    // HZM coop [flface]
    m_fHzmFaceFade       = 0.1f;
    m_fHzmFaceMix        = 1.0f;
    m_fHzmGunSeatBack    = 62.4f;
    m_fHzmGunSeatDown    = 71.8f;
    m_bNoPlayerCollision = false;
    for (int i = 0; i < MAX_ORIGIN_HISTORY; i++) {
        VectorClear2D(m_vOriginHistory[i]);
    }
    m_iCurrentHistory = 0;
    m_bAnimating      = false;
    m_bIgnoreBadPlace = false;
    m_iBadPlaceIndex  = 0;
    m_bBecomeRunner   = false;
    m_bEnemySwitch    = true;
    m_iNationality    = ACTOR_NATIONALITY_DEFAULT;

    if (g_aistats) {
        PostEvent(EV_Actor_WriteStats, 1.0);
    }

    mVoiceType = -1;

    //
    // Added in OPM
    //  The variable isn't set in original
    //
    m_bSilent = false;
    m_bMumble = true;
}

/*
===============
Actor::~Actor

Destructor
===============
*/
Actor::~Actor()
{
    EndStates();
    ClearPatrolCurrentNode();
    ClearAimNode();
    ClearLookEntity();
    ClearPointEntity();
    ClearTurnEntity();

    entflags &= ~ECF_ACTOR;
}

/*
===============
Actor::setContentsSolid
===============
*/
void Actor::setContentsSolid(void)
{
    setContents(CONTENTS_NOBOTCLIP);
}

/*
===============
Actor::EndStates
===============
*/
void Actor::EndStates(void)
{
    for (int i = 0; i < NUM_THINKLEVELS; i++) {
        EndState(i);
    }
}

/*
===============
Actor::ClearStates
===============
*/
void Actor::ClearStates(void)
{
    for (int i = 0; i < NUM_THINKSTATES; i++) {
        SetThink((eThinkState)i, THINK_VOID);
    }
}

/*
===============
Actor::ResolveVoiceType
===============
*/
void Actor::ResolveVoiceType(void)
{
    char validVoice[128];

    if (mVoiceType == 'm') {
        // the level file of m1l2a gives the OSS man this letter, no voice has it: same random voice as before, no error line
        mVoiceType = -1;
    }

    if (mVoiceType != -1) {
        if (m_Team == TEAM_AMERICAN) {
            for (int i = 0; i < 3; i++) {
                if (gAmericanVoices[i][0] == mVoiceType) {
                    return;
                }
            }

            validVoice[0] = '\0';
            for (int i = 0; i < 3; i++) {
                strcat(validVoice, gAmericanVoices[i]);
                strcat(validVoice, " ");
            }
            Com_Printf("ERROR: Bad voice type %c.  Valid American voicetypes are: %s\n", mVoiceType, validVoice);
        } else {
            for (int i = 0; i < 3; i++) {
                if (gGermanVoices[i][0] == mVoiceType) {
                    return;
                }
            }

            validVoice[0] = '\0';
            for (int i = 0; i < 3; i++) {
                strcat(validVoice, gGermanVoices[i]);
                strcat(validVoice, " ");
            }
            Com_Printf("ERROR: Bad voice type %c.  Valid German voicetypes are: %s\n", mVoiceType, validVoice);
        }

        mVoiceType = -1;
    }

    if (mVoiceType == -1) {
        int d = random() * 3.0 * 0.99;

        if (m_Team == TEAM_AMERICAN) {
            mVoiceType = gAmericanVoices[d][0];
        } else {
            mVoiceType = gGermanVoices[d][0];
        }
    }
}

/*
===============
Actor::EventStart

Initialize actor.
===============
*/
void Actor::EventStart(Event *ev)
{
    ResolveVoiceType();
    setSize(MINS, MAXS); //notsure

    droptofloor(16384);

    SetControllerTag(HEAD_TAG, gi.Tag_NumForName(edict->tiki, "Bip01 Head"));
    SetControllerTag(TORSO_TAG, gi.Tag_NumForName(edict->tiki, "Bip01"));
    SetControllerTag(ARMS_TAG, gi.Tag_NumForName(edict->tiki, "Bip01 L UpperArm"));

    JoinNearbySquads(1024);

    if (level.Spawned()) {
        Unregister(STRING_SPAWN);
    }
}

/*
===============
Actor::ClearEnemies
===============
*/
void Actor::ClearEnemies(void)
{
    m_PotentialEnemies.RemoveAll();
    SetEnemy(NULL, false);
}

/*
===============
Actor::SetMoveInfo

Copies current move information to mm.
===============
*/
void Actor::SetMoveInfo(mmove_t *mm)
{
    memset(mm, 0, sizeof(mmove_t));

    velocity.copyTo(mm->velocity);
    origin.copyTo(mm->origin);

    mm->entityNum = entnum;

    mm->walking     = m_walking;
    mm->groundPlane = m_groundPlane;
    VectorCopy(m_groundPlaneNormal, mm->groundPlaneNormal);

    mm->frametime = level.frametime;

    if (m_bNoPlayerCollision) {
        mm->tracemask = MASK_TARGETPATH;
    } else {
        mm->tracemask = MASK_PATHSOLID;
    }

    VectorCopy(MINS, mm->mins);
    VectorCopy(MAXS, mm->maxs);
    mm->maxs[2] = 94;
}

/*
===============
Actor::CoopFailSafeGround

HZM [user 2026-09-01] Root-cause guard for "the box-carrying soldiers warp under the map when they
run into the tank traps" (m3l1a Omaha, and any other map with the same shape of bug).

Runs the failsafe drop-to-ground probe from vFrom and reports whether it found honest ground. The
validity test is not new - it is the one the engine already applies to every other drop-to-ground
in the game, Entity::droptofloor (entity.cpp:2669-2672):

    if (trace.fraction == 1 || trace.startsolid || trace.allsolid || !trace.ent) return false;

We drop the !trace.ent clause so this can never reject a case that works today.

Why fraction == 1 is the one that matters: CM_Trace copies the RAW, unmodified end point into
endpos when nothing was hit (cm_trace.c:1398-1400), so a probe that misses hands back
vFrom - (0,0,16384). And a probe that starts under the ground DOES miss: MOHAA terrain is only a
32-unit-thick collision shell (CM_CheckStartInsideTerrain, cm_terrain.c:911-914; CM_CheckTerrainPlane,
cm_terrain.c:348-356 reports no hit once both ends are deeper than 32), and CM_TraceThroughBrush
leaves fraction at 1 for any brush the trace starts inside but exits (cm_trace.c:659-668) - which a
16384-unit downward endpoint always does.
===============
*/
bool Actor::CoopFailSafeGround(const Vector& vFrom, Vector& vGroundOut)
{
    trace_t trace;

    trace = G_Trace(
        vFrom,
        PLAYER_BASE_MIN,
        PLAYER_BASE_MAX,
        vFrom - Vector(0, 0, 16384),
        (Entity *)NULL,
        MASK_MOVEINFO,
        false,
        "Actor::CoopFailSafeGround"
    );

    if (trace.fraction == 1.0f || trace.startsolid || trace.allsolid) {
        return false;
    }

    vGroundOut = trace.endpos;

    return true;
}

/*
===============
Actor::CoopFailSafeDestSane

HZM [user 2026-09-01] Last line of defence, applied to EVERY failsafe destination whichever caller
produced it. A point outside the world model bounds is not somewhere an actor can legally be, and
no legitimate ground point is ever outside them.
===============
*/
bool Actor::CoopFailSafeDestSane(const Vector& vDest)
{
    int    i;
    Vector vMin;
    Vector vMax;

    // NaN/inf can only reach here from a corrupt trace. Written as !(in range) so NaN fails.
    for (i = 0; i < 3; i++) {
        if (!(vDest[i] > -1.0e9f && vDest[i] < 1.0e9f)) {
            return false;
        }
    }

    if (!world) {
        return true;
    }

    vMin = world->GetMinBounds();
    vMax = world->GetMaxBounds();

    // World::World() early-returns long before it reaches the gi.ModelBoundsFromName call
    // (worldspawn.cpp:562-565, :639) whenever LoadingSavegame is set, and World::Archive
    // (worldspawn.cpp:1175) never stores bounds - so after a savegame load these are the zero
    // Vectors the ctor left behind. Degenerate bounds are not evidence of anything: skip the test
    // rather than gate live AI on garbage.
    if (vMax[0] - vMin[0] < 1.0f || vMax[1] - vMin[1] < 1.0f || vMax[2] - vMin[2] < 1.0f) {
        return true;
    }

    // 64 units of slack. The probe hull is PLAYER_BASE (+-15.5 in x/y, zero height) and a real
    // ground point sits ON the world model surface, never outside its bounding box.
    for (i = 0; i < 3; i++) {
        if (vDest[i] < vMin[i] - 64.0f || vDest[i] > vMax[i] + 64.0f) {
            return false;
        }
    }

    return true;
}

/*
===============
Actor::CoopRescueSpot

HZM [bug-13985, user 2026-12-24 "if you know why it happens, fix it so it doesn't happen"]
The failsafe is a straight move WITHOUT collision to the point he wants to reach. It starts because something
stands between him and that point, so by its nature it led through obstacles, and it could end inside one.

Now the way is swept with his whole body box first, against everything that stops him when he walks except other
people. If the straight way is blocked he goes round: free spots at eleven bearings and four distances round him,
the shortest way over a spot from which the rest is clear too. If there is none, the spot that brings him nearest.
If there is no free spot at all he stays where he is and it is tried again half a second later.
A man who is already inside something may leave it: only his target spot has to be free then. He takes the shortest way
out and asks again from there; straight to the point he wants to reach only when that is within 96 units.

Where it is on: Actor::CoopRescueOn (actor_noclip.cpp).
===============
*/
static const float COOP_RESCUE_LIFT = 19.0f; // a step above the ground, as a walking man clears it

int Actor::CoopRescueMask(void)
{
    return MASK_PATHSOLID & ~(CONTENTS_BODY | CONTENTS_TRIGGER);
}

bool Actor::CoopRescueFits(const Vector& vAt)
{
    Vector  vFeet = vAt + Vector(0, 0, COOP_RESCUE_LIFT);
    trace_t tr    = G_Trace(
        vFeet, MINS, Vector(MAXS[0], MAXS[1], 94 - COOP_RESCUE_LIFT), vFeet, this, CoopRescueMask(), true, "Actor::CoopRescueFits"
    );

    return !tr.startsolid && !tr.allsolid;
}

// how much of the way is free, 0 .. 1
float Actor::CoopRescueWay(const Vector& vFrom, const Vector& vTo)
{
    trace_t tr = G_Trace(
        vFrom + Vector(0, 0, COOP_RESCUE_LIFT),
        MINS,
        Vector(MAXS[0], MAXS[1], 94 - COOP_RESCUE_LIFT),
        vTo + Vector(0, 0, COOP_RESCUE_LIFT),
        this,
        CoopRescueMask(),
        true,
        "Actor::CoopRescueWay"
    );

    return (tr.startsolid || tr.allsolid) ? 0.0f : tr.fraction;
}

// the same way on foot, along the ground: a staircase stops the straight sweep, although he only has to climb it (cellar of
// Their Dying Breath: men waited on the stairs and held the player up, up to 48 s). Not on m3l1a: the low end of a leaning
// obstacle would count as a stair there
bool Actor::CoopRescueWalk(const Vector& vFrom, const Vector& vTo)
{
    const Vector vLift(0, 0, COOP_RESCUE_LIFT);
    const Vector vTop(MAXS[0], MAXS[1], 94 - COOP_RESCUE_LIFT);
    Vector       vGo = vTo - vFrom;
    Vector       p   = vFrom;
    float        fLeft;

    if (!Q_stricmp(level.mapname.c_str(), "m3l1a")) {
        return false;
    }

    vGo[2] = 0;
    fLeft  = vGo.length();
    if (fLeft > 512.0f) {
        return false;
    }
    if (fLeft > 0) {
        vGo *= 1.0f / fLeft;
    }

    while (fLeft > 0) {
        const float  fStep = Q_min(fLeft, 12.0f);
        const Vector vNext = p + vGo * fStep;
        trace_t      tr;

        tr = G_Trace(p + vLift, MINS, vTop, vNext + vLift, this, CoopRescueMask(), true, "Actor::CoopRescueWalk");
        if (tr.startsolid || tr.allsolid || tr.fraction < 1.0f) {
            return false;
        }
        tr = G_Trace(vNext + vLift, MINS, vTop, vNext - vLift, this, CoopRescueMask(), true, "Actor::CoopRescueWalk down");
        if (tr.startsolid || tr.allsolid || tr.fraction >= 1.0f) {
            return false; // no step, but a drop
        }
        p = tr.endpos;
        fLeft -= fStep;
    }

    return fabs(p[2] - vTo[2]) <= COOP_RESCUE_LIFT;
}

// the ground his body comes to rest on at vAt, at most fRise above or 128 below that height
bool Actor::CoopRescueGround(const Vector& vAt, float fRise, Vector& vOut)
{
    trace_t tr = G_Trace(
        vAt + Vector(0, 0, fRise),
        MINS,
        Vector(MAXS[0], MAXS[1], 94),
        vAt - Vector(0, 0, 128),
        this,
        CoopRescueMask(),
        true,
        "Actor::CoopRescueGround"
    );

    if (tr.startsolid || tr.allsolid || tr.fraction == 1.0f) {
        return false;
    }

    vOut = tr.endpos;
    return true;
}

bool Actor::CoopRescueSpot(const Vector& vDest, Vector& vSpot)
{
    static const float yaws[]  = {0, 30, -30, 60, -60, 90, -90, 120, -120, 150, -150};
    static const float dists[] = {48, 96, 160, 240};
    Vector             vEnd = vDest;
    Vector             vGo, p, vDir;
    bool               bInside, bFound = false;
    float              fBest = 1.0e9f, fYaw, fCost, fLen, fWay;
    size_t             i, j;

    CoopRescueGround(vDest, 32, vEnd);
    bInside = !CoopRescueFits(origin);

    if (CoopRescueFits(vEnd) && (bInside ? (vEnd - origin).length() <= 96.0f : CoopRescueWay(origin, vEnd) >= 1.0f || CoopRescueWalk(origin, vEnd))) {
        // nothing in the way but people: exactly as before
        vSpot = vDest;
        return true;
    }

    vGo    = vEnd - origin;
    vGo[2] = 0;
    fYaw   = vGo.length() > 1.0f ? RAD2DEG(atan2(vGo[1], vGo[0])) : angles[1];

    for (j = 0; j < ARRAY_LEN(dists); j++) {
        for (i = 0; i < ARRAY_LEN(yaws); i++) {
            const float a = DEG2RAD(fYaw + yaws[i]);

            vDir = Vector(cos(a), sin(a), 0);
            if (!CoopRescueGround(origin + vDir * dists[j], 18.0f + 0.3f * dists[j], p)) {
                continue;
            }

            if (!CoopRescueFits(p) || (!bInside && CoopRescueWay(origin, p) < 1.0f) || CoopRescueBodyAt(p)) {
                continue;
            }

            // what is left from there; a part he cannot see a clear way through counts three times
            fLen  = (vEnd - p).length();
            fWay  = CoopRescueWay(p, vEnd);
            if (!bInside && fWay < 1.0f && fLen > (vEnd - origin).length() - 8.0f) {
                continue; // brings him nothing: he would walk to and fro between two such spots
            }
            fCost = dists[j] + fLen * (fWay + (1.0f - fWay) * 3.0f);

            if (fCost < fBest) {
                fBest  = fCost;
                vSpot  = p;
                bFound = true;
            }
        }

        if (bInside && bFound) {
            break; // out of it by the shortest way
        }
    }

    return bFound;
}

// test aid: does any living player have this man in view (60 degrees to each side of the way he looks, inside the farplane, head or chest free)
bool Actor::CoopSeenByPlayer(void)
{
    if (hidden() || (edict->r.svFlags & SVF_NOCLIENT)) {
        return false;
    }

    for (int i = 0; i < game.maxclients; i++) {
        gentity_t *e = &g_entities[i];

        if (!e->inuse || !e->client || !e->entity || e->entity->IsDead()) {
            continue;
        }

        Player *p = static_cast<Player *>(e->entity);
        if (p->IsSpectator()) {
            continue;
        }

        // HZM [bug-13985] in a camera scene he looks through the camera, not out of his own head
        const bool bCamera = (e->client->ps.pm_flags & PMF_CAMERA_VIEW) != 0;
        Vector vEye = bCamera ? Vector(e->client->ps.camera_origin) : p->origin + Vector(0, 0, p->viewheight);
        Vector vFwd, vLeft, vUp;
        Vector vTo  = origin + Vector(0, 0, 48) - vEye;
        float  fDist = vTo.length();

        // as far as the map draws right now; under water the murk hides everything beyond 2200
        float fFar = world->farplane_distance > 0 ? world->farplane_distance : 3500.0f;
        if (fFar > 2200.0f && (gi.pointcontents(vEye, 0) & CONTENTS_WATER)) {
            fFar = 2200.0f;
        }
        if (fDist > fFar || fDist < 1.0f) {
            continue;
        }

        AngleVectors(bCamera ? e->client->ps.camera_angles : e->client->ps.viewangles, vFwd, vLeft, vUp);
        const float fAhead = Vector::Dot(vTo, vFwd);
        if (bCamera) {
            // a camera does not turn at the player's will: the edges of a wide picture count
            const Vector vHead = vTo + Vector(0, 0, 28), vFeet = vTo - Vector(0, 0, 48);
            if (fAhead <= 0 || fabs(Vector::Dot(vTo, vLeft)) > 1.6f * fAhead
                || Vector::Dot(vHead, vUp) < -0.64f * Vector::Dot(vHead, vFwd)
                || Vector::Dot(vFeet, vUp) > 0.64f * Vector::Dot(vFeet, vFwd)) {
                continue;
            }
        } else if (fAhead < 0.5f * fDist) {
            continue;
        }

        if (G_SightTrace(vEye, vec_zero, vec_zero, origin + Vector(0, 0, 72), p, this, MASK_OPAQUE, false, "CoopSeenByPlayer")
            || G_SightTrace(vEye, vec_zero, vec_zero, origin + Vector(0, 0, 44), p, this, MASK_OPAQUE, false, "CoopSeenByPlayer")) {
            return true;
        }
    }

    return false;
}

/*
===============
Actor::CoopSolidWatch

HZM [bug-13985] test aid, coop_actorSolidDebug 1 only. Says for every living man when he is inside something, when he
stands more than 2 s on top of something, and when he rises more than 36 units in half a second, with his name,
where and when he first thought, and which think he is in.
===============
*/
void Actor::CoopSolidWatch(void)
{
    static struct {
        float  spawn;
        int    bornTime, inTime, topTime, upTime;
        Vector born, inAt, upFrom;
        bool   topSaid, crossed;
        Vector last;
    } w[MAX_GENTITIES];
    static int iCensus;

    auto& s = w[entnum];

    if (s.spawn != edict->spawntime || level.inttime < s.bornTime) {
        s.spawn    = edict->spawntime;
        s.bornTime = s.upTime = level.inttime;
        s.inTime = s.topTime = 0;
        s.born = s.upFrom = origin;
        s.topSaid         = false;
        s.crossed         = false;
        s.last            = origin;
        if (CoopSeenByPlayer()) {
            gi.Printf(
                "^~^~^ SOLIDWATCH SEEN ent=%d tn='%s' t=%d appears at %.0f %.0f %.0f model=%s\n",
                entnum, targetname.c_str(), level.inttime, origin[0], origin[1], origin[2], model.c_str()
            );
        }
    }

    if ((origin - s.last).length() > 64.0f) {
        if (!IsDead() && edict->s.parent == ENTITYNUM_NONE && CoopSeenByPlayer()) {
            gi.Printf(
                "^~^~^ SOLIDWATCH SEEN ent=%d tn='%s' t=%d jumps from %.0f %.0f %.0f to %.0f %.0f %.0f\n",
                entnum, targetname.c_str(), level.inttime, s.last[0], s.last[1], s.last[2], origin[0], origin[1], origin[2]
            );
        }
        s.upFrom = origin;
        s.upTime = level.inttime;
    }
    s.last = origin;

    if (level.inttime < iCensus - 60000 || level.inttime >= iCensus) {
        int iExtra = 0, iNamed = 0, iFoe = 0;

        iCensus = level.inttime + 30000;
        for (int i = game.maxclients; i < globals.num_entities; i++) {
            gentity_t *e = &g_entities[i];
            if (e->inuse && e->entity && e->entity->IsSubclassOfActor() && !e->entity->IsDead()) {
                Actor *a = static_cast<Actor *>(e->entity);
                (a->m_Team != TEAM_AMERICAN ? iFoe : a->targetname.length() ? iNamed : iExtra)++;
            }
        }
        gi.Printf(
            "^~^~^ SOLIDWATCH CENSUS t=%d friends without name=%d with name=%d enemies=%d\n", level.inttime, iExtra, iNamed, iFoe
        );
    }

    if (IsDead()) {
        return;
    }

    const char *pszThink = m_pszDebugState ? m_pszDebugState : "";
    const bool  bIn      = !CoopRescueFits(origin);

    if (bIn != (s.inTime != 0)) {
        gi.Printf(
            "^~^~^ SOLIDWATCH %s ent=%d tn='%s' t=%d at %.0f %.0f %.0f for %d ms born t=%d %.0f %.0f %.0f think=%s/%d solid=%d\n",
            bIn ? "IN" : "OUT", entnum, targetname.c_str(), level.inttime, origin[0], origin[1], origin[2],
            bIn ? 0 : level.inttime - s.inTime, s.bornTime, s.born[0], s.born[1], s.born[2], pszThink,
            (int)m_ThinkState, (int)edict->solid
        );
        s.inTime = bIn ? level.inttime : 0;
        if (bIn) {
            // what is it?
            const Vector vFeet = origin + Vector(0, 0, COOP_RESCUE_LIFT);
            trace_t      tr    = G_Trace(
                vFeet, MINS, Vector(MAXS[0], MAXS[1], 94 - COOP_RESCUE_LIFT), vFeet, this, CoopRescueMask(), true, "CoopSolidWatch"
            );
            gentity_t *e = tr.entityNum < ENTITYNUM_WORLD ? &g_entities[tr.entityNum] : NULL;
            gi.Printf(
                "^~^~^ SOLIDWATCH THING ent=%d tn='%s' t=%d is num=%d class=%s model=%s name='%s'\n", entnum, targetname.c_str(),
                level.inttime, tr.entityNum, e && e->entity ? e->entity->getClassname() : "world",
                e && e->entity ? e->entity->model.c_str() : "", e && e->entity ? e->entity->targetname.c_str() : ""
            );
        }
    }

    int iLow = 0;
    for (int i = 0; i < 4 && !bIn; i++) {
        Vector  o = origin + Vector(i == 0 ? 72 : i == 1 ? -72 : 0, i == 2 ? 72 : i == 3 ? -72 : 0, 24);
        trace_t tr =
            G_Trace(o, vec_zero, vec_zero, o - Vector(0, 0, 400), this, CoopRescueMask(), false, "Actor::CoopSolidWatch");
        iLow += !tr.startsolid && tr.endpos[2] < origin[2] - 30.0f;
    }

    if (iLow < 3) {
        s.topTime = 0;
        s.topSaid = false;
    } else if (!s.topTime) {
        s.topTime = level.inttime;
    } else if (!s.topSaid && level.inttime - s.topTime > 2000) {
        s.topSaid = true;
        gi.Printf(
            "^~^~^ SOLIDWATCH TOP ent=%d tn='%s' t=%d at %.0f %.0f %.0f born t=%d %.0f %.0f %.0f think=%s/%d solid=%d\n",
            entnum, targetname.c_str(), level.inttime, origin[0], origin[1], origin[2], s.bornTime, s.born[0], s.born[1],
            s.born[2], pszThink, (int)m_ThinkState, (int)edict->solid
        );
    }

    // coop_actorSolidDebug over 1 is a line in y: who gets past it, and how long he took (the beach: 2600)
    const int iLine = gi.Cvar_Get("coop_actorSolidDebug", "0", 0)->integer;
    if (iLine > 1 && !s.crossed && s.born[1] < iLine - 400 && origin[1] > iLine) {
        s.crossed = true;
        gi.Printf(
            "^~^~^ SOLIDWATCH CROSS ent=%d tn='%s' t=%d born t=%d %.0f %.0f %.0f\n",
            entnum, targetname.c_str(), level.inttime, s.bornTime, s.born[0], s.born[1], s.born[2]
        );
    }

    if (level.inttime - s.upTime >= 500) {
        if (origin[2] - s.upFrom[2] > 36.0f && (origin - s.upFrom).lengthXY() < 150.0f) {
            gi.Printf(
                "^~^~^ SOLIDWATCH UP ent=%d tn='%s' t=%d by %.0f from %.0f %.0f %.0f born t=%d %.0f %.0f %.0f think=%s/%d\n",
                entnum, targetname.c_str(), level.inttime, origin[2] - s.upFrom[2], s.upFrom[0], s.upFrom[1], s.upFrom[2],
                s.bornTime, s.born[0], s.born[1], s.born[2], pszThink, (int)m_ThinkState
            );
        }
        s.upTime = level.inttime;
        s.upFrom = origin;
    }
}

/*
===============
Actor::DoFailSafeMove

===============
*/
void Actor::DoFailSafeMove(vec3_t dest)
{
    // HZM [user 2026-09-01] Choke point. Both callers - the ANIM_MODE_DEST probe in
    // Actor::GetMoveInfo and node->point on the ANIM_MODE_PATH side - land here, and what happens
    // next has no collision at all: Think_NoClip (actor_noclip.cpp:50-66) lerps origin toward
    // m_NoClipDest and commits it with SafeSetOrigin, a bare setOrigin with no trace, and it does
    // not call PostThink, so DoMove/MmoveSingle never runs for the duration. Collision is not
    // bypassed for one write, it is absent for the whole move. A destination outside the world
    // therefore drops a live actor out of the map with nothing to stop him. Refuse it here rather
    // than trusting the caller, and say so out loud instead of corrupting his position silently.
    if (!CoopFailSafeDestSane(Vector(dest))) {
        // hit_obstacle_time is a dead field (written once in Actor::Actor, archived, never read),
        // reused here purely as a 1 Hz print throttle - a blocked actor re-enters this path every
        // frame. No savegame format change: it was already archived.
        if (level.inttime >= hit_obstacle_time + 1000) {
            hit_obstacle_time = level.inttime;
            gi.Printf(
                "^~^~^ FAILSAFE REJECT ent=%d '%s' dest (%.0f %.0f %.0f) is outside the world - actor left in "
                "place\n",
                entnum,
                targetname.c_str(),
                dest[0],
                dest[1],
                dest[2]
            );
        }

        VectorClear(velocity);
        return;
    }

    Vector vSpot(dest);

    // HZM [bug-13985, bug-14044] never into anybody, never into anything solid - see actor_noclip.cpp
    if (!CoopRescueStart(Vector(dest), vSpot)) {
        VectorClear(velocity);
        return;
    }

    Com_Printf("(entnum %d, radnum %d) blocked, doing failsafe\n", entnum, radnum);

    VectorCopy(vSpot, m_NoClipDest);

    SetThinkState(THINKSTATE_NOCLIP, THINKLEVEL_NOCLIP);
}

// HZM [user 2026-08-10] E2 (master plan v2, Phase B1) - two helpers for the obstacle-bump branches.
//
// CoopBumpPlayer: return the player the actor ACTUALLY collided with, instead of assuming client 0.
// MM_AddTouchEnt (g_mmove.cpp:83-102) is what raises hit_temp_obstacle|1, and it does so having just
// added that entity to mm->touchents - so the real bumper is in the touch list. The old code asked
// G_GetEntity(0) and then judged the collision by the HOST's disguise state, which in 4-player is
// simply the wrong person: a client body-blocking a corridor was judged by whether the host happened
// to be holstered. Falls back to entity 0 when no player is in the list, so single player - where
// the only player IS entity 0 - is provably unchanged.
//
// CoopSceneAnimHold: true when this actor is running a SCRIPTED ANIMATION (THINK_ANIM, set by the
// anim / anim_scripted / anim_noclip events at :10909/:10923/:10937). BecomeTurretGuy rewrites the
// think map permanently, so calling it on a welder or a card player destroys the scene - measured as
// bug-1640, and the same reasoning that already exempts a manned MG42 gunner. The actor still reacts
// (ForceAttackPlayer is left to the caller); it just keeps the think its scene depends on.
Player *Actor::CoopBumpPlayer(mmove_t *mm)
{
    if (mm) {
        for (int i = 0; i < mm->numtouch; i++) {
            Entity *pTouched = G_GetEntity(mm->touchents[i]);

            if (pTouched && pTouched->IsSubclassOfPlayer()) {
                return static_cast<Player *>(pTouched);
            }
        }
    }

    return static_cast<Player *>(G_GetEntity(0));
}

bool Actor::CoopSceneAnimHold(void)
{
    return CurrentThink() == THINK_ANIM;
}

/*
===============
Actor::GetMoveInfo

Fetch current move information from mm.
===============
*/
void Actor::GetMoveInfo(mmove_t *mm)
{
    m_walking     = mm->walking;
    m_groundPlane = mm->groundPlane;
    VectorCopy(mm->groundPlaneNormal, m_groundPlaneNormal);
    groundentity = NULL;

    TouchStuff(mm);

    switch (m_eAnimMode) {
    case ANIM_MODE_DEST:
        if (!mm->hit_temp_obstacle && mm->hit_obstacle) {
            Vector vGround;

            // HZM [user 2026-09-01] The failsafe probes straight DOWN FROM THE WAYPOINT, not from
            // the actor - so a buried waypoint, not the tank trap, is what decides where he ends
            // up. The old code fed trace.endpos to DoFailSafeMove unconditionally; when the probe
            // found nothing, that value is m_Dest - (0,0,16384). Validate it first
            // (Actor::CoopFailSafeGround) and only then use it. Every case that works today takes
            // this branch and behaves exactly as before.
            if (CoopFailSafeGround(m_Dest, vGround)) {
                DoFailSafeMove(vGround);
            } else {
                // Second chance from a start known NOT to be in solid: the destination x/y at the
                // actor own head height. He is standing on legal ground this frame, so that start
                // is legal ground plus at most 94 units. This only ever runs in cases that used to
                // produce the 16384-unit drop, so it cannot regress a working one. Arrival is
                // tested in x/y only (UpdatePatrolCurrentNode), so recovering the correct z here
                // still lets the script waittill movedone fire.
                Vector vRetry(m_Dest[0], m_Dest[1], origin[2] + MAXS[2]);

                if (CoopFailSafeGround(vRetry, vGround)) {
                    DoFailSafeMove(vGround);
                } else if (level.inttime >= hit_obstacle_time + 1000) {
                    hit_obstacle_time = level.inttime;
                    gi.Printf(
                        "^~^~^ FAILSAFE NOGROUND ent=%d '%s' waypoint (%.0f %.0f %.0f) has no ground under it - "
                        "actor left in place\n",
                        entnum,
                        targetname.c_str(),
                        m_Dest[0],
                        m_Dest[1],
                        m_Dest[2]
                    );
                }
            }
        } else if (mm->hit_temp_obstacle && (mm->hit_temp_obstacle & 1)) {
            Player *p;

            // [user 2026-08-10] E2: the ACTUAL bumper, not the host (see CoopBumpPlayer).
            p = CoopBumpPlayer(mm);

            // HZM coop: G_GetEntity(0) is NULL while client 0 is still connecting (CS_PRIMED,
            // before ClientBegin spawns the player). Patrol AI bumping a temp obstacle in that
            // window crashed every machine on m1l2a/m1l2b/m1l3c (bug-242 root cause). No player
            // entity = nobody to blame for the obstacle - just skip the aggression branch.
            if (p && !IsTeamMate(p)) {
                if (!m_bEnableEnemy) {
                    m_bDesiredEnableEnemy = true;
                    UpdateEnableEnemy();
                }

                // [user 2026-08-07] Do not convert a manned MG42 gunner. BecomeTurretGuy rewrites the
                // think map away from machinegunner PERMANENTLY, and this branch fires merely because
                // the player bumped into him. He should still react - but with the gun he is already
                // on. See Actor::CoopMannedTurretHold.
                // [user 2026-08-10] E2: also hold for an actor mid-scripted-animation - BecomeTurretGuy
                // would rewrite its think map and end the scene (bug-1640).
                if (!CoopMannedTurretHold() && !CoopSceneAnimHold()) {
                    BecomeTurretGuy();
                }
                ForceAttackPlayer();
            }
        }
        break;
    case ANIM_MODE_PATH:
    case ANIM_MODE_PATH_GOAL:
        if (mm->hit_temp_obstacle) {
            if (mm->hit_temp_obstacle & 1) {
                Player *p;

                m_Path.Clear();
                // [user 2026-08-10] E2: the ACTUAL bumper, not the host (see CoopBumpPlayer).
                p = CoopBumpPlayer(mm);

                // HZM coop: NULL while client 0 is connecting - see the ANIM_MODE_NORMAL
                // obstacle branch above (bug-242)
                if (p && !IsTeamMate(p)) {
                    if (!m_bEnableEnemy) {
                        m_bDesiredEnableEnemy = true;
                        UpdateEnableEnemy();
                    }

                    // [user 2026-08-07] Do not convert a manned MG42 gunner. BecomeTurretGuy rewrites the
                    // think map away from machinegunner PERMANENTLY, and this branch fires merely because
                    // the player bumped into him. He should still react - but with the gun he is already
                    // on. See Actor::CoopMannedTurretHold.
                    // [user 2026-08-10] E2: also hold for an actor mid-scripted-animation (bug-1640).
                    if (!CoopMannedTurretHold() && !CoopSceneAnimHold()) {
                        BecomeTurretGuy();
                    }
                    ForceAttackPlayer();
                }
            }

            VectorClear(velocity);
        } else if (mm->hit_obstacle) {
            if (level.inttime >= m_Path.Time() + 1000) {
                m_Path.ReFindPath(origin, this);
            } else {
                PathInfo *node = m_Path.NextNode();

                if (!node
                    || !m_Path.IsAccurate()
                           && (node == m_Path.LastNode() && m_Path.CurrentNode() != m_Path.StartNode())) {
                    m_Path.Clear();
                    VectorClear(velocity);
                    return;
                }

                if (m_Path.CurrentNode() == m_Path.StartNode()) {
                    // [fl110 2026-12-22 bug-13692] rate-limited per actor and naming him: a man stuck on his path's
                    // start printed this every frame (1_1 bridge: 209 lines over the d11 runs; logfile 2 flushes each
                    // line - the console spam and the lag the user saw). g_hzmFailsafeLog 2 = every time (before), 0 = off
                    static cvar_t *pFsLog = NULL;
                    static int     s_fsT[MAX_GENTITIES];
                    static int     s_fsN[MAX_GENTITIES];
                    if (!pFsLog) {
                        pFsLog = gi.Cvar_Get("g_hzmFailsafeLog", "1", 0);
                    }
                    if (pFsLog->integer >= 2) {
                        Com_Printf(
                            "^~^~^ BAD FAILSAFE: %.2f %.2f %.2f, '%s'\n",
                            origin[0],
                            origin[1],
                            origin[2],
                            targetname.c_str()
                        );
                    } else if (pFsLog->integer == 1 && entnum >= 0 && entnum < MAX_GENTITIES) {
                        s_fsN[entnum]++;
                        if (!s_fsT[entnum] || level.inttime - s_fsT[entnum] >= 10000 || level.inttime < s_fsT[entnum]) {
                            Vector vGoal = m_Path.LastNode() ? Vector(m_Path.LastNode()->point) : vec_zero;
                            Com_Printf(
                                "^~^~^ BAD FAILSAFE: %.2f %.2f %.2f, '%s' ent %d x%d (10 s) goal %.0f %.0f %.0f t %.1f\n",
                                origin[0],
                                origin[1],
                                origin[2],
                                targetname.c_str(),
                                entnum,
                                s_fsN[entnum],
                                vGoal[0],
                                vGoal[1],
                                vGoal[2],
                                level.time
                            );
                            s_fsT[entnum] = level.inttime ? level.inttime : 1;
                            s_fsN[entnum] = 0;
                        }
                    }
                }

                // [HZM eawire 2026-12-17] the failsafe is a straight noclip move (Think_NoClip, no collision). It must
                // never carry him to a point with NO FLOOR: Their Dying Breath, a German blocked against the south
                // boundary clip was stepped through it toward a path point in the void beyond and fell out of the
                // world (EAVOID 510 / 606 / 126). The first version refused any move a waist-high trace found a wall
                // across; walk2 showed that strands men whose path legitimately slides round a crate (559 refusals for
                // one man) - stock lets those through, so this only checks the destination: open, and a floor under it
                // within 96u. coop_failsafeWallGuard: -1 (default) = the converted disc maps only (coop_ea_* /
                // coop_fl_*), 1 = every map, 0 = stock. A global default waits for the stock-map comparison
                {
                    static cvar_t *coop_failsafeWallGuard = NULL;
                    if (!coop_failsafeWallGuard) {
                        coop_failsafeWallGuard = gi.Cvar_Get("coop_failsafeWallGuard", "-1", 0);
                    }
                    int guard = coop_failsafeWallGuard->integer;
                    if (guard < 0) {
                        const char *mn = level.mapname.c_str();
                        guard = (!Q_stricmpn(mn, "coop_ea_", 8) || !Q_stricmpn(mn, "coop_fl_", 8)) ? 1 : 0;
                    }
                    if (guard > 0) {
                        static const Vector fmins(-8, -8, 0);
                        static const Vector fmaxs(8, 8, 8);
                        Vector  vDest(node->point);
                        trace_t tr = G_Trace(
                            vDest + Vector(0, 0, 16), fmins, fmaxs, vDest - Vector(0, 0, 96), this,
                            CONTENTS_SOLID | CONTENTS_MONSTERCLIP, qfalse, "Actor::GetMoveInfo failsafe floor"
                        );
                        if (tr.startsolid || tr.allsolid || tr.fraction >= 1.0f) {
                            PathInfo *last = m_Path.LastNode();
                            Com_Printf(
                                "^~^~^ FAILSAFE NOFLOOR (entnum %d) at %.0f %.0f %.0f: next %.0f %.0f %.0f end %.0f %.0f "
                                "%.0f has %s - no noclip\n",
                                entnum, origin[0], origin[1], origin[2], vDest[0], vDest[1], vDest[2],
                                last ? last->point[0] : 0.0f, last ? last->point[1] : 0.0f,
                                last ? last->point[2] : 0.0f, tr.startsolid ? "no room" : "no floor"
                            );
                            m_Path.Clear();
                            VectorClear(velocity);
                            return;
                        }
                    }
                }

                DoFailSafeMove(node->point);
            }
        } else if (DotProduct2D(mm->velocity, velocity) < -0.7f && level.inttime >= m_Path.Time() + 1000) {
            m_Path.ReFindPath(origin, this);
        }
        break;
    default:
        break;
    }

    setOrigin(mm->origin);

    if (VectorLengthSquared(mm->velocity) < 1) {
        VectorClear(velocity);
    } else {
        VectorCopy(mm->velocity, velocity);
    }
}

/*
===============
Actor::TouchStuff

===============
*/
void Actor::TouchStuff(mmove_t *mm)
{
    int        i, j;
    gentity_t *other;
    Event     *event;

    if (getMoveType() != MOVETYPE_NOCLIP) {
        G_TouchTriggers(this);
    }

    for (i = 0; i < mm->numtouch; i++) {
        other = &g_entities[mm->touchents[i]];

        for (j = 0; j < i; j++) {
            if (&g_entities[j] == other) {
                break;
            }
        }

        if (j != i) {
            // duplicated
            continue;
        }

        // Don't bother touching the world
        if (!other->entity || other->entity == world) {
            continue;
        }

        event = new Event(EV_Touch);
        event->AddEntity(this);
        other->entity->ProcessEvent(event);

        event = new Event(EV_Touch);
        event->AddEntity(other->entity);
        ProcessEvent(event);
    }
}

/*
===============
Actor::ResetBoneControllers

Reset Bone Controllers.
===============
*/
void Actor::ResetBoneControllers(void)
{
    if (edict->s.bone_tag[HEAD_TAG] != -1) {
        SetControllerAngles(HEAD_TAG, vec_zero);
    }
    if (edict->s.bone_tag[TORSO_TAG] != -1) {
        SetControllerAngles(TORSO_TAG, vec_zero);
    }
    if (edict->s.bone_tag[ARMS_TAG] != -1) {
        SetControllerAngles(ARMS_TAG, vec_zero);
    }
}

/*
===============
Actor::UpdateBoneControllers

Update Bone Controllers.
Reversed incorrectly, since decompiled output has different behaviour as reversed output.
===============
*/
void Actor::UpdateBoneControllers(void)
{
    float  pitchError, yawError, error;
    float  max_change, max_accel_change, min_accel_change;
    Vector headAngles, torsoAngles;
    float  tolerable_error;
    vec3_t LocalLookAngles;
    float  torsoYawError;

    if (m_bHasDesiredLookAngles) {
        vec3_t        myAxis[3];
        vec3_t        eyePosition;
        vec3_t        lookAxis[3];
        vec3_t        endPosition;
        vec3_t        worldLookAngles;
        vec3_t        lineVec;
        int           tagnum;
        orientation_t tag_or;
        Vector        vError;

        if (g_showlookat->integer == entnum || g_showlookat->integer == -1) {
            tagnum = gi.Tag_NumForName(edict->tiki, "eyes bone");
            tag_or = G_TIKI_Orientation(edict, tagnum & TAG_MASK);
            AnglesToAxis(angles, myAxis);

            VectorCopy(origin, eyePosition);

            for (int i = 0; i < 3; i++) {
                VectorMA(eyePosition, tag_or.origin[i], myAxis[i], eyePosition);
            }

            Vector vEndPoint;

            if (m_bHasDesiredLookDest) {
                vEndPoint = m_vDesiredLookDest;
            } else if (m_pLookEntity) {
                if (m_pLookEntity->IsSubclassOfSentient()) {
                    Sentient *sent = static_cast<Sentient *>(m_pLookEntity.Pointer());
                    vEndPoint      = sent->EyePosition();
                } else {
                    vEndPoint = m_pLookEntity->centroid;
                }
            }

            for (int i = 0; i < 3; i++) {
                worldLookAngles[i] = m_DesiredLookAngles[i] + angles[i];
            }

            AnglesToAxis(worldLookAngles, lookAxis);

            Vector vEndPointDir = vEndPoint - eyePosition;
            vEndPointDir.normalize();

            // calculate the error
            Vector vError = vEndPointDir - lookAxis[0];

            if (vError.length() >= 0.1f) {
                VectorSet(lineVec, 128, 0, 0);
                VectorCopy(eyePosition, endPosition);

                for (int i = 0; i < 3; i++) {
                    VectorMA(endPosition, lineVec[i], lookAxis[i], endPosition);
                }
            } else {
                int boxalpha;

                VectorCopy(vEndPoint, endPosition);

                if (vError.length() >= 0.04f) {
                    boxalpha = (vError.length() - 0.1f) / 0.06f;
                } else {
                    boxalpha = 1;
                }

                G_DebugLine(vEndPoint + Vector(8, 8, 8), vEndPoint + Vector(8, 8, -8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(8, -8, 8), vEndPoint + Vector(8, -8, -8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(-8, 8, 8), vEndPoint + Vector(-8, 8, -8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(-8, -8, 8), vEndPoint + Vector(-8, -8, -8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(8, 8, 8), vEndPoint + Vector(8, -8, 8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(8, 8, -8), vEndPoint + Vector(8, -8, -8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(-8, 8, 8), vEndPoint + Vector(-8, -8, 8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(-8, 8, -8), vEndPoint + Vector(-8, -8, -8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(8, 8, 8), vEndPoint + Vector(-8, 8, 8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(8, 8, -8), vEndPoint + Vector(-8, 8, -8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(8, -8, 8), vEndPoint + Vector(-8, -8, 8), 0, 0, boxalpha, boxalpha);
                G_DebugLine(vEndPoint + Vector(8, -8, -8), vEndPoint + Vector(-8, -8, -8), 0, 0, boxalpha, boxalpha);
            }
            G_DebugLine(eyePosition, endPosition, 0, 0, 1, 1);

            VectorSet(lineVec, 0, 0, -2);
            for (int i = 0; i < 3; i++) {
                VectorMA(eyePosition, lineVec[i], lookAxis[i], eyePosition);
                VectorMA(endPosition, lineVec[i], lookAxis[i], endPosition);
            }

            G_DebugLine(eyePosition, endPosition, 0, 0, 1, 1);

            VectorSet(lineVec, 0, 2, 0);
            for (int i = 0; i < 3; i++) {
                VectorMA(eyePosition, lineVec[i], lookAxis[i], eyePosition);
                VectorMA(endPosition, lineVec[i], lookAxis[i], endPosition);
            }

            G_DebugLine(eyePosition, endPosition, 0, 0, 1, 1);
        }

        VectorCopy(m_DesiredLookAngles, LocalLookAngles);

        Vector EyeDelta;
        Vector fwd;

        EyeDelta = LocalLookAngles;
        EyeDelta.AngleVectorsLeft(&fwd, NULL, NULL);
        VectorCopy(fwd, edict->s.eyeVector);
    } else {
        VectorClear(edict->s.eyeVector);
        VectorClear(LocalLookAngles);
    }

    if (m_bHeadLookOff) {
        // HZM coop (nij31 9t): no look - nothing to turn toward, both controllers held at zero
        VectorClear(LocalLookAngles);
        SetControllerAngles(HEAD_TAG, vec_zero);
        SetControllerAngles(TORSO_TAG, vec_zero);
        m_fTorsoCurrentTurnSpeed = 0;
    }

    torsoAngles = GetControllerAngles(TORSO_TAG);
    headAngles  = GetControllerAngles(HEAD_TAG);

    yawError      = LocalLookAngles[1] - (torsoAngles[1] + headAngles[1]);
    pitchError    = LocalLookAngles[0] - headAngles[0];
    torsoYawError = LocalLookAngles[1] - torsoAngles[1];

    if (torsoYawError > 180) {
        torsoYawError -= 360;
    } else if (torsoYawError < -180) {
        torsoYawError += 360;
    }

    // HZM coop: the wrap window follows the head's reach (stock 120 for the stock 60)
    float fWrap = m_fHeadLookYawLimit > 60 ? m_fHeadLookYawLimit + 60 : 120;
    if (torsoYawError >= 0) {
        if (yawError < -fWrap) {
            yawError += 360;
        }
    } else {
        if (yawError > fWrap) {
            yawError -= 360;
        }
    }

    if (!(m_iLookFlags & 1) && !m_bHeadLookNoTorso) {
        if (yawError > 25) {
            max_change = (yawError - 25) * 0.2f;
        } else if (yawError < -25) {
            max_change = (yawError + 25) * 0.2f;
        } else {
            max_change = 0;
        }

        tolerable_error = yawError + headAngles[1];
        if (-torsoAngles[1] < tolerable_error) {
            max_change = Q_clamp_float(max_change, -torsoAngles[1], tolerable_error);
        } else {
            max_change = Q_clamp_float(max_change, tolerable_error, -torsoAngles[1]);
        }

        max_accel_change = m_fTorsoCurrentTurnSpeed + level.frametime * 15;
        min_accel_change = m_fTorsoCurrentTurnSpeed - level.frametime * 15;

        max_change = Q_clamp_float(max_change, min_accel_change, max_accel_change);
        max_change = Q_clamp_float(
            max_change, level.frametime * -m_fTorsoCurrentTurnSpeed, level.frametime * m_fTorsoCurrentTurnSpeed
        );

        torsoAngles[1] += max_change;

        if (torsoAngles[1] > 30) {
            max_change -= torsoAngles[1] - 30;
            torsoAngles[1] = 30;
        } else if (torsoAngles[1] < -30) {
            max_change -= torsoAngles[1] + 30;
            torsoAngles[1] = -30;
        }

        m_fTorsoCurrentTurnSpeed = max_change;

        // clear pitch/roll
        torsoAngles[0] = 0;
        torsoAngles[2] = 0;

        SetControllerAngles(TORSO_TAG, torsoAngles);
        yawError -= max_change;
    }

    if (yawError > 15.f) {
        max_change = (yawError - 15.f) * level.frametime * 4.f;
    } else if (yawError < -15.f) {
        max_change = (yawError + 15.f) * level.frametime * 4.f;
    } else {
        max_change = 0;
    }

    if (-headAngles[1] < yawError) {
        max_change = Q_clamp_float(max_change, -headAngles[1], yawError);
    } else {
        max_change = Q_clamp_float(max_change, yawError, -headAngles[1]);
    }

    max_change =
        Q_clamp_float(max_change, level.frametime * -m_fHeadMaxTurnSpeed, level.frametime * m_fHeadMaxTurnSpeed);

    headAngles[1] += max_change;
    // clamp head yaw to 60 degrees (HZM coop: m_fHeadLookYawLimit, stock 60)
    headAngles[1] = Q_clamp_float(headAngles[1], -m_fHeadLookYawLimit, m_fHeadLookYawLimit);

    error = 15.f;

    if (fabs(LocalLookAngles[0]) < 15) {
        error = fabs(LocalLookAngles[0]);
    }

    if (pitchError > error) {
        max_change = (pitchError - error) * 0.2f;
    } else if (pitchError < -error) {
        max_change = (pitchError + error) * 0.2f;
    } else {
        max_change = 0;
    }

    max_change =
        Q_clamp_float(max_change, level.frametime * -m_fHeadMaxTurnSpeed, level.frametime * m_fHeadMaxTurnSpeed);
    headAngles[0] += max_change;
    // clamp head pitch to 35 degrees
    headAngles[0] = Q_clamp_float(headAngles[0], -35, 35);
    headAngles[2] = 0;

    if (m_iLookFlags & 1) {
        // half view
        headAngles[0] /= 2.f;
        headAngles[1] /= 2.f;
    }

    SetControllerAngles(HEAD_TAG, headAngles);

    Vector tmp_angles;
    Vector new_angles;

    // arms
    tmp_angles = GetControllerAngles(ARMS_TAG);

    max_change = m_vLUpperArmDesiredAngles[1] - tmp_angles[1];
    if (max_change > 180) {
        max_change -= 360;
    } else if (max_change < -180) {
        max_change += 360;
    }

    max_change =
        Q_clamp_float(max_change, level.frametime * -m_fLUpperArmTurnSpeed, level.frametime * m_fLUpperArmTurnSpeed);
    // set the new arms angles
    new_angles[0] = m_vLUpperArmDesiredAngles[0];
    new_angles[1] = tmp_angles[1] + max_change;
    new_angles[2] = 0;
    SetControllerAngles(ARMS_TAG, new_angles);
}

/*
===============
Actor::setOriginEvent
===============
*/
void Actor::setOriginEvent(Vector org)
{
    float dist;
    bool  bRejoin = false;

    dist = (org - origin).lengthSquared();

    if (dist > Square(DEFAULT_NEARBY_SQUAD_DIST)) {
        bRejoin = true;
        DisbandSquadMate(this);
    }

    m_iOriginTime = level.inttime;

    VectorCopy2D(org, m_vOriginHistory[0]);
    VectorCopy2D(org, m_vOriginHistory[1]);
    VectorCopy2D(org, m_vOriginHistory[2]);
    VectorCopy2D(org, m_vOriginHistory[3]);

    VectorClear(velocity);

    if (level.Spawned()) {
        SafeSetOrigin(org);
    } else {
        setOrigin(org);
    }

    m_vHome = origin;

    if (bRejoin) {
        JoinNearbySquads(DEFAULT_NEARBY_SQUAD_DIST);
    }

    if (dist > Square(MIN_BADPLACE_UPDATE_DIST)) {
        UpdateBadPlaces();
    }
}

/*
===============
Actor::SafeSetOrigin

Safe set origin.
===============
*/
void Actor::SafeSetOrigin(vec3_t newOrigin)
{
    // don't update the origin if it's the same
    if (newOrigin == origin) {
        return;
    }

    setOrigin(newOrigin);

    if (!m_bNoPlayerCollision) {
        // Added in 2.30
        //  Solidity check.
        //  If the Actor is already nonsolid the player won't get stuck
        // HZM coop [bug-14044]: any player, not only client 0
        if (getSolidType() != SOLID_NOT && CoopTouchesPlayer()) {
            Com_Printf("(entnum %d, radnum %d) is going not solid to not get stuck in the player\n", entnum, radnum);
            m_bNoPlayerCollision = true;
            setSolidType(SOLID_NOT);
        }
    }
}

/*
===============
Actor::DoMove

Move the actor based on m_eAnimMode.
===============
*/
void Actor::DoMove(void)
{
    mmove_t mm;
    trace_t trace;

    if (m_eAnimMode != ANIM_MODE_ATTACHED
        && (!m_bDoPhysics || m_iOriginTime == level.inttime || m_pGlueMaster || bindmaster)) {
        return;
    }

    if (m_bCoopAir) { // HZM coop [eng102] the blast throw carries him, not his animation
        CoopAirMove();
        return;
    }

    switch (m_eAnimMode) {
    case ANIM_MODE_NORMAL:
        // HZM coop [fl-root-eng] a converted disc soldier turns by his clip's own root yaw (the disc's 0x37db0); a turn
        // already under way keeps its goal relative to him
        if (m_bCoopDiscRoot && angular_delta != 0.0f) {
            setAngles(angles + Vector(0, angular_delta, 0));
            if (!m_YawAchieved) {
                m_DesiredYaw = AngleMod(m_DesiredYaw + angular_delta);
            }
        }
        SetMoveInfo(&mm);

        // HZM coop [eatactic] coop_coverslide: the original's cover side-step under the hide pose
        if (m_fCoopSlideLeft > 0.0f) {
            float step = m_fCoopSlideSpeed * level.frametime;
            if (step > m_fCoopSlideLeft) {
                step = m_fCoopSlideLeft;
            }
            m_fCoopSlideLeft -= step;
            frame_delta[0] += m_vCoopSlideDir[0] * step;
            frame_delta[1] += m_vCoopSlideDir[1] * step;
        }
        VectorCopy2D(frame_delta, mm.desired_dir);
        mm.desired_speed = VectorNormalize2D(mm.desired_dir) / level.frametime;

        if (mm.desired_speed > m_maxspeed) {
            mm.desired_speed = m_maxspeed;
        }

        MmoveSingle(&mm);
        GetMoveInfo(&mm);
        break;
    case ANIM_MODE_PATH:
        MovePath(frame_delta.length() / level.frametime);
        break;
    case ANIM_MODE_PATH_GOAL:
        MovePathGoal(frame_delta.length() / level.frametime);
        break;
    case ANIM_MODE_DEST:
        MoveDest(frame_delta.length() / level.frametime);
        break;
    case ANIM_MODE_SCRIPTED:
        setAngles(angles + Vector(0, angular_delta, 0));
        trace = G_Trace(
            origin, mins, maxs, origin + frame_delta, this, edict->clipmask & ~MASK_SCRIPT_SLAVE, true, "Actor"
        );
        SafeSetOrigin(trace.endpos);
        velocity = frame_delta / level.frametime;
        break;
    case ANIM_MODE_NOCLIP:
        setAngles(angles + Vector(0, angular_delta, 0));
        SafeSetOrigin(origin + frame_delta);
        velocity = frame_delta / level.frametime;
        break;
    case ANIM_MODE_FALLING_PATH:
        SafeSetOrigin(m_pFallPath->pos[m_pFallPath->currentPos]);
        m_pFallPath->currentPos++;
        velocity = vec_zero;
        break;
    case ANIM_MODE_ATTACHED:
        {
            Vector frame_offset;
            Vector attach_angles;

            frame_offset = edict->s.attach_offset;
            frame_offset += frame_delta;
            frame_offset.copyTo(edict->s.attach_offset);
            setOrigin();

            attach_angles = angles;
            attach_angles[1] += angular_delta;
            setAngles(attach_angles);

            velocity = frame_delta / level.frametime;
            break;
        }
    default:
        break;
    }

    if (m_eAnimMode != ANIM_MODE_NORMAL) {
        m_fCoopSlideLeft = 0.0f; // HZM coop [eatactic] a slide only rides the cover idle
    }
    m_maxspeed = 1000000.0f;
}

/*
===============
Actor::UpdateAngles

Update current angles.
===============
*/
void Actor::UpdateAngles(void)
{
    float max_change, error, dist;

    if (m_YawAchieved) {
        return;
    }

    error = m_DesiredYaw - angles[1];
    if (error > 180) {
        error -= 360;
    } else if (error < -180) {
        error += 360;
    }

    dist = m_fAngleYawSpeed * level.frametime;
    if (error < -dist) {
        max_change = -dist;
    } else if (error > dist) {
        max_change = dist;
    } else {
        max_change = error;
        StopTurning();
    }

    setAngles(Vector(0, angles[1] + max_change, 0));
}

/*
===============
Actor::CoopPerchHold

HZM coop [bug-13692] a man with a fixed leash of 16u or less (a sniper on a roof sliver) is meant to stay on his spot. The
leash only turned down goals outside it: sniper nodes, cover and "near the enemy" paths still sent him off the roof, and
from a perch whose drawn floor lies under the collision floor the path failsafe carried him through the roof (1_1 bridge
snipers: 60-111u off, the watcher put them back, over and over). He gets no path. g_hzmPerchHold 0 = as before
===============
*/
bool Actor::CoopPerchHold(void)
{
    static cvar_t *pHold = NULL;

    if (!pHold) {
        pHold = gi.Cvar_Get("g_hzmPerchHold", "1", 0);
    }
    return pHold->integer && m_bFixedLeash && m_fLeash <= 16.0f;
}

/*
===============
Actor::SetLeashHome

Set leash home.
===============
*/
void Actor::SetLeashHome(Vector vHome)
{
    if (!m_bFixedLeash) {
        m_vHome = vHome;
    }
}

/*
===============
Actor::GunPosition

Returns current gun position.
===============
*/
Vector Actor::GunPosition(void)
{
    if (m_iGunPositionCheckTime < level.inttime) {
        m_iGunPositionCheckTime = level.inttime;
        Weapon *weap            = GetActiveWeapon(WEAPON_MAIN);
        if (weap) {
            weap->GetMuzzlePosition(m_vGunPosition);
        } else {
            m_vGunPosition = vec_zero;
        }
    }
    return m_vGunPosition;
}

/*
===============
Actor::CanSee

Returns true if actor cansee entity through fov and vision_distance.
===============
*/
bool Actor::CanSee(Entity *e1, float fov, float vision_distance, bool bNoEnts)
{
    bool bCanSee = Sentient::CanSee(e1, fov, vision_distance, false);
    if (e1 == m_Enemy) {
        m_iEnemyVisibleCheckTime = level.inttime;
        // Added in 2.0.
        //  Check for obfuscation like smoke sprite
        m_fVisibilityAlpha = 0;
        if (bCanSee) {
            m_fVisibilityAlpha = 1.0f - G_VisualObfuscation(VirtualEyePosition(), m_Enemy->EyePosition());
            if (m_fVisibilityAlpha < m_fVisibilityThreshold) {
                // enemy is obfuscated behind something
                bCanSee = false;
            }
        }

        if (bCanSee) {
            SetEnemyPos(m_Enemy->origin);
            m_bEnemyIsDisguised     = m_Enemy->m_bIsDisguised;
            m_iLastEnemyVisibleTime = level.inttime;
        }

        if (bCanSee != m_bEnemyVisible) {
            m_bEnemyVisible           = !m_bEnemyVisible;
            m_iEnemyVisibleChangeTime = level.inttime;
        }

        if (fov != 0) {
            m_iEnemyFovCheckTime = level.inttime;
            if (bCanSee != m_bEnemyInFOV) {
                m_bEnemyInFOV         = !m_bEnemyInFOV;
                m_iEnemyFovChangeTime = level.inttime;
            }
        }
    }

    return bCanSee;
}

/*
===============
Actor::WithinVisionDistance

Returns true if entity is witthin vision distance.
===============
*/
bool Actor::WithinVisionDistance(Entity *ent) const
{
    float distance = world->farplane_distance;

    if (!distance || distance < m_fSight) {
        return WithinDistance(ent, m_fSight);
    }

    return WithinDistance(ent, distance);
}

/*
===============
Actor::InFOV

Returns true if positin is within fov.
===============
*/
bool Actor::InFOV(Vector pos, float check_fov, float check_fovdot)
{
    if (check_fov == 360) {
        return true;
    }

    Vector delta = pos - VirtualEyePosition();
    if (!delta.x && !delta.y) {
        return true;
    }

    float fDot = DotProduct2D(delta, orientation[0]);
    if (fDot < 0) {
        return false;
    }

    return Square(fDot) > (delta.lengthXYSquared() * Square(check_fovdot));
}

/*
===============
Actor::CanShoot

Returns true if actor can shoot entity.
===============
*/
bool Actor::CanShoot(Entity *ent)
{
    bool   bCanShoot = false;
    Vector vGunPos;

    if (FriendlyInLineOfFire(ent)) {
        // Added in 2.0
        //  Check if a friend is in sight
        bCanShoot = false;
    } else if (ent->IsSubclassOfSentient()) {
        Sentient *sen = static_cast<Sentient *>(ent);

        vGunPos   = GunPosition();
        bCanShoot = false;

        if (WithinFarplaneDistance(origin - ent->origin) && AreasConnected(ent)) {
            if (G_SightTrace(
                    vGunPos,
                    vec_zero,
                    vec_zero,
                    sen->centroid,
                    this,
                    sen,
                    MASK_CANSEE,
                    false,
                    "Actor::CanShoot centroid"
                )) {
                bCanShoot = true;
            } else if (G_SightTrace(
                           vGunPos,
                           vec_zero,
                           vec_zero,
                           sen->EyePosition(),
                           this,
                           sen,
                           MASK_CANSEE,
                           false,
                           "Actor::CanShoot eyes"
                       )) {
                bCanShoot = true;
            }
        }
    } else {
        bCanShoot = false;
        if (AreasConnected(ent)) {
            vGunPos   = GunPosition();
            bCanShoot = CanSeeFrom(vGunPos, ent);
        }
    }

    if (ent == m_Enemy) {
        m_iCanShootCheckTime = level.inttime;
        m_bCanShootEnemy     = bCanShoot;
    }

    return bCanShoot;
}

/*
===============
Actor::CanSeeFrom

Returns true if actor can see entity from pos.
===============
*/
bool Actor::CanSeeFrom(vec3_t pos, Entity *ent)
{
    if (!WithinFarplaneDistance(pos)) {
        // outside the farplane
        return false;
    }

    if (ent->flags & FL_NOTARGET) {
        // ent must be ignored by AI
        return false;
    }

    return G_SightTrace(pos, vec_zero, vec_zero, ent->centroid, this, ent, MASK_CANSEE, false, "Actor::CanSeeFrom");
}

/*
===============
Actor::EnemyInFOV

Returns true if enemy is within fov.
===============
*/
bool Actor::EnemyInFOV(int iMaxDirtyTime)
{
    if (level.inttime > iMaxDirtyTime + m_iEnemyFovCheckTime) {
        if (m_bEnemyInFOV != InFOV(m_Enemy->centroid)) {
            m_bEnemyInFOV         = !m_bEnemyInFOV;
            m_iEnemyFovChangeTime = level.inttime;
        }
        m_iEnemyFovCheckTime = level.inttime;
    }

    return m_bEnemyInFOV;
}

/*
===============
Actor::CanSeeEnemy

Returns true if actor can see enemy.
===============
*/
bool Actor::CanSeeEnemy(int iMaxDirtyTime)
{
    if (level.inttime > iMaxDirtyTime + m_iEnemyVisibleCheckTime) {
        CanSee(m_Enemy, 0, world->farplane_distance * 0.828f, false);
    }

    return m_bEnemyVisible;
}

/*
===============
Actor::CanShootEnemy

Returns true if actor can shoot enemy.
===============
*/
bool Actor::CanShootEnemy(int iMaxDirtyTime)
{
    if (level.inttime > iMaxDirtyTime + m_iCanShootCheckTime) {
        CanShoot(m_Enemy);
    }

    return m_bCanShootEnemy;
}

/*
===============
Actor::FriendlyInLineOfFire

Returns true when a squadmate is in line of fire.

The line of fire is the line between the actor and the target.
It only checks for actors along that line segment,
which means it won't check for actors located behind the target.
===============
*/
bool Actor::FriendlyInLineOfFire(Entity *other)
{
    if (g_target_game <= target_game_e::TG_MOH) {
        return false;
    }

    // HZM coop [v1.10.64, bug-10523] the OPM check below projects each squadmate onto the line with the distance clamped to
    // [0, dist] and then tests the projection's LENGTH (< 64), not the mate's distance FROM the line: any squadmate behind or
    // beside the shooter, at any range, "blocks" every shot - a roof sniper whose squad had merged with men below never fired
    // (m2l3 los162i, cansee 8/9 canshoot 0/9; squads merge on any same-team AI event, DefaultReceiveAIEvent). A friend now
    // blocks only when he is in FRONT of the muzzle, short of the target, and within coop_ffLineRadius of the line of fire.
    // coop_ffLine 0 = the OPM behaviour.
    {
        static cvar_t *pFF  = NULL;
        static cvar_t *pFFR = NULL;
        if (!pFF) {
            pFF  = gi.Cvar_Get("coop_ffLine", "1", 0);
            pFFR = gi.Cvar_Get("coop_ffLineRadius", "40", 0);
        }
        if (pFF && pFF->integer) {
            Vector vStart = GunPosition();
            if (!vStart[0] && !vStart[1] && !vStart[2]) {
                vStart = EyePosition(); // no hand weapon (turret gunner): the eyes, never the world origin
            }
            Vector vEnd;
            if (other->IsSubclassOfSentient()) {
                vEnd = static_cast<Sentient *>(other)->EyePosition();
            } else {
                vEnd = other->centroid;
            }
            Vector     vDir   = vEnd - vStart;
            const float fDist = vDir.normalize();
            const float fRad  = (pFFR && pFFR->value > 1.0f) ? pFFR->value : 40.0f;

            for (Sentient *pMate = m_pNextSquadMate; pMate != this; pMate = pMate->m_pNextSquadMate) {
                if (pMate == other || pMate->IsDead()) {
                    continue;
                }
                const Vector vRel   = pMate->centroid - vStart;
                const float  fAlong = vRel * vDir;
                if (fAlong <= 16.0f || fAlong >= fDist - 16.0f) {
                    continue; // behind the muzzle, or at / past the target
                }
                const Vector vPerp = vRel - vDir * fAlong;
                if (vPerp.lengthSquared() < Square(fRad)) {
                    return true;
                }
            }
            return false;
        }
    }

    //
    // Fixed in OPM
    //  Correctly check if a squadmate is in line of fire.
    //  This checks for the following situation:
    //
    //         0 <-- AI
    //        / 
    //       /
    //      0    <-- Squadmate
    //     /
    //    /
    //   P       <-- Player
    //

    Vector dir;

    if (other->IsSubclassOfSentient()) {
        dir = static_cast<Sentient *>(other)->EyePosition() - GunPosition();
    } else {
        dir = other->centroid - GunPosition();
    }

    const float dist = dir.normalize();

    //
    // Try to find a squadmate in sight
    //

    for (Sentient *pSquad = m_pNextSquadMate; pSquad != this; pSquad = pSquad->m_pNextSquadMate) {
        // Project the squadmate position onto the direction line
        //  (see @ProjectPointOnLine)
        const Vector delta = pSquad->origin - origin;
        const float  dot   = Q_clamp_float(delta * dir, 0, dist);
        const Vector proj  = dir * dot;
        if (proj.lengthSquared() < Square(64)) {
            // Within the safety radius (at least 64 units)
            return true;
        }

        // Calculate the closest point on the line
        const Vector closest = origin + proj;
        if (closest >= pSquad->absmin && closest <= pSquad->absmax) {
            // The point is within the bounding box
            return true;
        }
    }

    return false;
#if 0
    //
    // The following code incorrectly returns true at this:
    //
    //        AI     Friend AI
    //        ↓        ↓
    //        0--------0
    //       / 
    //      /
    //     /
    //    /
    //   P       <-- Player
    //

    Vector delta;
    float  inverseDot;

    delta      = other->origin - origin;
    inverseDot = 1.0 / (delta * delta);

    for (Sentient *pSquad = m_pNextSquadMate; pSquad != this; pSquad = pSquad->m_pNextSquadMate) {
        Vector squadDelta;
        float  squadDot;

        squadDelta = pSquad->origin - origin;
        squadDot   = squadDelta * delta;
        if (squadDot >= 0) {
            Vector org;

            org = squadDot * inverseDot * delta - squadDelta;
            if (org * org >= Square(64)) {
                return true;
            }
        }
    }

    return false;
#endif
}

/*
===============
Actor::VirtualEyePosition
===============
*/
Vector Actor::VirtualEyePosition()
{
    if (m_pTurret && CurrentThink() == THINK_MACHINEGUNNER) {
        // return the turret eye position
        return m_pTurret->EyePosition();
    } else {
        return EyePosition();
    }
}

/*
===============
Actor::CanTarget

Actor can target.
===============
*/
bool Actor::CanTarget(void)
{
    return true;
}

/*
===============
Actor::IsImmortal

Actor is immortal ?
===============
*/
bool Actor::IsImmortal(void)
{
    return false;
}

/*
===============
Actor::ShowInfo

Prints basic actor information.
===============
*/
void Actor::ShowInfo(void)
{
    Com_Printf("-------------------------------------------------------------------------------\n");
    Com_Printf("Info for Actor:\n");
    Com_Printf("Current think type: %s %s\n", ThinkStateName().c_str(), ThinkName().c_str());
    Com_Printf("leash: %f\n", m_fLeash);
    Com_Printf("mindist: %f\n", m_fMinDistance);
    Com_Printf("maxdist: %f\n", m_fMaxDistance);

    GlobalFuncs_t *func = &GlobalFuncs[CurrentThink()];
    if (func->ShowInfo) {
        (this->*func->ShowInfo)();
    }

    Com_Printf("-------------------------------------------------------------------------------\n");
}

/*
===============
Actor::ShowInfo

Display actor info.
===============
*/
void Actor::ShowInfo(float fDot, float fDist)
{
    float          fMaxDist, fMinDot;
    static cvar_t *g_entinfo_max;

    if (!bEntinfoInit) {
        g_entinfo_max = gi.Cvar_Get("g_entinfo_max", "2048", 0);
        bEntinfoInit  = true;
    }

    fMinDot  = 0.9f;
    fMaxDist = g_entinfo_max->value;

    if (IsKilledState(m_ThinkState)) {
        fMinDot  = 0.99f;
        fMaxDist = 512;
    }

    if (g_entinfo->integer != 4) {
        if (fDot <= fMinDot) {
            if (fDot <= 0 || fDist >= 256) {
                return;
            }
        }

        if (fMaxDist <= fDist || fDist <= 64) {
            return;
        }
    }
    if (!m_bEnableEnemy) {
        Vector a = origin;
        a.z += maxs.z + 74;

        G_DebugString(a, 1.0, 1.0, 1.0, 1.0, "DISABLED");
    }

    {
        Vector a = origin;
        a.z += maxs.z + 56;

        G_DebugString(a, 1.0, 1.0, 1.0, 1.0, "%i:%i:%s:%.1f", entnum, radnum, targetname.c_str(), health);
    }

    if (m_Enemy) {
        Vector a = origin;
        a.z += maxs.z + 38;

        G_DebugString(
            a,
            1.0,
            1.0,
            1.0,
            1.0,
            "%i:%s:%.1f:%i",
            m_Enemy->entnum,
            m_Enemy->targetname.c_str(),
            m_Enemy->health,
            m_PotentialEnemies.GetCurrentThreat()
        );
    }

    if (IsCuriousState(m_ThinkState)) {
        Vector a = origin;
        a.z += maxs.z + 20;

        G_DebugString(
            a,
            1.0,
            1.0,
            1.0,
            1.0,
            "%s:%%%.1f",
            Director.GetString(m_csThinkStateNames[THINKSTATE_CURIOUS]).c_str(),
            m_PotentialEnemies.GetCurrentVisibility() * 100
        );
    } else {
        Vector a = origin;
        a.z += maxs.z + 20;

        G_DebugString(a, 1.0, 1.0, 1.0, 1.0, "%s", ThinkStateName().c_str());
    }

    {
        Vector a = origin;
        a.z += maxs.z + 2;

        str sAnimThreadFile = m_pAnimThread ? m_pAnimThread->FileName() : "(null)";

        G_DebugString(
            a,
            1.0,
            1.0,
            1.0,
            1.0,
            "%s:%s:%i - %s",
            ThinkName().c_str(),
            m_pszDebugState,
            m_State,
            sAnimThreadFile.c_str()
        );
    }

    if (g_entinfo->integer == 1) {
        if (m_pGrenade) {
            G_DebugLine(m_pGrenade->origin, m_vGrenadePos, 1.0, 0.0, 0.0, 1.0);
        }

        Vector a = m_vHome;
        a.z += maxs.z + 18;

        G_DebugLine(centroid, a, 0.0, 1.0, 0.0, 1.0);

        G_DebugCircle(a, m_fLeash, 0.0, 1.0, 0.0, 1.0, true);

        G_DebugCircle(centroid, m_fMinDistance, 1.0, 0.0, 0.0, 1.0, true);

        G_DebugCircle(centroid, m_fMaxDistance, 0.0, 0.0, 1.0, 1.0, true);
    } else if (g_entinfo->integer == 2) {
        G_DebugCircle(centroid, m_fHearing, 1.0, 0.0, 0.0, 1.0, true);
        G_DebugCircle(centroid, m_fSight, 0.0, 0.0, 1.0, 1.0, true);
    }
}

/*
===============
Actor::ThinkName
===============
*/
str Actor::ThinkName(void) const
{
    return Director.GetString(m_csThinkNames[CurrentThink()]);
}

/*
===============
Actor::ThinkStateName
===============
*/
str Actor::ThinkStateName(void) const
{
    return Director.GetString(m_csThinkStateNames[m_ThinkState]);
}

/*
===============
Actor::MoveTo

Move actor to specific location/listener with specific animation.
===============
*/
void Actor::MoveTo(Event *ev)
{
    m_csPatrolCurrentAnim = ev->GetConstString(1);

    if (ev->IsVectorAt(2)) {
        Vector vec = ev->GetVector(2);
        SetPatrolCurrentNode(vec);
    } else {
        SetPatrolCurrentNode(ev->GetListener(2));
    }

    if (m_patrolCurrentNode) {
        m_vScriptGoal      = m_patrolCurrentNode->origin;
        m_bScriptGoalValid = true;
    }

    SetThinkIdle(THINK_RUNNER);
}

/*
===============
Actor::WalkTo

Walk to specific location.
===============
*/
void Actor::WalkTo(Event *ev)
{
    Event event = Event(EV_Listener_ExecuteScript, 2);
    event.AddConstString(STRING_GLOBAL_WALKTO_SCR);
    event.AddValue(ev->GetValue(1));
    ExecuteScript(&event);
}

/*
===============
Actor::RunTo

Run to specific location.
===============
*/
void Actor::RunTo(Event *ev)
{
    Event event = Event(EV_Listener_ExecuteScript, 2);
    event.AddConstString(STRING_GLOBAL_RUNTO_SCR);
    event.AddValue(ev->GetValue(1));
    ExecuteScript(&event);
}

/*
===============
Actor::CrouchTo

Crouch to specific location.
===============
*/
void Actor::CrouchTo(Event *ev)
{
    Event event = Event(EV_Listener_ExecuteScript, 2);
    event.AddConstString(STRING_GLOBAL_CROUCHTO_SCR);
    event.AddValue(ev->GetValue(1));
    ExecuteScript(&event);
}

/*
===============
Actor::CrawlTo

Crawl to specific location.
===============
*/
void Actor::CrawlTo(Event *ev)
{
    Event event = Event(EV_Listener_ExecuteScript, 2);
    event.AddConstString(STRING_GLOBAL_CRAWLTO_SCR);
    event.AddValue(ev->GetValue(1));
    ExecuteScript(&event);
}

/*
===============
Actor::ClearAimNode

Clear aim node.
===============
*/
void Actor::ClearAimNode(void)
{
    if (m_aimNode) {
        if (m_aimNode->IsSubclassOfTempWaypoint()) {
            delete m_aimNode;
        }
        m_aimNode = NULL;
    }
}

/*
===============
Actor::SetAimNode

Change aim node.
===============
*/
void Actor::SetAimNode(const Vector& vec)
{
    ClearAimNode();

    m_aimNode = new TempWaypoint();
    m_aimNode->setOrigin(vec);
}

/*
===============
Actor::SetAimNode

Change aim node.
===============
*/
void Actor::SetAimNode(Listener *l)
{
    ClearAimNode();
    if (l) {
        if (!l->inheritsFrom(&SimpleEntity::ClassInfo)) {
            ScriptError(
                "Bad aim node with classname '%s' specified for '%s' at (%f %f %f)\n",
                l->getClassname(),
                targetname.c_str(),
                origin.x,
                origin.y,
                origin.z
            );
        }
        m_aimNode = (SimpleEntity *)l;
    }
}

/*
===============
Actor::AimAt

Aim at specified target.
===============
*/
void Actor::AimAt(Event *ev)
{
    if (ev->IsVectorAt(1)) {
        SetAimNode(ev->GetVector(1));
    } else {
        SetAimNode(ev->GetListener(1));
    }

    SetThinkIdle(m_aimNode ? THINK_AIM : THINK_IDLE);
}

/*
===============
Actor::LookAtLookEntity

Change current look entity.
===============
*/
void Actor::LookAtLookEntity(void)
{
    Vector dir;

    if (m_pLookEntity->IsSubclassOfSentient()) {
        Sentient *sen = static_cast<Sentient *>(m_pLookEntity.Pointer());
        dir           = sen->EyePosition() - EyePosition();
    } else {
        dir = m_pLookEntity->centroid - EyePosition();
    }

    SetDesiredLookDir(dir);
}

/*
===============
Actor::IdleLook

Idle look behaviour.
===============
*/
void Actor::IdleLook(void)
{
    if (m_pLookEntity) {
        LookAtLookEntity();
    } else {
        ForwardLook();
    }
}

/*
===============
Actor::IdleLook

Idle look behaviour.
===============
*/
void Actor::IdleLook(vec3_t dir)
{
    if (m_pLookEntity) {
        LookAtLookEntity();
    } else {
        SetDesiredLookDir(dir);
    }
}

/*
===============
Actor::ClearLookEntity

Clear look entity.
===============
*/
void Actor::ClearLookEntity(void)
{
    if (m_pLookEntity) {
        if (m_pLookEntity->IsSubclassOfTempWaypoint()) {
            delete m_pLookEntity;
        }
        m_pLookEntity = NULL;
    }
}

/*
===============
Actor::LookAt

Change current look entity.
===============
*/
void Actor::LookAt(const Vector& vec)
{
    if (g_showlookat->integer == entnum || g_showlookat->integer == -1) {
        Com_Printf(
            "Script lookat: %i %i %s looking at point %.0f %.0f %.0f\n",
            entnum,
            radnum,
            targetname.c_str(),
            vec.x,
            vec.y,
            vec.z
        );
    }

    ClearLookEntity();

    m_pLookEntity = new TempWaypoint();
    m_pLookEntity->setOrigin(vec);
}

/*
===============
Actor::LookAt

Change current look entity.
===============
*/
void Actor::LookAt(Listener *l)
{
    ClearLookEntity();
    if (!l) {
        if (g_showlookat->integer == entnum || g_showlookat->integer == -1) {
            Com_Printf("Script lookat: %i %i %s cleared lookat\n", entnum, radnum, TargetName().c_str());
        }
        return;
    }

    if (!l->isSubclassOf(SimpleEntity)) {
        ScriptError(
            "Bad look entity with classname '%s' specified for '%s' at (%f %f %f)\n",
            l->getClassname(),
            targetname.c_str(),
            origin.x,
            origin.y,
            origin.z
        );
    }

    if (l != this) {
        l = (SimpleEntity *)l;
        if (g_showlookat->integer == entnum || g_showlookat->integer == -1) {
            Com_Printf(
                "Script lookat: %i %i %s looking at point %.0f %.0f %.0f\n",
                entnum,
                radnum,
                targetname.c_str(),
                ((SimpleEntity *)l)->origin.x,
                ((SimpleEntity *)l)->origin.y,
                ((SimpleEntity *)l)->origin.z
            );
        }
        m_pLookEntity = (SimpleEntity *)l;
    }
}

/*
===============
Actor::EventLookAt

Look at event.
===============
*/
void Actor::EventHeadLookLimit(Event *ev)
{
    float f = ev->GetFloat(1);
    // HZM coop (nij31 9t): -1 = no look controllers at all (the clips own the head and body)
    m_bHeadLookOff = f < 0;
    if (m_bHeadLookOff) {
        SetControllerAngles(HEAD_TAG, vec_zero);
        SetControllerAngles(TORSO_TAG, vec_zero);
        m_fTorsoCurrentTurnSpeed = 0;
        return;
    }
    if (f < 1) {
        f = 60;
    }
    if (f > 170) {
        f = 170;
    }
    m_fHeadLookYawLimit = f;
    m_bHeadLookNoTorso  = ev->NumArgs() > 1 && ev->GetInteger(2) != 0;
    if (m_bHeadLookNoTorso) {
        SetControllerAngles(TORSO_TAG, vec_zero);
        m_fTorsoCurrentTurnSpeed = 0;
    }
}

void Actor::EventLookAt(Event *ev)
{
    if (ev->IsVectorAt(1)) {
        LookAt(ev->GetVector(1));
    } else {
        LookAt(ev->GetListener(1));
    }

    m_iLookFlags = 0;
}

/*
===============
Actor::EventEyesLookAt

Eyes look at event.
===============
*/
void Actor::EventEyesLookAt(Event *ev)
{
    EventLookAt(ev);

    m_iLookFlags = LOOK_FLAG_EYE;
}

/*
===============
Actor::NoPoint

Don't point at anything.
===============
*/
void Actor::NoPoint(void)
{
    VectorClear(m_vLUpperArmDesiredAngles);
}

/*
===============
Actor::IdlePoint

Idle point behaviour.
===============
*/
void Actor::IdlePoint(void)
{
    if (!m_pPointEntity) {
        NoPoint();
        return;
    }

    Vector delta = m_pPointEntity->centroid - origin;
    delta.normalize();

    Vector pointAngles = delta.toAngles();
    pointAngles.y -= angles.y;

    pointAngles += Vector(0, 30, 0);
    pointAngles.y = AngleNormalize180(delta.y);
    pointAngles.y = Q_clamp_float(pointAngles.y, -80, 100);

    m_vLUpperArmDesiredAngles[0] = pointAngles[0];
    m_vLUpperArmDesiredAngles[1] = pointAngles[1];
    m_vLUpperArmDesiredAngles[2] = pointAngles[2];
}

/*
===============
Actor::ClearPointEntity

Clear point entity.
===============
*/
void Actor::ClearPointEntity(void)
{
    if (m_pPointEntity) {
        if (m_pPointEntity->IsSubclassOfTempWaypoint()) {
            delete m_pPointEntity;
        }
        m_pPointEntity = NULL;
    }
}

/*
===============
Actor::PointAt

Change point entity.
===============
*/
void Actor::PointAt(const Vector& vec)
{
    ClearPointEntity();

    m_pPointEntity = new TempWaypoint();
    m_pPointEntity->setOrigin(vec);
}

/*
===============
Actor::PointAt

Change point entity.
===============
*/
void Actor::PointAt(Listener *l)
{
    ClearPointEntity();

    if (l) {
        if (l->isSubclassOf(SimpleEntity)) {
            ScriptError(
                "Bad point entity with classname '%s' specified for '%s' at (%f %f %f)\n",
                l->getClassname(),
                targetname.c_str(),
                origin.x,
                origin.y,
                origin.z
            );
        }

        if (l != this) {
            m_pPointEntity = static_cast<SimpleEntity *>(l);
        }
    }
}

/*
===============
Actor::EventPointAt

Point at event.
===============
*/
void Actor::EventPointAt(Event *ev)
{
    if (ev->IsVectorAt(1)) {
        PointAt(ev->GetVector(1));
    } else {
        PointAt(ev->GetListener(1));
    }
}

/*
===============
Actor::IdleTurn

Idle turn behaviour.
===============
*/
void Actor::IdleTurn(void)
{
    if (!m_pTurnEntity) {
        return;
    }

    for (int i = 0; i < 2; i++) {
        if (m_pTurnEntity == this) {
            StopTurning();
            m_pTurnEntity = NULL;
            return;
        }

        SetDesiredYawDest(m_pTurnEntity->centroid);

        float error = m_DesiredYaw - angles[1];
        if (error > 180) {
            error -= 360;
        } else if (error < -180) {
            error += 360;
        }

        if (error >= m_fTurnDoneError + 0.001f || error <= -m_fTurnDoneError - 0.001f) {
            return;
        }

        SafePtr<SimpleEntity> prevTurnEntity = m_pTurnEntity;

        Director.Unpause();
        Unregister(STRING_TURNDONE);
        Director.Pause();

        if (m_pTurnEntity == prevTurnEntity) {
            break;
        }
    }
}

/*
===============
Actor::ClearTurnEntity

Clear turn entity.
===============
*/
void Actor::ClearTurnEntity(void)
{
    if (m_pTurnEntity) {
        if (m_pTurnEntity->IsSubclassOfTempWaypoint()) {
            delete m_pTurnEntity;
        }
        m_pTurnEntity = NULL;
    }
}

/*
===============
Actor::TurnTo

Change turn entity.
===============
*/
void Actor::TurnTo(const Vector& vec)
{
    ClearTurnEntity();

    m_pTurnEntity = new TempWaypoint();
    m_pTurnEntity->setOrigin(vec);
}

/*
===============
Actor::TurnTo

Change turn entity.
===============
*/
void Actor::TurnTo(Listener *l)
{
    ClearTurnEntity();

    if (!l) {
        m_pTurnEntity = this;
        return;
    }

    if (!l->isSubclassOf(SimpleEntity)) {
        ScriptError(
            "Bad turn entity with classname '%s' specified for '%s' at (%f %f %f)\n",
            l->getClassname(),
            targetname.c_str(),
            origin.x,
            origin.y,
            origin.z
        );
    }

    m_pTurnEntity = (SimpleEntity *)l;
}

/*
===============
Actor::EventTurnTo

Turn to event.
===============
*/
void Actor::EventTurnTo(Event *ev)
{
    if (ev->IsVectorAt(1)) {
        TurnTo(ev->GetVector(1));
    } else {
        TurnTo(ev->GetListener(1));
    }
}

/*
===============
Actor::EventSetTurnDoneError

Set the error amount that turndone will occur for the turnto command.
===============
*/
void Actor::EventSetTurnDoneError(Event *ev)
{
    m_fTurnDoneError = ev->GetFloat(1);
    if (m_fTurnDoneError < 0) {
        m_fTurnDoneError = 0;
        ScriptError("turndoneerror was set to a negative value - capped to 0");
    }
}

/*
===============
Actor::EventGetTurnDoneError

Get the error amount that turndone will occur for the turnto command.
===============
*/
void Actor::EventGetTurnDoneError(Event *ev)
{
    ev->AddFloat(m_fTurnDoneError);
}

/*
===============
Actor::EventGiveWeaponInternal

Give weapon to actor.

Called from STRING_GLOBAL_WEAPON_SCR.
===============
*/
void Actor::EventGiveWeaponInternal(Event *ev)
{
    const str weapName = ev->GetString(1);

    // HZM coop [user 2026-09-04, bug-2450] RESTORE VANILLA'S DISARM.
    //
    // `gun "none"` is how retail disarms radiomen, medics, patients, prisoners and pilots, and the
    // ONLY mechanism behind it is this function stripping the weapon on an EMPTY give:
    // global/weapon.scr `case "none": case "": local.name = ""` -> `self weapon_internal ""`.
    // bug-1959b (78d56f96, 2026-08-19) turned an empty give into an early return. That fixed the
    // real bug it was aimed at - an UNHANDLED weapon name also resolves to "", which used to
    // disarm the actor permanently and then respin every think tick - but it killed the disarm
    // too. Since then every such actor has kept whatever his TIKI's init block gave him:
    // models/human/dday_29th_private_radio.tik declares `weapon "M1 Garand"`, and the model key is
    // posted at EV_PRIORITY_SPAWNACTOR while `gun` is posted at EV_SPAWNACTOR (g_spawn.cpp:533/539),
    // so the TIKI always lands first and nothing takes it back. Measured on m3l1a 2026-09-04:
    // center_radioman (ent 1561) reported wg=rifle while carrying the radio set, and every
    // dday_ranger_medic - whose TIKI declares no weapon - reported wg=unarmed. The TIKI init line
    // is the only variable.
    //
    // Strip ONLY on an EXPLICIT disarm: the literal name "none", or an empty give from an actor
    // whose current loadout is "none". An unhandled-name "" (whose loadout is a real weapon
    // string) still no-ops, exactly as bug-1959b intended.
    //
    // NOTE the literal-"none" test below is reached ONLY by global/weapon.scr's `holster` / `weaponless`
    // aliases (bug-3051: retail's `gun holster` driver disarm); `gun "none"` itself maps to "" before
    // calling. The m_csLoadOut test is the live path for "none" - do not delete either as redundant. It
    // depends on global/weapon.scr reaching `self weapon_internal` with no wait after `gun` is
    // dispatched (verified wait-free 2026-09-04); if a wait is ever added there, this stops
    // firing. m_csLoadOut also persists for the rest of the map, so a LATER empty give on the same
    // actor strips too - harmless, he is already unarmed.
    //
    // Live kill switch: `set coop_gunNoneStrips 0` restores the 2026-08-19 behaviour with no
    // rebuild. Flags 0, not CVAR_ARCHIVE, so a test toggle cannot persist into a player's config.
    {
        static cvar_t *pGunNone = NULL;

        if (!pGunNone) {
            pGunNone = gi.Cvar_Get("coop_gunNoneStrips", "1", 0);
        }

        if (pGunNone->integer) {
            qboolean bExplicitNone = qfalse;

            if (!Q_stricmp(weapName.c_str(), "none")) {
                bExplicitNone = qtrue;
            } else if (!weapName.length() && m_csLoadOut != STRING_EMPTY
                       && !Q_stricmp(Director.GetString(m_csLoadOut).c_str(), "none")) {
                bExplicitNone = qtrue;
            }

            if (bExplicitNone) {
                static cvar_t *pWeapDbg4 = NULL;

                if (!pWeapDbg4) {
                    pWeapDbg4 = gi.Cvar_Get("coop_weapDebug", "0", 0);
                }
                if (pWeapDbg4->integer) {
                    Weapon *pHad = GetActiveWeapon(WEAPON_MAIN);

                    gi.Printf(
                        "^~^~^ WEAPDBG GUN-NONE actor=%d '%s' stripped='%s' t=%.1f\n",
                        entnum,
                        TargetName().c_str(),
                        pHad ? pHad->GetItemName() : "<none held>",
                        level.time
                    );
                }

                Holster();
                RemoveWeapons();
                return;
            }
        }
    }

    // HZM coop bug-1959b (caught live 20:18, actor 703 scene1_ai_wave1_1): an EMPTY give
    // used to Holster + RemoveWeapons FIRST and only then fail - so ONE "" give (weapon.scr's
    // default for any unhandled name) permanently disarmed the actor, and the AI's re-draw
    // then retried the empty loadout every think tick (30ms WEAPDBG spam). Empty give = no-op:
    // the actor keeps whatever he is holding.
    if (!weapName.length()) {
        return;
    }

    Holster();
    RemoveWeapons();

    if (giveItem(weapName)) {
        Unholster();
    } else {
        // HZM coop - WEAPDBG: a FAILED give leaves the actor holstered + weaponless (Holster/RemoveWeapons
        // above already ran) while its anims keep posing "armed" - a prime suspect for the persistent
        // "friendly's gun absent from his hands" bug. Log it loudly. coop_weapDebug 0 = off.
        static cvar_t *pWeapDbg3 = gi.Cvar_Get("coop_weapDebug", "0", 0);
        if (pWeapDbg3->integer) {
            gi.Printf(
                "^~^~^ WEAPDBG GIVE-FAILED actor=%d '%s' weapName='%s' -> actor left UNARMED+holstered t=%.1f\n",
                entnum, TargetName().c_str(), weapName.c_str(), level.time
            );
        }
    }
}

/*
===============
Actor::EventGiveWeapon

Give weapon to actor.
===============
*/
// HZM coop [user 2026-08-24, bug-2091] see EV_Actor_CoopCountAsDead for the full reasoning.
void Actor::EventCoopCountAsDead(Event *ev)
{
    // Deliberately ONLY the notification. No health/deadflag/think-state change, so he stays alive
    // and fighting; the map's per-actor death watcher wakes, increments its counter and ends.
    Unregister(STRING_DEATH);
}

void Actor::EventGiveWeapon(Event *ev)
{
    Event event(EV_Listener_ExecuteScript);

    str weapName = ev->GetString(1);
    weapName.tolower();

    // HZM coop bug-1959b: never clobber the loadout with an empty name - the think-side
    // re-draw would then re-give "" forever (see EventGiveWeaponInternal).
    if (!weapName.length()) {
        return;
    }

    // HZM coop [bug-3052] a gun/weapon/use give issued BY A SCRIPT is a deliberate re-arm (the m1l1
    // passenger's `.weapon = "colt 45"`, every dismount's `gun "walter p38"`, mg42_hack's re-draw), so it
    // ends a script holster. A TIKI init `weapon` line or a spawn keyvalue is not from script and does not.
    if (ev->IsFromScript()) {
        CoopReleaseScriptHolster("give");
    }

    m_csLoadOut = Director.AddString(weapName);

    if (m_csLoadOut == STRING_MG42) {
        m_csWeapon = STRING_MP40;
    } else {
        m_csWeapon = m_csLoadOut;
    }

    setModel();

    event.AddConstString(STRING_GLOBAL_WEAPON_SCR);
    event.AddString(weapName);

    ExecuteScript(&event);
}

/*
===============
Actor::EventGetWeapon

Returns weapon path to script.
===============
*/
void Actor::EventGetWeapon(Event *ev)
{
    // HZM coop (bug-1943): return the HELD weapon's display name (the tik "name" field,
    // e.g. "Mauser KAR 98K") the way the PLAYER weapon getter does, instead of raw
    // m_csWeapon - which is whatever loadout string a script or tik happened to write
    // ("mp40", a full path, any case) and STRING_EMPTY for tik-armed actors. The coop
    // variant roll keys a host table off this read; the raw string made every lookup
    // miss (variant=0 g43=0 on the behavior odometer across a whole session).
    Weapon *pActive = GetActiveWeapon(WEAPON_MAIN);

    if (pActive) {
        // bug-1948: return the BASE name - variants are named "<Base> (<Variant>)" by
        // convention, and every retail anim script (anim/reload.scr, aim, attack, corner)
        // switches on lowercase display names. A variant-armed actor fell through every
        // switch to its default ("Reload default case for weapon Thompson (Team Tactics)"
        // spam, no reload anim). Stripping " (" keeps ALL consumers keyed on the base gun.
        char szBase[256];
        Q_strncpyz(szBase, pActive->GetItemName(), sizeof(szBase));
        Q_strlwr(szBase); // bug-1960: Morpheus SWITCH is case-sensitive; every retail anim
        // switch was written lowercase for the tolower'd m_csWeapon - mixed-case names
        // defaulted 359 reloads/session. Lowercase = the getter honors that contract.
        char *pParen = strstr(szBase, " (");
        if (pParen) {
            *pParen = 0;
        }
        ev->AddString(szBase);
        return;
    }
    // bug-1957 (19:4x live session): NO m_csWeapon fallback - it returned the raw loadout
    // string ("stg44") for an actor holding NOTHING, so the give-failure read-backs saw
    // "armed" on empty-handed men and the auto re-arm never fired (variant=1, no FAIL log,
    // unarmed officer). Unarmed now reads as the empty string, which is what every guard
    // in aihandler/surrender tests for.
    ev->AddString("");
}

/*
===============
Actor::DefaultPain

Default pain handler.
===============
*/
void Actor::DefaultPain(Event *ev)
{
    SetThink(THINKSTATE_PAIN, THINK_PAIN);
    HandlePain(ev);
}

/*
===============
Actor::HandlePain

Hangled pain event.
===============
*/
void Actor::HandlePain(Event *ev)
{
    int     i;
    Event   event(EV_Listener_ExecuteScript);
    int     num;
    Entity *attacker;

    if (!m_bEnablePain) {
        return;
    }

    attacker = ev->GetEntity(1);
    if (attacker && attacker->IsSubclassOfSentient() && IsTeamMate(static_cast<Sentient *>(attacker))) {
        // HZM coop (blastreact1025): a blast thrown by a teammate (player grenade on an ally, axis grenade on
        // axis bystanders) still has to knock the victim about - RadiusDamage stamps coop_blastTier on the
        // actor just before Damage(). Anything else from a teammate stays ignored, exactly as before.
        ScriptVariable *pBT = Vars()->GetVariable("coop_blastTier");
        if (!pBT || (pBT->GetType() != VARIABLE_INTEGER && pBT->GetType() != VARIABLE_FLOAT)
            || pBT->intValue() <= 0) {
            return;
        }
    }

    if (!m_bNoLongPain) {
        event.AddConstString(STRING_GLOBAL_PAIN_SCR);

        num = ev->NumArgs();
        for (i = 1; i <= num; i++) {
            event.AddValue(ev->GetValue(i));
        }

        ExecuteScript(&event);
        SetThinkState(THINKSTATE_PAIN, THINKLEVEL_PAIN);
    }

    RaiseAlertness(0.5f);

    m_PainTime = level.inttime;

    if (attacker && attacker->IsSubclassOfSentient() && !IsTeamMate(static_cast<Sentient *>(attacker))) {
        m_pLastAttacker = attacker;

        m_iCuriousLevel = 9;

        //FIXME: macro
        SetCuriousAnimHint(7);

        // Added in 2.30 the m_bIsCurous check
        if (m_bEnableEnemy && m_ThinkStates[THINKLEVEL_IDLE] == THINKSTATE_IDLE && m_bIsCurious) {
            SetEnemyPos(attacker->origin);
            m_pszDebugState = "from_pain";
            SetThinkState(THINKSTATE_CURIOUS, THINKLEVEL_IDLE);
        }
    }

    Unregister(STRING_PAIN);
}

/*
===============
Actor::EventPain

Pain event.
===============
*/
void Actor::EventPain(Event *ev)
{
    if (g_showinfo->integer) {
        ShowInfo();
    }

    GlobalFuncs_t *func = &GlobalFuncs[CurrentThink()];

    if (func->Pain) {
        (this->*func->Pain)(ev);
    }
}

/*
===============
Actor::DefaultKilled

Default killed handler.
===============
*/
void Actor::DefaultKilled(Event *ev, bool bPlayDeathAnim)
{
    ClearStates();
    SetThink(THINKSTATE_KILLED, THINK_KILLED);
    HandleKilled(ev, bPlayDeathAnim);
}

/*
===============
Actor::HandleKilled

Hangled killed event.
===============
*/
void Actor::HandleKilled(Event *ev, bool bPlayDeathAnim)
{
    deadflag = DEAD_DEAD;
    health   = 0.0;

    // HZM coop - gore tier 4 (bug-780): mark dead ACTORS with EF_DEAD like players and
    // the body queue. cgame keys the killing-blow corpse blood splashes (EF_DEAD rising
    // edge) and the respawn wound-reset (falling edge, actor slot reuse) off this flag.
    // Server-side nothing reads it; the cgame forceModel branch it feeds is inert in
    // coop (cg_forceModelAllowed requires server-forced player models).
    edict->s.eFlags |= EF_DEAD;

    // HZM coop - DEATH IMPULSE: explosive kills shove the dying body along the blast
    // direction so deaths read physical (bodies fall *with* the blow, can get thrown off
    // ledges). killed-event args: 2=damage 5=direction 9=meansofdeath. The actor's own
    // fall/toss handling settles the body. g_corpseImpulse 0 disables, value scales.
    if (g_corpseImpulse->value > 0 && bPlayDeathAnim && ev->NumArgs() >= 9) {
        int iMod = ev->GetInteger(9);

        if (iMod == MOD_EXPLOSION || iMod == MOD_EXPLODEWALL || iMod == MOD_GRENADE
            || iMod == MOD_ROCKET || iMod == MOD_THROWNOBJECT) {
            Vector vDir = ev->GetVector(5);
            float  fDmg = ev->GetFloat(2);
            float  fPush;

            if (fDmg < 0) {
                fDmg = 0;
            }
            fPush = 120.0f + fDmg * 1.5f;
            if (fPush > 420.0f) {
                fPush = 420.0f;
            }

            // HZM coop (blastreact1025): when RadiusDamage stamped how close this blast was, scale the throw by
            // that (point blank = hard and high, edge of the radius = a shove), keep the vector clean of the
            // un-normalised org-origin dir, and don't ram a body into a wall it is standing against.
            float           fLift = 0.55f;
            ScriptVariable *pBF   = Vars()->GetVariable("coop_blastFrac");
            ScriptVariable *pBD   = Vars()->GetVariable("coop_blastDir");
            cvar_t         *pBKS  = gi.Cvar_Get("g_blastKillScale", "1", CVAR_ARCHIVE);
            if (pBF && (pBF->GetType() == VARIABLE_FLOAT || pBF->GetType() == VARIABLE_INTEGER)
                && pBF->floatValue() > 0.0f) {
                float fFr = pBF->floatValue();
                if (fFr > 1.0f) {
                    fFr = 1.0f;
                }
                fPush = 140.0f + 320.0f * fFr;
                if (fPush > 460.0f) {
                    fPush = 460.0f;
                }
                fLift = 0.55f + 0.35f * fFr;
                if (pBD && pBD->GetType() == VARIABLE_VECTOR) {
                    vDir = pBD->vectorValue();
                }
            }
            fPush *= g_corpseImpulse->value * ((pBKS && pBKS->value > 0.0f) ? pBKS->value : 1.0f);

            vDir.z = 0;
            vDir.normalize();
            if (pBF && pBF->GetType() == VARIABLE_FLOAT) {
                // 56 u of free run along the throw, else most of the horizontal is wasted on the wall
                trace_t trWall = G_Trace(origin + Vector(0, 0, 24), Vector(-8, -8, 0), Vector(8, 8, 8),
                                         origin + Vector(0, 0, 24) + vDir * 56.0f, this, MASK_SOLID, false,
                                         "BlastKillWall");
                if (trWall.fraction < 1.0f) {
                    fPush *= 0.35f + 0.65f * trWall.fraction;
                }
            }
            velocity += vDir * fPush;
            velocity.z += fPush * fLift;
        }
    }

    if (bPlayDeathAnim) {
        Event event(EV_Listener_ExecuteScript, ev->NumArgs() + 1);
        event.AddConstString(STRING_GLOBAL_KILLED_SCR);
        for (int i = 1; i <= ev->NumArgs(); i++) {
            event.AddValue(ev->GetValue(i));
        }
        ExecuteScript(&event);
    } else {
        SetThink(THINKSTATE_KILLED, THINK_DEAD);
    }

    ClearThinkStates();

    SetThinkState(THINKSTATE_KILLED, THINKLEVEL_KILLED);

    Unregister(STRING_DEATH);
    Unregister(STRING_PAIN);
}

/*
===============
Actor::DispatchEventKilled

Dispatch killed event.
===============
*/
int g_coopAiDeaths = 0; // HZM [v1.10.64] coop_aiStat

void Actor::DispatchEventKilled(Event *ev, bool bPlayDeathAnim)
{
    g_coopAiDeaths++;
    GlobalFuncs_t *func = &GlobalFuncs[CurrentThink()];

    assert(func->Killed);
    (this->*func->Killed)(ev, bPlayDeathAnim);

    SetEnemy(NULL, false);

    DisbandSquadMate(this);
    if (bPlayDeathAnim) {
        DropInventoryItems();
    }
}

/*
===============
Actor::EventKilled

Killed event.
===============
*/
void Actor::EventKilled(Event *ev)
{
    Entity   *attacker;
    Sentient *pBuddy;
    Sentient *sent;
    Player   *player;

    DispatchEventKilled(ev, true);

    attacker = ev->GetEntity(1);
    {
        // HZM coop [squadatk 2026-12-01] AIKILL: who killed whom (coop_aiShotLog 1, with AISHOT in weaputils.cpp)
        static cvar_t *pShotLog = gi.Cvar_Get("coop_aiShotLog", "0", 0);
        if (pShotLog->integer) {
            gi.Printf("^~^~^ AIKILL ent %d team %d by %d byteam %d t %.2f\n", entnum, m_Team, attacker ? attacker->entnum : -1,
                      (attacker && attacker->IsSubclassOfSentient()) ? static_cast<Sentient *>(attacker)->m_Team : -1, level.time);
        }
    }
    if (attacker && attacker->IsSubclassOfPlayer()) {
        player = static_cast<Player *>(attacker);
        if (player->m_Team != m_Team) {
            player->m_iNumEnemiesKilled++;
        }
    }

    if (attacker && attacker->IsSubclassOfSentient()) {
        sent = static_cast<Sentient *>(attacker);

        for (pBuddy = level.m_HeadSentient[m_Team]; pBuddy; pBuddy = pBuddy->m_NextSentient) {
            if (pBuddy != this && pBuddy->IsSubclassOfActor()) {
                Actor *actor = static_cast<Actor *>(pBuddy);
                actor->NotifySquadmateKilled(this, sent);
            }
        }
    }
}

/*
===============
Actor::EventBeDead

Become dead.
===============
*/
void Actor::EventBeDead(Event *ev)
{
    health = 0;
    DispatchEventKilled(ev, false);
}

/*
===============
Actor::DeathEmbalm

preps the dead actor for turning nonsolid gradually over time
===============
*/
void Actor::DeathEmbalm(Event *ev)
{
    if (maxs.z > 8) {
        maxs.z -= 4;

        if (maxs.z > 8) {
            PostEvent(EV_Actor_DeathEmbalm, 0.5f);
        } else {
            maxs.z = 8.0;
        }

        setSize(mins, maxs);
    }
}

/*
===============
Actor::DeathSinkStart

Makes the actor sink into the ground and then get removed(this starts it).
===============
*/
void Actor::DeathSinkStart(Event *ev)
{
    setMoveType(MOVETYPE_NONE);
    flags &= ~FL_THINK;
    Entity::DeathSinkStart(ev);
}

/*
===============
Actor::FireWeapon

Fire weapon from script.
===============
*/
void Actor::FireWeapon(Event *ev)
{
    if (ev->NumArgs() > 0 && ev->GetInteger(1) == WEAPON_OFFHAND) {
        // shoot using off hand
        Sentient::FireWeapon(WEAPON_OFFHAND, FIRE_PRIMARY);
    } else {
        Sentient::FireWeapon(WEAPON_MAIN, FIRE_PRIMARY);
    }
}

/*
===============
Actor::PlayAnimation

Play animation
===============
*/
void Actor::PlayAnimation(Event *ev)
{
    Event event(EV_Listener_ExecuteScript, 2);
    event.AddConstString(STRING_GLOBAL_ANIM_SCR);
    event.AddValue(ev->GetValue(1));
    ExecuteScript(&event);
}

/*
===============
Actor::PlayScriptedAnimation

Play scripted animation
===============
*/
void Actor::PlayScriptedAnimation(Event *ev)
{
    Event event(EV_Listener_ExecuteScript, 2);
    event.AddConstString(STRING_GLOBAL_ANIM_SCRIPTED_SCR);
    event.AddValue(ev->GetValue(1));
    ExecuteScript(&event);
}

/*
===============
Actor::PlayNoclipAnimation

Play noclip animation
===============
*/
void Actor::PlayNoclipAnimation(Event *ev)
{
    Event event(EV_Listener_ExecuteScript, 2);
    event.AddConstString(STRING_GLOBAL_ANIM_NOCLIP_SCR);
    event.AddValue(ev->GetValue(1));
    ExecuteScript(&event);
}

/*
===============
Actor::PlayAttachedAnimation

Play attached animation
===============
*/
void Actor::PlayAttachedAnimation(Event *ev)
{
    Event event(EV_Listener_ExecuteScript, 2);
    event.AddConstString(STRING_GLOBAL_ANIM_ATTACHED_SCR);
    event.AddValue(ev->GetValue(1));
    ExecuteScript(&event);
}

/*
===============
Actor::MoveDest

Play noclip animation
===============
*/
void Actor::MoveDest(float fMoveSpeed)
{
    mmove_t mm;
    vec2_t  offset;

    SetMoveInfo(&mm);

    mm.desired_speed = fMoveSpeed;
    if (mm.desired_speed > m_maxspeed) {
        mm.desired_speed = m_maxspeed;
    }

    VectorSub2D(m_Dest, origin, offset);
    VectorNormalize2D(offset);
    VectorCopy2D(offset, mm.desired_dir);

    MmoveSingle(&mm);

    GetMoveInfo(&mm);
}

/*
===============
Actor::MovePath

Move on path.
===============
*/
void Actor::MovePath(float fMoveSpeed)
{
    mmove_t      mm;
    const float *dir;
    vec2_t       delta;

    SetMoveInfo(&mm);

    mm.desired_speed = fMoveSpeed;
    if (mm.desired_speed > m_maxspeed) {
        mm.desired_speed = m_maxspeed;
    }

    // HZM coop [bug-11952] ANIM_MODE_PATH with no path (stock Think_BadPlace asked for it after FindPathAway failed):
    // everything below walks m_Path's nodes. Stand in place for this frame instead of reading a NULL path
    if (!PathExists()) {
        mm.desired_speed = 0;
        VectorClear2D(mm.desired_dir);
        MmoveSingle(&mm);
        GetMoveInfo(&mm);
        return;
    }

    m_Path.UpdatePos(origin);

    if (ai_debugpath->integer) {
        Vector    pos, dest;
        PathInfo *current_path;

        pos = origin;
        pos.z += 32;

        VectorAdd2D(origin, m_Path.CurrentDelta(), dest);
        dest[2] = origin[2] + 32;

        G_DebugLine(pos, dest, 1, 0, 0, 1);

        for (current_path = m_Path.CurrentNode(); current_path != m_Path.LastNode(); current_path--) {
            pos  = current_path->point;
            dest = (current_path - 1)->point;

            G_DebugLine(pos + Vector(0, 0, 32), dest + Vector(0, 0, 32), 0, 1, 0, 1);
        }
    }

    VectorCopy2D(m_Path.CurrentDelta(), mm.desired_dir);
    MmoveSingle(&mm);

    if (!mm.hit_obstacle) {
        if (m_WallDir) {
            if (level.inttime >= m_iWallDodgeTimeout) {
                m_WallDir = 0;
            } else if (DotProduct2D(mm.desired_dir, m_PrevObstacleNormal) > 0
                       && CrossProduct2D(mm.desired_dir, m_PrevObstacleNormal) < 0) {
                m_iWallDodgeTimeout = level.inttime + 1000;
                m_WallDir           = -m_WallDir;
            }
        }
        GetMoveInfo(&mm);
        return;
    }

    velocity.copyTo(mm.velocity);
    origin.copyTo(mm.origin);
    mm.groundPlane = m_groundPlane;
    mm.walking     = m_walking;
    VectorCopy(m_groundPlaneNormal, mm.groundPlaneNormal);
    VectorCopy2D(mm.obstacle_normal, m_PrevObstacleNormal);

    m_Path.UpdatePos(mm.hit_origin);

    if (m_Path.NextNode() && m_Path.IsAccurate()) {
        dir = m_Path.CurrentPathDir();

        m_iWallDodgeTimeout = level.inttime + 1000;
        VectorSub2D(m_Path.NextNode()->point, mm.hit_origin, delta);

        if (delta[0] * dir[1] > delta[1] * dir[0]) {
            m_WallDir         = -1;
            mm.desired_dir[0] = -mm.obstacle_normal[1];
            mm.desired_dir[1] = mm.obstacle_normal[0];
        } else {
            mm.desired_dir[0] = mm.obstacle_normal[1];
            mm.desired_dir[1] = -mm.obstacle_normal[0];
        }

        MmoveSingle(&mm);

        if (!mm.hit_obstacle) {
            GetMoveInfo(&mm);
            return;
        }

        velocity.copyTo(mm.velocity);
        origin.copyTo(mm.origin);

        mm.groundPlane = m_groundPlane;
        mm.walking     = m_walking;
        VectorCopy(m_groundPlaneNormal, mm.groundPlaneNormal);
        VectorCopy2D(mm.obstacle_normal, m_PrevObstacleNormal);

        if (m_WallDir == (char)-1) {
            mm.desired_dir[0] = -mm.obstacle_normal[1];
            mm.desired_dir[1] = mm.obstacle_normal[0];
        } else {
            mm.desired_dir[0] = mm.obstacle_normal[1];
            mm.desired_dir[1] = -mm.obstacle_normal[0];
        }

        MmoveSingle(&mm);
        GetMoveInfo(&mm);
    } else {
        if (m_Path.NextNode() && !m_Path.IsAccurate() && m_WallDir == 0) {
            dir = m_Path.CurrentPathDir();

            VectorSub2D(m_Path.NextNode()->point, mm.hit_origin, delta);

            if (DotProduct2D(dir, delta) >= 0) {
                float cross = CrossProduct2D(dir, delta);
                if (cross <= -16) {
                    mm.desired_dir[0] = -mm.obstacle_normal[1];
                    mm.desired_dir[1] = mm.obstacle_normal[0];

                    MmoveSingle(&mm);
                    GetMoveInfo(&mm);
                    return;

                } else if (cross >= 16) {
                    mm.desired_dir[0] = mm.obstacle_normal[1];
                    mm.desired_dir[1] = -mm.obstacle_normal[0];

                    MmoveSingle(&mm);
                    GetMoveInfo(&mm);
                    return;
                }
            }
        }

        if (m_WallDir == 0) {
            dir = m_Path.CurrentPathDir();

            if (m_Path.NextNode()) {
                dir = m_Path.NextNode()->dir;
            }

            if (dir[0] * mm.obstacle_normal[1] > dir[1] * mm.obstacle_normal[0]) {
                m_WallDir         = 1;
                mm.desired_dir[0] = mm.obstacle_normal[1];
                mm.desired_dir[1] = -mm.obstacle_normal[0];
            } else {
                m_WallDir         = -1;
                mm.desired_dir[0] = -mm.obstacle_normal[1];
                mm.desired_dir[1] = mm.obstacle_normal[0];
            }

            MmoveSingle(&mm);
            if (mm.hit_obstacle) {
                m_WallDir           = 0;
                m_iWallDodgeTimeout = 0;
            } else {
                m_iWallDodgeTimeout = level.inttime + 1000;
            }
        } else {
            if (m_WallDir >= 0) {
                mm.desired_dir[0] = mm.obstacle_normal[1];
                mm.desired_dir[1] = -mm.obstacle_normal[0];
            } else {
                mm.desired_dir[0] = -mm.obstacle_normal[1];
                mm.desired_dir[1] = mm.obstacle_normal[0];
            }

            MmoveSingle(&mm);

            if (mm.hit_obstacle) {
                m_WallDir           = 0;
                m_iWallDodgeTimeout = 0;
            }
        }

        GetMoveInfo(&mm);
    }
}

/*
===============
Actor::MovePathGoal

Move on path end(goal).
===============
*/
void Actor::MovePathGoal(float fMoveSpeed)
{
    vec2_t vDelta;
    float  fSlowdownSpeed;
    float  fTimeToGo;
    float  fDeltaSquareLen;

    if (!m_Path.HasCompleteLookahead()) {
        MovePath(fMoveSpeed);
        m_fPathGoalTime = 0;
        return;
    }

    VectorSub2D(origin, m_Path.CurrentPathGoal(), vDelta);
    fDeltaSquareLen = VectorLength2DSquared(vDelta);
    fTimeToGo       = m_fPathGoalTime - level.time;

    // HZM coop [anim-eng animgaps-7] coop_flstop: a Frontline disc soldier's stop is his stop clip (FL FIDELITY AN1 c):
    // the slowdown starts m_fCoopStopDist out (the clip's own travel), lasts its length, and the clip's frame deltas
    // carry him - no distance-driven glide and no standing frame on the switch
    if (m_fCoopStopDist > 0.0f) {
        if (fTimeToGo > -0.001f) {
            MovePath(fMoveSpeed);
            if (level.time >= m_fPathGoalTime) {
                m_eAnimMode = ANIM_MODE_NORMAL;
            }
        } else if (fDeltaSquareLen < Square(m_fCoopStopDist)) {
            m_fPathGoalTime = level.time + m_fCoopStopTime;
            if (m_csPathGoalEndAnimScript == STRING_EMPTY) {
                m_csPathGoalEndAnimScript = STRING_ANIM_IDLE_SCR;
            }
            m_bStartPathGoalEndAnim = true;
            MovePath(fMoveSpeed);
        } else {
            MovePath(fMoveSpeed);
            m_fPathGoalTime = 0;
        }
        return;
    }

    // HZM coop [bug-14256] a disc man is moved by his newest clip alone (CoopDiscRootGate). The slowdown starts the standing
    // clip, which has no travel, so the check below took him for too slow, dropped the slowdown and started the run again, over
    // and over: he ran on the spot 28 to 57 units before his goal. He keeps the speed he came with, as the blend of both clips
    // gives it to a stock man. His standing clip also takes over at once, so he stops in half the time and half the distance:
    // that way he glides no further on standing legs than a stock man. g_hzmDiscStop 0 = as before
    float fSlowTime = 0.5f;

    if (m_bCoopDiscRoot) {
        static cvar_t *pStop = NULL;

        if (!pStop) {
            pStop = gi.Cvar_Get("g_hzmDiscStop", "1", 0);
        }
        if (pStop->integer) {
            fSlowTime = 0.25f;
            if (fTimeToGo > -0.001f && fMoveSpeed < m_fCoopGoalSpeed) {
                fMoveSpeed = m_fCoopGoalSpeed;
            }
        }
    }

    if (fTimeToGo > -0.001f) {
        fSlowdownSpeed = sqrt(fDeltaSquareLen) * (2.f / (fTimeToGo + level.frametime));

        if (fSlowdownSpeed > (fMoveSpeed + 0.001f) && fSlowdownSpeed > sv_runspeed->value * 0.4f) {
            m_fPathGoalTime = 0;
            StartAnimation(ANIM_MODE_PATH_GOAL, m_Anim);
            MovePath(fMoveSpeed);
        } else {
            MovePath(fSlowdownSpeed);
            if (level.time >= m_fPathGoalTime) {
                m_eAnimMode = ANIM_MODE_NORMAL;
            }
        }
    } else if (fDeltaSquareLen < Square(fMoveSpeed * fSlowTime * 0.5)) {
        fTimeToGo       = fSlowTime;
        m_fPathGoalTime = level.time + fTimeToGo;
        m_fCoopGoalSpeed = fMoveSpeed;
        if (m_csPathGoalEndAnimScript == STRING_EMPTY) {
            m_csPathGoalEndAnimScript = STRING_ANIM_IDLE_SCR;
        }
        m_bStartPathGoalEndAnim = true;
    } else {
        MovePath(fMoveSpeed);
        m_fPathGoalTime = 0;
        return;
    }
}

/*
===============
Actor::Dumb

Make actor dumb.
===============
*/
void Actor::Dumb(Event *ev)
{
    Event event(EV_Listener_ExecuteScript);
    event.AddConstString(STRING_GLOBAL_DISABLE_AI_SCR);
    ExecuteScript(&event);
}

/*
===============
Actor::PhysicsOn

Disable PhysicsOff.
===============
*/
void Actor::PhysicsOff(Event *ev)
{
    m_bDoPhysics = false;
}

/*
===============
Actor::PhysicsOn

Enable physics.
===============
*/
void Actor::PhysicsOn(Event *ev)
{
    m_bDoPhysics = true;
}

/*
===============
Actor::EventGetMood

Get current mood.
===============
*/
void Actor::EventGetMood(Event *ev)
{
    ev->AddConstString(m_csMood);
}

/*
===============
Actor::EventSetMood

Set current mood.
===============
*/
void Actor::EventSetMood(Event *ev)
{
    m_csMood = ev->GetConstString(1);
    if (m_csMood != STRING_BORED && m_csMood != STRING_NERVOUS && m_csMood != STRING_CURIOUS
        && m_csMood != STRING_ALERT) {
        m_csMood = STRING_BORED;
        ScriptError("invalid mood - setting to bored");
    }
}

/*
===============
Actor::EventDamagePuff

Spawns a puff of 'blood' smoke at the specified location in the specified direction.
===============
*/
void Actor::EventDamagePuff(Event *ev)
{
    Vector pos = ev->GetVector(1);
    Vector dir = ev->GetVector(2);
    int    bulletbits;

    // Fixed in OPM
    //  Large bullet flag normally take 2 bits since 2.0.
    //  However, in OG Spearhead and Breakthrough, EventDamagePuff
    //  mistakenly uses 1 bit which causes a parse message error
    bulletbits = (g_protocol >= protocol_e::PROTOCOL_MOHTA_MIN) ? 2 : 1;

    gi.SetBroadcastVisible(pos, NULL);

    gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_8));
    gi.MSG_WriteCoord(pos.x);
    gi.MSG_WriteCoord(pos.y);
    gi.MSG_WriteCoord(pos.z);

    gi.MSG_WriteDir(dir);
    gi.MSG_WriteBits(0, bulletbits);
    gi.MSG_EndCGM();
}

/*
===============
Actor::EventGetAngleYawSpeed

Get current AngleYawSpeed.
===============
*/
void Actor::EventGetAngleYawSpeed(Event *ev)
{
    ev->AddFloat(m_fAngleYawSpeed);
}

/*
===============
Actor::EventSetAngleYawSpeed

Set current AngleYawSpeed.
===============
*/
void Actor::EventSetAngleYawSpeed(Event *ev)
{
    float speed = ev->GetFloat(1);
    if (speed <= 0) {
        ScriptError("Attempting to set illegal turnspeed %f", speed);
    }
    m_fAngleYawSpeed = speed;
}

/*
===============
Actor::EventSetAimTarget

Set current weapon's aim tagret.
===============
*/
void Actor::EventSetAimTarget(Event *ev)
{
    Entity *ent;
    Weapon *weap;

    ent = ev->GetEntity(1);
    if (!ent) {
        // Added in 2.0
        //  Check for NULL
        ScriptError("EventSetAimTarget::NULL entity given as first argument.");
        return;
    }

    weap = GetActiveWeapon(WEAPON_MAIN);
    weap->SetAimTarget(ent);

    // Added in 2.0
    //  Make the ent an enemy
    if (ev->NumArgs() > 1 && ev->GetInteger(2) == 1 && ent->IsSubclassOfSentient()) {
        SetEnemy(static_cast<Sentient *>(ent), false);
    }
}

/*
===============
Actor::ReadyToFire

Returns true if weapon is ready to fire.
===============
*/
void Actor::ReadyToFire(Event *ev)
{
    Weapon *weap = GetActiveWeapon(WEAPON_MAIN);
    if (weap) {
        ev->AddInteger(weap->ReadyToFire(FIRE_PRIMARY, true));
    } else {
        ev->AddInteger(0);
    }
}

/*
===============
Actor::EventGetSight

Return current sight (vision distance).
===============
*/
void Actor::EventGetSight(Event *ev)
{
    ev->AddFloat(m_fSight);
}

/*
===============
Actor::EventSetSight

Set current sight (vision distance).
===============
*/
void Actor::EventSetSight(Event *ev)
{
    m_fSight = ev->GetFloat(1);
}

/*
===============
Actor::EventGetHearing

Get current hearing distance.
===============
*/
void Actor::EventGetHearing(Event *ev)
{
    ev->AddFloat(m_fHearing);
}

/*
===============
Actor::EventSetHearing

Set current hearing distance.
===============
*/
void Actor::EventSetHearing(Event *ev)
{
    m_fHearing = ev->GetFloat(1);
}

/*
===============
Actor::EventGetFov

Get current fov.
===============
*/
void Actor::EventGetFov(Event *ev)
{
    ev->AddFloat(m_fFov);
}

/*
===============
Actor::EventSetFov

Set current fov.
============
*/
void Actor::EventSetFov(Event *ev)
{
    float fov = ev->GetFloat(1);
    if (fov < 0 || fov > 360) {
        ScriptError("fov must be in the range [0,360]");
    }
    m_fFov    = fov;
    m_fFovDot = cos(fov * 0.5f * M_PI / 180.0);
}

/*
===============
Actor::ClearPatrolCurrentNode

Clear current patrol node.
===============
*/
void Actor::ClearPatrolCurrentNode(void)
{
    if (m_patrolCurrentNode) {
        if (m_patrolCurrentNode->IsSubclassOfTempWaypoint()) {
            delete m_patrolCurrentNode;
        }
        m_patrolCurrentNode = NULL;
    }
}

/*
===============
Actor::NextPatrolCurrentNode

Switch to next patrol node.
===============
*/
void Actor::NextPatrolCurrentNode(void)
{
    if (m_bScriptGoalValid) {
        if (m_patrolCurrentNode->origin == m_vScriptGoal) {
            m_bScriptGoalValid = false;
        }
    }

    if (m_patrolCurrentNode->IsSubclassOfTempWaypoint()) {
        ClearPatrolCurrentNode();
    } else {
        m_patrolCurrentNode = m_patrolCurrentNode->Next();
    }
}

/*
===============
Actor::SetPatrolCurrentNode

Set current patrol node.
===============
*/
void Actor::SetPatrolCurrentNode(Vector& vec)
{
    ClearPatrolCurrentNode();

    m_patrolCurrentNode = new TempWaypoint();
    m_patrolCurrentNode->setOrigin(vec);
}

/*
===============
Actor::SetPatrolCurrentNode

Set current patrol node.
===============
*/
void Actor::SetPatrolCurrentNode(Listener *l)
{
    ClearPatrolCurrentNode();

    if (l && !l->isSubclassOf(SimpleEntity)) {
        ScriptError(
            "Bad patrol path with classname '%s' specified for '%s' at (%f %f %f)\n",
            l->getClassname(),
            targetname.c_str(),
            origin.x,
            origin.y,
            origin.z
        );
    }

    m_patrolCurrentNode = static_cast<SimpleEntity *>(l);
}

/*
===============
Actor::EventSetPatrolPath

Set current patrol path.
===============
*/
void Actor::EventSetPatrolPath(Event *ev)
{
    SetPatrolCurrentNode(ev->GetListener(1));
}

/*
===============
Actor::EventGetPatrolPath

Get current patrol path.
===============
*/
void Actor::EventGetPatrolPath(Event *ev)
{
    ev->AddListener(m_patrolCurrentNode);
}

/*
===============
Actor::EventSetPatrolWaitTrigger

Set m_bPatrolWaitTrigger.
===============
*/
void Actor::EventSetPatrolWaitTrigger(Event *ev)
{
    m_bPatrolWaitTrigger = ev->GetBoolean(1);
}

/*
===============
Actor::EventGetPatrolWaitTrigger

Get m_bPatrolWaitTrigger.
===============
*/
void Actor::EventGetPatrolWaitTrigger(Event *ev)
{
    ev->AddInteger(m_bPatrolWaitTrigger);
}

/*
===============
Actor::ShowInfo_PatrolCurrentNode

Show current patrol node info.
===============
*/
void Actor::ShowInfo_PatrolCurrentNode(void)
{
    if (m_patrolCurrentNode) {
        Com_Printf("current patrol node: %s\n", m_patrolCurrentNode->targetname.c_str());
    } else {
        Com_Printf("no current patrol node\n");
    }
}

/*
===============
Actor::ShowInfo_AimNode

Show current aim node info.
===============
*/
void Actor::ShowInfo_AimNode(void)
{
    if (m_aimNode) {
        Com_Printf("aim node: %s\n", m_aimNode->targetname.c_str());
    } else {
        Com_Printf("no current aim node\n");
    }
}

/*
===============
Actor::MoveOnPathWithSquad

Move on path with squad.
===============
*/
bool Actor::MoveOnPathWithSquad(void)
{
    const float *pvMyDir, *pvHisDir;
    vec2_t       vDelta;
    Sentient    *pSquadMate;
    float        fIntervalSquared;
    vec2_t       vMyNormalDir;
    float        fDistSquared;

    if (level.inttime < m_iSquadStandTime + 500) {
        return false;
    }

    if (!PathExists() || PathComplete()) {
        return false;
    }

    pvMyDir          = PathDelta();
    fIntervalSquared = Square(m_fInterval);
    if (m_iSquadStandTime) {
        fIntervalSquared *= 2;
    }

    pSquadMate = static_cast<Sentient *>(G_GetEntity(0));

    if (IsTeamMate(pSquadMate)) {
        VectorSub2D(pSquadMate->origin, origin, vDelta);
        fDistSquared = VectorLength2DSquared(vDelta);

        if (fIntervalSquared > fDistSquared && DotProduct2D(vDelta, pvMyDir) > 0) {
            VectorSub2D(velocity, pSquadMate->velocity, vMyNormalDir);
            VectorNormalize2D(vMyNormalDir);

            if (fDistSquared - DotProduct2D(vDelta, vMyNormalDir) < Square(48)) {
                m_iSquadStandTime = level.inttime;
                return false;
            }
        }
    }

    for (pSquadMate = m_pNextSquadMate; pSquadMate != this; pSquadMate = pSquadMate->m_pNextSquadMate) {
        if (!pSquadMate->IsSubclassOfActor()) {
            continue;
        }

        Actor *pActorSquadMate = static_cast<Actor *>(pSquadMate);

        VectorSub2D(pActorSquadMate->origin, origin, vDelta);
        fDistSquared = VectorLength2DSquared(vDelta);

        if (fDistSquared >= fIntervalSquared || DotProduct2D(vDelta, pvMyDir) <= 0) {
            continue;
        }

        if (!pActorSquadMate->PathExists() || pActorSquadMate->PathComplete()) {
            pvHisDir = pActorSquadMate->velocity;

            if (VectorLength2DSquared(pvHisDir) <= 8) {
                continue;
            }
        } else {
            pvHisDir = pActorSquadMate->PathDelta();
        }

        if (DotProduct2D(pvMyDir, pvHisDir) >= 0
            && (entnum >= pActorSquadMate->entnum || DotProduct2D(pvHisDir, vDelta) >= 0)) {
            m_iSquadStandTime = level.inttime;
            return false;
        }
    }

    m_iSquadStandTime = 0;
    return true;
}

/*
===============
Actor::MoveToWaypointWithPlayer

Move to waypoint with player.
===============
*/
bool Actor::MoveToWaypointWithPlayer(void)
{
    vec2_t    pvMyDir;
    vec2_t    vDelta;
    float     fIntervalSquared;
    vec2_t    vMyNormalDir;
    float     fDistSquared;
    Sentient *pSquadMate;

    if (level.inttime < m_iSquadStandTime + 500) {
        return false;
    }

    fIntervalSquared = Square(m_fInterval);
    if (m_iSquadStandTime) {
        fIntervalSquared += fIntervalSquared;
    }

    pSquadMate = static_cast<Sentient *>(G_GetEntity(0));
    if (!IsTeamMate(pSquadMate)) {
        return true;
    }

    VectorSub2D(pSquadMate->origin, origin, vDelta);
    fDistSquared = VectorLength2DSquared(vDelta);

    if (fDistSquared >= fIntervalSquared) {
        m_iSquadStandTime = 0;
        return true;
    }

    VectorSub2D(m_patrolCurrentNode->origin, origin, pvMyDir);
    if (DotProduct2D(vDelta, pvMyDir) <= 0) {
        m_iSquadStandTime = 0;
        return true;
    }

    VectorSub2D(velocity, pSquadMate->velocity, vMyNormalDir);
    VectorNormalize2D(vMyNormalDir);

    if (fDistSquared - DotProduct2D(vDelta, vMyNormalDir) >= Square(48)) {
        m_iSquadStandTime = 0;
        return true;
    }

    m_iSquadStandTime = level.inttime;
    return false;
}

/*
===============
Actor::PatrolNextNodeExists

Returns true if next patrol node exits.
===============
*/
bool Actor::PatrolNextNodeExists(void)
{
    if (!m_patrolCurrentNode) {
        return false;
    }

    if (m_patrolCurrentNode->IsSubclassOfTempWaypoint()) {
        return false;
    }

    if (!m_patrolCurrentNode->Next()) {
        return false;
    }

    return true;
}

/*
===============
Actor::UpdatePatrolCurrentNode

Update current patrol node.
===============
*/
void Actor::UpdatePatrolCurrentNode(void)
{
    if (!m_patrolCurrentNode) {
        return;
    }

    if (m_patrolCurrentNode->IsSubclassOfWaypoint()) {
        vec2_t delta;
        VectorSub2D(origin, m_patrolCurrentNode->origin, delta);

        if (fabs(delta[0]) < 16.0 && fabs(delta[1]) < 16.0) {
            NextPatrolCurrentNode();
        }
    } else if (PathExists() && PathComplete()) {
        NextPatrolCurrentNode();
    }
}

/*
===============
Actor::MoveToPatrolCurrentNode


===============
*/
bool Actor::MoveToPatrolCurrentNode(void)
{
    UpdatePatrolCurrentNode();

    if (!m_patrolCurrentNode || m_bPatrolWaitTrigger) {
        IdleLook();
        Anim_Idle();
        return false;
    }

    if (m_patrolCurrentNode->IsSubclassOfWaypoint()) {
        if (MoveToWaypointWithPlayer()) {
            DesiredAnimation(ANIM_MODE_DEST, m_csPatrolCurrentAnim);
            FaceMotion();
        } else {
            Anim_Stand();
            IdleLook();
        }

        SetDest(m_patrolCurrentNode->origin);

        if (!m_fMoveDoneRadiusSquared || m_patrolCurrentNode->Next()) {
            return false;
        }

        vec2_t delta;
        VectorSub2D(m_patrolCurrentNode->origin, origin, delta);
        return VectorLength2DSquared(delta) <= m_fMoveDoneRadiusSquared;
    } else {
        SetPath(m_patrolCurrentNode->origin, "Actor::MoveToPatrolCurrentNode", 0, NULL, 0);

        if (!PathExists()) {
            IdleLook();
            Anim_Idle();
            // tell scripts the move has failed
            parm.movefail = true;
            return false;
        }

        if (MoveOnPathWithSquad()) {
            if (PatrolNextNodeExists()) {
                DesiredAnimation(ANIM_MODE_PATH, m_csPatrolCurrentAnim);
            } else {
                DesiredAnimation(ANIM_MODE_PATH_GOAL, m_csPatrolCurrentAnim);
            }

            FaceMotion();
        } else {
            Anim_Stand();
            IdleLook();
        }

        if (!m_fMoveDoneRadiusSquared) {
            return false;
        }

        if (PathComplete()) {
            return true;
        }

        if (!m_Path.HasCompleteLookahead()) {
            return false;
        }

        if (m_patrolCurrentNode->Next()) {
            return false;
        }

        const float *delta = PathDelta();
        return VectorLength2DSquared(delta) <= m_fMoveDoneRadiusSquared;
    }
}

/*
===============
Actor::EventSetAccuracy

Set current accuracy.
===============
*/
void Actor::EventSetAccuracy(Event *ev)
{
    mAccuracy = ev->GetFloat(1) / 100.f;
}

/*
===============
Actor::EventGetAccuracy

Get current accuracy.
===============
*/
void Actor::EventGetAccuracy(Event *ev)
{
    ev->AddFloat(mAccuracy * 100.f);
}

/*
===============
Actor::EventSetMinDistance
===============
*/
void Actor::EventSetMinDistance(Event *ev)
{
    m_fMinDistance = ev->GetFloat(1);

    if (m_fMinDistance < 0) {
        m_fMinDistance = 0;
        Com_Printf(
            "^~^~^ Warning: mindist negative, forcing to %g for entity %i, targetname '%s'\n",
            m_fMinDistance,
            entnum,
            TargetName().c_str()
        );
    }

    m_fMinDistanceSquared = Square(m_fMinDistance);
    m_fMinDistanceFogCut  = 0; // [HZM item 7] the script's mindist from now on
}

/*
===============
Actor::EventGetMinDistance
===============
*/
void Actor::EventGetMinDistance(Event *ev)
{
    ev->AddFloat(m_fMinDistance);
}

/*
===============
Actor::EventSetMaxDistance
===============
*/
void Actor::EventSetMaxDistance(Event *ev)
{
    m_fMaxDistance = ev->GetFloat(1);

    if (m_fMaxDistance < 256) {
        m_fMaxDistance = 256;

        Com_Printf(
            "^~^~^ Warning: maxdist too small, forcing to %g for entity %i, targetname '%s'\n",
            m_fMaxDistance,
            entnum,
            targetname.c_str()
        );
    }

    m_fMaxDistanceSquared = Square(m_fMaxDistance);
    m_fMaxDistanceWant    = m_fMaxDistance; // [HZM item 7] what the script asked for (FixAIParameters restores it)
}

/*
===============
Actor::EventGetMaxDistance
===============
*/
void Actor::EventGetMaxDistance(Event *ev)
{
    ev->AddFloat(m_fMaxDistance);
}

/*
===============
Actor::EventGetLeash
===============
*/
void Actor::EventGetLeash(Event *ev)
{
    ev->AddFloat(m_fLeash);
}

/*
===============
Actor::EventSetLeash
===============
*/
void Actor::EventGetCoverLeash(Event *ev)
{
    ev->AddFloat(m_fCoverLeash);
}

void Actor::EventSetCoverLeash(Event *ev)
{
    m_fCoverLeash        = ev->GetFloat(1);
    m_fCoverLeashSquared = m_fCoverLeash > 0 ? Square(m_fCoverLeash) : 0;
}

void Actor::EventGetCoverHome(Event *ev)
{
    ev->AddVector(m_vCoverHome);
}

void Actor::EventSetCoverHome(Event *ev)
{
    m_vCoverHome = ev->GetVector(1);
}

void Actor::EventSetLeash(Event *ev)
{
    m_fLeash        = ev->GetFloat(1);
    m_fLeashSquared = Square(m_fLeash);
}

/*
===============
Actor::EventGetInterval
===============
*/
void Actor::EventGetInterval(Event *ev)
{
    ev->AddFloat(m_fInterval);
}

/*
===============
Actor::EventSetInterval
===============
*/
void Actor::EventSetInterval(Event *ev)
{
    m_fInterval = ev->GetFloat(1);
}

/*
===============
Actor::EventDistToEnemy
===============
*/
void Actor::EventDistToEnemy(Event *ev)
{
    if (!m_Enemy) {
        ev->AddFloat(0);
        return;
    }

    ev->AddFloat((origin - m_Enemy->origin).length());
}

/*
===============
Actor::EventGetGunOff

HZM coop [sofix 2026-12-23] bug-14004: how far, in degrees, the barrel points beside the target - the test GunTarget makes
(over g_aimaxdeviation the round follows the barrel). Read by anim/fl_walk.scr::aimup, which brings a lowered gun up first.
===============
*/
void Actor::EventGetGunOff(Event *ev)
{
    Weapon       *weap = GetActiveWeapon(WEAPON_MAIN);
    orientation_t hand, barrel;
    vec3_t        axis[3];
    Vector        vGun, vTarget;
    int           tagnum, i;

    if (!weap || !m_Enemy || mTargetPos == vec_zero) {
        ev->AddFloat(-1);
        return;
    }

    tagnum = gi.Tag_NumForName(edict->tiki, weap->GetCurrentAttachToTag().c_str());
    if (tagnum < 0) {
        ev->AddFloat(-1);
        return;
    }

    AnglesToAxis(angles, orientation);
    hand = G_TIKI_Orientation(edict, tagnum);
    MatrixMultiply(hand.axis, orientation, axis);
    vGun = axis[0];

    if (!Q_stricmpn(weap->GetCurrentAttachToTag().c_str(), "Bip01", 5) && weap->GetRawTag(weap->GetTagBarrel(), &barrel)) {
        vGun = vec_zero;
        for (i = 0; i < 3; i++) {
            vGun += Vector(axis[i]) * barrel.axis[0][i];
        }
    }

    vTarget = mTargetPos - EyePosition();
    vTarget.normalize();
    ev->AddFloat(RAD2DEG(acos(Q_clamp_float(DotProduct(vGun, vTarget), -1.0f, 1.0f))));
}

/*
===============
Actor::Init

Initialize global actor variables.
Called from G_InitGame()
===============
*/
void Actor::Init(void)
{
    g_showinfo = gi.Cvar_Get("g_showinfo", "0", 0);

    for (int i = 0; i < NUM_THINKS; i++) {
        GlobalFuncs[i].ThinkState                 = NULL;
        GlobalFuncs[i].BeginState                 = NULL;
        GlobalFuncs[i].ResumeState                = NULL;
        GlobalFuncs[i].EndState                   = NULL;
        GlobalFuncs[i].SuspendState               = NULL;
        GlobalFuncs[i].RestartState               = &Actor::DefaultRestart;
        GlobalFuncs[i].FinishedAnimation          = NULL;
        GlobalFuncs[i].PostShoot                  = NULL;
        GlobalFuncs[i].Pain                       = &Actor::DefaultPain;
        GlobalFuncs[i].Killed                     = &Actor::DefaultKilled;
        GlobalFuncs[i].PassesTransitionConditions = NULL;
        GlobalFuncs[i].ShowInfo                   = NULL;
        GlobalFuncs[i].ReceiveAIEvent             = &Actor::DefaultReceiveAIEvent;
        GlobalFuncs[i].IsState                    = NULL;
        GlobalFuncs[i].PathnodeClaimRevoked       = NULL;
    }

    InitVoid(&GlobalFuncs[THINK_VOID]);
    InitTurret(&GlobalFuncs[THINK_TURRET]);
    InitCover(&GlobalFuncs[THINK_COVER]);
    InitPatrol(&GlobalFuncs[THINK_PATROL]);
    InitRunner(&GlobalFuncs[THINK_RUNNER]);
    InitIdle(&GlobalFuncs[THINK_IDLE]);
    InitPain(&GlobalFuncs[THINK_PAIN]);
    InitKilled(&GlobalFuncs[THINK_KILLED]);
    InitCurious(&GlobalFuncs[THINK_CURIOUS]);
    InitAlarm(&GlobalFuncs[THINK_ALARM]);
    InitDisguiseSalute(&GlobalFuncs[THINK_DISGUISE_SALUTE]);
    InitDisguiseSentry(&GlobalFuncs[THINK_DISGUISE_SENTRY]);
    InitDisguiseOfficer(&GlobalFuncs[THINK_DISGUISE_OFFICER]);
    InitDisguiseRover(&GlobalFuncs[THINK_DISGUISE_ROVER]);
    InitDisguiseNone(&GlobalFuncs[THINK_DISGUISE_NONE]);
    InitGrenade(&GlobalFuncs[THINK_GRENADE]);
    InitMachineGunner(&GlobalFuncs[THINK_MACHINEGUNNER]);
    InitDogIdle(&GlobalFuncs[THINK_DOG_IDLE]);
    InitDogAttack(&GlobalFuncs[THINK_DOG_ATTACK]);
    InitDogCurious(&GlobalFuncs[THINK_DOG_CURIOUS]);
    InitAnim(&GlobalFuncs[THINK_ANIM]);
    InitAnimCurious(&GlobalFuncs[THINK_ANIM_CURIOUS]);
    InitAim(&GlobalFuncs[THINK_AIM]);
    InitBalconyIdle(&GlobalFuncs[THINK_BALCONY_IDLE]);
    InitBalconyCurious(&GlobalFuncs[THINK_BALCONY_CURIOUS]);
    InitBalconyAttack(&GlobalFuncs[THINK_BALCONY_ATTACK]);
    InitBalconyDisguise(&GlobalFuncs[THINK_BALCONY_DISGUISE]);
    InitBalconyGrenade(&GlobalFuncs[THINK_BALCONY_GRENADE]);
    InitBalconyPain(&GlobalFuncs[THINK_BALCONY_PAIN]);
    InitBalconyKilled(&GlobalFuncs[THINK_BALCONY_KILLED]);
    InitWeaponless(&GlobalFuncs[THINK_WEAPONLESS]);
    InitNoClip(&GlobalFuncs[THINK_NOCLIP]);
    InitDead(&GlobalFuncs[THINK_DEAD]);
    // Added in 2.0
    InitBadPlace(&GlobalFuncs[THINK_BADPLACE]);
    // Added in 2.30
    InitRunAndShoot(&GlobalFuncs[THINK_RUN_AND_SHOOT]);

    AddWaitTill(STRING_VISIBLE);
    AddWaitTill(STRING_PAIN);
    AddWaitTill(STRING_DEATH);
    AddWaitTill(STRING_HASENEMY);
    AddWaitTill(STRING_FLAGGEDANIMDONE);
    AddWaitTill(STRING_UPPERANIMDONE);
    AddWaitTill(STRING_SAYDONE);
    AddWaitTill(STRING_SOUNDDONE);
    AddWaitTill(STRING_ANIMDONE);
    AddWaitTill(STRING_MOVEDONE);
    AddWaitTill(STRING_TRIGGER);
    AddWaitTill(STRING_MOVE);
    AddWaitTill(STRING_TURNDONE);

    if (developer->integer) {
        Com_Printf("sizeof(Actor) == %zi\n", sizeof(Actor));
        //FIXME: magic ??
        Com_Printf("Magic sizeof actor number: %zd\n", sizeof(Actor) - 64);
    }
}

/*
===============
Actor::UpdateEyeOrigin

Update eye position.
===============
*/
void Actor::UpdateEyeOrigin(void)
{
    Vector eyeTag = vec_zero;

    int currLvlTime = level.inttime;
    int currTime    = m_iEyeUpdateTime;

    if (currLvlTime > currTime) {
        m_iEyeUpdateTime = NextUpdateTime(currTime, 100);

        GetTag("eyes bone", &eyeTag, &m_vEyeDir);

        eyeposition = eyeTag - origin;

        m_vEyeDir[2] = 0.0;
        m_vEyeDir.normalizefast();

        eyeposition[0] = Q_clamp_float(eyeposition[0], -10.5f, 10.5f);
        eyeposition[1] = Q_clamp_float(eyeposition[1], -10.5f, 10.5f);
        eyeposition[2] = Q_clamp_float(eyeposition[2], 4.5f, 89.5f);
    }
}

/*
===============
Actor::RequireThink

Do I need to think ?
===============
*/
bool Actor::RequireThink(void)
{
    if (g_gametype->integer != GT_SINGLE_PLAYER || G_GetEntity(0)) {
        return (level.inttime < edict->r.lastNetTime + 60000);
    } else {
        return false;
    }
}

/*
===============
Actor::UpdateEnemyInternal

Real update enemy.
===============
*/
void Actor::UpdateEnemyInternal(void)
{
    // Added in 2.0
    DetectSmokeGrenades();

    for (Sentient *pSent = level.m_HeadSentient[1 - m_Team]; pSent; pSent = pSent->m_NextSentient) {
        m_PotentialEnemies.AddPotentialEnemy(pSent);
    }

    m_PotentialEnemies.CheckEnemies(this);

    // HZM coop [squadatk 2026-12-01] a squad attack order holds its target (UpdateEnemy below sets him back every think):
    // switching to the potential-enemy list's pick here first made every ordered man change enemy and back each enemy
    // check (~4 a second, coop_aiShotLog 2 AIENEMY), and each change restarts the attack (m_iEnemyChangeTime: attack
    // entry, re-aim) - the men with a clear line on the target fired 0 shots in a 28 s order. While the order stands
    // and its target lives, the list does not switch him.
    bool bCoopHold = false;
    static cvar_t *pOrderHold = gi.Cvar_Get("coop_sqOrderHold", "0", 0); // 1 = hold (measured worse, see below)
    // [squadatk A/B 2026-12-01] OFF by default: holding the target cut an ordered squad's hits per minute (stock m1l1
    // paratroopers 83 -> 37, Dying Breath 37 with it off vs 11 on): held on a hidden target they suppress cover instead of
    // shooting the soldiers they can see. The switch-and-back flicker (AIENEMY) does not stop them firing. Kept as an option.
    if (pOrderHold->integer && m_iCoopOrderUntil && level.inttime < m_iCoopOrderUntil) {
        Entity *ct = m_pCoopOrderTarget;
        bCoopHold  = ct && ct->health > 0 && ct->IsSubclassOfSentient() && m_Enemy == ct;
    }
    if (!bCoopHold && m_Enemy != m_PotentialEnemies.GetCurrentEnemy() && (m_bEnemySwitch || !m_Enemy)) {
        SetEnemy(m_PotentialEnemies.GetCurrentEnemy(), false);
    }

    m_fNoticeTimeScale += (level.inttime - m_iEnemyCheckTime) / 10000.f;

    if (m_fNoticeTimeScale > m_fMaxNoticeTimeScale) {
        m_fNoticeTimeScale = m_fMaxNoticeTimeScale;
    }

    m_iEnemyCheckTime = level.inttime;
}

/*
===============
Actor::UpdateEnemy

Update enemy w.r.t m_iEnemyCheckTime.
===============
*/
void Actor::UpdateEnemy(int iMaxDirtyTime)
{
    if (level.inttime > iMaxDirtyTime + m_iEnemyCheckTime) {
        UpdateEnemyInternal();
    }
    // HZM coop [sqattack 2026-11-24] a squad attack order holds the ordered target as the enemy, seen or not, in every
    // think (turret, cover, runandshoot...). Only coop_attackorder sets it.
    if (m_iCoopOrderUntil) {
        Entity *ct = m_pCoopOrderTarget;
        if (!ct || level.inttime >= m_iCoopOrderUntil || ct->health <= 0 || !ct->IsSubclassOfSentient()) {
            m_pCoopOrderTarget = NULL;
            m_iCoopOrderUntil  = 0;
            m_iCoopOrderShots  = 0;
        } else if (m_Enemy != ct) {
            m_PotentialEnemies.ConfirmEnemy(this, static_cast<Sentient *>(ct));
            SetEnemy(static_cast<Sentient *>(ct), true);
            if (!m_iCoopOrderShots) {
                m_iCoopOrderShots = 1;
            }
        }
    }
}

/*
===============
Actor::DetectSmokeGrenades
===============
*/
void Actor::DetectSmokeGrenades(void)
{
    SmokeSprite *sprite;

    if (m_Enemy) {
        return;
    }

    sprite = G_GetRandomSmokeSprite();
    if (!sprite || !sprite->owner) {
        return;
    }

    if (sprite->owner->m_Team != m_Team) {
        return;
    }

    const Vector eyePos       = VirtualEyePosition();
    const float  fDistSquared = (sprite->origin - eyePos).lengthSquared();

    if (fDistSquared > Square(256) || InFOV(sprite->origin)) {
        if (G_SightTrace(
                eyePos, vec_zero, vec_zero, sprite->origin, this, NULL, MASK_CANSEE, false, "Actor::DetectSmokeGrenades"
            )) {
            m_PotentialEnemies.ConfirmEnemy(this, sprite->owner);
        }
    }
}

/*
===============
Actor::SetEnemy

Set current enemy.
===============
*/
void Actor::SetEnemy(Sentient *pEnemy, bool bForceConfirmed)
{
    if (pEnemy == m_Enemy) {
        return;
    }

    if (m_iCoopOrderUntil) {
        // HZM coop [squadatk 2026-12-01] AIENEMY: an ordered squadmate's enemy changes (coop_aiShotLog 2)
        static cvar_t *pShotLog = gi.Cvar_Get("coop_aiShotLog", "0", 0);
        if (pShotLog->integer >= 2) {
            gi.Printf("^~^~^ AIENEMY ent %d from %d to %d t %.2f\n", entnum, m_Enemy ? m_Enemy->entnum : -1,
                      pEnemy ? pEnemy->entnum : -1, level.time);
        }
    }
    if (m_Enemy) {
        m_Enemy->m_iAttackerCount--;
    }
    m_bNewEnemy = m_Enemy == NULL;
    m_Enemy     = pEnemy;

    m_iEnemyChangeTime = level.inttime;

    if (m_Enemy) {
        PostEvent(EV_Actor_ShareEnemy, 0.75f);

        m_bEnemyIsDisguised = m_Enemy->m_bHasDisguise && (m_Enemy->m_bIsDisguised || !CanSeeEnemy(0));

        SetEnemyPos(m_Enemy->origin);
        m_Enemy->m_iAttackerCount++;

        if (bForceConfirmed) {
            m_PotentialEnemies.ConfirmEnemy(this, m_Enemy);
        }
    }
}

/*
===============
Actor::SetEnemyPos

Update stored enemy position information.
===============
*/
void Actor::SetEnemyPos(Vector vPos)
{
    if (m_vLastEnemyPos == vPos) {
        return;
    }

    m_iLastEnemyPosChangeTime = level.inttime;
    m_vLastEnemyPos           = vPos;
    mTargetPos                = m_vLastEnemyPos;

    if (!m_Enemy) {
        mTargetPos.z += 88;
    } else if (m_Enemy->m_bIsAnimal) {
        mTargetPos.z += 10;
    } else {
        mTargetPos += m_Enemy->eyeposition;
    }

    if (mTargetPos.z - EyePosition().z < 128) {
        mTargetPos.z -= 16;
    }
}

static bool UnknownAnim(const char *name, dtiki_t *tiki)
{
    ScriptException::next_bIsForAnim = true;
    ScriptError("unknown animation '%s' in '%s'", name, tiki->a->name);
}

/*
===============
G_CoopRunVariant

HZM coop [eafull 2026-12-05] (EA FIDELITY C308) the European Assault run cycle's variants. The original's locomotion
bank (DEFAULT.XBE LocomotionBank.cpp, entry builder 0x5ebb0) keeps per state a list of (kind, state) where the state
itself is the first kind-0 member and RUN adds RUN_VAR1-4 (kind 0; kinds 1 / 3 / 4 are its aim forward / left /
right). Every new plan segment (the cycle object 0x56b60, built by the planner's segment builders 0x5c7dc ...) asks
GetVariant 0x5de10 for kind 0: with n >= 2 members, r = random 0..1; r >= 0.1 (0x31be80) -> the first member (RUN
itself), else member int(r * 10 * (n - 1)) + 1 (n 5: RUN_VAR1-4 at 2.5 % each). Here: a disc soldier's
'<group>_run_forward' (the RUN cycle) becomes ea_lo_runvar1-4 (his tik's RUN_VAR clips) by the same roll, once per
leg - the roll sticks while the alias keeps being set (anim/motionblend.scr re-sets it every 0.2 s), and a new roll is
made after a 0.5 s gap (a stop, a turn in motion, a new leg) [PROV: our leg / corner, not the original's plan segment].
coop_eaRunVar 0 = off. Only tiks with all four ea_lo_runvar aliases (the converted disc characters) are touched.
===============
*/
static int s_coopRunVarBase[MAX_GENTITIES];
static int s_coopRunVarAnim[MAX_GENTITIES];
static int s_coopRunVarTime[MAX_GENTITIES];

static int G_CoopRunVariant(Actor *a, const char *nm, int anim)
{
    static cvar_t *pOn = NULL;
    size_t         n;
    int            v[4];
    int            k;
    int            e;
    int            pick;
    float          r;

    if (!pOn) {
        pOn = gi.Cvar_Get("coop_eaRunVar", "1", 0);
    }
    if (!pOn->integer || anim < 0 || !a || !a->edict || !a->edict->tiki || !nm) {
        return anim;
    }
    n = strlen(nm);
    if (n < 12 || Q_stricmp(nm + n - 12, "_run_forward")) {
        return anim;
    }
    for (k = 0; k < 4; k++) {
        v[k] = gi.Anim_NumForName(a->edict->tiki, va("ea_lo_runvar%d", k + 1));
        if (v[k] < 0) {
            return anim;
        }
    }
    e = a->entnum;
    if (e < 0 || e >= MAX_GENTITIES) {
        return anim;
    }
    if (s_coopRunVarBase[e] == anim + 1 && level.inttime - s_coopRunVarTime[e] <= 500) {
        s_coopRunVarTime[e] = level.inttime;
        return s_coopRunVarAnim[e];
    }
    r    = random();
    pick = anim;
    if (r < 0.1f) {
        k = (int)(r * 10.0f * 4.0f) + 1;
        if (k > 4) {
            k = 4;
        }
        pick = v[k - 1];
    }
    s_coopRunVarBase[e] = anim + 1;
    s_coopRunVarAnim[e] = pick;
    s_coopRunVarTime[e] = level.inttime;
    if (gi.Cvar_Get("coop_eaRunVarLog", "0", 0)->integer) {
        gi.Printf("^~^~^ EARUNVAR %d %s -> %s\n", e, nm, gi.Anim_NameForNum(a->edict->tiki, pick));
    }
    return pick;
}

/*
===============
Actor::EventSetAnim

Set animation event.
===============
*/
void Actor::EventSetAnim(Event *ev)
{
    const_str name   = 0;
    float     weight = 1;
    int       slot   = 0;
    int       anim;
    const_str flagVal;
    qboolean  flagged = false;

    switch (ev->NumArgs()) {
    case 4:
        flagVal = ev->GetConstString(4);
        flagged = true;
        if (flagVal != STRING_FLAGGED) {
            ScriptError("unknown keyword '%s', expected 'flagged'", Director.GetString(flagVal).c_str());
        }
    case 3:
        weight = ev->GetFloat(3);
        if (weight < 0) {
            ScriptError("Negative anim weight not allowed");
        }

        if (!weight) {
            return;
        }
    case 2:
        slot = ev->GetInteger(2);
        if (slot > 2) {
            ScriptError("Bad animation slot, only 0 and 1 supported");
        }
    case 1:
        name = ev->GetConstString(1);
        anim = gi.Anim_NumForName(edict->tiki, Director.GetString(name).c_str());
        if (anim == -1) {
            UnknownAnim(Director.GetString(name).c_str(), edict->tiki);
        }
        anim = G_CoopRunVariant(this, Director.GetString(name).c_str(), anim); // HZM coop [eafull] EA FIDELITY C308
        break;
    default:
        ScriptError("bad number of arguments");
        break;
    }

    if (!slot) {
        flagged = true;
    }

    if (flagged) {
        parm.motionfail = true;
    }

    if (!m_bLevelMotionAnim) {
        if (slot) {
            m_weightType[GetMotionSlot(slot)] = 0;
        } else {
            ChangeMotionAnim();
            m_bMotionAnimSet = true;
        }

        StartMotionAnimSlot(slot, anim, weight);
        if (flagged) {
            m_iMotionSlot   = GetMotionSlot(slot);
            parm.motionfail = false;
        }
    }
}

/*
===============
Actor::EventEndActionAnim

End action animation.
===============
*/
void Actor::EventEndActionAnim(Event *ev)
{
    parm.upperfail = true;
    if (!m_bLevelActionAnim) {
        ChangeActionAnim();
        parm.upperfail = false;
    }
}

/*
===============
Actor::EventSetMotionAnim

Set motion animation.
===============
*/
void Actor::EventSetMotionAnim(Event *ev)
{
    int       anim;
    const_str name;

    if (ev->NumArgs() != 1) {
        ScriptError("bad number of arguments");
    }

    name = ev->GetConstString(1);
    anim = gi.Anim_NumForName(edict->tiki, Director.GetString(name));

    if (anim == -1) {
        UnknownAnim(Director.GetString(name), edict->tiki);
    }

    parm.motionfail = true;

    if (!m_bLevelMotionAnim) {
        ChangeMotionAnim();

        // start the animation
        m_bMotionAnimSet = true;
        StartMotionAnimSlot(0, anim, 2.0);
        // set the slot
        m_iMotionSlot = GetMotionSlot(0);

        parm.motionfail = false;
    }
}

/*
===============
Actor::EventSetAimMotionAnim

Set aim motion animation.
===============
*/
void Actor::EventSetAimMotionAnim(Event *ev)
{
    const_str name;
    int       anim_crouch, anim_stand, anim_high;

    if (ev->NumArgs() != 3) {
        ScriptError("bad number of arguments");
    }

    name        = ev->GetConstString(1);
    anim_crouch = gi.Anim_NumForName(edict->tiki, Director.GetString(name));
    if (anim_crouch == -1) {
        UnknownAnim(Director.GetString(name), edict->tiki);
    }

    name       = ev->GetConstString(2);
    anim_stand = gi.Anim_NumForName(edict->tiki, Director.GetString(name));
    if (anim_stand == -1) {
        UnknownAnim(Director.GetString(name), edict->tiki);
    }

    name      = ev->GetConstString(3);
    anim_high = gi.Anim_NumForName(edict->tiki, Director.GetString(name));
    if (anim_high == -1) {
        UnknownAnim(Director.GetString(name), edict->tiki);
    }

    parm.motionfail = true;

    if (!m_bLevelMotionAnim) {
        ChangeMotionAnim();

        m_bMotionAnimSet = true;
        UpdateAimMotion();

        StartAimMotionAnimSlot(0, anim_crouch);
        StartAimMotionAnimSlot(1, anim_stand);
        StartAimMotionAnimSlot(2, anim_high);

        m_iMotionSlot   = GetMotionSlot(1);
        parm.motionfail = false;
    }
}

/*
===============
Actor::EventSetActionAnim

Set action animation.
===============
*/
void Actor::EventSetActionAnim(Event *ev)
{
    const_str name;
    int       anim_forward, anim_up, anim_down;
    str       derivedName;

    if (ev->NumArgs() != 3) {
        ScriptError("bad number of arguments");
    }

    name             = ev->GetConstString(1);
    m_fAimLimit_down = ev->GetFloat(2);
    if (m_fAimLimit_down >= 0) {
        m_fAimLimit_down = -0.001f;
        ScriptError("Positive lower_limit not allowed");
    }

    m_fAimLimit_up = ev->GetFloat(3);
    if (m_fAimLimit_up <= 0) {
        m_fAimLimit_up = 0.001f;
        ScriptError("Negative upper_limit not allowed");
    }

    anim_forward = gi.Anim_NumForName(edict->tiki, Director.GetString(name));
    if (anim_forward == -1) {
        UnknownAnim(Director.GetString(name), edict->tiki);
    }

    derivedName = Director.GetString(name) + "_up";
    anim_up     = gi.Anim_NumForName(edict->tiki, derivedName);
    if (anim_up == -1) {
        UnknownAnim(derivedName, edict->tiki);
    }

    derivedName = Director.GetString(name) + "_down";
    anim_down   = gi.Anim_NumForName(edict->tiki, derivedName);
    if (anim_down == -1) {
        UnknownAnim(derivedName, edict->tiki);
    }

    parm.upperfail = true;
    if (!m_bLevelActionAnim) {
        ChangeActionAnim();
        m_bAimAnimSet    = true;
        m_bActionAnimSet = true;
        UpdateAim();

        StartAimAnimSlot(0, anim_up);
        StartAimAnimSlot(1, anim_forward);
        StartAimAnimSlot(2, anim_down);
        m_iActionSlot  = GetActionSlot(0);
        parm.upperfail = false;
    }
}

/*
===============
Actor::EventUpperAnim

Set upper body.
===============
*/
void Actor::EventUpperAnim(Event *ev)
{
    int       anim;
    const_str name;

    if (ev->NumArgs()) {
        if (ev->NumArgs() != 1) {
            ScriptError("bad number of arguments");
        }

        name = ev->GetConstString(1);
        anim = gi.Anim_NumForName(edict->tiki, Director.GetString(name));
        if (anim == -1) {
            UnknownAnim(Director.GetString(name), edict->tiki);
        }

        m_csUpperAnim = name;
    } else if (m_bLevelActionAnim) {
        AnimFinished(m_iActionSlot, true);
    }
}

/*
===============
Actor::EventSetUpperAnim

Set upper body animation.
===============
*/
void Actor::EventSetUpperAnim(Event *ev)
{
    int       anim;
    const_str name;

    if (ev->NumArgs() != 1) {
        ScriptError("bad number of arguments");
    }

    name = ev->GetConstString(1);
    anim = gi.Anim_NumForName(edict->tiki, Director.GetString(name));
    if (anim == -1) {
        UnknownAnim(Director.GetString(name), edict->tiki);
    }

    parm.upperfail = true;

    if (!m_bLevelActionAnim) {
        ChangeActionAnim();
        m_bActionAnimSet = true;

        StartActionAnimSlot(anim);
        m_iActionSlot = GetActionSlot(0);

        parm.upperfail = false;
    }
}

/*
===============
Actor::SoundSayAnim

Returns true if animation not found.
===============
*/
/*
===============
[user 2026-08-14, bug-1807] Report each missing say-anim ONCE per (alias, model) pair.

"Couldn't find animation X - trying sound alias instead" describes the DESIGNED fallback, not a
failure: an alias with no matching dialogue animation is played as pure sound, correctly. But the
message was an unconditional Com_Printf on that normal path, so a single frequently-said alias
buried the log - one observed session logged 397 copies of den_alarm_12a across four German models
while everything worked exactly as intended.

Deliberately NOT solved by demoting this to Com_DPrintf: this project runs `developer 1`
permanently (build mode reports placements through println, which developer gates), so gating it
would have hidden nothing. Deduping keeps the whole diagnostic value - a typo'd alias still
announces itself the first time - while costing one line per genuinely distinct problem.

Bounded and allocation-free: the table caps out and then goes quiet rather than growing or
resuming the flood.
===============
*/
static bool Actor_SayAnimWarnOnce(const char *alias, const char *model)
{
    enum { MAX_SEEN = 64 };
    static str seen[MAX_SEEN];
    static int nSeen = 0;

    str key = str(alias) + "@" + model;

    for (int i = 0; i < nSeen; i++) {
        if (seen[i] == key) {
            return false;
        }
    }

    if (nSeen >= MAX_SEEN) {
        return false; // 64 distinct pairs is already a report, not a diagnostic - stay quiet
    }

    seen[nSeen++] = key;
    return true;
}

bool Actor::SoundSayAnim(const_str name, byte bLevelSayAnim)
{
    if (gi.Anim_NumForName(edict->tiki, Director.GetString(name).c_str()) != -1) {
        return false;
    }

    ChangeSayAnim();
    m_bSayAnimSet   = true;
    m_bLevelSayAnim = bLevelSayAnim;
    m_iSaySlot      = -2;

    if (Actor_SayAnimWarnOnce(Director.GetString(name).c_str(), edict->tiki->a->name)) {
        Com_Printf(
            "Couldn't find animation '%s' in '%s' - trying sound alias instead.\n",
            Director.GetString(name).c_str(),
            edict->tiki->a->name
        );
    }

    Sound(Director.GetString(name), CHAN_AUTO, 0, 0, NULL, 0, 0, 1, 1, -1);

    return true;
}

/*
===============
Actor::EventIdleSayAnim

Play idle say dialogue.
===============
*/
void Actor::EventIdleSayAnim(Event *ev)
{
    const_str name;

    if (!ev->NumArgs() && m_bLevelSayAnim == 1) {
        AnimFinished(m_iSaySlot, true);
        return;
    }

    if (ev->NumArgs() != 1) {
        ScriptError("bad number of arguments");
    }

    name = ev->GetConstString(1);

    if (m_ThinkState == THINKSTATE_KILLED || m_ThinkState == THINKSTATE_PAIN || m_ThinkState == THINKSTATE_ATTACK
        || m_ThinkState == THINKSTATE_GRENADE || !SoundSayAnim(name, 1)) {
        m_csSayAnim         = name;
        m_bNextLevelSayAnim = 1;
    }
}

/*
===============
Actor::EventSayAnim

Play idle dialogue.
===============
*/
void Actor::EventSayAnim(Event *ev)
{
    const_str name;

    if (!ev->NumArgs() && m_bLevelSayAnim) {
        AnimFinished(m_iSaySlot, true);
        return;
    }

    if (ev->NumArgs() != 1) {
        ScriptError("bad number of arguments");
    }

    name = ev->GetConstString(1);

    if (m_ThinkState == THINKSTATE_KILLED || m_ThinkState == THINKSTATE_PAIN || !SoundSayAnim(name, 2)) {
        m_csSayAnim         = name;
        m_bNextLevelSayAnim = 2;
    }
}

/*
===============
Actor::EventSetSayAnim

Set say animation.
===============
*/
void Actor::EventSetSayAnim(Event *ev)
{
    int       anim;
    int       animflags;
    const_str name;

    if (ev->NumArgs() != 1) {
        ScriptError("bad number of arguments");
    }

    if (m_bLevelSayAnim) {
        return;
    }

    name         = ev->GetConstString(1);
    parm.sayfail = true;
    anim         = gi.Anim_NumForName(edict->tiki, Director.GetString(name));

    if (anim == -1) {
        ChangeSayAnim();
        m_bSayAnimSet = true;
        m_iSaySlot    = -2;

        // [user 2026-08-14, bug-1807] once per (alias, model) - see Actor_SayAnimWarnOnce above
        if (Actor_SayAnimWarnOnce(Director.GetString(name).c_str(), edict->tiki->a->name)) {
            Com_Printf(
                "Couldn't find animation '%s' in '%s' - trying sound alias instead.\n",
                Director.GetString(name).c_str(),
                edict->tiki->a->name
            );
        }
        Sound(Director.GetString(name), CHAN_AUTO, 0, 0, NULL, 0, 0, true, true);
        return;
    }

    animflags = gi.Anim_FlagsSkel(edict->tiki, anim);
    if (animflags & TAF_HASUPPER) {
        if (m_bLevelActionAnim) {
            if (!m_bSayAnimSet) {
                m_iSaySlot = m_iActionSlot;
            }
            return;
        }

        if (flags & TAF_HASDELTA) {
            if (m_bLevelMotionAnim) {
                if (!m_bSayAnimSet) {
                    m_iSaySlot = m_iMotionSlot;
                }
                return;
            }

            ChangeActionAnim();
            ChangeMotionAnim();
            StartMotionAnimSlot(0, anim, 1.0);

            m_iMotionSlot = m_iActionSlot = GetMotionSlot(0);
        } else {
            ChangeActionAnim();
            m_bActionAnimSet = true;
            StartActionAnimSlot(anim);
            m_iActionSlot = GetActionSlot(0);
        }

        ChangeSayAnim();
        m_bSayAnimSet = true;
        m_iSaySlot    = m_iActionSlot;
    } else {
        ChangeSayAnim();
        m_bSayAnimSet = true;
        StartSayAnimSlot(anim);
        m_iSaySlot = GetSaySlot();
    }

    parm.sayfail = false;
}

/*
===============
Actor::ChangeAnim

Change current animation.
===============
*/

void Actor::ChangeAnim(void)
{
    if (m_pAnimThread) {
        if (g_scripttrace->integer && m_pAnimThread->CanScriptTracePrint()) {
            Com_Printf("--- Change Anim\n");
        }

        m_pAnimThread->AbortRegistration(STRING_EMPTY, this);
        delete m_pAnimThread->GetScriptClass();
        // The animation thread must be deleted afterwards
        assert(!m_pAnimThread);
    }

    switch (m_ThinkState) {
    case THINKSTATE_PAIN:
    case THINKSTATE_KILLED:
        if (m_bMotionAnimSet) {
            AnimFinished(m_iMotionSlot, true);
        }
        if (m_bActionAnimSet) {
            AnimFinished(m_iActionSlot, true);
        }
        if (m_bSayAnimSet) {
            AnimFinished(m_iSaySlot, true);
        }
        break;
    case THINKSTATE_ATTACK:
    case THINKSTATE_GRENADE:
        if (m_bMotionAnimSet) {
            AnimFinished(m_iMotionSlot, true);
        }
        if (m_bActionAnimSet) {
            AnimFinished(m_iActionSlot, true);
        }
        if (m_bSayAnimSet && m_bLevelSayAnim != 2) {
            AnimFinished(m_iSaySlot, true);
        }
        break;
    default:
        if (m_bMotionAnimSet && m_bLevelMotionAnim == 0) {
            AnimFinished(m_iMotionSlot, true);
        }
        if (m_bActionAnimSet && m_bLevelActionAnim == 0) {
            AnimFinished(m_iActionSlot, true);
        }
        if (m_bSayAnimSet && m_bLevelSayAnim == 0) {
            AnimFinished(m_iSaySlot, true);
        }
        break;
    }

    m_fCrossblendTime = 0.5f;
    m_pAnimThread     = m_Anim.Create(this);
    if (m_pAnimThread) {
        if (g_scripttrace->integer && m_pAnimThread->CanScriptTracePrint()) {
            Com_Printf("+++ Change Anim\n");
        }

        m_pAnimThread->Register(STRING_EMPTY, this);
        m_pAnimThread->StartTiming();
    }
}

/*
===============
Actor::UpdateSayAnim

Update say animation.
===============
*/
void Actor::UpdateSayAnim(void)
{
    int anim;
    int animflags;

    if (m_ThinkState == THINKSTATE_KILLED || m_ThinkState == THINKSTATE_PAIN) {
        if (!m_bSayAnimSet) {
            Unregister(STRING_SAYDONE);
        }
        return;
    }

    anim = gi.Anim_NumForName(edict->tiki, Director.GetString(m_csSayAnim));
    if (anim == -1) {
        return;
    }

    animflags = gi.Anim_FlagsSkel(edict->tiki, anim);
    if (animflags & TAF_HASUPPER) {
        if (m_ThinkState == THINKSTATE_ATTACK || m_ThinkState == THINKSTATE_GRENADE) {
            if (!m_bSayAnimSet) {
                Unregister(STRING_SAYDONE);
            }
            return;
        }

        ChangeActionAnim();

        if (animflags & TAF_HASDELTA) {
            ChangeMotionAnim();
            StartMotionAnimSlot(0, anim, 1.0);

            m_bLevelActionAnim = true;
            m_bLevelMotionAnim = true;
            m_iMotionSlot = m_iActionSlot = GetMotionSlot(0);
        } else {
            m_bActionAnimSet = true;
            StartActionAnimSlot(anim);
            m_bLevelActionAnim = true;
            m_iActionSlot      = GetActionSlot(0);
        }

        ChangeSayAnim();
        m_bSayAnimSet       = true;
        m_bLevelSayAnim     = m_bNextLevelSayAnim;
        m_bNextLevelSayAnim = false;
        m_iSaySlot          = m_iActionSlot;
    } else if (m_bNextLevelSayAnim != 2 && (m_ThinkState == THINKSTATE_ATTACK || m_ThinkState == THINKSTATE_GRENADE)) {
        if (!m_bSayAnimSet) {
            Unregister(STRING_SAYDONE);
        }
    } else {
        ChangeSayAnim();

        m_bSayAnimSet = true;
        StartSayAnimSlot(anim);

        m_bLevelSayAnim     = m_bNextLevelSayAnim;
        m_bNextLevelSayAnim = 0;
        m_iSaySlot          = GetSaySlot();
        return;
    }
}

/*
===============
Actor::UpdateUpperAnim

Update upper animation.
===============
*/
void Actor::UpdateUpperAnim(void)
{
    int anim;

    anim = gi.Anim_NumForName(edict->tiki, Director.GetString(m_csUpperAnim).c_str());
    if (anim == -1) {
        return;
    }

    if (m_ThinkState == THINKSTATE_ATTACK || m_ThinkState == THINKSTATE_GRENADE || m_ThinkState == THINKSTATE_KILLED
        || m_ThinkState == THINKSTATE_PAIN) {
        if (!m_bActionAnimSet) {
            Unregister(STRING_UPPERANIMDONE);
        }

        return;
    }

    gi.Anim_FlagsSkel(edict->tiki, anim);

    ChangeActionAnim();

    m_bActionAnimSet = true;
    StartActionAnimSlot(anim);
    m_bLevelActionAnim = true;
    m_iActionSlot      = GetActionSlot(0);
}

/*
===============
Actor::UpdateAnim

Update animation.
===============
*/
void Actor::UpdateAnim(void)
{
    float time;
    float total_weight;
    float fAnimTime;
    float fAnimWeight;

    m_bAnimating = true;
    UpdateAim();

    if (UpdateSelectedAnimation()) {
        ChangeAnim();
    }

    Director.Unpause();
    Director.Pause();

    if (m_csSayAnim != STRING_EMPTY) {
        UpdateSayAnim();
        m_csSayAnim = STRING_EMPTY;
    }

    if (m_csUpperAnim != STRING_EMPTY) {
        UpdateUpperAnim();
        m_csUpperAnim = STRING_EMPTY;
    }

    if (!m_bSayAnimSet && !m_bIsAnimal) {
        UpdateEmotion();
    }

    for (int slot = 0; slot < MAX_FRAMEINFOS - 2; slot++) {
        if (!((m_bUpdateAnimDoneFlags >> slot) & 1)) {
            UpdateAnimSlot(slot);
        }
    }

    time         = 0;
    total_weight = 0;

    for (int slot = 0; slot < MAX_FRAMEINFOS - 2; slot++) {
        if (m_weightType[slot] != ANIM_WEIGHT_MOTION && m_weightType[slot] != ANIM_WEIGHT_CROSSBLEND_2) {
            UseSyncTime(slot, 0);
            continue;
        }

        if (!IsRepeatType(slot)) {
            UseSyncTime(slot, 0);
            continue;
        }

        UseSyncTime(slot, 1);
        fAnimTime   = AnimTime(slot);
        fAnimWeight = GetWeight(slot);
        time += fAnimTime * fAnimWeight;

        if (!isfinite(time)) {
            Com_Printf(
                "ent %i, targetname '%s', anim '%s', slot %i, fAnimTime %f, fAnimWeight %f\n",
                entnum,
                targetname.c_str(),
                AnimName(slot),
                slot,
                fAnimTime,
                fAnimWeight
            );
        }
        total_weight += fAnimWeight;
    }

    if (total_weight != 0) {
        float rate;

        rate = time / total_weight;

        if (g_target_game > target_game_e::TG_MOH) {
            //
            // Added in 2.0
            //  Slightly decrease the animation rate for non-german actors
            //
            if (m_Team != TEAM_GERMAN) {
                rate /= 1.45f;
            }
        }

        SetSyncRate(rate / m_fRunAnimRate);
    }

    PostAnimate();
}

/*
===============
Actor::Think

Think function for actor.
Calls think function related to the current thinkstate.
===============
*/
void Actor::Think(void)
{
    int iNewCurrentHistory;

    // HZM [bug-13985] test aid, first of all: for men whose AI is off as well
    static cvar_t *coop_actorSolidDebug = NULL;
    if (!coop_actorSolidDebug) {
        coop_actorSolidDebug = gi.Cvar_Get("coop_actorSolidDebug", "0", 0);
    }
    if (coop_actorSolidDebug->integer) {
        CoopSolidWatch();
    }

    if (!g_ai->integer) {
        // AI is disabled
        return;
    }

    if (!m_bDoAI) {
        return;
    }

    if (!edict->tiki) {
        return;
    }

    m_bAnimating = false;

    TryDropBloodTrail(); // HZM coop - wounded AI leave ground blood trails as they move
    CoopAuditScriptHolster(); // HZM coop - bug-3052: a script holster holds until a script re-arms him
    CoopAuditHeldWeapon(); // HZM coop - bug-2546: an active weapon must actually be in his hand
    CoopFaceUpdate(); // HZM coop [flface] the face layer cross-fade (slots 14 / 15)

    // HZM coop bug-949: inside a coop_clipStripZones box, actors ignore MONSTERCLIP so
    // AI (paratroopers, reinforcements) stop grinding on the same invisible SP-boundary
    // clip webs the players were freed from (common/clip carries PLAYERCLIP|MONSTERCLIP).
    // Re-derived every think so leaving a zone restores stock clipping.
    if (CoopClipStripZoneContains(origin)) {
        edict->clipmask = MASK_MONSTERSOLID & ~CONTENTS_MONSTERCLIP;
    } else {
        edict->clipmask = MASK_MONSTERSOLID;
    }

    Director.Pause();

    iNewCurrentHistory = level.inttime / 125 % 4;
    if (m_iCurrentHistory != iNewCurrentHistory) {
        m_iCurrentHistory = iNewCurrentHistory;

        if (iNewCurrentHistory >= 1) {
            VectorCopy2D(origin, m_vOriginHistory[iNewCurrentHistory - 1]);
        } else {
            VectorCopy2D(origin, m_vOriginHistory[3]);
        }
    }

    if (m_bNoPlayerCollision) {
        // HZM coop [bug-11698]: client 0 can leave (a crash, a timeout) while this actor is still non-solid round him -
        // on a dedicated server slot 0 is just the first player who joined. IsTouching(NULL) dereferenced it; with
        // nobody there is no one to get stuck in, so go solid again. [bug-14044] any player, not only client 0
        if (!CoopTouchesPlayer()) {
            Com_Printf("(entnum %d, radnum %d) is going solid after not getting stuck in the player\n", entnum, radnum);
            setSolidType(SOLID_BBOX);
            m_bNoPlayerCollision = false;
        }
    }

    m_eNextAnimMode = -1;
    FixAIParameters();
    UpdateEnableEnemy();

    if (m_pTetherEnt) {
        m_vHome = m_pTetherEnt->origin;
    }

    parm.movefail = false;
    if (m_bBecomeRunner && m_ThinkMap[THINKSTATE_IDLE] != THINK_RUNNER && m_ThinkMap[THINKSTATE_IDLE] != THINK_PATROL) {
        parm.movefail = true;
    }

    if (m_bDirtyThinkState) {
        m_bDirtyThinkState = false;
        ThinkStateTransitions();
    }

    GlobalFuncs_t *Think = &GlobalFuncs[m_Think[m_ThinkLevel]];

    if (Think->ThinkState) {
        (this->*Think->ThinkState)();
    }

    m_bNeedReload        = false;
    mbBreakSpecialAttack = false;

    Director.Unpause();
}

/*
===============
Actor::CheckUnregister

Notify scripts when the actor has:
- Finished moving
- Has a new enemy
- And/or if the enemy is visible
===============
*/
// [user 08-08] bug-1591 - LD ERROR gate. These are LEVEL-DESIGN diagnostics (leash/mindist/
// maxdist vs fog, weaponless attack) aimed at whoever authors a map, and they fire PER ACTOR:
// on a foggy map with a full garrison that is 200+ console lines in front of a player, every
// session, because this project runs developer 1 permanently. Keep the diagnostic, put it
// behind a switch: coop_ldDebug 1 to get it back.
static qboolean Actor_LDDebug(void)
{
    static cvar_t *pLD = NULL;
    if (!pLD) {
        pLD = gi.Cvar_Get("coop_ldDebug", "0", 0);
    }
    return pLD && pLD->integer ? qtrue : qfalse;
}

void Actor::CheckUnregister(void)
{
    m_bBecomeRunner = false;

    if (parm.movefail) {
        parm.movedone = false;
        Unregister(STRING_MOVEDONE);
    }

    if (m_Enemy) {
        Unregister(STRING_HASENEMY);
    }

    if (m_bEnemyVisible) {
        Unregister(STRING_VISIBLE);
    }
}

/*
===============
Actor::CoopUpdateDiscHold

HZM coop [sofix 2026-12-23] bug-14004: a disc soldier's gun is pinned to his hand while a disc clip ("fl_...") moves his
arms, and rides tag_weapon_right while a stock clip does. The change waits for the middle of the cross-blend.
coop_flHoldSwap 0 = the pinned gun in every clip.
===============
*/
void Actor::CoopUpdateDiscHold(void)
{
    static cvar_t *pSwap = gi.Cvar_Get("coop_flHoldSwap", "1", 0);
    Weapon        *weap  = GetActiveWeapon(WEAPON_MAIN);
    int            slot  = m_iMotionSlot;
    bool           bDisc;

    if (!weap || !weap->CoopHasDiscHold()) {
        return;
    }

    if (m_iActionSlot >= 0 && edict->s.actionWeight > 0.5f && CurrentAnim(m_iActionSlot) >= 0) {
        slot = m_iActionSlot;
    }
    if (slot < 0 || CurrentAnim(slot) < 0) {
        return;
    }

    bDisc = !pSwap->integer || !Q_stricmpn(AnimName(slot), "fl_", 3);
    if (bDisc != m_bCoopHoldDisc) {
        m_bCoopHoldDisc  = bDisc;
        m_fCoopHoldSince = level.time;
    }
    if (level.time - m_fCoopHoldSince >= 0.07f) {
        weap->CoopDiscHold(bDisc);
    }
}

/*
===============
Actor::PostThink

Called after think is finished.
===============
*/
void Actor::PostThink(bool bDontFaceWall)
{
    CheckUnregister();

    if (bDontFaceWall && (!m_pTurnEntity || m_ThinkState != THINKSTATE_IDLE)) {
        DontFaceWall();
    }

    if (is_paused) {
        return;
    }

    UpdateAngles();
    UpdateAnim();
    CoopUpdateDiscHold(); // HZM coop [sofix 2026-12-23]
    DoMove();
    UpdateBoneControllers();
    UpdateFootsteps();
}

/*
===============
Actor::AnimFinished

===============
*/
void Actor::AnimFinished(int slot, bool stop)
{
    if (stop && slot >= 0) {
        animFlags[slot] |= ANIM_NOACTION;
    }

    if (slot == m_iMotionSlot) {
        if (stop) {
            m_iMotionSlot      = -1;
            m_bLevelMotionAnim = false;
        }

        MPrintf("flagged anim finished slot %d\n", slot);
        Unregister(STRING_FLAGGEDANIMDONE);
    }

    if (slot == m_iActionSlot) {
        if (stop) {
            ChangeActionAnim();
        }

        if (m_csUpperAnim == STRING_EMPTY) {
            MPrintf("upper anim finished slot %d\n", slot);
            Unregister(STRING_UPPERANIMDONE);
        }
    }

    if (slot == m_iSaySlot) {
        if (stop) {
            ChangeSayAnim();
        }

        if (m_csSayAnim == STRING_EMPTY) {
            MPrintf("say anim finished slot %d\n", slot);
            Unregister(STRING_SAYDONE);
        }
    } else if (slot == GetSaySlot() && stop) {
        ChangeSayAnim();
    }
}

/*
===============
Actor::AnimFinished

===============
*/
void Actor::AnimFinished(int slot)
{
    animFlags[slot] &= ~ANIM_FINISHED;
    AnimFinished(slot, !IsRepeatType(slot));
}

/*
===============
Actor::SetThink

Modifies think num of current thinkstate inside m_ThinkMap.
===============
*/
void Actor::SetThink(eThinkState state, eThinkNum think)
{
    // HZM bug-1631: the disguise-slot swap is the one exit End_Disguise* can take without any
    // SetThinkState call (ThinkStateTransitions same-level EndState+BeginState) - and a swap to
    // THINK_DISGUISE_NONE installs NULL Begin/ThinkState functions, freezing the actor mid-anim
    // with thinkstate pinned at DISGUISE. Print who orders it, WITH the script call trace.
    if (state == THINKSTATE_DISGUISE && m_ThinkMap[state] != think) {
        static cvar_t *s_disgDbg2 = NULL;
        if (!s_disgDbg2) {
            s_disgDbg2 = gi.Cvar_Get("g_coopDisgDebug", "0", 0);
        }
        if (s_disgDbg2->integer) {
            Com_Printf(
                "^~^~^ DISG SETTHINK ent=%i tn=%s oldthink=%i newthink=%i curstate=%i\n%s\n",
                entnum,
                targetname.c_str(),
                (int)m_ThinkMap[state],
                (int)think,
                (int)m_ThinkState,
                DumpCallTrace("")
            );
        }
    }

    m_ThinkMap[state] = think;

    if (m_ThinkState == state) {
        m_bDirtyThinkState = true;
    }
}

/*
===============
Actor::SetThink

Set think to idle.
===============
*/
void Actor::SetThinkIdle(eThinkNum think_idle)
{
    eThinkNum think_curious;

    switch (think_idle) {
    case THINK_PATROL:
    case THINK_RUNNER:
        think_curious   = THINK_CURIOUS;
        m_bBecomeRunner = true;
        break;
    case THINK_MACHINEGUNNER:
        think_curious = THINK_MACHINEGUNNER;
        break;
    case THINK_DOG_IDLE:
        think_curious = THINK_DOG_CURIOUS;
        SetThink(THINKSTATE_GRENADE, THINK_DOG_CURIOUS);
        break;
    case THINK_ANIM:
        think_curious = THINK_ANIM_CURIOUS;
        break;
    case THINK_BALCONY_IDLE:
        think_curious = THINK_BALCONY_CURIOUS;
        break;
    default:
        think_curious = THINK_CURIOUS;
        break;
    }

    SetThink(THINKSTATE_IDLE, think_idle);
    SetThink(THINKSTATE_CURIOUS, think_curious);
}

/*
===============
Actor::GetThinkType

Get think for csName.
===============
*/
int Actor::GetThinkType(const_str csName)
{
    int i;

    for (i = 0; i < NUM_THINKS; i++) {
        if (m_csThinkNames[i] == csName) {
            return i;
        }
    }

    ScriptError("unknown think type '%s'", Director.GetString(csName).c_str());
}

/*
===============
Actor::SetThinkState

Set thinkstate.
===============
*/
void Actor::SetThinkState(eThinkState state, eThinkLevel level)
{
    eThinkNum map;

    // HZM dismember (dismember-32): a man dying of a lost limb is owned by coop_mod/dismember.scr::dying's
    // anim_scripted, which only drives the IDLE think. A later hit (attack / curious / pain) would replace that think
    // and stand him back up on the stump with his gun. Only IDLE, VOID and KILLED get through until he is dead.
    if (m_bCoopLimbDying && health > 0 && state != THINKSTATE_VOID && state != THINKSTATE_IDLE
        && state != THINKSTATE_KILLED) {
        if (level != THINKLEVEL_IDLE) {
            return;
        }
        state = THINKSTATE_IDLE;
    }

    // HZM bug-1631: name whatever thinkstate replaces DISGUISE. The m2l2a papers-checker's
    // disguise think ended 50ms into ACCEPT with no alarm hook, no attack and no suspend on
    // record - this prints the actual transition. 0=VOID 1=IDLE 2=PAIN 3=KILLED 4=ATTACK
    // 5=CURIOUS 6=DISGUISE 7=BADPLACE 8=GRENADE 9=NOCLIP.
    {
        static cvar_t *s_disgDbg = NULL;
        if (!s_disgDbg) {
            s_disgDbg = gi.Cvar_Get("g_coopDisgDebug", "0", 0);
        }
        if (s_disgDbg->integer && m_ThinkStates[level] != state
            && (m_ThinkStates[level] == THINKSTATE_DISGUISE || state == THINKSTATE_DISGUISE)) {
            Com_Printf(
                "^~^~^ DISG SETSTATE ent=%i tn=%s lvl=%i old=%i new=%i curlvl=%i\n",
                entnum,
                targetname.c_str(),
                (int)level,
                (int)m_ThinkStates[level],
                (int)state,
                (int)m_ThinkLevel
            );
        }
    }

    if (state == THINKSTATE_ATTACK) {
        m_csIdleMood = STRING_NERVOUS;
        map          = m_ThinkMap[THINKSTATE_ATTACK];

        if (map != THINK_ALARM && map != THINK_WEAPONLESS && map != THINK_DOG_ATTACK && !GetWeapon(WEAPON_MAIN)) {
            if (Actor_LDDebug())
            {
                Com_Printf(
                    "^~^~^ LD ERROR: (entnum %i, radnum %i, targetname '%s'):    forcing weaponless attack state.\n"
                    "^~^~^ Level designers should specify 'type_attack weaponless' for this guy.\n",
                    entnum,
                    radnum,
                    TargetName().c_str()
                );
            }

            SetThink(THINKSTATE_ATTACK, THINK_WEAPONLESS);
        }
    }

    m_ThinkStates[level] = state;

    if (m_ThinkLevel <= level) {
        m_bDirtyThinkState = true;
    }
}

/*
===============
Actor::EndCurrentThinkState

End current think state.
===============
*/
void Actor::EndCurrentThinkState(void)
{
    SetThinkState(THINKSTATE_VOID, m_ThinkLevel);
}

/*
===============
Actor::ClearThinkStates

Clear all thinkstates.
===============
*/
void Actor::ClearThinkStates(void)
{
    for (int i = 0; i < NUM_THINKLEVELS; i++) {
        SetThinkState(THINKSTATE_VOID, (eThinkLevel)i);
    }
}

/*
===============
Actor::EventSetAlarmNode
===============
*/
void Actor::EventSetAlarmNode(Event *ev)
{
    Listener *l = ev->GetListener(1);
    if (l && !l->isSubclassOf(SimpleEntity)) {
        ScriptError("Alarm node must be an entity");
    }

    m_AlarmNode = static_cast<SimpleEntity *>(l);
}

/*
===============
Actor::EventGetAlarmNode
===============
*/
void Actor::EventGetAlarmNode(Event *ev)
{
    ev->AddListener(m_AlarmNode);
}

/*
===============
Actor::EventSetPreAlarmThread
===============
*/
void Actor::EventSetPreAlarmThread(Event *ev)
{
    if (ev->IsFromScript()) {
        m_PreAlarmThread.SetThread(ev->GetValue());
    } else {
        m_PreAlarmThread.Set(ev->GetString(1));
    }
}

/*
===============
Actor::EventSetAlarmThread
===============
*/
void Actor::EventSetAlarmThread(Event *ev)
{
    if (ev->IsFromScript()) {
        m_AlarmThread.SetThread(ev->GetValue());
    } else {
        m_AlarmThread.Set(ev->GetString(1));
    }
}

/*
===============
Actor::EventGetAlarmThread
===============
*/
void Actor::EventGetAlarmThread(Event *ev)
{
    m_AlarmThread.GetScriptValue(&ev->GetValue());
}

/*
===============
Actor::EventSetSoundAwareness
===============
*/
void Actor::EventSetSoundAwareness(Event *ev)
{
    m_fSoundAwareness = ev->GetFloat(1);
}

/*
===============
Actor::EventGetSoundAwareness
===============
*/
void Actor::EventGetSoundAwareness(Event *ev)
{
    ev->AddFloat(m_fSoundAwareness);
}

/*
===============
Actor::EventSetGrenadeAwareness
===============
*/
void Actor::EventSetGrenadeAwareness(Event *ev)
{
    m_fGrenadeAwareness = ev->GetFloat(1);
}

/*
===============
Actor::EventGetGrenadeAwareness
===============
*/
void Actor::EventGetGrenadeAwareness(Event *ev)
{
    ev->AddFloat(m_fGrenadeAwareness);
}

/*
===============
Actor::EventSetTypeIdle
===============
*/
void Actor::EventSetTypeIdle(Event *ev)
{
    bool (*AllowedState)(int state);
    eThinkNum think;

    think        = (eThinkNum)GetThinkType(ev->GetConstString(1));
    AllowedState = Actor::GlobalFuncs[think].IsState;

    if (!AllowedState(THINKSTATE_IDLE)) {
        SetThinkIdle(THINK_IDLE);
        ScriptError("Invalid idle think '%s'", Director.GetString(m_csThinkNames[think]).c_str());
    }

    SetThinkIdle(think);
}

/*
===============
Actor::EventGetTypeIdle
===============
*/
void Actor::EventGetTypeIdle(Event *ev)
{
    ev->AddConstString(m_csThinkNames[m_ThinkMap[THINKSTATE_IDLE]]);
}

/*
===============
Actor::EventSetTypeAttack
===============
*/
/*
===============
Actor::EventCoopRelocateOk   [HZM coop 2026-08-15, bug-1815]

Grant this actor permission to relocate between cover for the next N seconds. Consumed by the
relocation gate in State_Cover_Shoot. A window rather than a boolean so a dropped or delayed script
tick simply lets the permission lapse, instead of leaving an actor permanently allowed (or
permanently pinned) if the granting loop dies.

[HZM coop 2026-08-30] N == 0 is a DENY, not a no-op: it ends any window still running from a
previous tick. Either way the call stamps ownership, because a squad brain that says "hold" is
driving this actor just as much as one that says "move", and the engine has to be able to tell both
from "nobody is bounding this actor at all".
===============
*/
void Actor::EventCoopAttackOrder(Event *ev)
{
    Entity *t    = ev->NumArgs() >= 1 ? ev->GetEntity(1) : NULL;
    float   secs = ev->NumArgs() >= 2 ? ev->GetFloat(2) : 20.0f;
    if (!t || !t->IsSubclassOfSentient() || secs <= 0.0f || t->health <= 0) {
        m_pCoopOrderTarget = NULL;
        m_iCoopOrderUntil  = 0;
        m_iCoopOrderShots  = 0;
        return;
    }
    m_pCoopOrderTarget = t;
    m_iCoopOrderUntil  = level.inttime + (int)(secs * 1000.0f);
    m_iCoopOrderShots  = 0;
    m_PotentialEnemies.ConfirmEnemy(this, static_cast<Sentient *>(t));
}

// HZM coop [squadghost 2026-11-30] see EV_Actor_CoopPathLen. SimpleActor::SetPath's own call (origin, dest, this, no
// max, no leash) into a scratch path, so the man's m_Path, his think and his movement are untouched.
void Actor::EventCoopPathLen(Event *ev)
{
    Vector    dest = ev->GetVector(1);
    ActorPath scratch;

    scratch.SetFallHeight(m_Path.GetFallHeight());
    scratch.FindPath(origin, dest, this, 0.0f, NULL, 0.0f);
    if (!scratch.StartNode()) {
        ev->AddFloat(0.0f);
        return;
    }
    float d = scratch.TotalDist();
    ev->AddFloat(d >= 1.0f ? d : 1.0f);
}

void Actor::EventCoopFixedFire(Event *ev)
{
    m_bCoopFixedFire = ev->NumArgs() >= 1 && ev->GetInteger(1) != 0;
}

void Actor::EventCoopCoverSlide(Event *ev)
{
    Vector d     = ev->GetVector(1);
    float  dist  = ev->GetFloat(2);
    float  speed = ev->GetFloat(3);
    m_fCoopSlideLeft = 0.0f;
    if (!m_bCoopFixedFire || dist <= 0.0f || speed <= 0.0f) {
        return; // only the EA disc soldiers (coop_fixedfire)
    }
    d[2] = 0;
    if (d.normalize() <= 0.0f) {
        return;
    }
    m_vCoopSlideDir[0] = d[0];
    m_vCoopSlideDir[1] = d[1];
    m_fCoopSlideLeft   = dist > 256.0f ? 256.0f : dist;
    m_fCoopSlideSpeed  = speed > 200.0f ? 200.0f : speed;
}

void Actor::EventGetCoopCoverSlide(Event *ev)
{
    ev->AddFloat(m_fCoopSlideLeft);
}

/*
===============
HZM coop [eng102 2026-12-05] the Frontline blast throw (FL FIDELITY AN54 / AN59 / AN60)

The disc (XBE 0x94e60 -> body vt+0xdc 0x55f10) gives a thrown soldier one velocity and SETGRAVITY(1); its body then
falls under 0.005455 m / tick^2 (0x566f1, |vz| clamped at 1.5 m / tick) until a contact whose normal . up > 0.8 (0x67030
posts event 133); a contact with a steeper surface posts 191 (world) / 169 (an object), which only switches his clip.
Here: semi-implicit Euler (velocity first, as 0x566f1) in steps of at most one disc tick, his box traced through the
world and objects (bodies are not in the mask: the disc sends a soldier-soldier contact elsewhere, 0x6714f).
===============
*/
void Actor::CoopAirMove(void)
{
    const float tick = 1.0f / 60.0f;
    const float vmax = 1.5f * 48.0f * 60.0f; // the disc's 1.5 m / tick vertical clamp, in units / s
    int         mask = edict->clipmask & ~(CONTENTS_BODY | CONTENTS_UNKNOWN2 | CONTENTS_NOBOTCLIP);
    float       left = level.frametime;
    Vector      pos  = origin;
    int         guard;

    if (left <= 0.0f) {
        return;
    }
    if (!mask) {
        mask = MASK_DEADSOLID;
    }

    for (guard = 0; left > 0.0001f && m_bCoopAir && guard < 16; guard++) {
        float   dt = left > tick ? tick : left;
        Vector  end;
        trace_t tr;

        left -= dt;
        m_vCoopAirVel[2] -= m_fCoopAirGrav * dt;
        if (m_vCoopAirVel[2] < -vmax) {
            m_vCoopAirVel[2] = -vmax;
        } else if (m_vCoopAirVel[2] > vmax) {
            m_vCoopAirVel[2] = vmax;
        }
        end = pos + m_vCoopAirVel * dt;

        tr = G_Trace(pos, mins, maxs, end, this, mask, qfalse, "Actor::CoopAirMove");
        if (tr.allsolid) {
            // embedded (TRAPS T23: startsolid says where he IS): no move can be trusted - end the flight here
            m_bCoopAir      = false;
            m_iCoopAirState = 3;
            Com_Printf("^~^~^ COOPAIR %d allsolid at %.0f %.0f %.0f - landed in place\n", entnum, pos[0], pos[1], pos[2]);
            break;
        }
        pos = tr.endpos;
        if (tr.fraction >= 1.0f) {
            continue;
        }
        if (tr.plane.normal[2] > 0.8f) {
            // the disc's event 133: a floor under him
            m_bCoopAir      = false;
            m_iCoopAirState = 3;
            m_vCoopAirVel   = vec_zero;
            break;
        }
        // a wall or an object (events 191 / 169): the first one switches his clip; he slides along it
        if (m_iCoopAirState == 1) {
            m_iCoopAirState = 2;
        }
        {
            float  into = DotProduct(m_vCoopAirVel, tr.plane.normal);
            Vector n(tr.plane.normal);
            if (into < 0.0f) {
                m_vCoopAirVel -= n * into;
            }
        }
    }

    if (m_bCoopAir && level.time - m_fCoopAirStart > 4.0f) {
        // no floor in 4 s (a void below him): stop where he is
        m_bCoopAir      = false;
        m_iCoopAirState = 3;
        Com_Printf("^~^~^ COOPAIR %d no floor in 4 s at %.0f %.0f %.0f\n", entnum, pos[0], pos[1], pos[2]);
    }

    SafeSetOrigin(pos);
    // the flight is carried here alone: a non-zero velocity is also integrated (horizontally) by another mover between
    // frames - the first run flew twice as far as the disc throw (bug log eng102)
    velocity = vec_zero;
    {
        static cvar_t *pLog = NULL;
        if (!pLog) {
            pLog = gi.Cvar_Get("coop_flBlastLog", "0", 0);
        }
        if (pLog && pLog->integer) {
            Com_Printf(
                "^~^~^ COOPAIR %d t %.3f ft %.3f st %d pos %.0f %.0f %.0f vel %.0f %.0f %.0f\n", entnum, level.time,
                level.frametime, m_iCoopAirState, pos[0], pos[1], pos[2], m_vCoopAirVel[0], m_vCoopAirVel[1],
                m_vCoopAirVel[2]
            );
        }
    }
    if (!m_bCoopAir) {
        groundentity = NULL;
    }
}

void Actor::EventCoopAirLaunch(Event *ev)
{
    cvar_t *pOn = gi.Cvar_Get("coop_flBlastThrow", "1", 0);
    Vector  v   = ev->GetVector(1);
    float   g   = ev->NumArgs() >= 2 ? ev->GetFloat(2) : sv_gravity->value;

    if (!pOn || !pOn->integer) {
        m_bCoopAir      = false;
        m_iCoopAirState = 0;
        return;
    }
    if (g <= 0.0f) {
        g = sv_gravity->value;
    }
    m_bCoopAir      = true;
    m_iCoopAirState = 1;
    m_vCoopAirVel   = v;
    m_fCoopAirGrav  = g;
    m_fCoopAirStart = level.time;
    m_bDoPhysics    = true;
    groundentity    = NULL;
}

void Actor::EventCoopAirStop(Event *ev)
{
    if (m_bCoopAir || m_iCoopAirState) {
        m_iCoopAirState = 3;
    }
    m_bCoopAir    = false;
    m_vCoopAirVel = vec_zero;
}

void Actor::EventGetCoopAirState(Event *ev)
{
    ev->AddInteger(m_iCoopAirState);
}

// HZM coop [flfull 2026-12-05]: the FL disc soldier's run to a grenade (anim/fl_walk.scr::grenclip, FL FIDELITY AN210)
// needs to know he is running TO it (throw / kick / martyr acquire) and where it lies
void Actor::EventGetCoopGrenState(Event *ev)
{
    if (m_ThinkState != THINKSTATE_GRENADE) {
        ev->AddInteger(-1);
        return;
    }
    ev->AddInteger((int)m_eGrenadeState);
}

void Actor::EventGetCoopGrenPos(Event *ev)
{
    if (m_ThinkState != THINKSTATE_GRENADE) {
        ev->AddVector(vec_zero);
        return;
    }
    ev->AddVector(m_vGrenadePos);
}

void Actor::EventCoopEaBurst(Event *ev)
{
    int   n = ev->NumArgs() >= 1 ? ev->GetInteger(1) : 0;
    float t = ev->NumArgs() >= 2 ? ev->GetFloat(2) : 0.0f;
    if (!m_bCoopFixedFire || n <= 0 || t < 0.03f || t > 2.0f) {
        m_iCoopAiBurstOv = 0;
        m_fCoopAiDelayOv = 0.0f;
        return;
    }
    m_iCoopAiBurstOv = n > 16 ? 16 : n;
    m_fCoopAiDelayOv = t;
}

void Actor::EventCoopDiscGrenade(Event *ev)
{
    m_bCoopGrenLeftHand = ev->NumArgs() >= 1 && ev->GetInteger(1) != 0;
    m_bCoopStraightKick = ev->NumArgs() >= 2 && ev->GetInteger(2) != 0;
}

void Actor::EventCoopFlStop(Event *ev)
{
    m_fCoopStopDist = ev->NumArgs() >= 1 ? ev->GetFloat(1) : 0.0f;
    m_fCoopStopTime = ev->NumArgs() >= 2 ? ev->GetFloat(2) : 0.0f;
    if (m_fCoopStopDist <= 0.0f || m_fCoopStopTime <= 0.0f) {
        m_fCoopStopDist = m_fCoopStopTime = 0.0f;
    }
    // [animgaps-8] on his walk set: an ended start clip blending out adds no weight (animate.cpp, the start dip)
    m_bCoopNoEndedWeight = m_fCoopStopDist > 0.0f;
}

// HZM coop [flfull 2026-12-06] TEST ONLY: the hit-shape check (FL FIDELITY AN212) without a client's aim or spread
void Actor::EventCoopDevShot(Event *ev)
{
    if (!developer->integer) {
        ev->AddInteger(-4);
        return;
    }
    Vector  start = ev->GetVector(1);
    Vector  end   = ev->GetVector(2);
    trace_t tr    = G_Trace(start, vec_zero, vec_zero, end, NULL, MASK_SHOT_TRIG, false, "CoopDevShot", true);
    int     r     = -4;
    if (tr.fraction < 1.0f && tr.entityNum == entnum) {
        r = tr.location;
    } else if (tr.fraction < 1.0f) {
        r = -3;
    }
    gi.Printf("^~^~^ COOPDEVSHOT ent %d result %d frac %.3f hit %d loc %d %s %s\n", entnum, r, tr.fraction, tr.entityNum, tr.location,
              tr.ent && tr.ent->entity ? tr.ent->entity->getClassname() : "-",
              tr.ent && tr.ent->entity ? tr.ent->entity->model.c_str() : "-");
    ev->AddInteger(r);
}

void Actor::EventCoopDevGrenade(Event *ev)
{
    if (!developer->integer) {
        return;
    }
    Vector pos = ev->GetVector(1) + Vector(0, 0, 8);
    str    strGrenade = m_Team == TEAM_GERMAN ? "models/projectiles/steilhandgranate_ai.tik"
                                              : "models/projectiles/M2FGrenade_ai.tik";
    Projectile *proj = ProjectileAttack(pos, Vector(0, 0, -1), this, strGrenade, 0, 20);
    if (proj) {
        // a 4 s fuse, as a thrown one has by the time it lies still (the low launch speed gave a ~1 s one)
        proj->CancelEventsOfType(EV_Projectile_Explode);
        proj->PostEvent(EV_Projectile_Explode, 4.0f);
    }
    gi.Printf("^~^~^ EADEVGREN ent %d at (%.0f %.0f %.0f)\n", entnum, pos.x, pos.y, pos.z);
}

void Actor::EventGetCoopOrderState(Event *ev)
{
    ev->AddInteger(m_iCoopOrderShots);
}

void Actor::EventCoopRelocateOk(Event *ev)
{
    float secs = ev->GetFloat(1);
    if (secs < 0.0f) { secs = 0.0f; }
    m_iCoopReloAllow = level.inttime + (int)(secs * 1000.0f);
    /* 5000 ms is ~3 aisquad ticks (it runs `wait 1.7`), so a hitched or skipped tick does not unpin
       anybody, but a brain that stops walking this actor - or dies - releases him within 5 s. */
    m_iCoopBoundOwnedUntil = level.inttime + 5000;
}

void Actor::EventSetTypeAttack(Event *ev)
{
    bool (*AllowedState)(int state);
    eThinkNum think;

    think        = (eThinkNum)GetThinkType(ev->GetConstString(1));
    AllowedState = Actor::GlobalFuncs[think].IsState;

    if (!AllowedState(THINKSTATE_ATTACK)) {
        SetThink(THINKSTATE_ATTACK, THINK_TURRET);
        ScriptError("Invalid attack think '%s'", Director.GetString(m_csThinkNames[think]).c_str());
    }

    SetThink(THINKSTATE_ATTACK, think);
}

/*
===============
Actor::EventGetTypeAttack
===============
*/
void Actor::EventGetTypeAttack(Event *ev)
{
    ev->AddConstString(m_csThinkNames[m_ThinkMap[THINKSTATE_ATTACK]]);
}

/*
===============
Actor::EventSetTypeDisguise
===============
*/
void Actor::EventSetTypeDisguise(Event *ev)
{
    bool (*AllowedState)(int state);
    eThinkNum think;

    think        = (eThinkNum)GetThinkType(ev->GetConstString(1));
    AllowedState = Actor::GlobalFuncs[think].IsState;

    if (!AllowedState(THINKSTATE_DISGUISE)) {
        SetThink(THINKSTATE_DISGUISE, THINK_DISGUISE_SALUTE);
        ScriptError("Invalid disguise think '%s'", Director.GetString(m_csThinkNames[think]).c_str());
    }

    SetThink(THINKSTATE_DISGUISE, think);
}

/*
===============
Actor::EventSetDisguiseAcceptThread
===============
*/
void Actor::EventSetDisguiseAcceptThread(Event *ev)
{
    if (ev->IsFromScript()) {
        m_DisguiseAcceptThread.SetThread(ev->GetValue());
    } else {
        m_DisguiseAcceptThread.Set(ev->GetString(1));
    }
}

/*
===============
Actor::EventGetDisguiseAcceptThread
===============
*/
void Actor::EventGetDisguiseAcceptThread(Event *ev)
{
    m_DisguiseAcceptThread.GetScriptValue(&ev->GetValue());
}

/*
===============
Actor::EventGetTypeDisguise
===============
*/
void Actor::EventGetTypeDisguise(Event *ev)
{
    ev->AddConstString(m_csThinkNames[m_ThinkMap[THINKSTATE_DISGUISE]]);
}

/*
===============
Actor::EventSetDisguiseLevel
===============
*/
void Actor::EventSetDisguiseLevel(Event *ev)
{
    m_iDisguiseLevel = ev->GetInteger(1);

    if (m_iDisguiseLevel != 1 && m_iDisguiseLevel != 2) {
        m_iDisguiseLevel = 1;
        ScriptError("bad disguise level %d for %s, setting to 1\n", m_iDisguiseLevel, TargetName().c_str());
    }
}

/*
===============
Actor::EventGetDisguiseLevel
===============
*/
void Actor::EventGetDisguiseLevel(Event *ev)
{
    ev->AddInteger(m_iDisguiseLevel);
}

/*
===============
Actor::EventSetTypeGrenade
===============
*/
void Actor::EventSetTypeGrenade(Event *ev)
{
    bool (*AllowedState)(int state);
    eThinkNum think;

    think        = (eThinkNum)GetThinkType(ev->GetConstString(1));
    AllowedState = Actor::GlobalFuncs[think].IsState;

    if (!AllowedState(THINKSTATE_GRENADE)) {
        SetThink(THINKSTATE_GRENADE, THINK_GRENADE);
        ScriptError("Invalid grenade think '%s'", Director.GetString(m_csThinkNames[think]).c_str());
    }

    SetThink(THINKSTATE_GRENADE, think);
}

/*
===============
Actor::EventGetTypeGrenade
===============
*/
void Actor::EventGetTypeGrenade(Event *ev)
{
    ev->AddConstString(m_csThinkNames[m_ThinkMap[THINKSTATE_GRENADE]]);
}

/*
===============
Actor::EventSetTypePain
===============
*/
void Actor::EventSetTypePain(Event *ev)
{
    bool (*AllowedState)(int state);
    eThinkNum think;

    think        = (eThinkNum)GetThinkType(ev->GetConstString(1));
    AllowedState = Actor::GlobalFuncs[think].IsState;

    if (!AllowedState(THINKSTATE_PAIN)) {
        SetThink(THINKSTATE_PAIN, THINK_PAIN);
        ScriptError("Invalid pain think '%s'", Director.GetString(m_csThinkNames[think]).c_str());
    }

    SetThink(THINKSTATE_PAIN, think);
}

/*
===============
Actor::EventSetTypeKilled
===============
*/
void Actor::EventSetTypeKilled(Event *ev)
{
    bool (*AllowedState)(int state);
    eThinkNum think;

    think        = (eThinkNum)GetThinkType(ev->GetConstString(1));
    AllowedState = Actor::GlobalFuncs[think].IsState;

    if (!AllowedState(THINKSTATE_KILLED)) {
        SetThink(THINKSTATE_KILLED, THINK_KILLED);
        ScriptError("Invalid killed think '%s'", Director.GetString(m_csThinkNames[think]).c_str());
    }

    SetThink(THINKSTATE_KILLED, think);
}

/*
===============
Actor::EventSetTypeCurious
===============
*/
void Actor::EventSetTypeCurious(Event *ev)
{
    bool (*AllowedState)(int state);
    eThinkNum think;

    think        = (eThinkNum)GetThinkType(ev->GetConstString(1));
    AllowedState = Actor::GlobalFuncs[think].IsState;

    if (!AllowedState(THINKSTATE_CURIOUS)) {
        SetThink(THINKSTATE_CURIOUS, THINK_CURIOUS);
        ScriptError("Invalid curious think '%s'", Director.GetString(m_csThinkNames[think]).c_str());
    }

    SetThink(THINKSTATE_CURIOUS, think);
}

/*
===============
Actor::EventSetAIProneProbability
===============
*/
void Actor::EventSetAIProneProbability(Event *ev)
{
    // aipronechance: prone system not implemented; silently accepted.
}

/*
===============
Actor::EventSetAICrouchProbability
===============
*/
void Actor::EventSetAICrouchProbability(Event *ev)
{
    // aicrouchchance: AI crouch system not implemented; silently accepted.
}

/*
===============
Actor::InitThinkStates

Initialize think related stuff.
===============
*/
void Actor::InitThinkStates(void)
{
    for (size_t i = 0; i < NUM_THINKSTATES; i++) {
        m_ThinkMap[i] = THINK_VOID;
    }

    for (size_t i = 0; i < NUM_THINKLEVELS; i++) {
        m_Think[i]       = THINK_VOID;
        m_ThinkStates[i] = THINKSTATE_VOID;
    }

    m_ThinkMap[THINKSTATE_VOID]     = THINK_VOID;
    m_ThinkMap[THINKSTATE_IDLE]     = THINK_IDLE;
    m_ThinkMap[THINKSTATE_PAIN]     = THINK_PAIN;
    m_ThinkMap[THINKSTATE_KILLED]   = THINK_KILLED;
    m_ThinkMap[THINKSTATE_ATTACK]   = THINK_TURRET;
    m_ThinkMap[THINKSTATE_CURIOUS]  = THINK_CURIOUS;
    m_ThinkMap[THINKSTATE_DISGUISE] = THINK_DISGUISE_SALUTE;
    m_ThinkMap[THINKSTATE_GRENADE]  = THINK_GRENADE;
    m_ThinkMap[THINKSTATE_BADPLACE] = THINK_BADPLACE;
    m_ThinkMap[THINKSTATE_NOCLIP]   = THINK_NOCLIP;

    m_ThinkLevel       = THINKLEVEL_IDLE;
    m_ThinkState       = THINKSTATE_VOID;
    m_bDirtyThinkState = false;
}

/*
===============
Actor::DefaultRestart

Default restart of current think state.
===============
*/
void Actor::DefaultRestart(void)
{
    EndState(m_ThinkLevel);
    BeginState();
}

/*
===============
Actor::SuspendState

Suspend current think state.
===============
*/
void Actor::SuspendState(void)
{
    GlobalFuncs_t *think = &GlobalFuncs[CurrentThink()];

    if (think->SuspendState) {
        (this->*think->SuspendState)();
    }
}

/*
===============
Actor::ResumeState

Resume current think state.
===============
*/
void Actor::ResumeState(void)
{
    GlobalFuncs_t *think = &GlobalFuncs[CurrentThink()];

    if (think->ResumeState) {
        (this->*think->ResumeState)();
    }
}

/*
===============
Actor::BeginState

Begin current think state.
===============
*/
void Actor::BeginState(void)
{
    GlobalFuncs_t *think;

    m_Think[m_ThinkLevel] = m_ThinkMap[m_ThinkState];
    think                 = &GlobalFuncs[CurrentThink()];

    if (think->BeginState) {
        (this->*think->BeginState)();
    }

    m_Think[m_ThinkLevel] = m_ThinkMap[m_ThinkState];
}

/*
===============
Actor::EndState

End current think state.
===============
*/
void Actor::EndState(int level)
{
    GlobalFuncs_t *think;

    think          = &GlobalFuncs[m_Think[level]];
    m_Think[level] = THINK_VOID;

    if (think->EndState) {
        (this->*think->EndState)();
    }

    if (m_pAnimThread) {
        m_pAnimThread->AbortRegistration(STRING_EMPTY, this);
    }
}

/*
===============
Actor::RestartState

Restart current think state.
===============
*/
void Actor::RestartState(void)
{
    GlobalFuncs_t *think = &GlobalFuncs[CurrentThink()];

    if (think->RestartState) {
        (this->*think->RestartState)();
    }
}

/*
===============
Actor::UpdateEnableEnemy

Enable/disable enemy based on desired value.
Can be changed from script.
===============
*/
void Actor::UpdateEnableEnemy(void)
{
    if (m_bEnableEnemy == m_bDesiredEnableEnemy) {
        // no change
        return;
    }

    m_bEnableEnemy = m_bDesiredEnableEnemy;

    if (m_bEnableEnemy) {
        SetLeashHome(origin);
    } else {
        if (m_ThinkStates[THINKLEVEL_IDLE] == THINKSTATE_ATTACK || m_ThinkStates[THINKLEVEL_IDLE] == THINKSTATE_CURIOUS
            || m_ThinkStates[THINKLEVEL_IDLE] == THINKSTATE_DISGUISE) {
            SetThinkState(THINKSTATE_IDLE, THINKLEVEL_IDLE);
        }

        SetEnemy(NULL, false);
    }
}

/*
===============
Actor::ThinkStateTransitions

Transition think state and level.
Called when thinkstate/level are change.
===============
*/
void Actor::ThinkStateTransitions(void)
{
    int         i;
    eThinkLevel newThinkLevel;

    for (newThinkLevel = THINKLEVEL_NOCLIP; newThinkLevel; newThinkLevel = (eThinkLevel)(newThinkLevel - 1)) {
        if (m_ThinkStates[newThinkLevel]) {
            break;
        }
    }

    if (m_ThinkMap[m_ThinkStates[newThinkLevel]] != CurrentThink()) {
        for (i = 0; i < newThinkLevel; i++) {
            if (!m_ThinkStates[i]) {
                EndState(i);
            }
        }

        if (newThinkLevel > m_ThinkLevel) {
            SuspendState();
            m_ThinkLevel = newThinkLevel;
            m_ThinkState = m_ThinkStates[m_ThinkLevel];
            BeginState();
        } else {
            EndState(m_ThinkLevel);

            if (newThinkLevel == m_ThinkLevel) {
                m_ThinkState = m_ThinkStates[m_ThinkLevel];
                BeginState();
            } else {
                m_ThinkLevel = newThinkLevel;
                m_ThinkState = m_ThinkStates[m_ThinkLevel];

                if (CurrentThink() == m_ThinkMap[m_ThinkState]) {
                    ResumeState();
                } else {
                    EndState(m_ThinkLevel);
                    BeginState();
                }
            }
        }
    } else if (newThinkLevel == m_ThinkLevel && m_ThinkState == m_ThinkStates[m_ThinkLevel]) {
        RestartState();
    } else {
        m_ThinkLevel          = newThinkLevel;
        m_ThinkState          = m_ThinkStates[m_ThinkLevel];
        m_Think[m_ThinkLevel] = m_ThinkMap[m_ThinkState];
    }
}

/*
===============
Actor::FixAIParameters

Fix path related parameters.
===============
*/
void Actor::FixAIParameters(void)
{
    float fMinLeash;
    // [HZM item 7, 2026-09-26] ENGAGE DISTANCE RESTORE. The fog clamp below LOWERS maxdist to 0.828 x farplane (and
    // mindist under it) and nothing ever raised it again: after a dust storm (duststorm.scr pulls the fog to 1250u)
    // officer snipers (3500), briefing / scripted long-range AI (2048-4096) stayed at 1035u for the rest of the map
    // (duststorm vet F9). Now each think gives back the maxdist the script / spawn asked for, as far as the CURRENT fog
    // allows, and a mindist the fog cut. The leash and mindist+128 rules are untouched. g_aiEngageRestore 1 (default), 0 = stock;
    // g_aiEngageLog 1 prints each change (and each actor once, the first time it thinks).
    static cvar_t *s_restore = NULL;
    static cvar_t *s_log     = NULL;
    if (!s_restore) {
        s_restore = gi.Cvar_Get("g_aiEngageRestore", "1", 0);
        s_log     = gi.Cvar_Get("g_aiEngageLog", "0", 0);
    }
    const float fMax0 = m_fMaxDistance;
    const float fMin0 = m_fMinDistance;
    bool        bRe   = false;
    if (s_restore->integer && m_fMaxDistanceWant > 0) {
        const float fAllow =
            (world->farplane_distance > 0) ? Q_min(m_fMaxDistanceWant, world->farplane_distance * 0.828f) : m_fMaxDistanceWant;
        if (m_fMaxDistance < fAllow - 0.5f) {
            m_fMaxDistance        = fAllow;
            m_fMaxDistanceSquared = Square(m_fMaxDistance);
            bRe                   = true;
        }
        if (m_fMinDistanceFogCut > 0 && m_fMinDistance < m_fMinDistanceFogCut - 0.5f && m_fMaxDistance - 128 > m_fMinDistance + 0.5f) {
            m_fMinDistance        = Q_min(m_fMinDistanceFogCut, m_fMaxDistance - 128);
            m_fMinDistanceSquared = Square(m_fMinDistance);
            if (m_fMinDistance >= m_fMinDistanceFogCut - 0.5f) {
                m_fMinDistanceFogCut = 0; // all of it back
            }
            bRe = true;
        }
    }

    if (m_pTetherEnt) {
        fMinLeash = 64;
        if (m_pTetherEnt->IsSubclassOfEntity()) {
            Entity *pEnt = static_cast<Entity *>(m_pTetherEnt.Pointer());
            fMinLeash    = pEnt->maxs[0] - pEnt->mins[1] + pEnt->maxs[1] - pEnt->mins[1];
        }

        if (m_fLeash < fMinLeash) {
            if (Actor_LDDebug())
            {
                Com_Printf(
                    "^~^~^ LD ERROR: (entnum %i, radnum %i, targetname '%s'):    increasing leash from %g to %g.\n"
                    "^~^~^ Leash must be larger than the size of the entity to which an AI is tethered.\n"
                    "\n",
                    entnum,
                    radnum,
                    TargetName().c_str(),
                    m_fLeash,
                    fMinLeash
                );
            }

            m_fLeash        = fMinLeash;
            m_fLeashSquared = Square(fMinLeash);
        }
    }

    if (m_fLeash < m_fMinDistance) {
        if (Actor_LDDebug())
        {
            Com_Printf(
                "^~^~^ LD ERROR: (entnum %i, radnum %i, targetname '%s'):    reducing mindist from %g to %g to match "
                "leash.\n"
                "^~^~^ Leash must be greater than mindist, or the AI will want to both run away and stay put.\n"
                "\n",
                entnum,
                radnum,
                TargetName().c_str(),
                m_fMinDistance,
                m_fLeash
            );
        }

        m_fMinDistance        = m_fLeash;
        m_fMinDistanceSquared = Square(m_fMinDistance);
    }

    if (m_fMaxDistance < m_fMinDistance + 128.0 - 1.0) {
        if (Actor_LDDebug())
        {
            Com_Printf(
                "^~^~^ LD ERROR: (entnum %i, radnum %i, targetname '%s'):    increasing maxdist from %g to %g to exceed "
                "mindist.\n"
                "^~^~^ Maxdist should be %i greater than mindist, or the AI will want to both run away and charge, or just "
                "do oscillitaroy behavior.\n"
                "\n",
                entnum,
                radnum,
                TargetName().c_str(),
                m_fMaxDistance,
                m_fMinDistance + 128.0,
                128
            );
        }

        m_fMaxDistance        = m_fMinDistance + 128;
        m_fMaxDistanceSquared = Square(m_fMaxDistance);
    }

    if (world->farplane_distance > 0 && m_fMaxDistance > world->farplane_distance * 0.828f) {
        if (Actor_LDDebug())
        {
            Com_Printf(
                "^~^~^ LD ERROR: (entnum %i, radnum %i, targetname '%s'):    reducing maxdist from %g to %g to be %g%% "
                "of farplane.\n"
                "^~^~^ Maxdist should be this distance within fog, or AI will be able to see and attack through fog.\n"
                "\n",
                entnum,
                radnum,
                TargetName().c_str(),
                m_fMaxDistance,
                world->farplane_distance * 0.828,
                2.0
            );
        }

        m_fMaxDistance        = world->farplane_distance * 0.828f;
        m_fMaxDistanceSquared = Square(m_fMaxDistance);

        if (m_fMaxDistance < m_fMinDistance + 128.0 - 1.0) {
            if (!m_fMinDistanceFogCut) {
                m_fMinDistanceFogCut = m_fMinDistance; // [HZM item 7] what to give back once the fog allows it
            }
            if (Actor_LDDebug())
            {
                Com_Printf(
                    "^~^~^ LD ERROR: (entnum %i, radnum %i, targetname '%s'):    reducing mindist from %g to %g to be less "
                    "than maxdist after fog adjustment.\n"
                    "\n",
                    entnum,
                    radnum,
                    TargetName().c_str(),
                    m_fMinDistance,
                    ((m_fMaxDistance > 128) ? (m_fMaxDistance - 128) : 0)
                );
            }

            m_fMinDistance = m_fMaxDistance - 128;
            if (m_fMinDistance < 0) {
                m_fMinDistance = 0;
            }

            m_fMinDistanceSquared = Square(m_fMinDistance);
        }
    }
    if (s_log->integer && (!m_bEngageLogged || fabs(m_fMaxDistance - fMax0) > 0.5f || fabs(m_fMinDistance - fMin0) > 0.5f)) {
        // [HZM item 7] probe: ev=seen the first think, fog = cut by the fog, restore = given back
        gi.Printf(
            "^~^~^ AIENGAGE ent=%d tn=%s ev=%s max=%.0f->%.0f min=%.0f->%.0f want=%.0f far=%.0f\n", entnum, TargetName().c_str(),
            !m_bEngageLogged ? "seen" : (m_fMaxDistance > fMax0 + 0.5f || m_fMinDistance > fMin0 + 0.5f ? "restore" : "fog"), fMax0,
            m_fMaxDistance, fMin0, m_fMinDistance, m_fMaxDistanceWant, world->farplane_distance
        );
        m_bEngageLogged = true;
    }
    (void)bRe;
}

/*
===============
Actor::AttackEntryAnimation

Returns true if actor stands/draws his weapon.
===============
*/
bool Actor::AttackEntryAnimation(void)
{
    float  fDistSquared;
    vec2_t vDelta;

    if (!m_Enemy) {
        return false;
    }

    if (level.inttime >= level.m_iAttackEntryAnimTime + 3000) {
        VectorSub2D(m_Enemy->origin, origin, vDelta);
        fDistSquared = VectorLength2DSquared(vDelta);

        if (!m_bNoSurprise && fDistSquared < Square(256)) {
            if (fDistSquared / 384.f < rand()) {
                StartAnimation(ANIM_MODE_NORMAL, STRING_ANIM_STANDSHOCK_SCR);
                m_bNoSurprise = true;
                m_bNewEnemy   = true;
                return true;
            }
        } else if (fDistSquared > Square(1024) && (rand() % 4) == 0) {
            Sentient *pSquadMate;

            for (pSquadMate = m_pNextSquadMate; pSquadMate != this; pSquadMate = pSquadMate->m_pNextSquadMate) {
                if (Square(m_fInterval) * 4 > (pSquadMate->origin - origin).lengthSquared()) {
                    SetDesiredYawDest(m_Enemy->origin);
                    SetDesiredLookDir(m_Enemy->origin - origin);

                    StartAnimation(ANIM_MODE_NORMAL, STRING_ANIM_STANDIDENTIFY_SCR);
                    m_bNoSurprise = true;
                    m_bNewEnemy   = false;

                    return true;
                }
            }
        }
    }

    if (m_bNewEnemy) {
        Anim_Say(STRING_ANIM_SAY_SIGHTED_SCR, 200, true);
    }

    m_bNoSurprise = true;
    m_bNewEnemy   = false;
    return false;
}

/*
===============
Actor::CheckForThinkStateTransition

Check for all thinkstates transitions.
===============
*/
void Actor::CheckForThinkStateTransition(void)
{
    if (CheckForTransition(THINKSTATE_GRENADE, THINKLEVEL_IDLE)
        || CheckForTransition(THINKSTATE_BADPLACE, THINKLEVEL_IDLE)) {
        return;
    }

    if (!m_bEnableEnemy) {
        CheckForTransition(THINKSTATE_IDLE, THINKLEVEL_IDLE);
        return;
    }

    if (CheckForTransition(THINKSTATE_ATTACK, THINKLEVEL_IDLE)
        || CheckForTransition(THINKSTATE_DISGUISE, THINKLEVEL_IDLE)) {
        return;
    }

    if (CheckForTransition(THINKSTATE_CURIOUS, THINKLEVEL_IDLE)) {
        m_pszDebugState = "from_sight";
        return;
    }

    CheckForTransition(THINKSTATE_IDLE, THINKLEVEL_IDLE);
}

/*
===============
Actor::CheckForTransition

Check for thinkstate transition.
===============
*/
bool Actor::CheckForTransition(eThinkState state, eThinkLevel level)
{
    GlobalFuncs_t *func;

    if (m_ThinkStates[level] == state) {
        return false;
    }

    func = &GlobalFuncs[m_ThinkMap[state]];
    if (!func->PassesTransitionConditions) {
        return false;
    }

    if (!(this->*(func->PassesTransitionConditions))()) {
        return false;
    }

    SetThinkState(state, THINKLEVEL_IDLE);
    return true;
}

/*
===============
Actor::PassesTransitionConditions_Grenade

Should actor transition think state to grenade ?
===============
*/
bool Actor::PassesTransitionConditions_Grenade(void)
{
    if (!m_bIsCurious) {
        // Added in 2.30
        return false;
    }

    if (m_bLockThinkState || !m_bEnableEnemy) {
        return false;
    }

    if (!m_pGrenade) {
        return false;
    }

    return m_fGrenadeAwareness >= random();
}

/*
===============
Actor::PassesTransitionConditions_BadPlace

Should actor transition think state to bad place?
===============
*/
bool Actor::PassesTransitionConditions_BadPlace(void)
{
    if (m_bLockThinkState) {
        return false;
    }

    return m_iBadPlaceIndex != 0;
}

/*
===============
Actor::PassesTransitionConditions_Attack

Should actor transition think state to attack ?
===============
*/
bool Actor::PassesTransitionConditions_Attack(void)
{
    UpdateEnemy(0);

    if (m_bLockThinkState) {
        return false;
    }

    if (!m_Enemy || (m_Enemy->flags & FL_NOTARGET)) {
        return false;
    }

    if (EnemyIsDisguised() || !m_PotentialEnemies.IsEnemyConfirmed()) {
        return false;
    }

    return true;
}

/*
===============
Actor::PassesTransitionConditions_Disguise

Should actor transition think state to disguise ?
===============
*/
bool Actor::PassesTransitionConditions_Disguise(void)
{
    vec2_t vDelta;
    float  fDistSquared;

    if (m_bLockThinkState) {
        return false;
    }

    if (m_iNextDisguiseTime > level.inttime) {
        return false;
    }

    m_iNextDisguiseTime = level.inttime + 200;

    UpdateEnemy(200);

    if (!m_Enemy) {
        return false;
    }

    if (!EnemyIsDisguised()) {
        return false;
    }

    if (!m_PotentialEnemies.IsEnemyConfirmed()) {
        return false;
    }

    if (fabs(m_Enemy->origin[2] - origin[2]) > 48) {
        return false;
    }

    VectorSub2D(m_Enemy->origin, origin, vDelta);
    fDistSquared = VectorLength2DSquared(vDelta);
    if (fDistSquared <= Square(32) || fDistSquared >= m_fMaxDisguiseDistSquared) {
        return false;
    }

    // HZM [user 2026-08-10] E1 (master plan v2, Phase B2) - MEASURED IN A 2-PLAYER TEST.
    // This was `Entity *player = G_GetEntity(0);` and the trace below ran against THAT entity.
    // Every condition above is evaluated against m_Enemy - disguised, confirmed, height, distance -
    // and then the final line-of-sight check asked about client 0, the HOST. So a checker could
    // correctly decide that Player2 was a disguised, confirmed, in-range enemy, and then trace to
    // Player1's chest: if the host was not visible from the guard's eyes, the transition failed and
    // the challenge never happened. Confirmed live on m2l2a: Player2 walked past the downstairs
    // guard and every officer untouched while Player1 was challenged normally.
    // Now traced against the enemy actually being evaluated. m_Enemy is NULL-checked at the top of
    // this function, so this also SUPERSEDES the B0 guard at this site - entity 0 is no longer
    // dereferenced here at all, which makes the crash structurally impossible rather than guarded.
    // (B0's other two guards, in actor_grenade.cpp, still stand.)
    // SOLO IS PROVABLY UNCHANGED: m_bHasDisguise is only ever written on a Player (player.cpp:11386),
    // so EnemyIsDisguised() above can only be true for a player enemy - and with one player, that
    // player IS entity 0.
    return G_SightTrace(
        EyePosition(),
        vec_zero,
        vec_zero,
        m_Enemy->centroid,
        this,
        m_Enemy,
        MASK_TRANSITION,
        false,
        "Actor::PassesTransitionConditions_Disguise"
    );
}

/*
===============
Actor::PassesTransitionConditions_Curious

Should actor transition think state to curious ?
===============
*/
bool Actor::PassesTransitionConditions_Curious(void)
{
    if (!m_bIsCurious) {
        // Added in 2.30
        return false;
    }

    UpdateEnemy(200);

    if (m_bLockThinkState) {
        return false;
    }

    if (!m_Enemy && m_iCuriousTime) {
        SetCuriousAnimHint(6);
        return true;
    }

    if (m_Enemy && !EnemyIsDisguised() && !m_PotentialEnemies.IsEnemyConfirmed()) {
        SetCuriousAnimHint(6);
        return true;
    }

    return false;
}

/*
===============
Actor::PassesTransitionConditions_Idle

Should actor transition think state to idle ?
===============
*/
bool Actor::PassesTransitionConditions_Idle(void)
{
    if (m_bEnableEnemy) {
        UpdateEnemy(500);
    }

    if (m_bLockThinkState) {
        return false;
    }

    if (!m_Enemy && !m_iCuriousTime) {
        return true;
    }

    return false;
}

/*
===============
Actor::EventGetRunAnim
===============
*/
void Actor::EventGetRunAnim(Event *ev)
{
    ev->AddConstString(GetRunAnim());
}

/*
===============
Actor::EventGetWalkAnim
===============
*/
void Actor::EventGetWalkAnim(Event *ev)
{
    ev->AddConstString(GetWalkAnim());
}

/*
===============
Actor::PathDistanceAlongVector

Returns projected distance from vDir along path.
===============
*/
float Actor::PathDistanceAlongVector(vec3_t vDir)
{
    const float *delta = m_Path.CurrentDelta();

    return DotProduct2D(delta, vDir);
}

/*
===============
Actor::FaceEnemyOrMotion


===============
*/
void Actor::FaceEnemyOrMotion(int iTimeIntoMove)
{
    vec2_t vDelta;

    VectorSub2D(origin, m_vLastEnemyPos, vDelta);

    if (iTimeIntoMove <= 999) {
        m_bFaceEnemy = true;
    } else if (m_Path.CurrentNodeIndex() != m_sCurrentPathNodeIndex) {
        float fDist;

        fDist = PathDistanceAlongVector(vDelta);

        if (fDist > 0 || VectorLength2DSquared(vDelta) * 4096 < Square(fDist)) {
            m_bFaceEnemy = false;
        } else {
            m_bFaceEnemy = true;
        }

        m_sCurrentPathNodeIndex = m_Path.CurrentNodeIndex();
    }

    if (!m_bFaceEnemy) {
        FaceMotion();
        return;
    }

    if (vDelta[0] < 15 && vDelta[0] > -15 && vDelta[1] < 15 && vDelta[1] > -15) {
        FaceMotion();
        return;
    }

    vDelta[0] = -vDelta[0];
    vDelta[1] = -vDelta[1];
    FaceDirectionDuringMotion(vDelta);
}

/*
===============
Actor::FaceDirectionDuringMotion

Face direction during motion.
===============
*/
void Actor::FaceDirectionDuringMotion(vec3_t vLook)
{
    float yaw;

    SetDesiredLookDir(vLook);

    if (!velocity[0] && !velocity[1]) {
        SetDesiredYawDir(vLook);
        return;
    }

    float fDot         = DotProduct2D(velocity, vLook);
    float fDotSquared  = Square(fDot);
    float fMagsSquared = VectorLength2DSquared(vLook) * VectorLength2DSquared(velocity);

    yaw = velocity.toYaw();

    if (fDotSquared < fMagsSquared / 2.f) {
        if (velocity.y * vLook[0] > velocity.x * vLook[1]) {
            yaw -= 90;
        } else {
            yaw -= 270;
        }

        if (yaw < 0) {
            yaw += 360;
        }
    } else if (fDot < 0) {
        yaw -= 180;

        if (yaw < 0) {
            yaw += 360;
        }
    }

    SetDesiredYaw(yaw);
}

/*
===============
Actor::EventGetAnimName
===============
*/
void Actor::EventGetAnimName(Event *ev)
{
    ev->AddConstString(m_csAnimName);
}

/*
===============
Actor::EventSetAnimName
===============
*/
void Actor::EventSetAnimName(Event *ev)
{
    m_csAnimName = ev->GetConstString(1);
}

/*
===============
Actor::EventSetDisguiseRange
===============
*/
void Actor::EventSetDisguiseRange(Event *ev)
{
    m_fMaxDisguiseDistSquared = ev->GetFloat(1);
    m_fMaxDisguiseDistSquared = Square(m_fMaxDisguiseDistSquared);
}

/*
===============
Actor::EventGetDisguiseRange
===============
*/
void Actor::EventGetDisguiseRange(Event *ev)
{
    ev->AddFloat(sqrt(m_fMaxDisguiseDistSquared));
}

/*
===============
Actor::EventSetDisguisePeriod
===============
*/
void Actor::EventSetDisguisePeriod(Event *ev)
{
    m_iDisguisePeriod = ev->GetFloat(1) * 1000 + 0.5;
}

/*
===============
Actor::EventGetDisguisePeriod
===============
*/
void Actor::EventGetDisguisePeriod(Event *ev)
{
    ev->AddFloat(m_iDisguisePeriod / 1000.0);
}

/*
===============
Actor::FaceMotion

===============
*/
void Actor::FaceMotion(void)
{
    vec2_t vDelta;

    // HZM coop [fl-root-eng] a converted disc soldier carried by his clip's own root (normal mode) keeps the clip's yaw
    if (VectorLength2DSquared(velocity) > 1 && !(m_bCoopDiscRoot && m_eAnimMode == ANIM_MODE_NORMAL)) {
        vec3_t dir;

        VectorCopy2D(velocity, dir);
        VectorSub2D(origin, m_vOriginHistory[m_iCurrentHistory], vDelta);

        if (VectorLength2DSquared(vDelta) >= 1 && DotProduct2D(vDelta, dir) > 0) {
            VectorCopy2D(vDelta, dir);
        }

        dir[2] = 0;

        if (m_ThinkState == THINKSTATE_IDLE) {
            IdleLook(dir);
        } else {
            SetDesiredLookDir(dir);
        }

        SetDesiredYawDir(dir);
    } else if (m_ThinkState == THINKSTATE_IDLE) {
        IdleLook();
    } else {
        ForwardLook();
    }
}

/*
===============
Actor::CoopPlayerForAttackOrder

[bug-13862] The player an "attack the player" order means. Client 0 whenever he is in the game: single player and a listen
server (client 0 = the host) are unchanged. On a dedicated server slot 0 is empty once its player has left: then the
nearest living player, else any player, else NULL.
===============
*/
Sentient *Actor::CoopPlayerForAttackOrder(void)
{
    Entity   *pEnt  = G_GetEntity(0);
    Sentient *pBest = NULL, *pAny = NULL;
    float     fBest = 0;
    int       i;

    if (pEnt) {
        return static_cast<Sentient *>(pEnt);
    }

    for (i = 1; i < game.maxclients; i++) {
        pEnt = G_GetEntity(i);
        if (!pEnt || !pEnt->IsSubclassOfPlayer()) {
            continue;
        }

        Player *p = static_cast<Player *>(pEnt);
        if (!pAny) {
            pAny = p;
        }
        if (p->IsDead() || p->IsSpectator()) {
            continue;
        }

        float fDist = Vector(p->origin - origin).lengthSquared();
        if (!pBest || fDist < fBest) {
            pBest = p;
            fBest = fDist;
        }
    }

    return pBest ? pBest : pAny;
}

/*
===============
Actor::ForceAttackPlayer
===============
*/
void Actor::ForceAttackPlayer(void)
{
    m_PotentialEnemies.ConfirmEnemy(this, CoopPlayerForAttackOrder());
    m_bForceAttackPlayer = true;
}

/*
===============
Actor::EventAttackPlayer
===============
*/
void Actor::EventAttackPlayer(Event *ev)
{
    if (!CoopPlayerForAttackOrder()) {
        ScriptError("player doesn't exist");
    }

    ForceAttackPlayer();
}

/*
===============
Actor::EventAttackEntity

HZM coop: hand this actor a specific sentient as its confirmed enemy (attackplayer for
arbitrary targets). Dead/invalid targets are ignored silently - callers poll from script
loops and a hard ScriptError would kill the calling thread.
===============
*/
void Actor::EventAttackEntity(Event *ev)
{
    Entity *pEnt = ev->GetEntity(1);

    if (!pEnt || !pEnt->IsSubclassOfSentient()) {
        return;
    }

    Sentient *pSent = static_cast<Sentient *>(pEnt);
    if (pSent->IsDead()) {
        return;
    }

    m_PotentialEnemies.ConfirmEnemy(this, pSent);
}

/*
===============
Actor::EventShareEnemy

Share enemy with squad mates.
===============
*/
void Actor::EventShareEnemy(Event *ev)
{
    Sentient *pSquadMate;

    if (!m_Enemy) {
        return;
    }

    if (EnemyIsDisguised()) {
        return;
    }

    for (pSquadMate = m_pNextSquadMate; pSquadMate != this; pSquadMate = pSquadMate->m_pNextSquadMate) {
        if (!pSquadMate->IsSubclassOfActor()) {
            continue;
        }

        Actor *pActorSquadMate = static_cast<Actor *>(pSquadMate);

        if (!m_fMaxShareDistSquared || m_fMaxShareDistSquared < (pActorSquadMate->origin - origin).lengthSquared()) {
            pActorSquadMate->m_PotentialEnemies.ConfirmEnemyIfCanSeeSharerOrEnemy(pActorSquadMate, this, m_Enemy);
        }
    }
}

/*
===============
Actor::EventShareGrenade

Share grenade with squad mates.
===============
*/
void Actor::EventShareGrenade(Event *ev)
{
    Sentient *pSquadMate;

    if (!m_pGrenade) {
        return;
    }

    for (pSquadMate = m_pNextSquadMate; pSquadMate != this; pSquadMate = pSquadMate->m_pNextSquadMate) {
        if (!pSquadMate->IsSubclassOfActor()) {
            continue;
        }

        Actor *pActorSquadMate = static_cast<Actor *>(pSquadMate);

        if (pActorSquadMate->m_pGrenade) {
            continue;
        }

        if ((pSquadMate->origin - origin).lengthSquared() < Square(768)
            && DoesTheoreticPathExist(pSquadMate->origin, 1536)) {
            pActorSquadMate->SetGrenade(m_pGrenade);
        }
    }
}

/*
===============
Actor::ReceiveAIEvent

Calls proper RecieveAIEvent for current ThinkState.
===============
*/
void Actor::ReceiveAIEvent(
    vec3_t event_origin, int iType, Entity *originator, float fDistSquared, float fMaxDistSquared
)
{
    if (originator) {
        if (originator == this || originator == GetActiveWeapon(WEAPON_MAIN)) {
            return;
        }
    }

    GlobalFuncs_t *func = &GlobalFuncs[CurrentThink()];

    if (func->ReceiveAIEvent) {
        (this->*func->ReceiveAIEvent)(event_origin, iType, originator, fDistSquared, fMaxDistSquared);
    }
}

/*
===============
Actor::DefaultReceiveAIEvent

Default AI event handler.
===============
*/
void Actor::DefaultReceiveAIEvent(
    vec3_t event_origin, int iType, Entity *originator, float fDistSquared, float fMaxDistSquared
)
{
    if (IsDead()) {
        return;
    }

    if (originator && !originator->IsDead() && originator->IsSubclassOfSentient()
        && ((Sentient *)originator)->m_Team == m_Team && !IsSquadMate((Sentient *)originator)) {
        MergeWithSquad((Sentient *)originator);
    }

    switch (iType) {
    case AI_EVENT_WEAPON_FIRE:
    case AI_EVENT_WEAPON_IMPACT:
        if (fDistSquared < Square(m_fHearing)) {
            WeaponSound(iType, event_origin, fDistSquared, fMaxDistSquared, originator);
        }
        break;
    case AI_EVENT_EXPLOSION:
    case AI_EVENT_MISC:
    case AI_EVENT_MISC_LOUD:
        if (fDistSquared < Square(m_fHearing)) {
            CuriousSound(iType, event_origin, fDistSquared, fMaxDistSquared);
        }
        break;
    case AI_EVENT_AMERICAN_VOICE:
    case AI_EVENT_GERMAN_VOICE:
    case AI_EVENT_AMERICAN_URGENT:
    case AI_EVENT_GERMAN_URGENT:
        if (fDistSquared < Square(m_fHearing)) {
            VoiceSound(iType, event_origin, fDistSquared, fMaxDistSquared, originator);
        }
        break;
    case AI_EVENT_FOOTSTEP:
        if (fDistSquared < Square(m_fHearing)) {
            FootstepSound(event_origin, fDistSquared, fMaxDistSquared, originator);
        }
        break;
    case AI_EVENT_GRENADE:
        GrenadeNotification(originator);
        break;
    case AI_EVENT_BADPLACE:
        UpdateBadPlaces();
        break;
    default:
        {
            char assertStr[16317] = {0};
            strcpy(assertStr, "\"unknown ai_event type\"\n\tMessage: ");
            Q_strcat(assertStr, sizeof(assertStr), DumpCallTrace("iType = %i", iType));
            assert(false && assertStr);
        }
        break;
    }
}

/*
===============
Actor::PriorityForEventType

Returns priority for event type.
===============
*/
int Actor::PriorityForEventType(int iType)
{
    switch (iType) {
        //FIXME: return macros
    case AI_EVENT_WEAPON_FIRE:
        return 7;
    case AI_EVENT_WEAPON_IMPACT:
        return 5;
    case AI_EVENT_EXPLOSION:
        return 6;
    case AI_EVENT_AMERICAN_VOICE:
    case AI_EVENT_GERMAN_VOICE:
        return 3;
    case AI_EVENT_AMERICAN_URGENT:
    case AI_EVENT_GERMAN_URGENT:
        return 4;
    case AI_EVENT_MISC:
        return 1;
    case AI_EVENT_MISC_LOUD:
    case AI_EVENT_FOOTSTEP:
        return 2;
    case AI_EVENT_GRENADE:
        return 8;
    default:
        assert(!"PriorityForEventType: unknown ai_event type");
        return 0;
    }
}

const char *DebugStringForEvent(int iType)
{
    switch (iType) {
    case AI_EVENT_WEAPON_FIRE:
        return "weapon_fire";
    case AI_EVENT_WEAPON_IMPACT:
        return "weapon_impact";
    case AI_EVENT_EXPLOSION:
        return "explosion";
    case AI_EVENT_AMERICAN_VOICE:
        return "american_voice";
    case AI_EVENT_GERMAN_VOICE:
        return "german_voice";
    case AI_EVENT_AMERICAN_URGENT:
        return "american_urgent";
    case AI_EVENT_GERMAN_URGENT:
        return "german_urgent";
    case AI_EVENT_MISC:
        return "misc";
    case AI_EVENT_MISC_LOUD:
        return "misc_loud";
    case AI_EVENT_FOOTSTEP:
        return "footstep";
    case AI_EVENT_GRENADE:
        return "grenade";
    default:
        return "????";
    }
}

/*
===============
Actor::CuriousSound

Handles curious sound.
===============
*/
void Actor::CuriousSound(int iType, vec3_t sound_origin, float fDistSquared, float fMaxDistSquared)
{
    float fRangeFactor;
    int   iPriority;

    if (!m_bEnableEnemy) {
        return;
    }

    if (m_ThinkStates[THINKLEVEL_IDLE] != THINKSTATE_IDLE && m_ThinkStates[THINKLEVEL_IDLE] != THINKSTATE_CURIOUS) {
        return;
    }

    if (!m_bIsCurious) {
        // Added in 2.30
        return;
    }

    fRangeFactor = 1.0;
    if (fMaxDistSquared) {
        fRangeFactor = 4.0 / 3.0 - ((4.0 / 3.0 * fDistSquared) / fMaxDistSquared);
        if (fRangeFactor > 1) {
            fRangeFactor = 1;
        }
    }

    if ((fRangeFactor * m_fSoundAwareness) < random() * 100.0) {
        return;
    }

    RaiseAlertnessForEventType(iType);
    // get the priority
    iPriority = PriorityForEventType(iType);

    if (iPriority < m_iCuriousLevel) {
        return;
    }

    m_iCuriousLevel = iPriority;
    switch (iType) {
    case AI_EVENT_WEAPON_IMPACT:
        if (fDistSquared <= Square(192)) {
            SetCuriousAnimHint(1);
        }
        break;
    case AI_EVENT_EXPLOSION:
        if (fDistSquared <= Square(768)) {
            SetCuriousAnimHint(3);
        }
        break;
    case AI_EVENT_WEAPON_FIRE:
        if (fDistSquared <= Square(512)) {
            SetCuriousAnimHint(2);
        }
        break;
    default:
        SetCuriousAnimHint(5);
        break;
    }

    SetEnemyPos(sound_origin);

    EndCurrentThinkState();
    SetThinkState(THINKSTATE_CURIOUS, THINKLEVEL_IDLE);

    m_pszDebugState = DebugStringForEvent(iType);
}

/*
===============
Actor::WeaponSound

Handles weapon sound.
===============
*/
void Actor::WeaponSound(int iType, vec3_t sound_origin, float fDistSquared, float fMaxDistSquared, Entity *originator)
{
    Sentient *pOwner;

    if (originator->IsSubclassOfWeapon()) {
        pOwner = static_cast<Weapon *>(originator)->GetOwner();
    } else if (originator->IsSubclassOfProjectile()) {
        pOwner = static_cast<Projectile *>(originator)->GetOwner();
    } else if (originator->IsSubclassOfSentient()) {
        pOwner = static_cast<Sentient *>(originator);
    } else {
        char assertStr[16317] = {0};
        strcpy(assertStr, "\"Actor::WeaponSound: non-weapon made a weapon sound.\\n\"\n\tMessage: ");
        Q_strcat(assertStr, sizeof(assertStr), DumpCallTrace("class = %s", originator->getClassname()));
        assert(false && assertStr);

        return;
    }

    if (!pOwner) {
        return;
    }

    Sentient *pEnemy;

    pEnemy = pOwner;

    if (pOwner->m_Team == m_Team) {
        pEnemy = pOwner->m_Enemy;
    }

    if (pOwner->m_Team == m_Team && !pEnemy && pOwner->IsSubclassOfActor() && originator->IsSubclassOfWeapon()) {
        Actor  *pActor  = static_cast<Actor *>(pOwner);
        Weapon *pWeapon = static_cast<Weapon *>(originator);

        if (pActor->m_Think[THINKLEVEL_IDLE] == THINK_MACHINEGUNNER && pWeapon->aim_target) {
            if (pWeapon->aim_target->IsSubclassOfSentient()) {
                Sentient *pTarget = static_cast<Sentient *>(pWeapon->aim_target.Pointer());
                if (pTarget->m_Team == m_Team) {
                    pEnemy = pTarget;
                }
            } else if (!m_Team) {
                for (pEnemy = level.m_HeadSentient[TEAM_AMERICAN]; pEnemy; pEnemy = pEnemy->m_NextSentient) {
                    if ((pEnemy->origin - pWeapon->aim_target->centroid).lengthSquared() < Square(48)) {
                        break;
                    }
                }
            }
        }
    }

    if (pEnemy && m_PotentialEnemies.CaresAboutPerfectInfo(pEnemy) && NoticeShot(pOwner, pEnemy, sqrt(fDistSquared))) {
        if (pOwner->m_Team != m_Team) {
            m_PotentialEnemies.ConfirmEnemy(this, pOwner);
        }

        CuriousSound(iType, sound_origin, fDistSquared, fMaxDistSquared);
    }
}

/*
===============
Actor::FootstepSound

Handles footstep sound.
===============
*/
void Actor::FootstepSound(vec3_t sound_origin, float fDistSquared, float fMaxDistSquared, Entity *originator)
{
    if (!originator->IsSubclassOfSentient()) {
        char assertStr[16317] = {0};
        strcpy(assertStr, "\"'ai_event footstep' in a tiki used by something besides AI or player.\\n\"\n\tMessage: ");
        Q_strcat(assertStr, sizeof(assertStr), DumpCallTrace(""));
        assert(false && assertStr);
        return;
    }

    if (m_ThinkStates[THINKLEVEL_IDLE] != THINKSTATE_IDLE && m_ThinkStates[THINKLEVEL_IDLE] != THINKSTATE_CURIOUS) {
        return;
    }

    if (!m_bEnableEnemy) {
        return;
    }

    if (!NoticeFootstep(static_cast<Sentient *>(originator))) {
        return;
    }

    CuriousSound(AI_EVENT_FOOTSTEP, sound_origin, fDistSquared, fMaxDistSquared);
}

/*
===============
Actor::VoiceSound

Handles voice sound.
===============
*/
void Actor::VoiceSound(int iType, vec3_t sound_origin, float fDistSquared, float fMaxDistSquared, Entity *originator)
{
    bool bFriendly;

    if (m_ThinkStates[THINKLEVEL_IDLE] != THINKSTATE_IDLE && m_ThinkStates[THINKLEVEL_IDLE] != THINKSTATE_CURIOUS) {
        return;
    }

    if (!m_bEnableEnemy) {
        return;
    }

    switch (iType) {
    case AI_EVENT_AMERICAN_VOICE:
    case AI_EVENT_AMERICAN_URGENT:
        bFriendly = m_Team == TEAM_AMERICAN;
        break;
    case AI_EVENT_GERMAN_VOICE:
    case AI_EVENT_GERMAN_URGENT:
        bFriendly = m_Team == TEAM_GERMAN;
        break;
    default:
        break;
    }

    if (!bFriendly) {
        CuriousSound(iType, sound_origin, fDistSquared, fMaxDistSquared);
    } else if (NoticeVoice(static_cast<Sentient *>(originator))) {
        CuriousSound(iType, sound_origin, fDistSquared, fMaxDistSquared);
    }
}

/*
===============
Actor::GrenadeNotification

Handles grenade notification.
===============
*/
void Actor::GrenadeNotification(Entity *originator)
{
    // HZM coop [anim-eng] developer 1: why an actor did or did not take a grenade it was told about (the stock grenade test)
    if (developer->integer && originator && originator->IsSubclassOfProjectile() && !m_pGrenade) {
        gi.Printf("^~^~^ EAGRNOTE ent %d fov %d areas %d see %d curious %d enemyok %d lock %d think %d\n", entnum,
                  InFOV(originator) ? 1 : 0, AreasConnected(originator) ? 1 : 0, CanSee(originator, 0, 0, false) ? 1 : 0,
                  m_bIsCurious ? 1 : 0, m_bEnableEnemy ? 1 : 0, m_bLockThinkState ? 1 : 0, (int)CurrentThink());
    }
    // HZM coop [bug-11947] only an ENEMY's grenade (or an ownerless one) is noticed. Stock had no owner test: the
    // thrower saw his OWN grenade after fire_grenade and took the grenade-avoid think, which cut the release clip's
    // tail and the rearm clip (disc 2277 / 2278, stock grenade_weapon_rearm) every throw. A teammate's grenade is
    // skipped too: the coop same-team damage filter (Sentient::ArmorDamage) makes it harmless to him, and a
    // squadmate who took it would hand it back to the thrower through EventShareGrenade 0.5 s later.
    if (!m_pGrenade && originator && originator->IsSubclassOfProjectile()) {
        Projectile *ownProj = static_cast<Projectile *>(originator);
        Entity     *ownEnt  = (ownProj->owner != ENTITYNUM_NONE) ? G_GetEntity(ownProj->owner) : NULL;
        if (ownEnt && (ownEnt == this
                       || (ownEnt->IsSubclassOfSentient() && static_cast<Sentient *>(ownEnt)->m_Team == m_Team))) {
            if (developer->integer) {
                gi.Printf("^~^~^ EAGRNOTE ent %d skip friendly grenade owner %d\n", entnum, ownEnt->entnum);
            }
            return;
        }
    }
    if (!m_pGrenade && CanSeeFOV(originator) && originator->IsSubclassOfProjectile()) {
        Projectile *proj          = static_cast<Projectile *>(originator);
        Entity     *projOwner     = NULL;
        Sentient   *sentientOwner = NULL;

        SetGrenade(originator);
        PostEvent(EV_Actor_ShareGrenade, 0.5f);

        if (proj->owner != ENTITYNUM_NONE) {
            projOwner = G_GetEntity(proj->owner);
        }

        if (projOwner && projOwner->IsSubclassOfSentient()) {
            sentientOwner = static_cast<Sentient *>(projOwner);
        }

        if (!sentientOwner || sentientOwner->m_Team != m_Team) {
            Anim_Say(STRING_ANIM_SAY_GRENADE_SIGHTED_SCR, 0, true);
        }
    }

    if (m_pGrenade == originator) {
        float  fTimeLand;
        float  fVelDivGrav;
        vec2_t vLand;
        vec2_t vMove;

        // HZM coop [flbehav bug-12102] the time the grenade takes to fall to this actor's height:
        // z0 + v t - g t^2 / 2 = z  ->  t = v / g + sqrt((v / g)^2 + 2 (z0 - z) / g). Stock squared the height
        // (Square(z0 - z) / g), so a grenade first seen in the thrower's hand, 50-200u above the man, was predicted to
        // land 500-2300u away: every actor fled it as "far" (Begin_Grenade, >= 256u) and none ever returned, kicked or
        // dived on one (QA r2: 20 throws among Frontline soldiers, 0 reactions). The ping re-broadcasts every loop, so
        // the corrected point keeps following the real arc. A negative radicand (already below him) lands at once
        float fGrav = sv_gravity->value * m_pGrenade->gravity;
        float fRad;

        fVelDivGrav = originator->velocity[2] / fGrav;
        fRad        = Square(fVelDivGrav) + 2.0f * (originator->origin[2] - origin[2]) / fGrav;
        fTimeLand   = fVelDivGrav + (fRad > 0.0f ? sqrt(fRad) : 0.0f);
        if (fTimeLand < 0.0f) {
            fTimeLand = 0.0f;
        }

        VectorMA2D(originator->origin, fTimeLand, originator->velocity, vLand);
        VectorSub2D(m_vGrenadePos, vLand, vMove);

        if (VectorLength2DSquared(vMove) > Square(4)) {
            VectorCopy2D(vLand, m_vGrenadePos);
            m_vGrenadePos[2]  = origin[2];
            m_bGrenadeBounced = true;
        }
    }
}

/*
===============
Actor::SetGrenade

Set current grenade.
===============
*/
void Actor::SetGrenade(Entity *pGrenade)
{
    m_pGrenade          = pGrenade;
    m_bGrenadeBounced   = true;
    m_iFirstGrenadeTime = level.inttime;
    m_vGrenadePos       = pGrenade->origin;
}

/*
===============
Actor::UpdateBadPlaces

Update bad places, with a new path
===============
*/
void Actor::UpdateBadPlaces(void)
{
    m_iBadPlaceIndex = 0;
    if (m_bIgnoreBadPlace) {
        return;
    }

    if (PathExists()) {
        m_Path.ReFindPath(origin, this);
    }

    m_iBadPlaceIndex = level.GetNearestBadPlace(origin, 64, 1 << m_Team);
}

/*
===============
Actor::NotifySquadmateKilled

Handle squadmate killed notification.
===============
*/
void Actor::NotifySquadmateKilled(Sentient *pSquadMate, Sentient *pAttacker)
{
    Vector vDelta;
    float  fSquareDist;
    bool   bCanSee;

    if (!m_PotentialEnemies.CaresAboutPerfectInfo(pAttacker)) {
        return;
    }

    vDelta      = pSquadMate->origin - origin;
    fSquareDist = vDelta.lengthSquared();
    if (fSquareDist > Square(m_fSight)) {
        return;
    }

    bCanSee = false;
    if (AreasConnected(pSquadMate)) {
        bCanSee = G_SightTrace(
            VirtualEyePosition(),
            vec_zero,
            vec_zero,
            pSquadMate->EyePosition(),
            this,
            pSquadMate,
            MASK_AI_CANSEE,
            false,
            "Actor::NotifySquadmateKilled"
        );
    }

    if (!bCanSee) {
        if (fSquareDist > Square(768)) {
            return;
        }

        if (origin.z > pSquadMate->origin.z) {
            if (!m_Path.DoesTheoreticPathExist(origin, pSquadMate->origin, this, 1536, NULL, 0)) {
                return;
            }
        } else {
            if (!m_Path.DoesTheoreticPathExist(pSquadMate->origin, origin, this, 1536, NULL, 0)) {
                return;
            }
        }
    }

    m_PotentialEnemies.ConfirmEnemy(this, pAttacker);
}

/*
===============
Actor::RaiseAlertnessForEventType

Raise alertness(enemy notice) for specifc event.
===============
*/
void Actor::RaiseAlertnessForEventType(int iType)
{
    switch (iType) {
    case AI_EVENT_WEAPON_FIRE:
        RaiseAlertness(0.2f);
        break;
    case AI_EVENT_WEAPON_IMPACT:
        RaiseAlertness(0.1f);
        break;
    case AI_EVENT_EXPLOSION:
        RaiseAlertness(0.4f);
        break;
    case AI_EVENT_AMERICAN_VOICE:
    case AI_EVENT_AMERICAN_URGENT:
        if (m_Team == TEAM_GERMAN) {
            RaiseAlertness(0.25f);
        }
        break;
    case AI_EVENT_GERMAN_VOICE:
    case AI_EVENT_GERMAN_URGENT:
        if (m_Team == TEAM_AMERICAN) {
            RaiseAlertness(0.25);
        }
        break;
    case AI_EVENT_MISC:
        RaiseAlertness(0.02f);
        break;
    case AI_EVENT_MISC_LOUD:
    case AI_EVENT_FOOTSTEP:
        RaiseAlertness(0.05f);
        break;
    case AI_EVENT_GRENADE:
        RaiseAlertness(0.04f);
        break;
    default:
        char assertStr[16317] = {0};
        strcpy(assertStr, "\"Actor::RaiseAlertnessForEventType: unknown event type\\n\"\n\tMessage: ");
        Q_strcat(assertStr, sizeof(assertStr), DumpCallTrace(""));
        assert(false && assertStr);
        return;
        break;
    }
}

/*
===============
Actor::RaiseAlertness

Lower enemy notice time by fAmount.
===============
*/
void Actor::RaiseAlertness(float fAmount)
{
    if (fAmount > m_fNoticeTimeScale * (2.0 / 3.0)) {
        fAmount = m_fNoticeTimeScale * (2.0 / 3.0);
    }

    m_fNoticeTimeScale -= fAmount;
}

/*
===============
Actor::NoticeShot

Returns true if shooter is an enemy.
Otherwise the shooter is a team mate and target is registered an enemy if he's visible/reachable.
===============
*/
bool Actor::NoticeShot(Sentient *pShooter, Sentient *pTarget, float fDist)
{
    if (pShooter->m_Team != m_Team) {
        return true;
    }

    m_bEnemyIsDisguised = false;

    if (pTarget) {
        if (DoesTheoreticPathExist(pShooter->origin, fDist * 1.5f)
            || CanSee(pTarget, 0, world->farplane_distance * 0.828, false)) {
            m_PotentialEnemies.ConfirmEnemy(this, pTarget);
        }
    }

    return false;
}

/*
===============
Actor::NoticeFootstep

Returns true if actor should notice this footstep sound (pedestrian is not visible for actor).
Otherwise returns false.
===============
*/
bool Actor::NoticeFootstep(Sentient *pPedestrian)
{
    if (m_Team == pPedestrian->m_Team || pPedestrian->m_bIsDisguised) {
        return false;
    }

    return !CanSeeFOV(pPedestrian);
}

/*
===============
Actor::NoticeVoice

Returns true if actor should notice this voice sound (vocalist is not visible for actor).
Otherwise returns false.
===============
*/
bool Actor::NoticeVoice(Sentient *pVocallist)
{
    return !IsSquadMate(pVocallist) && !CanSeeFOV(pVocallist);
}

/*
===============
Actor::ValidGrenadePath

Returns true if grenade trajectory is valid.
i.e grenade can get from vFrom to vTo with vVel with any obstacles.
===============
*/
bool Actor::ValidGrenadePath(const Vector& vFrom, const Vector& vTo, Vector& vVel)
{
    vec3_t  mins, maxs;
    Vector  vPoint1, vPoint2, vPoint3;
    float   fTime, fTimeLand;
    trace_t trace;
    float   fGravity;

    VectorSet(mins, -4, -4, -4);
    VectorSet(maxs, 4, 4, 4);

    if (vVel.lengthSquared() > Square(768)) {
        return false;
    }

    fGravity = sv_gravity->value * 0.8f;

    fTime = vVel.z / fGravity * 0.5f;

    vPoint1.x = vVel.x * fTime + vFrom.x;
    vPoint1.y = vVel.y * fTime + vFrom.y;
    vPoint1.z = vVel.z * fTime * 0.75 + vFrom.z;
    maxs[2]   = fGravity / 8.0f * fTime * fTime + 4.0f;

    if (ai_debug_grenades->integer) {
        G_DebugLine(vFrom, vPoint1, 1.0, 0.5, 0.5, 1.0);
    }

    if (!G_SightTrace(vFrom, mins, maxs, vPoint1, this, NULL, MASK_GRENADEPATH, false, "Actor::ValidGrenadePath 1")) {
        return false;
    }

    fTime *= 2;
    vPoint2.x = vVel.x * fTime + vFrom.x;
    vPoint2.y = vVel.y * fTime + vFrom.y;
    vPoint2.z = vVel.z * fTime * 0.5 + vFrom.z;

    if (ai_debug_grenades->integer) {
        G_DebugLine(vPoint1, vPoint2, 1.0, 0.5, 0.5, 1.0);
    }

    if (!G_SightTrace(vPoint1, mins, maxs, vPoint2, this, NULL, MASK_GRENADEPATH, false, "Actor::ValidGrenadePath 2")) {
        return false;
    }

    if (fabs(vVel.x) > fabs(vVel.y)) {
        fTimeLand = (vTo.x - vFrom.x) / vVel.x;
    } else {
        fTimeLand = (vTo.y - vFrom.y) / vVel.y;
    }

    maxs[2] = fGravity / 32.f * (fTimeLand - fTime) * (fTimeLand - fTime) + 4;
    fTime   = (fTime + fTimeLand) * 0.5f;

    vPoint3.x = vVel.x * fTime + vFrom.x;
    vPoint3.y = vVel.y * fTime + vFrom.y;
    vPoint3.z = vFrom.z + (vVel.z - fGravity * 0.5 * fTime) * fTime;

    if (ai_debug_grenades->integer) {
        G_DebugLine(vPoint2, vPoint3, 1.0, 0.5, 0.5, 1.0);
    }
    if (!G_SightTrace(vPoint2, mins, maxs, vPoint3, this, NULL, MASK_GRENADEPATH, false, "Actor::ValidGrenadePath 3")) {
        return false;
    }
    if (ai_debug_grenades->integer) {
        G_DebugLine(vPoint3, vTo, 1.0, 0.5, 0.5, 1.0);
    }

    trace = G_Trace(vPoint3, mins, maxs, vTo, this, MASK_GRENADEPATH, false, "Actor::ValidGrenadePath 4");
    if (!trace.allsolid) {
        if (!trace.ent) {
            return true;
        }

        if (trace.ent->entity->IsSubclassOfSentient() && static_cast<Sentient *>(trace.ent->entity)->m_Team != m_Team) {
            return true;
        }
    }

    if (trace.entityNum != ENTITYNUM_WORLD || trace.plane.normal[2] < 0.999f) {
        return false;
    }

    return true;
}

/*
===============
Actor::CalcThrowVelocity

Calculates required grenade throw velocity to get grenade from vFrom to vTo.
===============
*/
Vector Actor::CalcThrowVelocity(const Vector& vFrom, const Vector& vTo)
{
    Vector vDelta;
    float  fHorzDistSquared, fDistance;
    float  fVelHorz, fVelVert;

    vDelta           = vTo - vFrom;
    fHorzDistSquared = vDelta.lengthXYSquared();
    fDistance        = sqrt(fHorzDistSquared + Square(vDelta.z));

    // original irl equation: v10 = sqrt(fGravity * 0.5 * fHorzDistSquared / (fDistance * trigMult ))
    // trigMult = (cos(th)/ tan(al) - sin(th)/tanSquared(al))
    // al = inital velocity angle with ground plane.
    // th = angle between vDelta and ground plane.
    // mohaa devs decided to let trigMult be 1, for the sake of simplicity I guess.
    fVelVert = sqrt(sv_gravity->value * 0.8f * 0.5f * fHorzDistSquared / fDistance);

    // no I dea what this means.
    // maybe it's related to their angle choice.
    // calculates the 1/distanceSquared necessary for fOOTime calculation.
    fVelHorz = sqrt((fDistance + vDelta.z) / (fDistance - vDelta.z) / fHorzDistSquared) * fVelVert;

    // 1/(speed * sqrt(1/distanceSquared))
    // 1/(speed * 1/distance)
    // 1/(1/time)
    // time
    return Vector(vDelta.x * fVelHorz, vDelta.y * fVelHorz, fVelVert);
}

/*
===============
Actor::CanThrowGrenade

Returns required velocity to throw grenade from vFrom to vTo.
Or vec_zero if it's not possible.
===============
*/
// HZM coop [2026-08-28] GRENADE TRACE LOG. ai_debug_grenades only ever fed G_DebugLine, and
// R_DrawDebugLines is #if 0 in renderergl2 (tr_main.c:2120) - the renderer this project ships - so the
// only tool for this bug drew into nothing. It is also CVAR_CHEAT, which a listen server clamps
// (bug-1156). This prints instead, on a plain archive cvar, with the ^~^~^ prefix the project's log
// parsers already key on. Eight hypotheses for 'AI grenades land at their own feet' were refuted by
// inspection, so the next step is observing a real bad throw rather than guessing a ninth.
bool CoopGrenLog(void)
{
    static cvar_t *pGD = NULL;
    if (!pGD) { pGD = gi.Cvar_Get("coop_grenDebug", "0", CVAR_ARCHIVE); }
    return pGD->integer != 0;
}

Vector Actor::CanThrowGrenade(const Vector& vFrom, const Vector& vTo)
{
    Vector vVel;

    vVel = CalcThrowVelocity(vFrom, vTo);
    if (vVel != vec_zero && ValidGrenadePath(vFrom, vTo, vVel)) {
        if (CoopGrenLog()) {
            gi.Printf("^~^~^ GREN OK   from(%.0f %.0f %.0f) to(%.0f %.0f %.0f) dist=%.0f vel=%.0f\n",
                      vFrom.x, vFrom.y, vFrom.z, vTo.x, vTo.y, vTo.z,
                      (vTo - vFrom).length(), vVel.length());
        }
        return vVel;
    } else {
        if (CoopGrenLog()) {
            gi.Printf("^~^~^ GREN VETO from(%.0f %.0f %.0f) to(%.0f %.0f %.0f) dist=%.0f reason=%s\n",
                      vFrom.x, vFrom.y, vFrom.z, vTo.x, vTo.y, vTo.z, (vTo - vFrom).length(),
                      (vVel == vec_zero) ? "no-arc" : "path-blocked");
        }
        return vec_zero;
    }
}

/*
===============
Actor::CalcRollVelocity

Calculates required grenade roll velocity to get grenade from vFrom to vTo.
Roll here means a low toss.
===============
*/
Vector Actor::CalcRollVelocity(const Vector& vFrom, const Vector& vTo)
{
    Vector vDelta;
    float  fVelVert;
    float  fOOTime;

    // you must throw from above.
    // start point must be above (higher) than end point.
    if (vTo.z >= vFrom.z) {
        return vec_zero;
    }

    vDelta = vTo - vFrom;
    // Required down velocity to hit the ground twice as fast as freefall time.
    fVelVert = sqrt(-vDelta.z * sv_gravity->value * 0.8f);

    // accel = speed / time, hence : time = speed / accel, 0.21961521 is an arbitary scalar.
    // since the scalar is way less than 1, it will take more time to hit the ground than to arrive to target dest.
    // this is kinda like a low toss rather than a roll. if I understand correctly.
    fOOTime = sv_gravity->value * 0.8f * 0.21961521f / fVelVert;

    // speed = distance / time
    return Vector(vDelta.x * fOOTime, vDelta.y * fOOTime, fVelVert);
}

/*
===============
Actor::CanRollGrenade

Returns required velocity to roll grenade from vFrom to vTo.
Or vec_zero if it's not possible.
Roll here means a low toss.
===============
*/
Vector Actor::CanRollGrenade(const Vector& vFrom, const Vector& vTo)
{
    Vector vVel;

    vVel = CalcRollVelocity(vFrom, vTo);

    if (vVel != vec_zero && ValidGrenadePath(vFrom, vTo, vVel)) {
        return vVel;
    } else {
        return vec_zero;
    }
}

/*
===============
Actor::CanTossGrenadeThroughHint

Returns true if actor can toss grenade through specified hint.
pvVel and peMode are modified.
===============
*/
bool Actor::CanTossGrenadeThroughHint(
    GrenadeHint *pHint, const Vector& vFrom, const Vector& vTo, bool bDesperate, Vector *pvVel, eGrenadeTossMode *peMode
)
{
    Vector vDelta;
    float  fHeight;
    float  fDistSquared, fDist;
    float  fRangeSquared, fRange;
    float  fVelHorz, fVelVert;
    float  fTemp;
    float  fAngle;
    bool   bSuccess;
    float  fGravity;

    fGravity = sv_gravity->value * 0.8f;

    if (bDesperate) {
        vDelta = pHint->origin - vFrom;

        fDistSquared = vDelta.lengthXYSquared();
        if (!fDistSquared) {
            return false;
        }

        fDist         = sqrt(fDistSquared);
        fRangeSquared = vDelta.z * vDelta.z + fDistSquared;
        fRange        = sqrt(fRangeSquared);
        fHeight       = fGravity * fDistSquared / Square(768) + vDelta.z;

        if (fabs(fHeight) > fabs(fRange)) {
            return false;
        }

        fAngle   = (asin(fHeight / fRange) + atan(vDelta.z / fDist)) * 0.5f;
        fVelVert = sin(fAngle) * 768.f;
        fVelHorz = 768.f / fDist * cos(fAngle);

        pvVel->x = fVelHorz * vDelta.x;
        pvVel->y = fVelHorz * vDelta.y;
        pvVel->z = fVelVert;

        *peMode  = AI_GREN_TOSS_HINT;
        bSuccess = ValidGrenadePath(vFrom, pHint->origin, *pvVel);
    } else {
        vDelta       = pHint->origin - vFrom;
        fDistSquared = vDelta.lengthXYSquared();
        fDist        = sqrt(fDistSquared);

        vDelta        = vTo - vFrom;
        fRangeSquared = vDelta.x * vDelta.x + vDelta.y * vDelta.y;
        fRange        = sqrt(fRangeSquared);
        fHeight       = vDelta.z * fRange - vDelta.z * fDist;

        if (!fHeight) {
            return false;
        }

        fHeight  = 1.f / fHeight;
        fVelHorz = (fRange - fDist) * fHeight;
        if (fVelHorz <= 0) {
            return false;
        }

        fTemp    = sqrt(fGravity * 0.5f * fDist * fRange * fVelHorz);
        fVelVert = (fRangeSquared * vDelta.z - fDistSquared * vDelta.z) * fGravity * 0.5f / fTemp * fHeight;
        fVelHorz = fTemp / fDist;

        pvVel->x = (pHint->origin.x - vFrom.x) * fVelHorz;
        pvVel->y = (pHint->origin.y - vFrom.y) * fVelHorz;
        pvVel->z = fVelVert;

        *peMode = AI_GREN_TOSS_HINT;

        bSuccess = ValidGrenadePath(vFrom, pHint->origin, *pvVel);
    }

    return bSuccess;
}

/*
===============
Actor::GrenadeThrowPoint

Returns real grenade throw point.
===============
*/
Vector Actor::GrenadeThrowPoint(const Vector& vFrom, const Vector& vDelta, const_str csAnim)
{
    vec2_t axis;

    VectorCopy2D(vDelta, axis);
    VectorNormalize2D(axis);

    switch (csAnim) {
    case STRING_ANIM_GRENADEKICK_SCR:
        return Vector(vFrom.x, vFrom.y, vFrom.z + 8);
    case STRING_ANIM_GRENADETHROW_SCR:
    case STRING_ANIM_GRENADETOSS_SCR:
        return Vector(
            axis[0] * -34.0 + vFrom.x - axis[1] * -8.0, axis[1] * -34.0 + vFrom.y + axis[0] * -8.0, vFrom.z + 52
        );
    case STRING_ANIM_GRENADERETURN_SCR:
        return Vector(
            axis[0] * 25.0 + vFrom.x - axis[1] * -2.0, axis[1] * 25.0 + vFrom.y + axis[0] * -2.0, vFrom.z + 89
        );
        break;
    default:
        return vFrom + Vector(0, 0, 80);
    }
}

/*
===============
Actor::CalcKickVelocity

Calculates required grenade kick velocity.
===============
*/
Vector Actor::CalcKickVelocity(Vector& vDelta, float fDist) const
{
    float fScale = sqrt(sv_gravity->value * 0.8f * 0.5f / (fDist * 0.57735032 - vDelta.z));

    return Vector(vDelta.x * fScale, vDelta.y * fScale, fDist * 0.57735032 * fScale);
}

/*
===============
Actor::CanKickGrenade

Returns true if actor can kick grenade from vFrom to vTo.
Or false if it's not possible.
pvVel is changed.
===============
*/
// HZM coop [anim-eng] why the stock kick test refused a disc soldier (developer 1 only; the straight kick film)
static void CoopKickWhy(Actor *a, const char *why, const Vector& vFrom, const Vector& vTo)
{
    if (developer->integer) { // every actor (stock fix test)
        gi.Printf("^~^~^ EAGRKICKNO ent %d %s from(%.0f %.0f %.0f) to(%.0f %.0f %.0f) dist %.0f\n", a->entnum, why, vFrom.x, vFrom.y,
                  vFrom.z, vTo.x, vTo.y, vTo.z, (vTo - vFrom).lengthXY());
    }
}

bool Actor::CanKickGrenade(Vector& vFrom, Vector& vTo, Vector& vFace, Vector *pvVel)
{
    Vector vDelta, vStart, vEnd;
    float  fDist, fScale;

    if (sv_gravity->value <= 0) {
        return false;
    }

    vStart = GrenadeThrowPoint(vFrom, vFace, STRING_ANIM_GRENADEKICK_SCR);
    vDelta = vTo - vStart;
    if (vDelta.z >= 0) {
        CoopKickWhy(this, "enemy-not-below", vFrom, vTo);
        return false;
    }

    if (DotProduct(vDelta, vFace) < 0) {
        CoopKickWhy(this, "enemy-behind", vFrom, vTo);
        return false;
    }

    fDist = VectorLength2D(vDelta);
    if (fDist < 256 || fDist >= (255401.28f / sv_gravity->value * 0.8f + 192.f)) {
        CoopKickWhy(this, "dist", vFrom, vTo);
        return false;
    }

    if (fDist < 512) {
        fScale = 192.0f / fDist + 0.25f;
    } else {
        fScale = 1.0f - 192.0f / fDist;
    }

    vDelta.x *= fScale;
    vDelta.y *= fScale;
    vEnd = vStart + vDelta;

    *pvVel = CalcKickVelocity(vDelta, fDist);

    if (*pvVel == vec_zero || !ValidGrenadePath(vStart, vEnd, *pvVel)) {
        CoopKickWhy(this, "path", vFrom, vTo);
        return false;
    }

    return true;
}

/*
===============
Actor::GrenadeWillHurtTeamAt

Returns true if grenade will hurt team at vTo.
===============
*/
bool Actor::GrenadeWillHurtTeamAt(const Vector& vTo)
{
    Sentient *pSquadMate;
    for (pSquadMate = m_pNextSquadMate; pSquadMate != this; pSquadMate = pSquadMate->m_pNextSquadMate) {
        // HZM coop [user 07-12]: was length() < 65536 - i.e. "any squadmate within 65,536 UNITS (the whole
        // map) makes this grenade unsafe". Since actors auto-merge into squads at the first shots, that
        // vetoed effectively EVERY offensive grenade throw AND the grenade kick/return chain (this same
        // check gates actor_grenade.cpp before the kick/return branches). The intended test is clearly a
        // 256-unit blast-safety radius: 256^2 = 65536 -> lengthSquared().
        if ((pSquadMate->origin - vTo).lengthSquared() < 65536) {
            return true;
        }
    }

    return false;
}

/*
===============
Actor::CanGetGrenadeFromAToB

Returns true if actor can get a grenade from vFrom to vTo.
pvVel is the kick/roll/throw velocity.
peMode is the possible toss mode.
===============
*/
bool Actor::CanGetGrenadeFromAToB(
    const Vector& vFrom, const Vector& vTo, bool bDesperate, Vector *pvVel, eGrenadeTossMode *peMode
)
{
    static constexpr unsigned int MAX_GRENADE_HINTS = 4;

    float        fRangeSquared;
    GrenadeHint *apHint[MAX_GRENADE_HINTS];
    int          nHints;
    int          i;
    Vector       vDelta;
    Vector       vAxisX, vAxisY;
    Vector       vStart;
    Vector       vHint;
    float        fDot;

    if (sv_gravity->value <= 0) {
        return false;
    }

    vDelta        = vTo - vFrom;
    fRangeSquared = vDelta.lengthSquared();

    if (fRangeSquared < Square(256)) {
        return false;
    }

    if (bDesperate) {
        vStart = GrenadeThrowPoint(vFrom, vDelta, STRING_ANIM_GRENADERETURN_SCR);
    }

    if (fRangeSquared < Square(1024)) {
        if (!bDesperate) {
            vStart = GrenadeThrowPoint(vFrom, vDelta, STRING_ANIM_GRENADETOSS_SCR);
        }

        *pvVel = CanRollGrenade(vStart, vTo);

        if (*pvVel != vec_zero) {
            *peMode = AI_GREN_TOSS_ROLL;
            return true;
        }

        if (!bDesperate) {
            vStart = GrenadeThrowPoint(vFrom, vDelta, STRING_ANIM_GRENADETHROW_SCR);
        }

        *pvVel = CanThrowGrenade(vStart, vTo);

        if (*pvVel != vec_zero) {
            *peMode = AI_GREN_TOSS_THROW;
            return true;
        }
    } else if (!bDesperate) {
        return false;
    }

    nHints = GrenadeHint::GetClosestSet(apHint, MAX_GRENADE_HINTS, vStart, Square(1024));

    for (i = 0; i < nHints; i++) {
        if (!bDesperate) {
            fDot = DotProduct2D(vHint, vDelta);
            if (fDot < 0) {
                continue;
            }

            if ((vHint.lengthXYSquared() * 0.9f * vDelta.lengthXYSquared()) >= (fDot * fDot)) {
                continue;
            }
        }

        vStart =
            GrenadeThrowPoint(vFrom, vHint, bDesperate ? STRING_ANIM_GRENADERETURN_SCR : STRING_ANIM_GRENADETOSS_SCR);
        if (CanTossGrenadeThroughHint(apHint[i], vStart, vTo, bDesperate, pvVel, peMode)) {
            return true;
        }
    }

    *peMode = AI_GREN_TOSS_NONE;
    return false;
}

/*
===============
Actor::DecideToThrowGrenade

Returns true if actor will throw grenade to vTo.
pvVel is the kick/roll/throw velocity.
peMode is the toss mode.
===============
*/
bool Actor::DecideToThrowGrenade(const Vector& vTo, Vector *pvVel, eGrenadeTossMode *peMode, bool bDesperate)
{
    if (!AmmoCount("grenade")) {
        return false;
    }

    if (GrenadeWillHurtTeamAt(vTo)) {
        return false;
    }

    return CanGetGrenadeFromAToB(origin, vTo, bDesperate, pvVel, peMode);
}

/*
===============
Actor::GenericGrenadeTossThink

Called when actor in grenade state.
i.e. actor noticed a grenade and must think fast.
===============
*/
void Actor::GenericGrenadeTossThink(void)
{
    Vector           vGrenadeVel = vec_zero;
    eGrenadeTossMode eGrenadeMode;

    if (m_Enemy && level.inttime >= m_iStateTime + 200) {
        if (CanGetGrenadeFromAToB(origin, m_Enemy->origin + m_Enemy->velocity, false, &vGrenadeVel, &eGrenadeMode)) {
            m_vGrenadeVel  = vGrenadeVel;
            m_eGrenadeMode = eGrenadeMode;
        }
        m_iStateTime = level.inttime;
    }

    SetDesiredYawDir(m_vGrenadeVel);
    ContinueAnimation();
}

/*
===============
Actor::Grenade_EventFire

Throw grenade animation
===============
*/
void Actor::Grenade_EventFire(Event *ev)
{
    Vector    dir;
    Vector    pos;
    float     speed;
    str       strGrenade;
    const_str csAnim;

    gi.Tag_NumForName(edict->tiki, "tag_weapon_right");

    if (m_eGrenadeMode == AI_GREN_TOSS_ROLL) {
        csAnim = STRING_ANIM_GRENADETOSS_SCR;
    } else {
        csAnim = STRING_ANIM_GRENADETHROW_SCR;
    }

    pos   = GrenadeThrowPoint(origin, orientation[0], csAnim);
    dir   = m_vGrenadeVel;

    // The one measurement that separates the surviving theories: where the grenade ACTUALLY leaves
    // versus the point its path was validated from. A large offset means the launch point moved
    // between decision and throw; a near-zero velocity means the decision never produced an arc.
    if (CoopGrenLog()) {
        gi.Printf("^~^~^ GREN FIRE origin(%.0f %.0f %.0f) spawn(%.0f %.0f %.0f) offset=%.0f vel=%.0f enemyDist=%.0f\n",
                  origin.x, origin.y, origin.z, pos.x, pos.y, pos.z,
                  (pos - origin).length(), dir.length(),
                  m_Enemy ? (m_Enemy->origin - origin).length() : -1.0f);
    }
    speed = dir.normalize();

    if (g_protocol >= PROTOCOL_MOHTA_MIN) {
        // Added in 2.30
        switch (m_iNationality) {
        case ACTOR_NATIONALITY_ITALIAN:
            strGrenade = "models/projectiles/Bomba_ai.tik";
            break;
        case ACTOR_NATIONALITY_RUSSIAN:
            strGrenade = "models/projectiles/Russian_F1_grenade_ai.tik";
            break;
        case ACTOR_NATIONALITY_BRITISH:
            strGrenade = "models/projectiles/Mills_grenade_ai.tik";
            break;
        case ACTOR_NATIONALITY_AMERICAN:
            strGrenade = "models/projectiles/M2FGrenade_ai.tik";
            break;
        case ACTOR_NATIONALITY_GERMAN:
            strGrenade = "models/projectiles/steilhandgranate_ai.tik";
            break;
        default:
            // fallback to team
            if (m_Team != TEAM_GERMAN) {
                strGrenade = "models/projectiles/M2FGrenade_ai.tik";
            } else {
                strGrenade = "models/projectiles/steilhandgranate_ai.tik";
            }
            break;
        }
    } else {
        if (m_Team != TEAM_GERMAN) {
            strGrenade = "models/projectiles/M2FGrenade.tik";
        } else {
            strGrenade = "models/projectiles/steilhandgranate.tik";
        }
    }

    ProjectileAttack(pos, dir, this, strGrenade, 0, speed);
    UseAmmo("grenade", 1);
}

/*
===============
Actor::EventSetTurret
===============
*/
void Actor::EventSetTurret(Event *ev)
{
    Listener *l = ev->GetListener(1);
    if (l && l->isSubclassOf(TurretGun)) {
        m_pTurret = (TurretGun *)l;
    }
}

/*
===============
Actor::EventGetTurret
===============
*/
void Actor::EventGetTurret(Event *ev)
{
    ev->AddListener(m_pTurret);
}

/*
===============
Actor::EventGetAmmoGrenade
===============
*/
void Actor::EventGetAmmoGrenade(Event *ev)
{
    ev->AddInteger(AmmoCount("grenade"));
}

/*
===============
Actor::EventSetAmmoGrenade
===============
*/
void Actor::EventSetAmmoGrenade(Event *ev)
{
    GiveAmmo("grenade", ev->GetInteger(1));
}

/*
===============
Actor::EventEnableEnemy
===============
*/
void Actor::EventEnableEnemy(Event *ev)
{
    m_bDesiredEnableEnemy = ev->GetBoolean(1);
}

/*
===============
Actor::EventEnablePain
===============
*/
void Actor::EventEnablePain(Event *ev)
{
    m_bEnablePain = ev->GetBoolean(1);
    if (!m_bEnablePain) {
        SetThinkState(THINKSTATE_VOID, THINKLEVEL_PAIN);
    }
}

/*
===============
Actor::EventActivate
===============
*/
void Actor::EventActivate(Event *ev)
{
    m_bPatrolWaitTrigger = false;
    Unregister(STRING_TRIGGER);
}

/*
===============
Actor::EventInterruptPoint
===============
*/
void Actor::EventInterruptPoint(Event *ev)
{
    GlobalFuncs_t *interrupt = &GlobalFuncs[m_Think[m_ThinkLevel]];

    if (interrupt->PostShoot) {
        (this->*interrupt->PostShoot)();
    }
}

/*
===============
Actor::EventGetVisibilityThreshold
===============
*/
void Actor::EventGetVisibilityThreshold(Event *ev)
{
    ev->AddFloat(m_fVisibilityThreshold);
}

/*
===============
Actor::EventSetVisibilityThreshold
===============
*/
void Actor::EventSetVisibilityThreshold(Event *ev)
{
    float threshold;

    threshold = ev->GetFloat(1);

    if (threshold < 0 || threshold > 1) {
        ScriptError("DefaultNonVisLevel must be in range 0-1");
    }

    m_bHasVisibilityThreshold = true;
    m_fVisibilityThreshold    = threshold;
}

/*
===============
Actor::EventSetDefaultVisibilityThreshold
===============
*/
void Actor::EventSetDefaultVisibilityThreshold(Event *ev)
{
    float threshold;

    threshold = ev->GetFloat(1);

    if (threshold < 0 || threshold > 1) {
        ScriptError("DefaultNonVisLevel must be in range 0-1");
    }

    if (!m_bHasVisibilityThreshold) {
        m_fVisibilityThreshold = threshold;
    }
}

/*
===============
Actor::EventGetSuppressChance
===============
*/
void Actor::EventGetSuppressChance(Event *ev)
{
    ev->AddInteger(m_iSuppressChance);
}

/*
===============
Actor::EventSetSuppressChance
===============
*/
void Actor::EventSetSuppressChance(Event *ev)
{
    m_iSuppressChance = ev->GetInteger(1);
    if (m_iSuppressChance != ev->GetFloat(1)) {
        Com_Printf(
            "WARNING: suppresschance should be an integer in the range 0 - 100, was set to %g for entnum %i (%s)\n",
            (double)ev->GetFloat(1),
            entnum,
            TargetName().c_str()
        );
    }

    if (m_iSuppressChance > 100) {
        Com_Printf(
            "WARNING: suppresschance should be in the range 0 - 100, was set to %i for entnum %i (%s)\n",
            m_iSuppressChance,
            entnum,
            TargetName().c_str()
        );

        if (m_iSuppressChance >= 0) {
            m_iSuppressChance = 100;
        } else {
            m_iSuppressChance = 0;
        }
    }
}

/*
===============
Actor::EventAnimScript
===============
*/
void Actor::EventAnimScript(Event *ev)
{
    m_csAnimScript   = ev->GetConstString(1);
    m_bAnimScriptSet = true;
    m_AnimMode       = ANIM_MODE_NORMAL;

    SetThinkIdle(THINK_ANIM);
}

/*
===============
Actor::EventAnimScript_Scripted
===============
*/
void Actor::EventAnimScript_Scripted(Event *ev)
{
    m_csAnimScript   = ev->GetConstString(1);
    m_bAnimScriptSet = true;
    m_AnimMode       = ANIM_MODE_SCRIPTED;

    SetThinkIdle(THINK_ANIM);
}

/*
===============
Actor::EventAnimScript_Noclip
===============
*/
void Actor::EventAnimScript_Noclip(Event *ev)
{
    m_csAnimScript   = ev->GetConstString(1);
    m_bAnimScriptSet = true;
    m_AnimMode       = ANIM_MODE_NOCLIP;

    SetThinkIdle(THINK_ANIM);
}

/*
===============
Actor::EventAnimScript_Attached
===============
*/
void Actor::EventAnimScript_Attached(Event *ev)
{
    m_csAnimScript   = ev->GetConstString(1);
    m_bAnimScriptSet = true;
    m_AnimMode       = ANIM_MODE_ATTACHED;

    SetThinkIdle(THINK_ANIM);
}

/*
===============
Actor::EventReload_mg42
===============
*/
void Actor::EventReload_mg42(Event *ev)
{
    if (m_State != ACTOR_STATE_MACHINE_GUNNER_RELOADING) {
        if (m_State == ACTOR_STATE_MACHINE_GUNNER_READY) {
            m_bAnimScriptSet = true;
            TransitionState(ACTOR_STATE_MACHINE_GUNNER_RELOADING, 0);
        } else {
            Unregister(STRING_ANIMDONE);
        }
    }
}

/*
===============
Actor::CanMovePathWithLeash
===============
*/
bool Actor::CanMovePathWithLeash(void) const
{
    vec2_t delta;

    if (!PathExists()) {
        return false;
    }

    VectorSub2D(origin, m_vHome, delta);
    if (VectorLength2DSquared(delta) >= m_fLeashSquared && DotProduct2D(m_Path.CurrentDelta(), delta) >= 0) {
        return false;
    }

    return true;
}

/*
===============
Actor::MovePathWithLeash
===============
*/
bool Actor::MovePathWithLeash(void)
{
    if (!CanMovePathWithLeash()) {
        Anim_Aim();
        return false;
    }

    Anim_RunToInOpen(ANIM_MODE_PATH);
    FaceMotion();

    return true;
}

/*
===============
Actor::CoopLeansOverRail

HZM coop [sofix 2026-12-24] bug-14004: the disc's balcony man leans over his rail to aim and fire (clips fl_c14123 and
fl_c14124); the gun points 41 to 54 degrees down whatever the height of his enemy, and the original's round goes to the
enemy all the same. Here it followed the barrel, into the wall below him.
===============
*/
bool Actor::CoopLeansOverRail(void)
{
    const char *name;

    if (m_iMotionSlot < 0 || CurrentAnim(m_iMotionSlot) < 0) {
        return false;
    }

    name = AnimName(m_iMotionSlot);
    return name && (!Q_stricmpn(name, "fl_c14123", 9) || !Q_stricmpn(name, "fl_c14124", 9));
}

/*
===============
Actor::CoopDiscSpread

HZM coop [bug-14261] the scatter of a disc soldier's rounds round a player. Up to v1.10.115 his barrel stood 18 degrees
(middle value) beside the man he shot at in Sealed Orders and part of the rounds went there. Since bug-14004 they go where
he aims, and 1.8 times as many hit. The rounds still leave the barrel towards his target, only the scatter there is wider,
so that he hits as often as before. Measured per mission with men at fixed places. Not for guns named "Sniper", rockets and
mounted guns, which have their own rules, not against our soldiers. The G 43 of the discs has "airange sniper" but is an
ordinary soldier's rifle: go by the name, not by the range.
g_hzmDiscSpread 0 = the mission's own value, 1 = no change, any other number = that factor on every disc mission.
===============
*/
float Actor::CoopDiscSpread(void)
{
    static cvar_t *pSpread = NULL;
    Weapon        *weapon;

    if (!pSpread) {
        pSpread = gi.Cvar_Get("g_hzmDiscSpread", "0", 0);
    }

    if (!m_bCoopDiscRoot || CurrentThink() == THINK_MACHINEGUNNER) {
        return 1.0f;
    }

    weapon = GetActiveWeapon(WEAPON_MAIN);
    if (!weapon || weapon->GetFireType(FIRE_PRIMARY) != FT_BULLET
        || strstr(weapon->getName().c_str(), "Sniper")) {
        return 1.0f;
    }

    if (pSpread->value > 0.0f) {
        return pSpread->value;
    }

    if (!Q_stricmp(level.mapname.c_str(), "coop_fl_1_1")) {
        return 1.5f;
    }
    if (!Q_stricmp(level.mapname.c_str(), "coop_fl_1_3")) {
        return 1.5f;
    }
    if (!Q_stricmp(level.mapname.c_str(), "coop_fl_3_1")) {
        return 1.65f;
    }

    return 1.0f;
}

/*
===============
Actor::GunTarget
===============
*/
Vector Actor::GunTarget(bool bNoCollision, const vec3_t position, const vec3_t forward)
{
    static cvar_t  *aifSupressScatter = gi.Cvar_Get("g_aiSupressScatter", "2.0", 0);
    static cvar_t  *aifCoverFactor    = gi.Cvar_Get("g_aimcoverfactor", "0.80", 0);
    static cvar_t  *aiMaxDeviation    = gi.Cvar_Get("g_aimaxdeviation", "0.965", 0);
    static cvar_t  *aiMinAccuracy     = gi.Cvar_Get("g_aiminaccuracy", "0.33", 0);
    static cvar_t  *aiScatterWide     = gi.Cvar_Get("g_aiScatterWide", "16.0", 0);
    static cvar_t  *aiScatterHeight   = gi.Cvar_Get("g_aiScatterHeight", "45.0", 0);
    static cvar_t  *aiRanges[4];
    static qboolean doInit = true;
    float           fAccuracy, fCoverFactor;
    Vector          aimDir;

    fCoverFactor = mAccuracy * ((1.0 - m_fVisibilityAlpha) * aiMinAccuracy->value + m_fVisibilityAlpha);

    // HZM coop - REACTIVE SUPPRESSION: while bullets are cracking near this AI (m_fSuppressTime set in
    // BulletAttack when a player's rounds land close), degrade its aim so it sprays / keeps its head down,
    // letting you push or flank. coop_aiSuppress 0 = off; coop_aiSuppressAccuracy = aim multiplier (lower =
    // more suppressed).
    {
        static cvar_t *pSupOn  = gi.Cvar_Get("coop_aiSuppress", "1", CVAR_ARCHIVE);
        static cvar_t *pSupAcc = gi.Cvar_Get("coop_aiSuppressAccuracy", "0.2", CVAR_ARCHIVE);
        if (pSupOn->integer && level.time < m_fSuppressTime) {
            float k = pSupAcc->value;
            if (k < 0.0f) { k = 0.0f; } else if (k > 1.0f) { k = 1.0f; }
            fCoverFactor *= k;

            // ...and BREAK the stand-and-shoot: switch this AI's ATTACK behavior to seek COVER. The cover
            // think runs to the nearest valid cover node and fights from it; if the map has no cover node
            // near it (or within its leash), Cover_FindCover -> State_Cover_NewEnemy fall back to aiming in
            // place, so this is safe even on cover-less maps (no crash, no regression). Sticky: once you've
            // suppressed him he keeps fighting from cover for the rest of the engagement. Only the ATTACK
            // think changes - IDLE/patrol is untouched, so he returns to normal once the enemy is gone.
            // Mounted MGs (can't move) and scripted special-attack types are left alone. coop_aiSuppressCover 0 = off.
            static cvar_t *pSupCover = gi.Cvar_Get("coop_aiSuppressCover", "1", CVAR_ARCHIVE);
            if (pSupCover->integer && !m_bHzmNoForcedCover) { // HZM [eawire S53] noforcedcover actors keep their think
                eThinkNum cur = m_ThinkMap[THINKSTATE_ATTACK];
                if (cur != THINK_COVER && cur != THINK_MACHINEGUNNER && cur != THINK_WEAPONLESS
                    && cur != THINK_DOG_ATTACK && cur != THINK_ALARM
                    && cur != THINK_BALCONY_ATTACK) { // [bug-14245] he cannot leave his balcony
                    SetThink(THINKSTATE_ATTACK, THINK_COVER);
                }
            }
        }
    }

    if (doInit) {
        aiRanges[0] = gi.Cvar_Get("g_aishortrange", "500", 0);
        aiRanges[1] = gi.Cvar_Get("g_aimediumrange", "700", 0);
        aiRanges[2] = gi.Cvar_Get("g_ailongrange", "1000", 0);
        aiRanges[3] = gi.Cvar_Get("g_aisniperrange", "2200", 0);
        doInit      = false;
    }

    if (m_aimNode) {
        Vector centroid = m_aimNode->centroid;

        if (m_aimNode->IsSubclassOfActor()) {
            Actor *pActor = static_cast<Actor *>(m_aimNode.Pointer());
            if (pActor->IsOnFloor()) {
                centroid = m_aimNode->origin + Vector(0, 0, 12);
            }
        }

        aimDir = centroid - Vector(position);
        aimDir.normalize();

        if (DotProduct(forward, aimDir) < 0.866f) {
            return centroid;
        }
    }

    Vector dir = mTargetPos - EyePosition();
    dir.normalize();

    if (g_target_game > target_game_e::TG_MOH) {
        if (DotProduct(forward, dir) < aiMaxDeviation->value && !CoopLeansOverRail()) {
            Vector vOut;

            VectorMA(position, 2048, forward, vOut);

            return vOut;
        }
    }

    if (mTargetPos == vec_zero) {
        Vector vOut;

        AnglesToAxis(angles, orientation);

        vOut = Vector(orientation[0]) * 2048;
        vOut += EyePosition();

        return vOut;
    }

    Player *player = NULL;
    Weapon *weapon;
    float   scatterMult = 1.f;
    Vector  vPos;
    Vector  vDelta;

    if (m_Enemy) {
        if (!m_Enemy->IsSubclassOfPlayer() && fabs(m_Enemy->origin.z - origin.z) >= 128) {
            // half towards for the player
            scatterMult = 0.5f;
        }

        vDelta = m_Enemy->centroid - centroid;
        weapon = GetActiveWeapon(WEAPON_MAIN);
        if (weapon) {
            fAccuracy = vDelta.length() / aiRanges[weapon->mAIRange]->value;
            if (fAccuracy < 1) {
                fAccuracy = 1;
            }

            scatterMult = fAccuracy * 0.75f;
        }

        if (m_Enemy->IsSubclassOfPlayer()) {
            player = static_cast<Player *>(m_Enemy.Pointer());
            vPos   = player->centroid;

            if (!G_SightTrace(
                    GunPosition(), vec_zero, vec_zero, vPos, m_Enemy, this, MASK_CANSEE, false, "Actor::GunTarget 1"
                )) {
                fCoverFactor *= aifCoverFactor->value;
                vPos = m_Enemy->EyePosition();
            }
        }
    }

    if (m_State == ACTOR_STATE_TURRET_RETARGET_SNIPER_NODE) {
        scatterMult = aifSupressScatter->value;
    }

    Vector error(0, 0, 0);

    if (player) {
        scatterMult *= CoopDiscSpread();
    }

    fAccuracy = (1.0 - fCoverFactor) * 2 * scatterMult;
    if (fAccuracy < 0) {
        fAccuracy = 0;
    }

    if (player) {
        error[0] = fAccuracy * aiScatterWide->value * crandom();
        error[1] = fAccuracy * aiScatterWide->value * crandom();
        error[2] = fAccuracy * aiScatterHeight->value * crandom();
        vPos     = player->centroid;
    } else {
        error[0] = fAccuracy * 32.0 * crandom();
        error[1] = fAccuracy * 32.0 * crandom();
        error[2] = fAccuracy * 48.0 * crandom();
        vPos     = mTargetPos;
    }

    if (m_Enemy && m_Enemy->GetVehicleTank()) {
        vPos.z -= 128;
    }

    return vPos + error;
}

/*
===============
HZM coop [bug-14899, same class as bug-3306] A NAME IS NO REASON FOR A MAN WITHOUT A BODY

The model of a man is built from 'weapon|<name>|..|<tik>'. In a good part of the soldier tiks the uniform stands only inside
`case weapon "<name>"` blocks and there is no default: a name no block knows gave a head and two hands. The names a weapon is
GIVEN by ("StG44") are those of the blocks, the ones it is READ by ("stg 44", "kar98 - sniper") and the tik paths are not, and any
script that hands a read name back built such a man (global/spawner.scr, coop_mod/mg42_hack.scr).

CoopClothesName gives the name for the MODEL only, the weapon itself is not touched:
  1. the tik knows it: as it is, so nothing changes for a man who was right before
  2. the tik knows the same weapon under another name: that name
  3. the tik does not know the weapon: the clothes he has on, else "none", else the first block
Server side only: clients build what the model name says. coop_clothesFallback 0 = as before (not saved), coop_clothesLog 1 = a line for every man built.
===============
*/
#define COOP_CLOTHES_TIKS  128
#define COOP_CLOTHES_NAMES 16

typedef struct {
    char model[MAX_QPATH];
    int  num;
    char names[COOP_CLOTHES_NAMES][40];
} coopClothes_t;

static const coopClothes_t *CoopClothesOf(const char *model)
{
    static coopClothes_t tiks[COOP_CLOTHES_TIKS];
    static int           numTiks = 0;
    static int           nextTik = 0;
    coopClothes_t       *c;
    char                *buffer = NULL;
    char                *p;
    const char          *token;
    int                  i;

    for (i = 0; i < numTiks; i++) {
        if (!Q_stricmp(tiks[i].model, model)) {
            return &tiks[i];
        }
    }

    c = &tiks[nextTik];
    if (numTiks < COOP_CLOTHES_TIKS) {
        numTiks++;
    }
    nextTik = (nextTik + 1) % COOP_CLOTHES_TIKS;
    memset(c, 0, sizeof(*c));
    Q_strncpyz(c->model, model, sizeof(c->model));

    if (gi.FS_ReadFile(model, (void **)&buffer, qtrue) <= 0 || !buffer) {
        return c;
    }

    p = buffer;
    while (p) {
        token = COM_ParseExt(&p, qtrue);
        if (!token[0]) {
            break;
        }
        if (Q_stricmp(token, "case")) {
            continue;
        }
        token = COM_ParseExt(&p, qtrue);
        if (Q_stricmp(token, "weapon")) {
            continue;
        }
        // the values, up to the block: case weapon "a" "b" {
        while (p) {
            token = COM_ParseExt(&p, qtrue);
            if (!token[0] || !Q_stricmp(token, "{")) {
                break;
            }
            if (!Q_stricmp(token, "case")) {
                token = COM_ParseExt(&p, qtrue);
                if (Q_stricmp(token, "weapon")) {
                    break;
                }
                continue;
            }
            if (c->num < COOP_CLOTHES_NAMES) {
                Q_strncpyz(c->names[c->num++], token, sizeof(c->names[0]));
            }
        }
    }

    gi.FS_FreeFile(buffer);
    return c;
}

// small letters and digits of a weapon name, or of the file name of a weapon tik
static void CoopWeaponKey(const char *name, char *out, int size)
{
    const char *s = strrchr(name, '/');
    int         n = 0;

    s = s ? s + 1 : name;
    for (; *s && n < size - 1; s++) {
        if (!Q_stricmp(s, ".tik")) {
            break;
        }
        if (isalnum((unsigned char)*s)) {
            out[n++] = tolower((unsigned char)*s);
        }
    }
    out[n] = 0;
}

// Two names of one weapon: equal but for case, spaces and punctuation, or both in one line of this table. Whole names only, never
// a part of one: the scoped Kar98 is not a Kar98, and a gun that is in no line is another weapon
static qboolean CoopSameWeapon(const char *a, const char *b)
{
    static const char *same[][5] = {
        {"stg44",              "mp44",         NULL         }, // read "stg 44", file mp44.tik
        {"mauserkar98k",       "kar98",        NULL         }, // read as given, file kar98.tik
        {"mauserkar98dsniper", "kar98sniper",  NULL         }, // read "kar98 - sniper", file kar98sniper.tik
        {"walterp38",          "waltherp38",   "p38",   NULL}, // read "walther p38", file p38.tik
        {"panzerschrek",       "panzerschreck", NULL        }, // read "panzerschreck", file panzerschreck.tik
        {"thompson",           "thompsonsmg",  NULL         }, // read as given, file thompsonsmg.tik
        {"springfield03sniper", "springfield", NULL         }, // read as given, file springfield.tik
    };
    char ka[64], kb[64];
    int  i, k;

    CoopWeaponKey(a, ka, sizeof(ka));
    CoopWeaponKey(b, kb, sizeof(kb));
    if (!ka[0] || !kb[0]) {
        return qfalse;
    }
    if (!strcmp(ka, kb)) {
        return qtrue;
    }
    for (i = 0; i < (int)ARRAY_LEN(same); i++) {
        qboolean ha = qfalse, hb = qfalse;

        for (k = 0; same[i][k]; k++) {
            ha |= !strcmp(ka, same[i][k]);
            hb |= !strcmp(kb, same[i][k]);
        }
        if (ha && hb) {
            return qtrue;
        }
    }
    return qfalse;
}

// step: 0 his clothes do not hang on a weapon, 1 to 3 as above
static const char *CoopClothesName(const char *model, const char *name, const char *worn, int *step)
{
    const coopClothes_t *c = CoopClothesOf(model);
    int                  i;

    *step = 0;
    if (!c->num) {
        return name; // his clothes do not hang on a weapon
    }
    for (i = 0; i < c->num; i++) {
        if (!Q_stricmp(c->names[i], name)) {
            *step = 1;
            return name;
        }
    }
    *step = 2;
    for (i = 0; i < c->num; i++) {
        if (CoopSameWeapon(c->names[i], name)) {
            return c->names[i];
        }
    }
    *step = 3;
    for (i = 0; worn && worn[0] && i < c->num; i++) {
        if (!Q_stricmp(c->names[i], worn)) {
            return c->names[i];
        }
    }
    for (i = 0; i < c->num; i++) {
        if (!Q_stricmp(c->names[i], "none")) {
            return c->names[i];
        }
    }
    return c->names[0];
}

/*
===============
Actor::setModel
===============
*/
qboolean Actor::setModel(void)
{
    // HZM coop [user 2026-08-21] CLEAR THE SURFACE BITS ON A COMPOSITE REBUILD.
    //
    // s.surfaces[] is an INDEX-keyed bitfield (per-surface NODRAW + gore skin offset). This function
    // rebuilds the composite tiki name from weapon|headmodel|headskin|<path>, which changes the
    // SURFACE INDEX SPACE - index N is a different surface before and after. Nothing cleared the
    // bits across that change, so a NODRAW set to hide a helmet under one composite could land on
    // the tunic under the next.
    //
    // Why officers and their reinforcements specifically: they are the actors whose composite is
    // rebuilt AFTER spawn. coop_mod/aihandler.scr:275-276 pins the clone's headmodel and headskin
    // to the parent's resolved pick, and giving the weapon bakes another rebuild - three setModel
    // passes on a body that has already had surface bits applied.
    //
    // NOTE: an earlier attempt cleared this in Level::InitEdict on the theory that recycled edicts
    // carried stale bits. That was WRONG and inert - Level::FreeEdict already memsets the entire
    // gentity_t on every free, so a recycled slot is always clean. The index space moving under
    // live bits is the mechanism, not entity reuse.
    //
    // HZM coop [user 2026-08-24, bug-2075] ...BUT CLEARING THEM ALL LOSES THE LEGITIMATE ONES.
    //
    // Measured on m3l1b with coop_surfscan: `coop_ally6 dday_ranger_private.tik nsurf=23
    // hidden[7]=us_helmet` - one bit, and no bang* among them. The ranger tik carries a bangalore
    // model on purpose and hides it with `surface bang* +nodraw` in its init/server block; the map
    // spawns him with a `gun` keyvalue, which dispatches EV_Actor_SetGun -> EventGiveWeapon -> HERE,
    // and the memset below wiped that hide. Result: bangalore tubes stuck through every ally for the
    // rest of the map. us_helmet survived only because our helmet code sets it AFTER this runs.
    //
    // The 2026-08-21 reasoning above is still correct - index N genuinely is a different surface
    // before and after a composite rebuild - so the answer is not to stop clearing. It is to carry
    // the bits across BY SURFACE NAME, which is the thing that actually survives an index-space
    // change. Capture name+bits now, clear, rebuild, then re-resolve each name to its NEW index.
    // Entity::SurfaceCommand (entity.cpp:4399) already resolves surfaces by name this way, so the
    // primitives are proven; this is not a new mechanism.
    //
    // Cost is bounded and off the hot path: setModel runs on spawn and on weapon/head changes, not
    // per frame, and the loops are <= MAX_MODEL_SURFACES.
    // [user 2026-08-24] DEFAULTED OFF AFTER A LIVE REGRESSION. User, mid-session: "tons of skins
    // that are invisible for enemies minus their hands and head" - which is precisely the failure
    // this carry-by-name can produce, and precisely what I warned to watch for when shipping it.
    //
    // MECHANISM (identified, not yet proven): SURFACE NAMES ARE NOT UNIQUE. A coop_surfscan dump
    // shows single actors with TWO surfaces both called "head" (ent=23 hidden[3] and hidden[4];
    // ent=37 hidden[0] and hidden[1]). Carrying bits by NAME therefore collapses duplicates: one
    // surface carrying NODRAW re-applies that NODRAW to EVERY surface sharing its name. Body
    // surfaces that share a name with a legitimately-hidden one vanish, while uniquely-named heads
    // and hands keep rendering - exactly the reported shape.
    //
    // coop_surfCarry 1 re-enables it. The bangalore fix (bug-2075) rides on this, so with it off
    // the tubes come back - a cosmetic defect, which is strictly better than invisible enemies.
    // The real fix is to carry bits by INDEX-AND-NAME pairs and only re-apply where the name is
    // unambiguous, falling back to clearing when it is not.
    static cvar_t *pSurfCarry = NULL;
    if (!pSurfCarry) { pSurfCarry = gi.Cvar_Get("coop_surfCarry", "1", CVAR_ARCHIVE); }

    char savedName[MAX_MODEL_SURFACES][64];
    int  savedOrd[MAX_MODEL_SURFACES];
    byte savedBits[MAX_MODEL_SURFACES];
    int  nSaved = 0;

    if (edict->tiki && pSurfCarry->integer) {
        int nOld = gi.TIKI_NumSurfaces(edict->tiki);
        int i;

        if (nOld > MAX_MODEL_SURFACES) {
            nOld = MAX_MODEL_SURFACES;
        }
        for (i = 0; i < nOld; i++) {
            const char *pName;

            if (!edict->s.surfaces[i]) {
                continue; // nothing set, nothing to carry
            }
            pName = gi.Surface_NumToName(edict->tiki, i);
            if (!pName || !*pName) {
                continue; // unnameable surface cannot be re-resolved; dropping it is the old behaviour
            }
            // ORDINAL, not just the name. Surface names are NOT unique - a coop_surfscan dump shows
            // single actors with two surfaces both called "head". Matching on the name alone made one
            // hidden surface re-apply its NODRAW to EVERY surface sharing that name, which is what
            // turned enemy bodies invisible while uniquely-named heads and hands kept drawing.
            // Recording "the Nth surface called X" and re-applying to "the Nth surface called X" is
            // exact for duplicates and identical to the old behaviour when names are unique.
            {
                int k, ord = 0;
                for (k = 0; k < i; k++) {
                    const char *pPrev = gi.Surface_NumToName(edict->tiki, k);
                    if (pPrev && !Q_stricmp(pPrev, pName)) { ord++; }
                }
                savedOrd[nSaved] = ord;
            }
            Q_strncpyz(savedName[nSaved], pName, sizeof(savedName[nSaved]));
            savedBits[nSaved] = edict->s.surfaces[i];
            nSaved++;
        }
    }

    memset(edict->s.surfaces, 0, sizeof(edict->s.surfaces));

    static cvar_t *pClothes = NULL;
    static cvar_t *pClothesLog = NULL;
    str            asked, clothes;
    int            clothesStep = -1;
    str            name;
    qboolean       success;

    if (model != "") {
        if (m_csLoadOut != STRING_EMPTY) {
            // HZM coop [bug-14899] never a name his tik does not know: that built a head and two hands
            if (!pClothes) {
                pClothes = gi.Cvar_Get("coop_clothesFallback", "1", 0);
            }
            asked   = Director.GetString(m_csLoadOut);
            clothes = CoopClothesName(
                model.c_str(),
                asked.c_str(),
                m_csCoopClothes != STRING_EMPTY ? Director.GetString(m_csCoopClothes).c_str() : "",
                &clothesStep
            );
            if (!pClothes->integer) {
                clothes = asked;
            }

            m_csCoopClothes = Director.AddString(clothes);
            name            = "weapon|" + clothes + "|";
        }

        if (m_csHeadModel == STRING_EMPTY) {
            m_csHeadModel = Director.AddString(level.GetRandomHeadModel(model));
        }

        if (m_csHeadModel != STRING_EMPTY) {
            name += "headmodel|" + Director.GetString(m_csHeadModel) + "|";
        }

        if (m_csHeadSkin == STRING_EMPTY) {
            m_csHeadSkin = Director.AddString(level.GetRandomHeadSkin(model));
        }

        if (m_csHeadSkin != STRING_EMPTY) {
            name += "headskin|" + Director.GetString(m_csHeadSkin) + "|";
        }

        name += model;
    }

    level.skel_index[edict->s.number] = -1;

    {
        int iStart = gi.Milliseconds(); // HZM coop [sofix] sv_hzmHitchLog

        success = gi.setmodel(edict, name);
        G_HzmHitchNote("actor", name.c_str(), gi.Milliseconds() - iStart);
    }

    // coop_clothesLog 1: what every man was built from and a sum over the names of all his surfaces, to compare two runs
    if (!pClothesLog) {
        pClothesLog = gi.Cvar_Get("coop_clothesLog", "0", 0);
    }
    if (pClothesLog->integer && edict->tiki) {
        unsigned int sum = 0;
        int          num = gi.TIKI_NumSurfaces(edict->tiki);
        int          body = 0;

        for (int i = 0; i < num; i++) {
            const char *pName = gi.Surface_NumToName(edict->tiki, i);

            for (const char *q = pName ? pName : ""; *q; q++) {
                sum = sum * 31 + (unsigned char)*q;
            }
            sum = sum * 31 + 7;
            if (pName && (Q_stristr(pName, "tunic") || Q_stristr(pName, "pants") || Q_stristr(pName, "coat") || Q_stristr(pName, "top"))) {
                body++;
            }
        }
        gi.Printf(
            "^~^~^ CLOTHES e %d step %d asked '%s' built '%s' surfaces %d body %d sum %08x model %s\n",
            entnum, clothesStep, asked.c_str(), clothes.c_str(), num, body, sum, name.c_str()
        );
    }

    // Re-apply against the NEW index space. Deliberately keyed on the new tiki's surface list rather
    // than on the saved indices - that is the whole point, and it is why a rebuild that reorders,
    // adds or drops surfaces can no longer land a NODRAW on the wrong body part.
    if (nSaved && edict->tiki && pSurfCarry->integer) {
        int nNew = gi.TIKI_NumSurfaces(edict->tiki);
        int i, k;

        if (nNew > MAX_MODEL_SURFACES) {
            nNew = MAX_MODEL_SURFACES;
        }
        for (i = 0; i < nNew; i++) {
            const char *pName = gi.Surface_NumToName(edict->tiki, i);

            if (!pName || !*pName) {
                continue;
            }
            // which occurrence of this name is surface i in the NEW list?
            {
                int j, ord = 0;
                for (j = 0; j < i; j++) {
                    const char *pPrev = gi.Surface_NumToName(edict->tiki, j);
                    if (pPrev && !Q_stricmp(pPrev, pName)) { ord++; }
                }
                for (k = 0; k < nSaved; k++) {
                    if (savedOrd[k] == ord && !Q_stricmp(pName, savedName[k])) {
                        edict->s.surfaces[i] = savedBits[k];
                        break;
                    }
                }
            }
        }
    }

    return success;
}

/*
===============
Actor::EventSetHeadModel
===============
*/
void Actor::EventSetHeadModel(Event *ev)
{
    m_csHeadModel = ev->GetConstString(1);
    setModel();
}

/*
===============
Actor::EventGetHeadModel
===============
*/
void Actor::EventGetHeadModel(Event *ev)
{
    ev->AddConstString(m_csHeadModel);
}

/*
===============
Actor::EventSetHeadSkin
===============
*/
void Actor::EventSetHeadSkin(Event *ev)
{
    m_csHeadSkin = ev->GetConstString(1);
    setModel();
}

/*
===============
Actor::EventGetHeadSkin
===============
*/
void Actor::EventGetHeadSkin(Event *ev)
{
    ev->AddConstString(m_csHeadSkin);
}

/*
===============
Actor::SetPathWithLeash
===============
*/
void Actor::SetPathWithLeash(Vector vDestPos, const char *description, int iMaxDirtyTime)
{
    vec2_t vDelta;

    VectorSub2D(vDestPos, m_vHome, vDelta);

    if (VectorLength2DSquared(vDelta) > m_fLeashSquared) {
        ClearPath();
        return;
    }

    VectorSub2D(origin, m_vHome, vDelta);

    if (VectorLength2DSquared(vDelta) > m_fLeashSquared) {
        ClearPath();
        return;
    }

    SetPath(vDestPos, description, iMaxDirtyTime, m_vHome, m_fLeashSquared);
}

/*
===============
Actor::SetPathWithLeash
===============
*/
void Actor::SetPathWithLeash(SimpleEntity *pDestNode, const char *description, int iMaxDirtyTime)
{
    if (!pDestNode) {
        if (m_bPathErrorTime + 5000 < level.inttime) {
            m_bPathErrorTime = level.inttime;
            Com_Printf(
                "^~^~^ No destination node specified for '%s' at (%f %f %f)\n",
                TargetName().c_str(),
                origin[0],
                origin[1],
                origin[2]
            );
        }

        ClearPath();
        return;
    }

    SetPathWithLeash(pDestNode->origin, description, iMaxDirtyTime);
}

/*
===============
Actor::FindPathAwayWithLeash
===============
*/
void Actor::FindPathAwayWithLeash(vec3_t vAwayFrom, vec3_t vDirPreferred, float fMinSafeDist)
{
    if (CoopPerchHold()) {
        ClearPath();
        return;
    }
    m_Path.FindPathAway(origin, vAwayFrom, vDirPreferred, this, fMinSafeDist, m_vHome, m_fLeashSquared);
    ShortenPathToAvoidSquadMates();
}

/*
===============
Actor::FindPathNearWithLeash
===============
*/
void Actor::FindPathNearWithLeash(vec3_t vNearbyTo, float fCloseDistSquared)
{
    vec2_t vDelta;

    VectorSub2D(vNearbyTo, m_vHome, vDelta);

    if ((sqrt(m_fLeashSquared * fCloseDistSquared) * 2 + m_fLeashSquared + fCloseDistSquared)
        < VectorLength2DSquared(vDelta)) {
        return;
    }

    VectorSub2D(origin, m_vHome, vDelta);

    if (VectorLength2DSquared(vDelta) > m_fLeashSquared) {
        return;
    }

    if (CoopPerchHold()) {
        ClearPath();
        return;
    }
    m_Path.FindPathNear(origin, vNearbyTo, this, 0, fCloseDistSquared, m_vHome, m_fLeashSquared);
    ShortenPathToAvoidSquadMates();
}

/*
===============
Actor::GetAntiBunchPoint

===============
*/
Vector Actor::GetAntiBunchPoint(void)
{
    float     fMinDistSquared;
    Vector    vDelta;
    Sentient *pSquadMate;
    Vector    vFinalPos;
    int       nAvoid;

    fMinDistSquared = m_fInterval * m_fInterval;
    nAvoid          = 0;

    for (pSquadMate = m_pNextSquadMate; pSquadMate != this; pSquadMate = pSquadMate->m_pNextSquadMate) {
        float fLengthSquared, fLength;

        fLengthSquared = vDelta.lengthSquared();
        if (!fLengthSquared) {
            continue;
        }

        if (fLengthSquared >= fMinDistSquared) {
            continue;
        }

        fLength = sqrt(fLengthSquared);
        vDelta *= 1.0f / fLength;
        vFinalPos += origin + vDelta * (m_fInterval - fLength);
    }

    if (!nAvoid) {
        return origin;
    } else if (nAvoid == 1) {
        return vFinalPos;
    } else {
        vFinalPos *= 1.f / nAvoid;
        return vFinalPos;
    }
}

/*
===============
Actor::AutoArchiveModel
===============
*/
bool Actor::AutoArchiveModel(void)
{
    return false;
}

/*
===============
Actor::AddToBodyQue

Add this to body queue.
===============
*/
void Actor::AddToBodyQue(void)
{
    if (mBodyQueue[mCurBody]) {
        mBodyQueue[mCurBody]->PostEvent(EV_Remove, 0);
    }

    mBodyQueue[mCurBody] = this;

    //update current body index
    mCurBody = (mCurBody + 1) % MAX_BODYQUEUE;
}

/*
===============
Actor::ResetBodyQueue

Clear body queue.
Called upon Level::Cleanup()
===============
*/
void Actor::ResetBodyQueue(void)
{
    //weird useless loop ?

    for (int i = 0; i < MAX_BODYQUEUE; i++) {
        //do nothing.
    }
    //mBodyQueue
    //this resets curBody, but all the magic happens in AddToBodyQue
    mCurBody = 0;
}

/*
===============
Actor::EventSetNoIdle
===============
*/
void Actor::EventSetNoIdle(Event *ev)
{
    m_bNoIdleAfterAnim = ev->GetInteger(1);
}

/*
===============
Actor::EventGetNoIdle
===============
*/
void Actor::EventGetNoIdle(Event *ev)
{
    ev->AddInteger(m_bNoIdleAfterAnim);
}

/*
===============
Actor::EventGetEnemy
===============
*/
void Actor::EventGetEnemy(Event *ev)
{
    ev->AddListener(m_Enemy);
}

/*
===============
Actor::EventSetMaxNoticeTimeScale
===============
*/
void Actor::EventSetMaxNoticeTimeScale(Event *ev)
{
    float fScale;

    fScale = ev->GetFloat(1);
    if (fScale <= 0) {
        Com_Printf("^~^~^ ERROR: noticescale: value must be greater than 0\n");
        return;
    }

    m_fMaxNoticeTimeScale = fScale * 0.01f;
}

/*
===============
Actor::EventGetMaxNoticeTimeScale
===============
*/
void Actor::EventGetMaxNoticeTimeScale(Event *ev)
{
    ev->AddFloat(m_fMaxNoticeTimeScale * 100);
}

/*
===============
Actor::EventSetFixedLeash
===============
*/
void Actor::EventSetFixedLeash(Event *ev)
{
    m_bFixedLeash = ev->GetBoolean(1);
}

/*
===============
Actor::EventGetFixedLeash
===============
*/
void Actor::EventGetFixedLeash(Event *ev)
{
    ev->AddInteger(m_bFixedLeash);
}

// HZM coop [eawire S53] noforcedcover
void Actor::EventSetNoForcedCover(Event *ev)
{
    m_bHzmNoForcedCover = ev->GetBoolean(1);
}

void Actor::EventGetNoForcedCover(Event *ev)
{
    ev->AddInteger(m_bHzmNoForcedCover);
}

/*
===============
Actor::Holster
===============
*/
void Actor::Holster(void)
{
    if (activeWeaponList[WEAPON_MAIN]) {
        DeactivateWeapon(WEAPON_MAIN);
    }
}

/*
===============
Actor::HolsterOffHand
===============
*/
void Actor::HolsterOffHand(void)
{
    if (activeWeaponList[WEAPON_OFFHAND]) {
        DeactivateWeapon(WEAPON_OFFHAND);
    }
}

/*
===============
Actor::Unholster
===============
*/
void Actor::Unholster(void)
{
    Weapon *weap;

    if (!activeWeaponList[WEAPON_MAIN]) {
        weap = GetWeapon(0);
        if (weap) {
            useWeapon(weap, WEAPON_MAIN);
            ActivateNewWeapon();
        }
    }
}

/*
===============
Actor::UnholsterOffHand
===============
*/
void Actor::UnholsterOffHand(void)
{
    Weapon *weap;

    if (!activeWeaponList[WEAPON_OFFHAND]) {
        weap = GetWeapon(0);
        if (weap) {
            useWeapon(weap, WEAPON_OFFHAND);
            ActivateNewWeapon();
        }
    }
}

/*
===============
Actor::EventHolster
===============
*/
void Actor::EventHolster(Event *ev)
{
    if (ev->NumArgs() > 0 && ev->GetInteger(1) > 0) {
        HolsterOffHand();
    } else {
        // HZM coop [bug-3052] remember that a SCRIPT put his gun away - CoopAuditScriptHolster holds it.
        // A repeat holster (surrender loop, m3l1a's coop_holsterKeep) keeps the first stamp and counter.
        if (ev->IsFromScript() && !m_bCoopScriptHolster) {
            m_bCoopScriptHolster      = true;
            m_bCoopScriptHolsterHad   = GetActiveWeapon(WEAPON_MAIN) != NULL;
            m_fCoopScriptHolsterTime  = level.time;
            m_iCoopScriptHolsterHeals = 0;
        }
        Holster();
    }
}

/*
===============
Actor::EventUnholster
===============
*/
void Actor::EventUnholster(Event *ev)
{
    if (ev->NumArgs() > 0 && ev->GetInteger(1) > 0) {
        UnholsterOffHand();
    } else {
        CoopReleaseScriptHolster("unholster"); // HZM coop [bug-3052] an explicit unholster ends the hold
        Unholster();
    }
}

/*
===============
Actor::CoopReleaseScriptHolster

HZM coop [bug-3052] end a script-holster hold. Called by a script unholster, a script give, and
End_MachineGunner. With coop_weapDebug 1 it names the script that released him, so a re-arm that
comes through a script path is identified by file rather than guessed at.
===============
*/
void Actor::CoopReleaseScriptHolster(const char *why)
{
    static cvar_t *pDbg = NULL;

    if (!m_bCoopScriptHolster) {
        return;
    }
    m_bCoopScriptHolster = false;

    if (!pDbg) {
        pDbg = gi.Cvar_Get("coop_weapDebug", "0", 0);
    }
    if (pDbg->integer) {
        ScriptThread *pThread = Director.CurrentThread();

        gi.Printf(
            "^~^~^ HOLSTERBREAK actor=%d '%s' by=%s script=%s held=%.1fs t=%.1f\n",
            entnum,
            TargetName().c_str(),
            why ? why : "-",
            pThread ? pThread->FileName().c_str() : "-",
            level.time - m_fCoopScriptHolsterTime,
            level.time
        );
    }
}

/*
===============
Actor::CoopAuditScriptHolster

HZM coop [user 2026-09-27, bug-3052] "when there are actors driving vehicles they almost always have
their rifle in their hand and the steering wheel" (m1l1 truck driver, e2l1 glider mission).

VANILLA'S RECIPE for a driver is to put his gun away the moment he is seated. The engine never touches a
driver's weapon (vehicle.cpp AttachDriverSlot / UpdateDriverSlot only move him), so the script is all
there is: `holster` (m1l1.scr, e2l1/gliderride.scr handlePilot, e1l1/scene6.scr, e2l2.scr, e3l2/
final_section_pows.scr, jeepanim.scr PassengerGetInJeep) or a strip (`gun "none"`, and `gun holster`,
which global/weapon.scr now maps onto it - bug-3051).

MEASURED: `holster` does not stick on an actor the script spawned in the same block. Headless m1l1 runs of
2026-09-21 and 2026-09-25 census the intro driver every 10 s from t=10 to t=280 as wp=mauser kar 98k
wg=rifle anm=opel_driver scene=1 - his ACTIVE main weapon, in his right hand, on the wheel - while the two
BSP guards the same block holsters read wg=unarmed. bug-2467 measured the same shape on m3l1a (spawn +
holster in one block). No coop script re-arms him (every generic re-arm path is guarded off a scene actor
or needs a weapon he no longer holds) and the census runs had no client, so the producer is not a player
path; it is not isolated.

So hold the invariant instead of chasing a fifth producer (TRAPS T20; bug-2546 did the same for the held
gun's attachment): a SCRIPT holster holds until a SCRIPT re-arms him - `unholster`, or a gun/weapon/use
give issued by a script - or End_MachineGunner hands a gunner his gun back. That is retail's contract:
retail re-arms a holstered actor only through those paths. Engine-internal gives (a TIKI init `weapon`
line, a spawn keyvalue, weapon_internal) do not release it, which is the point - they are what is left
for the unidentified producer.

^~^~^ HOLSTERHOLD (first three per actor, then n=10/50/200) names the weapon, how long after the holster
it came back, and had=: 0 means nothing was in his hand when he was holstered (the give landed after the
holster), 1 means something re-armed him later. That line isolates the producer on the next playtest.

Skipped while he mans a turret (bug-2976: never disturb a gunner) and when dead. Holster() plays no
animation and changes no think state, so it cannot release a scripted pose either. One bool test per
actor per frame when nothing is held. Kill switch: coop_holsterHold 0 (flags 0, like coop_gunNoneStrips,
so a test toggle cannot persist into a player's config).
===============
*/
void Actor::CoopAuditScriptHolster(void)
{
    static cvar_t *pHold = NULL;
    Weapon        *weap;

    if (!m_bCoopScriptHolster || deadflag) {
        return;
    }

    if (!pHold) {
        pHold = gi.Cvar_Get("coop_holsterHold", "1", 0);
    }
    if (!pHold->integer) {
        return;
    }

    weap = GetActiveWeapon(WEAPON_MAIN);
    if (!weap) {
        return;
    }

    if (m_pTurret) {
        return;
    }

    m_iCoopScriptHolsterHeals++;
    if (m_iCoopScriptHolsterHeals <= 3 || m_iCoopScriptHolsterHeals == 10 || m_iCoopScriptHolsterHeals == 50
        || m_iCoopScriptHolsterHeals == 200) {
        gi.Printf(
            "^~^~^ HOLSTERHOLD actor=%d '%s' model=%s re-armed with '%s' %.1fs after a script holster (had=%d)"
            " - put away again n=%d t=%.1f\n",
            entnum,
            TargetName().c_str(),
            model.c_str(),
            weap->model.c_str(),
            level.time - m_fCoopScriptHolsterTime,
            m_bCoopScriptHolsterHad ? 1 : 0,
            m_iCoopScriptHolsterHeals,
            level.time
        );
    }

    Holster();
}

/*
===============
Actor::EventIsEnemyVisible
===============
*/
void Actor::EventIsEnemyVisible(Event *ev)
{
    ev->AddInteger(m_bEnemyVisible);
}

/*
===============
Actor::EventGetEnemyVisibleChangeTime
===============
*/
void Actor::EventGetEnemyVisibleChangeTime(Event *ev)
{
    ev->AddFloat(m_iEnemyVisibleChangeTime / 100.f);
}

// HZM coop [fl110 bug-13692]
void Actor::EventGetCoopLastEnemyPos(Event *ev)
{
    ev->AddVector(m_vLastEnemyPos);
}

/*
===============
Actor::EventGetLastEnemyVisibleTime
===============
*/
void Actor::EventGetLastEnemyVisibleTime(Event *ev)
{
    ev->AddFloat(m_iLastEnemyVisibleTime / 100.f);
}

/*
===============
Actor::EventSoundDone
===============
*/
void Actor::EventSoundDone(Event *ev)
{
    int channelNum;
    str sfxName;

    channelNum = ev->GetInteger(1);
    sfxName    = ev->GetString(2);

    if (gi.S_IsSoundPlaying(channelNum, sfxName)) {
        Event event(EV_SoundDone);
        event.AddInteger(channelNum);
        event.AddString(sfxName);
        PostEvent(event, level.frametime);
    } else if (m_bSayAnimSet && m_iSaySlot == -2) {
        ChangeSayAnim();
        if (m_csSayAnim == STRING_EMPTY) {
            Unregister(STRING_SAYDONE);
        }
    } else {
        Unregister(STRING_SOUNDDONE);
    }
}

/*
===============
Actor::EventSound
===============
*/
void Actor::EventSound(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER || m_Team == TEAM_AMERICAN) {
        ProcessSoundEvent(ev, true);
    } else {
        ProcessSoundEvent(ev, false);
    }
}

/*
===============
Actor::EventSetFallHeight
===============
*/
void Actor::EventSetFallHeight(Event *ev)
{
    float fHeight = ev->GetFloat(1);

    if (fHeight < MIN_FALLHEIGHT) {
        ScriptError("value less than %d not allowed", MIN_FALLHEIGHT);
    }
    if (fHeight > MAX_FALLHEIGHT) {
        ScriptError("value greater than %d not allowed", MAX_FALLHEIGHT);
    }

    m_Path.SetFallHeight(fHeight);
}

/*
===============
Actor::EventGetFallHeight
===============
*/
void Actor::EventGetFallHeight(Event *ev)
{
    ev->AddFloat(m_Path.GetFallHeight());
}

/*
===============
Actor::EventCanMoveTo
===============
*/
void Actor::EventCanMoveTo(Event *ev)
{
    Vector    vDest;
    vec2_t    vDelta;
    float     fDistSquared;
    float     fIntervalSquared;
    Sentient *pSquadMate;

    vDest = ev->GetVector(1);

    VectorSub2D(vDest, m_vHome, vDelta);
    fDistSquared = VectorLength2DSquared(vDelta);

    if (fDistSquared >= m_fLeashSquared) {
        ev->AddInteger(0);
        return;
    }

    if (m_Enemy) {
        VectorSub2D(vDest, m_Enemy->origin, vDelta);
        fDistSquared = VectorLength2DSquared(vDelta);

        if (fDistSquared <= m_fMinDistanceSquared || fDistSquared >= m_fMaxDistanceSquared) {
            ev->AddInteger(false);
            return;
        }
    }

    if (m_fInterval) {
        fIntervalSquared = Square(m_fInterval);

        for (pSquadMate = m_pNextSquadMate; pSquadMate != this; pSquadMate = pSquadMate->m_pNextSquadMate) {
            fDistSquared = (vDest - pSquadMate->origin).lengthSquared();

            if (fDistSquared >= fIntervalSquared) {
                continue;
            }

            if ((origin - pSquadMate->origin).lengthSquared() > fDistSquared) {
                ev->AddInteger(false);
                return;
            }
        }
    }

    for (pSquadMate = m_pNextSquadMate; pSquadMate != this; pSquadMate = pSquadMate->m_pNextSquadMate) {
        Actor *pActor;

        if (pSquadMate->IsSubclassOfActor()) {
            pActor = static_cast<Actor *>(pSquadMate);
            if (!pActor->m_Enemy) {
                continue;
            }

            VectorSub2D(pActor->m_Enemy->origin, pSquadMate->origin, vDelta);
        } else {
            VectorCopy2D(pSquadMate->orientation[0], vDelta);
        }

        float fIntercept = CrossProduct2D(vDelta, pSquadMate->origin);
        float a1         = CrossProduct2D(vDelta, origin) - fIntercept;
        float a2         = CrossProduct2D(vDelta, vDest) - fIntercept;

        if (signbit(a1) != signbit(a2)) {
            ev->AddInteger(false);
            return;
        }
    }

    ev->AddInteger(true);
}

/*
===============
Actor::EventMoveDir
===============
*/
void Actor::EventMoveDir(Event *ev)
{
    vec3_t vDir;

    VectorClear(vDir);

    if (!PathGoalSlowdownStarted()) {
        VectorCopy2D(velocity, vDir);

        if (velocity.x || velocity.y) {
            VectorCopy2D(velocity, vDir);
            VectorNormalize2D(vDir);
            vDir[2] = 0;
        } else if (PathExists() && !PathComplete()) {
            VectorCopy2D(PathDelta(), vDir);
            VectorNormalize2D(vDir);
            vDir[2] = 0;
        }
    }

    ev->AddVector(vDir);
}

/*
===============
Actor::EventIntervalDir
===============
*/
void Actor::EventIntervalDir(Event *ev)
{
    if (level.inttime >= m_iIntervalDirTime + 250) {
        m_vIntervalDir     = vec_zero;
        m_iIntervalDirTime = level.inttime;

        if (m_Enemy) {
            m_vIntervalDir = GetAntiBunchPoint() - origin;
            if (m_vIntervalDir.x || m_vIntervalDir.y) {
                m_vIntervalDir.normalizefast();
            }
        }
    }

    ev->AddVector(m_vIntervalDir);
}

/*
===============
Actor::EventResetLeash
===============
*/
void Actor::EventResetLeash(Event *ev)
{
    m_vHome      = origin;
    m_pTetherEnt = NULL;
}

/*
===============
Actor::EventTether
===============
*/
void Actor::EventTether(Event *ev)
{
    m_pTetherEnt = ev->GetSimpleEntity(1);
}

/*
===============
Actor::ShortenPathToAttack
===============
*/
bool Actor::ShortenPathToAttack(float fMinDist)
{
    float     fMinDistSquared;
    PathInfo *pathnode;
    Vector    vEyePos;

    if (!PathExists() || PathComplete()) {
        return false;
    }

    if (!PathAvoidsSquadMates()) {
        return false;
    }

    fMinDistSquared = Square(fMinDist);
    for (pathnode = CurrentPathNode(); pathnode > LastPathNode(); pathnode--) {
        if ((pathnode->point - origin).lengthSquared() < fMinDistSquared) {
            continue;
        }

        if (CanSeeFrom(pathnode->point - eyeposition, m_Enemy)) {
            m_Path.TrimPathFromEnd(pathnode - LastPathNode());
            return true;
        }
    }

    return false;
}

/*
===============
Actor::StrafeToAttack
===============
*/
void Actor::StrafeToAttack(float fDist, vec3_t vDir)
{
    static const vec3_t mins = {-16, -16, 16};
    static const vec3_t maxs = {16, 16, 128};
    Vector              vSpot;
    Vector              vDelta;
    Vector              vEnemyCentroid;

    VectorScale(vDir, fDist, vDelta);
    VectorAdd(origin, vDelta, vSpot);

    float fDistSquared = (vSpot - m_vLastEnemyPos).lengthSquared();
    if (fDistSquared >= m_fMaxDistanceSquared || fDistSquared <= m_fMinDistanceSquared) {
        ClearPath();
        return;
    }

    if (!G_SightTrace(origin, mins, maxs, vSpot, this, NULL, MASK_TARGETPATH, true, "Actor::StrafeToAttack 1")) {
        ClearPath();
        return;
    }

    vEnemyCentroid = m_vLastEnemyPos;
    vEnemyCentroid.z += m_Enemy->centroid.z - m_Enemy->origin.z;

    if (!G_SightTrace(
            vDelta + EyePosition(),
            vec3_origin,
            vec3_origin,
            vEnemyCentroid,
            this,
            m_Enemy,
            MASK_CANSEE,
            false,
            "Actor::StrafeToAttack 1"
        )) {
        ClearPath();
        return;
    }

    SetPathWithLeash(vSpot, NULL, 0);
}

/*
===============
Actor::EventGetThinkState
===============
*/
void Actor::EventGetEnableEnemy(Event *ev)
{
    ev->AddInteger(m_bEnableEnemy ? 1 : 0);
}

void Actor::EventGetThinkState(Event *ev)
{
    ev->AddConstString(m_csThinkStateNames[m_ThinkState]);
}

/*
===============
Actor::EventGetEnemyShareRange
===============
*/
void Actor::EventGetEnemyShareRange(Event *ev)
{
    ev->AddFloat(sqrt(m_fMaxShareDistSquared));
}

/*
===============
Actor::EventSetEnemyShareRange
===============
*/
void Actor::EventSetEnemyShareRange(Event *ev)
{
    float fLength          = ev->GetFloat(1);
    m_fMaxShareDistSquared = Square(fLength);
}

/*
===============
Actor::GetVoiceType
===============
*/
void Actor::GetVoiceType(Event *ev)
{
    //voice type in actor is a char.
    ev->AddString(va("%c", mVoiceType));
}

/*
===============
Actor::SetVoiceType
===============
*/
void Actor::SetVoiceType(Event *ev)
{
    //voice type in actor is a char.
    const str vType = ev->GetString(1);

    if (vType.length() && vType[0]) {
        mVoiceType = vType[0];
    } else {
        mVoiceType = -1;
    }
}

/*
===============
Actor::FindSniperNodeAndSetPath
===============
*/
PathNode *Actor::FindSniperNodeAndSetPath(bool *pbTryAgain)
{
    PathNode *pSniperNode;

    pSniperNode = PathManager.FindNearestSniperNode(this, origin, m_Enemy);

    if (!pSniperNode) {
        *pbTryAgain = false;
        return NULL;
    }

    SetPathWithLeash(pSniperNode, NULL, 0);

    if (!PathExists()) {
        pSniperNode->MarkTemporarilyBad();
        *pbTryAgain = true;
        return NULL;
    }

    if (!PathComplete() && !PathAvoidsSquadMates()) {
        pSniperNode->MarkTemporarilyBad();
        *pbTryAgain = true;
        return NULL;
    }

    *pbTryAgain = true;
    return pSniperNode;
}

/*
===============
Actor::Remove
===============
*/
void Actor::Remove(Event *ev)
{
    EndStates();

    if (deadflag != DEAD_DEAD) {
        deadflag = DEAD_DEAD;
        health   = 0;
        Unregister(STRING_DEATH);
    }

    Delete();
}

/*
===============
Actor::EventGetKickDir
===============
*/
void Actor::EventGetKickDir(Event *ev)
{
    ev->AddVector(m_vKickDir);
}

/*
===============
Actor::EventGetNoLongPain
===============
*/
void Actor::EventGetNoLongPain(Event *ev)
{
    ev->AddInteger(m_bNoLongPain || m_Team == TEAM_AMERICAN);
}

/*
===============
Actor::EventSetNoLongPain
===============
*/
void Actor::EventSetNoLongPain(Event *ev)
{
    m_bNoLongPain = ev->GetBoolean(1);
}

/*
===============
Actor::DontFaceWall
===============
*/
void Actor::DontFaceWall(void)
{
    if (m_bHzmNoDfw) { // HZM coop [flgroups 2026-12-01] coop_nofacewall
        m_eDontFaceWallMode = 0;
        return;
    }
    trace_t   trace;
    Vector    start, end;
    float     fAngle, fSinAngle, fCosAngle;
    float     fEyeRadius;
    float     fErrorLerp;
    vec2_t    vDelta;
    PathNode *pNode;

    if (m_pCoverNode && m_pCoverNode->nodeflags & (AI_CORNER_LEFT | AI_CORNER_RIGHT | AI_SNIPER | AI_CRATE)) {
        m_eDontFaceWallMode = 1;
        return;
    }

    if (velocity.lengthXYSquared() > Square(8)) {
        m_eDontFaceWallMode = 2;
        return;
    }

    fAngle = AngleNormalize360(m_YawAchieved ? angles.y : m_DesiredYaw);

    fErrorLerp = (level.time - m_fDfwTime) * 0.5;
    if (fErrorLerp > 1) {
        fErrorLerp = 1;
    }

    VectorSub2D(m_vDfwPos, origin, vDelta);

    if (Square(fErrorLerp * -14.0 + 16.0) > VectorLength2DSquared(vDelta)
        && (fabs(AngleNormalize180(m_fDfwRequestedYaw - m_DesiredYaw)) <= fErrorLerp * -29.0 + 30.0
            || fabs(AngleNormalize180(m_fDfwDerivedYaw - m_DesiredYaw)) <= fErrorLerp * -29.0 + 30.0)) {
        if (AvoidingFacingWall()) {
            SetDesiredYaw(m_fDfwDerivedYaw);
        }
        return;
    }

    m_vDfwPos          = origin;
    m_fDfwRequestedYaw = fAngle;
    m_fDfwTime         = level.time;

    fSinAngle = sin(DEG2RAD(fAngle));
    fCosAngle = cos(DEG2RAD(fAngle));

    VectorSub2D(EyePosition(), origin, vDelta);
    start = EyePosition();
    start.x -= origin.x;
    start.y -= origin.y;
    fEyeRadius = VectorLength2D(start);
    start.x    = origin.x + fEyeRadius * fCosAngle;
    start.y    = origin.y + fEyeRadius * fSinAngle;
    end.x      = start.x + fCosAngle * 64;
    end.y      = start.y + fSinAngle * 64;
    end.z      = start.z;

    trace = G_Trace(start, vec_zero, vec_zero, end, this, MASK_CANSEE, false, "Actor::DontFaceWall");

    if (trace.entityNum == ENTITYNUM_NONE || trace.fraction > 0.999f || trace.startsolid) {
        m_eDontFaceWallMode = 3;
        m_fDfwDerivedYaw    = m_fDfwRequestedYaw;
        return;
    }

    if (trace.entityNum != ENTITYNUM_WORLD && !trace.ent->entity->AIDontFace()) {
        m_eDontFaceWallMode = 4;
        m_fDfwDerivedYaw    = m_fDfwRequestedYaw;
        return;
    }

    if (trace.plane.normal[2] < -0.7f || trace.plane.normal[2] > 0.7f) {
        m_eDontFaceWallMode = 5;
        m_fDfwDerivedYaw    = m_fDfwRequestedYaw;
        return;
    }

    if (m_Enemy && (m_Enemy->origin * trace.plane.normal - trace.plane.dist) < 0) {
        end = m_Enemy->origin;
    } else {
        end = start + 128 * (end - start);
    }

    pNode = PathManager.FindCornerNodeForWall(origin, end, this, 0.0f, trace.plane.normal);
    if (pNode) {
        SetDesiredYawDest(pNode->m_PathPos);
    } else if (trace.fraction > 0.46875f) {
        if (m_DesiredYaw < 90.0) {
            SetDesiredYaw(m_DesiredYaw + 270);
        } else {
            SetDesiredYaw(m_DesiredYaw - 90);
        }
        m_eDontFaceWallMode = 8;
    } else {
        SetDesiredYawDir(trace.plane.normal);
        m_eDontFaceWallMode = 7;
    }

    m_fDfwDerivedYaw = m_DesiredYaw;
}

/*
===============
Actor::IsVoidState
===============
*/
bool Actor::IsVoidState(int state)
{
    return true;
}

/*
===============
Actor::IsIdleState
===============
*/
bool Actor::IsIdleState(int state)
{
    return state == THINKSTATE_IDLE;
}

/*
===============
Actor::IsCuriousState
===============
*/
bool Actor::IsCuriousState(int state)
{
    return state == THINKSTATE_CURIOUS;
}

/*
===============
Actor::IsDisguiseState
===============
*/
bool Actor::IsDisguiseState(int state)
{
    return state == THINKSTATE_DISGUISE;
}

/*
===============
Actor::IsAttackState
===============
*/
bool Actor::IsAttackState(int state)
{
    return state == THINKSTATE_ATTACK;
}

/*
===============
Actor::IsGrenadeState
===============
*/
bool Actor::IsGrenadeState(int state)
{
    return state == THINKSTATE_GRENADE;
}

/*
===============
Actor::IsBadPlaceState
===============
*/
bool Actor::IsBadPlaceState(int state)
{
    return state == THINKSTATE_BADPLACE;
}

/*
===============
Actor::IsPainState
===============
*/
bool Actor::IsPainState(int state)
{
    return state == THINKSTATE_PAIN;
}

/*
===============
Actor::IsKilledState
===============
*/
bool Actor::IsKilledState(int state)
{
    return state == THINKSTATE_KILLED;
}

/*
===============
Actor::IsNoClipState
===============
*/
bool Actor::IsNoClipState(int state)
{
    return state == THINKSTATE_NOCLIP;
}

/*
===============
Actor::InitVoid

Init void global func
===============
*/
void Actor::InitVoid(GlobalFuncs_t *func)
{
    func->IsState = &Actor::IsVoidState;
}

/*
===============
Actor::BecomeCorpse
===============
*/
void Actor::BecomeCorpse(void)
{
    AddToBodyQue();

    edict->r.svFlags &= ~SVF_MONSTER;

    // [user 2026-08-03] bug-1321 - STANDING RULE: "All models should be susceptible to complete
    // annihilation by shooting them even if dead." Every other piece of that was already in place:
    // Sentient::Damage has no deadflag early-out (vanilla's is commented out), takedamage stays
    // DAMAGE_AIM through death, the accumulate path still runs, and CoopGoreTryGibSkins is written
    // expressly to re-fire on "post-death damage events (shooting the body)". The single thing
    // defeating all of it was the SOLID_NOT below: sv_world.c:555 skips SOLID_NOT for EVERY trace, so
    // bullets passed clean through a corpse and it could never take one point of post-death damage.
    //
    // CONTENTS_WEAPONCLIP is the only flag in MASK_SHOT that appears in neither MASK_PLAYERSOLID nor
    // MASK_MONSTERSOLID, so the corpse stops bullets without turning into a body-block that players or
    // AI collide with. Flatten the bbox first: a corpse otherwise keeps its full standing-height box,
    // and WEAPONCLIP *is* in MASK_CANSEE, so a man-high invisible box would blind AI through it. A
    // ground-hugging slab sits below eye-to-eye sight lines. coop_corpseShootable 0 restores vanilla.
    {
        static cvar_t *pShoot = NULL;
        if (!pShoot) { pShoot = gi.Cvar_Get("coop_corpseShootable", "1", CVAR_ARCHIVE); }

        if (g_gametype->integer != GT_SINGLE_PLAYER && pShoot->integer) {
            setSize(Vector(-32.0f, -32.0f, 0.0f), Vector(32.0f, 32.0f, 16.0f));
            setContents(CONTENTS_WEAPONCLIP);
            setSolidType(SOLID_BBOX);
        } else {
            setContents(CONTENTS_TRIGGER);
            setSolidType(SOLID_NOT);
        }
    }

    CheckGround();
    if (groundentity) {
        setMoveType(MOVETYPE_NONE);
    } else {
        // HZM coop [user 2026-08-17] - "bodies sometimes falling through the map after they die".
        //
        // MASK_MONSTERSOLID contains the world, so a falling corpse ought to land. What defeats that
        // is a START-SOLID trace: a death animation routinely leaves the origin a little inside the
        // floor, and the bbox was just FLATTENED above to (-32,-32,0)..(32,32,16) with mins.z = 0, so
        // the whole box now sits above an origin that may be embedded. CheckGround then finds nothing,
        // the body is handed to MOVETYPE_TOSS, and physics on a box that starts solid collides with
        // nothing - so it sinks straight through the world instead of falling onto it.
        //
        // Try to seat it properly before giving up: droptofloor() returns false precisely on the
        // start-solid/all-solid cases, so a true result means we found real floor and the body can be
        // parked. Only a genuinely airborne corpse (died on a ledge, blown off a roof) still gets
        // TOSS, which is the case that physics handles correctly anyway.
        if (droptofloor(64.0f)) {
            CheckGround();
            setMoveType(MOVETYPE_NONE);
        } else {
            // enable physics if on air
            setMoveType(MOVETYPE_TOSS);
            // Rare and worth seeing: this is the only path that can still sink a body. Not gated on
            // a debug cvar - a corpse falling out of the world is a defect, not debug noise.
            {
                static int sWarned = 0;
                if (sWarned < 20) {
                    sWarned++;
                    gi.Printf("^~^~^ CORPSEFALL ent=%d no ground and droptofloor failed at (%.0f %.0f %.0f) - body may sink\n",
                              entnum, origin[0], origin[1], origin[2]);
                }
            }
        }
    }

    // don't cast shadow
    edict->s.renderfx &= ~RF_SHADOW;

    // HZM coop - do NOT auto-sink/remove AI corpses in coop. The vanilla engine sinks every body 10s
    // after death, which made bodies vanish on the battlefield even with the body queue raised to 128.
    // In coop the corpse lifetime is owned entirely by coop_mod/corpse.scr (cvar coop_corpseLife:
    // 0 = keep forever, >0 = fade out after N seconds). Single-player keeps the vanilla 10s sink.
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        PostEvent(EV_DeathSinkStart, 10);
    }
}

/*
===============
Actor::EventGetFavoriteEnemy
===============
*/
void Actor::EventGetFavoriteEnemy(Event *ev)
{
    ev->AddEntity(m_FavoriteEnemy);
}

/*
===============
Actor::EventSetFavoriteEnemy
===============
*/
void Actor::EventSetFavoriteEnemy(Event *ev)
{
    m_FavoriteEnemy = static_cast<Sentient *>(ev->GetEntity(1));
}

/*
===============
Actor::EventFindEnemy
===============
*/
void Actor::EventFindEnemy(Event *ev)
{
    if (level.inttime > m_iEnemyCheckTime + 200) {
        UpdateEnemyInternal();
    }

    ev->AddEntity(m_Enemy);
}

/*
===============
Actor::EventGetMumble
===============
*/
void Actor::EventGetMumble(Event *ev)
{
    ev->AddInteger(m_bMumble);
}

/*
===============
Actor::EventSetMumble
===============
*/
void Actor::EventSetMumble(Event *ev)
{
    m_bMumble = ev->GetInteger(1) != false;
}

/*
===============
Actor::EventGetBreathSteam
===============
*/
void Actor::EventGetBreathSteam(Event *ev)
{
    ev->AddInteger(m_bBreathSteam);
}

/*
===============
Actor::EventSetBreathSteam
===============
*/
void Actor::EventSetBreathSteam(Event *ev)
{
    m_bBreathSteam = ev->GetInteger(1) != false;
}

/*
===============
Actor::EventSetNextBreathTime
===============
*/
void Actor::EventSetNextBreathTime(Event *ev)
{
    ScriptVariable var;
    ScriptThread  *thread;

    thread = Director.CreateThread("global/breathe.scr", "nextbreathtime");

    // pass the breath time as the first argument
    var.setFloatValue(ev->GetFloat(1));
    thread->Execute(&var, 1);
}

/*
===============
Actor::EventCalcGrenadeToss2
===============
*/
void Actor::EventCalcGrenadeToss2(Event *ev)
{
    Vector vTargetPos;
    Vector vFrom;
    Vector vPoint;
    Vector vDelta;
    Vector vVel;
    Vector vPointTarget(0, 0, 0);
    float  speed;
    float  fDistSquared;

    vFrom        = origin;
    speed        = 0;
    vTargetPos   = ev->GetVector(1);
    vDelta       = vTargetPos - vFrom;
    fDistSquared = vDelta.lengthSquared();

    if (ev->NumArgs() > 1) {
        speed = ev->GetFloat(2);
    }

    if (fDistSquared < Square(1024)) {
        // See if it can roll
        vPoint = GrenadeThrowPoint(vFrom, vDelta, STRING_ANIM_GRENADETOSS_SCR);
        vVel   = CanRollGrenade(vPoint, vTargetPos);

        if (vVel != vPointTarget) {
            m_vGrenadeVel  = vVel;
            m_eGrenadeMode = AI_GREN_TOSS_ROLL;
            ev->AddConstString(STRING_ANIM_GRENADETOSS_SCR);
            SetDesiredYawDir(m_vGrenadeVel);
            return;
        }
    }

    if (!speed) {
        vPoint = GrenadeThrowPoint(vFrom, vDelta, STRING_ANIM_GRENADETHROW_SCR);
        vVel   = CanThrowGrenade(vPoint, vTargetPos);

        if (vVel != vec_zero) {
            m_vGrenadeVel  = vVel;
            m_eGrenadeMode = AI_GREN_TOSS_THROW;
            ev->AddConstString(STRING_ANIM_GRENADETHROW_SCR);
            SetDesiredYawDir(m_vGrenadeVel);
        } else {
            ev->AddConstString(STRING_ANIM_GRENADETOSS_SCR);
        }
        return;
    }

    vPoint = GrenadeThrowPoint(vFrom, vDelta, STRING_ANIM_GRENADETHROW_SCR);

    vVel = vTargetPos - vPoint;
    vVel.normalize();
    vVel *= speed;

    m_vGrenadeVel  = vVel;
    m_eGrenadeMode = AI_GREN_TOSS_THROW;

    ev->AddConstString(STRING_ANIM_GRENADETOSS_SCR);
    SetDesiredYawDir(m_vGrenadeVel);
}

/*
===============
Actor::EventCalcGrenadeToss
===============
*/
void Actor::EventCalcGrenadeToss(Event *ev)
{
    bool bSuccess;

    if (ev->NumArgs() > 1) {
        bSuccess = ev->GetBoolean(2);
    }

    if (!DecideToThrowGrenade(ev->GetVector(1), &m_vGrenadeVel, &m_eGrenadeMode, bSuccess)) {
        ev->AddConstString(STRING_EMPTY);
        return;
    }

    switch (m_eGrenadeMode) {
    case AI_GREN_TOSS_ROLL:
        ev->AddConstString(STRING_ANIM_GRENADETOSS_SCR);
        break;
    case AI_GREN_TOSS_HINT:
    case AI_GREN_TOSS_THROW:
        ev->AddConstString(STRING_ANIM_GRENADETHROW_SCR);
        break;
    default:
        {
            char assertStr[16384] = {0};
            strcpy(assertStr, "\"invalid return condition for Actor::EventCalcGrenadeToss\"\n\tMessage: ");
            Q_strcat(assertStr, sizeof(assertStr), DumpCallTrace(""));
            assert(false && assertStr);
        }
        break;
    }

    SetDesiredYawDir(m_vGrenadeVel);
}

/*
===============
Actor::EventGetNoSurprise
===============
*/
void Actor::EventGetNoSurprise(Event *ev)
{
    ev->AddInteger(m_bNoSurprise);
}

/*
===============
Actor::EventSetNoSurprise
===============
*/
void Actor::EventSetNoSurprise(Event *ev)
{
    m_bNoSurprise = ev->GetBoolean(1);
}

/*
===============
Actor::EventGetSilent
===============
*/
void Actor::EventGetSilent(Event *ev)
{
    ev->AddInteger(m_bSilent);
}

/*
===============
Actor::EventSetSilent
===============
*/
void Actor::EventSetSilent(Event *ev)
{
    m_bSilent = ev->GetBoolean(1);
}

/*
===============
Actor::EventGetAvoidPlayer
===============
*/
void Actor::EventGetAvoidPlayer(Event *ev)
{
    ev->AddInteger(m_bAutoAvoidPlayer);
}

/*
===============
Actor::EventSetAvoidPlayer
===============
*/
void Actor::EventSetAvoidPlayer(Event *ev)
{
    m_bAutoAvoidPlayer = ev->GetBoolean(1);
}

/*
===============
Actor::PathnodeClaimRevoked
===============
*/
void Actor::PathnodeClaimRevoked(PathNode *node)
{
    int iThinkLevel;

    for (iThinkLevel = m_ThinkLevel; iThinkLevel >= 0; --iThinkLevel) {
        GlobalFuncs_t *func = &GlobalFuncs[m_Think[iThinkLevel]];

        if (func->PathnodeClaimRevoked) {
            (this->*func->PathnodeClaimRevoked)();
        }
    }

    node->Relinquish();
    m_pCoverNode = NULL;
}

/*
===============
Actor::SetPathToNotBlockSentient
===============
*/
void Actor::SetPathToNotBlockSentient(Sentient *pOther)
{
    Vector vAway;
    Vector vPerp;
    Vector vDest;

    if (!pOther) {
        return;
    }

    if (pOther->IsDead()) {
        return;
    }

    if (!IsTeamMate(pOther)) {
        return;
    }

    if (pOther->velocity.lengthSquared() <= 1) {
        return;
    }

    vAway = origin - pOther->origin;

    if (vAway.lengthSquared() >= Square(48)) {
        return;
    }

    if (DotProduct2D(pOther->velocity, vAway) <= 0) {
        return;
    }

    if (CrossProduct2D(pOther->velocity, vAway) >= 0) {
        vPerp[0] = -pOther->velocity[1];
        vPerp[1] = pOther->velocity[0];
    } else {
        vPerp[0] = pOther->velocity[1];
        vPerp[1] = -pOther->velocity[0];
    }
    vPerp[2] = 0;
    vPerp.normalizefast();

    vDest = origin + vPerp * 48;

    if (G_SightTrace(vDest, mins, maxs, vDest, this, pOther, MASK_SOLID, false, "Actor::SetPathToNotBlockSentient 1")) {
        SetPathWithinDistance(vDest, NULL, 96, 0);
    }

    if (PathExists()) {
        return;
    }

    vDest = origin - vPerp * 48;

    if (G_SightTrace(vDest, mins, maxs, vDest, this, pOther, MASK_SOLID, false, "Actor::SetPathToNotBlockSentient 2")) {
        SetPathWithinDistance(vDest, NULL, 96, 0);
    }

    if (PathExists()) {
        return;
    }

    FindPathAway(pOther->origin, vAway * 100, 96);
}

/*
===============
Actor::LookAround

Look around behaviour.
===============
*/
void Actor::LookAround(float fFovAdd)
{
    float   fModTime;
    vec3_t  vAngle;
    vec3_t  vDest;
    trace_t trace;

    if (level.inttime >= m_iNextLookTime) {
        VectorCopy(angles, vAngle);
        fModTime = level.time / 8 - floor(level.time / 8);

        vAngle[1] = fFovAdd * (fModTime * 2 - 1) + vAngle[1];
        vAngle[0] += (noise1(entnum + level.time * 1.005309626678312f) + 1) * 15;
        AngleVectors(vAngle, vDest, NULL, NULL);

        Vector vEyePos = EyePosition();

        VectorMA(vEyePos, 1024, vDest, vDest);

        trace = G_Trace(EyePosition(), vec_zero, vec_zero, vDest, this, MASK_LOOK, false, "Actor::LookAround");
        if (trace.fraction > 0.125) {
            m_bHasDesiredLookDest = true;
            VectorCopy(trace.endpos, m_vDesiredLookDest);
            m_iNextLookTime = level.inttime + (rand() % 500) + 750;
        } else {
            m_bHasDesiredLookDest = false;
            m_iNextLookTime       = level.inttime + 187;
        }
    }

    if (m_bHasDesiredLookDest) {
        SetDesiredLookDir(m_vDesiredLookDest - EyePosition());
    } else {
        ForwardLook();
    }
}

/*
===============
Actor::EventGetLookAroundAngle
===============
*/
void Actor::EventGetLookAroundAngle(Event *ev)
{
    // Fixed in OPM
    //  Seems like a mistake in 2.40 and below, it should return a float instead
    //ev->GetFloat(m_fLookAroundFov);

    ev->AddFloat(m_fLookAroundFov);
}

/*
===============
Actor::EventSetLookAroundAngle
===============
*/
void Actor::EventSetLookAroundAngle(Event *ev)
{
    float fLookAroundFov;

    fLookAroundFov = ev->GetFloat(1);
    if (fLookAroundFov < 0.0 || fLookAroundFov > 60.0) {
        ScriptError("lookaroundangle must be >= 0 and <= 60");
    }

    m_fLookAroundFov = fLookAroundFov;
}

/*
===============
Actor::DumpAnimInfo
===============
*/
void Actor::DumpAnimInfo(void)
{
    vec3_t LocalLookAngles;
    Vector actualHeadAngle, actualTorsoAngle;

    Animate::DumpAnimInfo();

    if (m_bHasDesiredLookAngles) {
        VectorCopy(m_DesiredLookAngles, LocalLookAngles);
    } else {
        VectorClear(LocalLookAngles);
    }

    actualHeadAngle  = GetControllerAngles(HEAD_TAG);
    actualTorsoAngle = GetControllerAngles(TORSO_TAG);

    MPrintf(
        "Desired look yaw: %.1f, pitch: %.1f.  Head yaw: %.1f, pitch %.1f.  Torso yaw: %.1f, pitch: %.1f\n",
        LocalLookAngles[1],
        LocalLookAngles[0],
        actualHeadAngle[1],
        actualHeadAngle[0],
        actualTorsoAngle[1],
        actualTorsoAngle[0]
    );
}

/*
===============
Actor::DumpCallTrace

Dump useful debug info.
===============
*/
const char *Actor::DumpCallTrace(const char *pszFmt, ...) const
{
    char    szTemp[65536];
    int     i;
    int     i1, i2;
    char    szFile[MAX_QPATH];
    Vector  vPlayer;
    time_t  t;
    tm     *ptm;
    cvar_t *sv_mapname;

    va_list args;

    va_start(args, pszFmt);

    sv_mapname = gi.Cvar_Get("mapname", "unknown", 0);

    Player *p = (Player *)G_GetEntity(0);
    if (p) {
        vPlayer = p->origin;
    }

    i1 = Com_sprintf(
        szTemp,
        sizeof(szTemp),
        "map = %s\n"
        "time = %i (%i:%02i)\n"
        "entnum = %i, targetname = '%s'\n"
        "origin = (%g %g %g)\n"
        "think = %s, thinkstate = %s\n"
        "type_idle = %s\n"
        "type_attack = %s\n"
        "m_State = %i, m_pszDebugState = %s\n"
        "player is at (%g %g %g)\n"
        "--------------------------------------\n",
        sv_mapname->string,
        level.inttime,
        level.inttime / 60000,
        level.inttime / 1000 - 60 * (level.inttime / 60000),
        entnum,
        targetname.c_str(),
        origin[0],
        origin[1],
        origin[2],
        ThinkName().c_str(),
        ThinkStateName().c_str(),
        Director.GetString(m_csThinkNames[m_ThinkMap[THINKSTATE_IDLE]]).c_str(),
        Director.GetString(m_csThinkNames[m_ThinkMap[THINKSTATE_ATTACK]]).c_str(),
        m_State,
        m_pszDebugState,
        vPlayer[0],
        vPlayer[1],
        vPlayer[2]
    );

    i2 = i1;
    if (pszFmt) {
        va_list args2;
        va_copy(args2, args);
        i2 = i1 + Q_vsnprintf(szTemp + i1, sizeof(szTemp) - i1, pszFmt, args);
    }

    va_end(args);

    if (i1 != i2) {
        strcpy(&szTemp[i2], "\n--------------------------------------\n");
    }

    t   = time(0);
    ptm = localtime(&t);
    Com_sprintf(
        szFile,
        sizeof(szFile),
        "main\\ai_trace_%s_%i_%i_%02i%02i.log",
        sv_mapname->string,
        ptm->tm_mon + 1,
        ptm->tm_mday,
        ptm->tm_hour,
        ptm->tm_min
    );

    for (i = 5; szFile[i]; i++) {
        if (szFile[i] == '\\' || szFile[i] == '/') {
            szFile[i] = '_';
        }
    }

    fprintf(stderr, "IMPORTANT: Include '%s' in your bug report!\n", szFile);

    return va(
        "\n"
        "\t-------------------------- IMPORTANT REMINDER --------------------------\n"
        "\n"
        "\tinclude '%s' in your bug report! \n"
        "\n"
        "\t----------------------- END IMPORTANT REMINDER -----------------------\n"
        "\n"
        "%s",
        szFile,
        &szTemp[i1]
    );
}

/*
===============
Actor::EventSetMoveDoneRadius
===============
*/
void Actor::EventSetMoveDoneRadius(Event *ev)
{
    float radius             = ev->GetFloat(1);
    m_fMoveDoneRadiusSquared = Square(radius);
}

/*
===============
Actor::EventGetMoveDoneRadius
===============
*/
void Actor::EventGetMoveDoneRadius(Event *ev)
{
    ev->AddFloat(sqrtf(m_fMoveDoneRadiusSquared));
}

/*
===============
Actor::StoppedWaitFor

Called when stopped wait for an actor.
===============
*/
void Actor::StoppedWaitFor(const_str name, bool bDeleting)
{
    g_iInThinks++;

    GlobalFuncs_t *func = &GlobalFuncs[CurrentThink()];

    if (func->FinishedAnimation) {
        (this->*func->FinishedAnimation)();
    }

    g_iInThinks--;
}

/*
===============
Actor::EventHasCompleteLookahead
===============
*/
void Actor::EventHasCompleteLookahead(Event *ev)
{
    ev->AddInteger(PathExists() && PathHasCompleteLookahead());
}

/*
===============
Actor::EventPathDist
===============
*/
void Actor::EventPathDist(Event *ev)
{
    if (!PathExists() || PathComplete()) {
        ev->AddFloat(0);
        return;
    }

    ev->AddFloat(PathDist());
}

/*
===============
HZM coop [ealoco-eng 2026-12-03] path getters

The path is stored goal first (m_path[0] = the goal); CurrentNode() is the last point passed and NextNode() the first
point ahead (ActorPath::UpdatePos). What is left = origin -> NextNode, then point to point down to the goal (2D).
===============
*/
float Actor::CoopPathDistLeft(void) const
{
    if (!PathExists() || PathComplete()) {
        return 0;
    }
    const PathInfo *goal = m_Path.LastNode();
    const PathInfo *next = m_Path.NextNode();
    if (!goal) {
        return 0;
    }
    if (!next) {
        next = goal;
    }
    vec2_t d;
    VectorSub2D(next->point, origin, d);
    float left = VectorLength2D(d);
    for (const PathInfo *p = next; p > goal; p--) {
        VectorSub2D((p - 1)->point, p->point, d);
        left += VectorLength2D(d);
    }
    return left;
}

void Actor::EventCoopPathDistLeft(Event *ev)
{
    ev->AddFloat(CoopPathDistLeft());
}

void Actor::EventCoopNextCorner(Event *ev)
{
    if (!PathExists() || PathComplete() || !m_Path.LastNode()) {
        ev->AddVector(origin);
        return;
    }
    const PathInfo *next = m_Path.NextNode();
    if (!next) {
        next = m_Path.LastNode();
    }
    ev->AddVector(Vector(next->point));
}

void Actor::EventCoopCornerAfter(Event *ev)
{
    if (!PathExists() || PathComplete() || !m_Path.LastNode()) {
        ev->AddVector(origin);
        return;
    }
    const PathInfo *goal = m_Path.LastNode();
    const PathInfo *next = m_Path.NextNode();
    if (!next || next <= goal) {
        ev->AddVector(Vector(goal->point));
        return;
    }
    ev->AddVector(Vector((next - 1)->point));
}

void Actor::EventCoopPathGoalStop(Event *ev)
{
    ev->AddInteger(PathExists() && PathGoalSlowdownStarted() ? 1 : 0);
}

/*
===============
Actor::EventCanShootEnemyFrom
===============
*/
void Actor::EventCanShootEnemyFrom(Event *ev)
{
    if (!m_Enemy) {
        ev->AddInteger(false);
        return;
    }

    ev->AddInteger(CanSeeFrom(ev->GetVector(1), m_Enemy));
}

/*
===============
Actor::EventSetInReload
===============
*/
void Actor::EventSetInReload(Event *ev)
{
    m_bInReload = ev->GetBoolean(1);
}

/*
===============
Actor::EventGetInReload
===============
*/
void Actor::EventGetInReload(Event *ev)
{
    ev->AddInteger(m_bInReload);
}

/*
===============
Actor::EventSetReloadCover
===============
*/
void Actor::EventSetReloadCover(Event *ev)
{
    m_bNeedReload = ev->GetBoolean(1);
}

/*
===============
Actor::EventBreakSpecial
===============
*/
void Actor::EventBreakSpecial(Event *ev)
{
    mbBreakSpecialAttack = true;
}

/*
===============
Actor::EventCanShoot
===============
*/
void Actor::EventCanShoot(Event *ev)
{
    Entity *ent;

    ent = ev->GetEntity(1);

    if (!ent) {
        ScriptError("canshoot applied to NULL listener");
    }

    ev->AddInteger(CanShoot(ent));
}

/*
===============
Actor::EventSetBalconyHeight
===============
*/
void Actor::EventSetBalconyHeight(Event *ev)
{
    m_fBalconyHeight = ev->GetFloat(1);
}

/*
===============
Actor::EventSetTurretSeat - HZM coop [2026-11-15]
===============
*/
void Actor::EventSetNoFaceWall(Event *ev)
{
    // HZM coop [flgroups 2026-12-01]
    m_bHzmNoDfw = ev->NumArgs() < 1 || ev->GetInteger(1) != 0;
}

void Actor::EventCoopMgHand(Event *ev)
{
    // HZM coop [eng102-mg 2026-12-05] 0xc808 / 0xc809 (soldier vt 0x138 / 0x13c: only with a gun attached at +0x4544,
    // i.e. after bi_fd = coop_mghandgun; a clip's markers do nothing for any other man)
    TurretGun *pGun = m_pHzmHandGun;
    bool       bOn  = ev->NumArgs() < 1 || ev->GetInteger(1) != 0;

    if (!pGun) {
        return;
    }
    pGun->CoopHandSet(this, bOn);
}

void Actor::EventCoopMgHandGun(Event *ev)
{
    // HZM coop [eng102-mg 2026-12-05] bi_fd (attach) / bi_fe (detach)
    Entity *pEnt = ev->NumArgs() >= 1 ? ev->GetEntity(1) : NULL;

    if (m_pHzmHandGun && m_pHzmHandGun != pEnt) {
        m_pHzmHandGun->CoopHandSet(this, false);
    }
    if (pEnt && pEnt->IsSubclassOfTurretGun()) {
        m_pHzmHandGun = static_cast<TurretGun *>(pEnt);
    } else {
        m_pHzmHandGun = NULL;
    }
}

/*
===============
Actor::EventCoopFaceAnim - HZM coop [flface 2026-12-02]

The Frontline face (XBE 0x58a70: expression w[11 + e] cross-faded A -> B, blink w[13], breathing mouth, all added to
the lip-sync weights on one head). The clip goes into the free one of slots 14 / 15 (Actor::UpdateAnim animates
0..13 only; Animate::PostAnimate advances all 16) and the two are cross-faded by CoopFaceUpdate. Morph channels from
every slot add (skeletor_c::GetMorphWeightFrame), so the layer adds to the say slot's lip clip. A clip without bone
channels leaves the body alone, as the lip clips do.
===============
*/
void Actor::EventCoopFaceAnim(Event *ev)
{
    str   name;
    int   animnum = -1;
    int   newSlot;
    float fade = 0.1f;

    if (ev->NumArgs() >= 1) {
        name = ev->GetString(1);
    }
    if (ev->NumArgs() >= 2) {
        fade = ev->GetFloat(2);
    }
    if (name.length() && edict->tiki) {
        animnum = gi.Anim_NumForName(edict->tiki, name.c_str());
        if (animnum < 0) {
            Com_Printf("coop_faceanim: no anim '%s' on entnum %d\n", name.c_str(), entnum);
            return;
        }
    }

    // the outgoing face: whatever holds the current slot; an unfinished cross-fade drops its older half
    if (m_iHzmFaceSlot >= 0) {
        int other = (m_iHzmFaceSlot == 14) ? 15 : 14;
        if (m_fHzmFaceMix < 1.0f) {
            Animate::SetWeight(other, 0.0f);
            animFlags[other] = ANIM_LOOP | ANIM_NODELTA | ANIM_NOEXIT | ANIM_PAUSED;
        }
    }

    if (animnum < 0) {
        // no face: fade the current one out
        if (m_iHzmFaceSlot >= 0) {
            m_fHzmFaceFade = fade > 0.0f ? fade : 0.001f;
            m_fHzmFaceMix  = 0.0f;
            m_iHzmFaceSlot = (m_iHzmFaceSlot == 14) ? -15 : -14; // negative: fading out to nothing
        }
        return;
    }

    newSlot = (m_iHzmFaceSlot == 14) ? 15 : 14;
    if (m_iHzmFaceSlot < -1) {
        newSlot = -m_iHzmFaceSlot == 14 ? 15 : 14;
    }
    Animate::NewAnim(animnum, newSlot, 0.0f);
    edict->s.frameInfo[newSlot].time = 0.0f; // a one-shot face (the hit gasp) starts from its first frame
    animFlags[newSlot] |= ANIM_NODELTA;
    if (m_iHzmFaceSlot < 0) {
        // nothing to fade from (first face, or after a stop): straight in
        Animate::SetWeight(newSlot, 1.0f);
        m_fHzmFaceMix = 1.0f;
    } else {
        m_fHzmFaceMix = fade > 0.0f ? 0.0f : 1.0f;
        Animate::SetWeight(newSlot, m_fHzmFaceMix);
    }
    m_fHzmFaceFade = fade > 0.0f ? fade : 0.001f;
    m_iHzmFaceSlot = newSlot;
}

void Actor::CoopFaceUpdate(void)
{
    int   cur, other;
    float mix;

    if (m_iHzmFaceSlot == -1 || m_fHzmFaceMix >= 1.0f) {
        return;
    }
    mix = m_fHzmFaceMix + level.frametime / m_fHzmFaceFade;
    if (mix > 1.0f) {
        mix = 1.0f;
    }
    m_fHzmFaceMix = mix;
    if (m_iHzmFaceSlot < -1) {
        // fading the last face out to nothing
        cur = -m_iHzmFaceSlot;
        Animate::SetWeight(cur, 1.0f - mix);
        if (mix >= 1.0f) {
            animFlags[cur] = ANIM_LOOP | ANIM_NODELTA | ANIM_NOEXIT | ANIM_PAUSED;
            m_iHzmFaceSlot = -1;
        }
        return;
    }
    cur   = m_iHzmFaceSlot;
    other = (cur == 14) ? 15 : 14;
    Animate::SetWeight(cur, mix);
    Animate::SetWeight(other, 1.0f - mix);
    if (mix >= 1.0f) {
        animFlags[other] = ANIM_LOOP | ANIM_NODELTA | ANIM_NOEXIT | ANIM_PAUSED;
    }
}

void Actor::EventSetTurretSeat(Event *ev)
{
    if (ev->NumArgs() < 1 || ev->GetFloat(1) < 0.0f) {
        m_bHzmGunSeat     = false;
        m_fHzmGunSeatBack = 62.4f;
        m_fHzmGunSeatDown = 71.8f;
        return;
    }
    m_bHzmGunSeat     = true;
    m_fHzmGunSeatBack = ev->GetFloat(1);
    m_fHzmGunSeatDown = ev->NumArgs() >= 2 ? ev->GetFloat(2) : 71.8f;
}

/*
===============
Actor::EventSetIgnoreBadPlace
===============
*/
void Actor::EventSetIgnoreBadPlace(Event *ev)
{
    if (m_bIgnoreBadPlace == ev->GetBoolean(1)) {
        return;
    }

    m_bIgnoreBadPlace = ev->GetBoolean(1);

    if (level.m_badPlaces.NumObjects() && m_bIgnoreBadPlace) {
        UpdateBadPlaces();
    }
}

/*
===============
Actor::EventGetIgnoreBadPlace
===============
*/
void Actor::EventGetIgnoreBadPlace(Event *ev)
{
    ev->AddInteger(m_bIgnoreBadPlace);
}

/*
===============
Actor::EventGetBalconyHeight
===============
*/
void Actor::EventGetBalconyHeight(Event *ev)
{
    ev->AddFloat(m_fBalconyHeight);
}

/*
===============
Actor::BecomeTurretGuy
===============
*/
void Actor::BecomeTurretGuy(void)
{
    // HZM coop [bug-13817] who takes a gunner off his gun's think (sv_hzmMgHandLog 3)
    if (gi.Cvar_Get("sv_hzmMgHandLog", "0", 0)->integer >= 3) {
        Com_Printf(
            "^~^~^ MGTHINK actor %d becomes turret guy t %.3f gun %d owner %d nocoll %d state %d\n", entnum, level.time,
            m_pTurret ? m_pTurret->entnum : -1, m_pTurret && m_pTurret->GetOwner() ? m_pTurret->GetOwner()->entnum : -1,
            (int)m_bNoPlayerCollision, (int)m_ThinkState
        );
    }
    SetThinkIdle(THINK_IDLE);

    SetThink(THINKSTATE_ATTACK, THINK_TURRET);
    SetThink(THINKSTATE_DISGUISE, THINK_DISGUISE_SALUTE);
    SetThink(THINKSTATE_GRENADE, THINK_GRENADE);

    if (CurrentThink() == THINK_TURRET && Turret_DecideToSelectState()) {
        TransitionState(ACTOR_STATE_TURRET_COMBAT, 0);
    }
}

/*
===============
Actor::AimAtEnemyBehavior

Aiming at enemy behaviour.
Usally called after SetEnemyPos()
===============
*/
void Actor::AimAtEnemyBehavior(void)
{
    AimAtTargetPos();
    Anim_Aim();
}

/*
===============
Actor::EventEnableEnemySwitch
===============
*/
void Actor::EventEnableEnemySwitch(Event *ev)
{
    m_bEnemySwitch = true;
}

/*
===============
Actor::EventDisableEnemySwitch
===============
*/
void Actor::EventDisableEnemySwitch(Event *ev)
{
    m_bEnemySwitch = false;
}

/*
===============
Actor::EventSetRunAnimRate
===============
*/
void Actor::EventSetRunAnimRate(Event *ev)
{
    m_fRunAnimRate = ev->GetFloat(1);
}

/*
===============
Actor::EventGetRunAnimRate
===============
*/
void Actor::EventGetRunAnimRate(Event *ev)
{
    ev->AddFloat(m_fRunAnimRate);
}

/*
===============
Actor::Landed
===============
*/
void Actor::Landed(Event *ev)
{
    if (groundentity && groundentity->entity != world) {
        warning("Actor::Landed", "Actor %d has landed on an entity that might move\n", entnum);
    }

    setMoveType(MOVETYPE_NONE);
}

/*
===============
Actor::IsOnFloor
===============
*/
bool Actor::IsOnFloor(void)
{
    str name = AnimName(0);
    name.toupper();
    return strstr(name, "FLOOR") != NULL;
}

/*
===============
Actor::GetNationality
===============
*/
void Actor::GetNationality(Event *ev)
{
    switch (m_iNationality) {
    case ACTOR_NATIONALITY_DEFAULT:
    default:
        switch (m_Team) {
        case TEAM_AMERICAN:
            ev->AddString("usa");
            break;
        case TEAM_GERMAN:
            ev->AddString("ger");
            break;
        default:
            ev->AddString("unset");
            break;
        }
        break;
    case ACTOR_NATIONALITY_AMERICAN:
        ev->AddString("usa");
        break;
    case ACTOR_NATIONALITY_GERMAN:
        ev->AddString("ger");
        break;
    case ACTOR_NATIONALITY_ITALIAN:
        ev->AddString("it");
        break;
    case ACTOR_NATIONALITY_BRITISH:
        ev->AddString("uk");
        break;
    case ACTOR_NATIONALITY_RUSSIAN:
        ev->AddString("ussr");
        break;
    }
}

/*
===============
Actor::SetNationality
===============
*/
void Actor::SetNationality(Event *ev)
{
    str name;

    if (ev->NumArgs() != 1) {
        ScriptError(
            "Bad bad nationality specified for '%s' at (%f %f %f)\n",
            TargetName().c_str(),
            origin[0],
            origin[1],
            origin[2]
        );
    }

    name = ev->GetString(1);

    if (!str::icmpn(name, "default", 8)) {
        m_iNationality = ACTOR_NATIONALITY_DEFAULT;
    } else if (!str::icmpn(name, "ger", 4)) {
        m_iNationality = ACTOR_NATIONALITY_GERMAN;
    } else if (!str::icmpn(name, "it", 3)) {
        m_iNationality = ACTOR_NATIONALITY_ITALIAN;
    } else if (!str::icmpn(name, "usa", 4)) {
        m_iNationality = ACTOR_NATIONALITY_AMERICAN;
    } else if (!str::icmpn(name, "uk", 3)) {
        m_iNationality = ACTOR_NATIONALITY_BRITISH;
    } else if (!str::icmpn(name, "ussr", 5)) {
        m_iNationality = ACTOR_NATIONALITY_RUSSIAN;
    } else {
        ScriptError(
            "Bad bad nationality specified for '%s', must be one of: ger, it, usa, uk, ussr or default\n",
            TargetName().c_str()
        );
    }
}

/*
===============
Actor::EventWriteStats
===============
*/
void Actor::EventWriteStats(Event *ev)
{
    if (g_aistats->integer) {
        level.WriteActorStats(this);
    }
}

/*
===============
Actor::EventCuriousOff
===============
*/
void Actor::EventCuriousOff(Event *ev)
{
    m_bIsCurious = false;
}

/*
===============
Actor::EventCuriousOn
===============
*/
void Actor::EventCuriousOn(Event *ev)
{
    m_bIsCurious = true;
}

/*
===============
Actor::EventSetDestIdle
===============
*/
void Actor::EventSetDestIdle(Event *ev) {}

/*
===============
Actor::EventSetDestIdle2
===============
*/
void Actor::EventSetDestIdle2(Event *ev) {}

/*
===============
Actor::IsDisabled
===============
*/
bool Actor::IsDisabled() const
{
    return !m_bDoAI;
}

/*
===============
Actor::ExtractConstraints

===============
*/
void Actor::ExtractConstraints(mmove_t *mm) {}
