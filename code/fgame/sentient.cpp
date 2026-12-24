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

// sentient.cpp: Base class of entity that can carry other entities, and use weapons.
//

#include "g_local.h"
#include "g_phys.h"
#include "entity.h"
#include "sentient.h"
#include "weapon.h"
#include "weaputils.h"
#include "scriptmaster.h"
#include "scriptexception.h"
#include "ammo.h"
#include "armor.h"
#include "misc.h"
#include "inventoryitem.h"
#include "player.h"
#include "actor.h"
#include "decals.h"
#include "g_spawn.h"
#include "object.h"
#include "../qcommon/tiki.h"
#include "weapturret.h"

Event EV_Sentient_ReloadWeapon
(
    "reloadweapon",
    EV_DEFAULT,
    "s",
    "hand",
    "Reloads the weapon in the specified hand",
    EV_NORMAL
);
Event EV_Sentient_Attack
(
    "fire",
    EV_DEFAULT,
    "SS",
    "hand mode",
    "Fires the weapon in the specified hand.",
    EV_NORMAL
);
// HZM coop [real rof] one queued round of an AI burst at the gun's real rate (Sentient::CoopAiRofFire)
Event EV_Sentient_CoopAiRofShot
(
    "coopairofshot",
    EV_DEFAULT,
    "i",
    "hand",
    "HZM coop - internal: one round of an AI burst at the weapon's real rate of fire.",
    EV_NORMAL
);
Event EV_Sentient_StopFire
(
    "stopfire",
    EV_DEFAULT,
    "s",
    "hand",
    "Stops the firing of the weapon in the specified hand.",
    EV_NORMAL
);
Event EV_Sentient_Charge
(
    "charge",
    EV_DEFAULT,
    "s",
    "hand",
    "Starts the charging of the weapon in the specified hand",
    EV_NORMAL
);
Event EV_Sentient_ReleaseAttack
(
    "releasefire",
    EV_DEFAULT,
    "f",
    "fireholdtime",
    "Releases the attack in the time specified.",
    EV_NORMAL
);
Event EV_Sentient_GiveWeapon
(
    "weapon",
    EV_DEFAULT,
    "s",
    "weapon_modelname",
    "Gives the sentient the weapon specified.",
    EV_NORMAL
);
Event EV_Sentient_SetWeaponIdleState
(
    "setweaponidlestate",
    EV_DEFAULT,
    "i",
    "state",
    "set the idle state of the given weapon.",
    EV_NORMAL
);
Event EV_Sentient_PingForMines
(
    "pingformines",
    EV_DEFAULT,
    NULL,
    NULL,
    "actively uncover mines nearby.",
    EV_NORMAL
);
Event EV_Sentient_ForceLandmineMeasure
(
    "forcelandminemeasure",
    EV_DEFAULT,
    NULL,
    NULL,
    "Force a remeasurement to all landmines",
    EV_NORMAL
);
Event EV_Sentient_Take
(
    "take",
    EV_DEFAULT,
    "s",
    "item_name",
    "Takes away the specified item from the sentient.",
    EV_NORMAL
);
Event EV_Sentient_TakeAll
(
    "takeall",
    EV_DEFAULT,
    NULL,
    NULL,
    "Clears out the sentient's entire inventory.",
    EV_NORMAL
);
Event EV_Sentient_GiveAmmo
(
    "ammo",
    EV_DEFAULT,
    "siI",
    "type amount max_amount",
    "Gives the sentient some ammo.",
    EV_NORMAL
);
Event EV_Sentient_GetAmmo
(
    "getammo",
    EV_DEFAULT,
    "s",
    "type",
    "Returns the current reserve ammo count of the named type (HZM coop - for exact-ammo respawn).",
    EV_RETURN
);
Event EV_Sentient_SetAmmo
(
    "setammo",
    EV_DEFAULT,
    "si",
    "type amount",
    "Sets the reserve ammo of the named type to an exact amount (HZM coop - for exact-ammo respawn).",
    EV_NORMAL
);
Event EV_Sentient_GiveArmor
(
    "armor",
    EV_DEFAULT,
    "si",
    "type amount",
    "Gives the sentient some armor.",
    EV_NORMAL
);
Event EV_Sentient_GiveItem
(
    "item",
    EV_DEFAULT,
    "si",
    "type amount",
    "Gives the sentient the specified amount of the specified item.",
    EV_NORMAL
);
Event EV_Sentient_GiveDynItem
(
    "givedynitem",
    EV_DEFAULT,
    "ss",
    "model bonename",
    "Pass the args to the item.",
    EV_NORMAL
);
Event EV_Sentient_GiveTargetname
(
    "give",
    EV_DEFAULT,
    "s",
    "name",
    "Gives the sentient the targeted item.",
    EV_NORMAL
);
Event EV_Sentient_UseItem
(
    "use",
    EV_CONSOLE,
    "si",
    "name weapon_hand",
    "Use the specified weapon or item in the hand chosen (optional).",
    EV_NORMAL
);
Event EV_Sentient_SetBloodModel
(
    "bloodmodel",
    EV_DEFAULT,
    "s",
    "bloodModel",
    "set the model to be used when showing blood",
    EV_NORMAL
);
Event EV_Sentient_TurnOffShadow
(
    "noshadow",
    EV_DEFAULT,
    NULL,
    NULL,
    "Turns off the shadow for this sentient.",
    EV_NORMAL
);
Event EV_Sentient_TurnOnShadow
(
    "shadow",
    EV_DEFAULT,
    NULL,
    NULL,
    "Turns on the shadow for this sentient.",
    EV_NORMAL
);
Event EV_Sentient_JumpXY
(
    "jumpxy",
    EV_DEFAULT,
    "fff",
    "forwardmove sidemove speed",
    "Makes the sentient jump.",
    EV_NORMAL
);
Event EV_Sentient_MeleeAttackStart
(
    "meleeattackstart",
    EV_DEFAULT,
    NULL,
    NULL,
    "Is the start of the sentient's melee attack.",
    EV_NORMAL
);
Event EV_Sentient_MeleeAttackEnd
(
    "meleeattackend",
    EV_DEFAULT,
    NULL,
    NULL,
    "Is the end of the sentient's melee attack.",
    EV_NORMAL
);
Event EV_Sentient_BlockStart
(
    "blockstart",
    EV_DEFAULT,
    NULL,
    NULL,
    "Is the start of the sentient's block.",
    EV_NORMAL
);
Event EV_Sentient_BlockEnd
(
    "blockend",
    EV_DEFAULT,
    NULL,
    NULL,
    "Is the end of the sentient's block.",
    EV_NORMAL
);
Event EV_Sentient_StunStart
(
    "stunstart",
    EV_DEFAULT,
    NULL,
    NULL,
    "Is the start of the sentient's stun.",
    EV_NORMAL
);
Event EV_Sentient_StunEnd
(
    "stunend",
    EV_DEFAULT,
    NULL,
    NULL,
    "Is the end of the sentient's stun.",
    EV_NORMAL
);
Event EV_Sentient_SetMouthAngle
(
    "mouthangle",
    EV_DEFAULT,
    "f",
    "mouth_angle",
    "Sets the mouth angle of the sentient.",
    EV_NORMAL
);
Event EV_Sentient_SetMaxMouthAngle
(
    "maxmouthangle",
    EV_DEFAULT,
    "f",
    "max_mouth_angle",
    "Sets the max mouth angle.",
    EV_NORMAL
);
Event EV_Sentient_OnFire
(
    "onfire",
    EV_DEFAULT,
    NULL,
    NULL,
    "Called every frame when the sentient is on fire.",
    EV_NORMAL
);
Event EV_Sentient_StopOnFire
(
    "stoponfire",
    EV_DEFAULT,
    NULL,
    NULL,
    "Stops the sentient from being on fire.",
    EV_NORMAL
);
Event EV_Sentient_SpawnBloodyGibs
(
    "spawnbloodygibs",
    EV_DEFAULT,
    "IF",
    "number_of_gibs scale",
    "Spawns some bloody generic gibs.",
    EV_NORMAL
);
Event EV_Sentient_SetMaxGibs
(
    "maxgibs",
    EV_DEFAULT,
    "i",
    "max_number_of_gibs",
    "Sets the maximum amount of generic gibs this sentient will spawn when hit.",
    EV_NORMAL
);
Event EV_Sentient_CheckAnimations
(
    "checkanims",
    EV_DEFAULT,
    NULL,
    NULL,
    "Check the animations in the .tik file versus the statefile",
    EV_NORMAL
);
Event EV_Sentient_DeactivateWeapon
(
    "deactivateweapon",
    EV_DEFAULT,
    "s",
    "side",
    "Deactivate the weapon in the specified hand.",
    EV_NORMAL
);
Event EV_Sentient_ActivateNewWeapon
(
    "activatenewweapon",
    EV_DEFAULT,
    NULL,
    NULL,
    "Activate the new weapon specified by useWeapon. handsurf allows specifying which hand to use for the player",
    EV_NORMAL
);
Event EV_Sentient_PutawayWeapon
(
    "putawayweapon",
    EV_DEFAULT,
    "s",
    "whichHand",
    "Put away or deactivate the current weapon, whichHand can be left or right.",
    EV_NORMAL
);
Event EV_Sentient_Weapon
(
    "weaponcommand",
    EV_DEFAULT,
    "sSSSSSSS",
    "hand arg1 arg2 arg3 arg4 arg5 arg6 arg7",
    "Pass the args to the active weapon in the specified hand",
    EV_NORMAL
);
Event EV_Sentient_UseWeaponClass
(
    "useweaponclass",
    EV_CONSOLE,
    "sI",
    "name weapon_hand",
    "Use the weapon of the specified class in the hand chosen (optional).",
    EV_NORMAL
);
Event EV_Sentient_German
(
    "german",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the sentient a German.",
    EV_NORMAL
);
Event EV_Sentient_American
(
    "american",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the sentient an American.",
    EV_NORMAL
);
Event EV_Sentient_GetTeam
(
    "team",
    EV_DEFAULT,
    NULL,
    NULL,
    "returns 'german' or 'american'",
    EV_GETTER
);
Event EV_Sentient_SetDamageMult
(
    "damagemult",
    EV_DEFAULT,
    "if",
    "location multiplier",
    "Sets the damage multiplier for a particular body location",
    EV_NORMAL
);
Event EV_Sentient_UseLastWeapon
(
    "uselast",
    EV_DEFAULT,
    NULL,
    NULL,
    "Activates the last active weapon",
    EV_NORMAL
);
Event EV_Sentient_ToggleItemUse
(
    "toggleitem",
    EV_CONSOLE,
    NULL,
    NULL,
    "Toggles the use of the player's item (first item if he has multiple)",
    EV_NORMAL
);
Event EV_Sentient_GetThreatBias
(
    "threatbias",
    EV_DEFAULT,
    NULL,
    NULL,
    "Gets the threat bias for this player / AI",
    EV_GETTER
);
Event EV_Sentient_SetThreatBias
(
    "threatbias",
    EV_DEFAULT,
    "i",
    "bias",
    "Sets the threat bias for this player / AI",
    EV_SETTER
);
Event EV_Sentient_SetThreatBias2
(
    "threatbias",
    EV_DEFAULT,
    "i",
    "bias",
    "Sets the threat bias for this player / AI",
    EV_NORMAL
);
Event EV_Sentient_SetupHelmet
(
    "sethelmet",
    EV_DEFAULT,
    "sffss",
    "tikifile popspeed dmgmult surfacename [optional_additional_surface_name]",
    "Gives the sentient a helmet and sets the needed info for it",
    EV_NORMAL
);
Event EV_Sentient_PopHelmet
(
    "pophelmet",
    EV_DEFAULT,
    NULL,
    NULL,
    "Pops a sentient's helmet off if he's got one",
    EV_NORMAL
);
// HZM coop [user 2026-09-04] MAGAZINE EJECT, script entry point for AI. Called from
// anim/reload.scr, which is the only place that knows an ordinary actor is really reloading: most
// AI reload animations carry no attachmodel notetrack for the engine to hook (human_mp40.tik's
// mp40_reload has only `client { entry sound mp40_reload_npc }`), and Weapon::StartReloading has
// exactly one caller (Sentient::ReloadWeapon) that those actors never reach.
Event EV_Sentient_CoopEjectMag
(
    "coop_ejectmag",
    EV_DEFAULT,
    "sS",
    "modelname [tagname]",
    "HZM coop - drop a spent magazine prop from this sentient's weapon",
    EV_NORMAL
);
// HZM coop [goreface, user 2026-12-22] <sentient> coop_headstage <stage> [attacker] [direction] [headgear off 0/1, default 1]
// -> 1 the head took it, 0 refused (gore not Full, protected or a mission NPC, a player, no head left, not flesh).
Event EV_Sentient_CoopHeadStage
(
    "coop_headstage",
    EV_DEFAULT,
    "iEVI",
    "stage attacker direction headgear_off",
    "HZM coop - damages the head's shape for good: 1 skin torn, 2 bone showing, 3 broken open (at the place the direction "
    "enters), 4 = the face destroyed (skull open, brain, broken jaw)",
    EV_RETURN
);
// HZM coop [reload audit phase B] spent cases: revolver reload notetracks drop the FIRED cases (apply_ejectcases.py)
Event EV_Sentient_CoopEjectCases
(
    "coop_ejectcases",
    EV_DEFAULT,
    "sSI",
    "modelname [tagname] [max]",
    "HZM coop - drop the mainhand weapon's spent cases (clip size minus rounds left, capped)",
    EV_NORMAL
);
Event EV_Sentient_DropItems
(
    "dropitems",
    EV_DEFAULT,
    NULL,
    NULL,
    "drops inventory items",
    EV_NORMAL
);
Event EV_Sentient_DontDropWeapons
(
    "dontdropweapons",
    EV_DEFAULT,
    "B",
    "dont_drop",
    "Make the sentient not drop weapons",
    EV_NORMAL
);
Event EV_Sentient_ForceDropWeapon
(
    "forcedropweapon",
    EV_DEFAULT,
    NULL,
    NULL,
    "Force the sentient to drop weapons no matter what level.nodropweapon is.",
    EV_NORMAL
);
Event EV_Sentient_ForceDropWeapon2
(
    "forcedropweapon",
    EV_DEFAULT,
    NULL,
    NULL,
    "Force the sentient to drop weapons no matter what level.nodropweapon is.",
    EV_SETTER
);
Event EV_Sentient_ForceDropHealth
(
    "forcedrophealth",
    EV_DEFAULT,
    NULL,
    NULL,
    "Force the sentient to drop health no matter what level.nodrophealth is.",
    EV_NORMAL
);
Event EV_Sentient_ForceDropHealth2
(
    "forcedrophealth",
    EV_DEFAULT,
    NULL,
    NULL,
    "Force the sentient to drop health no matter what level.nodrophealth is.",
    EV_SETTER
);
Event EV_Sentient_GetForceDropHealth
(
    "forcedrophealth",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get if the sentient is forced to drop health no matter what level.nodrophealth is.",
    EV_GETTER
);
Event EV_Sentient_GetForceDropWeapon
(
    "forcedropweapon",
    EV_DEFAULT,
    NULL,
    NULL,
    "Get if the sentient is forced to drop health no matter what level.nodrophealth is.",
    EV_GETTER
);

//
// Added in OPM
//
Event EV_Sentient_GetNewActiveWeap
(
    "getnewactiveweap",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets new active weapon",
    EV_RETURN
);
Event EV_Sentient_GetNewActiveWeapon
(
    "newActiveWeapon",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets new active weapon",
    EV_GETTER
);
Event EV_Sentient_GetNewActiveWeaponHand
(
    "newActiveWeaponHand",
    EV_DEFAULT,
    NULL,
    NULL,
    "gets the hand of the new active weapon",
    EV_GETTER
);
Event EV_Sentient_GetActiveWeap
(
    "getactiveweap",
    EV_DEFAULT,
    "i",
    "weaponhand",
    "gets currently active weapon in a given hand",
    EV_RETURN
);
/* HZM coop [user 2026-08-21, bug-2027] NON-PERTURBING INVENTORY QUERY. The spawn-kit
   backfill needed to know whether a weapon actually survived the engine's one-primary
   pickup rule before paying for a re-give (gametype flip + item give + model load = the
   reported per-spawn hitch). The only prior probe was the KITHOLD diagnostic, which USES
   each weapon and reads the active one back - it perturbs the hand, so it was dev-gated.
   This reads the inventory directly via FindItem (external name OR model path) and touches
   nothing. */
Event EV_Sentient_CoopHasItem
(
    "coop_hasitem",
    EV_DEFAULT,
    "s",
    "itemname",
    "returns 1 if the sentient's inventory holds the item (external name or model path), else 0",
    EV_RETURN
);
Event EV_Sentient_Client_Landing
(
    "_client_landing",
    EV_DEFAULT,
    "FI",
    "fVolume iEquipment",
    "Play a landing sound that is appropriate to the surface we are landing on\n"
);
// HZM coop - gore tier 2: one step of the GROWING corpse blood pool. Self-chained PostEvent started by
// DropBloodPool; each step layers one more (larger) non-fading coop_bloodpool decal on the same floor point.
// HZM coop [gore phase A, user 2026-10-05] one queued heartbeat of an open artery (see
// Sentient::CoopGoreTryArtery). gen = m_iCoopArteryGen when queued; a stale one is ignored.
Event EV_Sentient_CoopArteryBeat
(
    "_coop_artery_beat",
    EV_DEFAULT,
    "i",
    "gen",
    "HZM coop - internal: one heartbeat of an open artery"
);
Event EV_Sentient_CoopLimbPoolGrow
(
    "_coop_limb_pool_grow",
    EV_DEFAULT,
    "ii",
    "step cut",
    "HZM coop - internal: one ring of the pool spreading under a severed limb's stump"
);
Event EV_Sentient_CoopGorePoolGrow
(
    "_coop_gore_pool_grow",
    EV_DEFAULT,
    "i",
    "step",
    "HZM coop - internal: drop one ring of the growing blood pool under a corpse"
);
// HZM coop - gore tier 1: script hook for heals the engine cannot see (officer canteen, DBNO revive,
// aihandler script-side HP). No arg = full reset (clean uniform + counters + drip removed); with an
// amount = subtract that much healed damage from the gore counter and re-tier (partial heals).
Event EV_Sentient_CoopGoreReset
(
    "gore_reset",
    EV_DEFAULT,
    "F",
    "healed_amount",
    "HZM coop - gore tier 1: clear blood skins/counters (no arg) or credit a partial heal (amount)"
);
// HZM coop - gore tier 1e (extreme explosion-death skins): script hook for SCRIPTED blasts whose applied
// damage does not carry an explosive MOD (e.g. t1l1 truck passengers killed by bare `hurt` when the truck
// blows up). Call `<victim> gore_gibmark` just before/with the scripted blast damage; if the victim dies
// while the mark is fresh (default 2s window) the corpse gets the tier-3 gib skins exactly as if the
// engine had seen MOD_EXPLOSION. Marks on survivors expire harmlessly.
Event EV_Sentient_CoopBlastShield
(
    "blastshield",
    EV_DEFAULT,
    "i",
    "on",
    "HZM coop - bug-1586: 1 = this actor ignores WORLD-attributed explosion damage (mission-critical NPCs only)"
);

Event EV_Sentient_CoopGoreGibMark
(
    "gore_gibmark",
    EV_DEFAULT,
    "F",
    "window_seconds",
    "HZM coop - gore tier 1e: mark this sentient as dying to a scripted explosion (optional window, default 2s)"
);

// HZM coop [user 2026-09-03] - SCRIPT-FORCED DECAPITATION, for authored set pieces.
//
// gore_gibmark above makes a scripted death LOOK like an explosion for the corpse skin tier. This is
// its missing other half: it makes one nominated death take the head off, guaranteed, whatever MOD the
// map's own damage helper happens to carry.
//
// Written for m3l1a's Higgins ramp drop. The five rangers cut down in the doorway die to
// maps/m3l1a.scr::bhit -> global/bullethit.scr:93 -> `damage NULL <dmg> NULL (0 0 0) <dir> (0 0 0)
// <force> 16 17 <loc>`. That 17 is MOD_IMPACT (bg_public.h:496), NOT MOD_BULLET - bullethit.scr's own
// comment table is retail's, which has no MOD_GRENADE and is therefore off by one from index 14 down,
// so the script author wrote "bullet" and this engine hears "impact". CoopGoreModIsExplosive HAS a
// MOD_IMPACT case (:3247) and rejects this anyway, because bullethit passes a NULL inflictor rather
// than a projectile. Measured over every m3l1a log in the repo: 393 kills, 346 mod=17 / 47 mod=9, and
// all 22 `DECAPTRY fired` lines are mod=9. The shipped decap has never once fired on a bhit death.
//
// ROUTES CONSIDERED AND WHY THIS ONE. (1) Have the script deal an explosive MOD: CoopGoreDeathKinetics
// reads the SAME classifier (:2852) and runs FIRST (:1895), so its bBoom branch nodraws the head and
// this function's `already headless` guard bails - you get a thrown blob, not the man's face; it also
// drags an american Actor with a NULL attacker through the m_bCoopBlastShield gate at :1617, whose
// scope has been widened and re-narrowed twice; and it is still a 30% roll. (2) Keep MOD_IMPACT and
// supply a projectile inflictor - newly visible once the enum is read correctly, and it fails
// identically, because that is exactly what makes CoopGoreModIsExplosive (and therefore bBoom) true.
// (3) Deal MOD_SHOTGUN (27 - note 26 is MOD_BASH) - the one value that passes the gate below WITHOUT
// passing CoopGoreModIsExplosive, so kinetics stays dormant and the good decap runs. Needs no engine
// change at all, and is the right fallback if this event is ever refused - but it is still a 30% roll,
// and a set piece that no-shows on 70% of runs is not a set piece. (4) Widen the MOD_IMPACT case to
// accept a NULL inflictor: one line, and it would flip 88% of this map's deaths onto the explosive
// path. Rejected on the measurement above. (5) Let gore_gibmark satisfy this gate too: one line, but
// its only caller in the mod (maps/t1l1.scr:232) would silently start decapitating truck passengers.
//
// ONE-SHOT AND NARROW. The mark is read and cleared before any early-out below, so it can never carry
// onto an unrelated body. It bypasses exactly two things - the MOD gate and the chance roll - and
// nothing else: the dead-gate, the no-gore-on-players rule (bug-785/792), com_blood, the coop_decap
// master switch, the flesh check and the head-surface resolution all still apply. The per-frame budget
// that is the whole reason bug-856 stopped hurting is respected too: a forced decap gets ONE reserved
// slot per server frame on top of it, so the worst case rises from N to N+1 and no further.
Event EV_Sentient_CoopGoreDecapMark
(
    "gore_decap",
    EV_DEFAULT,
    "F",
    "window_seconds",
    "HZM coop - set piece: the next death inside the window decapitates, guaranteed (optional window, default 2s)"
);

CLASS_DECLARATION(Animate, Sentient, NULL) {
    {&EV_Sentient_ReloadWeapon,           &Sentient::ReloadWeapon                 },
    {&EV_Sentient_Attack,                 &Sentient::FireWeapon                   },
    {&EV_Sentient_CoopAiRofShot,          &Sentient::EventCoopAiRofShot           },
    {&EV_Sentient_StopFire,               &Sentient::StopFireWeapon               },
    {&EV_Sentient_Charge,                 &Sentient::ChargeWeapon                 },
    {&EV_Sentient_ReleaseAttack,          &Sentient::ReleaseFireWeapon            },
    {&EV_Sentient_GiveAmmo,               &Sentient::EventGiveAmmo                },
    {&EV_Sentient_GetAmmo,                &Sentient::EventGetAmmo                 },
    {&EV_Sentient_SetAmmo,                &Sentient::EventSetAmmo                 },
    {&EV_Sentient_GiveWeapon,             &Sentient::EventGiveItem                },
    {&EV_Sentient_GiveArmor,              &Sentient::EventGiveItem                },
    {&EV_Sentient_GiveItem,               &Sentient::EventGiveItem                },
    {&EV_Sentient_GiveDynItem,            &Sentient::EventGiveDynItem             },
    {&EV_Sentient_UseItem,                &Sentient::EventUseItem                 },
    {&EV_Sentient_Take,                   &Sentient::EventTake                    },
    {&EV_Sentient_TakeAll,                &Sentient::EventFreeInventory           },
    {&EV_Sentient_SetBloodModel,          &Sentient::SetBloodModel                },
    {&EV_Sentient_GiveTargetname,         &Sentient::EventGiveTargetname          },
    {&EV_Sentient_SetWeaponIdleState,     &Sentient::EventSetWeaponIdleState      },
    {&EV_Sentient_PingForMines,           &Sentient::EventPingForMines            },
    {&EV_Sentient_ForceLandmineMeasure,   &Sentient::EventForceLandmineMeasure    },
    {&EV_Damage,                          &Sentient::ArmorDamage                  },
    {&EV_Sentient_TurnOffShadow,          &Sentient::TurnOffShadow                },
    {&EV_Sentient_TurnOnShadow,           &Sentient::TurnOnShadow                 },
    {&EV_Sentient_JumpXY,                 &Sentient::JumpXY                       },
    {&EV_Sentient_MeleeAttackStart,       &Sentient::MeleeAttackStart             },
    {&EV_Sentient_MeleeAttackEnd,         &Sentient::MeleeAttackEnd               },
    {&EV_Sentient_BlockStart,             &Sentient::BlockStart                   },
    {&EV_Sentient_BlockEnd,               &Sentient::BlockEnd                     },
    {&EV_Sentient_StunStart,              &Sentient::StunStart                    },
    {&EV_Sentient_StunEnd,                &Sentient::StunEnd                      },
    {&EV_Sentient_SetMaxMouthAngle,       &Sentient::SetMaxMouthAngle             },
    {&EV_Sentient_OnFire,                 &Sentient::OnFire                       },
    {&EV_Sentient_StopOnFire,             &Sentient::StopOnFire                   },
    {&EV_Sentient_SpawnBloodyGibs,        &Sentient::SpawnBloodyGibs              },
    {&EV_Sentient_SetMaxGibs,             &Sentient::SetMaxGibs                   },
    {&EV_Sentient_CheckAnimations,        &Sentient::CheckAnimations              },
    {&EV_Sentient_German,                 &Sentient::EventGerman                  },
    {&EV_Sentient_American,               &Sentient::EventAmerican                },
    {&EV_Sentient_GetTeam,                &Sentient::EventGetTeam                 },
    {&EV_Sentient_SetDamageMult,          &Sentient::SetDamageMult                },
    {&EV_Sentient_SetupHelmet,            &Sentient::EventSetupHelmet             },
    {&EV_Sentient_PopHelmet,              &Sentient::EventPopHelmet               },
    {&EV_Sentient_CoopEjectMag,           &Sentient::EventCoopEjectMag            },
    {&EV_Sentient_CoopHeadStage,          &Sentient::EventCoopHeadStage           },
    {&EV_Sentient_CoopEjectCases,         &Sentient::EventCoopEjectCases          },
    {&EV_Sentient_GetThreatBias,          &Sentient::EventGetThreatBias           },
    {&EV_Sentient_SetThreatBias,          &Sentient::EventSetThreatBias           },
    {&EV_Sentient_SetThreatBias2,         &Sentient::EventSetThreatBias           },
    {&EV_Sentient_DeactivateWeapon,       &Sentient::EventDeactivateWeapon        },
    {&EV_Sentient_ActivateNewWeapon,      &Sentient::ActivateNewWeapon            },
    {&EV_Sentient_PutawayWeapon,          &Sentient::PutawayWeapon                },
    {&EV_Sentient_Weapon,                 &Sentient::WeaponCommand                },
    {&EV_Sentient_UseWeaponClass,         &Sentient::EventUseWeaponClass          },
    {&EV_Sentient_UseLastWeapon,          &Sentient::EventActivateLastActiveWeapon},
    {&EV_Sentient_ToggleItemUse,          &Sentient::EventToggleItemUse           },
    {&EV_Sentient_DropItems,              &Sentient::EventDropItems               },
    {&EV_Sentient_DontDropWeapons,        &Sentient::EventDontDropWeapons         },
    {&EV_SetAlpha,                        &Sentient::EventHzmSetAlpha             },
    {&EV_Sentient_ForceDropHealth,        &Sentient::EventForceDropHealth         },
    {&EV_Sentient_ForceDropHealth2,       &Sentient::EventForceDropHealth         },
    {&EV_Sentient_GetForceDropHealth,     &Sentient::EventGetForceDropHealth      },
    {&EV_Sentient_ForceDropWeapon,        &Sentient::EventForceDropWeapon         },
    {&EV_Sentient_ForceDropWeapon2,       &Sentient::EventForceDropWeapon         },
    {&EV_Sentient_GetForceDropWeapon,     &Sentient::EventGetForceDropWeapon      },

    {&EV_Sentient_GetActiveWeap,          &Sentient::GetActiveWeap                },
    {&EV_Sentient_CoopHasItem,            &Sentient::CoopHasItem                  },
    {&EV_Sentient_GetNewActiveWeap,       &Sentient::GetNewActiveWeaponOld        },
    {&EV_Sentient_GetNewActiveWeapon,     &Sentient::GetNewActiveWeapon           },
    {&EV_Sentient_GetNewActiveWeaponHand, &Sentient::GetNewActiveWeaponHand       },
    {&EV_Sentient_Client_Landing,         &Sentient::EventClientLanding           },
    {&EV_Sentient_CoopGorePoolGrow,       &Sentient::EventCoopGorePoolGrow        }, // HZM coop - gore tier 2
    {&EV_Sentient_CoopLimbPoolGrow,       &Sentient::EventCoopLimbPoolGrow        }, // [dismember-60]
    {&EV_Sentient_CoopGoreReset,          &Sentient::EventCoopGoreReset           }, // HZM coop - gore tier 1
    {&EV_Sentient_CoopGoreGibMark,        &Sentient::EventCoopGoreGibMark         }, // HZM coop - gore tier 1e
    {&EV_Sentient_CoopGoreDecapMark,      &Sentient::EventCoopGoreDecapMark       }, // HZM coop [user 2026-09-03]
    {&EV_Sentient_CoopBlastShield,        &Sentient::EventCoopBlastShield         }, // HZM coop - bug-1586
    {&EV_Sentient_CoopArteryBeat,         &Sentient::EventCoopArteryBeat          }, // HZM coop [gore phase A]
    {NULL,                                NULL                                    }
};

Container<Sentient *> SentientList;

void Sentient::EventGiveDynItem(Event *ev)
{
    str      tikiname;
    int      tagnum;
    Vector   offset;
    DynItem *item;

    item                = new DynItem();
    tikiname            = ev->GetString(1);
    item->m_attachPrime = ev->GetString(2);

    item->setModel(tikiname);
    tagnum = gi.Tag_NumForName(edict->tiki, item->m_attachPrime.c_str());
    if (tagnum >= 0 && !item->attach(entnum, tagnum, qtrue, offset)) {
        // invalid tagnum
        delete item;
        return;
    }

    item->setSolidType(SOLID_BBOX);
    item->setMoveType(MOVETYPE_BOUNCE);
    item->takedamage = DAMAGE_YES;
    item->ProcessPendingEvents();
}

Sentient::Sentient()
    : mAccuracy(0.2f)
    , m_bIsAnimal(false)
{
    SentientList.AddObject((Sentient *)this);
    entflags |= ECF_SENTIENT;

    m_bOvercookDied = false;
    m_fCoopAiFireLast = -100.0f;
    m_iCoopAiBurstN   = 0;
    m_fCoopAiRofCredit = 0.0f;
    m_iCoopAiBurstOv   = 0;
    m_fCoopAiDelayOv   = 0.0f;

    if (LoadingSavegame) {
        return;
    }

    viewheight              = 0;
    means_of_death          = MOD_NONE;
    LMRF                    = 0;
    in_melee_attack         = false;
    in_block                = false;
    in_stun                 = false;
    on_fire                 = 0;
    on_fire_stop_time       = 0;
    next_catch_on_fire_time = 0;
    on_fire_tagnums[0]      = -1;
    on_fire_tagnums[1]      = -1;
    on_fire_tagnums[2]      = -1;
    attack_blocked_time     = 0;
    m_fHelmetSpeed          = 0;
    m_fNextBloodTrailTime   = 0;            // HZM coop - blood trail
    m_fCoopWeapAuditTime    = 0;            // HZM coop - bug-2546 held-weapon audit
    m_fCoopBloodSeverity    = 0;            // HZM coop [user 07-29] - blood-trail severity scale
    m_vLastBloodTrailOrigin = vec_zero;     // HZM coop - blood trail
    m_fCoopGoreDamage       = 0;            // HZM coop - gore tier 2 (drips + growing pool)
    m_iCoopGoreSkinTier     = 0;            // HZM coop - gore tier 1 (damage-tier blood skins)
    m_bCoopGoreGibMark      = qfalse;
    m_bCoopHeadGore         = qfalse;        // HZM coop [user 2026-08-17] - headshot face disfigurement
    m_iCoopHeadScore        = 0;
    m_fCoopHeadSide         = 0;
    m_iCoopHeadShotFrame    = -1;
    m_iCoopWoundNext        = 0;            // HZM coop [user 2026-08-17] - wound-prop recycle cursor
    m_iCoopArteryStage      = 0;            // HZM coop [gore phase A] no open artery
    m_iCoopArteryDir        = 0;
    m_iCoopArteryMod        = MOD_BULLET;
    m_iCoopArteryLoc        = HITLOC_NECK;
    m_iCoopArteryTeam       = TEAM_GERMAN;
    m_iCoopArteryGen        = 0;
    m_bCoopArteryDying      = qfalse;
    m_iCoopArteryNext       = 0;
    m_iCoopArteryFlip       = 0;
    m_fCoopArteryStageEnd   = 0;
    for (int li = 0; li < 12; li++) {       // HZM coop [dismember C1]
        m_fCoopLimbPool[li]     = 0;
        m_fCoopLimbPoolTime[li] = 0;
    }
    m_bCoopLimbDying       = qfalse;
    m_bCoopLimbFatal       = qfalse;
    m_bCoopLimbBlast       = qfalse;
    m_iCoopLimbClass       = 0;
    m_iCoopShotFrame       = -1;
    m_iCoopShotChains      = 0;
    m_fCoopLimbPush        = 0.0f;
    m_bCoopArteryScripted  = qfalse;
    m_fCoopLimbBleedT      = 10.0f;
    m_bCoopBlastShield      = qfalse;       // HZM coop - bug-1586: opt-in, NOT team-wide (see TakeDamage)
    m_fCoopGoreGibMarkTime  = 0;            // HZM coop - gore tier 1e
    m_bCoopGoreDecapForce     = qfalse;     // HZM coop [user 2026-09-03] - script-forced decap mark
    m_fCoopGoreDecapForceTime = 0;          // HZM coop [user 2026-09-03]
    m_fCoopLastMagEject       = 0;          // HZM coop [user 2026-09-04] - magazine-eject debounce,
    m_iCoopLastMagKey         = 0;          // HZM coop [user 2026-09-04]   keyed on (time, model)
    m_vCoopPoolPos          = vec_zero;     // HZM coop - gore tier 2
    m_vCoopPoolNormal       = vec_zero;     // HZM coop - gore tier 2
    m_iCoopPoolGen          = 0;            // HZM coop - gore tier 2 (bug-817: continuous pool growth)

    inventory.ClearObjectList();

    m_pNextSquadMate = this;
    m_pPrevSquadMate = this;

    m_Enemy.Clear();

    m_fPlayerSightLevel = 0;
    newWeapon           = NULL;

    eyeposition       = Vector(0, 0, 64);
    charge_start_time = 0;
    poweruptype       = 0;
    poweruptimer      = 0;
    // do better lighting on all sentients
    edict->s.renderfx |= RF_EXTRALIGHT;
    edict->s.renderfx |= RF_SHADOW;
    // sentients have precise shadows
    edict->s.renderfx |= RF_SHADOW_PRECISE;

    m_vViewVariation = Vector(0, 0, 0);
    for (int i = 0; i < MAX_ACTIVE_WEAPONS; i++) {
        activeWeaponList[i] = NULL;
    }

    in_melee_attack = false;
    in_block        = false;
    in_stun         = false;
    attack_blocked  = qfalse;
    max_mouth_angle = 10;

    // touch triggers by default
    flags |= FL_TOUCH_TRIGGERS;

    on_fire         = false;
    max_gibs        = 0;
    next_bleed_time = 0;

    ClearNewActiveWeapon();
    newActiveWeapon.weapon    = NULL;
    holsteredWeapon           = NULL;
    weapons_holstered_by_code = false;
    lastActiveWeapon.weapon   = NULL;
    edict->s.eFlags |= EF_UNARMED;

    m_pVehicle.Clear();
    m_pTurret.Clear();
    m_pLadder.Clear();
    m_iAttackerCount = 0;
    m_pLastAttacker.Clear();

    m_bIsDisguised        = false;
    m_bHasDisguise        = false;
    m_ShowPapersTime      = 0;
    m_iLastHitTime        = 0;
    m_Team                = TEAM_AMERICAN;
    m_iThreatBias         = 0;
    m_bFootOnGround_Right = true;
    m_bFootOnGround_Left  = true;
    iNextLandTime         = 0;
    m_bDontDropWeapons    = false;
    m_bHzmKeepWeaponsOnCorpse = false;

    if (g_realismmode->integer) {
        m_fDamageMultipliers[HITLOC_HEAD]        = 5.0f;
        m_fDamageMultipliers[HITLOC_HELMET]      = 5.0f;
        m_fDamageMultipliers[HITLOC_NECK]        = 5.0f;
        m_fDamageMultipliers[HITLOC_TORSO_UPPER] = 1.0f;
        m_fDamageMultipliers[HITLOC_TORSO_MID]   = 0.95f;
        m_fDamageMultipliers[HITLOC_TORSO_LOWER] = 0.9f;
        m_fDamageMultipliers[HITLOC_PELVIS]      = 0.85f;
    } else {
        m_fDamageMultipliers[HITLOC_HEAD]        = 4.0f;
        m_fDamageMultipliers[HITLOC_HELMET]      = 4.0f;
        m_fDamageMultipliers[HITLOC_NECK]        = 4.0f;
        m_fDamageMultipliers[HITLOC_TORSO_UPPER] = 1.0f;
        m_fDamageMultipliers[HITLOC_TORSO_MID]   = 1.0f;
        m_fDamageMultipliers[HITLOC_TORSO_LOWER] = 1.0f;
        m_fDamageMultipliers[HITLOC_PELVIS]      = 0.9f;
    }

    m_fDamageMultipliers[HITLOC_R_ARM_UPPER] = 0.8f;
    m_fDamageMultipliers[HITLOC_L_ARM_UPPER] = 0.8f;
    m_fDamageMultipliers[HITLOC_R_LEG_UPPER] = 0.8f;
    m_fDamageMultipliers[HITLOC_L_LEG_UPPER] = 0.8f;
    m_fDamageMultipliers[HITLOC_R_ARM_LOWER] = 0.6f;
    m_fDamageMultipliers[HITLOC_L_ARM_LOWER] = 0.6f;
    m_fDamageMultipliers[HITLOC_R_LEG_LOWER] = 0.6f;
    m_fDamageMultipliers[HITLOC_L_LEG_LOWER] = 0.6f;
    m_fDamageMultipliers[HITLOC_R_HAND]      = 0.5f;
    m_fDamageMultipliers[HITLOC_L_HAND]      = 0.5f;
    m_fDamageMultipliers[HITLOC_R_FOOT]      = 0.5f;
    m_fDamageMultipliers[HITLOC_L_FOOT]      = 0.5f;

    m_PrevSentient = m_NextSentient = NULL;
    m_bForceDropHealth              = false;
    m_bForceDropWeapon              = false;
    m_bCoopSidearmSwap              = false;   // memory is not zeroed - seed every member

    Link();
}

Sentient::~Sentient()
{
    Unlink();
    DisbandSquadMate(this);

    SentientList.RemoveObject((Sentient *)this);
    FreeInventory();

    entflags &= ~ECF_SENTIENT;
}

void Sentient::Link()
{
    m_PrevSentient = NULL;
    m_NextSentient = level.m_HeadSentient[m_Team];
    if (m_NextSentient) {
        m_NextSentient->m_PrevSentient = this;
    }
    level.m_HeadSentient[m_Team] = this;
}

void Sentient::Unlink()
{
    if (m_NextSentient) {
        m_NextSentient->m_PrevSentient = m_PrevSentient;
    }
    if (m_PrevSentient) {
        m_PrevSentient->m_NextSentient = m_NextSentient;
    } else {
        level.m_HeadSentient[this->m_Team] = m_NextSentient;
    }

    m_NextSentient = m_PrevSentient = NULL;
}

Vector Sentient::EyePosition(void)
{
    return origin + eyeposition;
}

void Sentient::SetBloodModel(Event *ev)
{
    // HZM coop [user 2026-08-17] - decap assets are registered HERE, on the spawn path, so the
    // first decapitation of a map does not pay a registration spike mid-firefight (bug-856).
    CacheResource("models/fx/coop_stump_neck.tik");
    CacheResource("models/fx/coop_headgib.tik");   // [user 2026-08-19] gore chunk set
    CacheResource("models/fx/coop_gorechunk.tik");
    CacheResource("models/fx/coop_eyegib.tik");
    str name;
    str cache_name;
    str models_dir = "models/";

    if (ev->NumArgs() < 1) {
        return;
    }

    blood_model = ev->GetString(1);
    cache_name  = models_dir + blood_model;
    CacheResource(cache_name.c_str());

    name = GetBloodSpurtName();
    if (name.length()) {
        cache_name = models_dir + name;
        CacheResource(cache_name.c_str());
    }

    name = GetBloodSplatName();
    if (name.length()) {
        CacheResource(name.c_str());
    }

    name = GetGibName();
    if (name.length()) {
        cache_name = models_dir + name;
        CacheResource(cache_name.c_str());
    }
}

void Sentient::AddItem(Item *object)
{
    // HZM 07-19 (bug-920): refuse duplicate entnums - RemoveItem/~Item remove only ONE
    // occurrence, so a double-add leaves a permanently stale entry that dangles once the
    // item entity is freed (the producer shape behind the bug-915/917/919 crash family).
    if (inventory.IndexOfObject(object->entnum)) {
        // HZM bug-924: membership-safe refusal (container holds raw entnums, so the listed int
        // already resolves to this new entity) - but print loudly to timestamp producer activity.
        gi.DPrintf("^~^~^ INVDUP add refused ent=%d model=%s owner=%d\n", object->entnum, object->model.c_str(), entnum);
        return;
    }
    inventory.AddObject(object->entnum);
}

void Sentient::RemoveItem(Item *object)
{
    if (!inventory.IndexOfObject(object->entnum)) {
        return;
    }

    inventory.RemoveObject(object->entnum);

    if (object->IsSubclassOfWeapon()) {
        DeactivateWeapon((Weapon *)object);
    }

    //
    // let the sent know about it
    //
    RemovedItem(object);
}

void Sentient::RemoveWeapons(void)
{
    for (int i = inventory.NumObjects(); i > 0; i--) {
        int     entnum = inventory.ObjectAt(i);
        Weapon *item   = (Weapon *)G_GetEntity(entnum);

        // HZM 07-19 (bug-915): a stale inventory entnum (item freed without owner cleanup) made
        // these unguarded derefs crash - live dump: AV read at Sentient::FindItem+0x95 while using
        // the mine detector. Release builds compile the asserts out, so skip dead slots instead.
        if (item && item->IsSubclassOfWeapon()) {
            item->Delete();
        }
    }
}

Weapon *Sentient::GetWeapon(int index)
{
    for (int i = inventory.NumObjects(); i > 0; i--) {
        int     entnum = inventory.ObjectAt(i);
        Weapon *item   = (Weapon *)G_GetEntity(entnum);

        if (item && item->IsSubclassOfWeapon()) {
            if (!index) {
                return item;
            }

            index--;
        }
    }

    return NULL;
}

Item *Sentient::FindItemByExternalName(const char *itemname)
{
    int   num;
    int   i;
    Item *item;

    num = inventory.NumObjects();
    for (i = 1; i <= num; i++) {
        item = (Item *)G_GetEntity(inventory.ObjectAt(i));
        assert(item);
        if (!item || !item->isSubclassOf(Item)) {
            continue; // HZM 07-19 (bug-915/919): stale OR RECYCLED slot (entnum reused by a non-Item under blast churn - live dump: wild read at FindItem+0xad, addr -1)
        }
        if (!Q_stricmp(item->getName(), itemname)) {
            return item;
        }
    }

    return NULL;
}

Item *Sentient::FindItemByModelname(const char *mdl)
{
    int   num;
    int   i;
    Item *item;
    str   tmpmdl;

    if (Q_stricmpn("models/", mdl, 7)) {
        tmpmdl = "models/";
    }
    tmpmdl += mdl;

    num = inventory.NumObjects();
    for (i = 1; i <= num; i++) {
        item = (Item *)G_GetEntity(inventory.ObjectAt(i));
        assert(item);
        if (!item || !item->isSubclassOf(Item)) {
            continue; // HZM 07-19 (bug-915/919): stale or recycled slot
        }
        if (!Q_stricmp(item->model, tmpmdl)) {
            return item;
        }
    }

    return NULL;
}

Item *Sentient::FindItemByClassName(const char *classname)
{
    int   num;
    int   i;
    Item *item;

    num = inventory.NumObjects();
    for (i = 1; i <= num; i++) {
        item = (Item *)G_GetEntity(inventory.ObjectAt(i));
        assert(item);
        if (!item || !item->isSubclassOf(Item)) {
            continue; // HZM 07-19 (bug-915/919): stale or recycled slot
        }
        if (!Q_stricmp(item->edict->entname, classname)) {
            return item;
        }
    }

    return NULL;
}

// HZM 07-20 (bug-924): stale slots (entity freed while listed; producer at large -
// bug-915/917/919/920/925 family) were only SKIPPED by the guards, so they accumulate:
// walks hide them ("missing" weapons in cycling), FindItem misses so later re-gives spawn
// duplicates, and any unswept walk crashes. Heal: remove every slot that no longer
// resolves to an Item, loudly, so the next incident timestamps the producer.
void Sentient::PruneStaleInventory(void)
{
    for (int i = inventory.NumObjects(); i > 0; i--) {
        Entity *e = G_GetEntity(inventory.ObjectAt(i));
        if (!e || !e->isSubclassOf(Item)) {
            gi.DPrintf("^~^~^ INVSTALE pruned ent=%d slot=%d owner=%d\n", inventory.ObjectAt(i), i, entnum);
            inventory.RemoveObjectAt(i);
        }
    }
}

Item *Sentient::FindItem(const char *itemname)
{
    Item *item;

    PruneStaleInventory(); // HZM bug-924: heal before searching

    item = FindItemByExternalName(itemname);
    if (!item) {
        item = FindItemByModelname(itemname);
        if (!item) {
            item = FindItemByClassName(itemname);
        }
    }
    return item;
}

void Sentient::FreeInventory(void)
{
    int   num;
    int   i;

    PruneStaleInventory(); // HZM bug-924
    Item *item;
    Ammo *ammo;

    // Detach all Weapons
    DetachAllActiveWeapons();

    // Delete all inventory items ( this includes weapons )
    num = inventory.NumObjects();
    for (i = num; i > 0; i--) {
        item = (Item *)G_GetEntity(inventory.ObjectAt(i));
        // HZM 07-19 (bug-919): same stale/recycled-slot guard as FindItem
        if (item && item->isSubclassOf(Item)) {
            item->Delete();
        }
    }
    inventory.ClearObjectList();

    // Remove all ammo
    num = ammo_inventory.NumObjects();
    for (i = num; i > 0; i--) {
        ammo = (Ammo *)ammo_inventory.ObjectAt(i);
        delete ammo;
    }
    ammo_inventory.ClearObjectList();

    if (IsSubclassOfPlayer()) {
        ((Player *)this)->InitMaxAmmo();
    }
}

void Sentient::EventFreeInventory(Event *ev)
{
    FreeInventory();
}

qboolean Sentient::HasItem(const char *itemname)
{
    return (FindItem(itemname) != NULL);
}

qboolean Sentient::HasWeaponClass(int iWeaponClass)
{
    int     i;
    Weapon *weapon;

    // look up for a weapon class
    for (i = 1; i <= inventory.NumObjects(); i++) {
        weapon = (Weapon *)G_GetEntity(inventory.ObjectAt(i));

        if (weapon && weapon->IsSubclassOfWeapon()) {
            if (weapon->GetWeaponClass() & iWeaponClass) {
                // weapon class found
                return qtrue;
            }
        }
    }

    return qfalse;
}

qboolean Sentient::HasPrimaryWeapon(void)
{
    int     i;
    Weapon *weapon;

    // look up for a primary weapon
    for (i = 1; i <= inventory.NumObjects(); i++) {
        weapon = (Weapon *)G_GetEntity(inventory.ObjectAt(i));

        if (weapon && weapon->IsSubclassOfWeapon()) {
            if (!(weapon->GetWeaponClass() & WEAPON_CLASS_MISC) && !weapon->IsSecondaryWeapon()) {
                // Sentient has a primary weapon
                return qtrue;
            }
        }
    }

    return qfalse;
}

qboolean Sentient::HasSecondaryWeapon(void)
{
    int     i;
    Weapon *weapon;

    // look up for a secondary weapon
    for (i = 1; i <= inventory.NumObjects(); i++) {
        weapon = (Weapon *)G_GetEntity(inventory.ObjectAt(i));

        if (weapon && weapon->IsSubclassOfWeapon()) {
            if (weapon->IsSecondaryWeapon()) {
                // Sentient has a secondary weapon
                return qtrue;
            }
        }
    }

    return qfalse;
}

void Sentient::EventGiveTargetname(Event *ev)
{
    int            i;
    str            name;
    qboolean       found;
    ScriptVariable var;
    SimpleEntity  *ent;

    var = ev->GetValue(1);
    var.CastConstArrayValue();

    for (i = var.arraysize(); i > 0; i--) {
        const ScriptVariable *variable = var[i];
        ent                            = variable->simpleEntityValue();
        if (ent && ent->IsSubclassOfItem()) {
            Item *item;

            item = (Item *)ent;
            item->SetOwner(this);
            item->ProcessPendingEvents();
            AddItem(item);
            found = qtrue;
        }
    }

    if (!found) {
        ScriptError("Could not give item with targetname %s to this sentient.\n", name.c_str());
    }
}

Item *Sentient::giveItem(str itemname, int amount)
{
    ClassDef *cls;
    Item     *item;

    item = FindItem(itemname);
    if (item) {
        item->Add(amount);
        return item;
    } else {
        qboolean set_the_model = qfalse;

        // we don't have it, so lets try to resolve the item name
        // first lets see if it is a registered class name
        cls = getClass(itemname);
        if (!cls) {
            SpawnArgs args;

            // if that didn't work lets try to resolve it as a model
            args.setArg("model", itemname);

            cls = args.getClassDef();
            if (!cls) {
                gi.DPrintf("No item called '%s'\n", itemname.c_str());
                return NULL;
            }
            set_the_model = qtrue;
        }
        assert(cls);
        item = (Item *)cls->newInstance();

        if (!item) {
            gi.DPrintf("Could not spawn an item called '%s'\n", itemname.c_str());
            return NULL;
        }

        if (!item->isSubclassOf(Item)) {
            gi.DPrintf("Could not spawn an item called '%s'\n", itemname.c_str());
            delete item;
            return NULL;
        }

        if (set_the_model) {
            // Set the model
            item->setModel(itemname);
        }

        item->SetOwner(this);
        item->ProcessPendingEvents();
        item->setAmount(amount);

        AddItem(item);

        if (item->IsSubclassOfWeapon()) {
            // Post an event to give the ammo to the sentient
            Event *ev1;

            ev1 = new Event(EV_Weapon_GiveStartingAmmo);
            ev1->AddEntity(this);
            item->PostEvent(ev1, level.frametime);
        }

        return item;
    }
    return NULL;
}

void Sentient::takeItem(const char *name)
{
    Item *item;

    item = FindItem(name);
    if (item) {
        gi.DPrintf("Taking item %s away from player\n", item->getName().c_str());

        item->PostEvent(EV_Remove, 0);
        return;
    }

    Ammo *ammo;
    ammo = FindAmmoByName(name);
    if (ammo) {
        gi.DPrintf("Taking ammo %s away from player\n", name);

        ammo->setAmount(0);
    }
}

void Sentient::takeAmmoType(const char *name)
{
    Ammo *ammo;

    ammo = FindAmmoByName(name);
    if (ammo) {
        gi.DPrintf("Taking ammo %s away from player\n", name);

        ammo->setAmount(0);
    }
}

void Sentient::EventUseItem(Event *ev)
{
    str          name;
    weaponhand_t hand = WEAPON_MAIN;

    if (deadflag) {
        return;
    }

    name = ev->GetString(1);

    if (ev->NumArgs() > 1) {
        hand = WeaponHandNameToNum(ev->GetString(2));
    }

    useWeapon(name, hand);
}

void Sentient::EventTake(Event *ev)
{
    takeItem(ev->GetString(1));
}

void Sentient::EventGiveItem(Event *ev)
{
    str   type;
    float amount;

    type = ev->GetString(1);
    if (ev->NumArgs() > 1) {
        amount = ev->GetInteger(2);
    } else {
        amount = 1;
    }

    giveItem(type, amount);
}

qboolean Sentient::DoGib(int meansofdeath, Entity *inflictor)
{
    if (!com_blood->integer) {
        return false;
    }

    if ((meansofdeath == MOD_TELEFRAG) || (meansofdeath == MOD_LAVA)) {
        return true;
    }

    if (health > -75) {
        return false;
    }

    // Impact and Crush < -75 health
    if ((meansofdeath == MOD_IMPACT) || (meansofdeath == MOD_CRUSH)) {
        return true;
    }

    return false;
}

void Sentient::SpawnEffect(str modelname, Vector pos)
{
    Animate *block;

    block = new Animate;
    block->setModel(modelname);
    block->setOrigin(pos);
    block->setSolidType(SOLID_NOT);
    block->setMoveType(MOVETYPE_NONE);
    block->NewAnim("idle");
    block->PostEvent(EV_Remove, 1);
}

int Sentient::CheckHitLocation(int iLocation)
{
    if (iLocation == 1) {
        if (WearingHelmet()) {
            return iLocation;
        } else {
            return HITLOC_HEAD;
        }
    }

    return iLocation;
}

#define WATER_CONVERSION_FACTOR 1.0f

/*
====================
CoopMapNameIsCoop

HZM coop [bug-2574 review] true for a map in the coop set, by NAME. Mirrors coop_mod/main.scr::isCoopEnabledMap
(main.scr:2083): m/e/t + a digit 1-9 + 'l' (m1l1, e2l3, t1l1), training, briefing maps, co_lobby*, coop_*. Compared
lowercased (the script rule assumes lowercase names). Stock multiplayer maps are dm/, obj/ or lib/ paths and can never
match. An over-long name is simply not a coop name.
====================
*/
static bool CoopMapNameIsCoop(const char *map)
{
    char   name[MAX_QPATH];
    size_t len, i;

    if (!map) {
        return false;
    }
    len = strlen(map);
    if (len < 4 || len >= sizeof(name)) {
        return false;
    }
    for (i = 0; i <= len; i++) {
        name[i] = (char)tolower((unsigned char)map[i]);
    }

    switch (name[0]) {
    case 'm':
    case 'e':
    case 't':
        return (name[2] == 'l' && name[1] >= '1' && name[1] <= '9') || !strcmp(name, "training");
    case 'b':
        return name[1] == 'r' && strstr(name, "iefing") != NULL;
    case 'c':
        return strstr(name, "co_lobby") != NULL || (len > 5 && name[4] == '_' && strstr(name, "coop_") != NULL);
    default:
        return false;
    }
}

/*
====================
CoopMpPlayerHit

HZM coop [user 2026-09-13, bug-2574] PLAYER-VS-PLAYER DAMAGE IN MULTIPLAYER.

The coop same-team filter in Sentient::ArmorDamage compares Sentient::m_Team, and it was widened from single
player to every gametype so an officer's reinforcements cannot kill each other and coop teammates cannot
friendly-fire. But every Player is TEAM_AMERICAN - the Sentient constructor sets it and no player tik runs the
`german` event - so in multiplayer that filter also dropped every hit one player landed on another: no kills at
all. Upstream exempted every non-single-player gametype (d5da32b8, sentient.cpp:1513); restoring that would put
friendly fire back into coop, which runs as g_gametype 2.

So the exemption is narrow. A hit counts only when ALL of these hold:
  - not single player, and attacker and victim are two different Players (bots are Players);
  - the coop framework is NOT loaded on this map. coop_mod/main.scr::main assigns level.coop_mainScriptLoaded
    (0 on entry, game.true once up); on a map where it never ran the variable is absent or NIL. Tested by TYPE,
    never by value: ScriptVariable::intValue throws on a non-numeric type, and this runs inside damage;
  - and the map is not a coop map by NAME either (CoopMapNameIsCoop): a coop map whose script failed to compile
    never sets the variable above, but it is still a coop map;
  - then a telefrag always counts, as in stock; otherwise free-for-all, different teams, or g_teamdamage on. A
    same-team hit only gets here at all when Player::ArmorDamage's own g_teamdamage gate let it through.
An Actor on either end falls through to the m_Team rule exactly as before.
====================
*/
static bool CoopMpPlayerHit(Sentient *victim, Sentient *attacker, int meansofdeath)
{
    ScriptVariable *pCoop;
    Player         *pAtk;
    Player         *pVic;

    if (g_gametype->integer == GT_SINGLE_PLAYER || !victim || !attacker || attacker == victim) {
        return false;
    }
    if (!attacker->IsSubclassOfPlayer() || !victim->IsSubclassOfPlayer()) {
        return false;
    }

    pCoop = level.vars ? level.vars->GetVariable("coop_mainScriptLoaded") : NULL;
    if (pCoop && pCoop->GetType() != VARIABLE_NONE) {
        return false;
    }

    // HZM-MP-BEGIN(mp_pvp_campaign)
    // [bug-2713] MP MODES ON CAMPAIGN MAPS. Push / Base Assault / etc. run SP campaign maps as MP arenas
    // (sv_mpForceArena), and the level var coop_mpRun is set on exactly those sessions - never on a coop map (a
    // level load wipes it, and only the MP framework writes it). That flag definitively marks an MP session
    // where PvP MUST work, so it OVERRIDES the coop-map-NAME heuristic below - which would otherwise block every
    // hit because the map (m2l1, m3l3, ...) is a campaign-map name. Tested by TYPE, never by value (intValue
    // throws on a non-numeric type, and this runs inside the damage path).
    {
        ScriptVariable *pMpRun = level.vars ? level.vars->GetVariable("coop_mpRun") : NULL;
        if (pMpRun && pMpRun->GetType() != VARIABLE_NONE) {
            // MP arena session: fall through to the normal DM team check below (skip the coop-map-name block).
        } else if (CoopMapNameIsCoop(level.mapname.c_str())) {
            return false;
        }
    }
    // HZM-MP-END(mp_pvp_campaign)

    // stock lets a telefrag through whatever the teams; Player::ArmorDamage already exempts it from its team gate
    if (meansofdeath == MOD_TELEFRAG) {
        return true;
    }

    if (g_gametype->integer == GT_FFA) {
        return true;
    }

    pAtk = static_cast<Player *>(attacker);
    pVic = static_cast<Player *>(victim);
    if (!pAtk->GetDM_Team() || !pVic->GetDM_Team()) {
        return false;
    }
    return pAtk->GetDM_Team() != pVic->GetDM_Team() || g_teamdamage->integer != 0;
}

// HZM-MP-BEGIN(mp_gore)
// [user 2026-09-21] MP GORE. The coop gore systems (blood-skin tiers, head disfigure, headshot pool/FX) are
// deliberately OFF for players in coop - bug-792, "blood appearing on my skin" looked wrong on your own body
// in 3P/freecam. In MP you see ENEMY bodies far more than your own and the user wants full gore there, so this
// session flag lifts the bug-792 player guards for MP ONLY. It is the level var coop_mpRun, set only on MP
// arena sessions and wiped by any level load - never present on a coop map. Read by TYPE, never by value
// (intValue throws on a non-numeric type, and these run inside the damage/gore path). Coop is byte-unchanged:
// coop_mpRun is absent there, so this returns false and every bug-792 guard still returns for coop players.
static bool CoopMpGoreSession(void)
{
    ScriptVariable *pMpRun = level.vars ? level.vars->GetVariable("coop_mpRun") : NULL;
    return (pMpRun && pMpRun->GetType() != VARIABLE_NONE);
}
// HZM-MP-END(mp_gore)

void Sentient::ArmorDamage(Event *ev)
{
    Entity   *inflictor;
    Sentient *attacker;
    float     damage;
    Vector    momentum;
    Vector    position;
    Vector    normal;
    Vector    direction;
    Event     event;
    int       dflags;
    int       meansofdeath;
    int       knockback;
    int       location;

    //qboolean	blocked;
    float damage_red;
    float damage_green;
    float damage_time;
    //qboolean	set_means_of_death;

    static bool    tmp          = false;
    static cvar_t *AIDamageMult = NULL;

    if (!tmp) {
        tmp          = true;
        AIDamageMult = gi.Cvar_Get("g_aiDamageMult", "1.0", 0);
    }

    // HZM coop [user 2026-08-20] bug-1975 - THE DEAD BRANCH. This early-out is what made every
    // post-death gore path unreachable dead code; see Sentient::CoopGoreCorpseDamage for the full
    // story. Everything BELOW this line is the LIVING damage pipeline and is deliberately left
    // untouched: a corpse never reaches health, pain, knockback, EV_Killed or any AI reaction.
    if (IsDead()) {
        CoopGoreCorpseDamage(ev);
        return;
    }

    attacker     = (Sentient *)ev->GetEntity(1);
    damage       = ev->GetFloat(2);
    inflictor    = ev->GetEntity(3);
    position     = ev->GetVector(4);
    direction    = ev->GetVector(5);
    normal       = ev->GetVector(6);
    knockback    = ev->GetInteger(7);
    dflags       = ev->GetInteger(8);
    meansofdeath = ev->GetInteger(9);
    location     = CheckHitLocation(ev->GetInteger(10));

    if (location == HITLOC_MISS) {
        return;
    }

    if ((takedamage == DAMAGE_NO) || (movetype == MOVETYPE_NOCLIP)) {
        return;
    }

    // HZM coop - SELECTIVE ally protection. The coop OFFICER and all its reinforcements/bodyguards carry the
    // RF_COOP_BOSS render flag. Drop any damage a GERMAN "boss" actor deals to an ALLIED AI actor (an Actor --
    // not a player -- on the american team), so the mission's scripted squad survives the coop boss waves.
    // Normal (untagged) enemies still hurt allies, so a map's "too many casualties" fail can still fire, and
    // players still take boss damage (a Player is not an Actor).
    // FIXED 2026-07-03: the check used to drop damage from ANY boss-flagged attacker to ANY cross-team actor --
    // but allied PARADROP troopers also carry RF_COOP_BOSS (it drives their overhead star icon), so every
    // paratrooper bullet into a german Actor was silently zeroed (ALLYFIRE log: hits=1 dmg=0 -> "paratroopers
    // shooting the shit out of the enemy AI and they aren't dying"). Protection is now DIRECTIONAL: only a
    // german boss attacking an american AI is blocked.
    if (attacker && attacker != this && (attacker->edict->s.renderfx & RF_COOP_BOSS)
        && attacker->m_Team == TEAM_GERMAN && IsSubclassOfActor() && m_Team == TEAM_AMERICAN) {
        return;
    }

    // HZM coop - script blast shield for allied mission NPCs. The player-callable bombing run delivers its
    // damage via the script radiusdamage command, which attributes the explosion to WORLD (see
    // ScriptThread::EventRadiusDamage: RadiusDamage(origin, world, world, ..., MOD_EXPLOSION, ...)). Allied
    // escort actors have ~100hp, so one 600-damage bomb instantly killed mission-critical NPCs -- on t1l3 the
    // captain's death fires missionfailed and the private/colonel deaths break the ride/balcony gags ("bombing
    // run killed the colonel"). Drop world-attributed explosion damage to AMERICAN AI actors in coop only;
    // players and german AI still take full blast damage, and weapon/grenade explosions (attributed to their
    // owner) still hurt allies.
    // [user 08-08] bug-1586 - NARROWED from "every allied actor" to "actors that opted in". The old
    // blanket test made the whole allied squad immune to every world-attributed blast, which is why
    // mortars and artillery could not wound, gib or even scratch them - the damage never arrived, so
    // no gore path ever ran. That was far broader than the defect it was written for. Mission-critical
    // NPCs now set `blastshield 1` and keep exactly the old protection; ordinary allied AI take the
    // blast, bleed and gib, and via coop_mod/allysquad.scr go DOWN rather than die outright - so
    // losing them is recoverable instead of instant.
    // [user 2026-08-31] bug-2193 - THE OPT-IN TERM ABOVE WAS NEVER ADDED. Everything the bug-1586 note
    // describes was written except the one thing that makes it opt-in: m_bCoopBlastShield is declared
    // (sentient.h:246), initialised (sentient.cpp:831) and set by the script event (sentient.cpp:3917),
    // and until this line was read NOWHERE in the tree. So the blanket immunity bug-1586 says it removed
    // was still live, and every world-attributed explosion in coop did exactly nothing to allied AI.
    // That is not just a missing gore path: script `radiusdamage` is world-attributed (ScriptThread::
    // EventRadiusDamage -> RadiusDamage(origin, world, world, ..., MOD_EXPLOSION)), so any retail set
    // piece that kills its own allied extras with radiusdamage silently failed in coop and left them
    // alive, frozen in whatever animation they were holding, forever. m3l1a's body-drag pair is the
    // reported case: dragging_guys_blow (:4431) plays drag_dragging / drag_beingdragged, waits 7s and
    // fires `radiusdamage 4000 256` to finish both men. The blast never arrived, so the two stood there
    // for the rest of the map - one miming a drag with empty hands, the other lying beside him.
    // Adding the term restores the documented intent exactly:
    //   * opted-in NPCs keep the old protection - across the whole mod that is precisely two actors,
    //     t1l3's captain and private (maps/t1l3.scr:122-123), the case the shield was written for.
    //   * ordinary allied AI take the blast again, so they bleed, gib, and go DOWN rather than die
    //     outright via coop_mod/allysquad.scr, which manages the authored friendly squad only.
    //   * scripted extras that are not in that squad - like the drag pair - simply die, which is what
    //     their set piece has been waiting on.
    // Not a risk to t1l3's colonel despite what the note above implies: he is a GERMAN officer (the
    // map's objective 1 is "Track and Eliminate the Colonel"), and this gate only ever applied to
    // m_Team == TEAM_AMERICAN.
    if (m_bCoopBlastShield && g_gametype->integer != GT_SINGLE_PLAYER && meansofdeath == MOD_EXPLOSION
        && IsSubclassOfActor() && m_Team == TEAM_AMERICAN
        && (!attacker || (Entity *)attacker == (Entity *)world)) {
        return;
    }

    if ((!isClient() || g_gametype->integer != GT_SINGLE_PLAYER)
        && (location > HITLOC_GENERAL && location < NUMBODYLOCATIONS)) {
        damage *= m_fDamageMultipliers[location];
    } else if (isClient() && attacker && attacker->IsSubclassOfActor() && g_gametype->integer == GT_SINGLE_PLAYER) {
        damage *= AIDamageMult->value;
    }

    // See if sentient is immune to this type of damage
    if (Immune(meansofdeath)) {
        /*
        means_of_death = meansofdeath;

        // Send pain event
        event = new Event( EV_Pain );
        event->AddEntity( attacker );
        event->AddFloat( 0 );
        event->AddVector( position );
        event->AddVector( direction );
        event->AddVector( normal );
        event->AddInteger( knockback );
        event->AddInteger( dflags );
        event->AddInteger( meansofdeath );
        event->AddInteger( location );

        ProcessEvent( event );
*/
        return;
    }

    // See if the damage is melee and high enough on actor

    /*
    if( deadflag )
    {
        // Spawn a blood spurt if this model has one
        if( ShouldBleed( meansofdeath, true ) )
        {
            AddBloodSpurt( direction );

            if( ShouldGib( meansofdeath, damage ) )
                ProcessEvent( EV_Sentient_SpawnBloodyGibs );
        }

        means_of_death = meansofdeath;

        if( meansofdeath == MOD_FIRE )
            TryLightOnFire( meansofdeath, attacker );

        // Send pain event
        event = new Event( EV_Pain );
        event->AddEntity( attacker );
        event->AddFloat( damage );
        event->AddVector( position );
        event->AddVector( direction );
        event->AddVector( normal );
        event->AddInteger( knockback );
        event->AddInteger( dflags );
        event->AddInteger( meansofdeath );
        event->AddInteger( location );

        ProcessEvent( event );

        return;
    }
*/

    // Do the kick
    if (!(dflags & DAMAGE_NO_KNOCKBACK)) {
        if ((knockback) && (movetype != MOVETYPE_NONE) && (movetype != MOVETYPE_STATIONARY)
            && (movetype != MOVETYPE_BOUNCE) && (movetype != MOVETYPE_PUSH) && (movetype != MOVETYPE_STOP)) {
            float  m;
            Event *immunity_event;

            if (mass < 20) {
                m = 20;
            } else {
                m = mass;
            }

            direction.normalize();
            if (isClient() && (attacker == this) && deathmatch->integer) {
                momentum = direction * (1700.0f * (float)knockback / m); // the rocket jump hack...
            } else {
                momentum = direction * (500.0f * (float)knockback / m);
            }

            if (dflags & DAMAGE_BULLET) {
                // Clip the z velocity for bullet weapons
                if (momentum.z > 75) {
                    momentum.z = 75;
                }
            }
            velocity += momentum;

            // Make this sentient vulnerable to falling damage now

            if (Immune(MOD_FALLING)) {
                immunity_event = new Event(EV_Entity_RemoveImmunity);
                immunity_event->AddString("falling");
                ProcessEvent(immunity_event);
            }
        }
    }

    if (g_debugdamage->integer) {
        G_DebugDamage(damage, this, attacker, inflictor);
    }

    // COOP: same-team damage is filtered in ALL gametypes (was SP-only) so the officer's
    // reinforcements/bodyguards can't kill each other or the officer, and coop teammates don't friendly-fire.
    // HZM coop [bug-2574] ...except a hit one player lands on another in multiplayer - see CoopMpPlayerHit.
    float fCoopPrevHealth = health; // HZM coop - headshot-kill confirm reads the alive->dead edge below
    if (!(flags & FL_GODMODE)
        && (!(attacker) || (attacker) == this
            || !(attacker->IsSubclassOfSentient()) || (attacker->m_Team != m_Team)
            || CoopMpPlayerHit(this, attacker, meansofdeath))) {
        health -= damage;
        // HZM coop - gore tier 2: accumulate APPLIED damage only. Gore tiers key on this, never on health
        // fraction, because aihandler.scr fakes rank-and-file AI health at 5000 (real HP lives script-side).
        m_fCoopGoreDamage += damage;
        CoopGoreUpdateSkinTier(); // HZM coop - gore tier 1: bloody the uniform as damage accumulates
        if (damage < 100000.0f) {
            // HZM coop - gore tier 3: wound prop at the hit point. [gorehead] Not for a scripted kill blow: aihandler.scr
            // re-sends the killing bullet as 150000 damage at the same spot, so every kill left TWO wounds for one round.
            CoopGoreTryWoundProp(location, meansofdeath, position);
        }
        CoopGoreTryArtery(location, meansofdeath, position, attacker); // HZM coop [gore phase A] artery spurt + bleed-out
        CoopWallBloodFx(attacker, location, meansofdeath, position, direction, damage); // HZM coop [user 2026-11-29] wall spatter
        CoopLimbDamage(attacker, inflictor, damage, position, meansofdeath, location, qfalse); // HZM coop [dismember C1]
    }

    // Set means of death
    means_of_death = meansofdeath;

    /*
    // Spawn a blood spurt if this model has one
    if( ShouldBleed( meansofdeath, false ) && !blocked )
    {
        AddBloodSpurt( direction );

        if( ( this->isSubclassOf( Actor ) || damage > 10 ) && ShouldGib( meansofdeath, damage ) )
            ProcessEvent( EV_Sentient_SpawnBloodyGibs );
    }
*/

    if (health <= 0) {
        // See if we can kill this actor or not

        if (this->IsSubclassOfActor()) {
            Actor *act = (Actor *)this;

            if (act->IsImmortal()) {
                health = 1;
            }
        }
    }

    // HZM coop [user 2026-08-28] HIT CONFIRMATION. Retail's CGM_NOTIFY_HIT fires from Player::Pain only,
    // so it is player-on-player and does nothing in PvE - which is the entire coop case. Sent from here
    // instead, for the same reason the headshot cue below lives here: rank-and-file AI carry the
    // aihandler health buffer, so a player's bullet only WOUNDS them engine-side and the real killing
    // blow arrives through this same event.
    //
    // MSG_SetClient zeroes the receive mask and sets one bit, so this reaches the shooter and nobody
    // else - the only genuinely single-recipient channel the engine has. The payload is a 6-bit type,
    // which is why a per-hit message is affordable at MG fire rates.
    //
    // THROTTLED, and not for bandwidth: a shotgun resolves as ~12 separate pellet hits, and without this
    // one trigger pull would fire twelve markers and twelve ticks. A kill is never throttled - missing a
    // kill confirm is far worse than an extra one.
    // HZM coop [user 2026-08-30] SHOOT THE RIFLE OUT OF HIS HANDS -> HE DRAWS A SIDEARM.
    //
    // The engine reports hand hits (HITLOC_R_HAND / HITLOC_L_HAND, q_shared.h:1444), so the trigger is
    // real marksmanship rather than a dice roll on any hit.
    //
    // WHY A SWAP AND NOT A DROP: the AI has NO think state for retrieving anything - the full set is
    // ATTACK/BADPLACE/CURIOUS/DISGUISE/GRENADE/IDLE/KILLED/NOCLIP/PAIN/VOID - so a disarmed actor can
    // never pick his weapon back up, and bug-1959b recorded what a weaponless actor actually does: his
    // re-draw loop retries every think tick (30 ms spam) while his anims keep posing armed. That is the
    // trap this design avoids entirely. EventGiveWeaponInternal does Holster -> RemoveWeapons ->
    // giveItem -> Unholster in ONE call, so there is never a weaponless frame to go wrong.
    //
    // Once per actor: losing the rifle should be a memorable moment, not a mechanic to farm. And only
    // if he is actually holding a long gun - a man already on a pistol has nothing to lose.
    if (!m_bCoopSidearmSwap && health > 0 && attacker && attacker->IsSubclassOfPlayer()
        && !IsSubclassOfPlayer() && IsSubclassOfActor()
        && (location == HITLOC_R_HAND || location == HITLOC_L_HAND)) {
        static cvar_t *pSA = NULL, *pSAC = NULL;
        if (!pSA)  { pSA  = gi.Cvar_Get("coop_sidearmSwap", "1", CVAR_ARCHIVE); }
        if (!pSAC) { pSAC = gi.Cvar_Get("coop_sidearmSwapChance", "0.6", CVAR_ARCHIVE); }

        if (pSA->integer && random() < pSAC->value) {
            Weapon *pCur = GetActiveWeapon(WEAPON_MAIN);
            int     cls  = pCur ? pCur->GetWeaponClass() : 0;

            if (pCur && !(cls & WEAPON_CLASS_PISTOL)) {
                // weapon_internal takes a TIK PATH, not the display name - retail's own global/weapon.scr
                // maps `case "colt 45":` to models/weapons/colt45.tik before calling it. Passing a name
                // here would FAIL the give, and a failed give is bug-1959b exactly: Holster and
                // RemoveWeapons have already run, so the actor is left weaponless, posing armed, with his
                // re-draw loop retrying every think tick.
                Actor      *pAct  = static_cast<Actor *>(this);
                                // P38, not the Luger: lugerp08.tik ships only in the extra-weapons pack, so on a stock
                // install the give would FAIL - and a failed give is bug-1959b (Holster and RemoveWeapons
                // have already run). p38.tik is in Pak0, and the Walther P38 was the standard German
                // sidearm by 1944 anyway, with the Luger being phased out. Correct and always present.
                // TEAM is authoritative in coop and is what decides an allied vs Axis sidearm: allied AI are
                // force-teamed to TEAM_AMERICAN (aihandler.scr), while SP map actors routinely leave
                // m_iNationality at ACTOR_NATIONALITY_DEFAULT (it is only set by an explicit `nationality usa`
                // spawn key). Keying on nationality alone therefore fell through to the P38 default and handed
                // American soldiers a Walther P38 - an Axis pistol - when disarmed (bug-2661, user-reported).
                // Use the team first; fall back to nationality only when no team is set. p38.tik/colt45.tik are
                // both in Pak0 so the give never fails (bug-1959b).  TIK PATH, not the display name.
                const char *pSide;
                if (m_Team == TEAM_AMERICAN) {
                    pSide = "models/weapons/colt45.tik";   // allies (US/UK/USSR are all TEAM_AMERICAN in coop)
                } else if (m_Team == TEAM_GERMAN) {
                    pSide = "models/weapons/p38.tik";       // Axis
                } else {
                    switch (pAct->m_iNationality) {
                    case ACTOR_NATIONALITY_AMERICAN:
                    case ACTOR_NATIONALITY_BRITISH:
                        pSide = "models/weapons/colt45.tik";
                        break;
                    default:
                        pSide = "models/weapons/p38.tik";
                        break;
                    }
                }

                m_bCoopSidearmSwap = true;   // latch BEFORE the give, so a failed give cannot loop
                {
                    // EV_Actor_WeaponInternal lives in actor.cpp and is not declared in any header, so
                    // it is reached by its registered command name rather than by including actor.cpp's
                    // internals here. Listener resolves the name through the same table the script
                    // parser uses (listener.h:321).
                    Event *pEv = new Event("weapon_internal");
                    pEv->AddString(pSide);
                    pAct->ProcessEvent(pEv);
                }
            }
        }
    }

    // Two ways to earn a hit/kill marker + the dm_hit_notify/dm_kill_notify cue on the attacker's client:
    //   COOP - a player wounds/kills an ENEMY-TEAM AI (the original path);
    //   MP   - a player wounds/kills an ENEMY player, via CoopMpPlayerHit (the same mp_pvp_campaign predicate
    //          that lets MP PvP damage through - it already requires two enemy Players and is coop-safe:
    //          returns false whenever the coop framework is loaded, so this cannot fire on a coop map).
    // The client half (CG_CoopHitMark draw + PlaySound dm_*_notify) is coop-agnostic, so enabling the send
    // here is all MP needs. [user 2026-09-21: "make it work just like coop"]
    // HZM coop - Hardcore (user 2026-09-25): no hit / kill confirmation in coop - neither the marker nor the tick, and
    // gated HERE so an old client gets it too. The coop-owned serverinfo flag is 0 on every MP map (G_SpawnEntities),
    // so the MP PvP half below is untouched.
    static cvar_t *pCoopHc = NULL;
    if (!pCoopHc) {
        pCoopHc = gi.Cvar_Get("g_coopHardcore", "0", CVAR_SERVERINFO | CVAR_ROM);
    }
    if (attacker && attacker->IsSubclassOfPlayer() && attacker->IsSubclassOfSentient()
        && ((!IsSubclassOfPlayer() && attacker->m_Team != m_Team && !pCoopHc->integer)
            || CoopMpPlayerHit(this, attacker, meansofdeath))) {
        Player  *pAtk   = static_cast<Player *>(attacker);
        qboolean bKill  = (fCoopPrevHealth > 0 && health <= 0) ? qtrue : qfalse;

        if (bKill || level.time >= pAtk->m_fCoopHitMarkNext) {
            if (!bKill) {
                pAtk->m_fCoopHitMarkNext = level.time + 0.05f;
            }
            gi.MSG_SetClient(pAtk->edict - g_entities);
            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol,
                                                bKill ? CGM_NOTIFY_KILL : CGM_NOTIFY_HIT));
            gi.MSG_EndCGM();
        }
    }

    // HZM coop - CONFIRMED HEADSHOT KILL (cue + guaranteed visible feedback). Lives HERE, not in
    // BulletAttack, because rank-and-file AI carry the aihandler 5000-health buffer: the player's
    // bullet only WOUNDS them engine-side and the real killing blow is the pain handler's scripted
    // overkill (aihandler.scr::handlePain), which preserves attacker/position/direction/MOD/location
    // and arrives through this same event - the old BulletAttack hook could never see those kills.
    // Engine-side kills (buffer-less sentients, dogs) pass through here too, so this is the single
    // choke point; IsDead() at the top makes any later script overkill on the same corpse a no-op,
    // and the same-team damage filter above means an allied victim never reaches health <= 0.
    // Headshot KILL "clink": a COOP AI-enemy headshot kill OR an MP PvP headshot kill (CoopMpPlayerHit,
    // coop-safe). The client plays coop_headshot off the coop_hsCue counter (cg_view.c) - coop-agnostic, so
    // MP gets the cue for free. [user 2026-09-21]
    // [gore109 ally parity] the headshot GORE goes with any shooter: an ally is killed by German AI, never by a player, so
    // gating the whole block on a player attacker left every allied headshot with a clean face. The cue stays the
    // player shooter's.
    if (fCoopPrevHealth > 0 && health <= 0 && attacker && !attacker->IsSubclassOfPlayer() && attacker->IsSubclassOfSentient()
        && !IsSubclassOfPlayer()
        && (meansofdeath == MOD_BULLET || meansofdeath == MOD_FAST_BULLET || meansofdeath == MOD_SHOTGUN)
        && (location == HITLOC_HEAD || location == HITLOC_HELMET || location == HITLOC_NECK)) {
        CoopHeadshotKillFx(position, direction);
        CoopGoreDisfigureHead();
        CoopGoreHeadshotExtras(position, direction);
    }
    if (fCoopPrevHealth > 0 && health <= 0 && attacker && attacker->IsSubclassOfPlayer()
        && (meansofdeath == MOD_BULLET || meansofdeath == MOD_FAST_BULLET || meansofdeath == MOD_SHOTGUN)
        && (location == HITLOC_HEAD || location == HITLOC_HELMET || location == HITLOC_NECK)
        && (!IsSubclassOfPlayer() || CoopMpPlayerHit(this, attacker, meansofdeath))) {
        // [found 2026-08-28] THIS WAS NOT SHOOTER-ONLY. Entity::Sound ends in gi.Sound -> SV_Sound,
        // which loops EVERY active client, and CHAN_LOCAL then makes it a 2D listener-positioned sound
        // at full volume with no attenuation - so in 4-player coop all four players heard every headshot
        // cue as if it were their own. It reads as correct because CHAN_LOCAL sounds local. Published as
        // a per-client counter instead: `set coop_*` is auto-allowed by the servercmd filter and reaches
        // exactly one client. Headshot kills are rare, so one server command each is cheap.
        {
            Player *pAtkHs = static_cast<Player *>(attacker);
            pAtkHs->m_iCoopHsCueSent++;
            gi.SendServerCommand(pAtkHs->edict - g_entities,
                                 "stufftext \"set coop_hsCue %d\"", pAtkHs->m_iCoopHsCueSent);
        }
        // GORE FX: coop AI victims always; [user 2026-09-21 MP gore pass] MP PvP player victims too
        // (CoopMpPlayerHit). The bug-792 player guards INSIDE these fns are lifted for MP sessions
        // (CoopMpGoreSession), so an MP headshot kill gets the full face gore. Coop players stay clean.
        if (!IsSubclassOfPlayer() || CoopMpPlayerHit(this, attacker, meansofdeath)) {
            CoopHeadshotKillFx(position, direction);
            CoopGoreDisfigureHead(); // HZM coop [user 2026-08-17] - and leave the face unrecognisable
            CoopGoreHeadshotExtras(position, direction); // HZM coop [user 2026-08-19] - brain chunks + eyeball
        }
    }

    // HZM coop [user 2026-08-19] death kinetics: corpse impulse on every kill; explosion kills spray meat and
    // a slice decapitate (bug-866 safe pattern). Coop = AI victims; [user 2026-09-21 MP gore] MP PvP player
    // victims too - the impulse makes MP deaths read physical, and the chunk/decap half self-gates on a
    // blood_model + a separately-skinned head surface, so it degrades silently where a model lacks them.
    if (fCoopPrevHealth > 0 && health <= 0
        && (!IsSubclassOfPlayer() || CoopMpPlayerHit(this, attacker, meansofdeath))) {
        CoopGoreDeathKinetics(position, direction, damage, meansofdeath, inflictor);
    }

    if (meansofdeath == MOD_SLIME) {
        damage_green = damage / 50;
        if (damage_green > 1.0f) {
            damage_green = 1.0f;
        }
        if ((damage_green < 0.2) && (damage_green > 0)) {
            damage_green = 0.2f;
        }
        damage_red = 0;
    } else {
        damage_red = damage / 50;
        if (damage_red > 1.0f) {
            damage_red = 1.0f;
        }
        if ((damage_red < 0.2) && (damage_red > 0)) {
            damage_red = 0.2f;
        }
        damage_green = 0;
    }

    damage_time = damage / 50;

    if (damage_time > 2) {
        damage_time = 2;
    }

    //SetOffsetColor(damage_red, damage_green, 0, damage_time);

    if (health < 0.1) {
        // Make sure health is now 0

        health = 0;

        // HZM coop - gore tier 1 (bug-735): the KILLING BLOW always leaves a heavy-tier corpse. Without
        // this, enemies that died before crossing the accumulated-damage gates (fast TTK is the norm)
        // kept a clean uniform. Saturating the counter and re-tiering routes through every existing gate
        // (com_blood / coop_goreSkins / bleedable check) inside CoopGoreUpdateSkinTier.
        m_fCoopGoreDamage = 999999.0f;
        CoopGoreUpdateSkinTier();

        // HZM coop - gore tier 1e: an EXPLOSION kill (native explosive MOD, direct projectile impact,
        // or a fresh script gore_gibmark) upgrades the corpse from the heavy tier to the extreme
        // gib-splatter skins (index 3), with a per-corpse random coverage pattern.
        CoopGoreTryGibSkins(meansofdeath, inflictor);

        // HZM coop [user 2026-08-17] - and it may take the head clean off (chance-gated,
        // per-frame budgeted). Runs AFTER the gib skins so the severed head inherits them.
        CoopGoreTryDecapitate(meansofdeath, inflictor, location);

        DropBloodPool(); // HZM coop - leave a persistent blood pool under the body where it dies

        CoopGoreTryDripAttach(qtrue); // HZM coop - gore tier 2: short full-rate bleed-out drip on the corpse

        CoopArteryOnDeath(); // HZM coop [gore phase A] an open artery drops to weak beats and stops

        if (attacker) {
            const EntityPtr attackerPtr = attacker;

            // Added in OPM
            event = Event(EV_GotKill);
            event.AddEntity(this);
            event.AddInteger(damage);
            event.AddEntity(inflictor);
            event.AddInteger(meansofdeath);
            event.AddInteger(0);

            attackerPtr->ProcessEvent(event);
            if (attackerPtr) {
                attackerPtr->delegate_gotKill.Execute(event);
            }
        }

        event = Event(EV_Killed, 10);
        event.AddEntity(attacker);
        event.AddFloat(damage);
        event.AddEntity(inflictor);
        event.AddVector(position);
        event.AddVector(direction);
        event.AddVector(normal);
        event.AddInteger(knockback);
        event.AddInteger(dflags);
        event.AddInteger(meansofdeath);
        event.AddInteger(location);

        ProcessEvent(event);
        delegate_killed.Execute(event);
    }

    if (health > 0) {
        // Send pain event
        event = Event(EV_Pain, 10);
        event.AddEntity(attacker);
        event.AddFloat(damage);
        event.AddEntity(inflictor);
        event.AddVector(position);
        event.AddVector(direction);
        event.AddVector(normal);
        event.AddInteger(knockback);
        event.AddInteger(dflags);
        event.AddInteger(meansofdeath);
        event.AddInteger(location);

        ProcessEvent(event);

        CoopGoreTryDripAttach(qfalse); // HZM coop - gore tier 2: looping slow drip once wounded enough
    }

    delegate_damage.Execute(*ev);
}

qboolean Sentient::CanBlock(int meansofdeath, qboolean full_block)
{
    // Check to see what a full block can't even block

    switch (meansofdeath) {
    case MOD_TELEFRAG:
    case MOD_SLIME:
    case MOD_LAVA:
    case MOD_FALLING:
    case MOD_IMPALE:
    case MOD_ON_FIRE:
    case MOD_ELECTRICWATER:
        return false;
    }

    // Full blocks block everything else

    if (full_block) {
        return true;
    }

    // Check to see what a small block can't block

    switch (meansofdeath) {
    case MOD_FIRE:
    case MOD_CRUSH_EVERY_FRAME:
        return false;
    }

    // Everything else is blocked

    return true;
}

void Sentient::AddBloodSpurt(Vector direction)
{
    Entity *blood;
    Vector  dir;
    Event  *event;
    str     blood_splat_name;
    float   blood_splat_size;
    float   length;
    trace_t trace;
    float   scale;

    if (!com_blood->integer) {
        return;
    }

    next_bleed_time = level.time + .5;

    // Calculate a good scale for the blood

    if (mass < 50) {
        scale = .5;
    } else if (mass > 300) {
        scale = 1.5;
    } else if (mass >= 200) {
        scale = mass / 200.0;
    } else {
        scale = .5 + (mass - 50) / 300;
    }

    // Add blood spurt

    blood = new Animate;
    blood->setModel(blood_model);

    dir[0]        = -direction[0];
    dir[1]        = -direction[1];
    dir[2]        = -direction[2];
    blood->angles = dir.toAngles();
    blood->setAngles(blood->angles);

    blood->setOrigin(centroid);
    blood->origin.copyTo(blood->edict->s.origin2);
    blood->setSolidType(SOLID_NOT);
    blood->setScale(scale);

    event = new Event(EV_Remove);
    blood->PostEvent(event, 1);

    // Add blood splats near feet

    blood_splat_name = GetBloodSplatName();
    blood_splat_size = GetBloodSplatSize();

    if (blood_splat_name.length() && G_Random() < 0.5) {
        dir = origin - centroid;
        dir.z -= 50;
        dir.x += G_CRandom(20);
        dir.y += G_CRandom(20);

        length = dir.length();

        dir.normalize();

        dir = dir * (length + 10);

        trace = G_Trace(centroid, vec_zero, vec_zero, centroid + dir, NULL, MASK_DEADSOLID, false, "AddBloodSpurt");

        if (trace.fraction < 1) {
            Decal *decal = new Decal;
            decal->setShader("coop_bloodsplat"); // our depth-biased (polygonOffset) red mark - no z-fight flicker
            // tint the ground splat (else it renders white - same fix as the blood trail).
            if (blood_splat_name == "greensplat.spr") {
                decal->setColor(0.15f, 0.45f, 0.12f);
            } else if (blood_splat_name == "bluesplat.spr") {
                decal->setColor(0.12f, 0.20f, 0.55f);
            } else {
                decal->setColor(0.50f, 0.03f, 0.03f);
            }
            decal->setOrigin(Vector(trace.endpos) + (Vector(trace.plane.normal) * 0.2f));
            decal->setDirection(trace.plane.normal);
            decal->setOrientation("random");
            decal->setRadius(blood_splat_size + G_Random(blood_splat_size));
        }
    }
}

// HZM coop - GUARANTEED HEADSHOT-KILL FEEDBACK (the "confirmed headshot but no visible gore" fix).
// Each gore channel can individually miss on a headshot kill: the UV wound stamp needs the client
// pose to match the server segment (movers miss the skin snap) and a stamp on a WORN HELMET pops
// off with the helmet; the helmet pop needs headgear and hitloc 0/1 (neck kills never pop); the
// blood pool grows slowly at the feet. So the confirmed kill itself - the same alive->dead edge
// that plays the coop_headshot cue - spawns one unmissable server-authoritative burst: the
// flesh-hit blood tik at the wound (the HRRTM blood addon ships a rich streaks+splat override of
// bh_human_uniform_hard) plus a persistent coop_bloodsplat mark on whatever surface sits behind
// the head along the bullet path (the classic wall splat). Entities are short-lived (1s Animate;
// a Decal is a 1-frame self-removing edict) and per-frame budgeted (bug-866 decap lesson: cap
// per-death spawns even when they look player-paced).
void Sentient::CoopHeadshotKillFx(const Vector &pos, const Vector &dir)
{
    static cvar_t *pOn = NULL, *pDist = NULL, *pSize = NULL, *pDbg = NULL;
    static float   fFrameTime = -1.0f;
    static int     iFrameCount;
    Animate       *burst;
    Vector         vPos;
    Vector         vDir;
    int            iSplat = 0;

    if (!pOn) {
        pOn   = gi.Cvar_Get("coop_headshotFx", "1", CVAR_ARCHIVE);
        pDist = gi.Cvar_Get("coop_headshotFxSplatDist", "140", CVAR_ARCHIVE);
        pSize = gi.Cvar_Get("coop_headshotFxSplatSize", "16", CVAR_ARCHIVE);
        pDbg  = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }
    if (!com_blood->integer || !pOn->integer) {
        return;
    }

    if (fFrameTime != level.time) {
        fFrameTime  = level.time;
        iFrameCount = 0;
    }
    if (iFrameCount >= 4) {
        return; // per-frame budget - headshot kills are player-paced, this is belt-and-braces
    }
    iFrameCount++;

    // scripted damage may carry a zero position/direction - fall back to head-height centroid / down
    vPos = pos;
    if (vPos == vec_zero) {
        vPos = centroid + Vector(0, 0, maxs.z * 0.3f);
    }
    vDir = dir;
    if (vDir.length() < 0.1f) {
        vDir = Vector(0, 0, -1);
    }
    vDir.normalize();

    burst = new Animate;
    burst->setModel("models/fx/bh_human_uniform_hard.tik");
    burst->setSolidType(SOLID_NOT);
    burst->setOrigin(vPos);
    {
        Vector vBack(-vDir.x, -vDir.y, -vDir.z);
        burst->setAngles(vBack.toAngles()); // effect sprays back toward the shooter (AddBloodSpurt convention)
    }
    burst->PostEvent(EV_Remove, 1);

    if (pDist->value > 1.0f) {
        trace_t splat = G_Trace(
            vPos + vDir * 4.0f, vec_zero, vec_zero, vPos + vDir * pDist->value, this, MASK_DEADSOLID, false,
            "CoopHeadshotKillFx"
        );
        if (splat.fraction < 1.0f && !splat.startsolid) {
            Decal *decal = new Decal;
            decal->setShader("coop_bloodsplat");
            decal->setColor(0.50f, 0.03f, 0.03f); // the mod's fresh-blood tint (see AddBloodSpurt)
            decal->setOrigin(Vector(splat.endpos) + Vector(splat.plane.normal) * 0.2f);
            decal->setDirection(splat.plane.normal);
            decal->setOrientation("random");
            decal->setRadius(pSize->value + G_Random(pSize->value * 0.5f));
            iSplat = 1;
        }
    }

    if (pDbg->integer) {
        gi.Printf(
            "^~^~^ HSFX ent=%d pos=(%.0f %.0f %.0f) splat=%d\n", entnum, vPos.x, vPos.y, vPos.z, iSplat
        );
    }
}

// HZM coop [user 2026-11-29] WALL BLOOD - "if not add it and make sure it matches the color of the other blood, make
// different types of spread". An ordinary bullet BODY hit (AI and players) throws a spatter on the wall or floor behind
// the victim along the bullet path - the CoopHeadshotKillFx recipe (trace from the wound along dir, Decal at endpos +
// normal * 0.2), widened to body hits and given four spreads (gen_wallblood.py, all baked at the bloodsplat.tga colour,
// #150200 flat, shape in alpha):
//   mist   - fine radial spray: light rounds (pistol / SMG) and far walls
//   streak - a fan stretched ALONG the bullet: rifles and grazing angles (laid with its axis on dir projected on the wall)
//   splash - heavy blot + spines + droplets: shotgun / MG and near walls
//   drip   - runs down to a bead: vertical walls only (laid with its axis on world-down)
// Head/helmet/neck are left to the headshot path and the artery. Budgeted three ways: per victim (coop_wallBloodInterval,
// a shotgun's pellets and the aihandler overkill that re-sends the same hit collapse into one), per frame (3), and
// client-side (cg_marks.c: coop_wallBloodMax live marks, coop_wallBloodTime seconds). com_blood 0 and coop_wallBlood 0
// turn it off. ALL maps, the own-disc Frontline / EA missions included ([user 2026-11-29] "You can have it appear on
// all maps including Frontline and EA given it's a full new mechanic").
// coop_wallBloodForce 0-3 forces one spread (QA stills), -1 = by hit.
void Sentient::CoopWallBloodFx(Entity *attacker, int location, int meansofdeath, const Vector &pos, const Vector &dir, float damage)
{
    static cvar_t     *pOn = NULL, *pDist = NULL, *pSize = NULL, *pChance = NULL, *pIvl = NULL, *pForce = NULL, *pDbg = NULL;
    static cvar_t     *pRun = NULL;
    static float       s_fNext[MAX_GENTITIES];
    static float       fFrameTime = -1.0f;
    static int         iFrameCount;
    static const char *s_types[4] = {"mist", "streak", "splash", "drip"};
    Vector             vPos, vDir, vN, vNq;
    float              power, frac, cosi, w[4], wsum, r, radius, deg;
    int                type;
    vec3_t             nq, perp, rot;

    if (!pOn) {
        pOn     = gi.Cvar_Get("coop_wallBlood", "1", CVAR_ARCHIVE);
        pDist   = gi.Cvar_Get("coop_wallBloodDist", "120", CVAR_ARCHIVE);
        pSize   = gi.Cvar_Get("coop_wallBloodSize", "1", CVAR_ARCHIVE);
        pChance = gi.Cvar_Get("coop_wallBloodChance", "0.85", CVAR_ARCHIVE);
        pIvl    = gi.Cvar_Get("coop_wallBloodInterval", "0.2", CVAR_ARCHIVE);
        pForce  = gi.Cvar_Get("coop_wallBloodForce", "-1", 0);
        pDbg    = gi.Cvar_Get("coop_goreDebug", "0", 0);
        pRun    = gi.Cvar_Get("coop_wallBloodRun", "0.3", CVAR_ARCHIVE);
    }
#define WB_WHY(w) do { if (pDbg->integer > 1) { gi.Printf("^~^~^ WALLBLOOD skip ent=%d %s\n", entnum, (w)); } } while (0)
    if (!com_blood->integer || !pOn->integer || pDist->value < 8.0f) {
        return;
    }
    if (meansofdeath != MOD_BULLET && meansofdeath != MOD_FAST_BULLET && meansofdeath != MOD_SHOTGUN) {
        return;
    }
    if (location == HITLOC_HEAD || location == HITLOC_HELMET || location == HITLOC_NECK || location < 0) {
        return; // the head has its own wall splat (CoopHeadshotKillFx) and the neck its artery
    }
    if (damage <= 0.0f || damage > 1000.0f) {
        return; // > 1000 = a scripted overkill (aihandler 5000-health buffer), not a bullet
    }
    if (!IsSubclassOfPlayer()) {
        str splat = GetBloodSplatName();
        if (!splat.length() || splat == "greensplat.spr" || splat == "bluesplat.spr") {
            WB_WHY("noblood");
            return; // non-flesh, or not red blood
        }
    }
    if (entnum < 0 || entnum >= MAX_GENTITIES) {
        return;
    }
    if (s_fNext[entnum] > level.time && s_fNext[entnum] - level.time < 10.0f) {
        WB_WHY("interval");
        return; // per victim (a stale stamp from the previous map is > 10 s ahead and ignored)
    }
    if (fFrameTime != level.time) {
        fFrameTime  = level.time;
        iFrameCount = 0;
    }
    if (iFrameCount >= 3) {
        return;
    }
    s_fNext[entnum] = level.time + pIvl->value;
    if (G_Random() >= pChance->value) {
        WB_WHY("chance");
        return;
    }

    vPos = pos;
    if (vPos == vec_zero) {
        vPos = centroid;
    }
    vDir = dir;
    if (vDir.length() < 0.1f) {
        return; // no bullet path to follow
    }
    vDir.normalize();

    trace_t tr = G_Trace(
        vPos + vDir * 4.0f, vec_zero, vec_zero, vPos + vDir * pDist->value, this, CONTENTS_SOLID, false, "CoopWallBloodFx"
    );
    if (tr.fraction >= 1.0f || tr.startsolid || tr.allsolid) {
        WB_WHY(va("notrace f=%.2f ss=%d", tr.fraction, (int)tr.startsolid));
        return;
    }
    // NOT SURF_NODRAW: the own-disc Frontline / EA maps collide on nodraw brushes and draw a separate mesh on the same
    // face (QA 2026-11-29: every coop_fl_1_1 wall skipped as surf 0x10180). A mark can never float anyway - cgame
    // projects it onto DRAWN surfaces within 32 u of the hit, so a nodraw hull just lands it on the wall behind.
    if (tr.surfaceFlags & (SURF_SKY | SURF_NOIMPACT | SURF_NOMARKS | SURF_GRILL | SURF_GLASS | SURF_PUDDLE)) {
        WB_WHY(va("surf %x", tr.surfaceFlags));
        return; // nothing a mark sits on, or would float on (grates, glass, water)
    }
    if (tr.contents & (CONTENTS_FENCE | CONTENTS_FLUID)) {
        WB_WHY(va("contents %x", tr.contents));
        return;
    }
    if (tr.ent && tr.ent->entity && tr.ent->entity->IsSubclassOfSentient()) {
        WB_WHY("sentient");
        return;
    }
    iFrameCount++;

    // how hard the round hits: the shooter's weapon class, else the damage
    power = damage / 120.0f;
    if (attacker && attacker->IsSubclassOfSentient()) {
        Weapon *pW  = static_cast<Sentient *>(attacker)->GetActiveWeapon(WEAPON_MAIN);
        int     cls = pW ? pW->GetWeaponClass() : 0;
        if (cls & WEAPON_CLASS_PISTOL) {
            power = 0.25f;
        } else if (cls & WEAPON_CLASS_SMG) {
            power = 0.4f;
        } else if (cls & WEAPON_CLASS_RIFLE) {
            power = 0.65f;
        } else if (cls & (WEAPON_CLASS_MG | WEAPON_CLASS_HEAVY | WEAPON_CLASS_CANNON)) {
            power = 0.8f;
        }
    }
    if (meansofdeath == MOD_SHOTGUN) {
        power = 1.0f;
    }
    if (power < 0.15f) {
        power = 0.15f;
    } else if (power > 1.0f) {
        power = 1.0f;
    }
    frac = tr.fraction; // 0 = the wall right behind him, 1 = at the edge of coop_wallBloodDist

    // the normal as the client will see it (Decal::setDirection sends it as a DirToByte byte)
    vN = Vector(tr.plane.normal);
    ByteToDir(DirToByte(vN), nq);
    vNq  = Vector(nq);
    cosi = -DotProduct(vDir, nq);

    // the spread: weights by power, distance and angle of incidence
    w[0] = (1.0f - power) * 1.2f + frac * 0.8f;                                            // mist
    w[1] = (0.3f + power * 0.7f) * (cosi > 0.92f ? 0.15f : 1.0f) + (1.0f - cosi) * 1.5f;  // streak
    w[2] = power * power * 1.4f * (1.2f - frac);                                            // splash
    w[3] = (fabs(nq[2]) < 0.3f && power >= 0.35f) ? 0.45f : 0.0f;                           // drip: walls only
    type = pForce->integer;
    if (type < 0 || type > 3) {
        wsum = w[0] + w[1] + w[2] + w[3];
        r    = G_Random() * wsum;
        for (type = 0; type < 3 && r >= w[type]; type++) {
            r -= w[type];
        }
    }
    if (type == 3 && fabs(nq[2]) >= 0.3f) {
        type = 2; // forced drip on a floor
    }

    {
        static const float base[4] = {20.0f, 24.0f, 18.0f, 17.0f}; // QA 2026-11-29: 15/17/13/12 read as pinpricks at 3 m
        radius = base[type] * pSize->value * (0.75f + 0.5f * power) * (0.8f + 0.5f * frac) * (0.85f + 0.3f * G_Random());
        if (radius < 4.0f) {
            radius = 4.0f;
        } else if (radius > 60.0f) {
            radius = 60.0f;
        }
    }

    // rotation: cg_marks.c builds axis[1] = PerpendicularVector(n), axis[2] = axis[1] turned `orientation` degrees about
    // n, and the texture's t (gen_wallblood.py "+v") runs along axis[2]. Every spread is laid along the bullet's line on
    // the wall (the drip along world-down) and STRETCHED along it by 1/cos(incidence) (Decal aspect, CG_Decal) - the
    // user's "blood spread along the bullet line"; a near head-on hit has no line and keeps a random turn.
    auto axisDeg = [&](Vector vWant, float fallback) -> float {
        vWant = vWant - vNq * DotProduct(vWant, nq);
        if (vWant.length() < 0.2f) {
            return fallback;
        }
        vec3_t ax, c;
        vWant.normalize();
        vWant.copyTo(ax);
        PerpendicularVector(perp, nq);
        CrossProduct(perp, ax, c);
        float d = RAD2DEG(atan2(DotProduct(c, nq), DotProduct(perp, ax)));
        RotatePointAroundVector(rot, nq, perp, d);
        if (DotProduct(rot, ax) < 0.9f) {
            d = -d; // the other rotation sense
        }
        return d;
    };
    int runs = 0, lastRuns = 0;
    auto layDecal = [&](int t, float r, float d, float aspect) {
        if (d < 0.0f) {
            d += 360.0f;
        }
        if (d < 0.01f) {
            d = 0.01f; // 0 would select CG_ImpactMark's other (unrotated) axis branch
        }
        Decal *decal = new Decal;
        decal->setShader(va("coop_wallblood_%s%d", s_types[t], 1 + (int)(G_Random() * 3.999f)));
        decal->setOrigin(Vector(tr.endpos) + vN * 0.2f);
        decal->setDirection(vN);
        decal->setAngles(Vector(0, 0, d));
        decal->setRadius(r);
        // stretch along t (axis[2]): surfaces[2] = aspect * 32 (CG_Decal; 0 = an old server = round)
        decal->edict->s.surfaces[2] = (int)(aspect * 32.0f + 0.5f);
        // [user 2026-11-30] RUNNING BLOOD: surfaces[3] = how many runs cgame grows down the wall from this spatter's
        // heaviest drops, surfaces[4] = their seed (every client grows the same runs; cg_marks.c CG_WallBloodRunsStart)
        decal->edict->s.surfaces[3] = runs;
        decal->edict->s.surfaces[4] = runs ? 1 + (int)(G_Random() * 254.0f) : 0;
        // [QA 2026-11-29] a one-server-frame Decal is sometimes never in any snapshot the client gets (the first
        // mist of a QA row never reached cgame). Kept 0.15 s; CG_Decal lays a coop_wallblood_* decal once per entity.
        decal->CancelEventsOfType(EV_Remove);
        decal->PostEvent(EV_Remove, 0.15f);
    };
    {
        float stretch = 1.0f / (cosi > 0.45f ? cosi : 0.45f);
        if (stretch > 2.2f) {
            stretch = 2.2f;
        }
        float aspect = (type == 3) ? (1.0f + 0.25f * G_Random()) : stretch * (0.85f + 0.35f * G_Random());
        if (aspect > 7.5f) {
            aspect = 7.5f;
        }
        deg = (type == 3) ? axisDeg(Vector(0, 0, -1), 90.0f) : axisDeg(vDir, G_Random() * 360.0f);
        // [user 2026-11-30] "if we could have it sometimes run down the wall too that would be dope": a heavier hit's
        // splash or streak on a vertical wall grows 1-3 runs (coop_wallBloodRun = the chance, 0 = off)
        if (pRun->value > 0.0f && (type == 1 || type == 2) && fabs(nq[2]) < 0.3f && power >= 0.4f
            && G_Random() < pRun->value) {
            runs = 1 + (int)(G_Random() * (power >= 0.75f ? 2.999f : 1.999f));
        }
        layDecal(type, radius, deg, aspect);
        lastRuns = runs;
        runs     = 0;
        // a heavy splash on a wall sheds runs: a drip from the same point (the runs start in the heaviest drops). With
        // growing runs on (coop_wallBloodRun > 0) those replace this static drip.
        if (pRun->value <= 0.0f && type == 2 && fabs(nq[2]) < 0.3f && power >= 0.6f && G_Random() < 0.5f) {
            layDecal(3, radius * 0.9f, axisDeg(Vector(0, 0, -1), 90.0f), 1.0f + 0.2f * G_Random());
        }
    }

    if (pDbg->integer) {
        gi.Printf(
            "^~^~^ WALLBLOOD ent=%d type=%s power=%.2f frac=%.2f cos=%.2f r=%.1f deg=%.0f at (%.0f %.0f %.0f) n=(%.2f %.2f "
            "%.2f) runs=%d\n",
            entnum, s_types[type], power, frac, cosi, radius, deg, tr.endpos[0], tr.endpos[1], tr.endpos[2], nq[0], nq[1],
            nq[2], lastRuns
        );
    }
}
#undef WB_WHY

// HZM coop [dismember C2, user 2026-12-16] "explosions and gore should create pools of blood on the ground and hit
// objects nearby". The CoopWallBloodFx mark, callable from anywhere (the burst below, the flying limbs' smears).
// Budget: 24 marks a server frame across every caller; cgame caps the live coop_wallblood_* marks (coop_wallBloodMax).
bool G_CoopBloodMark(const Vector& end, const Vector& normal, const Vector& dir, int type, float radius, int runs)
{
    static const char *s_t[4] = {"mist", "streak", "splash", "drip"};
    static int         s_iFrame = -1, s_iThis = 0;
    vec3_t             nq, perp, rot, ax, c;
    Vector             vN(normal), vWant;
    float              deg, cosi, aspect;
    Decal             *decal;

    if (!com_blood->integer) {
        return false;
    }
    if (s_iFrame != level.framenum) {
        s_iFrame = level.framenum;
        s_iThis  = 0;
    }
    if (s_iThis >= 24) {
        return false;
    }
    s_iThis++;
    type = type < 0 ? 0 : (type > 3 ? 3 : type);
    if (type == 3 && fabs(normal[2]) >= 0.3f) {
        type = 2; // a drip only runs on a wall
    }
    ByteToDir(DirToByte(vN), nq);
    vWant = (type == 3) ? Vector(0, 0, -1) : dir;
    if (vWant.length() > 0.01f) {
        vWant.normalize();
    }
    cosi  = -DotProduct(vWant, nq);
    vWant = vWant - Vector(nq) * DotProduct(vWant, nq);
    deg   = G_Random(360.0f);
    if (vWant.length() >= 0.2f) {
        vWant.normalize();
        vWant.copyTo(ax);
        PerpendicularVector(perp, nq);
        CrossProduct(perp, ax, c);
        deg = RAD2DEG(atan2(DotProduct(c, nq), DotProduct(perp, ax)));
        RotatePointAroundVector(rot, nq, perp, deg);
        if (DotProduct(rot, ax) < 0.9f) {
            deg = -deg;
        }
    }
    if (deg < 0.0f) {
        deg += 360.0f;
    }
    if (deg < 0.01f) {
        deg = 0.01f;
    }
    aspect = 1.0f / (cosi > 0.45f ? cosi : 0.45f);
    aspect = (type == 3) ? (1.0f + 0.25f * G_Random()) : (aspect > 2.2f ? 2.2f : aspect) * (0.85f + 0.35f * G_Random());
    radius = radius < 4.0f ? 4.0f : (radius > 60.0f ? 60.0f : radius);
    decal  = new Decal;
    if (vN[2] > 0.7f) {
        // [dismember-64] a floor: the wall stains are multiply decals with near-black premultiplied RGB, which printed
        // as black blots on snow and white gravel (cu51). The floor set alpha-blends a dark wet red, lit by the mark.
        decal->setShader(va("coop_floorblood_%s%d", s_t[type], 1 + (int)(G_Random() * 3.999f)));
        decal->setColor(0.21f, 0.014f, 0.009f);
    } else {
        decal->setShader(va("coop_wallblood_%s%d", s_t[type], 1 + (int)(G_Random() * 3.999f)));
    }
    decal->setOrigin(end + vN * 0.2f);
    decal->setDirection(vN);
    decal->setAngles(Vector(0, 0, deg));
    decal->setRadius(radius);
    decal->edict->s.surfaces[2] = (int)(aspect * 32.0f + 0.5f);
    decal->edict->s.surfaces[3] = (fabs(nq[2]) < 0.3f) ? runs : 0;
    decal->edict->s.surfaces[4] = decal->edict->s.surfaces[3] ? 1 + (int)(G_Random() * 254.0f) : 0;
    decal->CancelEventsOfType(EV_Remove);
    decal->PostEvent(EV_Remove, 0.15f);
    return true;
}

static bool CoopBloodTraceOk(const trace_t& tr)
{
    if (tr.fraction >= 1.0f || tr.startsolid || tr.allsolid) {
        return false;
    }
    if (tr.surfaceFlags & (SURF_SKY | SURF_NOIMPACT | SURF_NOMARKS | SURF_GRILL | SURF_GLASS | SURF_PUDDLE)) {
        return false;
    }
    if (tr.contents & (CONTENTS_FENCE | CONTENTS_FLUID)) {
        return false;
    }
    if (tr.ent && tr.ent->entity && tr.ent->entity->IsSubclassOfSentient()) {
        return false;
    }
    return true;
}


// HZM coop - PERSISTENT BLOOD POOL under a body where it dies. Unlike the impact splats (which the client
// fades out in ~10s), this uses the "coop_bloodpool" decal shader, which CG_Decal renders WITHOUT the fade
// (it lasts until the mark pool recycles it), so blood is actually there when you walk up to a corpse. Big +
// dark crimson. coop_bloodPool = radius (0 = off). Traces to the floor under the body's centroid.
// HZM coop - gore tier 2 (bug-817: continuous, non-popping pool growth). The pool no longer
// stamps 4 big rings that visibly POP - it starts small and layers ~9 finely-spaced rings with
// small OVERLAPPING radius deltas every 0.6-0.9s so the edge just creeps outward. s_coopPoolGen
// is a monotonic ordinal assigned to each new pool; the grow chain stops once 6 NEWER pools
// exist (COOP_GORE_MAX_POOLS), so at most the 6 most-recent kills are actively growing at once
// (decal-budget cap; the rings already placed persist regardless as world marks).
#define COOP_GORE_MAX_POOLS  6
#define COOP_GORE_POOL_STEPS 7   // bug-828: 9 -> 7 (smaller pool, fewer decals; brightness fixed by tint)

// [gore109 pools, user playtest 2026-12-19 "when blood spreads it kinda just pops"] one pool decal that the cgame
// spreads every frame (cg_marks.c CG_PoolGrowStart) instead of a ring decal every 0.5 s: surfaces[3] the spread time in
// 0.1 s, [4] a seed, [5] the downhill direction byte, [6] the slope (1 - n.z, in 1/100). coop_poolFlow 0 = the rings.
// [gore109 pools, QA gal42u] snow under a pool: SURF_SNOW, or a snow shader the map compiled without it (m2l1's ground is
// norsnow_lite256ns in several instances, only some flagged) - the pool came out the dirt colour on snow
bool G_CoopSnowTrace(const trace_t& tr)
{
    if (tr.surfaceFlags & SURF_SNOW) {
        return true;
    }
    if (tr.shaderNum >= 0 && gi.GetShader) {
        baseshader_t *sh = gi.GetShader(tr.shaderNum);
        if (sh && (strstr(sh->shader, "snow") || strstr(sh->shader, "Snow"))) {
            return true;
        }
    }
    return false;
}

qboolean G_CoopPoolFlow(void)
{
    static cvar_t *p = NULL;
    if (!p) {
        p = gi.Cvar_Get("coop_poolFlow", "1", CVAR_ARCHIVE);
    }
    return p->integer ? qtrue : qfalse;
}

void G_CoopPoolFlowSet(Decal *d, const Vector& normal, float secs)
{
    Vector dn(normal[0], normal[1], 0.0f);
    float  sl = 1.0f - normal[2];

    d->edict->s.surfaces[3] = (int)(secs * 10.0f + 0.5f) > 255 ? 255 : (int)(secs * 10.0f + 0.5f);
    d->edict->s.surfaces[4] = 1 + (int)G_Random(254.0f);
    if (dn.length() > 0.01f) {
        dn.normalize();
        d->edict->s.surfaces[5] = DirToByte(dn);
    } else {
        d->edict->s.surfaces[5] = 0;
    }
    sl = sl < 0.0f ? 0.0f : (sl > 1.0f ? 1.0f : sl);
    d->edict->s.surfaces[6] = (int)(sl * 100.0f + 0.5f);
}
static int s_coopPoolGen = 0;

void Sentient::DropBloodPool(void)
{
    // [gore109 pools, coordinator QA gal42x "a separate blob beyond his boots, clean snow under his torso"] the killing blow
    // lands while he still stands: the pool was anchored under where he stood and he fell away from it. The spreading
    // pool waits for the body to come down and starts under his torso (EventCoopGorePoolGrow step -1)
    if (G_CoopPoolFlow()) {
        Event *ev = new Event(EV_Sentient_CoopGorePoolGrow);
        ev->AddInteger(-1);
        PostEvent(ev, 1.4f);
        return;
    }
    DropBloodPoolNow(false);
}

void Sentient::DropBloodPoolNow(bool settled)
{
    static cvar_t *pBP = NULL, *pDbg = NULL;
    float          rad;
    trace_t        trace;
    Vector         end;

    if (!pBP) { pBP = gi.Cvar_Get("coop_bloodPool", "32", CVAR_ARCHIVE); }
    if (!pDbg) { pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0); }

    // HZM coop - no body gore on players / no player pooling (bug-792 final spec): pools mark
    // dead ACTORS only - allied AND axis AI, incl. officer/wave/reinforcement actors (verified
    // 07-18 log: GOREPOOL reached on officer + ranger + rank-and-file deaths). Players never
    // pool, alive or dead. This also keeps the grow chain off players (only DropBloodPool
    // starts it).
    // [user 2026-09-21 MP gore] MP sessions pool under enemy player bodies too; coop players never pool (bug-792).
    if (IsSubclassOfPlayer() && !CoopMpGoreSession()) {
        if (pDbg->integer) { gi.Printf("^~^~^ GOREPOOL ent=%d BLOCKED player (no pooling for players)\n", entnum); }
        return;
    }

    rad = pBP ? pBP->value : 44.0f;
    if (rad <= 1.0f) {
        if (pDbg->integer) { gi.Printf("^~^~^ GOREPOOL ent=%d BLOCKED coop_bloodPool=%.1f\n", entnum, rad); }
        return;
    }
    // [dismember-68] a dismembered body has its own spreading dark-red pool (EventCoopLimbPoolGrow); the corpse pool's
    // baked near-black layered over it as a black hole on light gravel (coordinator QA cu55/cu56)
    if (CoopLimbBits()) {
        if (pDbg->integer) { gi.Printf("^~^~^ GOREPOOL ent=%d SKIPPED dismembered (limb pool instead)\n", entnum); }
        return;
    }

    // green/blue bleeders (rare) keep their tint; everyone else is a dark red pool
    str splat = GetBloodSplatName();
    if (!splat.length()) {
        if (pDbg->integer) { gi.Printf("^~^~^ GOREPOOL ent=%d BLOCKED no blood_model (model %s)\n", entnum, model.c_str()); }
        return; // this thing doesn't bleed
    }

    Vector from = centroid;
    if (settled) {
        // the lying torso: the spine tag (centroid is origin + a fixed offset - where he stood, not where he lies)
        int tS = gi.Tag_NumForName(edict->tiki, "Bip01 Spine1");
        if (tS >= 0) {
            orientation_t os;
            GetTagPositionAndOrientation(tS, &os);
            from = Vector(os.origin) + Vector(0, 0, 16);
        }
    }
    end = from - Vector(0, 0, 256);
    trace = G_Trace(from, vec_zero, vec_zero, end, this, MASK_DEADSOLID, false, "DropBloodPool");
    if (trace.fraction >= 1.0f) {
        if (pDbg->integer) { gi.Printf("^~^~^ GOREPOOL ent=%d BLOCKED no floor under (%.0f %.0f %.0f)\n", entnum, centroid[0], centroid[1], centroid[2]); }
        return; // no floor under the body
    }

    // HZM coop - gore tier 2 (GROWING pool): with coop_gorePool 1 (default) the pool doesn't stamp at full
    // size - the base layer starts small and a self-chained PostEvent (EV_Sentient_CoopGorePoolGrow) LAYERS
    // progressively larger coop_bloodpool decals on the same floor point over ~6-7s (bug-817: many fine
    // overlapping rings so the edge creeps instead of popping). The shader renders non-fading, so the
    // overlap reads as one spreading pool. coop_gorePool 0 = exactly the old single full-size decal (no-op).
    {
        static cvar_t *pGrow = NULL;
        if (!pGrow) { pGrow = gi.Cvar_Get("coop_gorePool", "1", CVAR_ARCHIVE); }
        if (pGrow->integer && G_CoopPoolFlow()) {
            rad *= 0.72f; // the old last ring's size (POOL_END), reached by the cgame spread
        } else if (pGrow->integer) {
            m_vCoopPoolPos    = Vector(trace.endpos) + (Vector(trace.plane.normal) * 0.25f);
            m_vCoopPoolNormal = trace.plane.normal;
            // bug-817 (user "grows more seamlessly"): the base layer starts SMALL and the grow chain
            // creeps it out in fine overlapping rings (EventCoopGorePoolGrow). bug-828 (user round 2
            // "pool too big"): base start 0.45 -> 0.40 (plus coop_bloodPool 44->32 and POOL_END
            // 1.15->0.72 in the grow fn) so the finished pool is clearly smaller than the body.
            rad *= 0.40f;

            m_iCoopPoolGen = ++s_coopPoolGen; // decal-budget cap: only the 6 newest chains creep

            Event *growEv = new Event(EV_Sentient_CoopGorePoolGrow);
            growEv->AddInteger(1);
            PostEvent(growEv, 0.6f + G_Random(0.3f));
        }
    }

    Decal *decal = new Decal;
    decal->setShader("coop_bloodpool"); // distinct shader -> cgame renders it non-fading (CG_Decal)
    if (splat == "greensplat.spr") {
        decal->setColor(0.12f, 0.40f, 0.10f);
    } else if (splat == "bluesplat.spr") {
        decal->setColor(0.10f, 0.16f, 0.45f);
    } else {
        // bug-828 ROOT-CAUSE fix (user "pool too bright red; original splatter is darker"): the
        // decal's vertex COLOUR drives the rendered RGB (the mark poly path modulates by it; the dark
        // pool TEXTURE only supplies the blob ALPHA). At 0.50 red a SOLID blob reads full crimson, and
        // the overlapping grow rings converge toward that colour = bright centre. Dropped to the mod's
        // #150200 authority (21,2,0 -> 0.082,0.008): the solid pool now renders near-black maroon like
        // the original bloodsplat, and any N overlapping rings converge to #150200 (no bright centre).
        decal->setColor(0.082f, 0.008f, 0.0f);
        if (G_CoopPoolFlow()) {
            // [gore109 dismember-132] coop_bloodpool is rgbGen identity on a texture with the dark red BAKED in: no colour
            // set here ever reached the screen (snow 0.42 and 0.72 both rendered red 33, gal42x/gal43a). The spreading pool
            // takes the limb pool's shader - a grey shape with rgbGen vertex - so the colour below is the colour you see,
            // and it is the same blood as the limb pools by construction
            decal->setShader("coop_limbbloodpool");
            // [gore109 pools, coordinator QA "match our other blood: deep red"] the flow pool is the limb pool's and the wall
            // blood's red; the stacked layers make it solid, so it does not go back to the bright crimson of bug-828
            decal->setColor(0.19f, 0.012f, 0.008f);
        }
        if (G_CoopSnowTrace(trace)) {
            decal->setColor(0.72f, 0.03f, 0.02f); // [gore109] bright red on snow: the near-black read as mud; the colour is scaled by
            // the decal's light (overcast snow maps light it at ~half), so 0.34 still came out a dark maroon (QA gal42x: red 33)
        }
    }
    decal->setOrigin(Vector(trace.endpos) + (Vector(trace.plane.normal) * 0.25f));
    decal->setDirection(trace.plane.normal);
    decal->setOrientation("random");
    decal->setRadius(rad + G_Random(rad * 0.3f));
    if (G_CoopPoolFlow()) {
        G_CoopPoolFlowSet(decal, Vector(trace.plane.normal), 7.0f);
    }

    if (pDbg->integer) {
        gi.Printf("^~^~^ GOREPOOL snow=%d sf=%x ent=%d base r=%.0f at (%.0f %.0f %.0f)\n", G_CoopSnowTrace(trace) ? 1 : 0, trace.surfaceFlags,
                  entnum, rad, trace.endpos[0], trace.endpos[1], trace.endpos[2]);
    }
}

// HZM coop - GORE TIER 2: one ring of the GROWING corpse blood pool. Chained from DropBloodPool: each step
// drops one more non-fading coop_bloodpool decal at the stored floor point with a larger radius (plus a hair
// of XY jitter so the edge creeps unevenly), then posts the next step. The chain lives on the corpse entity,
// so if the corpse is removed early the remaining steps simply don't fire - the decals already down persist
// on their own (they are world marks, not children of the body).
void Sentient::EventCoopGorePoolGrow(Event *ev)
{
    // bug-817 (user "grows more seamlessly"): a LINEAR radius ramp across COOP_GORE_POOL_STEPS
    // fine rings (ring 1 = 0.53x coop_bloodPool -> final ring = 1.15x), i.e. ~8% radius per step.
    // The small overlapping deltas mean each new ring only extends the pool by a thin crescent, so
    // the edge creeps instead of jumping (the old 0.82/0.94/1.05/1.18 ramp popped 4 big rings).
    // bug-828 (user "pool too big"): final ring 1.15x -> 0.72x of coop_bloodPool (and the cvar
    // default itself 44 -> 32), so even a user with coop_bloodPool archived at 44 gets ~32u radius
    // (was ~50u) - clearly smaller than the body.
    static const float POOL_START = 0.50f;
    static const float POOL_END   = 0.72f;
    static cvar_t     *pBP        = NULL, *pDbg = NULL;
    int                step       = ev->GetInteger(1);
    float              rad, frac;
    str                splat;

    if (!pBP) { pBP = gi.Cvar_Get("coop_bloodPool", "32", CVAR_ARCHIVE); }
    if (!pDbg) { pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0); }
    rad = pBP->value;
    if (step == -1) { // [gore109 pools] the body is down: the spreading pool, under his torso
        DropBloodPoolNow(true);
        return;
    }
    if (rad <= 1.0f || step < 1 || step > COOP_GORE_POOL_STEPS) {
        return;
    }
    if (CoopLimbBits()) { // [dismember-68] cut after the pool began: stop it, the limb pool takes over
        return;
    }

    // decal-budget cap: once 6 NEWER pools have started, this older chain stops creeping (its
    // already-placed rings persist as world marks). Keeps at most the 6 newest kills growing.
    if (s_coopPoolGen - m_iCoopPoolGen >= COOP_GORE_MAX_POOLS) {
        if (pDbg->integer) {
            gi.Printf("^~^~^ GOREPOOL ent=%d capped at ring %d (gen %d, newest %d)\n",
                      entnum, step, m_iCoopPoolGen, s_coopPoolGen);
        }
        return;
    }

    frac = POOL_START + (POOL_END - POOL_START) * (float)(step - 1) / (float)(COOP_GORE_POOL_STEPS - 1);

    splat = GetBloodSplatName();

    Decal *decal = new Decal;
    decal->setShader("coop_bloodpool"); // same non-fading shader + tints as the DropBloodPool base layer
    if (splat == "greensplat.spr") {
        decal->setColor(0.12f, 0.40f, 0.10f);
    } else if (splat == "bluesplat.spr") {
        decal->setColor(0.10f, 0.16f, 0.45f);
    } else {
        // bug-828: match the DropBloodPool base tint - #150200 vertex colour so the overlapping grow
        // rings converge to near-black maroon instead of accumulating toward bright crimson.
        decal->setColor(0.082f, 0.008f, 0.0f);
    }
    // tighter XY jitter than the old 4-ring version so the overlapping rings stay concentric (a
    // creeping edge, not a wandering blob)
    decal->setOrigin(m_vCoopPoolPos + Vector(G_CRandom(2), G_CRandom(2), 0));
    decal->setDirection(m_vCoopPoolNormal);
    decal->setOrientation("random");
    decal->setRadius(rad * frac + G_Random(rad * 0.05f));

    if (pDbg->integer) {
        gi.Printf("^~^~^ GOREPOOL ent=%d ring %d/%d r=%.0f\n", entnum, step, COOP_GORE_POOL_STEPS, rad * frac);
    }

    if (step < COOP_GORE_POOL_STEPS) {
        Event *growEv = new Event(EV_Sentient_CoopGorePoolGrow);
        growEv->AddInteger(step + 1);
        PostEvent(growEv, 0.6f + G_Random(0.3f)); // bug-817: continuous creep, full pool in ~6-7s
    }
}

// HZM coop - GORE TIER 2 (blood drip): attach a small looping drip-FX entity (models/fx/coop_blooddrip*.tik,
// pure client-side emitters whose falling streaks leave the mod's coop_bloodsplat mark where they land via
// bouncedecal - zero protocol traffic) to a badly wounded human or a fresh corpse. Applies to ALL bleedable
// humans - enemy AI, allied AI (escorts, paradropped reinforcements) AND players; GetBloodSplatName() empty
// means "doesn't bleed" (and vehicles/turrets aren't Sentients at all), so non-flesh is excluded naturally.
// WOUNDED GATE - the aihandler trap: rank-and-file AI run with FAKED engine health 5000 (real HP lives in
// script flags), so a health-fraction test would never fire for them. Those tier on ACCUMULATED applied
// damage (m_fCoopGoreDamage) instead; real-health sentients (players, vanilla-health AI) use a health
// fraction. Concurrency is capped by a small SafePtr slot table (each emitter costs ~2-3 client tempmodels
// per second); slots auto-NULL when their emitter entity is freed.
#define COOP_GORE_MAX_DRIPS  8
#define COOP_GORE_FAKEHP_MIN 2000.0f // engine health at/above this = aihandler-faked (real maxes are <= ~1000)

static SafePtr<Entity> s_coopDripSlots[COOP_GORE_MAX_DRIPS];

void Sentient::CoopGoreTryDripAttach(qboolean corpse)
{
    static cvar_t *pDrip = NULL, *pDmg = NULL, *pFrac = NULL, *pWoundT = NULL, *pCorpseT = NULL;
    int            i, slot, tagnum;
    float          thresholdDmg, frac, lifetime;
    Animate       *drip;

    if (!pDrip) {
        pDrip    = gi.Cvar_Get("coop_goreDrip", "1", CVAR_ARCHIVE);
        pDmg     = gi.Cvar_Get("coop_goreDripDamage", "70", CVAR_ARCHIVE); // bug-735: 120 was above typical lethal accum

        pFrac    = gi.Cvar_Get("coop_goreDripHealthFrac", "0.35", CVAR_ARCHIVE);
        pWoundT  = gi.Cvar_Get("coop_goreDripWoundTime", "20", CVAR_ARCHIVE);
        pCorpseT = gi.Cvar_Get("coop_goreDripCorpseTime", "12", CVAR_ARCHIVE);
    }

    if (!com_blood->integer || !pDrip->integer) {
        return;
    }
    // HZM coop - no body gore on players (bug-792): the drip emitter is ATTACHED to the
    // body - wounded (living) AND corpse - so players skip it entirely, in both branches.
    // This is also the "pooling while merely injured" the user reported: a stationary
    // wounded player's drip bouncedecals accumulated under their feet and read as a
    // premature blood pool. Players keep ground pools ON DEATH + blood trails (world
    // decals); AI on both sides keep the full drip behavior.
    if (IsSubclassOfPlayer()) {
        return;
    }
    if (!GetBloodSplatName().length()) {
        return; // this thing doesn't bleed (non-flesh)
    }
    if (m_pCoopDripEmitter) {
        if (!corpse) {
            return; // already dripping
        }
        // death while the slow wounded drip is up: retire it, the corpse gets the full-rate one
        m_pCoopDripEmitter->PostEvent(EV_Remove, 0);
        m_pCoopDripEmitter = NULL;
    }

    if (!corpse) {
        // wounded-enough gate (see the fake-5000 note above)
        if (max_health >= COOP_GORE_FAKEHP_MIN) {
            thresholdDmg = pDmg->value > 1.0f ? pDmg->value : 70.0f;
            if (m_fCoopGoreDamage < thresholdDmg) {
                return;
            }
            // require another half threshold of FRESH damage before a re-attach after this drip expires -
            // approximates the script-side heals (officer medkits etc.) the engine can't see
            m_fCoopGoreDamage = thresholdDmg * 0.5f;
        } else {
            frac = pFrac->value;
            if (frac <= 0.0f || frac > 1.0f) { frac = 0.35f; }
            if (max_health <= 0 || health > max_health * frac) {
                return;
            }
        }
    }

    // concurrency cap: find a free slot (SafePtr auto-NULLs when its emitter entity is freed)
    slot = -1;
    for (i = 0; i < COOP_GORE_MAX_DRIPS; i++) {
        if (!s_coopDripSlots[i]) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return; // cap reached - skip quietly, this is pure cosmetics
    }

    tagnum = gi.Tag_NumForName(edict->tiki, "Bip01 Spine1");
    if (tagnum < 0) {
        return; // not a biped rig
    }

    drip = new Animate;
    drip->setModel(corpse ? "models/fx/coop_blooddrip.tik" : "models/fx/coop_blooddrip_slow.tik");
    drip->setSolidType(SOLID_NOT);
    if (!drip->attach(entnum, tagnum, qfalse, vec_zero)) {
        delete drip;
        return;
    }

    lifetime = corpse ? pCorpseT->value : pWoundT->value;
    if (lifetime < 1.0f) { lifetime = 1.0f; }
    drip->PostEvent(EV_Remove, lifetime);

    s_coopDripSlots[slot] = drip;
    m_pCoopDripEmitter    = drip;
}

// HZM coop - GORE TIER 1 (damage-tier blood skins). Every roster player/AI TIK carries up to 3 shaders
// per uniform surface (clean / _blood1 / _blood2 - see scripts/coop_gore.shader + gen_gore_skins.py);
// this writes the skin index straight into entityState.surfaces (replicated netfields, late joiners get
// full state) so the renderer picks the bloodied diffuse. Applies to ALL bleedable humans - enemy AI,
// allied AI AND players (GetBloodSplatName() empty = non-flesh = excluded). Surfaces without authored
// blood skins are a harmless no-op (renderer clamps out-of-range skin indices back to 0).
// TIER GATE - same aihandler trap as the drip: faked-5000-HP AI tier on ABSOLUTE accumulated damage
// (coop_goreTier1/2Dmg), real-health sentients on a FRACTION of max health (coop_goreTier1/2Frac,
// defaults 35% / 70%). Respawn is self-cleaning (InitModel wipes surface bits; Player::InitHealth
// resets the counters); script-side heals call the gore_reset event.
void Sentient::CoopGoreUpdateSkinTier(void)
{
    static cvar_t *pSkins = NULL, *pFrac1 = NULL, *pFrac2 = NULL, *pDmg1 = NULL, *pDmg2 = NULL;
    static cvar_t *pDbg = NULL; // bug-754: live verification print (coop_goreDebug 1)
    static cvar_t *pPerm = NULL; // [user 2026-08-03] bug-1320: coop_gorePermanent - blood never wiped
    float          t1, t2;
    int            tier, i, numsurfaces;

    // HZM coop - no body gore on players (bug-792, user 07-18: "blood appearing on my skin
    // from being shot"): the tier-1 blood-skin overlays painted the PLAYER model too (3P/
    // freecam self-view + what teammates see). Nothing is ever painted/attached ON a player
    // body - this extends the bug-785 no-holes rule. AI on BOTH sides keep every tier;
    // ground pools + blood trails are world decals, not body paint, and stay for players.
    // [user 2026-09-21 MP gore] ...except in an MP session (CoopMpGoreSession): the user wants blood on
    // enemy player models in MP. Coop players still return here (not an MP session -> false), bug-792 intact.
    if (IsSubclassOfPlayer() && !CoopMpGoreSession()) {
        return;
    }

    // HZM coop - gore tier 1e: a gibbed corpse is terminal - post-death damage events must never
    // re-tier it back down to heavy (tier computation below would yield 2). gore_reset writes
    // m_iCoopGoreSkinTier = 0 directly, so revive/heal paths still clean up correctly.
    if (m_iCoopGoreSkinTier >= 3) {
        return;
    }

    if (!pDbg) { pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0); }
    if (!pSkins) {
        // RETUNED 2026-07-18 (bug-735): the old 60/140 absolute + 0.35/0.70 fraction gates sat ABOVE what
        // rank-and-file AI actually absorb before dying (SMG/pistol hits are 25-37 dmg, rifles 60-120, and
        // script HP is ~100) - most enemies died clean. New gates: one solid hit = light, ~two = heavy.
        pSkins = gi.Cvar_Get("coop_goreSkins", "1", CVAR_ARCHIVE);
        pFrac1 = gi.Cvar_Get("coop_goreTier1Frac", "0.22", CVAR_ARCHIVE);
        pFrac2 = gi.Cvar_Get("coop_goreTier2Frac", "0.50", CVAR_ARCHIVE);
        pDmg1  = gi.Cvar_Get("coop_goreTier1Dmg", "35", CVAR_ARCHIVE);
        pDmg2  = gi.Cvar_Get("coop_goreTier2Dmg", "90", CVAR_ARCHIVE);
    }

    if (!com_blood->integer || !pSkins->integer || !edict->tiki) {
        if (pDbg->integer) {
            gi.Printf("^~^~^ GORESKIN ent=%d BLOCKED com_blood=%d coop_goreSkins=%d tiki=%d\n",
                      entnum, com_blood->integer, pSkins->integer, edict->tiki ? 1 : 0);
        }
        return;
    }
    if (!GetBloodSplatName().length() && !IsSubclassOfPlayer()) {
        // non-flesh doesn't bleed. Players are ALWAYS flesh but only get blood_model assigned
        // lazily by the blood-trail path (Player::Postthink), so they pass explicitly here.
        if (pDbg->integer) {
            gi.Printf("^~^~^ GORESKIN ent=%d BLOCKED no blood_model (model %s)\n",
                      entnum, model.c_str());
        }
        return;
    }

    if (max_health >= COOP_GORE_FAKEHP_MIN) {
        t1 = pDmg1->value;
        t2 = pDmg2->value;
    } else {
        t1 = max_health * pFrac1->value;
        t2 = max_health * pFrac2->value;
    }
    if (t1 <= 0.0f || t2 <= t1) {
        t1 = 35.0f; // guard nonsense cvar values
        t2 = 90.0f;
    }

    if (m_fCoopGoreDamage >= t2) {
        tier = 2;
    } else if (m_fCoopGoreDamage >= t1) {
        tier = 1;
    } else {
        tier = 0;
    }
    // [user 2026-08-03] bug-1320 - STANDING RULE: "I don't ever want blood wiped from any model."
    // The tier is now MONOTONIC within a life - it can rise with damage but never fall. Before this, a
    // heal credited the damage counter back (Health::PickupHealth -> CoopGoreHeal, or a script
    // gore_reset carrying an amount) and the recomputed tier below came out LOWER, so a bloodied
    // soldier visibly wiped clean. Healing still credits m_fCoopGoreDamage, so later damage maths is
    // unchanged; only the visual downgrade is gone. coop_gorePermanent 0 restores the old behaviour.
    if (!pPerm) { pPerm = gi.Cvar_Get("coop_gorePermanent", "1", CVAR_ARCHIVE); }
    if (pPerm->integer && tier < m_iCoopGoreSkinTier) {
        return;
    }
    if (tier == m_iCoopGoreSkinTier) {
        return;
    }
    m_iCoopGoreSkinTier = tier;

    // bug-754: machine-parseable tier-flip evidence. With coop_goreDebug 1 every flip logs the
    // entity, tier, accumulated damage and model, so "skins aren't showing" can be split into
    // driver-never-fired vs renderer-didn't-show in one play session.
    if (pDbg->integer) {
        gi.Printf("^~^~^ GORESKIN ent=%d tier=%d dmg=%.0f max_health=%.0f model=%s\n",
                  entnum, tier, m_fCoopGoreDamage, max_health, model.c_str());
    }

    numsurfaces = gi.TIKI_NumSurfaces(edict->tiki);
    if (numsurfaces > MAX_MODEL_SURFACES) {
        numsurfaces = MAX_MODEL_SURFACES;
    }
    // tier IS the skin index: 0 clean, 1 = SKINOFFSET_BIT0 (light), 2 = SKINOFFSET_BIT1 (heavy).
    // Written exactly (never additive) so tier transitions and downgrades are both correct, and the
    // nodraw/crossfade bits other systems own (helmet!) are preserved.
    // HZM coop [user 2026-08-17] - a headshot-disfigured head is EXEMPT. This loop writes one tier
    // across every surface, so without the exemption the next damage event on the corpse would reset
    // the face straight back to the body's (lower) tier.
    {
        int headSurf = m_bCoopHeadGore ? gi.Surface_NameToNum(edict->tiki, "head") : -1;

        // HZM coop [user 2026-08-23, bug-2080] THE PLAYER'S `hand` SURFACE IS EXEMPT, because the
        // armory now stores a GLOVE INDEX in exactly the bits this loop writes.
        //
        // Without this the two systems fight and the glove loses. `hand` on a player TIK now carries
        // up to 8 shaders (bare + gloves), so the clamp below computes surfTier = 7, clamps it to
        // the damage tier, and writes it over the glove index - and because it WRITES rather than
        // OR-accumulates, a player's gloves would step through the roster as they took hits. That
        // is not a hypothetical: it is the same shape as the bug the clamp above was added to fix.
        //
        // PLAYERS ONLY, deliberately. 28 AI TIKs author the full four-skin gore ladder on `hand`
        // (handsnew_skin2 / pt_hands_skin2 / knitgloves1_skin2 in coop_gore.shader, and the _blood3
        // twins in coop_gore3.shader), and enemies do not wear armory gloves - so exempting every
        // sentient would throw away bloodied AI hands for nothing.
        //
        // HONEST NOTE (adversarial review, 2026-08-23): this guard is currently UNREACHABLE. The
        // function already returns for players ~110 lines above (IsSubclassOfPlayer, bug-792), so
        // handSurf is always -1 and no player ever reached this loop in the first place. The
        // mechanism the original version of this comment described therefore could not have
        // happened. It is kept as a cheap invariant at the point where the damage WOULD be done, in
        // the shape TRAPS recommends - bug-1814 records two guards in this project that silently
        // stopped applying when an upstream filter moved. The reachable twin of this problem is in
        // EventCoopGoreReset, which had no player early-out and did mangle the glove; that one is
        // fixed rather than annotated.
        int handSurf = -1;
        if (isSubclassOf(Player)) {
            handSurf = gi.Surface_NameToNum(edict->tiki, "hand");
        }

        for (i = 0; i < numsurfaces; i++) {
            int surfTier;

            if (i == headSurf || i == handSurf) {
                continue;
            }
            // [user 2026-08-21] CLAMP THE TIER TO WHAT THIS SURFACE CAN ACTUALLY DISPLAY.
            //
            // Reported as enemies with no body - first blamed on stale NODRAW bits surviving entity
            // recycling, then on the model composite rebuild. Both were wrong. A live coop_surfscan
            // over a map with an invisible enemy standing in it returned only TWO hidden surfaces,
            // both helmet surfaces on a corpse, which ruled the whole NODRAW theory out.
            //
            // The real mechanism is here. This loop wrote one tier across EVERY surface, but only
            // body surfaces were authored with four shader variants. Gear was not: across the 36
            // human models, 172 gear surfaces carry one or two variants. A surface asked for skin
            // index 2 when it only has one selects a shader that does not exist and renders as
            // nothing - so equipment popped off any enemy that took real damage.
            //
            // Four models are worse, having no gore variants on the BODY either:
            // german_afrika_private_nowrap, _headwrap, german_afrika_grenadier_nowrap and
            // allied_oss_man_disguised. The first three are exactly what officer.scr spawns as elite
            // and grenadier reinforcements in the Afrika theatre, which is why this presented as
            // "an officer and their reinforcement specifically". Their tunic and pants vanish the
            // moment they are wounded.
            //
            // Clamping per surface fixes all of it with no new art: a surface displays the highest
            // gore tier it was actually authored for, and nothing is ever asked for a skin it does
            // not have. It also explains why coop_goreSkins 0 never helped - turning the feature off
            // stops this loop writing, but does not clear bits already set on a body.
            surfTier = gi.TIKI_SurfaceNumSkins(edict->tiki, i) - 1;
            if (surfTier > tier) {
                surfTier = tier;
            }
            if (surfTier < 0) {
                surfTier = 0;
            }
            edict->s.surfaces[i] =
                (edict->s.surfaces[i] & ~(MDL_SURFACE_SKINOFFSET_BIT0 | MDL_SURFACE_SKINOFFSET_BIT1))
                | surfTier;
        }
    }
}

/*
=================
Sentient::CoopGoreDisfigureHead   (HZM coop [user 2026-08-17])

"headshots really mutilate the face / becomes unrecognizable", after death.

NO NEW ART. The disfigured face already shipped: the head TIKs declare a 4th skin
(`surface head shader <skin>_blood3`) and 28 of those textures are in the tex pak. What
they ALSO do - deliberately - is pad skins 1 and 2 with the CLEAN face, so ordinary
accumulated damage never paints someone's face. That design is kept; this only opens the
gib-tier face to a second cause, a confirmed headshot kill, instead of explosions alone.

Only the HEAD surface is touched. CoopGoreUpdateSkinTier writes one tier across every
surface in a single loop, so without the m_bCoopHeadGore latch the next damage event on
the corpse would immediately reset the head back to the body's tier.

Index 3 on a head is not new ground - CoopGoreTryGibSkins has been setting exactly that on
every surface, heads included, since gore tier 1e shipped.
=================
*/
void Sentient::CoopGoreDisfigureHead(void)
{
    static cvar_t *pOn = NULL;
    int            surf;

    // HZM coop - nothing is ever painted on a player body (bug-792 standing rule)
    // [user 2026-09-21 MP gore] ...except in an MP session: MP headshot kills disfigure the enemy face.
    if (IsSubclassOfPlayer() && !CoopMpGoreSession()) {
        return;
    }
    if (!edict->tiki || !com_blood->integer) {
        return;
    }
    if (!pOn) {
        pOn = gi.Cvar_Get("coop_goreHeadshotFace", "1", CVAR_ARCHIVE);
    }
    if (!pOn->integer) {
        return;
    }
    if (!GetBloodSplatName().length()) {
        return; // non-flesh doesn't bleed
    }

    surf = gi.Surface_NameToNum(edict->tiki, "head");
    if (surf < 0 || surf >= MAX_MODEL_SURFACES) {
        return; // model has no separately-skinned head (helmeted/wrapped variants) - silent skip
    }

    edict->s.surfaces[surf] =
        (edict->s.surfaces[surf] & ~(MDL_SURFACE_SKINOFFSET_BIT0 | MDL_SURFACE_SKINOFFSET_BIT1)) | 3;
    m_bCoopHeadGore = qtrue;
}

// HZM coop - GORE TIER 3 (hit-location wound props): on a qualifying BULLET hit, attach a tiny wound-patch
// model (models/fx/coop_wound1.tik - the retail crossed-quad xbeam mesh wearing our coop_wound1 shader,
// hole + blood art baked at the mod's exact blood hue #150200) at the bone the deep LBD trace actually
// reported for this hit. The HITLOC -> bone map is the engine's own szLocArray table (cm_trace_lbd.cpp),
// read here through gi.CM_GetHitLocationInfo so the prop lands on the correct limb segment with the same
// bone-local sphere-center offset the hit test used. Attached entities replicate via parent/tag_num, so
// all clients + late joiners see them; the body's destructor EV_Removes its children, so props can never
// outlive the corpse. Applies to bleedable AI humans - enemy AND allied (players are skipped: HZM coop -
// no holes on players); non-flesh (vehicles/turrets) is excluded naturally. Crash-safe by construction:
// any missing tiki/tag/table entry = silent skip.
#define COOP_GORE_MAX_WOUNDPROPS 12 // per body; MUST match m_pCoopWoundProp[] in sentient.h

static qboolean CoopGoreModIsExplosive(int meansofdeath, Entity *inflictor); // defined with CoopGoreTryGibSkins below

// HZM coop [user 2026-08-19] GORE CHUNKS: budgeted, nonsolid, bouncing, self-removing meat
// props (crossed-quad xbeam art, view-angle safe like the neck stump). ONE global per-frame
// budget guards the count-scaled-horde lesson from bug-856: per-death entity spawns are a
// server-load multiplier - one grenade into 80 AI must never spawn dozens of props in a frame.
void Sentient::CoopGoreThrowChunks(const Vector &pos, const Vector &dir, int n, const char *pszTik, float fScale)
{
    static cvar_t *pOn = NULL, *pBud = NULL, *pLife = NULL;
    static int     s_iFrameTime = -1, s_iThisFrame = 0;
    int            i;

    if (!pOn) {
        pOn   = gi.Cvar_Get("coop_goreChunks", "1", CVAR_ARCHIVE);
        pBud  = gi.Cvar_Get("coop_goreChunkBudget", "6", 0);
        // [user 2026-08-31] bug-2191 - CHUNKS ARE NOT HEADS. This read coop_decapLife, whose
        // SHIPPED value is 0 (coop_defaults.cfg:323) meaning "heads persist like corpses" - so the
        // bounded fallback below gave every kill 2-5 spinning blood quads lying around the body for
        // 25 SECONDS. That is its own "small objects floating around the body" report, independent
        // of the wound-prop geometry. Chunks now carry their own lifetime.
        pLife = gi.Cvar_Get("coop_goreChunkLife", "6", CVAR_ARCHIVE);
    }
    if (!pOn->integer || !com_blood->integer) {
        return;
    }
    if (s_iFrameTime != level.inttime) {
        s_iFrameTime = level.inttime;
        s_iThisFrame = 0;
    }
    for (i = 0; i < n; i++) {
        if (s_iThisFrame >= pBud->integer) {
            return; // budget spent this frame - the rest of the meat stays theoretical
        }
        s_iThisFrame++;
        Animate *chunk = new Animate;
        chunk->setModel(pszTik);
        chunk->setSolidType(SOLID_NOT);
        chunk->setMoveType(MOVETYPE_BOUNCE);
        chunk->setScale(fScale * (0.75f + G_Random(0.5f)));
        chunk->setOrigin(pos);
        chunk->velocity =
            dir * (90.0f + G_Random(160.0f)) + Vector(G_CRandom(70.0f), G_CRandom(70.0f), 150.0f + G_Random(140.0f));
        chunk->avelocity = Vector(G_CRandom(400.0f), G_CRandom(400.0f), G_CRandom(400.0f));
        // 0 or unset falls back to 6s, not 25s - a thrown chunk is debris, not a body.
        chunk->PostEvent(EV_Remove, (pLife->value > 0.5f) ? pLife->value : 6.0f);
    }
}

// HZM coop [user 2026-08-19] "if we could have eyeballs hanging out too/brain pieces from
// headshots that would be good additions" - rides the confirmed-headshot-kill edge: brain
// matter sprays through the exit path, and some kills leave an eyeball dangling from the
// socket (tracked wound-prop slot ONLY - the bug-856 lesson: never an untracked attachment).
void Sentient::CoopGoreHeadshotExtras(const Vector &pos, const Vector &dir)
{
    static cvar_t *pEye = NULL;
    int            slot = -1, i, tagnum;

    if (!pEye) {
        pEye = gi.Cvar_Get("coop_eyeGib", "1", CVAR_ARCHIVE);
    }
    CoopGoreThrowChunks(pos, dir, 2, "models/fx/coop_gorechunk.tik", 1.0f);
    if (!pEye->integer || G_Random(100.0f) > 35.0f) {
        return;
    }
    for (i = 0; i < 12; i++) {
        if (!m_pCoopWoundProp[i]) {
            slot = i;
            break;
        }
    }
    if (slot < 0 || !edict->tiki) {
        return;
    }
    tagnum = gi.Tag_NumForName(edict->tiki, "Bip01 Head");
    if (tagnum < 0) {
        return;
    }
    Animate *eye = new Animate;
    eye->setModel("models/fx/coop_eyegib.tik");
    eye->setSolidType(SOLID_NOT);
    if (!eye->attach(entnum, tagnum, qfalse, Vector(3.2f, G_CRandom(1.6f), -2.4f))) {
        delete eye;
        return;
    }
    m_pCoopWoundProp[slot] = eye;
}

// HZM coop [user 2026-08-19] DEATH KINETICS: (1) corpse impulse - the killing blow shoves the
// body along the shot/blast direction so kills read physical (research verdict: the cheap win;
// death anims tolerate entity velocity). (2) explosion deaths spray meat, and a slice of them
// DECAPITATE - the bug-866 SAFE pattern verbatim: hard per-frame budget, one rigid prop set,
// tracked stump slot only, precached in SetBloodModel, dead-only, players never.
int CoopGoreTier(void); // defined with the limb cuts below

void Sentient::CoopGoreDeathKinetics(const Vector &pos, const Vector &dir, float fDamage, int mod, Entity *inflictor)
{
    static cvar_t *pImp = NULL, *pDec = NULL, *pChance = NULL, *pBudget = NULL;
    static int     s_iDecFrame = -1, s_iDecaps = 0;
    int            surf, slot = -1, i, tagnum;

    if (!pImp) {
        pImp    = gi.Cvar_Get("coop_corpseImpulse", "1", CVAR_ARCHIVE);
        pDec    = gi.Cvar_Get("coop_decap", "1", CVAR_ARCHIVE);
        pChance = gi.Cvar_Get("coop_decapChance", "30", CVAR_ARCHIVE);
        pBudget = gi.Cvar_Get("coop_decapBudget", "3", 0);
    }
    qboolean bBoom = CoopGoreModIsExplosive(mod, inflictor);
    if (pImp->integer) {
        float fPush = fDamage * 3.2f;
        if (fPush > 340.0f) {
            fPush = 340.0f;
        }
        if (fPush < 90.0f) {
            fPush = 90.0f;
        }
        if (bBoom) {
            fPush *= 1.35f;
        }
        if (CoopLimbBits() & 0x1000) {
            fPush *= 0.2f; // [dismember C3] split at the waist: the legs drop where he stood, the torso is the piece that flies
        }
        Vector vDir = dir;
        vDir.z      = 0;
        vDir.normalize();
        velocity += vDir * fPush + Vector(0, 0, (CoopLimbBits() & 0x1000) ? 20.0f : (bBoom ? 130.0f : 55.0f));
    }
    if (!bBoom || !com_blood->integer || !GetBloodSplatName().length()) {
        return;
    }
    CoopGoreThrowChunks(pos, dir, 2, "models/fx/coop_gorechunk.tik", 1.1f);
    if (CoopGoreTier() <= 0) {
        return; // [gore112] Gore Off keeps the head on (the same rule as CoopGoreTryDecapitate)
    }
    if (!pDec->integer || G_Random(100.0f) >= pChance->value) {
        return;
    }
    if (s_iDecFrame != level.inttime) {
        s_iDecFrame = level.inttime;
        s_iDecaps   = 0;
    }
    if (s_iDecaps >= pBudget->integer) {
        return; // horde-grenade budget: the rest die with heads on (bug-856)
    }
    if (!edict->tiki) {
        return;
    }
    surf = gi.Surface_NameToNum(edict->tiki, "head");
    if (surf < 0 || surf >= MAX_MODEL_SURFACES) {
        return; // no separately-skinned head on this model - skip silently
    }
    s_iDecaps++;
    {
        static cvar_t *pDbgK = NULL;
        if (!pDbgK) {
            pDbgK = gi.Cvar_Get("coop_goreDebug", "0", 0);
        }
        if (pDbgK->integer) {
            gi.Printf("^~^~^ DECAPKIN ent=%d mod=%d\n", entnum, mod);
        }
    }
    edict->s.surfaces[surf] |= MDL_SURFACE_NODRAW;
    for (i = 0; i < 12; i++) {
        if (!m_pCoopWoundProp[i]) {
            slot = i;
            break;
        }
    }
    if (slot >= 0) {
        tagnum = gi.Tag_NumForName(edict->tiki, "Bip01 Neck");
        if (tagnum >= 0) {
            Animate *stump = new Animate;
            stump->setModel("models/fx/coop_stump_neck.tik");
            stump->setSolidType(SOLID_NOT);
            if (!stump->attach(entnum, tagnum, qfalse, vec_zero)) {
                delete stump;
            } else {
                m_pCoopWoundProp[slot] = stump;
            }
        }
    }
    // the head itself sails away, trailed by brain matter
    CoopGoreThrowChunks(origin + Vector(0, 0, 68.0f), dir, 1, "models/fx/coop_headgib.tik", 1.0f);
    CoopGoreThrowChunks(origin + Vector(0, 0, 68.0f), dir, 2, "models/fx/coop_gorechunk.tik", 0.8f);
}

void Sentient::CoopGoreTryWoundProp(int location, int meansofdeath, const Vector &position)
{
    static cvar_t *pWounds = NULL;
    const char    *tagname;
    float          locRadius;
    vec3_t         locOffset;
    int            i, slot, tagnum, maxProps;
    float          propScale;
    static cvar_t *pPivot      = NULL; // HZM coop [user 2026-08-31] bug-2191 A/B: 0 = old world-aligned edge pivot
    static cvar_t *pWoundScale = NULL; // HZM coop [user 2026-08-31] live size multiplier for wound patches
    static cvar_t *pProud      = NULL; // HZM coop [user 2026-08-31] how far proud of the skin a wound sits
    static cvar_t *pWoundMax = NULL; // HZM coop [user 2026-08-17] - per-body hole ceiling
    Animate       *prop;
    Vector         attachOfs;

    if (!pWounds) {
        // [user 2026-08-23] CLEAR THE FOSSIL. The user asked for gore wounds back ON, and
        // they were still off on their machine: coop_goreWounds is CVAR_ARCHIVE, their saved
        // config carried `seta coop_goreWounds "0"`, and neither the shipped default of 1 nor
        // coop_defaults.cfg's seed of 1 can beat that - Cvar_Get on an existing cvar keeps the
        // saved value and only updates the reset string, and coop_defaults.cfg execs BEFORE the
        // saved config. That is TRAPS T7, the same fossil that kept coop_idleBolt running after
        // it was removed and made sprint feel wrong at an archived 1.9.
        // ONCE per session, because pWounds is a static: a deliberate `coop_goreWounds 0` at
        // the console still works for the rest of that session, it just stops a stale saved 0
        // from silently overriding a decision the user actually asked for.
        pWounds = gi.Cvar_Get("coop_goreWounds", "1", CVAR_ARCHIVE);
        if (!pWounds->integer) {
            gi.cvar_set("coop_goreWounds", "1");
        }
    }

    if (!com_blood->integer || !pWounds->integer || !edict->tiki) {
        return;
    }
    // HZM coop - no holes on players: tier-3 wound props are visually bullet holes,
    // and players must never show holes (matches the renderer-side UV-stamp gate in
    // tr_gore.c).  AI / allied AI keep their wound props; players keep blood drips
    // and the gore skin tiers.
    // [user 2026-09-21] ...EXCEPT in an MP session, where the user wants bullet holes on enemy players
    // exactly like coop AI, living AND dead. CoopMpGoreSession lifts it for MP only; the renderer-side gate
    // (tr_gore.c RE_GoreKillSplash / R_GoreSkelSurfaceCheck) is lifted in parallel via coop_isCoopSession.
    if (IsSubclassOfPlayer() && !CoopMpGoreSession()) {
        return;
    }
    if (meansofdeath != MOD_BULLET && meansofdeath != MOD_FAST_BULLET && meansofdeath != MOD_SHOTGUN) {
        return; // bullet wounds only - blast/melee/fire don't leave a neat entry hole
    }
    if (location < HITLOC_HEAD || location >= NUMBODYLOCATIONS) {
        return; // MISS/GENERAL or garbage
    }
    switch (location) {
    case HITLOC_HELMET: // still HELMET after CheckHitLocation = actually wearing one; prop would float on it
    case HITLOC_R_HAND: // hands/feet: segments too small, prop reads as a growth
    case HITLOC_L_HAND:
    case HITLOC_R_FOOT:
    case HITLOC_L_FOOT:
        return;
    default:
        break;
    }
    if (!GetBloodSplatName().length() && !IsSubclassOfPlayer()) {
        return; // non-flesh doesn't bleed (players get blood_model lazily, so they pass explicitly)
    }

    // [user 2026-08-17] "when I unload an SMG on someone I should see bullet holes all over their
    // body where I hit them" - they did not. The cap was FOUR per body, and a full body SKIPPED the
    // hit outright, so from the 5th round on nothing appeared however long you kept firing - and the
    // four holes you did get sat wherever the first four rounds happened to land, not where you were
    // aiming now. That is exactly the reported "only sometimes".
    //
    // Two changes: the ceiling is a cvar over a 12-slot array, and a FULL body now RECYCLES its
    // oldest prop instead of skipping. The recycle is what actually fixes the complaint - holes
    // follow your current burst - and it keeps entity cost per body strictly bounded, which matters
    // because coop count-scales enemies up to 80 (TRAPS T4: per-hit entity spawns are a server-load
    // multiplier on this project's hordes).
    if (!pWoundMax) {
        pWoundMax = gi.Cvar_Get("coop_goreWoundMax", "8", CVAR_ARCHIVE);
    }
    maxProps = pWoundMax->integer;
    if (maxProps < 1) {
        maxProps = 1;
    } else if (maxProps > COOP_GORE_MAX_WOUNDPROPS) {
        maxProps = COOP_GORE_MAX_WOUNDPROPS;
    }

    slot = -1;
    // [user 2026-08-31] bug-2191 - RESOLVE THE BONE BEFORE CLAIMING A SLOT. These two returns used to
    // sit AFTER the recycle below, so on a full body a hit whose tag lookup failed removed the oldest
    // hole and then bailed - a wound vanishing with nothing put back in its place.
    tagname = gi.CM_GetHitLocationInfo(location, &locRadius, locOffset);
    if (!tagname || !*tagname) {
        return;
    }
    tagnum = gi.Tag_NumForName(edict->tiki, tagname);
    if (tagnum < 0) {
        return; // not a biped rig (or bone missing) - skip silently
    }

    for (i = 0; i < maxProps; i++) {
        if (!m_pCoopWoundProp[i]) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        // full: reuse the OLDEST slot rather than dropping the hit on the floor
        slot = m_iCoopWoundNext % maxProps;
        if (m_pCoopWoundProp[slot]) {
            m_pCoopWoundProp[slot]->PostEvent(EV_Remove, 0);
            m_pCoopWoundProp[slot] = NULL;
        }
    }
    m_iCoopWoundNext = (slot + 1) % maxProps;

    // bug-735: attach at the BULLET ENTRY POINT, not the bone-sphere center. The LBD sphere center sits
    // INSIDE the mesh (radius 4-9u) while the prop spans only ~4u, so center-attached props were swallowed
    // by the body and effectively never visible. Convert the damage position into the tag's local frame,
    // then clamp it onto the hit sphere's shell (+1u proud) so the crossed quads poke out of the cloth.
    attachOfs = Vector(locOffset); // fallback: old sphere-center behavior (position missing/degenerate)
    if (position != vec_zero) {
        orientation_t tagOr;
        Vector        local, fromCenter;
        float         len;

        GetTagPositionAndOrientation(tagnum, &tagOr);
        Vector delta = position - Vector(tagOr.origin);
        local.x    = DotProduct(delta, tagOr.axis[0]);
        local.y    = DotProduct(delta, tagOr.axis[1]);
        local.z    = DotProduct(delta, tagOr.axis[2]);
        fromCenter = local - Vector(locOffset);
        len        = fromCenter.length();
        // [user 2026-08-31] bug-2191 - KEEP THE TRUE HIT DISTANCE and nudge 1u proud, instead of
        // snapping onto the primary sphere's shell. On a primary-sphere hit the two are identical
        // (position is trace.endpos, the ray/sphere ENTRY point, so len == locRadius by construction) -
        // which is why this line was NOT the torso bug it looked like. It matters on the paths where the
        // identity breaks: the trace reports the SAME location index for a hit on the SECONDARY sphere
        // while this code reads only the primary table (thigh 12->22, calf 8->19, upper arm 4->11.5,
        // forearm 5->11.5), and CheckHitLocation remaps a helmetless head hit onto a sphere 6.5u away.
        // In both cases len > locRadius strictly, and the old form dragged the prop up to ~14u back
        // toward the primary centre - the distal half of every arm and leg.
        // [user 2026-08-31] TWO CORRECTIONS to the change above, after the user reported wounds had got
        // SMALLER and rarer rather than better-placed.
        //
        // (a) Use whichever standoff is LARGER. Plain (len + 1) was a REGRESSION on primary-sphere hits:
        //     `position` is the ray/sphere entry point, which for a body shot is INSIDE the cloth, so a
        //     1u nudge no longer cleared the mesh and the patch was swallowed - which is bug-735, the
        //     exact defect the (locRadius + 1) form was written to fix. Taking the max keeps the old
        //     clearance everywhere it mattered and only pushes FURTHER out on the secondary-sphere and
        //     remapped-head hits, which is the case that was actually broken.
        // (b) Guard restored to 6.0. Tightening it to 3.0 bought nothing measurable and could only ever
        //     reject hits the old code accepted - fewer wounds, which is half the user's report.
        // [user 2026-08-31] HOW FAR PROUD IS NOW TUNABLE. The user has reported three times that the
        // patches read as floating ABOVE the model rather than sitting in the cloth. The 1.0 here was
        // the clearance that stopped them being swallowed (bug-735), but combined with the pivot fix -
        // which now lands the art CENTRE on the hit instead of an edge - a full unit is visibly proud.
        // Exposed rather than guessed at a fourth time: coop_goreWoundProud 0 puts them flush.
        if (!pProud) {
            pProud = gi.Cvar_Get("coop_goreWoundProud", "0.25", CVAR_ARCHIVE);
        }
        float standoff = (len > locRadius) ? len : locRadius;
        if (len > 0.25f && len < locRadius * 6.0f) {
            fromCenter *= (standoff + pProud->value) / len;
            attachOfs = Vector(locOffset) + fromCenter;
        }
    }

    prop = new Animate;
    prop->setModel("models/fx/coop_wound1.tik");
    prop->setSolidType(SOLID_NOT);
    // [user 2026-08-31] SIZE IS NOW TUNABLE. The user remembers these reading as massive holes and
    // wants that back; the base patch is only ~4u across, so rather than guess a new constant this is a
    // live multiplier. coop_goreWoundScale 1 is the shipped look, 2 doubles it.
    if (!pWoundScale) {
        pWoundScale = gi.Cvar_Get("coop_goreWoundScale", "1.6", CVAR_ARCHIVE);
    }
    propScale = 0.8f + G_Random(0.5f); // slight size variety so stacked hits don't read as copies
    if (pWoundScale->value > 0.05f) {
        propScale *= pWoundScale->value;
    }
    prop->setScale(propScale);

    // [user 2026-08-31] bug-2191 - THE ACTUAL "FLOATING WOUNDS" CAUSE, measured from the retail mesh.
    // models/fx/xbeam.skd (parsed out of Pak0) is ONE-SIDED along its long axis: 8 verts, bone-local X
    // and Z centred at +/-0.953, but Y running 0..+1.90625, and the SKC frame-0 model-space bounds are
    // min(-1.90625,-0.953,-0.953) max(0,0.953,0.953). So the crossed quads run one-sided along model -X
    // and the attach origin is the middle of one EDGE of the cross, not its centre. Attached with
    // use_angles = qfalse the prop ALSO kept the world basis (cg_modelanim.c has no else branch, and
    // nothing ever sets the prop's angles), so every wound hung ~1.7-2.7u toward world -X regardless of
    // which limb was hit or which way the body faced - and appeared to swim around the corpse as it
    // turned. That is the reported symptom, and it is why the offset maths above was never the cause.
    //
    // qtrue puts the mesh's -X on the TAG's -X, and the half-beam push along the tag's +X lands the art
    // CENTRE on the hit. Both terms then live in the same frame and cancel exactly in every pose.
    // attach_offset is applied UNSCALED (cg_modelanim.c applies it before the scale multiply), so the
    // half-length must carry the full effective scale: 0.953125 raw * 2.2 (the `scale 2.2` in
    // models/fx/coop_wound1.tik - the engine mirrors that number here) * this prop's own scale.
    //
    // BEHIND A CVAR ON PURPOSE. This flips use_angles on the bip01 rig, which is exactly what bug-535
    // got burned by (helmets landing sideways on Bip01 Head). The maths cancels regardless of per-bone
    // roll, but whether it READS well is a visual judgement only a playtest settles - and
    // coop_goreWoundPivot 0 restores the old behaviour live instead of via a rebuild.
    if (!pPivot) {
        pPivot = gi.Cvar_Get("coop_goreWoundPivot", "1", CVAR_ARCHIVE);
    }
    if (pPivot->integer) {
        attachOfs.x += 0.953125f * 2.2f * propScale;
    }

    // small jitter so repeat hits to one segment don't z-fight on the exact same spot
    if (!prop->attach(entnum,
                      tagnum,
                      pPivot->integer ? qtrue : qfalse,
                      attachOfs + Vector(G_CRandom(0.75f), G_CRandom(0.75f), G_CRandom(0.75f)))) {
        delete prop;
        return; // parent's child table full (helmet + drip + props) - skip
    }

    m_pCoopWoundProp[slot] = prop;
}

// HZM coop - gore tier 1: an engine-visible heal credits the gore counter back and re-tiers
// (tiers can go DOWN - a patched-up soldier looks cleaner). Called from Health::PickupHealth.
void Sentient::CoopGoreHeal(float amount)
{
    if (amount <= 0.0f) {
        return;
    }
    m_fCoopGoreDamage -= amount;
    if (m_fCoopGoreDamage < 0.0f) {
        m_fCoopGoreDamage = 0.0f;
    }
    CoopGoreUpdateSkinTier();
}

// HZM coop - gore tier 1: the script-side heal hook ("gore_reset"). Script heals live outside the
// engine's view (officer canteen/health post, aihandler coop_actorActualHealth, DBNO revive), so
// those paths call this. No arg = full reset; with an amount = partial-heal credit.
void Sentient::EventCoopGoreReset(Event *ev)
{
    int i, numsurfaces;

    if (ev->NumArgs() > 0) {
        CoopGoreHeal(ev->GetFloat(1));
        return;
    }

    m_fCoopGoreDamage   = 0;
    m_bCoopGoreGibMark  = qfalse; // HZM coop - gore tier 1e: a heal/revive also clears a pending script mark
    CoopArteryStop(); // HZM coop [gore phase A] patched up = the artery is closed (the partial canteen sip above is not)
    m_bCoopGoreDecapForce = qfalse; // HZM coop [user 2026-09-03] - and drops a pending forced-decap mark

    // [user 2026-08-03] bug-1320 - same standing rule as the monotonic guard in
    // CoopGoreUpdateSkinTier. The no-arg script "gore_reset" is called by revive / canteen-heal /
    // aihandler paths, and it used to hard-clear the skin bits - the one remaining way blood came off a
    // model. Under coop_gorePermanent it credits the damage counter (harmless: the monotonic guard
    // stops the zeroed counter from re-tiering anything down) but leaves the painted blood alone.
    // Player respawn is unaffected: Player::Respawn zeroes m_iCoopGoreSkinTier directly, not via this
    // event, so a new life still starts clean.
    {
        static cvar_t *pPerm = NULL;
        if (!pPerm) { pPerm = gi.Cvar_Get("coop_gorePermanent", "1", CVAR_ARCHIVE); }
        if (pPerm->integer) {
            return;
        }
    }

    m_iCoopGoreSkinTier = 0;
    m_bCoopHeadGore     = qfalse; // HZM coop [user 2026-08-17] - a revive clears the disfigured face too
    m_iCoopHeadScore    = 0;
    m_fCoopHeadSide     = 0;
    if (edict->tiki) { // force-clear the skin bits even if the cvars were toggled off mid-life
        numsurfaces = gi.TIKI_NumSurfaces(edict->tiki);
        if (numsurfaces > MAX_MODEL_SURFACES) {
            numsurfaces = MAX_MODEL_SURFACES;
        }
        // HZM coop [user 2026-08-23, bug-2082] DO NOT CLEAR THE PLAYER'S GLOVE. This loop clears the
        // low two skin bits on every surface, and on a player the `hand` surface now carries an
        // ARMORY GLOVE INDEX in those bits plus bit 6. Clearing only the low two does not remove the
        // glove, it CHANGES it: Seaman's (5) and Alpine Hands (6) would both collapse to Wool
        // Mittens (4), on any heal while coop_gorePermanent is 0 - the canteen heal reaches this.
        // Skipping the surface is right rather than also clearing bit 6, because the glove is not
        // gore and a heal has no business undressing the player.
        int handSurf = IsSubclassOfPlayer() ? gi.Surface_NameToNum(edict->tiki, "hand") : -1;
        for (i = 0; i < numsurfaces; i++) {
            if (i == handSurf) {
                continue;
            }
            edict->s.surfaces[i] &= ~(MDL_SURFACE_SKINOFFSET_BIT0 | MDL_SURFACE_SKINOFFSET_BIT1);
        }
    }
    if (m_pCoopDripEmitter) { // a healed sentient stops dripping too
        m_pCoopDripEmitter->PostEvent(EV_Remove, 0);
        m_pCoopDripEmitter = NULL;
    }
    for (i = 0; i < COOP_GORE_MAX_WOUNDPROPS; i++) { // HZM coop - gore tier 3: patched up = wound props come off
        if (m_pCoopWoundProp[i]) {
            m_pCoopWoundProp[i]->PostEvent(EV_Remove, 0);
            m_pCoopWoundProp[i] = NULL;
        }
    }
}

// HZM coop - gore tier 1e: is this surface exposed SKIN (face/hands/neck)? Exact-name matches only,
// mirroring the generator's FACE_SURF_RE/HAND_SURF_RE ('headwrap'/'headgear'/'helmet' must NOT qualify).
// Skin surfaces always take the full gib splatter - an "extremely bloody" corpse never rolls a clean face.
static qboolean CoopGoreSurfIsSkin(const char *name)
{
    static const char *skinNames[] = {"head", "face", "neck", "hand", "hands"};
    char               withSuffix[64];
    size_t             i;

    for (i = 0; i < sizeof(skinNames) / sizeof(skinNames[0]); i++) {
        if (!Q_stricmp(name, skinNames[i])) {
            return qtrue;
        }
        Com_sprintf(withSuffix, sizeof(withSuffix), "%s_c", skinNames[i]);
        if (!Q_stricmp(name, withSuffix)) {
            return qtrue;
        }
    }
    return qfalse;
}

// HZM coop - gore tier 1e: the explosive means-of-death set. Native engine blasts (grenades, rockets,
// generic explosions/exploders, AA/tank guns, landmines) plus direct projectile impacts (a bazooka/tank
// shell that kills on body contact reports MOD_IMPACT before its radius blast - still an explosion kill).
static qboolean CoopGoreModIsExplosive(int meansofdeath, Entity *inflictor)
{
    switch (meansofdeath) {
    case MOD_EXPLOSION:
    case MOD_EXPLODEWALL:
    case MOD_GRENADE:
    case MOD_ROCKET:
    case MOD_AAGUN:
    case MOD_LANDMINE:
        return qtrue;
    case MOD_IMPACT:
        return (inflictor && inflictor->IsSubclassOfProjectile()) ? qtrue : qfalse;
    default:
        return qfalse;
    }
}

// HZM coop - GORE TIER 1e (extreme explosion-death "gib" skins). Called once from the killing-blow path,
// right after CoopGoreUpdateSkinTier() has written the heavy tier: if the kill was an explosion (native
// explosive MOD, projectile direct impact, or a fresh script gore_gibmark), upgrade the corpse's surfaces
// from skin index 2 to skin index 3 - the *_blood3 gib-splatter shaders authored in scripts/coop_gore3.shader
// (uniform AND face/hand skin, see gen_gore3_skins.py). RANDOMNESS: a per-corpse coverage pattern decides
// which CLOTH surfaces take the extreme skin vs. keep the ordinary heavy tier (skin surfaces always flip),
// and the art itself is one of 3 authored splatter styles per texture - so repeated deaths differ.
// SAFETY: index 3 is only ever written to surfaces whose TIKI actually carries 4 shaders - the renderer
// clamps out-of-range skin indices to 0 (CLEAN), so a blind write would UN-bloody unauthored surfaces
// (tr_model.cpp iShaderNum >= numskins -> 0). Surfaces without a 4th skin simply stay heavy.
// Replication is free: skin bits live in entityState.surfaces (netfields, late joiners get full state).
void Sentient::CoopGoreTryGibSkins(int meansofdeath, Entity *inflictor)
{
    static cvar_t        *pGib = NULL, *pSkins = NULL, *pDbg = NULL;
    const dtikisurface_t *dsurf;
    int                   i, numsurfaces, pattern, nExtreme;
    float                 keepHeavyChance;

    // bug-792 rule: nothing is ever painted on a PLAYER body (3P/freecam self-view + teammates).
    if (IsSubclassOfPlayer()) {
        return;
    }

    if (!pGib) {
        pGib   = gi.Cvar_Get("coop_goreGibSkins", "1", CVAR_ARCHIVE);
        pSkins = gi.Cvar_Get("coop_goreSkins", "1", CVAR_ARCHIVE);
        pDbg   = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }

    // same master gates as the tier system it extends (com_blood kills all gore; the gib tier also
    // requires the base skin tiers to be on, plus its own coop_goreGibSkins switch).
    if (!com_blood->integer || !pSkins->integer || !pGib->integer || !edict->tiki) {
        return;
    }
    if (!GetBloodSplatName().length()) {
        return; // non-flesh doesn't bleed
    }

    if (!CoopGoreModIsExplosive(meansofdeath, inflictor)
        && !(m_bCoopGoreGibMark && level.time <= m_fCoopGoreGibMarkTime)) {
        return; // not an explosion death
    }

    numsurfaces = gi.TIKI_NumSurfaces(edict->tiki);
    if (numsurfaces > MAX_MODEL_SURFACES) {
        numsurfaces = MAX_MODEL_SURFACES;
    }

    // per-corpse coverage pattern: 0 = full drench (every authored surface), 1 = patchy (cloth keeps
    // the ordinary heavy tier 25% of the time), 2 = contrasty (45%). Skin (face/hands) always flips.
    pattern = (int)G_Random(3.0f);
    if (pattern > 2) {
        pattern = 2; // G_Random can return exactly its bound
    }
    keepHeavyChance = (pattern == 0) ? 0.0f : ((pattern == 1) ? 0.25f : 0.45f);

    nExtreme = 0;
    for (i = 0; i < numsurfaces; i++) {
        dsurf = &edict->tiki->surfaces[i];
        if (dsurf->numskins < 4) {
            continue; // no authored gib skin - writing index 3 would render CLEAN (renderer clamp)
        }
        if (!CoopGoreSurfIsSkin(dsurf->name) && keepHeavyChance > 0.0f && G_Random(1.0f) < keepHeavyChance) {
            continue; // this cloth surface keeps the heavy tier for per-corpse variation
        }
        // both skin bits set = skin index 3 (nodraw/crossfade bits other systems own are preserved)
        edict->s.surfaces[i] |= (MDL_SURFACE_SKINOFFSET_BIT0 | MDL_SURFACE_SKINOFFSET_BIT1);
        nExtreme++;
    }

    if (nExtreme) {
        // terminal tier: locks CoopGoreUpdateSkinTier out of re-tiering the corpse down to 2 when
        // post-death damage events (shooting the body) run the accumulate path again.
        m_iCoopGoreSkinTier = 3;
    }

    if (pDbg->integer) {
        // machine-parseable evidence (same convention as GORESKIN): split "gibs aren't showing" into
        // driver-never-fired vs renderer-didn't-show in one session.
        gi.Printf("^~^~^ GOREGIB ent=%d mod=%d mark=%d pattern=%d gib_surfs=%d/%d model=%s\n",
                  entnum, meansofdeath, m_bCoopGoreGibMark ? 1 : 0, pattern, nExtreme, numsurfaces,
                  model.c_str());
    }
}

/*
=================
Sentient::CoopGoreCorpseDamage   (HZM coop [user 2026-08-20], bug-1975)

POST-DEATH GORE - the DEAD half of ArmorDamage.

STANDING RULE (bug-1321): "All models should be susceptible to complete annihilation by shooting
them even if dead."

bug-1321 made the corpse STOPPABLE (SOLID_BBOX + CONTENTS_WEAPONCLIP in Actor::BecomeCorpse) and
recorded that everything else was already in place. Half of that was true. The DELIVERY end is
genuinely fine, and was re-verified writing this: Entity::Damage has no deadflag test, takedamage
is set once in Actor (actor.cpp:2929) and never cleared on death, and RadiusDamage keeps corpses
in its target list. What defeated all of it was ArmorDamage's OWN opening line -

    if (IsDead()) { return; }

- an unconditional early-out, IsDead() being deadflag != DEAD_NO (entity.cpp) and
Actor::HandleKilled setting deadflag = DEAD_DEAD. The commented-out vanilla dead-body block ~90
lines further down inside ArmorDamage is a DIFFERENT one and was never the gate; that is what the
bug-1321 note misread.

So every gore path on a corpse hit was unreachable: CoopGoreUpdateSkinTier, CoopGoreTryWoundProp,
CoopGoreDisfigureHead and CoopGoreTryGibSkins - the last of which carries a terminal-tier lock
(m_iCoopGoreSkinTier >= 3) written expressly so post-death hits could not re-tier a gibbed corpse
back down, and which therefore could never run either. Same for bug-1874's m_bCoopHeadGore
exemption, whose stated purpose is "the next damage event on the corpse". All you actually got for
shooting a body was the CGM_BULLET_8 flesh message (weaputils.cpp sends it OUTSIDE
"if (ent->takedamage)") plus the client-side UV wound stamp: blood, and nothing else.

WHAT THIS DELIBERATELY DOES NOT DO. No health change, no EV_Pain, no EV_Killed / EV_GotKill, no
knockback, no AI reaction, no headshot kill-confirm cue (this body was already dead - the cue would
be a lie), no DropBloodPool and no CoopGoreTryDripAttach. The last two are excluded on cost, not
principle: both re-spawn their entity/decal on every CALL, so driving them from a per-bullet path
would churn drip slots and stack non-fading pool decals.

WHAT IT COSTS. Everything on the free path is entityState surface bits, which replicate for nothing
and reach late joiners. The one entity-spawning call - the wound prop - carries a global per-frame
budget. Shooting bodies is a voluntary, SUSTAINED activity (that is the whole point of the feature)
and one shotgun blast is ~10 EV_Damage events inside a single server frame. Per-BODY cost was
already bounded, since CoopGoreTryWoundProp recycles its oldest slot (bug-1876); the per-FRAME
spawn rate is the thing that took the AI down in bug-856/861, so it is capped here rather than
trusted. The two heavier paths reachable from here (chunks, decapitation) already carry their own
per-frame budgets, and the decap can fire at most once per body.
=================
*/
void Sentient::CoopGoreCorpseDamage(Event *ev)
{
    static cvar_t *pOn = NULL, *pBudget = NULL, *pDbg = NULL;
    static int     s_iFrameTime = -1, s_iThisFrame = 0;
    Sentient      *attacker;
    Entity        *inflictor;
    Vector         position, direction;
    float          damage;
    int            meansofdeath, location;

    // NEVER a player body IN COOP (bug-785/792 standing rule: nothing is painted on/attached to a coop
    // player, and a downed coop player is a DBNO/respawn state, not scenery). Player::ArmorDamage chains
    // into Sentient::ArmorDamage, so dead players DO arrive here.
    // [user 2026-09-21 MP gore] ...but in an MP session the user wants to gib enemy CORPSES like coop does
    // to AI ("shooting these bots bodies does nothing. In coop it would"). CoopMpGoreSession lifts the guard
    // for MP only. A DBNO-downed player is still ALIVE (health held up by the absorption pool), so IsDead()
    // is false for them and they never reach this path - only a truly dead, awaiting-respawn body does.
    if (IsSubclassOfPlayer() && !CoopMpGoreSession()) {
        return;
    }
    // Coop only, matching the corpse-shootable change this completes. In SP a corpse is SOLID_NOT so
    // bullets pass through it anyway, but a script radiusdamage still reaches a body - gate it so
    // vanilla SP behaviour is provably unchanged either way.
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }
    if (!pOn) {
        pOn     = gi.Cvar_Get("coop_corpseGore", "1", CVAR_ARCHIVE);
        pBudget = gi.Cvar_Get("coop_corpseGoreBudget", "6", 0);
        pDbg    = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }
    if (!pOn->integer || !com_blood->integer) {
        return;
    }

    // --- the living path's own gates, in the living path's own order, so the two cannot drift ---
    if ((takedamage == DAMAGE_NO) || (movetype == MOVETYPE_NOCLIP)) {
        return;
    }

    location = CheckHitLocation(ev->GetInteger(10));
    if (location == HITLOC_MISS) {
        return;
    }

    attacker     = (Sentient *)ev->GetEntity(1);
    damage       = ev->GetFloat(2);
    inflictor    = ev->GetEntity(3);
    position     = ev->GetVector(4);
    direction    = ev->GetVector(5);
    meansofdeath = ev->GetInteger(9);

    if (Immune(meansofdeath)) {
        return;
    }
    if (damage <= 0.0f || (flags & FL_GODMODE)) {
        return; // a zero-damage bookkeeping event has nothing to show
    }

    // The coop ally-protection filters the living path applies above this point (the RF_COOP_BOSS
    // drop, the bug-1586 blastshield, the same-team damage filter) are every one of them about
    // HEALTH, and no health is changed here - so they are deliberately NOT mirrored. The standing
    // rule says ALL models, which includes a friendly body: you can gib a dead ally, you simply
    // cannot hurt a live one.
    if (location > HITLOC_GENERAL && location < NUMBODYLOCATIONS) {
        damage *= m_fDamageMultipliers[location];
    }

    // RadiusDamage hands over an UN-normalized direction (org - origin, tens or hundreds of units
    // long) while BulletAttack hands over a unit vector. The living path only ever normalizes inside
    // its knockback block, so anything downstream that scales by direction has to do it itself -
    // CoopGoreThrowChunks multiplies by up to 250, which on a raw radius vector is a chunk fired at
    // several thousand units per second.
    direction.normalize();

    // --- ACCUMULATE. m_fCoopGoreDamage only ever RISES on this path, so the monotonic tier guard
    //     (coop_gorePermanent) and the terminal gib lock can only hold or advance, never reverse. ---
    m_fCoopGoreDamage += damage;
    CoopGoreUpdateSkinTier();

    // Bullet holes where you are shooting NOW - the one entity-spawning call, hence the budget.
    // NOTE this whole call is inert while coop_goreWounds is 0.
    if (s_iFrameTime != level.inttime) {
        s_iFrameTime = level.inttime;
        s_iThisFrame = 0;
    }
    if (s_iThisFrame < (pBudget->integer > 0 ? pBudget->integer : 6)) {
        s_iThisFrame++;
        CoopGoreTryWoundProp(location, meansofdeath, position);
    }

    // A headshot ruins the face on a body exactly as it does on the killing blow (bug-1874) - but
    // WITHOUT CoopHeadshotKillFx and without the coop_headshot cue, both of which confirm a KILL
    // that has already happened.
    if (attacker && attacker->IsSubclassOfSentient() // [gore109 ally parity] was: a player shooter only
        && (meansofdeath == MOD_BULLET || meansofdeath == MOD_FAST_BULLET || meansofdeath == MOD_SHOTGUN)
        && (location == HITLOC_HEAD || location == HITLOC_HELMET || location == HITLOC_NECK)) {
        CoopGoreDisfigureHead();
    }

    // An explosion still gibs a body. Surface bits only - and this is what finally arms the terminal
    // tier lock that the function was written around in the first place.
    CoopGoreTryGibSkins(meansofdeath, inflictor);

    if (CoopGoreModIsExplosive(meansofdeath, inflictor)) {
        // the same 2-chunk spray a blast DEATH throws (CoopGoreDeathKinetics). CoopGoreThrowChunks
        // carries its own global per-frame budget (coop_goreChunkBudget).
        CoopGoreThrowChunks(position, direction, 2, "models/fx/coop_gorechunk.tik", 1.1f);
    }

    // ...and a blast or a shotgun can still take the head off a body that has one. Safe to call per
    // hit: it is dead-gated by construction (its own "if (health > 0) return;"), chance-gated,
    // budgeted at coop_decapBudget per server frame, and it refuses a corpse whose head surfaces are
    // already NODRAW - so it fires at most once per body however long you keep shooting it.
    CoopGoreTryDecapitate(meansofdeath, inflictor, location);

    CoopLimbDamage(attacker, inflictor, damage, position, meansofdeath, location, qtrue); // HZM coop [dismember C1]

    if (pDbg->integer) {
        // TRAPS T3: this whole family was dead code precisely because nothing ever said so. One
        // machine-parseable line per corpse, same convention as GORESKIN / GOREGIB. Throttled to
        // ~1Hz per body because coop_goreDebug is forced on in autoexec.cfg and a magazine emptied
        // into one corpse is 30 hits.
        static int   s_iLastEnt  = -1;
        static float s_fLastTime = -1.0f;

        if (entnum != s_iLastEnt || level.time - s_fLastTime > 1.0f) {
            s_iLastEnt  = entnum;
            s_fLastTime = level.time;
            gi.Printf("^~^~^ CORPSEGORE ent=%d mod=%d loc=%d dmg=%.0f tier=%d model=%s\n",
                      entnum, meansofdeath, location, damage, m_iCoopGoreSkinTier, model.c_str());
        }
    }
}

// HZM coop [user 2026-08-17] - LIVE SEVERED HEADS, bounded by COUNT not by a timer.
//
// Heads now persist like corpses (coop_decapLife 0), so something has to stop a long map from
// filling the entity pool one head at a time - that is the leak the original 4-second lifetime was
// really guarding against, and a stopwatch was a blunt way to do it. This is a ring of the live
// heads: when the (coop_decapMax + 1)th is created, the OLDEST fades out. The player keeps a
// battlefield littered with heads, and the entity cost has a hard ceiling either way.
//
// Same shape as the wound-prop recycle: SafePtr entries self-NULL if a head is freed some other way
// (map change, fade completing), so a stale slot can never be mistaken for a live one.
#define COOP_DECAP_MAX_HEADS 32
static SafePtr<Entity> s_coopHeads[COOP_DECAP_MAX_HEADS];
static int             s_coopHeadNext = 0;

static void CoopDecapRegisterHead(Entity *head)
{
    static cvar_t *pMax = NULL;
    int            cap, i, live;

    if (!head) {
        return;
    }
    if (!pMax) {
        pMax = gi.Cvar_Get("coop_decapMax", "32", CVAR_ARCHIVE); // [user 2026-08-18] 16 -> 32: "the heads disappear still". 32 is the ring array size (COOP_DECAP_MAX_HEADS), so this uses the existing ceiling rather than raising it
    }
    cap = pMax->integer;
    if (cap < 1) {
        cap = 1;
    } else if (cap > COOP_DECAP_MAX_HEADS) {
        cap = COOP_DECAP_MAX_HEADS;
    }

    // count what is actually still alive (SafePtr has already NULLed anything freed elsewhere)
    live = 0;
    for (i = 0; i < COOP_DECAP_MAX_HEADS; i++) {
        if (s_coopHeads[i]) {
            live++;
        }
    }

    if (live >= cap) {
        // retire the oldest rather than refusing to spawn the newest - the head you just took off is
        // the one the player is looking at
        for (i = 0; i < COOP_DECAP_MAX_HEADS; i++) {
            int idx = (s_coopHeadNext + i) % COOP_DECAP_MAX_HEADS;
            if (s_coopHeads[idx]) {
                Event *fade = new Event(EV_Fade);
                fade->AddFloat(1.0f);
                s_coopHeads[idx]->PostEvent(fade, 0.0f);
                s_coopHeads[idx] = NULL;
                break;
            }
        }
    }

    s_coopHeads[s_coopHeadNext] = head;
    s_coopHeadNext              = (s_coopHeadNext + 1) % COOP_DECAP_MAX_HEADS;
}

/*
=================
Sentient::CoopGoreTryDecapitate   (HZM coop [user 2026-08-17])

Blast/shotgun decapitation. This shipped once as bug-866 and was reverted by bug-892 as a
precaution during the MAX_MODELS rebuild; the AI-twitch that motivated the revert later resolved to
the entity-pool stomp (bugs 914-927), which the 2048 pool fixed. This is a re-add that keeps every
mitigation from the adversarially-reviewed safe pattern, because the FIRST attempt (bug-856) made
all AI stutter and stop shooting - and that was server-sim LOAD, not a bad hook:

  * HARD PER-FRAME BUDGET. One grenade into a count-scaled horde used to fire dozens of decaps in a
    single server frame. coop_decapBudget (default 3) caps it; the rest of that frame is skipped.
    This is THE key fix - without it nothing else matters.
  * ONE short-lived rigid prop, never animated, SOLID_NOT + MASK_VIEWSOLID so it can never block a
    player or an AI path, self-removing at coop_decapLife (4s, not the original 30).
  * The neck cap takes a FREE m_pCoopWoundProp slot ONLY. If none is free it is skipped - an
    untracked attachment leaves a dangling s.parent that the per-frame parent-chain walk then
    follows, which is one of the things that made bug-856 so expensive.
  * NO new art. The severed head is the victim's own model with every surface except "head" set to
    NODRAW and no animation ever issued, so it renders in bind pose.
  * Dead-gated twice, and chance-gated (coop_decapChance, default 30) - the user asked that it not
    be guaranteed.
=================
*/
int CoopGoreTier(void);    // [C3 decap] defined with the limb cuts below
#define COOP_LIMB_NECKBIT 0x2000 // [C3 decap] (the limb table below has the full layout)

void Sentient::CoopGoreTryDecapitate(int meansofdeath, Entity *inflictor, int location)
{
    static cvar_t *pOn = NULL, *pChance = NULL, *pBudget = NULL, *pDbg = NULL;
    static float   sBudgetTime  = -1.0f;
    static int     sBudgetCount = 0;
    static qboolean sForcedThisFrame = qfalse; // HZM coop [user 2026-09-03] - one reserved forced slot per frame
    qboolean       bForced = qfalse;           // HZM coop [user 2026-09-03] - a script demanded THIS head
    HeadGibObject *gib;
    Animate       *cap;
    orientation_t  tagOr;
    int            headSurf, headTag, neckTag, i, slot;
    static Vector  sCoopLastHeadOfs = vec_zero; // reported below - if this is 0,0,0 the measurement failed
    int            numsurfaces = 0, nHeadSurfs = 0;
    qboolean       allowed;

    // --- dead-gate #2 (the call site already tests health <= 0) ---
    if (health > 0) {
        return;
    }
    if (IsSubclassOfPlayer()) {
        return; // never a player - extends the bug-785/792 no-gore-on-players rule
    }
    if (!edict->tiki || !com_blood->integer) {
        return;
    }
    if (CoopLimbBits() & 0x1000) {
        return; // [dismember C3] split at the waist: the head left with the torso
    }
    if (!pOn) {
        pOn     = gi.Cvar_Get("coop_decap", "1", CVAR_ARCHIVE);
        pChance = gi.Cvar_Get("coop_decapChance", "30", CVAR_ARCHIVE);
        pBudget = gi.Cvar_Get("coop_decapBudget", "3", CVAR_ARCHIVE);
        pDbg    = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }

    // [user 2026-09-03] SCRIPT-FORCED DECAP (script event "gore_decap"). Read and CLEARED here,
    // ahead of every early-out below, so the mark is strictly one-shot: whether this death takes the
    // head off or fails a later gate, it can never survive onto some unrelated body. It sits AFTER
    // the cvar init so pOn is valid, and BEFORE the coop_decap test on purpose - if the user has gore
    // switched off the set piece silently does not happen, and the mark is still cleaned up.
    bForced = (m_bCoopGoreDecapForce && level.time <= m_fCoopGoreDecapForceTime) ? qtrue : qfalse;
    m_bCoopGoreDecapForce = qfalse;

    // [gore112] Gore Off (coop_gore 0): no head comes off, whatever the cause - blast, shotgun, bullet or a script's forced
    // decap. The other route is the blast branch of CoopGoreDeathKinetics, gated the same way. coop_decap keeps its own switch and saved value.
    if (CoopGoreTier() <= 0) {
        if (bForced) {
            gi.Printf("^~^~^ DECAPFORCE skipped ent=%d - coop_gore is 0 (Gore Off)\n", entnum);
        }
        return;
    }

    if (!pOn->integer) {
        if (bForced) {
            // [user 2026-09-03] coop_decap is CVAR_ARCHIVE and seeded in coop_defaults.cfg:336, so a
            // stale `seta coop_decap "0"` in a player's own config beats both. That is the exact
            // fossil that hid coop_goreWounds for weeks, and it would make an authored set piece
            // silently no-show. Script cannot check it for us: script `getcvar` is
            // gi.Cvar_Get(name, "", 0) (scriptthread.cpp:2627) and coop_decap is NOT in G_InitGame's
            // pre-registration list, so a script read would CREATE it empty and permanently disable
            // every decapitation in the game (bug-1669). So the engine says it, here.
            gi.Printf("^~^~^ DECAPFORCE FAILED ent=%d - coop_decap is 0 (gore master switch off)\n", entnum);
        }
        return; // gore master switch - a set piece does not get to override the user's own choice
    }
    if (!GetBloodSplatName().length()) {
        if (bForced) {
            gi.Printf("^~^~^ DECAPFORCE FAILED ent=%d model=%s - no blood splat name (not flesh)\n",
                      entnum, model.c_str());
        }
        return; // non-flesh doesn't come apart
    }

    // [user 2026-08-17] "certain weapons should decapitate... rockets, grenades, shotguns,
    // artillery". CoopGoreModIsExplosive already classifies the blast set and is shared with the
    // gib skins, so it is reused rather than duplicated; shotgun is added here only.
    // [user 2026-09-03] ...or an authored set piece said so. A forced decap skips the MOD test and
    // the chance roll below, because a set piece that lands 30% of the time is not a set piece.
    allowed = bForced || CoopGoreModIsExplosive(meansofdeath, inflictor);
    if (!allowed && meansofdeath == MOD_SHOTGUN) {
        // [gore109, user playtest 2026-12-19 "when i shotgun people in the legs it still takes off their head"] every
        // pellet is its own hit, and the decap took ANY shotgun kill (a 30 % roll, wherever the pellet landed). Only a
        // pellet in the head or neck can take the head now; leg pellets take legs (CoopLimbDamage).
        allowed = (location == HITLOC_HEAD || location == HITLOC_HELMET || location == HITLOC_NECK) ? qtrue : qfalse;
        if (pDbg->integer) {
            gi.Printf("^~^~^ DECAPGATE ent=%d shotgun pellet loc=%d -> %s\n", entnum, location, allowed ? "head roll" : "no");
        }
    }
    if (!allowed) {
        return;
    }

    if (!bForced && G_Random(100.0f) >= (float)pChance->integer) {
        return; // deliberately not guaranteed
    }

    // --- the per-frame budget ---
    if (sBudgetTime != level.time) {
        sBudgetTime      = level.time;
        sBudgetCount     = 0;
        sForcedThisFrame = qfalse;
    }
    if (sBudgetCount >= (pBudget->integer > 0 ? pBudget->integer : 3)) {
        // [user 2026-09-03] A forced decap gets ONE reserved slot per server frame, and no more. The
        // budget is why bug-856 stopped hurting (dozens of decaps in a single frame), so it is not
        // simply bypassed - worst case rises from N to N+1.
        if (bForced && !sForcedThisFrame) {
            sForcedThisFrame = qtrue;
        } else {
            if (pDbg->integer) {
                gi.Printf("^~^~^ DECAPFRAME budget hit at t=%.2f, skipping ent=%d\n", level.time, entnum);
            }
            if (bForced) {
                // UNGATED: a set piece that silently did not fire is the exact hole this project has
                // fallen into twice on this feature. Say so.
                gi.Printf("^~^~^ DECAPFORCE FAILED ent=%d - frame budget full at t=%.2f\n", entnum, level.time);
            }
            return;
        }
    }

    {
        // [C3 decap, user 2026-12-18 "the heads look clean"] Full gore: the head comes off as limb cut 13 - torn and
        // bloody at both ends. Low and coop_limbNeck 0 (the rollback) keep the head gib below exactly as it was (Off: no head at all).
        static cvar_t *pNeck = NULL;
        if (!pNeck) {
            pNeck = gi.Cvar_Get("coop_limbNeck", "1", CVAR_ARCHIVE);
        }
        // the converted disc rigs (models/human/ea_* / fl_*) are skipped: their head meshes are open at the neck, so
        // the cut left a see-through rim with no cap (QA gal34c) - they keep what they had (no decap)
        if (pNeck->integer && CoopGoreTier() >= 2 && !(CoopLimbBits() & COOP_LIMB_NECKBIT)
            && !strstr(model.c_str(), "/ea_") && !strstr(model.c_str(), "/fl_")) {
            CoopNeckSplit(meansofdeath);
            if (CoopLimbBits() & COOP_LIMB_NECKBIT) {
                sBudgetCount++;
                if (bForced) {
                    gi.Printf("^~^~^ DECAPFORCE fired ent=%d mod=%d model=%s (neck cut)\n", entnum, meansofdeath, model.c_str());
                }
                return;
            }
            // no head tag on this rig: fall through to the head gib (the neck cut needs no "head" surface - disc rigs have none)
        }
    }

    headSurf = gi.Surface_NameToNum(edict->tiki, "head");
    headTag  = gi.Tag_NumForName(edict->tiki, "Bip01 Head");
    if (headSurf < 0 || headSurf >= MAX_MODEL_SURFACES || headTag < 0) {
        if (bForced) {
            gi.Printf("^~^~^ DECAPFORCE FAILED ent=%d model=%s - headSurf=%d headTag=%d (no head surface, or no Bip01 Head tag)\n",
                      entnum, model.c_str(), headSurf, headTag);
        }
        return; // helmeted/wrapped variants and non-bipeds simply do not decapitate
    }
    if (edict->s.surfaces[headSurf] & MDL_SURFACE_NODRAW) {
        if (bForced) {
            gi.Printf("^~^~^ DECAPFORCE FAILED ent=%d model=%s - already headless\n", entnum, model.c_str());
        }
        return; // already headless
    }

    sBudgetCount++;
    if (bForced) {
        gi.Printf("^~^~^ DECAPFORCE fired ent=%d mod=%d model=%s\n", entnum, meansofdeath, model.c_str());
    }

    // [user 2026-08-17] DECAPSURF probe. Reported symptom: "only really notice a random set of hands
    // appearing that kinda float, not a head. Their head is still attached." Both halves of that point
    // at the surface INDEX meaning something different than intended - but Surface_NameToNum is an
    // exact stricmp, so it cannot be partial-matching "hand" for "head". Rather than guess a third
    // time, dump the corpse's real surface table and the gib's, and let one run settle it.
    if (pDbg->integer) {
        int dn = gi.TIKI_NumSurfaces(edict->tiki);
        gi.Printf("^~^~^ DECAPSURF corpse tiki=%s surfaces=%d headSurf=%d headTag=%d\n",
                  gi.TIKI_NameForNum(edict->tiki), dn, headSurf, headTag);
        for (i = 0; i < dn && i < MAX_MODEL_SURFACES; i++) {
            gi.Printf("^~^~^ DECAPSURF   corpse[%d] = %s%s\n", i,
                      gi.Surface_NumToName(edict->tiki, i), (i == headSurf) ? "   <== treated as HEAD" : "");
        }
    }

    GetTagPositionAndOrientation(headTag, &tagOr);

    // --- take the head off the body ---
    // [user 2026-08-17] Hide EVERY surface named "head", not just the first. This model carries two
    // (corpse[3] and corpse[4] in the surface dump), so nodraw-ing only headSurf left the second one
    // drawn - the body kept a visible head while the gib flew off, which is precisely the original
    // "their head is still attached" report. Same duplicate-surface trap as the gib side below.
    {
        int ci, cn = gi.TIKI_NumSurfaces(edict->tiki);
        if (cn > MAX_MODEL_SURFACES) { cn = MAX_MODEL_SURFACES; }
        for (ci = 0; ci < cn; ci++) {
            const char *cname = gi.Surface_NumToName(edict->tiki, ci);
            if (cname && !Q_stricmp(cname, "head")) {
                edict->s.surfaces[ci] |= MDL_SURFACE_NODRAW;
            }
        }
    }
    m_bCoopHeadGore = qtrue; // the face logic must not try to re-skin a head that is gone

    // --- the severed head: our own model, everything but the head hidden, never animated ---
    gib = new HeadGibObject;

    // [user 2026-08-17] The gib needs the COMPOSITE model string, not the bare path. Measured with
    // the DECAPSURF probe: the corpse's tiki has 11 surfaces including two heads, while a plain
    // setModel(model) produced only 4 - tunic, tunic_cull, pants, hand - with NO head at all, so
    // every decap correctly aborted and nothing happened.
    //
    // The reason is that the head is not part of the base .tik: it arrives through
    // `$include models/human/heads/*.tik` inside a `case headskin <name>` block, so the head
    // skelmodel is only compiled into the tiki when a headskin is actually selected. Actor::setModel
    // (actor.cpp:11302) is where the real model string gets built - "headmodel|X|headskin|Y|<path>" -
    // and a fresh entity has none of that, so its case never fires.
    //
    // Rebuild the head half of that string here. The weapon|<loadout>| part is deliberately omitted:
    // every non-head surface is nodraw'd below anyway, so pulling in the gear would only cost tiki
    // surfaces for nothing.
    {
        str gibName = model;

        if (IsSubclassOfActor()) {
            Actor *act = (Actor *)this;
            str    pre;

            if (act->m_csHeadModel != STRING_EMPTY) {
                pre += "headmodel|" + Director.GetString(act->m_csHeadModel) + "|";
            }
            if (act->m_csHeadSkin != STRING_EMPTY) {
                pre += "headskin|" + Director.GetString(act->m_csHeadSkin) + "|";
            }
            if (pre.length()) {
                gibName = pre + model;
            }
        }
        // [user 2026-08-17] Set the model the way Actor::setModel does - gi.setmodel DIRECTLY - and
        // NOT through Entity::setModel(str). That overload runs the name through CanonicalTikiName
        // (g_utils.cpp:1523), which PREPENDS "models/" to anything not already starting with it. Our
        // composite starts with "headmodel|", so it became
        // "models/headmodel|head4|headskin|X|models/human/....tik" and could never resolve - which is
        // exactly why the gib kept loading the bare 4-surface model with no head surface, and why
        // Actor::setModel bypasses that path as well.
        //
        // Skipping Entity::setModel also skips its idle-anim start and ProcessInitCommands, which is
        // what we want here: the head must never be animated or it leaves the bind pose the whole
        // no-new-art trick depends on. The bbox is set explicitly in the HeadGibObject constructor.
        gib->model = gibName;
        level.skel_index[gib->edict->s.number] = -1;
        gi.setmodel(gib->edict, gibName);
        if (pDbg->integer) {
            gi.Printf("^~^~^ DECAPSURF gib requested model=%s\n", gibName.c_str());
        }
    }
    gib->setOrigin(Vector(tagOr.origin));
    gib->setAngles(angles);
    gib->setScale(edict->s.scale);
    if (pDbg->integer) {
        gi.Printf("^~^~^ DECAPSURF gib model=%s tiki=%s surfaces=%d\n",
                  model.c_str(),
                  gib->edict->tiki ? gi.TIKI_NameForNum(gib->edict->tiki) : "(none)",
                  gib->edict->tiki ? gi.TIKI_NumSurfaces(gib->edict->tiki) : -1);
        if (gib->edict->tiki) {
            int gn = gi.TIKI_NumSurfaces(gib->edict->tiki);
            for (i = 0; i < gn && i < MAX_MODEL_SURFACES; i++) {
                gi.Printf("^~^~^ DECAPSURF   gib[%d] = %s%s\n", i,
                          gi.Surface_NumToName(gib->edict->tiki, i),
                          (i == headSurf) ? "   <== KEPT VISIBLE" : "");
            }
        }
    }

    if (gib->edict->tiki) {
        // [user 2026-08-17] Resolve the head on the GIB'S OWN tiki, by NAME. Reusing headSurf - which
        // was resolved against the CORPSE's tiki - was a real bug: the two are different composites
        // (the corpse carries its weapon case's gear surfaces, a fresh setModel does not), so the same
        // index is a different surface on each. That is why the user saw "a random set of hands
        // appearing that kinda float, not a head": index N was head on the body and hand on the gib.
        int gibHead = gi.Surface_NameToNum(gib->edict->tiki, "head");

        numsurfaces = gi.TIKI_NumSurfaces(gib->edict->tiki);
        if (numsurfaces > MAX_MODEL_SURFACES) {
            numsurfaces = MAX_MODEL_SURFACES;
        }
        if (gibHead < 0 || gibHead >= numsurfaces) {
            // no head surface on this composite - a headless gib would just be an invisible prop
            // tumbling around, which is worse than no decap at all. Undo and bail.
            gib->PostEvent(EV_Remove, 0);
            {
                int ci, cn = gi.TIKI_NumSurfaces(edict->tiki);
                if (cn > MAX_MODEL_SURFACES) { cn = MAX_MODEL_SURFACES; }
                for (ci = 0; ci < cn; ci++) {
                    const char *cname = gi.Surface_NumToName(edict->tiki, ci);
                    if (cname && !Q_stricmp(cname, "head")) {
                        edict->s.surfaces[ci] &= ~MDL_SURFACE_NODRAW;
                    }
                }
            }
            m_bCoopHeadGore = qfalse;
            // [user 2026-08-17] NOT gated on coop_goreDebug any more. With the probe off, this abort
            // was silent - the user set coop_decapChance 100, took eight shotgun kills, saw no heads
            // come off, and there was nothing in the log to say why. A decap that refuses to fire is
            // a defect worth reporting. Deduped per model so it cannot become spam.
            {
                static str sLastWarned;
                if (sLastWarned != model) {
                    sLastWarned = model;
                    gi.Printf("^~^~^ DECAP unavailable for %s - the gib composite has no head surface\n",
                              model.c_str());
                }
            }
            if (bForced) {
                // [user 2026-09-03] the dedupe above can swallow this one; a FORCED failure never is.
                gi.Printf("^~^~^ DECAPFORCE FAILED ent=%d model=%s - gib composite has no head surface\n",
                          entnum, model.c_str());
            }
            return;
        }
        // [user 2026-08-17] Keep EVERY surface named "head", not just the first index. The corpse
        // surface dump showed this model carries TWO of them - corpse[3] = head and corpse[4] = head
        // (the same shape as tunic / tunic_cull). Surface_NameToNum returns the FIRST match, so
        // nodraw-ing "everything except gibHead" hid the second one - and if the visible geometry is
        // that second surface, the severed head renders as nothing at all. Which is exactly the
        // reported "no decap" with no error: it fired, and produced an invisible head.
        nHeadSurfs = 0;
        for (i = 0; i < numsurfaces; i++) {
            const char *sname = gi.Surface_NumToName(gib->edict->tiki, i);
            if (sname && !Q_stricmp(sname, "head")) {
                nHeadSurfs++;
                // carry the disfigured face onto every head surface
                gib->edict->s.surfaces[i] =
                    (gib->edict->s.surfaces[i] & ~(MDL_SURFACE_SKINOFFSET_BIT0 | MDL_SURFACE_SKINOFFSET_BIT1)) | 3;
            } else {
                gib->edict->s.surfaces[i] |= MDL_SURFACE_NODRAW;
            }
        }

    }
    // [user 2026-08-17] PUT THE COLLISION BOX ON THE HEAD, not on the entity origin.
    //
    // Symptoms were "it clips thru the ground" and "other times it floats in the air" - opposite
    // complaints with ONE cause. The gib draws the whole body in bind pose with only the head
    // visible, so the head MESH sits roughly 60 units above the entity ORIGIN. The collision box was
    // at the origin, so physics settled the origin on the floor and the visible head hung in the air
    // above it - or on a slope/ledge the reverse, with the head buried. Making the box bigger could
    // never fix that, because the box and the thing you can see were in different places.
    //
    // mins/maxs are relative to the origin, so the box can simply be MOVED onto the head: measure
    // where the head bone actually renders (that offset IS the bind-pose displacement), wrap the box
    // around it, and shift the spawn origin back by the same amount so the visible head starts
    // exactly where the real one was. Physics then moves the origin while the box tracks the head,
    // and the head lands on the ground like an object instead of a puppet on an invisible string.
    {
        int gibHeadTag = gib->edict->tiki ? gi.Tag_NumForName(gib->edict->tiki, "Bip01 Head") : -1;
        if (gibHeadTag >= 0) {
            orientation_t gibOr;
            Vector        headOfs;
            float         r;

            gib->GetTagPositionAndOrientation(gibHeadTag, &gibOr);
            headOfs = Vector(gibOr.origin) - gib->origin; // bind-pose head offset

            r = 6.0f;
            gib->setSize(headOfs + Vector(-r, -r, -r), headOfs + Vector(r, r, r));

            // start the VISIBLE head where the corpse's head actually was
            gib->setOrigin(Vector(tagOr.origin) - headOfs);

            // hand the offset to the settle think, which lands the head without trusting the box
            gib->m_vCoopHeadOfs = headOfs;
            sCoopLastHeadOfs    = headOfs;
        }
    }

    // [user 2026-08-17] DECAP HELMET. "the helmet stays over where the enemies head used to be, so
    // that should maybe come off too separately." It does now - and via the engine's OWN helmet pop
    // (EV_Sentient_PopHelmet), which already hides the helmet surfaces and throws a real HelmetObject
    // with its own physics and landing clatter. Reusing it means the helmet behaves exactly as it
    // does when shot off, instead of a second bespoke prop that could drift out of step with it.
    if (WearingHelmet()) {
        ProcessEvent(EV_Sentient_PopHelmet);
    } else {
        //
        // [user 2026-08-17] "helmets didnt come off". EV_Sentient_PopHelmet only does anything for
        // a model that actually REGISTERED a helmet via sethelmet - WearingHelmet() tests
        // m_sHelmetSurface1, which is empty otherwise. Plenty of models carry their helmet as
        // ordinary geometry (an "outside"/"hat"/"camocover" surface) and never register it, so the
        // pop was a no-op and the helmet stayed hanging where the head had been.
        //
        // For those, hide the headgear surfaces directly. Names are the ones the retail sethelmet
        // calls use across the trilogy - us_helmet, outside/inside (German steel), hat (caps),
        // creasecap, camocover - matched exactly, so nothing else can be caught by accident.
        //
        static const char *headgear[] = {"outside", "inside",  "us_helmet", "hat",
                                         "creasecap", "camocover", "helmet"};
        int                ns = gi.TIKI_NumSurfaces(edict->tiki);
        int                si, gi_;

        if (ns > MAX_MODEL_SURFACES) {
            ns = MAX_MODEL_SURFACES;
        }
        for (si = 0; si < ns; si++) {
            const char *sn = gi.Surface_NumToName(edict->tiki, si);
            if (!sn || !*sn) {
                continue;
            }
            for (gi_ = 0; gi_ < (int)(sizeof(headgear) / sizeof(headgear[0])); gi_++) {
                if (!Q_stricmp(sn, headgear[gi_])) {
                    edict->s.surfaces[si] |= MDL_SURFACE_NODRAW;
                    break;
                }
            }
        }
    }

    // [user 2026-08-17] blood from the severed neck END of the flying head - the same drip FX the
    // corpse bleed-out uses, so a decapitated head trails the mod's blood rather than inventing a
    // second look. Attached to the GIB at its own neck bone (the gib carries the full bind-pose
    // skeleton, so the tag exists), and children are removed with their parent, so it can never
    // outlive the head.
    {
        int gibNeck = gib->edict->tiki ? gi.Tag_NumForName(gib->edict->tiki, "Bip01 Neck") : -1;
        if (gibNeck >= 0) {
            Animate *hdrip = new Animate;
            hdrip->setModel("models/fx/coop_blooddrip.tik");
            hdrip->setSolidType(SOLID_NOT);
            if (!hdrip->attach(gib->entnum, gibNeck, qfalse, Vector(0, 0, 0))) {
                delete hdrip; // parent's child table full - never leave it untracked
            }
        }
    }

    gib->velocity   = velocity + Vector(G_CRandom(90.0f), G_CRandom(90.0f), 130.0f + G_Random(90.0f));
    // [user 2026-08-17] Heavier tumble (option 3). A head that turns slowly presents a clean,
    // recognisable profile for whole seconds at a time; spinning it hard means the silhouette is
    // never still long enough to read as an intact head.
    gib->avelocity  = Vector(G_CRandom(1400.0f), G_CRandom(1400.0f), G_CRandom(1400.0f));
    // [user 2026-08-17] DECAP GORE PROPS (option 1) - break the SILHOUETTE.
    //
    // The engine cannot deform a mesh from the game module: entityState scale is a single float
    // (q_shared.h:2198) so there is no per-axis squash, no morph API is exposed in g_public.h at
    // all, and bone controllers only ROTATE a bone. Real disfigurement would need re-authored
    // geometry. What IS available is the wound-prop trick already used on bodies: hang a few
    // crossed-quad gore meshes off the head's own bones so the outline is ragged and lumpy instead
    // of a clean sphere. Combined with the gore skin and the spin, it reads as a ruined lump.
    //
    // Cost is bounded and small: at most 3 props, they are children of the head so they are freed
    // with it, and a failed attach is deleted rather than left dangling.
    {
        static cvar_t *pProps = NULL;
        const char    *bones[3] = {"Bip01 Head", "Bip01 Neck", "Bip01 Head"};
        int            want, k;

        if (!pProps) {
            pProps = gi.Cvar_Get("coop_decapGoreProps", "3", CVAR_ARCHIVE);
        }
        want = pProps->integer;
        if (want < 0) { want = 0; } else if (want > 3) { want = 3; }

        for (k = 0; k < want; k++) {
            int btag = gib->edict->tiki ? gi.Tag_NumForName(gib->edict->tiki, bones[k]) : -1;
            if (btag < 0) {
                continue;
            }
            Animate *chunk = new Animate;
            chunk->setModel("models/fx/coop_wound1.tik");
            chunk->setSolidType(SOLID_NOT);
            chunk->setScale(1.6f + G_Random(1.1f)); // varied so the three do not read as copies
            if (!chunk->attach(gib->entnum, btag, qfalse,
                               Vector(G_CRandom(3.5f), G_CRandom(3.5f), G_CRandom(3.5f)))) {
                delete chunk; // child table full - never leave it untracked
            }
        }
    }

    CoopDecapRegisterHead(gib); // bounded by count - see the ring above

    // --- neck cap: a FREE tracked slot or nothing at all ---
    neckTag = gi.Tag_NumForName(edict->tiki, "Bip01 Neck");
    if (neckTag >= 0) {
        slot = -1;
        for (i = 0; i < COOP_GORE_MAX_WOUNDPROPS; i++) {
            if (!m_pCoopWoundProp[i]) {
                slot = i;
                break;
            }
        }
        if (slot >= 0) {
            cap = new Animate;
            cap->setModel("models/fx/coop_stump_neck.tik");
            cap->setSolidType(SOLID_NOT);
            cap->setScale(1.0f);
            if (!cap->attach(entnum, neckTag, qfalse, Vector(0, 0, 0))) {
                delete cap; // child table full - never leave it untracked
            } else {
                m_pCoopWoundProp[slot] = cap;
            }
        }
    }

    // [user 2026-08-17] UNGATED, rate-limited. The success line used to sit behind coop_goreDebug,
    // so a run with the probe off could not distinguish "fired and looked wrong" from "bailed
    // silently" - which is exactly the hole the user fell into twice. 12 lines a session is nothing.
    {
        static int sTold = 0;
        if (sTold < 12) {
            sTold++;
            gi.Printf("^~^~^ DECAPTRY fired ent=%d mod=%d headsurfs=%d gibsurfs=%d headofs=(%.1f %.1f %.1f) model=%s\n",
                      entnum, meansofdeath, nHeadSurfs, numsurfaces,
                      sCoopLastHeadOfs[0], sCoopLastHeadOfs[1], sCoopLastHeadOfs[2], model.c_str());
        }
    }
    if (pDbg->integer) {
        gi.Printf("^~^~^ DECAP ent=%d mod=%d frame=%d/%d model=%s\n",
                  entnum, meansofdeath, sBudgetCount,
                  pBudget->integer > 0 ? pBudget->integer : 3, model.c_str());
    }
}

// HZM coop - gore tier 1e: the script-side mark ("gore_gibmark"). Scripted blasts that apply damage
// without an explosive MOD (bare `hurt`, MOD_CRUSH) call this on their victims just before the damage;
// dying inside the window (default 2s) counts as an explosion death. Survivors' marks expire harmlessly.
void Sentient::EventCoopBlastShield(Event *ev)
{
    m_bCoopBlastShield = (ev->NumArgs() > 0) ? (ev->GetInteger(1) != 0) : qtrue;
}

/*
=====================================================================================================
HZM coop [gore phase A, user 2026-10-05] ARTERY SPURTS - "artery hits spurt realistically" (pulsing jets
from neck / thigh / upper-arm hits, synced to a heartbeat, weakening over seconds, blood where the arcs
land) and "artery hits cause REAL bleed-out: a surviving artery-hit soldier bleeds out over several seconds".

An extension of the shipped gore stack, built from its proven parts:
 - WHERE: the tier-3 wound prop's bone + entry-point maths (gi.CM_GetHitLocationInfo, the bug-735 standoff,
   the bug-2191 use_angles attach), so the jet sits on the skin where the round went in and rides the bone -
   ragdoll included (Hook B serves tags from the override).
 - WHAT: models/fx/coop_artery.tik, generated by docs/proposals/gore_2026-10-05/tools/gen_artery.py. Each
   looping anim is one heartbeat; its streaks carry collision + dietouch + bouncedecal coop_bloodsplat - the
   coop_blooddrip.tik recipe - so every arc leaves a mark where it lands, client-side, with no traffic per beat.
   ONE HEARTBEAT = ONE ANIM FLIP: every beat this code flips the jet between two identical anims and the
   tik's `enter` commands spawn the surge - the retail fx recipe (barrel_*_destroyed.tik). Frame-numbered
   commands on a looping anim did NOT fire on this server-spawned entity (first proof run, 2026-10-06), so
   none are used. One small entityState delta per beat (the anim index). The jet's side (bone-local
   +Y/-Y/+Z/-Z, Bip01 bones run along +X) comes from where the bullet came in.
 - KILL: no damage ticks (they would flash a hit marker every beat and replay pain anims). The bleed-out is
   ONE lethal hit at the end of coop_arteryBleedTime, credited to the shooter, location GENERAL (so it can
   never read as a headshot) - the same 150000 overkill aihandler.scr uses, so every death hook runs. The death
   ANIMATION is named through self.deathanim from the wound's location (m_iCoopArteryLoc), because killed.scr
   plays a GENERAL kill as a grenade death.
 - WHO: enemy actors only. Never players (bug-792, kept for the new effects by the user 2026-10-05), never
   allied AI (escorts and mission NPCs must not bleed out), never bosses (RF_COOP_BOSS - an officer wave
   must not end on a lucky neck graze). The per-frame start budget and the world-wide jet ceiling are the
   bug-856 lesson: per-hit spawns are a server-load multiplier on count-scaled hordes.
=====================================================================================================
*/
#define COOP_ARTERY_SLOTS 8 // hard ceiling of concurrent jets; coop_arteryMax picks the live cap under it
static SafePtr<Entity> s_coopArterySlots[COOP_ARTERY_SLOTS];

enum {
    COOP_ART_NONE = 0,
    COOP_ART_STRONG,
    COOP_ART_MID,
    COOP_ART_WEAK,
    COOP_ART_BLEEDOUT,
    COOP_ART_END
};

// [gore109 ally parity, user 2026-12-19 "allies should have the same gibbing potential and gore potential"] the ONLY bodies
// the living gore (living limb cuts, the artery and its bleed-out) passes over: a mission NPC that must not die
// (nodamage, god mode, the bug-1586 blastshield opt-in) and a German RF_COOP_BOSS (an officer wave's boss or a prisoner -
// allied paratroopers carry the flag too, for their star icon, and get everything). Team is not a reason. Dead, every
// one of them takes the corpse gore like anyone.
bool Sentient::CoopGoreKeepsAlive(void)
{
    const char *why = CoopGoreKeepsAliveWhy();
    if (why) {
        static int   s_lastEnt = -1;
        static float s_lastT   = -1;
        cvar_t      *pDbg      = gi.Cvar_Get("coop_goreDebug", "0", 0);
        if (pDbg->integer && (s_lastEnt != entnum || level.time - s_lastT > 2.0f)) {
            s_lastEnt = entnum;
            s_lastT   = level.time;
            gi.Printf("^~^~^ GOREPROTECT keep ent=%d team=%d tn=%s why=%s hp=%.0f\n", entnum, m_Team, TargetName().c_str(), why,
                      health);
        }
        return true;
    }
    return false;
}

const char *Sentient::CoopGoreKeepsAliveWhy(void)
{
    if (takedamage == DAMAGE_NO) {
        return "nodamage";
    }
    if (flags & FL_GODMODE) {
        return "god";
    }
    if (m_bCoopBlastShield) {
        return "blastshield";
    }
    // [user 2026-12-19 "protect allies that can't die already"] a health loop holding him up (m1l1's killable: 30000 when
    // under 5000; allysquad's convention: over 100000 = intentionally invulnerable). The German 5000 sponge stays under it.
    if (health > 100000.0f || (m_Team == TEAM_AMERICAN && health >= 20000.0f)) {
        return "healthloop";
    }
    {
        // coop_mod/goreprotect.scr marks the rest (the managed squad, killable 0, scene actors, the allies whose death
        // fails the mission, a map's own mark)
        ScriptVariable *pv = Vars()->GetVariable("coop_goreprotect");
        if (pv && pv->GetType() != VARIABLE_NONE && pv->intValue() == 1) {
            return "scriptmark";
        }
    }
    return ((edict->s.renderfx & RF_COOP_BOSS) && m_Team == TEAM_GERMAN) ? "germanboss" : NULL;
}

void Sentient::CoopGoreTryArtery(int location, int meansofdeath, const Vector &position, Entity *attacker)
{
    static cvar_t *pOn = NULL, *pChance = NULL, *pMax = NULL, *pDbg = NULL;
    static float   sBudgetTime  = -1.0f;
    static int     sBudgetCount = 0;
    const char    *tagname;
    float          locRadius, chance;
    vec3_t         locOffset;
    int            tagnum, i, slot, active, maxJets, dir;
    Vector         attachOfs, fromCenter;
    Animate       *jet;

    if (!pOn) {
        pOn     = gi.Cvar_Get("coop_artery", "1", CVAR_ARCHIVE);
        pChance = gi.Cvar_Get("coop_arteryChance", "25", CVAR_ARCHIVE);
        pMax    = gi.Cvar_Get("coop_arteryMax", "4", CVAR_ARCHIVE);
        pDbg    = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }
    if (!com_blood->integer || !pOn->integer || !edict->tiki) {
        return;
    }
    if (m_pCoopArtery || m_iCoopArteryStage != COOP_ART_NONE) {
        return; // one open artery per body
    }
    if (IsSubclassOfPlayer() || !IsSubclassOfActor() || CoopGoreKeepsAlive()) {
        return; // AI of either side; not a mission NPC or a German boss (was: Germans only, never any RF_COOP_BOSS)
    }
    if (meansofdeath != MOD_BULLET && meansofdeath != MOD_FAST_BULLET && meansofdeath != MOD_SHOTGUN) {
        return;
    }
    if (!attacker || attacker == this) {
        return;
    }
    if (!GetBloodSplatName().length()) {
        return; // non-flesh
    }
    switch (location) {
    case HITLOC_NECK:
        chance = pChance->value * 2.0f; // carotid / jugular - the classic
        break;
    case HITLOC_R_LEG_UPPER:
    case HITLOC_L_LEG_UPPER:
        chance = pChance->value; // femoral
        break;
    case HITLOC_R_ARM_UPPER:
    case HITLOC_L_ARM_UPPER:
        chance = pChance->value * 0.6f; // brachial - a smaller target
        break;
    default:
        return;
    }
    if (chance <= 0.0f || G_Random(100.0f) >= chance) {
        return;
    }
    if (sBudgetTime != level.time) {
        sBudgetTime  = level.time;
        sBudgetCount = 0;
    }
    if (sBudgetCount >= 2) {
        return; // a shotgun blast or an MG burst into a crowd opens at most two per server frame
    }
    maxJets = pMax->integer;
    if (maxJets < 1) {
        maxJets = 1;
    } else if (maxJets > COOP_ARTERY_SLOTS) {
        maxJets = COOP_ARTERY_SLOTS;
    }
    slot   = -1;
    active = 0;
    for (i = 0; i < COOP_ARTERY_SLOTS; i++) {
        if (s_coopArterySlots[i]) {
            active++;
        } else if (slot < 0) {
            slot = i;
        }
    }
    if (slot < 0 || active >= maxJets) {
        return;
    }

    tagname = gi.CM_GetHitLocationInfo(location, &locRadius, locOffset);
    if (!tagname || !*tagname) {
        return;
    }
    tagnum = gi.Tag_NumForName(edict->tiki, tagname);
    if (tagnum < 0) {
        return; // not a biped rig
    }

    // the entry point in the tag's frame, on the skin (CoopGoreTryWoundProp's bug-735 / bug-2191 maths)
    attachOfs  = Vector(locOffset);
    fromCenter = vec_zero;
    if (position != vec_zero) {
        orientation_t tagOr;
        Vector        local;
        float         len;

        GetTagPositionAndOrientation(tagnum, &tagOr);
        Vector delta = position - Vector(tagOr.origin);
        local.x      = DotProduct(delta, tagOr.axis[0]);
        local.y      = DotProduct(delta, tagOr.axis[1]);
        local.z      = DotProduct(delta, tagOr.axis[2]);
        fromCenter   = local - Vector(locOffset);
        len          = fromCenter.length();
        if (len > 0.25f && len < locRadius * 6.0f) {
            float standoff = (len > locRadius) ? len : locRadius;
            fromCenter *= standoff / len;
            attachOfs = Vector(locOffset) + fromCenter;
        } else {
            fromCenter = vec_zero;
        }
    }
    // the jet leaves through the side the round came in on
    if (fromCenter == vec_zero) {
        dir = (int)G_Random(4.0f) & 3;
    } else if (fabs(fromCenter.y) >= fabs(fromCenter.z)) {
        dir = (fromCenter.y >= 0) ? 0 : 1;
    } else {
        dir = (fromCenter.z >= 0) ? 2 : 3;
    }

    jet = new Animate;
    jet->setModel("models/fx/coop_artery.tik");
    jet->setSolidType(SOLID_NOT);
    if (!jet->attach(entnum, tagnum, qtrue, attachOfs)) {
        delete jet;
        return; // child table full - skip, pure cosmetics until the bleed-out, which then never starts
    }

    sBudgetCount++;
    s_coopArterySlots[slot] = jet;
    m_pCoopArtery           = jet;
    m_pCoopArteryAttacker   = attacker;
    m_iCoopArteryMod        = meansofdeath;
    m_iCoopArteryLoc        = location;
    m_iCoopArteryTeam       = m_Team;
    m_iCoopArteryDir        = dir;
    m_bCoopArteryDying      = (health <= 0) ? qtrue : qfalse; // the opening hit was also the killing blow

    // HZM coop [v1.10.62, user 2026-11-03] "Go with E and make sure they make the leaking sound we already have when they are
    // bleeding out". The artery-hit IMPACT (a wet spurt into the start of the leak, coop_artery_hit) plays once from the body, on
    // top of the shooter's normal hit confirm; and the existing blood-leak loop (coop_bloodleak) rides the jet, so it runs the
    // whole bleed-out and stops by itself when the jet is removed (CoopArteryStop).
    Sound("coop_artery_hit", CHAN_AUTO);
    jet->LoopSound("coop_bloodleak");

    if (pDbg->integer) {
        gi.Printf(
            "^~^~^ ARTERY start ent=%d loc=%d tag=%s dir=%d dying=%d ofs=(%.1f %.1f %.1f) t=%.2f\n",
            entnum,
            location,
            tagname,
            dir,
            m_bCoopArteryDying ? 1 : 0,
            attachOfs.x,
            attachOfs.y,
            attachOfs.z,
            level.time
        );
    }
    CoopArteryEnterStage(m_bCoopArteryDying ? COOP_ART_MID : COOP_ART_STRONG);
}

void Sentient::CoopArteryEnterStage(int stage)
{
    static cvar_t *pTime = NULL, *pDbg = NULL;
    float          T, hold = 0.0f;
    int            next    = COOP_ART_END;
    qboolean       bKills;

    if (!pTime) {
        pTime = gi.Cvar_Get("coop_arteryBleedTime", "8", CVAR_ARCHIVE);
        pDbg  = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }
    if (!m_pCoopArtery) {
        m_iCoopArteryStage = COOP_ART_NONE; // the jet went with its body (body queue, map change)
        return;
    }
    bKills = (pTime->value > 0.0f) ? qtrue : qfalse;
    T      = bKills ? pTime->value : 8.0f;
    if (m_bCoopArteryScripted) {
        bKills = qfalse;            // HZM coop [dismember C1] the dying script kills (credited); the jet only bleeds
        T      = m_fCoopLimbBleedT; // ...and on the script's clock, so the spurts weaken as he goes
    }
    if (T < 3.0f) {
        T = 3.0f;
    } else if (T > 30.0f) {
        T = 30.0f;
    }
    m_iCoopArteryStage = stage;
    if (pDbg->integer) {
        gi.Printf(
            "^~^~^ ARTERY stage ent=%d stage=%d dying=%d t=%.2f\n", entnum, stage, m_bCoopArteryDying ? 1 : 0, level.time
        );
    }

    switch (stage) {
    case COOP_ART_STRONG:
    case COOP_ART_MID:
    case COOP_ART_WEAK:
        if (m_bCoopArteryDying) {
            next = (stage == COOP_ART_WEAK) ? COOP_ART_END : COOP_ART_WEAK;
            hold = (stage == COOP_ART_WEAK) ? 2.2f : 1.4f; // a few weakening pumps after the heart stops
        } else if (stage == COOP_ART_STRONG) {
            next = COOP_ART_MID;
            hold = T * 0.4f;
        } else if (stage == COOP_ART_MID) {
            next = COOP_ART_WEAK;
            hold = T * 0.35f;
        } else {
            next = bKills ? COOP_ART_BLEEDOUT : COOP_ART_END;
            hold = T * 0.25f;
        }
        m_iCoopArteryNext     = next;
        m_fCoopArteryStageEnd = level.time + hold;
        m_iCoopArteryGen++; // a new beat chain - orphans the old one (a death mid-stage re-enters here)
        CoopArteryPulse();
        return;

    case COOP_ART_BLEEDOUT:
        if (!IsDead() && health > 0 && (CoopGoreKeepsAlive() || m_Team != m_iCoopArteryTeam)) {
            CoopArteryStop(); // surrendered / recruited between the last beat and now (see CoopArteryPulse)
            return;
        }
        if (!IsDead() && health > 0) {
            Entity *atk = m_pCoopArteryAttacker;
            if (!atk) {
                atk = world; // the shooter left - the world takes the kill
            }
            if (pDbg->integer) {
                gi.Printf("^~^~^ ARTERY bleedout ent=%d attacker=%d t=%.2f\n", entnum, atk->entnum, level.time);
            }
            // [2026-10-11] THE DEATH IS THE WOUND'S OWN, CHOSEN HERE. The kill stays at HITLOC_GENERAL so it can never
            // read as a headshot - a NECK kill does (headshot cue to the shooter, face gore, brain chunks, an eyeball:
            // seen when this was briefly dealt at the wound's location). But anim/killed.scr reads GENERAL as
            // "explosive death" and, over 75 damage, plays death_grenade and pops the helmet: the bled-out soldier
            // was thrown through the air (close-up runs nw/n4). killed.scr plays self.deathanim before it looks at
            // the location, so the animation is named here - unless the map already gave him one.
            ScriptVariable *pAnim = Vars()->GetVariable("deathanim");
            qboolean        bOwn  = qfalse;

            if (!pAnim || pAnim->GetType() == VARIABLE_NONE) {
                const char *anim;

                switch (m_iCoopArteryLoc) {
                case HITLOC_NECK:
                    anim = (G_Random(1.0f) < 0.5f) ? "death_choke" : "death_frontchoke";
                    break;
                case HITLOC_R_LEG_UPPER:
                case HITLOC_L_LEG_UPPER:
                    anim = (G_Random(1.0f) < 0.5f) ? "death_fall_to_knees" : "death_collapse";
                    break;
                default:
                    anim = "death_collapse";
                    break;
                }
                Vars()->SetVariable("deathanim", anim);
                bOwn = qtrue;
            }
            Damage(
                world,
                atk,
                150000.0f,
                centroid,
                vec_zero,
                vec_zero,
                0,
                DAMAGE_NO_ARMOR | DAMAGE_NO_KNOCKBACK,
                m_iCoopArteryMod,
                HITLOC_GENERAL
            );
            if (bOwn && !IsDead() && health > 0) {
                pAnim = Vars()->GetVariable("deathanim"); // immortal: do not leave our animation on him
                if (pAnim) {
                    pAnim->Clear();
                }
            }
        }
        // the kill re-entered through CoopArteryOnDeath (-> weak beats). Still alive (immortal)? close it.
        if (m_iCoopArteryStage == COOP_ART_BLEEDOUT) {
            CoopArteryStop();
        }
        return;

    default:
        CoopArteryStop();
        return;
    }

}

void Sentient::CoopArteryPulse(void)
{
    // seconds per beat by stage (strong / mid / weak): racing at first, slowing as the pressure goes
    static const float kBeat[4] = {0.6f, 0.55f, 0.62f, 0.75f};
    Event             *ev;

    if (!m_pCoopArtery || m_iCoopArteryStage < COOP_ART_STRONG || m_iCoopArteryStage > COOP_ART_WEAK) {
        return;
    }
    // [2026-10-12] A soldier who SURRENDERS or is RECRUITED after the hit is no longer a target: the artery closes
    // and he does not bleed out. Without this the 150000 bleed-out hit killed a prisoner - or an ally, a recruited
    // man is on the allied team - and credited the kill to the player. Surrender sets +coopboss on him (officer.scr,
    // the overhead star) and it stays through conversion (surrender.scr), which then also changes his team.
    if (!IsDead() && health > 0 && (CoopGoreKeepsAlive() || m_Team != m_iCoopArteryTeam)) {
        cvar_t *pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0);
        if (pDbg->integer) {
            gi.Printf("^~^~^ ARTERY closed ent=%d reason=%s t=%.2f\n", entnum,
                      (m_Team != m_iCoopArteryTeam) ? "recruited" : "protected", level.time);
        }
        CoopArteryStop();
        return;
    }
    m_iCoopArteryFlip ^= 1;
    ((Animate *)m_pCoopArtery.Pointer())
        ->NewAnim(va("pulse%d_%d%c", m_iCoopArteryStage, m_iCoopArteryDir, m_iCoopArteryFlip ? 'a' : 'b'));
    ev = new Event(EV_Sentient_CoopArteryBeat);
    ev->AddInteger(m_iCoopArteryGen);
    PostEvent(ev, kBeat[m_iCoopArteryStage]);
}

void Sentient::CoopArteryOnDeath(void)
{
    if (!m_pCoopArtery || m_bCoopArteryDying) {
        return;
    }
    m_bCoopArteryDying = qtrue;
    CoopArteryEnterStage(COOP_ART_WEAK);
}

void Sentient::CoopArteryStop(void)
{
    m_bCoopArteryScripted = qfalse;
    m_iCoopArteryGen++; // orphan any queued beat
    m_iCoopArteryStage = COOP_ART_NONE;
    m_bCoopArteryDying = qfalse;
    if (m_pCoopArtery) {
        m_pCoopArtery->PostEvent(EV_Remove, 0);
        m_pCoopArtery = NULL;
    }
}

/*
=====================================================================================================
HZM coop [dismember C1, user 2026-12-15] LIMB CUTS - docs/proposals/dismember_2026-12-15/REPORT.md
("User rule: what removes a limb", "Decisions"). The renderer does the cut (renderercommon/hzm_limb_core.inl)
from one networked byte, s.surfaces[31]: no new entity, no protocol change, late joiners and demos see it.
  bit0 R shoulder  bit1 R elbow  bit2 L shoulder  bit3 L elbow  bit4 R hip  bit5 R knee  bit6 L hip  bit7 L knee
The largest human TIKI has 25 surfaces, so slot 31 never names a real surface on a character.

WHAT CUTS (the weapon rule table): by means of death, never by weapon name, so new weapons fall into a class.
  - explosions (grenade, rocket, mortar, artillery, satchel, AA, mine): by the distance from the blast to each
    joint - a close blast takes the whole limb at the shoulder / hip, a further one at the elbow / knee.
  - shotgun: close only; pellets fill the hit joint's pool fast (x4 at <= 96u, nothing past 320u); upper-limb
    hits past 64u tear at the knee / elbow, not the hip / shoulder.
  - bullets: never from one round. A per-joint pool, decaying at coop_limbDecay/s, cuts at coop_limbPool:
    concentrated fire (a magazine into one arm, an MG burst) can; scattered fire cannot.
  - knife, bash, fire, falls: never (not listed below).
Corpses feed the same pools (CoopGoreCorpseDamage), so a body under sustained fire can lose a limb.

WHO: never players (pending the user's call), never bosses alive, never a model past 30 surfaces. A LIVING cut
is enemies only (allies must not crawl around mission scenes); any body can be cut as a corpse.

A LIVING cut puts him in the DYING state (coop_mod/dismember.scr::dying): he drops, writhes, screams and bleeds
out over m_fCoopLimbBleedT, the kill credited to whoever cut him. The stump spurts: the gore-phase-A artery jet,
attached at the cut bone and aimed along it, on the script's clock (m_bCoopArteryScripted - it never kills).
=====================================================================================================
*/
// CUT BITS (int, 12): 0 R shoulder 1 R elbow 2 L shoulder 3 L elbow 4 R hip 5 R knee 6 L hip 7 L knee  -> s.surfaces[31]
//                     8 R wrist 9 L wrist 10 R ankle 11 L ankle                                    -> s.surfaces[30] bits 4-7
// (s.surfaces[30] bit 1 = the DYING cue; bit 0 = a C2 flying piece, never set on a body - bug dismember-28.) Side s = 0 R arm, 1 L arm, 2 R leg,
// 3 L leg: proximal 2s, distal 2s+1, tip 8+s.
#define COOP_LIMB_CUTS 12
// [dismember C3] the WAIST split is cut 12: not one of the 12 limb cuts the loops walk (it is never rolled by the limb
// rules, never pooled, never a living cut), but it shares the tables so a stump, a drip and a piece find their joint.
// Body bit: s.surfaces[30] bit 2 (0x04; on a body that bit is free - it means "next joint gone" only on a KEEP piece).
#define COOP_LIMB_WAIST     12
#define COOP_LIMB_WAISTBIT  0x1000
// [C3 decap, user 2026-12-18 "make the heads look disfigured when they come off"] THE NECK is cut 13: Bip01 Head and
// everything on it (helmet, cap, eyes), split where the neck's weights cross from Bip01 Neck to Bip01 Head. Like the
// waist it is never rolled by the limb rules; CoopGoreTryDecapitate takes the head this way at Full gore.
// Body bit: s.surfaces[30] bit 3 (0x08; free on a body - it means "hand / foot gone" only on a KEEP piece).
#define COOP_LIMB_NECK      13
// COOP_LIMB_NECKBIT 0x2000: defined above CoopGoreTryDecapitate, which comes first in this file
#define COOP_LIMB_UPPERBITS (1 | 2 | 4 | 8 | 256 | 512) // the arms and hands: they go with the torso
static const char *const s_coopLimbRoot[COOP_LIMB_CUTS + 2] = {
    "Bip01 R UpperArm", "Bip01 R Forearm", "Bip01 L UpperArm", "Bip01 L Forearm", "Bip01 R Thigh", "Bip01 R Calf",
    "Bip01 L Thigh",    "Bip01 L Calf",    "Bip01 R Hand",     "Bip01 L Hand",    "Bip01 R Foot",  "Bip01 L Foot",
    "Bip01 Spine1", // (not Bip01 Spine: the thighs hang off it in these rigs)
    "Bip01 Head"};   // [C3 decap] the neck
static const int s_coopLimbLoc[COOP_LIMB_CUTS] = {
    HITLOC_R_ARM_UPPER, HITLOC_R_ARM_LOWER, HITLOC_L_ARM_UPPER, HITLOC_L_ARM_LOWER, HITLOC_R_LEG_UPPER, HITLOC_R_LEG_LOWER,
    HITLOC_L_LEG_UPPER, HITLOC_L_LEG_LOWER, HITLOC_R_HAND,      HITLOC_L_HAND,      HITLOC_R_FOOT,      HITLOC_L_FOOT};
// a cut also removes everything below it
static const int s_coopLimbCovers[COOP_LIMB_CUTS] = {
    1 | 2 | 256, 2 | 256, 4 | 8 | 512, 8 | 512, 16 | 32 | 1024, 32 | 1024, 64 | 128 | 2048, 128 | 2048, 256, 512, 1024, 2048};
// tag-name pieces riding each cut (weapon tags hang off the hand bones)
static const char *const s_coopLimbTags[COOP_LIMB_CUTS + 2][8] = {
    {" r upperarm", " r forearm", " r hand", " r finger", "relbow", "rwrist", "weapon_right", NULL},
    {" r forearm", " r hand", " r finger", "rwrist", "weapon_right", NULL},
    {" l upperarm", " l forearm", " l hand", " l finger", "lelbow", "lwrist", "weapon_left", NULL},
    {" l forearm", " l hand", " l finger", "lwrist", "weapon_left", NULL},
    {" r thigh", " r calf", " r foot", " r toe", "rknee", "rankle", NULL},
    {" r calf", " r foot", " r toe", "rankle", NULL},
    {" l thigh", " l calf", " l foot", " l toe", "lknee", "lankle", NULL},
    {" l calf", " l foot", " l toe", "lankle", NULL},
    {" r hand", " r finger", "rwrist", "weapon_right", NULL},
    {" l hand", " l finger", "lwrist", "weapon_left", NULL},
    {" r foot", " r toe", "rankle", NULL},
    {" l foot", " l toe", "lankle", NULL},
    // the waist: everything over the pelvis (the arm and hand cuts' tags are added by CoopLimbTagInCut)
    {" spine1", " spine2", " neck", " head", "clavicle", "helmet", "eyes", NULL},
    // [C3 decap] the neck: the head and what rides it
    {" head", "helmet", "eyes", NULL},
};

// The blast in progress (weaputils.cpp RadiusDamage / CoopShrapFragment set these around each victim's Damage(),
// saving and restoring the previous values - a pain script can blow a barrel inside a blast). ctx 1 = a radius blast
// centred on g_vCoopBlastOrigin; 2 = a shrapnel fragment (location-based, fills the pools like a bullet).
int    g_iCoopBlastCtx = 0;
vec3_t g_vCoopBlastOrigin;

static int CoopLimbIndexForLoc(int loc)
{
    switch (loc) {
    case HITLOC_R_ARM_UPPER:
        return 0;
    case HITLOC_R_ARM_LOWER:
        return 1;
    case HITLOC_L_ARM_UPPER:
        return 2;
    case HITLOC_L_ARM_LOWER:
        return 3;
    case HITLOC_R_LEG_UPPER:
        return 4;
    case HITLOC_R_LEG_LOWER:
        return 5;
    case HITLOC_L_LEG_UPPER:
        return 6;
    case HITLOC_L_LEG_LOWER:
        return 7;
    case HITLOC_R_HAND:
        return 8;
    case HITLOC_L_HAND:
        return 9;
    case HITLOC_R_FOOT:
        return 10;
    case HITLOC_L_FOOT:
        return 11;
    default:
        return -1;
    }
}

static qboolean CoopLimbTagInCut(const char *tagName, int bits)
{
    char low[64];
    int  i, k;

    Q_strncpyz(low, tagName, sizeof(low));
    Q_strlwr(low);
    if (bits & COOP_LIMB_WAISTBIT) {
        bits |= COOP_LIMB_UPPERBITS;
    }
    for (i = 0; i <= COOP_LIMB_NECK; i++) {
        if (!(bits & (1 << i))) {
            continue;
        }
        for (k = 0; k < 8 && s_coopLimbTags[i][k]; k++) {
            if (strstr(low, s_coopLimbTags[i][k])) {
                return qtrue;
            }
        }
    }
    return qfalse;
}

static cvar_t *g_coopLimbDbgPool = NULL;

int Sentient::CoopLimbBits(void)
{
    return edict->s.surfaces[31] | (((edict->s.surfaces[30] >> 4) & 0xf) << 8) | ((edict->s.surfaces[30] & 0x04) ? COOP_LIMB_WAISTBIT : 0)
         | ((edict->s.surfaces[30] & 0x08) ? COOP_LIMB_NECKBIT : 0);
}

// [dismember C3] the gore setting: 0 Off, 1 Low (limbs come off only to blasts, and only from the dead or the dying
// blow: no living cuts, no waist split), 2 Full. com_blood 0 forces Off. Host side: game.dll decides every cut.
int CoopGoreTier(void)
{
    static cvar_t *pTier = NULL;
    int            t;

    if (!pTier) {
        pTier = gi.Cvar_Get("coop_gore", "2", CVAR_ARCHIVE | CVAR_SERVERINFO);
    }
    if (!com_blood || !com_blood->integer) {
        return 0;
    }
    t = pTier->integer;
    return t < 0 ? 0 : (t > 2 ? 2 : t);
}

// A corpse's hit location comes from its box, not its bones (a body on the ground reports torso for a shot in the
// leg), so on the dead the limb is the bone segment nearest the impact point: shoulder->elbow, elbow->wrist,
// wrist->fingertips (the hand run on a third as far again), same for the legs. -1 when nothing is within 9 units.
int Sentient::CoopLimbIndexForPos(const Vector &pos)
{
    int   best = -1, side, j;
    float bd   = 9.0f;

    for (side = 0; side < 4; side++) {
        int           tP = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[2 * side]);
        int           tD = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[2 * side + 1]);
        int           tT = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[8 + side]);
        orientation_t oP, oD, oT;
        Vector        a, b, c, e;

        if (tP < 0 || tD < 0) {
            continue;
        }
        GetTagPositionAndOrientation(tP, &oP);
        GetTagPositionAndOrientation(tD, &oD);
        a = oP.origin;
        b = oD.origin;
        if (tT >= 0) {
            GetTagPositionAndOrientation(tT, &oT);
            c = oT.origin;
        } else {
            c = b + (b - a) * 0.95f;
        }
        e = c + (c - b) * 0.35f;
        for (j = 0; j < 3; j++) {
            Vector s0 = j == 0 ? a : (j == 1 ? b : c), s1 = j == 0 ? b : (j == 1 ? c : e), d = s1 - s0;
            float  L = d * d, t = L > 0.001f ? ((pos - s0) * d) / L : 0.0f, dd;

            t  = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            dd = (pos - (s0 + d * t)).length();
            if (dd < bd) {
                bd   = dd;
                // the last fifth of the forearm / shin is the wrist / ankle: a hit there counts on the hand / foot
                best = (j == 2 || (j == 1 && t > 0.8f)) ? 8 + side : 2 * side + j;
            }
        }
    }
    return best;
}

/*
THE WEAPON RULE TABLE (by means of death; a new weapon falls into its class):
  EXPLOSIVE - grenade, rocket, shell, mortar, bomb, satchel, mine, AA, exploder, script radiusdamage, the Stuka's
    bullet-typed blast. The centre is the real blast origin (g_vCoopBlastOrigin from RadiusDamage), else a
    non-Sentient inflictor (a projectile at its contact point, a vehicle, a barrel), else the hit position, else
    his feet. Per limb, `close` = 1 - (nearest joint distance / reach), reach growing with damage:
      >= 0.75 very close: the whole limb (shoulder / hip)      0.5-0.75 near: the forearm / calf, or the hand / foot
      0.3-0.5 medium: a hand or foot                           < 0.3: nothing (C2 chunks only)
    A DIRECT hit (a shell / rocket that struck his body, a 20 mm flak round) always takes the limb nearest the hit at
    its root and one or two more.
  SHOTGUN - pellets fill the hit joint's pool x8 at <= 96u, nothing past 320u; an upper-limb pellet past 64u tears at
    the knee / elbow. HEAVY MG - x6. BULLETS - x2 inside 300u, x1 to 600u, x0.5 beyond.
  Joint pools (coop_limbPool 300, decaying coop_limbDecay/s) vs hand / foot pools (coop_limbTipPool 70, one round
  counting at most 45 unless shotgun or heavy MG): 2-3 rifle rounds (~27-35 on a hand) or 3-4 pistol / SMG rounds.
  Shrapnel fragments feed the pools by their real hit location, like bullets.
  Knife, bash, fire, falls, scripted MOD_NONE kills: never.
*/
// [dismember C2] craters: up to 5 bytes in s.surfaces[25..29] (REPORT.md "Encoding"; the renderer builds them,
// hzm_limb_core.inl Limb_BuildChunks). Byte = (1 + bone * 4 + side) | size << 6. The bone: the nth nearest zone bone
// to `near` that is still on the body; the side: the one of the bone frame's +y +z -y -z that faces `from` (tag axes:
// axis[0] runs along the bone, so axis[1] / axis[2] span its cross-section, exactly the renderer's bone frame).
// A repeat on the same zone grows it; with no free slot the smallest crater on the same bone grows; else it is
// dropped and logged (never silently: coop_goreDebug).
static const char *const s_coopChunkBone[13] = {
    "Bip01 Pelvis", "Bip01 Spine", "Bip01 Spine1", "Bip01 Spine2", "Bip01 R UpperArm", "Bip01 R Forearm",
    "Bip01 L UpperArm", "Bip01 L Forearm", "Bip01 R Thigh", "Bip01 R Calf", "Bip01 L Thigh", "Bip01 L Calf", "Bip01 Neck"};
static const int s_coopChunkGone[13] = {0,      0,      0x1000, 0x1000, 1 | 0x1000,   1 | 2 | 0x1000, 4 | 0x1000,
                                        4 | 8 | 0x1000, 16, 16 | 32, 64, 64 | 128, 0x1000}; // cut bits that remove it

void Sentient::CoopChunkAdd(const Vector &from, const Vector &nearPos, int size, int nth)
{
    int           have = CoopLimbBits(), order[13], n = 0, i, j, b, side = 0, zone, slot = -1;
    float         dist[13], best = -2.0f;
    orientation_t o[13];
    Vector        dir;

    {
        // [dismember C3, coordinator 2026-12-17] craters are gated OFF in every gore tier until their look passes QA
        // (dismember-80); coop_limbCraters 1 turns them on for the look pass
        static cvar_t *pCr = NULL;

        if (!pCr) {
            pCr = gi.Cvar_Get("coop_limbCraters", "0", CVAR_ARCHIVE);
        }
        if (!pCr->integer || CoopGoreTier() < 2) {
            return;
        }
    }
    if (gi.TIKI_NumSurfaces(edict->tiki) > 25) {
        return; // the bytes are surface flags on a model that has a surface 25 (none do today)
    }
    for (b = 0; b < 13; b++) {
        int t = gi.Tag_NumForName(edict->tiki, s_coopChunkBone[b]);
        if (t < 0 || (have & s_coopChunkGone[b])) {
            continue;
        }
        GetTagPositionAndOrientation(t, &o[b]);
        dist[b] = (Vector(o[b].origin) - nearPos).length();
        for (i = n; i > 0 && dist[order[i - 1]] > dist[b]; i--) {
            order[i] = order[i - 1];
        }
        order[i] = b;
        n++;
    }
    if (!n) {
        return;
    }
    b   = order[nth < n ? nth : n - 1];
    dir = from - Vector(o[b].origin);
    if (dir.length() < 0.01f) {
        dir = Vector(o[b].axis[1]);
    }
    dir.normalize();
    for (i = 0; i < 4; i++) {
        float c = (i == 0 ? 1.0f : (i == 2 ? -1.0f : 0.0f)), s2 = (i == 1 ? 1.0f : (i == 3 ? -1.0f : 0.0f));
        Vector u = Vector(o[b].axis[1]) * c + Vector(o[b].axis[2]) * s2;
        if (u * dir > best) {
            best = u * dir;
            side = i;
        }
    }
    size = size < 0 ? 0 : (size > 2 ? 2 : size);
    zone = 1 + b * 4 + side;
    for (j = 0; j < 5; j++) {
        int cur = edict->s.surfaces[25 + j];
        if ((cur & 63) == zone) {
            int sz = (cur >> 6) & 3;
            sz     = sz + 1 > size ? sz + 1 : size;
            edict->s.surfaces[25 + j] = (byte)(zone | ((sz > 2 ? 2 : sz) << 6));
            slot = j;
            break;
        }
        if (!cur && slot < 0) {
            slot = j + 100; // first free
        }
    }
    if (slot >= 100) {
        edict->s.surfaces[25 + slot - 100] = (byte)(zone | (size << 6));
    } else if (slot < 0) {
        int sm = -1;
        for (j = 0; j < 5; j++) {
            int cur = edict->s.surfaces[25 + j];
            if (((cur & 63) - 1) / 4 == b && (sm < 0 || ((cur >> 6) & 3) < ((edict->s.surfaces[25 + sm] >> 6) & 3))) {
                sm = j;
            }
        }
        if (sm >= 0 && ((edict->s.surfaces[25 + sm] >> 6) & 3) < 2) {
            edict->s.surfaces[25 + sm] += 64;
        } else if (g_coopLimbDbgPool && g_coopLimbDbgPool->integer) {
            gi.Printf("^~^~^ LIMBCHUNK ent=%d dropped zone=%d size=%d (5 slots full)\n", entnum, zone, size);
        }
    }
    if (g_coopLimbDbgPool && g_coopLimbDbgPool->integer) {
        gi.Printf("^~^~^ LIMBCHUNK ent=%d bone=%s side=%d size=%d bytes=%d %d %d %d %d\n", entnum, s_coopChunkBone[b], side,
                  size, edict->s.surfaces[25], edict->s.surfaces[26], edict->s.surfaces[27], edict->s.surfaces[28],
                  edict->s.surfaces[29]);
    }
}

void Sentient::CoopLimbDamage(
    Entity *attacker, Entity *inflictor, float damage, const Vector &position, int meansofdeath, int location, qboolean corpse
)
{
    int    chN = 0, chSz[3]; // [dismember C2] craters rolled by this hit, laid after its cuts (never on a cut bone)
    Vector chFrom, chNear;
    int    tier  = CoopGoreTier();
    qboolean waist = qfalse; // [dismember C3] this hit splits him at the waist
    static cvar_t *pOn = NULL, *pPool = NULL, *pDecay = NULL, *pTip = NULL;
    int            newBits = 0, have, i, side;
    float          dist;
    qboolean       explosive, direct = qfalse;

    if (!pOn) {
        g_coopLimbDbgPool = gi.Cvar_Get("coop_goreDebug", "0", 0);
        pOn               = gi.Cvar_Get("coop_limbs", "1", CVAR_ARCHIVE);
        pPool             = gi.Cvar_Get("coop_limbPool", "300", CVAR_ARCHIVE);
        pDecay            = gi.Cvar_Get("coop_limbDecay", "50", CVAR_ARCHIVE);
        pTip              = gi.Cvar_Get("coop_limbTipPool", "70", CVAR_ARCHIVE);
    }
    if (!tier || !pOn->integer || damage <= 0.0f || !edict->tiki || !edict->tiki->a || !edict->tiki->a->bIsCharacter) {
        return;
    }
    if (IsSubclassOfPlayer() || !IsSubclassOfActor()) {
        return;
    }
    if (damage >= 100000.0f) {
        if (tier >= 2 && health <= 0 && position != vec_zero) {
            // [goreface] the same round again, now that it has killed him: no new points, but the head shows all of them
            CoopGoreHeadHit(attacker, -1.0f, position, meansofdeath, location, qtrue);
        }
        return; // a scripted kill blow (aihandler's 150000 re-dispatch of a hit already rolled, `kill`-style damage)
    }
    if (!corpse && (IsDead() || health <= 0)) {
        corpse = qtrue; // this hit killed him: roll it as the body he now is (no DYING state)
    } else if (!corpse && CoopGoreKeepsAlive()) {
        return; // living cuts: AI of either side, never a mission NPC or a German boss [gore109 ally parity]
    }
    if (gi.TIKI_NumSurfaces(edict->tiki) > 30 || !GetBloodSplatName().length()) {
        return;
    }
    if (gi.Tag_NumForName(edict->tiki, "Bip01 R Thigh") < 0) {
        return; // not a biped rig
    }
    have = CoopLimbBits();
    dist = (attacker && attacker != world) ? (attacker->origin - origin).length() : 300.0f;

    if (tier >= 2 && position != vec_zero) {
        CoopGoreHeadHit(attacker, dist, position, meansofdeath, location, corpse); // [goreface] the head, round by round
    }

    explosive = CoopGoreModIsExplosive(meansofdeath, inflictor);
    m_vCoopLimbFrom = (attacker && attacker != world) ? attacker->origin : position - Vector(0, 0, 0);
    if (g_iCoopBlastCtx == 1 && (meansofdeath == MOD_BULLET || meansofdeath == MOD_FAST_BULLET)) {
        explosive = qtrue; // the Stuka round's blast model is bullet-typed (explosionstukaround.tik)
    }
    if (g_iCoopBlastCtx == 2) {
        explosive = qfalse; // a shrapnel fragment: its own hit location, pooled like a bullet
    }
    if (tier < 2 && (!explosive || !(corpse || damage >= health))) {
        return; // [dismember C3] Low: blasts only, and only the dead / the killing blast (no living cuts)
    }
    if (explosive) {
        Vector blast;
        float  reach, k;

        if (g_iCoopBlastCtx == 1) {
            blast = Vector(g_vCoopBlastOrigin);
        } else if (inflictor && inflictor != world && !inflictor->IsSubclassOfSentient()) {
            blast  = inflictor->origin; // a projectile at its contact point, a vehicle, a barrel, a satchel
            direct = (inflictor->IsSubclassOfProjectile() && !inflictor->isSubclassOf(Explosion)) ? qtrue : qfalse;
        } else if (position != vec_zero) {
            blast  = position;
            direct = (meansofdeath == MOD_AAGUN) ? qtrue : qfalse; // a 20 mm round: position is where it struck
        } else {
            blast = origin + Vector(crandom() * 24.0f, crandom() * 24.0f, 4.0f);
        }
        m_vCoopLimbFrom = blast;
        reach = 40.0f + damage * 0.6f;
        reach = reach < 60.0f ? 60.0f : (reach > 260.0f ? 260.0f : reach);
        k     = damage / 120.0f;
        k     = k < 0.25f ? 0.25f : (k > 1.0f ? 1.0f : k);

        {
            // chunks: meat off the blast-facing side - a direct hit or a close blast always, a near one usually, a
            // medium one sometimes (chunks only, no limb); far: nothing. Shared art, the gore-chunk frame budget.
            float  dd = (centroid - blast).length(), cl = 1.0f - dd / (reach * 1.6f);
            int    n  = direct ? 4 : (cl > 0.6f ? 3 : (cl > 0.35f ? 2 : (cl > 0.15f && G_Random(1.0f) < 0.6f ? 1 : 0)));
            Vector cd = centroid - blast;

            if (n > 0 && cd.length() > 0.01f) {
                cd.normalize();
                CoopGoreThrowChunks(centroid, cd, n, "models/fx/coop_gorechunk.tik", 0.8f);
            }
            if (g_coopLimbDbgPool && g_coopLimbDbgPool->integer) {
                gi.Printf("^~^~^ LIMBCHUNKQ ent=%d n=%d corpse=%d dmg=%.0f health=%.0f direct=%d\n", entnum, n, corpse ? 1 : 0,
                          damage, health, direct ? 1 : 0);
            }
            // the killing blast too (health is taken after this), and any blast close enough to be fatal on its own
            if ((corpse || damage >= health || direct || n >= 3) && n > 0) {
                // [dismember C2] craters on the blast-facing side: direct 2 large, close 1-2 medium/large, near one
                // small/medium, the edge one small (REPORT.md weapon rule). Spread over the nearest zone bones.
                int k, nc = direct ? 2 : (n >= 3 ? 1 + (G_Random(1.0f) < 0.5f) : 1);
                for (k = 0; k < nc; k++) {
                    chSz[chN++] = direct ? 2 : (n >= 3 ? 1 + (G_Random(1.0f) < 0.5f) : (n == 2 ? (int)G_Random(2.0f) : 0));
                }
                chFrom = chNear = blast;
            }
        }
        {
            // [dismember C3] THE WAIST SPLIT (REPORT.md C3): heavy ordnance only - a shell, rocket, bomb or AA round
            // in or right beside the body. It kills outright (health is already taken when this runs: it goes to 0
            // before the cuts, so no DYING script starts - there is no dying state for half a man). Full tier only.
            // coop_limbWaistTest 1 (dev): every blast that may.
            static cvar_t *pW = NULL, *pWT = NULL;
            int            tS = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[COOP_LIMB_WAIST]);
            qboolean       heavyOrd = direct
                              || !(meansofdeath == MOD_GRENADE || meansofdeath == MOD_LANDMINE
                                   || ((!inflictor || inflictor == world) && damage < 400.0f));

            if (!pW) {
                pW  = gi.Cvar_Get("coop_limbWaist", "0", CVAR_ARCHIVE); // OFF for v1.10.107 (user 2026-12-17): the cut ends fail QA; work parked on dismember-waist
                pWT = gi.Cvar_Get("coop_limbWaistTest", "0", 0);
            }
            if (tier >= 2 && pW->integer && tS >= 0 && !(have & COOP_LIMB_WAISTBIT) && (heavyOrd || pWT->integer)) {
                orientation_t oS;
                float         dW, p;

                GetTagPositionAndOrientation(tS, &oS);
                dW = (Vector(oS.origin) - blast).length();
                p  = direct ? (dW < 48.0f ? 0.6f : 0.25f) : (dW < 0.25f * reach ? 0.35f : (dW < 0.4f * reach ? 0.12f : 0.0f));
                if (pWT->integer) {
                    p = 1.0f;
                }
                waist = (G_Random(1.0f) < p) ? qtrue : qfalse;
                if (g_coopLimbDbgPool && g_coopLimbDbgPool->integer) {
                    gi.Printf("^~^~^ LIMBWAISTQ ent=%d direct=%d heavy=%d dW=%.0f reach=%.0f p=%.2f waist=%d\n", entnum,
                              direct ? 1 : 0, heavyOrd ? 1 : 0, dW, reach, p, waist ? 1 : 0);
                }
            }
        }
        if (direct) {
            int   nearSide = -1, extra = 0;
            float nd       = 1e9f;

            for (side = 0; side < 4; side++) {
                int           t = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[2 * side + 1]);
                orientation_t o;
                float         d;

                if (t < 0) {
                    continue;
                }
                GetTagPositionAndOrientation(t, &o);
                d = (Vector(o.origin) - blast).length();
                if (d < nd) {
                    nd       = d;
                    nearSide = side;
                }
            }
            if (nearSide >= 0) {
                newBits |= 1 << (2 * nearSide); // the limb it struck goes at the root
            }
            for (i = 0; i < 4 && extra < 2; i++) { // and one or two more: never a lone neat limb off a direct hit
                side = (nearSide + 1 + (int)G_Random(3.0f)) & 3;
                if (side != nearSide && !(newBits & (3 << (2 * side))) && (extra == 0 || G_Random(1.0f) < 0.5f)) {
                    newBits |= 1 << (G_Random(1.0f) < 0.5f ? 2 * side : 2 * side + 1);
                    extra++;
                }
            }
        } else {
            for (side = 0; side < 4; side++) {
                float d = 1e9f, close, r;
                int   j;

                for (j = 0; j < 3; j++) {
                    int           t = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[j == 2 ? 8 + side : 2 * side + j]);
                    orientation_t o;
                    float         dj;

                    if (t < 0) {
                        continue;
                    }
                    GetTagPositionAndOrientation(t, &o);
                    dj = (Vector(o.origin) - blast).length();
                    if (dj < d) {
                        d = dj;
                    }
                }
                close = 1.0f - d / reach;
                r     = G_Random(1.0f);
                if (close >= 0.75f) {
                    if (r < 0.85f * k) {
                        newBits |= 1 << (2 * side);
                    }
                } else if (close >= 0.5f) {
                    if (r < 0.45f * k) {
                        newBits |= 1 << (2 * side + 1);
                    } else if (r < 0.8f * k) {
                        newBits |= 1 << (8 + side);
                    }
                } else if (close >= 0.3f) {
                    if (r < 0.6f * k) {
                        newBits |= 1 << (8 + side);
                    }
                }
            }
        }
    } else if (meansofdeath == MOD_BULLET || meansofdeath == MOD_FAST_BULLET || meansofdeath == MOD_SHOTGUN
               || g_iCoopBlastCtx == 2) {
        float    mult, amount, need;
        qboolean heavy = (attacker && attacker->IsSubclassOfSentient() && ((Sentient *)attacker)->m_pTurret) ? qtrue : qfalse; // a man on a mounted gun
        int      li    = (corpse || location < 0) ? CoopLimbIndexForPos(position) : CoopLimbIndexForLoc(location);

        if (li >= 0 && li < 8 && (li & 1) && !corpse) {
            // the forearm / shin box swallows the small hand and foot boxes: a hit within 6u of the wrist / ankle
            // or of the hand / foot's middle counts on the hand / foot
            int t = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[8 + li / 2]);

            if (t >= 0) {
                orientation_t o;
                float         dw, dc;

                GetTagPositionAndOrientation(t, &o);
                dw = (position - Vector(o.origin)).length();
                dc = (position - (Vector(o.origin) + Vector(o.axis[0]) * 3.5f)).length();
                if (g_coopLimbDbgPool && g_coopLimbDbgPool->integer) {
                    gi.Printf("^~^~^ LIMBTIP ent=%d li=%d wrist=%.1f mid=%.1f\n", entnum, li, dw, dc);
                }
                if (dw < 6.0f || dc < 6.0f) {
                    li = 8 + li / 2;
                }
            }
        }
        if ((corpse || damage >= health) && position != vec_zero) {
            // [dismember C2] a shotgun point-blank: a medium bite (half the time); a mounted MG burst on a body: now
            // and then a small one. Rifles, SMGs and pistols: never (REPORT.md weapon rule).
            if (meansofdeath == MOD_SHOTGUN && dist <= 96.0f && G_Random(1.0f) < 0.5f) {
                chSz[chN++] = 1;
            } else if (heavy && G_Random(1.0f) < 0.15f) {
                chSz[chN++] = 0;
            }
            chFrom = m_vCoopLimbFrom;
            chNear = position;
        }
        if (li < 0) {
            for (i = 0; i < chN; i++) {
                CoopChunkAdd(chFrom, chNear, chSz[i], i * 2);
            }
            return;
        }
        if (li >= 8 && (have & (1 << li))) {
            li = 2 * (li - 8) + 1; // the hand / foot is gone: what is left tears at the wrist / ankle's limb
        }
        if (li < 8 && (li & 1) && (have & (1 << li))) {
            li--; // the knee / elbow is already off: what is left of the limb tears at the hip / shoulder
        }
        if (meansofdeath == MOD_SHOTGUN) {
            mult = (dist <= 96.0f) ? 8.0f : 8.0f * (1.0f - (dist - 96.0f) / 224.0f);
            if (mult <= 0.0f) {
                return; // nothing at range
            }
            if (li < 8 && !(li & 1) && dist > 64.0f && !(have & (1 << (li + 1)))) {
                li++; // a tear at the knee / elbow; the hip and shoulder only point-blank
            }
        } else if (heavy) {
            mult = 6.0f;
        } else {
            mult = (dist < 300.0f) ? 2.0f : (dist < 600.0f ? 1.0f : 0.5f);
        }
        amount = damage;
        if (li >= 8 && meansofdeath != MOD_SHOTGUN && !heavy) {
            // a hand / foot counts ROUNDS, weighted by the gun - not damage, which reaches here already scaled by
            // skill and coop player count (a 30-point pistol hit on an actor arrives as 15): pistol / SMG 24 (3-4 of
            // them take a hand), rifle / MG 40 (2-3)
            Weapon *w = (attacker && attacker->IsSubclassOfSentient())
                          ? ((Sentient *)attacker)->GetActiveWeapon(WEAPON_MAIN) : NULL;
            int wc = w ? w->GetWeaponClass() : 0;
            if (wc & (WEAPON_CLASS_RIFLE | WEAPON_CLASS_MG)) {
                amount = 40.0f;
            } else if (wc & (WEAPON_CLASS_PISTOL | WEAPON_CLASS_SMG)) {
                amount = 24.0f;
            } else {
                amount = amount < 24.0f ? 24.0f : (amount > 40.0f ? 40.0f : amount);
            }
        }
        // a hand / foot pool drains slowly (5/s at the default): aimed single shots seconds apart still add up
        m_fCoopLimbPool[li] -= pDecay->value * (li >= 8 ? 0.1f : 1.0f) * (level.time - m_fCoopLimbPoolTime[li]);
        if (m_fCoopLimbPool[li] < 0.0f) {
            m_fCoopLimbPool[li] = 0.0f;
        }
        m_fCoopLimbPool[li] += amount * (li >= 8 && meansofdeath != MOD_SHOTGUN && !heavy ? 1.0f : mult);
        m_fCoopLimbPoolTime[li] = level.time;
        if (g_coopLimbDbgPool && g_coopLimbDbgPool->integer) {
            gi.Printf(
                "^~^~^ LIMBPOOL ent=%d li=%d loc=%d mod=%d dmg=%.0f dist=%.0f x%.1f heavy=%d pool=%.0f corpse=%d\n",
                entnum,
                li,
                location,
                meansofdeath,
                damage,
                dist,
                mult,
                heavy ? 1 : 0,
                m_fCoopLimbPool[li],
                corpse ? 1 : 0
            );
        }
        need = li >= 8 ? pTip->value : pPool->value;
        if (m_fCoopLimbPool[li] >= (need > 1.0f ? need : 1.0f)) {
            m_fCoopLimbPool[li] = 0.0f;
            newBits             = 1 << li;
            if (meansofdeath == MOD_SHOTGUN) {
                // [dismember-53] one blast is one tear: the pellets of the SAME shot (one frame) may not take a second
                // piece of a limb it already tore (cu13: knee, then the hip a pellet later - the leg flew as two pieces),
                // and take the other leg only point-blank, where both are inside the cone
                int chain = li < 8 ? li / 2 : li - 8;
                if (m_iCoopShotFrame != level.framenum) {
                    m_iCoopShotFrame  = level.framenum;
                    m_iCoopShotChains = 0;
                }
                if ((m_iCoopShotChains & (1 << chain)) || (m_iCoopShotChains && dist > 64.0f)) {
                    newBits = 0;
                } else {
                    m_iCoopShotChains |= 1 << chain;
                }
            }
        }
    } else {
        return; // knife, bash, fire, falls, crush: never
    }

    newBits &= ~have;
    if (have & COOP_LIMB_WAISTBIT) {
        newBits &= ~COOP_LIMB_UPPERBITS; // the arms went with the torso
    }
    for (i = 0; i < COOP_LIMB_CUTS; i++) {
        if (have & (1 << i)) {
            newBits &= ~(s_coopLimbCovers[i] & ~(1 << i));
        }
    }
    for (i = 0; i < COOP_LIMB_CUTS; i++) {
        if (newBits & (1 << i)) {
            newBits &= ~(s_coopLimbCovers[i] & ~(1 << i)); // a shoulder cut already takes the forearm and hand
        }
    }
    if (newBits) {
        if (g_coopLimbDbgPool && g_coopLimbDbgPool->integer) {
            gi.Printf(
                "^~^~^ LIMBRULE ent=%d mod=%d ctx=%d direct=%d dmg=%.0f inflictor=%s bits=%d\n",
                entnum,
                meansofdeath,
                g_iCoopBlastCtx,
                direct ? 1 : 0,
                damage,
                inflictor ? inflictor->getClassname() : "none",
                newBits
            );
        }
        int major = 0;

        for (i = 0; i < 8; i++) {
            major += (newBits >> i) & 1;
        }
        // a shell / rocket / 20 mm round in the body, or a blast that took two whole limbs: no crawling away from
        // that - he goes down dead, the cuts and the leaking stumps stay on the body
        m_bCoopLimbFatal = (!corpse && explosive && (direct || major >= 2)) ? qtrue : qfalse;
        if (waist && !corpse && health > 0) {
            health = 0; // [dismember C3] the waist split kills outright: ArmorDamage's death check runs right after this
        }
        m_bCoopLimbBlast = explosive;
        m_fCoopLimbPush  = explosive ? (direct ? 1.0f : 0.75f) : (meansofdeath == MOD_SHOTGUN ? 0.35f : 0.2f);
        // [dismember-52] how far it throws a piece: a grenade / mine is medium, a shell / rocket / bomb / the Stuka
        // round (or anything in the body, or a big blast) is heavy
        m_iCoopLimbClass = !explosive ? 0
                         : (meansofdeath == MOD_GRENADE || meansofdeath == MOD_LANDMINE || ((!inflictor || inflictor == world) && damage < 400.0f)) && !direct
                             ? 1
                             : 2; // grenade / mine / a scripted charge = 1; a shell, rocket, bomb, AA round (an Explosion inflictor) or a hit in the body = 2
        CoopLimbCut(newBits, attacker, meansofdeath, corpse);
        m_bCoopLimbFatal = qfalse;
    }
    if (waist) {
        if (!corpse && health > 0) {
            health = 0; // (no limb cut this hit: the same outright kill)
        }
        if (!newBits) { // the throw speed of the pieces, as CoopLimbCut would have set it
            m_bCoopLimbBlast = qtrue;
            m_fCoopLimbPush  = direct ? 1.0f : 0.75f;
            m_iCoopLimbClass = 2;
        }
        CoopWaistSplit(attacker, meansofdeath, corpse);
    }
    for (i = 0; i < chN; i++) {
        CoopChunkAdd(chFrom, chNear, chSz[i], i * 2 + (int)G_Random(2.0f));
    }
}

void Sentient::CoopLimbCleanAttachments(int bits)
{
    int kids[MAX_MODEL_CHILDREN], n = 0, i;

    for (i = 0; i < MAX_MODEL_CHILDREN; i++) {
        if (children[i] != ENTITYNUM_NONE) {
            kids[n++] = children[i];
        }
    }
    for (i = 0; i < n; i++) { // a copy: Drop() detaches, which edits children[]
        Entity     *ch = G_GetEntity(kids[i]);
        const char *tn;

        if (!ch || ch == m_pCoopArtery || ch == m_pCoopLimbDrip[0] || ch == m_pCoopLimbDrip[1]) {
            continue;
        }
        tn = gi.Tag_NameForNum(edict->tiki, ch->edict->s.tag_num & TAG_MASK);
        if (!tn || !CoopLimbTagInCut(tn, bits)) {
            continue;
        }
        if (ch->IsSubclassOfWeapon() && !m_bDontDropWeapons && !level.mbNoDropWeapons) {
            ((Weapon *)ch)->Drop(); // the gun falls with the hand that held it
        } else {
            ch->hideModel(); // gear, wound props, a kept gun: gone with the limb
        }
    }
}

void Sentient::CoopLimbOpenStump(int cut, Entity *attacker, int meansofdeath)
{
    int      tagnum, slot = -1, i;
    Animate *jet;

    tagnum = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[cut]);
    if (tagnum < 0) {
        return;
    }
    if (m_pCoopArtery) {
        CoopArteryStop(); // the stump outranks a graze artery
    }
    for (i = 0; i < COOP_ARTERY_SLOTS; i++) {
        if (!s_coopArterySlots[i]) {
            slot = i;
            break;
        }
    }
    Sound("coop_artery_hit", CHAN_AUTO);
    if (slot < 0) {
        return; // every jet is busy: the cut still shows, it just does not spurt
    }
    jet = new Animate;
    jet->setModel("models/fx/coop_artery.tik");
    jet->setSolidType(SOLID_NOT);
    if (!jet->attach(entnum, tagnum, qtrue, Vector(1.5f, 0, 0))) {
        delete jet;
        return;
    }
    jet->setAngles(Vector(0, -90, 0)); // the jet's side +Y (dir 0) turned onto the bone's +X: out of the stump
    s_coopArterySlots[slot] = jet;
    m_pCoopArtery           = jet;
    m_pCoopArteryAttacker   = attacker;
    m_iCoopArteryMod        = meansofdeath;
    m_iCoopArteryLoc        = s_coopLimbLoc[cut];
    m_iCoopArteryTeam       = m_Team; // [gore109 ally parity] the stump's artery too (gal43c: an ally's closed as 'recruited')
    m_iCoopArteryDir        = 0;
    m_bCoopArteryDying      = (IsDead() || health <= 0) ? qtrue : qfalse;
    m_bCoopArteryScripted   = m_bCoopArteryDying ? qfalse : qtrue;
    jet->LoopSound("coop_bloodleak");
    // a wrist or ankle is a smaller vessel: it starts at the middle pressure
    CoopArteryEnterStage((m_bCoopArteryDying || cut >= 8) ? COOP_ART_MID : COOP_ART_STRONG);
}

// Every stump leaks (user 2026-12-16 "It should leak blood though"): the gore tier 2 drip emitter
// (models/fx/coop_blooddrip.tik - falling streaks + drops whose bouncedecals build the puddle under the stump) rides
// the stump bone. The jet (CoopLimbOpenStump) gives the heartbeat spurts while he lives; this is the ooze under
// and after it. Budgeted like the jets: COOP_LIMB_DRIPS live at once, two per body, three new per server frame.
#define COOP_LIMB_DRIPS 12
static SafePtr<Entity> s_coopLimbDripSlots[COOP_LIMB_DRIPS];
static int             s_coopLimbDripFrame = -1, s_coopLimbDripThisFrame = 0;

void Sentient::CoopLimbAttachDrip(int cut, qboolean corpse)
{
    static cvar_t *pT = NULL;
    int            tagnum, slot = -1, mine = -1, i;
    float          life;
    Animate       *drip;

    if (!pT) {
        pT = gi.Cvar_Get("coop_limbDripTime", "30", CVAR_ARCHIVE);
    }
    if (pT->value <= 0.0f) {
        return;
    }
    if (s_coopLimbDripFrame != level.framenum) {
        s_coopLimbDripFrame     = level.framenum;
        s_coopLimbDripThisFrame = 0;
    }
    if (s_coopLimbDripThisFrame >= 3) {
        return;
    }
    for (i = 0; i < 2; i++) {
        if (!m_pCoopLimbDrip[i]) {
            mine = i;
            break;
        }
    }
    for (i = 0; i < COOP_LIMB_DRIPS; i++) {
        if (!s_coopLimbDripSlots[i]) {
            slot = i;
            break;
        }
    }
    tagnum = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[cut]);
    if (mine < 0 || slot < 0 || tagnum < 0) {
        return; // over budget: the cut still shows and the jet still spurts
    }
    drip = new Animate;
    drip->setModel("models/fx/coop_blooddrip.tik");
    drip->setSolidType(SOLID_NOT);
    if (!drip->attach(entnum, tagnum, qfalse, Vector(1.0f, 0, 0))) {
        delete drip;
        return;
    }
    life = pT->value + (corpse ? 0.0f : m_fCoopLimbBleedT);
    drip->PostEvent(EV_Remove, life);
    s_coopLimbDripSlots[slot] = drip;
    m_pCoopLimbDrip[mine]     = drip;
    s_coopLimbDripThisFrame++;
}

// C2: the severed piece flies (object.h CoopLimbGib). prev = the cut bits before this cut: a part already gone below
// the joint is left off the piece. A blast throws it away from the blast centre, hard and spinning; a shotgun or a
// burst knocks it off the way the shots went. Budget: 4 new pieces a server frame; a ring of coop_limbGibMax live.
void Sentient::CoopLimbThrow(int cut, int prev, qboolean corpse)
{
    static cvar_t *pOn = NULL;
    static int     s_iFrame = -1, s_iThis = 0;
    int            side = cut < 8 ? cut / 2 : cut - 8, keep = 0, t;
    const char    *nextName;
    orientation_t  o;
    Vector         dir, vel, avel;
    float          sp;
    CoopLimbGib   *gib;

    if (!pOn) {
        pOn = gi.Cvar_Get("coop_limbGibs", "1", CVAR_ARCHIVE);
    }
    if (!pOn->integer) {
        return;
    }
    if (s_iFrame != level.framenum) {
        s_iFrame = level.framenum;
        s_iThis  = 0;
    }
    if (s_iThis >= (cut >= COOP_LIMB_WAIST ? 6 : 4) || (t = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[cut])) < 0) {
        return; // (the torso always gets through: it must never be left drawn nowhere)
    }
    s_iThis++;
    if (cut < 8 && !(cut & 1) && (prev & (1 << (cut + 1)))) {
        keep |= 0x04; // the forearm / shin already went
    }
    if (cut < 8 && (prev & (1 << (8 + side)))) {
        keep |= 0x08; // the hand / foot already went
    }
    nextName = cut < 8 ? ((cut & 1) ? s_coopLimbRoot[8 + side] : s_coopLimbRoot[cut + 1]) : NULL;
    if (cut >= 10 && cut < 12) {
        nextName = side == 2 ? "Bip01 R Toe0" : "Bip01 L Toe0";
    }
    if (cut == COOP_LIMB_WAIST) {
        nextName = "Bip01 Neck";
    }
    if (cut == COOP_LIMB_NECK) {
        nextName = NULL; // the head bone runs up its own +X: CoopLimbGib takes 7 u along it
    }
    GetTagPositionAndOrientation(t, &o);
    dir = Vector(o.origin) - m_vCoopLimbFrom;
    {   // blasts too: out along the ground, the height from vel[2] alone (a blast from below threw a grenade-row arm 560 u up, cu33)
        dir[2] = 0.0f;
    }
    if (dir.length() < 0.01f) {
        dir = Vector(G_CRandom(1.0f), G_CRandom(1.0f), 0.0f);
    }
    dir.normalize();
    sp   = m_fCoopLimbPush;
    // a blast throws it; a shotgun / MG round only knocks it off him (the first close-up set slid a shotgun leg 290 u
    // down the road: dismember-34 QA)
    // [dismember-52, user QA 2026-12-16] scaled by what hit him. Point-blank buckshot / a bullet knocks the limb low and
    // short along the shot (0.5-2 m, barely off the ground, tumbling); a grenade throws it a few metres; a shell,
    // rocket or bomb throws it high and far. Always a random tumble.
    if (!m_bCoopLimbBlast) {
        vel    = dir * (60.0f + 160.0f * sp) * (0.75f + G_Random(0.5f));
        vel[2] = 25.0f + G_Random(30.0f);
        avel   = Vector(G_CRandom(1.0f), G_CRandom(0.4f), G_CRandom(1.0f)) * (420.0f + G_Random(300.0f));
    } else if (m_iCoopLimbClass < 2) {
        vel = dir * (170.0f + 130.0f * sp) * (0.8f + G_Random(0.4f));
        vel[2] += 140.0f + 90.0f * sp + G_Random(60.0f);
        avel = Vector(G_CRandom(1.0f), G_CRandom(1.0f), G_CRandom(1.0f)) * (500.0f + G_Random(300.0f));
    } else {
        vel = dir * (300.0f + 250.0f * sp) * (0.8f + G_Random(0.4f));
        vel[2] += 280.0f + 170.0f * sp + G_Random(80.0f);
        avel = Vector(G_CRandom(1.0f), G_CRandom(1.0f), G_CRandom(1.0f)) * (600.0f + G_Random(400.0f));
    }
    if (cut == COOP_LIMB_NECK && !m_bCoopLimbBlast) {
        // [C3 decap, QA gal29c/nkR] knocked along the shot the head landed right back on the stump of a body falling the
        // same way - it read as still attached. Off to one side and clear of him: 1.5-3 m, a low arc, rolling.
        Vector side(-dir[1], dir[0], 0.0f);
        vel = dir * (150.0f + 120.0f * sp) * (0.8f + G_Random(0.4f)) + side * ((G_Random() < 0.5f ? -1.0f : 1.0f) * (70.0f + G_Random(70.0f)));
        vel[2] = 90.0f + G_Random(60.0f);
    }
    if (cut == COOP_LIMB_WAIST) {
        // half a man is ~40 kg: thrown lower and shorter than an arm, turning slowly end over end
        vel[0] *= 0.45f;
        vel[1] *= 0.45f;
        vel[2] *= 0.55f;
        avel = Vector(G_CRandom(1.0f), G_CRandom(0.3f), G_CRandom(0.5f)) * (200.0f + G_Random(150.0f));
    }

    {
        static cvar_t *pT = NULL;

        if (!pT) {
            pT = gi.Cvar_Get("coop_limbGibTest", "0", 0);
        }
        if (pT->integer) {
            vel = avel = vec_zero; // dev: the piece just drops where it came off
        }
    }
    // the SAME composite as the body (Actor::setModel's weapon|headmodel|headskin|<path>): the bare path is another
    // tiki with other surfaces and another animation list, so the copied pose would index the wrong animations
    {
        str name = model;

        if (IsSubclassOfActor()) {
            Actor *act = (Actor *)this;

            name = "";
            if (act->m_csLoadOut != STRING_EMPTY) {
                name = "weapon|" + Director.GetString(act->m_csLoadOut) + "|";
            }
            if (act->m_csHeadModel != STRING_EMPTY) {
                name += "headmodel|" + Director.GetString(act->m_csHeadModel) + "|";
            }
            if (act->m_csHeadSkin != STRING_EMPTY) {
                name += "headskin|" + Director.GetString(act->m_csHeadSkin) + "|";
            }
            name += model;
        }
        gib = new CoopLimbGib;
        gib->Launch(this, name, cut, keep, s_coopLimbRoot[cut], nextName, vel, avel, qtrue);
        if (cut == COOP_LIMB_WAIST && gib->edict) {
            // the torso: the arms / hands already cut off this body are left off it too (the renderer's KEEP minus
            // set, s.surfaces[31] bits 0-3 = the arm cuts, bits 4-5 = the hand cuts)
            gib->edict->s.surfaces[31] = (byte)((prev & 0x0f) | (((prev >> 8) & 3) << 4));
        }
    }
}

// [dismember C3] THE WAIST SPLIT: the torso (Bip01 Spine1 and everything over it - arms, head, gear) flies as one piece
// capped at the cut; the body keeps the pelvis and legs, capped there too, with the stump pool, a drip and the blast's
// blood. Fatal by construction: only rolled on the dead or the killing blow (CoopLimbDamage).
void Sentient::CoopWaistSplit(Entity *attacker, int meansofdeath, qboolean corpse)
{
    int prev = CoopLimbBits(), i;

    if ((prev & (COOP_LIMB_WAISTBIT | COOP_LIMB_NECKBIT)) || gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[COOP_LIMB_WAIST]) < 0) {
        return;
    }
    edict->s.surfaces[30] |= 0x04;
    CoopLimbCleanAttachments(COOP_LIMB_WAISTBIT);
    if (m_pCoopArtery) {
        CoopArteryStop(); // any jet rode an arm stump or the chest: it left with the torso
    }
    for (i = 0; i < 2; i++) {
        if (m_pCoopLimbDrip[i]) {
            const char *tn = gi.Tag_NameForNum(edict->tiki, m_pCoopLimbDrip[i]->edict->s.tag_num & TAG_MASK);
            if (tn && CoopLimbTagInCut(tn, COOP_LIMB_WAISTBIT)) {
                m_pCoopLimbDrip[i]->PostEvent(EV_Remove, 0); // an arm stump's ooze would drip out of thin air
                m_pCoopLimbDrip[i] = NULL;
            }
        }
    }
    CoopLimbThrow(COOP_LIMB_WAIST, prev, corpse);
    CoopGoreBloodBurst(COOP_LIMB_WAISTBIT);
    CoopLimbAttachDrip(COOP_LIMB_WAIST, qtrue);
    m_fCoopGoreDamage += 400.0f;
    CoopGoreUpdateSkinTier();
    if (g_coopLimbDbgPool && g_coopLimbDbgPool->integer) {
        gi.Printf("^~^~^ LIMBWAIST ent=%d prev=%d now=%d mod=%d corpse=%d attacker=%d t=%.2f\n", entnum, prev, CoopLimbBits(),
                  meansofdeath, corpse ? 1 : 0, attacker ? attacker->entnum : -1, level.time);
    }
}

void Sentient::EventCoopHeadStage(Event *ev)
{
    int n = ev->NumArgs();

    ev->AddInteger(CoopGoreHeadStage(ev->GetInteger(1), n > 1 ? ev->GetEntity(2) : NULL, n > 2 ? ev->GetVector(3) : vec_zero,
                                     n > 3 ? ev->GetInteger(4) : 1)
                       ? 1
                       : 0);
}

// [goreface, user 2026-12-22 "Headshot that is dramatic and obliterates their face (you can see jawbone, brains, etc.)"]
// ONE networked byte in s.surfaces[25..29] (zone 57, the crater bytes' free range): every client draws it from the bone
// weights (hzm_limb_core.inl "face destroyed"), it stays on the corpse and the ragdoll, late joiners get it, and a head
// that comes off later takes it along (CoopLimbGib::Launch).
// [user 2026-12-22 "the more I shoot into a head the more deteriorated it should become (skull, brain, etc.) should start to
// peer, broken jaws, etc."] stages 1-3 are one byte for each place that was hit: zones 57-62, code = (zone - 57) * 4 +
// size = 1 + place * 3 + depth. CoopGoreHeadHit deals them round by round.
int Sentient::CoopGoreHeadPlace(const Vector& at, float *side)
{
    // directions from the middle of the head in the head bone's frame (x up, y out of the face, z his side); the
    // renderer's reliefs sit on the same six (hzm_limb_core.inl Limb_RelFrame)
    static const float dirs[6][3] = {
        {-0.594f, 0.805f, 0.0f}, {-0.437f, 0.708f, 0.555f}, {-0.437f, 0.708f, -0.555f}, {0.541f, 0.841f, 0.0f}, {0.993f, 0.119f, 0.0f}, {0.264f, -0.965f, 0.0f}
    };
    orientation_t o;
    Vector        d;
    float         best = -2.0f, v[3];
    int           i, t = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[COOP_LIMB_NECK]), place = 3;

    if (t < 0) {
        return -1;
    }
    GetTagPositionAndOrientation(t, &o);
    d    = at - Vector(o.origin);
    v[0] = DotProduct(d, o.axis[0]) - 9.0f;
    v[1] = DotProduct(d, o.axis[1]) - 2.5f;
    v[2] = DotProduct(d, o.axis[2]);
    if (side) {
        float len = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

        *side = len > 0.5f ? v[2] / len : 0.0f; // 1 = square on his left, -1 = on his right
    }
    for (i = 0; i < 6; i++) {
        float q = v[0] * dirs[i][0] + v[1] * dirs[i][1] + v[2] * dirs[i][2];
        if (q > best || !i) {
            best  = q;
            place = i;
        }
    }
    return place;
}

void Sentient::CoopGoreHeadOpen(int place, int depth)
{
    int i, slot = -1, places = 0, code = 1 + place * 3 + depth;

    if (place < 0 || place > 5 || depth < 0 || depth > 2) {
        return;
    }
    for (i = 0; i < 5; i++) {
        int cur = edict->s.surfaces[25 + i], z = cur & 63;

        if (!cur) {
            if (slot < 0) {
                slot = i;
            }
        } else if (z >= 57 && z <= 62) {
            int c = (z - 57) * 4 + (cur >> 6);

            if (!c || c == 19) {
                return; // the face is gone already
            }
            if ((c - 1) / 3 == place) {
                if ((c - 1) % 3 >= depth) {
                    return;
                }
                slot = i;
                break;
            }
            places++;
        }
    }
    if (i == 5 && places >= 3) {
        return; // three places at most: the next step is the whole face
    }
    if (slot >= 0) {
        edict->s.surfaces[25 + slot] = (byte)((57 + (code >> 2)) | ((code & 3) << 6));
    }
}

void Sentient::CoopGoreHeadHit(
    Entity *attacker, float dist, const Vector& position, int meansofdeath, int location, qboolean corpse
)
{
    static cvar_t *pOn = NULL, *pDbg = NULL;
    int            pts, stage, place, wc = 0;

    if (!pOn) {
        pOn  = gi.Cvar_Get("coop_headStages", "1", 0); // 0 = marks only, as before
        pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }
    if (!pOn->integer || (location != HITLOC_HEAD && location != HITLOC_HELMET) || (CoopLimbBits() & (COOP_LIMB_NECKBIT | COOP_LIMB_WAISTBIT))
        || gi.TIKI_NumSurfaces(edict->tiki) > 25) {
        return;
    }
    if (meansofdeath != MOD_BULLET && meansofdeath != MOD_FAST_BULLET && meansofdeath != MOD_SHOTGUN) {
        return;
    }
    if (attacker && attacker->IsSubclassOfSentient()) {
        Weapon *w = ((Sentient *)attacker)->GetActiveWeapon(WEAPON_MAIN);

        wc = ((Sentient *)attacker)->m_pTurret ? WEAPON_CLASS_MG : (w ? w->GetWeaponClass() : 0);
    }
    // what a round does to bone: a pistol or SMG round 1, a rifle or machine-gun round 3, with the muzzle against him
    // more; a shotgun blast counts once (close up it takes the head off by its own rule)
    if (meansofdeath == MOD_SHOTGUN) {
        if (m_iCoopHeadShotFrame == level.framenum && dist >= 0.0f) {
            return;
        }
        m_iCoopHeadShotFrame = level.framenum;
        pts                  = dist < 160.0f ? 5 : (dist < 400.0f ? 2 : 1);
    } else if (wc & (WEAPON_CLASS_RIFLE | WEAPON_CLASS_MG)) {
        pts = dist < 72.0f ? 8 : 3;
    } else {
        pts = dist < 72.0f ? 2 : 1;
    }
    if (dist < 0.0f) {
        pts = 0;
    }
    m_iCoopHeadScore += pts;
    stage = m_iCoopHeadScore >= 8 ? 4 : (m_iCoopHeadScore >= 5 ? 3 : (m_iCoopHeadScore >= 3 ? 2 : (m_iCoopHeadScore >= 2 ? 1 : 0)));
    if (!corpse && stage > 2) {
        stage = 2; // a man on his feet never walks about with his skull open; the round that kills him goes on from here
    }
    {
        float side = 0.0f;

        place = CoopGoreHeadPlace(position, &side);
        m_fCoopHeadSide += side * (pts > 0 ? pts : 1);
    }
    if (stage == 4) {
        CoopGoreHeadStage(4, attacker, vec_zero, 1); // his cap or helmet goes with it, there is no crown left to hold it
    } else if (stage && location == HITLOC_HEAD) { // a round on a helmet he still wears tells later, not through the steel
        CoopGoreHeadOpen(place, stage - 1);
    }
    if (pDbg->integer) {
        gi.Printf(
            "^~^~^ HEADHIT ent=%d mod=%d wc=%d dist=%.0f loc=%d corpse=%d +%d = %d stage %d place %d bytes %d %d %d %d %d\n", entnum,
            meansofdeath, wc, dist, location, corpse ? 1 : 0, pts, m_iCoopHeadScore, stage, place, edict->s.surfaces[25],
            edict->s.surfaces[26], edict->s.surfaces[27], edict->s.surfaces[28], edict->s.surfaces[29]
        );
    }
}

// The host turned the gore down (Off or Low) with damaged heads about: the shape damage goes from every body and every
// severed head at once, not only from the next one. Run once a frame; costs nothing while the setting stands.
void CoopGoreHeadTierTick(void)
{
    static int s_last = -1;
    int        tier = CoopGoreTier(), i, k, n = 0;

    if (tier == s_last) {
        return;
    }
    if (tier < 2) {
        for (i = maxclients->integer; i < globals.num_entities; i++) {
            Entity *ent = g_entities[i].inuse ? g_entities[i].entity : NULL;

            if (!ent || !(ent->IsSubclassOfActor() || ent->isSubclassOf(CoopLimbGib)) || !ent->edict->tiki
                || gi.TIKI_NumSurfaces(ent->edict->tiki) > 25) {
                continue;
            }
            for (k = 25; k < 30; k++) {
                int z = ent->edict->s.surfaces[k] & 63;
                if (z >= 57 && z <= 62) {
                    ent->edict->s.surfaces[k] = 0;
                    n++;
                }
            }
        }
        if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
            gi.Printf("^~^~^ HEADTIER %d -> %d: %d head stages taken off\n", s_last, tier, n);
        }
    }
    s_last = tier;
}

bool Sentient::CoopGoreHeadStage(int stage, Entity *attacker, const Vector& dir, int headgear)
{
    int           i, slot = -1, t;
    orientation_t o;
    Vector        vDir = dir, vHead;
    float         side;

    if (stage < 1 || stage > 4 || !edict->tiki || CoopGoreTier() < 2 || !GetBloodSplatName().length()) {
        return false;
    }
    if (IsSubclassOfPlayer() || (CoopLimbBits() & (COOP_LIMB_NECKBIT | COOP_LIMB_WAISTBIT))) {
        return false; // never a player; no head on this body any more
    }
    if (gi.TIKI_NumSurfaces(edict->tiki) > 25) {
        return false; // the bytes are surface flags on such a model
    }
    if (!IsDead() && health > 0 && CoopGoreKeepsAlive()) {
        return false;
    }
    t = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[COOP_LIMB_NECK]);
    if (t < 0) {
        return false;
    }
    if (stage < 4) {
        GetTagPositionAndOrientation(t, &o);
        vHead = Vector(o.origin) + Vector(o.axis[0]) * 9.0f + Vector(o.axis[1]) * 2.5f;
        if (vDir.length() < 0.01f) {
            vDir = attacker ? vHead - (attacker->IsSubclassOfSentient() ? ((Sentient *)attacker)->EyePosition() : attacker->centroid) : Vector(o.axis[1]) * -1.0f;
        }
        vDir.normalize();
        CoopGoreHeadOpen(CoopGoreHeadPlace(vHead - vDir * 8.0f), stage - 1);
        return true;
    }
    for (i = 0; i < 5; i++) {
        int cur = edict->s.surfaces[25 + i];

        if ((cur & 63) >= 57 && (cur & 63) <= 62) {
            if (cur == 57 || cur == 253) {
                return true; // destroyed already
            }
            edict->s.surfaces[25 + i] = 0; // the earlier stages: this one takes them all
            cur                       = 0;
        }
        if (!cur && slot < 0) {
            slot = i;
        }
    }
    if (slot < 0) {
        slot = 4; // five body craters: the newest gives way
    }

    if (headgear) {
        if (!WearingHelmet()) {
            // headgear that is plain geometry on this model, or registered under a surface name it does not have
            // (german_elite_ss_officer: sethelmet "officercap", the mesh is "officerhat", so his cap never came off)
            static const char *gear[] = {"outside", "us_helmet", "hat", "creasecap", "camocover", "helmet", "officerhat", "officercap",
                                         "officer_hat", "ssncocap", "brit_beret", "bob_helmet_camo", "woolcap", "inside", "us_helmet_inside"};
            int                k;

            for (k = 0; k < (int)ARRAY_LEN(gear); k++) {
                int sn = gi.Surface_NameToNum(edict->tiki, gear[k]);

                if (sn >= 0 && !(edict->s.surfaces[sn] & MDL_SURFACE_NODRAW)) {
                    m_sHelmetSurface1 = gear[k];
                    m_sHelmetSurface2 = "";
                    if (k == 0 && gi.Surface_NameToNum(edict->tiki, "inside") >= 0) {
                        m_sHelmetSurface2 = "inside";
                    } else if (k == 11 && gi.Surface_NameToNum(edict->tiki, "us_helmet_inside") >= 0) {
                        m_sHelmetSurface2 = "us_helmet_inside";
                    }
                    break;
                }
            }
        }
        if (WearingHelmet()) {
            ProcessEvent(EV_Sentient_PopHelmet);
        }
    }
    CoopGoreDisfigureHead(); // what is left of the skin: the mod's own bloodied face
    m_bCoopHeadGore               = qtrue;

    // The skull opens on the side that was hit (user 2026-12-23): by the rounds this head took, else by where the blow
    // came from. From the front, from behind or evenly: one side for this man. The byte carries it, so every player, the
    // corpse and a head that comes off later show the same one. 57 = his left, 253 (code 19) = his right.
    side = m_iCoopHeadScore > 0 ? m_fCoopHeadSide / m_iCoopHeadScore : 0.0f;
    if (!m_iCoopHeadScore && (vDir.length() > 0.01f || attacker)) {
        Vector vFrom = vDir.length() > 0.01f ? vDir * -1.0f : attacker->centroid - centroid;

        GetTagPositionAndOrientation(t, &o);
        vFrom.normalize();
        side = DotProduct(vFrom, o.axis[2]);
    }
    if (fabs(side) < 0.2f) {
        side = (entnum & 1) ? 1.0f : -1.0f;
    }
    edict->s.surfaces[25 + slot] = (byte)(side > 0.0f ? 57 : 253);

    GetTagPositionAndOrientation(t, &o);
    vHead = Vector(o.origin) + Vector(o.axis[0]) * 5.0f;
    // a wound patch or an eye hanging on the old face
    for (i = 0; i < 12; i++) {
        if (m_pCoopWoundProp[i] && m_pCoopWoundProp[i]->edict->s.parent == entnum
            && (m_pCoopWoundProp[i]->edict->s.tag_num & TAG_MASK) == t) {
            m_pCoopWoundProp[i]->PostEvent(EV_Remove, 0);
            m_pCoopWoundProp[i] = NULL;
        }
    }
    if (vDir.length() < 0.01f) {
        vDir = attacker ? vHead - attacker->centroid : Vector(o.axis[1]) * -1.0f; // from the front
    }
    vDir.normalize();
    CoopGoreThrowChunks(vHead, vDir, 4, "models/fx/coop_gorechunk.tik", 0.8f);
    CoopWallBloodFx(attacker, HITLOC_TORSO_UPPER, MOD_BULLET, vHead, vDir, 150.0f);
    if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
        gi.Printf("^~^~^ HEADSTAGE ent=%d stage=%d slot=%d side=%s (%.2f) model=%s dead=%d\n", entnum, stage, 25 + slot,
                  side > 0.0f ? "left" : "right", side, model.c_str(), IsDead());
    }
    return true;
}

// [C3 decap, user 2026-12-18] THE NECK: the head (Bip01 Head and everything on it - a helmet or cap goes with it) flies
// as a limb piece capped underneath (torn neck, bone stub, wet soak running up over the face); the body keeps a capped,
// soaked neck stump with a drip and a pool. Dead only: called from CoopGoreTryDecapitate after its own gates (weapon,
// chance, per-frame budget). The renderer draws both ends from the bone weights - no per-model art, no surface names.
void Sentient::CoopNeckSplit(int meansofdeath)
{
    int prev = CoopLimbBits(), i;

    if ((prev & (COOP_LIMB_NECKBIT | COOP_LIMB_WAISTBIT)) || gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[COOP_LIMB_NECK]) < 0) {
        return;
    }
    // [C3 decap, QA gal33c] a registered helmet / cap pops FIRST, as its own HelmetObject: the head piece copies the
    // surfaces already hidden. Popped later (the engine's head-hit pop runs after the kill) it left two - one on the
    // flying head and one thrown off the body.
    if (WearingHelmet()) {
        ProcessEvent(EV_Sentient_PopHelmet);
    }
    edict->s.surfaces[30] |= 0x08;
    CoopLimbCleanAttachments(COOP_LIMB_NECKBIT); // a wound prop or a HelmetObject riding the head tags
    for (i = 0; i < 2; i++) {
        if (m_pCoopLimbDrip[i]) {
            const char *tn = gi.Tag_NameForNum(edict->tiki, m_pCoopLimbDrip[i]->edict->s.tag_num & TAG_MASK);
            if (tn && CoopLimbTagInCut(tn, COOP_LIMB_NECKBIT)) {
                m_pCoopLimbDrip[i]->PostEvent(EV_Remove, 0);
                m_pCoopLimbDrip[i] = NULL;
            }
        }
    }
    CoopLimbThrow(COOP_LIMB_NECK, prev, qtrue);
    {
        // [gore109 coop_headDamage] skull and meat chips off the destroyed head (the head piece's damage: CoopLimbGib)
        static cvar_t *pHD = NULL;
        int            t   = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[COOP_LIMB_NECK]);

        if (!pHD) {
            pHD = gi.Cvar_Get("coop_headDamage", "1", CVAR_ARCHIVE);
        }
        if (pHD->integer && t >= 0) {
            orientation_t o;
            Vector        dir = Vector(G_CRandom(1.0f), G_CRandom(1.0f), 0.6f);
            GetTagPositionAndOrientation(t, &o);
            dir.normalize();
            CoopGoreThrowChunks(Vector(o.origin) + Vector(o.axis[0]) * 5.0f, dir, 2 + (G_Random() < 0.5f ? 1 : 0),
                                "models/fx/coop_gorechunk.tik", 0.55f);
        }
    }
    CoopGoreBloodBurst(COOP_LIMB_NECKBIT);
    CoopLimbAttachDrip(COOP_LIMB_NECK, qtrue);
    m_bCoopHeadGore = qtrue; // the face logic must not re-skin a head that is gone
    {
        static cvar_t *pDbg = NULL;
        if (!pDbg) {
            pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0);
        }
        if (pDbg->integer) {
            gi.Printf("^~^~^ LIMBNECK ent=%d mod=%d prev=%d t=%.2f\n", entnum, meansofdeath, prev, level.time);
        }
    }
}

// The blood of a cut or a blast (dismember C2): a CUT leaves a pool under the stump and a splash or two beside it, and a
// few spatters on whatever stands within ~160 u the way the hit pushed him; a BLAST throws a wide spray on the ground
// around him and 5-7 spatters, with runs, on the walls, props and vehicles within ~240 u in the blast direction.
// coop_limbBlood 0 / com_blood 0 = off. Per event <= 15 marks (11 + the near ring's 4), per frame <= 24 (G_CoopBloodMark).
void Sentient::CoopGoreBloodBurst(int bits)
{
    static cvar_t *pOn = NULL, *pDbg = NULL;
    Vector         c, stump, away, d;
    orientation_t  o;
    trace_t        tr;
    int            i, k, first = -1, nGround, nWall, laid = 0;
    float          push = m_fCoopLimbPush, range;
    qboolean       blast = m_bCoopLimbBlast;

    if (!pOn) {
        pOn  = gi.Cvar_Get("coop_limbBlood", "1", CVAR_ARCHIVE);
        pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }
    if (!com_blood->integer || !pOn->integer) {
        return;
    }
    for (i = 0; i < COOP_LIMB_CUTS; i++) {
        if ((bits & (1 << i)) && (first < 0 || (i < 8 && first >= 8))) {
            first = i;
        }
    }
    if (bits & COOP_LIMB_WAISTBIT) {
        first = COOP_LIMB_WAIST; // the waist outranks any limb
    }
    if (bits & COOP_LIMB_NECKBIT) {
        first = COOP_LIMB_NECK; // [C3 decap] the neck stump
    }
    c     = centroid;
    stump = c;
    if (first >= 0 && (k = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[first])) >= 0) {
        GetTagPositionAndOrientation(k, &o);
        stump = Vector(o.origin);
    }
    away    = c - m_vCoopLimbFrom;
    away[2] = 0.0f;
    if (away.length() < 0.01f) {
        away = Vector(G_CRandom(1.0f), G_CRandom(1.0f), 0.0f);
    }
    away.normalize();

    // the ground: a pool under the stump (cut) or a wide spray around him (blast)
    if (first >= 0) {
        Event *e = new Event(EV_Sentient_CoopLimbPoolGrow); // [dismember-60] the spreading stump pool
        e->AddInteger(1);
        e->AddInteger(first);
        PostEvent(e, 0.25f);
    }
    if (!blast) {
        tr = G_Trace(stump + Vector(0, 0, 8), vec_zero, vec_zero, stump - Vector(0, 0, 128), this, MASK_DEADSOLID, qfalse,
                     "CoopGoreBloodBurst_pool");
        G_CoopDrawnFloor(tr);
        if (CoopBloodTraceOk(tr) && tr.plane.normal[2] > 0.5f) {
            Decal *pool = new Decal;
            pool->setShader("coop_limbbloodpool");
            pool->setColor(0.19f, 0.012f, 0.008f);
            pool->setOrigin(Vector(tr.endpos) + Vector(tr.plane.normal) * 0.25f);
            pool->setDirection(tr.plane.normal);
            pool->setOrientation("random");
            pool->setRadius(11.0f + G_Random(5.0f));
            laid++;
        }
    }
    if (blast) {
        // [dismember-67] the wide blast pool goes down where the body comes to REST (1.6 s on), not where he stood
        Event *e = new Event(EV_Sentient_CoopLimbPoolGrow);
        e->AddInteger(0);
        e->AddInteger(-1);
        PostEvent(e, 1.6f);
    }
    if (0) {
        tr = G_Trace(c + Vector(0, 0, 8), vec_zero, vec_zero, c - Vector(0, 0, 160), this, MASK_DEADSOLID, qfalse,
                     "CoopGoreBloodBurst_blastpool");
        G_CoopDrawnFloor(tr);
        if (CoopBloodTraceOk(tr) && tr.plane.normal[2] > 0.5f) {
            for (k = 0; k < 2; k++) {
                Decal *pool = new Decal;
                Vector off  = k ? away * (6.0f + G_Random(8.0f)) : vec_zero;
                pool->setShader("coop_limbbloodpool");
                pool->setColor(0.19f, 0.012f, 0.008f); // one layer dark red, the overlap near-black: on snow a 0.06 pool was a black hole (cu42)
                pool->setOrigin(Vector(tr.endpos) + off + Vector(tr.plane.normal) * 0.25f);
                pool->setDirection(tr.plane.normal);
                pool->setOrientation("random");
                pool->setRadius(k ? 16.0f + G_Random(6.0f) : 24.0f + G_Random(8.0f));
                laid++;
            }
        }
    }
    nGround = blast ? 4 + (int)G_Random(2.99f) : 2;
    for (k = 0; k < nGround; k++) {
        float yaw = G_CRandom(blast ? 110.0f : 40.0f), dist = (blast ? 25.0f + G_Random(100.0f) * push : 8.0f + G_Random(26.0f));
        vec3_t r;
        RotatePointAroundVector(r, Vector(0, 0, 1), away, yaw);
        d  = c + Vector(r) * dist;
        // from his chest height down: a start inside a rubble bank's slope was startsolid and lost the mark
        tr = G_Trace(Vector(d[0], d[1], c[2] + 24.0f), vec_zero, vec_zero, Vector(d[0], d[1], c[2] - 160.0f), this,
                     MASK_DEADSOLID, qfalse, "CoopGoreBloodBurst_ground");
        G_CoopDrawnFloor(tr);
        if (CoopBloodTraceOk(tr) && tr.plane.normal[2] > 0.5f
            && G_CoopBloodMark(Vector(tr.endpos), Vector(tr.plane.normal), Vector(r), blast ? (k & 1 ? 0 : 2) : 2,
                               blast ? 26.0f + 22.0f * push + G_Random(10.0f) : 13.0f + G_Random(6.0f), 0)) {
            laid++;
        }
    }
    // walls, props, vehicles: outward along the push
    nWall = blast ? 5 + (int)G_Random(2.99f) : 3;
    range = blast ? 240.0f : 160.0f;
    for (k = 0; k < nWall; k++) {
        vec3_t r;
        RotatePointAroundVector(r, Vector(0, 0, 1), away, G_CRandom(blast ? 80.0f : 35.0f));
        d    = Vector(r);
        d[2] = blast ? G_CRandom(0.25f) + 0.1f : G_CRandom(0.2f);
        d.normalize();
        tr = G_Trace(c + d * 4.0f, vec_zero, vec_zero, c + d * range, this, CONTENTS_SOLID, qfalse, "CoopGoreBloodBurst_wall");
        if (!CoopBloodTraceOk(tr)) {
            continue;
        }
        {
            float frac = tr.fraction, rad, power = blast ? 0.5f + 0.5f * push : 0.6f;
            int   type = (frac > 0.65f) ? 0 : (G_Random() < 0.5f ? 2 : 1);
            int   runs = (fabs(tr.plane.normal[2]) < 0.3f && type != 0 && G_Random() < 0.5f) ? 1 + (int)G_Random(1.99f) : 0;
            rad        = (blast ? 30.0f : 22.0f) * (0.75f + 0.5f * power) * (1.2f - 0.5f * frac) * (0.85f + 0.3f * G_Random());
            if (G_CoopBloodMark(Vector(tr.endpos), Vector(tr.plane.normal), d, type, rad, runs)) {
                laid++;
                if (pDbg->integer) {
                    gi.Printf("^~^~^ LIMBBLOOD wall ent=%d at (%.0f %.0f %.0f) n=(%.2f %.2f %.2f) dist=%.0f type=%d r=%.0f runs=%d hit=%d\n",
                              entnum, tr.endpos[0], tr.endpos[1], tr.endpos[2], tr.plane.normal[0], tr.plane.normal[1],
                              tr.plane.normal[2], tr.fraction * range, type, rad, runs, tr.ent ? tr.ent->s.number : -1);
                }
            }
        }
    }
    // [dismember C3, user 2026-12-18 "blood on nearby objects"] THE NEAR RING: the push cone above leaves a wall right
    // beside the blast clean whenever the push points elsewhere (g09w: the soldier backed against a rock face, nothing
    // on it). 8 short traces all round him from CHEST height (45 u - a blast throws blood out from the torso), each
    // pitched between a little down and a little up, so the marks land ~20-70 u up a near-vertical face within ~80 u;
    // 24-40 u marks with runs (14-24 u marks at 20-30 u did not read in g09w). Blasts only, at most COOP_RING_MAX
    // marks, and they share G_CoopBloodMark's per-frame cap.
    if (blast) {
        const int   COOP_RING_MAX = 4;
        const float ringRange     = 80.0f;
        float       yaw0          = G_Random(45.0f);
        int         ring          = 0;
        Vector      chest(origin[0], origin[1], origin[2] + 45.0f);
        for (k = 0; k < 8 && ring < COOP_RING_MAX; k++) {
            float yaw = DEG2RAD(yaw0 + 45.0f * k);
            d         = Vector(cos(yaw), sin(yaw), -0.3f + 0.55f * G_Random());
            d.normalize();
            tr = G_Trace(chest, vec_zero, vec_zero, chest + d * ringRange, this, CONTENTS_SOLID, qfalse, "CoopGoreBloodBurst_ring");
            if (!CoopBloodTraceOk(tr) || fabs(tr.plane.normal[2]) >= 0.3f) {
                continue; // nothing there, or floor / ceiling (the ground spray covers the floor)
            }
            {
                float frac = tr.fraction;
                int   type = G_Random() < 0.5f ? 2 : 1;
                int   runs = 1 + (G_Random() < 0.5f ? 1 : 0);
                float rad  = 24.0f + 12.0f * (1.0f - frac) + G_Random(4.0f);
                if (G_CoopBloodMark(Vector(tr.endpos), Vector(tr.plane.normal), d, type, rad, runs)) {
                    laid++;
                    ring++;
                    if (pDbg->integer) {
                        gi.Printf("^~^~^ LIMBBLOOD ring ent=%d at (%.0f %.0f %.0f) n=(%.2f %.2f %.2f) dist=%.0f type=%d r=%.0f runs=%d\n",
                                  entnum, tr.endpos[0], tr.endpos[1], tr.endpos[2], tr.plane.normal[0], tr.plane.normal[1],
                                  tr.plane.normal[2], frac * ringRange, type, rad, runs);
                    }
                }
            }
        }
    }
    if (pDbg->integer) {
        gi.Printf("^~^~^ LIMBBLOOD ent=%d blast=%d marks=%d push=%.2f\n", entnum, blast ? 1 : 0, laid, push);
    }
}

void Sentient::CoopLimbCut(int bits, Entity *attacker, int meansofdeath, qboolean corpse)
{
    static cvar_t *pDying = NULL, *pBleed = NULL, *pDbg = NULL;
    int            first = -1, i, kind;
    qboolean       tipOnly = (bits & 0xff) ? qfalse : qtrue;

    if (!pDying) {
        pDying = gi.Cvar_Get("coop_limbDying", "1", CVAR_ARCHIVE);
        pBleed = gi.Cvar_Get("coop_limbBleedTime", "10", CVAR_ARCHIVE);
        pDbg   = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }
    {
        int prev = CoopLimbBits();

        edict->s.surfaces[31] |= (byte)(bits & 0xff);
        edict->s.surfaces[30] |= (byte)(((bits >> 8) & 0xf) << 4);
        CoopLimbCleanAttachments(bits);
        for (i = 0; i < COOP_LIMB_CUTS; i++) { // C2: what came off flies (a bullet-taken hand / foot is gone, not thrown)
            if ((bits & (1 << i)) && (i < 8 || m_bCoopLimbBlast)) {
                CoopLimbThrow(i, prev, corpse);
            }
        }
        CoopGoreBloodBurst(bits);
    }

    // the jet goes on the biggest wound: a hip or shoulder, then a knee or elbow, then a wrist or ankle
    for (i = 0; i < COOP_LIMB_CUTS; i++) {
        if (!(bits & (1 << i))) {
            continue;
        }
        if (first < 0 || (i < 8 && first >= 8) || (i < 8 && !(i & 1) && (first & 1))) {
            first = i;
        }
    }
    m_fCoopLimbBleedT = pBleed->value - 3.0f + G_Random(6.0f);
    if (tipOnly) {
        m_fCoopLimbBleedT *= 2.5f; // a hand or foot: a smaller vessel, a longer clock
    }
    if (m_bCoopLimbFatal) {
        m_fCoopLimbBleedT = 0.1f; // the DYING script reads < 0.5 as "dead on the spot"
    }
    if (m_fCoopLimbBleedT < 4.0f && !m_bCoopLimbFatal) {
        m_fCoopLimbBleedT = 4.0f;
    } else if (m_fCoopLimbBleedT > 60.0f) {
        m_fCoopLimbBleedT = 60.0f;
    }
    if (first >= 0) {
        CoopLimbOpenStump(first, attacker, meansofdeath);
        CoopLimbAttachDrip(first, corpse); // every new stump oozes, the biggest first
    }
    for (i = 0; i < COOP_LIMB_CUTS; i++) {
        if ((bits & (1 << i)) && i != first) {
            CoopLimbAttachDrip(i, corpse);
        }
    }
    for (i = 8; i < COOP_LIMB_CUTS && !m_bCoopLimbBlast; i++) { // a shot-off hand / foot is OBLITERATED: small pieces
        int           t;
        orientation_t o;

        if (!(bits & (1 << i)) || (t = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[i])) < 0) {
            continue;
        }
        GetTagPositionAndOrientation(t, &o);
        CoopGoreThrowChunks(Vector(o.origin), Vector(0, 0, 1), 3, "models/fx/coop_gorechunk.tik", 0.45f);
    }
    m_fCoopGoreDamage += tipOnly ? 120.0f : 250.0f; // the uniform reads soaked
    CoopGoreUpdateSkinTier();

    if (pDbg->integer) {
        gi.Printf(
            "^~^~^ LIMBCUT ent=%d bits=%d now=%d mod=%d corpse=%d attacker=%d t=%.2f\n",
            entnum,
            bits,
            CoopLimbBits(),
            meansofdeath,
            corpse ? 1 : 0,
            attacker ? attacker->entnum : -1,
            level.time
        );
    }

    if (!corpse && !m_bCoopLimbDying && pDying->integer && !IsDead() && health > 0) {
        int now = CoopLimbBits();

        // 0 arm, 1 leg, 2 hand only, 3 foot only: the script picks the collapse
        kind = (now & 0xf0) ? 1 : ((now & 0x0f) ? 0 : ((now & 0xc00) ? 3 : 2));
        m_bCoopLimbDying = qtrue;
        edict->s.surfaces[30] |= 2; // DYING: the cgame cue slot (REPORT.md "Encoding")
        if (IsSubclassOfActor()) {
            // no pain state from this hit (EV_Pain comes later in ArmorDamage) or any other: the DYING script's
            // anim_scripted owns his body from the next frame, and a pain anim would stand him up on the stump
            static_cast<Actor *>(this)->m_bNoLongPain = true;
            // drop every higher think level now (attack, curious, pain...): anim_scripted only replaces the IDLE
            // think, so the DYING script's first anim waited 4-7 s for the attack state to let go while he stood on
            // the stump (dismember-32). Actor::Killed uses the same two calls.
            static_cast<Actor *>(this)->ClearThinkStates();
            static_cast<Actor *>(this)->SetThinkState(THINKSTATE_IDLE, THINKLEVEL_IDLE);
        }
        try {
            // which side lost it (0 right, 1 left): a man losing a leg falls toward the missing support (dismember-33).
            // Bits: 0-1 R arm, 2-3 L arm, 4-5 R leg, 6-7 L leg, 8 R hand, 9 L hand, 10 R foot, 11 L foot
            int side = (kind == 1) ? ((now & 0xc0) && !(now & 0x30) ? 1 : 0)
                     : (kind == 3) ? ((now & 0x800) && !(now & 0x400) ? 1 : 0)
                     : (kind == 0) ? ((now & 0x0c) && !(now & 0x03) ? 1 : 0)
                                   : ((now & 0x200) && !(now & 0x100) ? 1 : 0);
            Event parms(EV_Listener_ExecuteScript, 6);
            parms.AddEntity(this);
            parms.AddEntity(attacker ? attacker : (Entity *)world);
            parms.AddInteger(kind);
            parms.AddFloat(m_fCoopLimbBleedT);
            parms.AddInteger(meansofdeath);
            parms.AddInteger(side);
            Director.ExecuteThread("coop_mod/dismember.scr", "dying", parms);
        } catch (ScriptException& exc) {
            gi.Printf("^~^~^ LIMBCUT dying script failed: %s\n", exc.string.c_str());
        }
    }
}

void Sentient::EventCoopArteryBeat(Event *ev)
{
    if (ev->GetInteger(1) != m_iCoopArteryGen || !m_iCoopArteryStage) {
        return;
    }
    if (level.time >= m_fCoopArteryStageEnd - 0.01f) {
        CoopArteryEnterStage(m_iCoopArteryNext);
    } else {
        CoopArteryPulse();
    }
}

void Sentient::EventCoopGoreGibMark(Event *ev)
{
    float window = 2.0f;

    if (ev->NumArgs() > 0) {
        window = ev->GetFloat(1);
        if (window <= 0.0f) {
            window = 2.0f;
        }
    }
    m_bCoopGoreGibMark     = qtrue;
    m_fCoopGoreGibMarkTime = level.time + window;
}

// HZM coop [user 2026-09-03] - the script-side forced-decap mark ("gore_decap"). See the event
// declaration for why this exists. One-shot: CoopGoreTryDecapitate reads it and clears it. The only
// two call sites of that function are the killing blow (ArmorDamage, :1945) and a hit into a corpse
// (CoopGoreCorpseDamage, :3493), and ArmorDamage returns at IsDead() (:1537) before the living
// pipeline - so the first read after a mark is always the killing blow, and a mark on a man who
// survives simply expires.
void Sentient::EventCoopGoreDecapMark(Event *ev)
{
    float window = 2.0f;

    if (ev->NumArgs() > 0) {
        window = ev->GetFloat(1);
        if (window <= 0.0f) {
            window = 2.0f;
        }
    }
    m_bCoopGoreDecapForce     = qtrue;
    m_fCoopGoreDecapForceTime = level.time + window;
}

/*
=============
Sentient::CoopAuditHeldWeapon

HZM coop [user 2026-09-09, bug-2546] "many guards running around with no weapons in their hands but
pose like they are holding them" (m4l3, live). This is the FOURTH report of that exact shape -
bug-1957, bug-1971 and bug-2009 each found and fixed a different PRODUCER, and none of the three
installed an invariant, which is why it keeps coming back wearing a new cause.

THE INVARIANT: A WEAPON IN activeWeaponList IS A WEAPON IN A HAND. Everything downstream already
believes it - Actor::EventGetWeapon reads the active slot, every retail anim script switches on the
weapongroup that slot produces, and the engine's "is he armed" test is an INVENTORY test - so an
active weapon that is parented to nothing poses the actor armed while his hands are empty and he
keeps running the armed think. Measured in the 2026-09-09 log: wp=mp40 wg=mp40 on the very guards
the user was looking at, i.e. the slot is populated and only the attachment is missing.

Weapon::AttachGun leaves precisely that state, silently, with the model still hidden by the DetachGun
at the top of the function, when owner->edict->tiki is NULL as the give lands - which spawner-built AI
can hit - or when Tag_NumForName misses (that one at least warns, though only under `developer`).

So stop chasing producers and re-assert the invariant. One float compare per sentient per frame in
the healthy case, a real check ONCE PER TWO SECONDS, and a line in the log naming the weapon and the
tag when it fires - so the next playtest tells us which producer it was instead of us inferring it.

WHY THE HEAL SUCCEEDS RATHER THAN LOOPING, which is not obvious and is load-bearing: Actor::Think
returns at `if (!edict->tiki)` (actor.cpp:8148) eleven lines above the call site, so the tiki-NULL
producer has ALREADY healed by the time any audit tick can run - the actor now has a model and the
tag resolves. And AttachGun reassigns current_attachToTag = attachToTag_main unconditionally
(weapon.cpp:3689), seeded "tag_weapon_right" in the Weapon constructor with no shipped .tik
overriding it, so the empty-tag branch is the HOLSTER-tag case and this call never takes it.

DELIBERATELY NOT APPLIED TO PLAYERS. Sentient::Holster(qtrue) does NOT clear the active slot for a
player - it sets PutAway and lets the state machine park the gun - and a gun whose TIK carries no
holster tag is MEANT to disappear while holstered (AttachGun returns early with the model hidden,
parent ENTITYNUM_NONE). Healing that would shove a deliberately-stowed weapon back into the hands.
Actor::Holster deactivates the slot outright, so an actor never has that ambiguity.

DELIBERATELY NOT A REATTACH WHEN THE GUN IS PARENTED TO SOMETHING ELSE. A turret or vehicle mount
is a legitimate owner; only "attached to nothing at all" is the defect. NOTE THE GAP THIS LEAVES: a
gun parked on the actor's OWN holster tag while still in activeWeaponList passes this test, and that
is bug-1971's reported symptom ("gun on their back, posed as if holding it"). This invariant covers
the fourth recurrence of the family, not the third.

WHAT IT CANNOT DISTURB, swept 2026-09-09 across surrender, disarm, turrets, death and scene actors:
every path that makes a LIVE actor non-combatant either NULLS the slot or LEAVES THE GUN ATTACHED,
and there is no third outcome. Surrender is `local.actor holster` (officer.scr:5377) -> Actor::Holster
-> DeactivateWeapon -> activeWeaponList[hand] = NULL (sentient_combat.cpp:776), so the audit returns
at !weap before it reads anything else. The shot-out-of-hands sidearm swap (bug-2170) is
Holster/RemoveWeapons/giveItem/Unholster in straight-line C++ with no yield, so Think cannot be
entered inside the window. `gun "none"` (36 sites), takeall/FreeInventory, dropitems, the MG42 mount
(Actor::Begin_MachineGunner -> Holster(), actor_machinegunner.cpp:98), POW scripts, the disguise
think states and wounded.scr all null the slot the same way.
=============
*/
void Sentient::CoopAuditHeldWeapon(void)
{
    Weapon *weap;

    if (IsSubclassOfPlayer() || deadflag || !edict->tiki) {
        return;
    }

    if (level.time < m_fCoopWeapAuditTime) {
        return;
    }
    m_fCoopWeapAuditTime = level.time + 2.0f;

    weap = GetActiveWeapon(WEAPON_MAIN);
    if (!weap) {
        return;
    }

    // [vet 2026-09-09] WEAPON_LOWERING was dead when this was written - the enum exists at
    // weapon.h:71 and nothing in the tree assigns it - so HOLSTERED was carrying the whole test.
    // WEAPON_RELOADING is the state that is real (weapon.cpp:4416) and was missing: AttachToOwner
    // ends in ForceIdle -> SetWeaponIdleAnim -> StopAnimating, which drops the pending
    // EV_Weapon_DoneReloading, the only caller of SetShouldReload(qfalse). Only reachable on an
    // actor whose gun is already unattached, but it costs one comparison to exclude.
    if (weap->GetState() == WEAPON_HOLSTERED || weap->GetState() == WEAPON_RELOADING) {
        return;
    }

    if (weap->edict->s.parent != ENTITYNUM_NONE) {
        return;
    }

    // [vet 2026-09-09] DO NOT ATTEMPT A HEAL WE KNOW WILL FAIL VISIBLY. Entity::attach returns
    // false silently once the parent holds MAX_MODEL_CHILDREN (entity.cpp:3877/3898), but
    // AttachGun has already set attached = true and calls showModel() + setOrigin() regardless
    // (weapon.cpp:3728-3736) - so on that branch the heal turns a HIDDEN gun into a VISIBLE
    // UNPARENTED one at a stale origin, and then flickers it, which is strictly worse than the
    // defect being fixed. Shipped per-actor budget lands near 12 of the 16 (8 gore wound props +
    // drip + held + holstered + a cooked grenade), so this is insurance rather than a known path.
    if (numchildren >= MAX_MODEL_CHILDREN) {
        gi.Printf(
            "^~^~^ WEAPHEAL actor=%d '%s' held '%s' unattached but at the %d-child cap - not attempted t=%.1f\n",
            entnum, TargetName().c_str(), weap->model.c_str(), MAX_MODEL_CHILDREN, level.time
        );
        m_fCoopWeapAuditTime = level.time + 3600.0f;
        return;
    }

    gi.Printf(
        "^~^~^ WEAPHEAL actor=%d '%s' held '%s' attached to nothing (tag '%s', state %d) - re-attaching t=%.1f\n",
        entnum,
        TargetName().c_str(),
        weap->model.c_str(),
        weap->GetCurrentAttachToTag().c_str(),
        (int)weap->GetState(),
        level.time
    );

    weap->AttachToOwner(WEAPON_MAIN);

    // [vet 2026-09-09] THE POSTCONDITION, and the one guard the safety audit said it would actually
    // ship. AttachToOwner ends in ForceIdle, which stamps weaponstate = WEAPON_READY (weapon.cpp:4147)
    // whether or not AttachGun attached anything - so a weapon that CANNOT be healed comes back
    // through every test above and re-detects forever, logging an ungated Com_Printf line every two
    // seconds for the life of the map (and on a listen server, into the host's own console, one
    // unbuffered write each under logfile 2). Re-reading the field the audit already keys on turns
    // an unbounded stream into ONE line per producer, which is all the diagnosis needs.
    if (weap->edict->s.parent == ENTITYNUM_NONE) {
        gi.Printf(
            "^~^~^ WEAPHEAL actor=%d '%s' re-attach FAILED (tag '%s' did not resolve) - not retried\n",
            entnum, TargetName().c_str(), weap->GetCurrentAttachToTag().c_str()
        );
        m_fCoopWeapAuditTime = level.time + 3600.0f;
    }
}

// HZM coop - BLOOD TRAIL. A wounded (health below a fraction of max) AI that is MOVING drips ground
// blood splats behind it, reusing the engine's own feet-splat from AddBloodSpurt (floor trace + a 1-frame
// Decal carrying the AI's GetBloodSplatName() shader; persistence is the client's auto-recycled mark pool,
// so this is cheap and needs no cgame change). Called per-frame from Actor::Think (AI only - players are
// not Actors). Self-throttled by time + distance so droplets are spaced along the path, not a smear.
void Sentient::TryDropBloodTrail(void)
{
    cvar_t *pVar;
    str     splat;
    float   frac, interval, mindist, chance, sz, length;
    trace_t trace;
    Vector  dir, start;

    if (!com_blood->integer) {
        return;
    }

    pVar = gi.Cvar_Get("coop_bloodTrail", "1", CVAR_ARCHIVE);
    if (!pVar->integer) {
        return;
    }

    // alive only
    if (health <= 0 || max_health <= 0) {
        return;
    }

    // wounded only
    pVar = gi.Cvar_Get("coop_bloodTrailHealthFrac", "0.5", CVAR_ARCHIVE);
    frac = pVar->value;
    if (frac <= 0.0f || frac > 1.0f) { frac = 0.5f; }
    if (health > max_health * frac) {
        return;
    }

    // HZM coop [user 07-29] SEVERITY SCALING. The gates below were flat, so a man at 95% of the wound
    // threshold bled exactly as hard as one seconds from death - and a DBNO player, whom the script pins
    // at `healthonly 100` against a 750 max (13% health), dripped at the same sparse rate as a scratch.
    // Worse for DBNO specifically: the distance gate is 56 units and a downed crawl covers that slowly,
    // so the trail read as essentially absent exactly when the player is most obviously bleeding out.
    //
    // Deliberately NOT written as a DBNO special case. The engine has no per-player DBNO flag at all
    // (nothing in fgame knows about it - it is script state), so a special case would have meant new
    // engine/script plumbing and four exit paths to keep in sync, each one a chance to leave a player
    // stuck bleeding. Scaling by how hurt you are needs none of that, covers DBNO because DBNO IS the
    // low-health case, and makes ordinary wounds escalate as they worsen - which is the effect the user
    // actually described wanting.
    //
    // sev: 0 at the wound threshold, 1 at death's door. coop_bloodTrailScale 0 restores the flat gates.
    {
        float hfrac, sev, k;

        pVar = gi.Cvar_Get("coop_bloodTrailScale", "1", CVAR_ARCHIVE);
        k    = pVar->value;
        if (k < 0.0f) { k = 0.0f; }
        if (k > 1.0f) { k = 1.0f; }

        hfrac = (max_health > 0.0f) ? (health / max_health) : 1.0f;
        sev   = (frac > 0.0f) ? ((frac - hfrac) / frac) : 0.0f;
        if (sev < 0.0f) { sev = 0.0f; }
        if (sev > 1.0f) { sev = 1.0f; }
        sev *= k;

        // time gate - down to 30% of the configured interval at full severity
        pVar     = gi.Cvar_Get("coop_bloodTrailInterval", "0.45", CVAR_ARCHIVE);
        interval = pVar->value * (1.0f - 0.70f * sev);
        if (interval < 0.1f) { interval = 0.1f; }
        if (level.time < m_fNextBloodTrailTime) {
            return;
        }

        // distance gate - down to 25% at full severity, which is what makes a slow DBNO crawl leave a
        // continuous trail instead of an occasional isolated splat
        pVar    = gi.Cvar_Get("coop_bloodTrailDist", "56", CVAR_ARCHIVE);
        mindist = pVar->value * (1.0f - 0.75f * sev);
        if (mindist < 8.0f) { mindist = 8.0f; }

        m_fCoopBloodSeverity = sev; // handed to the chance roll below
    }
    if ((origin - m_vLastBloodTrailOrigin).lengthSquared() < mindist * mindist) {
        return;
    }

    // advance the gates now so a failed chance roll / missing splat doesn't retry every frame
    m_fNextBloodTrailTime   = level.time + interval;
    m_vLastBloodTrailOrigin = origin;

    splat = GetBloodSplatName();
    if (!splat.length()) {
        return; // AI with no blood splat shader simply leaves no trail
    }

    pVar   = gi.Cvar_Get("coop_bloodTrailChance", "0.8", CVAR_ARCHIVE);
    chance = pVar->value + (1.0f - pVar->value) * m_fCoopBloodSeverity; // -> 1.0 at death's door
    if (G_Random() > chance) {
        return;
    }

    // trace to the floor beneath the AI (same feet-splat geometry as AddBloodSpurt)
    start  = centroid;
    dir    = origin - centroid;
    dir.z -= 50;
    dir.x += G_CRandom(12);
    dir.y += G_CRandom(12);
    length = dir.length();
    dir.normalize();
    dir = dir * (length + 16);

    trace = G_Trace(start, vec_zero, vec_zero, start + dir, NULL, MASK_DEADSOLID, false, "BloodTrail");

    // HZM coop - blood-trail DIAGNOSTIC (coop_bloodDebug 1). The PLAYER's splat rendered as untextured white
    // wedges while the AI's IDENTICAL decal renders red, so log the inputs for BOTH to diff player vs AI:
    // who dropped it, the floor-trace result, the splat shader + its image index (0/invalid would mean an
    // unregistered shader -> white), and the geometry. Lines are ^~^~^-prefixed for qconsole.log parsing.
    {
        cvar_t *pDbg = gi.Cvar_Get("coop_bloodDebug", "0", CVAR_ARCHIVE);
        if (pDbg && pDbg->integer) {
            int imgidx = gi.imageindex(splat.c_str());
            gi.Printf(
                "^~^~^ BLOODTRAIL %s ent=%d splat='%s' imgidx=%d frac=%.2f norm=(%.2f %.2f %.2f) "
                "end=(%.0f %.0f %.0f) cen=(%.0f %.0f %.0f) org=(%.0f %.0f %.0f)\n",
                IsSubclassOfPlayer() ? "PLAYER" : "AI", entnum, splat.c_str(), imgidx, trace.fraction,
                trace.plane.normal[0], trace.plane.normal[1], trace.plane.normal[2],
                trace.endpos[0], trace.endpos[1], trace.endpos[2],
                centroid[0], centroid[1], centroid[2],
                origin[0], origin[1], origin[2]);
        }
    }

    if (trace.fraction < 1) {
        sz = GetBloodSplatSize();
        Decal *decal = new Decal;
        decal->setShader("coop_bloodsplat"); // our depth-biased (polygonOffset) red blood mark - no z-fight flicker
        // tint the mark - without a color the grayscale splat renders WHITE (the "white squares" bug). Match
        // the blood type: red for normal, green/blue for the special-fluid variants.
        if (splat == "greensplat.spr") {
            decal->setColor(0.15f, 0.45f, 0.12f);
        } else if (splat == "bluesplat.spr") {
            decal->setColor(0.12f, 0.20f, 0.55f);
        } else {
            decal->setColor(0.50f, 0.03f, 0.03f); // bloodsplat.spr -> dark blood red
        }
        decal->setOrigin(Vector(trace.endpos) + (Vector(trace.plane.normal) * 0.2f));
        decal->setDirection(trace.plane.normal);
        decal->setOrientation("random");
        decal->setRadius((sz * 0.6f) + G_Random(sz * 0.5f)); // a touch smaller than a hit-splat
    }
}

qboolean Sentient::ShouldBleed(int meansofdeath, qboolean dead)
{
    // Make sure we have a blood model

    if (!blood_model.length()) {
        return false;
    }

    // See if we can bleed now based on means of death

    switch (meansofdeath) {
        // Sometimes bleed (based on time)

    case MOD_BULLET:
    case MOD_CRUSH_EVERY_FRAME:
    case MOD_ELECTRICWATER:

        if (next_bleed_time > level.time) {
            return false;
        }

        break;

        // Sometimes bleed (based on chance)

    case MOD_SHOTGUN:

        if (G_Random() > 0.1) {
            return false;
        }

        break;

        // Never bleed

    case MOD_SLIME:
    case MOD_LAVA:
    case MOD_FIRE:
    case MOD_FLASHBANG:
    case MOD_ON_FIRE:
    case MOD_FALLING:
        return false;
    }

    // Always bleed by default

    return true;
}

// ShouldGib assumes that ShouldBleed has already been called

qboolean Sentient::ShouldGib(int meansofdeath, float damage)
{
    // See if we can gib based on means of death

    switch (meansofdeath) {
        // Always gib

    case MOD_CRUSH_EVERY_FRAME:

        return true;

        break;

        // Sometimes gib

    case MOD_BULLET:

        if (G_Random(100) < damage * 10) {
            return true;
        }

        break;

    case MOD_BEAM:

        if (G_Random(100) < damage * 5) {
            return true;
        }

        break;

        // Never gib

    case MOD_SLIME:
    case MOD_LAVA:
    case MOD_FIRE:
    case MOD_FLASHBANG:
    case MOD_ON_FIRE:
    case MOD_FALLING:
    case MOD_ELECTRICWATER:
        return false;
    }

    // Default is random based on how much damage done

    if (G_Random(100) < damage * 2) {
        return true;
    }

    return false;
}

str Sentient::GetBloodSpurtName(void)
{
    str blood_spurt_name;

    if (blood_model == "fx_bspurt.tik") {
        blood_spurt_name = "fx_bspurt2.tik";
    } else if (blood_model == "fx_gspurt.tik") {
        blood_spurt_name = "fx_gspurt2.tik";
    } else if (blood_model == "fx_bspurt_blue.tik") {
        blood_spurt_name = "fx_bspurt2_blue.tik";
    }

    return blood_spurt_name;
}

str Sentient::GetBloodSplatName(void)
{
    str blood_splat_name;

    if (blood_model == "fx_bspurt.tik") {
        blood_splat_name = "bloodsplat.spr";
    } else if (blood_model == "fx_gspurt.tik") {
        blood_splat_name = "greensplat.spr";
    } else if (blood_model == "fx_bspurt_blue.tik") {
        blood_splat_name = "bluesplat.spr";
    }

    return blood_splat_name;
}

float Sentient::GetBloodSplatSize(void)
{
    float m;

    m = mass;

    if (m < 50) {
        m = 50;
    } else if (m > 250) {
        m = 250;
    }

    // HZM coop - bigger splats so blood reads at a DISTANCE (vanilla 10-16 units was a coin-sized dot,
    // invisible past short range). Now ~20-32 units. Tunable via coop_bloodSplatScale (default 1.0).
    {
        static cvar_t *pBS = NULL;
        float          s;
        if (!pBS) { pBS = gi.Cvar_Get("coop_bloodSplatScale", "1.0", CVAR_ARCHIVE); }
        s = (pBS && pBS->value > 0.05f) ? pBS->value : 1.0f;
        return (20.0f + (m - 50) / 200.0f * 12.0f) * s;
    }
}

str Sentient::GetGibName(void)
{
    str gib_name;

    if (blood_model == "fx_bspurt.tik") {
        gib_name = "fx_rgib";
    } else if (blood_model == "fx_gspurt.tik") {
        gib_name = "fx_ggib";
    }

    return gib_name;
}

int Sentient::NumInventoryItems(void)
{
    return inventory.NumObjects();
}

Item *Sentient::NextItem(Item *item)
{
    Item    *next_item;
    int      i;
    int      n;
    qboolean item_found = false;

    if (!item) {
        item_found = true;
    } else if (!inventory.ObjectInList(item->entnum)) {
        error("NextItem", "Item not in list");
    }

    n = inventory.NumObjects();

    for (i = 1; i <= n; i++) {
        next_item = (Item *)G_GetEntity(inventory.ObjectAt(i));
        assert(next_item);

        if (next_item && next_item->isSubclassOf(InventoryItem) && item_found) {
            return next_item;
        }

        if (next_item == item) {
            item_found = true;
        }
    }

    return NULL;
}

Item *Sentient::PrevItem(Item *item)
{
    Item    *prev_item;
    int      i;
    int      n;
    qboolean item_found = false;

    if (!item) {
        item_found = true;
    } else if (!inventory.ObjectInList(item->entnum)) {
        error("NextItem", "Item not in list");
    }

    n = inventory.NumObjects();

    for (i = n; i >= 1; i--) {
        prev_item = (Item *)G_GetEntity(inventory.ObjectAt(i));
        assert(prev_item);

        if (prev_item && prev_item->isSubclassOf(InventoryItem) && item_found) {
            return prev_item;
        }

        if (prev_item == item) {
            item_found = true;
        }
    }

    return NULL;
}

void Sentient::DropInventoryItems(void)
{
    int   num;
    int   i;
    Item *item;

    if (m_bForceDropHealth) {
        giveItem("ITEMS/item_25_healthbox.tik", 25);
    } else if (skill->integer != 2 && !level.mbNoDropHealth) {
        static cvar_t *ai_health_kar  = gi.Cvar_Get("ai_health_kar", "6", CVAR_CHEAT);
        static cvar_t *ai_health_mp40 = gi.Cvar_Get("ai_health_mp40points", "2", CVAR_CHEAT);

        Weapon *weapon = GetActiveWeapon(WEAPON_MAIN);
        if (weapon) {
            if (!Q_stricmp("rifle", Director.GetString(weapon->GetWeaponGroup()))) {
                level.mHealthPopCount++;
            } else {
                level.mHealthPopCount += ai_health_mp40->integer;
            }

            if (level.mHealthPopCount >= ai_health_kar->integer) {
                giveItem("ITEMS/item_25_healthbox.tik", 25);
                level.mHealthPopCount -= ai_health_kar->integer;
            }
        }
    }

    // Drop any inventory items
    num = inventory.NumObjects();
    for (i = num; i >= 1; i--) {
        item = (Item *)G_GetEntity(inventory.ObjectAt(i));
        if (!item) { continue; } // HZM 07-19 (bug-920): stale slot guard
        // Added in 2.30
        //  Force drop the item when specified
        if (m_bForceDropWeapon && item->IsSubclassOfWeapon()) {
            item->Drop();
            continue;
        }

        if (!m_bDontDropWeapons && !level.mbNoDropWeapons) {
            item->Drop();
            continue;
        }

        if (!item->IsSubclassOfWeapon()) {
            item->Drop();
            continue;
        }

        // HZM coop [flplay98 2026-12-03, user: "when frontline enemies get killed weapon disappears out of their hands"]
        // `dontdropweapons 2` (the Frontline disc soldiers: the disc drops no gun, and nothing in its death state or its
        // death clips takes the gun off him - he falls holding it): the gun he holds stays attached to his hand through
        // the death clip and on the corpse; it goes with the body (FreeInventory when the corpse is removed). The other
        // weapons he carries (not in a hand) are deleted as before. Plain dontdropweapons / level.nodropweapons: unchanged
        if (m_bHzmKeepWeaponsOnCorpse && m_bDontDropWeapons
            && (item == GetActiveWeapon(WEAPON_MAIN) || item == GetActiveWeapon(WEAPON_OFFHAND))) {
            continue;
        }

        item->Delete();
    }
}

qboolean Sentient::PowerupActive(void)
{
    if (poweruptype && this->client) {
        gi.SendServerCommand(edict - g_entities, "print \"You are already using a powerup\n\"");
    }

    return poweruptype;
}

void Sentient::setModel(const char *mdl)
{
    // Rebind all active weapons

    DetachAllActiveWeapons();
    Entity::setModel(mdl);
    AttachAllActiveWeapons();
}

void Sentient::TurnOffShadow(Event *ev)
{
    edict->s.renderfx &= ~RF_SHADOW;
}

void Sentient::TurnOnShadow(Event *ev)
{
    edict->s.renderfx |= RF_SHADOW;
}

void Sentient::Archive(Archiver& arc)
{
    int i;
    int num;

    Animate::Archive(arc);

    arc.ArchiveSafePointer(&m_pNextSquadMate);
    arc.ArchiveSafePointer(&m_pPrevSquadMate);

    inventory.Archive(arc);
    if (arc.Saving()) {
        num = ammo_inventory.NumObjects();
    } else {
        ammo_inventory.ClearObjectList();
    }
    arc.ArchiveInteger(&num);
    for (i = 1; i <= num; i++) {
        Ammo *ptr;

        if (arc.Loading()) {
            ptr = new Ammo;
            ammo_inventory.AddObject(ptr);
        } else {
            ptr = ammo_inventory.ObjectAt(i);
        }
        arc.ArchiveObject(ptr);
    }

    arc.ArchiveFloat(&LMRF);

    arc.ArchiveInteger(&poweruptype);
    arc.ArchiveInteger(&poweruptimer);

    arc.ArchiveVector(&offset_color);
    arc.ArchiveVector(&offset_delta);
    arc.ArchiveFloat(&charge_start_time);
    arc.ArchiveString(&blood_model);

    for (i = 0; i < MAX_ACTIVE_WEAPONS; i++) {
        arc.ArchiveSafePointer(&activeWeaponList[i]);
    }

    newActiveWeapon.Archive(arc);
    arc.ArchiveSafePointer(&holsteredWeapon);
    arc.ArchiveBool(&weapons_holstered_by_code);
    lastActiveWeapon.Archive(arc);

    for (int i = 0; i < MAX_DAMAGE_MULTIPLIERS; i++) {
        arc.ArchiveFloat(&m_fDamageMultipliers[i]);
    }

    arc.ArchiveSafePointer(&m_pVehicle);
    arc.ArchiveSafePointer(&m_pTurret);
    arc.ArchiveSafePointer(&m_pLadder);

    arc.ArchiveString(&m_sHelmetSurface1);
    arc.ArchiveString(&m_sHelmetSurface2);
    arc.ArchiveString(&m_sHelmetTiki);

    arc.ArchiveFloat(&m_fHelmetSpeed);

    arc.ArchiveVector(&gunoffset);
    arc.ArchiveVector(&eyeposition);
    arc.ArchiveInteger(&viewheight);
    arc.ArchiveVector(&m_vViewVariation);
    arc.ArchiveInteger(&means_of_death);

    arc.ArchiveBool(&in_melee_attack);
    arc.ArchiveBool(&in_block);
    arc.ArchiveBool(&in_stun);
    arc.ArchiveBool(&on_fire);
    arc.ArchiveFloat(&on_fire_stop_time);
    arc.ArchiveFloat(&next_catch_on_fire_time);
    arc.ArchiveInteger(&on_fire_tagnums[0]);
    arc.ArchiveInteger(&on_fire_tagnums[1]);
    arc.ArchiveInteger(&on_fire_tagnums[2]);
    arc.ArchiveSafePointer(&fire_owner);

    arc.ArchiveBool(&attack_blocked);
    arc.ArchiveFloat(&attack_blocked_time);

    arc.ArchiveFloat(&max_mouth_angle);
    arc.ArchiveInteger(&max_gibs);

    arc.ArchiveFloat(&next_bleed_time);

    arc.ArchiveBool(&m_bFootOnGround_Right);
    arc.ArchiveBool(&m_bFootOnGround_Left);

    arc.ArchiveObjectPointer((Class **)&m_NextSentient);
    arc.ArchiveObjectPointer((Class **)&m_PrevSentient);

    arc.ArchiveVector(&mTargetPos);
    arc.ArchiveFloat(&mAccuracy);

    arc.ArchiveInteger(&m_Team);
    arc.ArchiveInteger(&m_iAttackerCount);

    arc.ArchiveSafePointer(&m_pLastAttacker);
    arc.ArchiveSafePointer(&m_Enemy);

    arc.ArchiveFloat(&m_fPlayerSightLevel);

    arc.ArchiveBool(&m_bIsDisguised);
    arc.ArchiveBool(&m_bHasDisguise);

    arc.ArchiveInteger(&m_ShowPapersTime);
    arc.ArchiveInteger(&m_iLastHitTime);
    arc.ArchiveInteger(&m_iThreatBias);

    arc.ArchiveBool(&m_bDontDropWeapons);
    arc.ArchiveBool(&m_bIsAnimal);
    arc.ArchiveBool(&m_bForceDropHealth);
    arc.ArchiveBool(&m_bForceDropWeapon);

    if (arc.Loading()) {
        if (WeaponsOut()) {
            Holster(true);
        }
    }

    //
    // Added in OPM
    //
    arc.ArchiveInteger(&iNextLandTime);
}

static bool IsItemName(const char *name)
{
    if (!str::icmp(name, "models/items/camera.tik")) {
        return true;
    } else if (!str::icmp(name, "models/items/binoculars.tik")) {
        return true;
    } else if (!str::icmp(name, "models/items/papers.tik")) {
        return true;
    } else if (!str::icmp(name, "models/items/papers2.tik")) {
        return true;
    }

    return false;
}

void Sentient::ArchivePersistantData(Archiver& arc)
{
    int     i;
    int     num;
    str     name;
    int     amount;
    Item   *item;
    Entity *ent;

    // archive the inventory
    if (arc.Saving()) {
        // remove all special items before persistence
        for (i = inventory.NumObjects(); i > 0; i--) {
            int index;

            index = inventory.ObjectAt(i);
            ent   = G_GetEntity(index);
            if (!ent) { continue; } // HZM 07-19 (bug-920): stale slot guard
            name  = ent->model;

            if (IsItemName(name)) {
                ent->Delete();
            }
        }
        // count up the total number
        num = inventory.NumObjects();
    } else {
        inventory.ClearObjectList();
    }
    // archive the number
    arc.ArchiveInteger(&num);
    // archive each item
    for (i = 1; i <= num; i++) {
        if (arc.Saving()) {
            Entity *ent;

            ent = G_GetEntity(inventory.ObjectAt(i));
            if (ent && ent->isSubclassOf(Item)) {
                item   = (Item *)ent;
                name   = item->model;
                amount = item->getAmount();
            } else {
                error("ArchivePersistantData", "Non Item in inventory\n");
            }
        }

        arc.ArchiveString(&name);
        arc.ArchiveInteger(&amount);

        if (arc.Loading()) {
            item = giveItem(name, amount);
        }

        if (item && item->IsSubclassOfWeapon()) {
            Weapon *pWeap = static_cast<Weapon *>(item);

            item->CancelEventsOfType(EV_Weapon_GiveStartingAmmo);
            if (arc.Saving()) {
                amount = pWeap->ClipAmmo(FIRE_PRIMARY);
            }
            arc.ArchiveInteger(&amount);

            if (arc.Loading()) {
                pWeap->SetAmmoAmount(amount, FIRE_PRIMARY);
            }
        }
    }

    // archive the ammo inventory
    if (arc.Saving()) {
        // count up the total number
        num = ammo_inventory.NumObjects();
    } else {
        ammo_inventory.ClearObjectList();
    }
    // archive the number
    arc.ArchiveInteger(&num);
    // archive each item
    for (i = 1; i <= num; i++) {
        str   name;
        int   amount;
        int   maxamount;
        Ammo *ptr;

        if (arc.Saving()) {
            ptr       = ammo_inventory.ObjectAt(i);
            name      = ptr->getName();
            amount    = ptr->getAmount();
            maxamount = ptr->getMaxAmount();
        }

        arc.ArchiveString(&name);
        arc.ArchiveInteger(&amount);
        arc.ArchiveInteger(&maxamount);

        if (arc.Loading()) {
            GiveAmmo(name, amount, maxamount);
        }
    }

    for (i = 0; i < MAX_ACTIVE_WEAPONS; i++) {
        if (arc.Saving()) {
            if (activeWeaponList[i]) {
                name = activeWeaponList[i]->getName();
            } else {
                name = "none";
            }
        }

        arc.ArchiveString(&name);

        if (arc.Loading() && name != "none") {
            Weapon *weapon;

            weapon = (Weapon *)FindItem(name);
            if (weapon) {
                ChangeWeapon(weapon, (weaponhand_t)i);
            }
        }
    }

    if (GetActiveWeapon(WEAPON_MAIN)) {
        edict->s.eFlags &= ~EF_UNARMED;
    } else {
        edict->s.eFlags |= EF_UNARMED;
    }

    arc.ArchiveFloat(&health);
    arc.ArchiveFloat(&max_health);
}

void Sentient::DoubleArmor(void)
{
    int i, n;

    n = inventory.NumObjects();

    for (i = 1; i <= n; i++) {
        Item *item;
        item = (Item *)G_GetEntity(inventory.ObjectAt(i));

        if (!item) {
            continue; // HZM 07-20 (bug-925): stale inventory slot guard
        }
        if (item->isSubclassOf(Armor)) {
            item->setAmount(item->getAmount() * 2);
        }
    }
}

void Sentient::JumpXY(Event *ev)
{
    float  forwardmove;
    float  sidemove;
    float  distance;
    float  time;
    float  speed;
    Vector yaw_forward;
    Vector yaw_left;

    forwardmove = ev->GetFloat(1);
    sidemove    = ev->GetFloat(2);
    speed       = ev->GetFloat(3);

    Vector(0, angles.y, 0).AngleVectors(&yaw_forward, &yaw_left);

    velocity = yaw_forward * forwardmove - yaw_left * sidemove;
    distance = velocity.length();
    velocity *= speed / distance;
    time        = distance / speed;
    velocity[2] = sv_gravity->integer * time * 0.5f;
}

void Sentient::BlockStart(Event *ev)
{
    in_block = true;
}

void Sentient::BlockEnd(Event *ev)
{
    in_block = false;
}

void Sentient::StunStart(Event *ev)
{
    in_stun = true;
}

void Sentient::StunEnd(Event *ev)
{
    in_stun = false;
}

void Sentient::ListInventory(void)
{
    int i, count;

    // Display normal inventory
    count = inventory.NumObjects();

    gi.Printf("'Name' : 'Amount'\n");

    for (i = 1; i <= count; i++) {
        int   entnum = inventory.ObjectAt(i);
        Item *item   = (Item *)G_GetEntity(entnum);
        gi.Printf("'%s' : '%d'\n", item->getName().c_str(), item->getAmount());
    }

    // Display ammo inventory
    count = ammo_inventory.NumObjects();

    for (i = 1; i <= count; i++) {
        Ammo *ammo = ammo_inventory.ObjectAt(i);
        gi.Printf("'%s' : '%d'\n", ammo->getName().c_str(), ammo->getAmount());
    }
}

void Sentient::SetAttackBlocked(bool blocked)
{
    attack_blocked      = blocked;
    attack_blocked_time = level.time;
}

void Sentient::SetMaxMouthAngle(Event *ev)
{
    max_mouth_angle = ev->GetFloat(1);
}

void Sentient::TryLightOnFire(int meansofdeath, Entity *attacker)
{
    gi.Printf("Sentient::TryLightOnFire not implemented. Needs fixed");
}

void Sentient::OnFire(Event *ev)
{
    gi.Printf("Sentient::OnFire not implemented. Needs fixed");
}

void Sentient::StopOnFire(Event *ev)
{
    gi.Printf("Sentient::StopOnFire not implemented. Needs fixed");
}

void Sentient::SpawnBloodyGibs(Event *ev)
{
    str      gib_name;
    int      number_of_gibs;
    float    scale;
    Animate *ent;
    str      real_gib_name;

    if (!com_blood->integer) {
        return;
    }

    //if ( GetActorFlag( ACTOR_FLAG_FADING_OUT ) )
    //	return;

    gib_name = GetGibName();

    if (!gib_name.length()) {
        return;
    }

    // Determine the number of gibs to spawn

    if (ev->NumArgs() > 0) {
        number_of_gibs = ev->GetInteger(1);
    } else {
        if (max_gibs == 0) {
            return;
        }

        if (deadflag) {
            number_of_gibs = G_Random(max_gibs / 2) + 1;
        } else {
            number_of_gibs = G_Random(max_gibs) + 1;
        }
    }

    // Make sure we don't have too few or too many gibs

    if (number_of_gibs <= 0 || number_of_gibs > 9) {
        return;
    }

    if (ev->NumArgs() > 1) {
        scale = ev->GetFloat(2);
    } else {
        // Calculate a good scale value

        if (mass <= 50) {
            scale = 1.0f;
        } else if (mass <= 100) {
            scale = 1.1f;
        } else if (mass <= 250) {
            scale = 1.2f;
        } else {
            scale = 1.3f;
        }
    }

    // Spawn the gibs

    real_gib_name = gib_name;
    real_gib_name += number_of_gibs;
    real_gib_name += ".tik";

    ent = new Animate;
    ent->setModel(real_gib_name.c_str());
    ent->setScale(scale);
    ent->setOrigin(centroid);
    ent->NewAnim("idle");
    ent->PostEvent(EV_Remove, 1);

    Sound("snd_decap", CHAN_BODY, 1, 300);
}

void Sentient::SetMaxGibs(Event *ev)
{
    max_gibs = ev->GetInteger(1);
}

void Sentient::GetStateAnims(Container<const char *> *c) {}

void Sentient::CheckAnimations(Event *ev)
{
    int                     i, j;
    Container<const char *> co;
    const char             *cs;

    GetStateAnims(&co);

    gi.DPrintf("Unused Animations in TIKI\n");
    gi.DPrintf("-------------------------\n");
    for (i = 0; i < NumAnims(); i++) {
        const char *c;

        c = gi.Anim_NameForNum(edict->tiki, i);

        for (j = 1; j <= co.NumObjects(); j++) {
            cs = co.ObjectAt(j);

            if (!Q_stricmp(c, cs)) {
                goto out;
            } else if (!Q_stricmpn(c, cs, strlen(cs))) // partial match
            {
                size_t state_len = strlen(cs);

                // Animation in tik file is longer than the state machine's anim
                if (strlen(c) > state_len) {
                    if (c[state_len] != '_') // If next character is an '_' then no match
                    {
                        goto out;
                    }
                } else {
                    goto out;
                }
            }
        }
        // No match made
        gi.DPrintf("%s used in TIK file but not statefile\n", c);
    out:;
    }

    gi.DPrintf("Unknown Animations in Statefile\n");
    gi.DPrintf("-------------------------------\n");
    for (j = 1; j <= co.NumObjects(); j++) {
        if (!HasAnim(co.ObjectAt(j))) {
            gi.DPrintf("%s in statefile is not in TIKI\n", co.ObjectAt(j));
        }
    }
}

void Sentient::EventGerman(Event *ev)
{
    bool bRejoinSquads = false;

    if (ev->IsFromScript()) {
        if (m_Team) {
            bRejoinSquads = true;
        }
    }

    if (bRejoinSquads) {
        ClearEnemies();
        DisbandSquadMate(this);
    }

    Unlink();
    m_Team = TEAM_GERMAN;
    Link();

    if (bRejoinSquads) {
        JoinNearbySquads(1024.0f);
    }

    // Added in 2.0
    //  Tell clients about sentient team
    edict->s.eFlags &= ~EF_ALLIES;
    edict->s.eFlags |= EF_AXIS;
}

void Sentient::EventAmerican(Event *ev)
{
    bool bRejoinSquads = false;

    if (ev->IsFromScript()) {
        if (m_Team != TEAM_AMERICAN) {
            bRejoinSquads = true;
        }
    }

    if (bRejoinSquads) {
        ClearEnemies();
        DisbandSquadMate(this);
    }

    Unlink();
    m_Team = TEAM_AMERICAN;
    Link();

    if (bRejoinSquads) {
        JoinNearbySquads(1024);
    }

    if (IsSubclassOfActor()) {
        Actor *pActor        = static_cast<Actor *>(this);
        pActor->m_csMood     = STRING_NERVOUS;
        pActor->m_csIdleMood = STRING_NERVOUS;
    }

    // Added in 2.0
    //  Tell clients about sentient team
    edict->s.eFlags &= ~EF_AXIS;
    edict->s.eFlags |= EF_ALLIES;
}

void Sentient::EventGetTeam(Event *ev)
{
    if (m_Team == TEAM_AMERICAN) {
        ev->AddConstString(STRING_AMERICAN);
    } else if (m_Team == TEAM_GERMAN) {
        ev->AddConstString(STRING_GERMAN);
    } else {
        ev->AddConstString(STRING_EMPTY);
    }
}

void Sentient::ClearEnemies() {}

void Sentient::EventGetThreatBias(Event *ev)
{
    ev->AddInteger(m_iThreatBias);
}

void Sentient::EventSetThreatBias(Event *ev)
{
    str sBias;

    if (ev->IsStringAt(1)) {
        sBias = ev->GetString(1);

        if (!Q_stricmp(sBias, "ignoreme")) {
            m_iThreatBias = THREATBIAS_IGNOREME;
            return;
        }
    }

    m_iThreatBias = ev->GetInteger(1);
}

void Sentient::SetDamageMult(Event *ev)
{
    int index = ev->GetInteger(1);
    if (index < 0 || index >= MAX_DAMAGE_MULTIPLIERS) {
        ScriptError("Index must be between 0-" STRING(MAX_DAMAGE_MULTIPLIERS - 1) ".");
    }

    m_fDamageMultipliers[index] = ev->GetFloat(2);
}

void Sentient::SetupHelmet(str sHelmetTiki, float fSpeed, float fDamageMult, str sHelmetSurface1, str sHelmetSurface2)
{
    m_sHelmetTiki     = sHelmetTiki;
    m_sHelmetSurface1 = sHelmetSurface1;
    m_sHelmetSurface2 = sHelmetSurface2;

    m_fHelmetSpeed          = fSpeed;
    m_fDamageMultipliers[1] = fDamageMult;
}

void Sentient::EventSetupHelmet(Event *ev)
{
    str sHelmetTiki;
    str sHelmetSurface;

    sHelmetTiki    = ev->GetString(1);
    sHelmetSurface = ev->GetString(4);

    if (ev->NumArgs() == 4) {
        SetupHelmet(sHelmetTiki, ev->GetFloat(2), ev->GetFloat(3), sHelmetSurface, sHelmetSurface);
    } else {
        SetupHelmet(sHelmetTiki, ev->GetFloat(2), ev->GetFloat(3), sHelmetSurface, ev->GetString(5));
    }
}

bool Sentient::WearingHelmet(void)
{
    if (!m_sHelmetSurface1.length()) {
        return false;
    }

    int iSurf = gi.Surface_NameToNum(edict->tiki, m_sHelmetSurface1);
    if (iSurf >= 0) {
        return (~edict->s.surfaces[iSurf] & MDL_SURFACE_NODRAW) != 0;
    } else {
        return false;
    }
}

void Sentient::EventPopHelmet(Event *ev)
{
    int           iSurf;
    vec3_t        vWorldAngles;
    vec3_t        vXAxis, vYAxis, vZAxis;
    orientation_t oLocalTag, oWorldTag;
    int           iHeadTag;
    float         fRandom;
    float         fPitchVelocity, fYawVelocity;
    HelmetObject *obj;

    if (!WearingHelmet()) {
        return;
    }

    iSurf = gi.Surface_NameToNum(edict->tiki, m_sHelmetSurface1.c_str());
    // Hide the helmet
    edict->s.surfaces[iSurf] |= MDL_SURFACE_NODRAW;

    if (m_sHelmetSurface2.length()) {
        iSurf = gi.Surface_NameToNum(edict->tiki, m_sHelmetSurface2.c_str());
        if (iSurf >= 0) {
            // Hide the second helmet
            edict->s.surfaces[iSurf] |= MDL_SURFACE_NODRAW;
        } else {
            Com_Printf(
                "Warning: Surface %s found, but %s not found in setting up helmet for %s.\n",
                m_sHelmetSurface1.c_str(),
                m_sHelmetSurface2.c_str(),
                edict->tiki->name
            );
        }
    }

    if (!m_sHelmetTiki.length()) {
        return;
    }

    iHeadTag  = gi.Tag_NumForName(edict->tiki, "Bip01 Head");
    oLocalTag = G_TIKI_Orientation(edict, iHeadTag);

    for (int i = 0; i < 3; i++) {
        vXAxis[i] = oLocalTag.axis[0][i];
        vYAxis[i] = oLocalTag.axis[1][i];
        vZAxis[i] = oLocalTag.axis[2][i];
    }

    for (int i = 0; i < 3; i++) {
        oLocalTag.axis[0][i] = -vYAxis[i];
        oLocalTag.axis[1][i] = -vZAxis[i];
        oLocalTag.axis[2][i] = vXAxis[i];
    }

    VectorCopy(origin, oWorldTag.origin);

    for (int i = 0; i < 3; i++) {
        VectorMA(oWorldTag.origin, oLocalTag.origin[i], orientation[i], oWorldTag.origin);
    }

    MatrixMultiply(oLocalTag.axis, orientation, oWorldTag.axis);
    MatrixToEulerAngles(oWorldTag.axis, vWorldAngles);

    obj = new HelmetObject();
    obj->setOrigin(oWorldTag.origin);
    obj->setAngles(vWorldAngles);
    obj->setModel(m_sHelmetTiki);

    fRandom = crandom() * 30;
    // HZM coop: was VectorScale(obj->velocity, fRandom, oWorldTag.axis[0]) - scaled the zero
    // velocity INTO the axis, losing this lateral component entirely. Mirror the axis[1] line.
    VectorMA(obj->velocity, fRandom, oWorldTag.axis[0], obj->velocity);

    fRandom = crandom() * 30;
    VectorMA(obj->velocity, fRandom, oWorldTag.axis[1], obj->velocity);

    fRandom = (crandom() * 0.3f + 1.0f) * m_fHelmetSpeed;
    VectorMA(obj->velocity, fRandom, oWorldTag.axis[2], obj->velocity);

    fPitchVelocity = crandom() * 300;
    fYawVelocity   = crandom() * 400;

    obj->avelocity.x = fPitchVelocity;
    obj->avelocity.y = fYawVelocity;
    obj->avelocity.z = crandom() * 300.0;

    // HZM coop [goreface] a man on the ground: the plain pop is a few units a second along the head and the cap came down
    // on the face, its brim through the jaw. A body's headgear is knocked clear of the crown, a pace away.
    if (IsDead() && oWorldTag.axis[2][2] < 0.6f) {
        Vector away(oWorldTag.axis[2][0], oWorldTag.axis[2][1], 0);

        if (away.length() < 0.3f) {
            away = Vector(oWorldTag.axis[1][0], oWorldTag.axis[1][1], 0); // head down: off to the side
        }
        away.normalize();
        {
            // his head lies in the dirt: found from above, or the cap starts inside a rise in the ground and never moves
            Vector  start = Vector(oWorldTag.origin) + away * 4.0f + Vector(0, 0, 3);
            trace_t tr    = G_Trace(start + Vector(0, 0, 20), obj->mins, obj->maxs, start, obj, obj->edict->clipmask, qfalse, "CoopPopHeadgear");

            obj->setOrigin(tr.startsolid ? start + Vector(0, 0, 8) : Vector(tr.endpos) + Vector(0, 0, 1));
        }
        obj->velocity = away * (130.0f + crandom() * 30.0f) + Vector(0, 0, 120.0f);
    }
}

// HZM coop [user 2026-09-04] MAGAZINE EJECT.
//
// "on reload, magazines drop to the floor and bounce realistically; visible to ALL players;
//  enemies and allies do it too ... lets make sure people dont be getting stuck on them."
//
// BUDGET, and why it is not optional. Level::AllocEdict answers pool exhaustion with
// gi.Error(ERR_DROP, "Level::AllocEdict: no free edicts") (level.cpp:1789) - a hard server drop that
// takes the whole coop game down, not a graceful degrade. The measured worst case is
// level.coop_aiScaleHardCap (80, coop_mod/variables.scr:100) live actors plus 4 players = 84
// possible reloaders, so this feature owns a fixed ceiling of its own and never leans on the pool:
// 48 live props out of the 4096 pool is 1.2%.
//
// AT THE CAP THE OLDEST MAGAZINE IS RETIRED, NOT THE NEWEST SKIPPED - the same ring in the same
// shape as CoopDecapRegisterHead above, for the same reason: the prop you just dropped is the one
// the player is looking at. A separate per-frame budget covers the one-frame burst where a grenade
// makes a dozen actors reload together, which is the bug-856 lesson.
#define COOP_MAG_MAX 64 // ring size; coop_magEjectMax is clamped to this

static SafePtr<Entity> s_coopMags[COOP_MAG_MAX];
static int             s_coopMagNext      = 0;
static int             s_coopMagFrame     = -1;
static int             s_coopMagThisFrame = 0;
static qboolean        s_coopMagArmed     = qfalse;

static int CoopMagKey(const char *s)
{
    int h = 0;

    while (s && *s) {
        h = h * 31 + (int)(unsigned char)(*s++);
    }
    return h;
}

extern Event EV_EntitySVFlags; // entity.cpp - HZM coop [magown] used to un-hide the owner's ejected magazine

void Sentient::CoopEjectMagazine(const char *pszTik, const char *pszTag, int iSkinBits)
{
    static cvar_t *pOn = NULL, *pMax = NULL, *pBud = NULL, *pGap = NULL, *pDbg = NULL;

    Vector         pos, fwd, right, up;
    CoopMagObject *mag;
    int            tagnum = -1;
    int            i, idx, iMax, iLive, iKey;

    if (!pOn) {
        pOn  = gi.Cvar_Get("coop_magEject", "1", CVAR_ARCHIVE);
        pMax = gi.Cvar_Get("coop_magEjectMax", "48", CVAR_ARCHIVE);
        pBud = gi.Cvar_Get("coop_magEjectBudget", "4", 0);
        pGap = gi.Cvar_Get("coop_magEjectMinGap", "0.35", 0);
        pDbg = gi.Cvar_Get("coop_magEjectDebug", "0", 0);
    }

    if (!pOn->integer || !pszTik || !*pszTik || !edict->tiki) {
        return;
    }

    // level.inttime going BACKWARDS is a map change: these statics outlive the level. The SafePtrs
    // have already NULLed themselves against the freed entities, but the cursor, the frame budget
    // and the one-shot census marker have not.
    if (level.inttime < s_coopMagFrame) {
        s_coopMagNext  = 0;
        s_coopMagArmed = qfalse;
    }
    if (s_coopMagFrame != level.inttime) {
        s_coopMagFrame     = level.inttime;
        s_coopMagThisFrame = 0;
    }
    if (s_coopMagThisFrame >= pBud->integer) {
        return; // budget spent this frame
    }

    // SAME-MODEL debounce - see m_iCoopLastMagKey in sentient.h. The Enfield's two different
    // stripper clips on one frame both pass; the same prop re-attached once per round by the
    // Springfield and the Nagant revolver loops is throttled.
    iKey = CoopMagKey(pszTik);
    if (m_fCoopLastMagEject > 0 && m_iCoopLastMagKey == iKey
        && (level.time - m_fCoopLastMagEject) < pGap->value) {
        return;
    }

    // Spawn point: the hand tag the animation named, then the mainhand weapon tag, then the hand
    // bone, then a body-relative fallback. Entity::GetTag returns the WORLD position.
    if (pszTag && *pszTag) {
        tagnum = gi.Tag_NumForName(edict->tiki, pszTag);
    }
    if (tagnum < 0) {
        tagnum = gi.Tag_NumForName(edict->tiki, "tag_weapon_right");
    }
    if (tagnum < 0) {
        tagnum = gi.Tag_NumForName(edict->tiki, "Bip01 R Hand");
    }
    if (tagnum >= 0) {
        GetTag(tagnum, &pos);
    } else {
        pos = origin + Vector(0, 0, 40);
    }

    iMax = pMax->integer;
    if (iMax > COOP_MAG_MAX) {
        iMax = COOP_MAG_MAX;
    } else if (iMax < 1) {
        iMax = 1;
    }

    iLive = 0;
    for (i = 0; i < COOP_MAG_MAX; i++) {
        if (s_coopMags[i]) {
            iLive++;
        }
    }
    if (iLive >= iMax) {
        for (i = 0; i < COOP_MAG_MAX; i++) {
            idx = (s_coopMagNext + i) % COOP_MAG_MAX;
            if (s_coopMags[idx]) {
                Event *fade = new Event(EV_Fade);
                fade->AddFloat(1.0f); // Entity::Fade posts EV_Remove when alpha reaches 0
                s_coopMags[idx]->PostEvent(fade, 0.0f);
                s_coopMags[idx] = NULL;
                iLive--;
                break;
            }
        }
    }

    mag = new CoopMagObject();
    mag->setModel(pszTik); // already precached: every weapon tik caches its own clip model in its
                           // SERVER block (mp40.tik:146, bar.tik:152, kar98.tik:150, ...), and on
                           // the animation path this is literally the model just attached
    // AFTER setModel, never before: setModel re-derives the box from the TIKI bounds and throws
    // away anything a constructor set (entity.cpp:2098-2102). A small explicit box also keeps the
    // prop out of the bug-923 allsolid-freeze path when it is born against a wall.
    mag->setSize(Vector(-1, -1, -1), Vector(1, 1, 1));
    mag->setOrigin(pos);
    mag->setAngles(angles);
    // HZM coop [magown 2026-10-05] "the random clip that pops up near the gun for a frame or so": `pos` is the
    // THIRD-PERSON tag, which for the owner in first person is not where the view model's hands are, so the
    // magazine materialised beside the gun and fell out of the view in 4-6 frames (hip and ADS alike, every
    // magazine gun). Not sent to its owner until it has fallen; everyone else sees it leave the hand as before.
    if (IsSubclassOfPlayer()) {
        static cvar_t *pOwnHide = NULL;
        if (!pOwnHide) {
            pOwnHide = gi.Cvar_Get("coop_magEjectOwnerHide", "0.5", 0);
        }
        if (pOwnHide->value > 0.0f) {
            Event *show = new Event(EV_EntitySVFlags);
            mag->edict->r.svFlags |= SVF_NOTSINGLECLIENT;
            mag->edict->r.singleClient = entnum;
            show->AddString("-notsingleclient");
            mag->PostEvent(show, pOwnHide->value);
        }
    }

    // HZM coop [gorefloat] a known-open point inside the owner: the drop point is traced from here, so a magazine is
    // never born inside (or on the far side of) the wall the gun hand is poking into.
    Vector vSafe = origin + Vector(0.0f, 0.0f, 24.0f);

    AngleVectors(angles, fwd, right, up);
    // half the owner's velocity so a sprinting player's magazine lands behind him instead of
    // hanging in the air where he was, plus a small forward/lateral shove and a light push down out
    // of the well.
    mag->velocity = velocity * 0.5f + fwd * (6.0f + G_Random(10.0f)) + right * G_CRandom(8.0f)
                  + Vector(0.0f, 0.0f, -10.0f);
    mag->avelocity = Vector(G_CRandom(360.0f), G_CRandom(360.0f), G_CRandom(360.0f));
    // HZM coop [magbrace 2026-10-05] bug-3450: braced over a wall or sill the third-person hand is above the brace
    // surface, so the magazine landed on the ledge right under the muzzle and tumbled there in full view of the
    // sights (ab41 MP40 braced reload). A braced owner drops it on his own side: at the hips, back and down.
    if (IsSubclassOfPlayer() && static_cast<Player *>(this)->m_bCoopBraceMounted) {
        Vector flat(fwd[0], fwd[1], 0.0f);
        flat.normalize();
        pos = origin + Vector(0.0f, 0.0f, 24.0f);
        mag->setOrigin(pos);
        mag->velocity = flat * -(12.0f + G_Random(8.0f)) + right * G_CRandom(6.0f) + Vector(0.0f, 0.0f, -20.0f);
    }
    mag->CoopMagLaunch(pos, vSafe);

    // carry the gun's finish across the bug-2241 3-bit surface bus. On the animation path these
    // bits come straight off the in-hand magazine, so an ejected mag can never disagree with the
    // one the player just watched go in.
    if (iSkinBits) {
        for (i = 0; i < MAX_MODEL_SURFACES; i++) {
            mag->edict->s.surfaces[i] = (byte)iSkinBits;
        }
    }

    s_coopMags[s_coopMagNext] = mag;
    s_coopMagNext             = (s_coopMagNext + 1) % COOP_MAG_MAX;
    s_coopMagThisFrame++;
    m_fCoopLastMagEject = level.time;
    m_iCoopLastMagKey   = iKey;

    if (!s_coopMagArmed) {
        // ONE unconditional line per map, so a default log census can see the feature is alive at
        // all - every other marker here is behind coop_magEjectDebug, which ships 0, and a feature
        // that is invisible to the log is a feature nobody can prove shipped.
        s_coopMagArmed = qtrue;
        gi.Printf("^~^~^ MAGEJECT ARMED first=%s cap=%d budget=%d\n", pszTik, iMax, pBud->integer);
    }
    if (pDbg->integer) {
        // gi.Printf and NOT gi.DPrintf: DPrintf is Com_DPrintf, gated behind `developer`
        // (qcommon/common.c:381), which would make this probe cost two cvars instead of one.
        gi.Printf(
            "^~^~^ MAGEJECT ent=%d tik=%s tag=%s live=%d cap=%d frame=%d\n", entnum, pszTik,
            (pszTag && *pszTag) ? pszTag : "(fallback)", iLive + 1, iMax, s_coopMagThisFrame
        );
    }
}

void Sentient::EventCoopEjectMag(Event *ev)
{
    str tik = ev->GetString(1);
    str tag = (ev->NumArgs() > 1) ? ev->GetString(2) : str("");

    CoopEjectMagazine(tik.c_str(), tag.length() ? tag.c_str() : NULL, 0);
}

// HZM coop [reload audit phase B] spent cases (apply_ejectcases.py) - see the event above.
void Sentient::EventCoopEjectCases(Event *ev)
{
    static cvar_t *pCap = NULL;
    str            tik  = ev->GetString(1);
    str            tag  = (ev->NumArgs() > 1) ? ev->GetString(2) : str("");
    int            iMax = (ev->NumArgs() > 2) ? ev->GetInteger(3) : 6;
    Weapon        *weap = GetActiveWeapon(WEAPON_MAIN);
    int            fired, i;

    if (!pCap) {
        pCap = gi.Cvar_Get("coop_caseEjectMax", "6", CVAR_ARCHIVE);
    }
    if (!weap) {
        return;
    }
    fired = weap->GetClipSize(FIRE_PRIMARY) - weap->ClipAmmo(FIRE_PRIMARY);
    if (fired > iMax) {
        fired = iMax;
    }
    if (fired > pCap->integer) {
        fired = pCap->integer;
    }
    for (i = 0; i < fired; i++) {
        // one burst: lift the same-model debounce and the frame budget for these cases only
        m_fCoopLastMagEject = 0;
        if (s_coopMagThisFrame > 0) {
            s_coopMagThisFrame = 0;
        }
        CoopEjectMagazine(tik.c_str(), tag.length() ? tag.c_str() : NULL, 0);
    }
}

void Sentient::ReceivedItem(Item *item)
{
    // HZM coop - weapons-on-back: a weapon given but never drawn should still show holstered
    if (item && item->IsSubclassOfWeapon()) {
        UpdateCoopHolsteredWeapons();
    }
}

void Sentient::RemovedItem(Item *item)
{
    // HZM coop - weapons-on-back: refill the spot a dropped/taken weapon vacated
    if (item && item->IsSubclassOfWeapon()) {
        UpdateCoopHolsteredWeapons();
    }
}

void Sentient::AssertValidSquad()
{
    for (Sentient *pSquadMate = this; pSquadMate != this; pSquadMate = pSquadMate->m_pNextSquadMate) {
        assert(pSquadMate->m_pNextSquadMate);
        assert(pSquadMate->m_pPrevSquadMate);
    }
}

bool Sentient::IsTeamMate(Sentient *pOther)
{
    // HZM coop: NULL guard. Actor::MoveOnPathWithSquad walks the squad ring and can hand a
    // NULL/dangling mate here when an actor was removed without a ring unlink (this crashed
    // EVERY machine at client connect on m1l2a/m1l2b/m1l3c once patrol AI activated - the
    // "map load crash" trio; bug-242 root cause, corrected from the earlier OOM misdiagnosis).
    // A missing mate is simply not a team mate.
    if (!pOther) {
        return false;
    }
    return (pOther->m_bIsDisguised || pOther->m_Team == m_Team);
}

void Sentient::JoinNearbySquads(float fJoinRadius)
{
    float fJoinRadiusSquared = Square(fJoinRadius);

    for (Sentient *pFriendly = level.m_HeadSentient[m_Team]; pFriendly != NULL; pFriendly = pFriendly->m_NextSentient) {
        if (pFriendly->IsDead() || IsSquadMate(pFriendly) || pFriendly->m_Team != m_Team) {
            continue;
        }

        if (fJoinRadius >= Vector::DistanceSquared(pFriendly->origin, origin)) {
            MergeWithSquad(pFriendly);
        }
    }
}

void Sentient::MergeWithSquad(Sentient *pFriendly)
{
    Sentient *pFriendNext;
    Sentient *pSelfPrev;

    if (!pFriendly || IsDead() || pFriendly->IsDead()) {
        return;
    }

    pFriendNext = pFriendly->m_pNextSquadMate;
    pSelfPrev   = m_pPrevSquadMate;

    pFriendly->m_pNextSquadMate = this;
    m_pPrevSquadMate            = pFriendly;

    pFriendNext->m_pPrevSquadMate = pSelfPrev;
    pSelfPrev->m_pNextSquadMate   = pFriendNext;
}

void Sentient::DisbandSquadMate(Sentient *pExFriendly)
{
    Sentient *pPrev;
    Sentient *pNext;

    AssertValidSquad();

    pPrev = pExFriendly->m_pPrevSquadMate;
    pNext = pExFriendly->m_pNextSquadMate;

    pPrev->m_pNextSquadMate = pNext;
    pNext->m_pPrevSquadMate = pPrev;

    pExFriendly->m_pPrevSquadMate = pExFriendly;
    pExFriendly->m_pNextSquadMate = pExFriendly;

    AssertValidSquad();
    pNext->AssertValidSquad();
}

bool Sentient::IsSquadMate(Sentient *pFriendly)
{
    Sentient *pSquadMate = this;

    while (1) {
        if (pSquadMate == pFriendly) {
            return true;
        }

        pSquadMate = pSquadMate->m_pNextSquadMate;
        if (pSquadMate == this) {
            return false;
        }
    }
}

bool Sentient::IsDisabled() const
{
    return false;
}

VehicleTank *Sentient::GetVehicleTank(void)
{
    if (m_pVehicle && m_pVehicle->IsSubclassOfVehicleTank()) {
        return (VehicleTank *)m_pVehicle.Pointer();
    } else {
        return NULL;
    }
}

void Sentient::UpdateFootsteps(void)
{
    int iAnimNum;
    int iAnimFlags;
    int iTagNum;

    iAnimFlags = 0;

    for (iAnimNum = 0; iAnimNum < MAX_FRAMEINFOS; iAnimNum++) {
        if (edict->s.frameInfo[iAnimNum].weight != 0 && CurrentAnim(iAnimNum) >= 0) {
            iAnimFlags |= gi.Anim_Flags(edict->tiki, CurrentAnim(iAnimNum));
        }
    }

    if (!(iAnimFlags & TAF_AUTOSTEPS_RUNNING) || !(iAnimFlags & TAF_AUTOSTEPS)) {
        // if walking, or if the animation doesn't step
        m_bFootOnGround_Right = true;
        m_bFootOnGround_Left  = true;
        return;
    }

    if (m_bFootOnGround_Right) {
        iTagNum = gi.Tag_NumForName(edict->tiki, "Bip01 R Foot");
        if (iTagNum >= 0) {
            m_bFootOnGround_Right = G_TIKI_IsOnGround(edict, iTagNum, 13.653847f);
        } else {
            m_bFootOnGround_Right = true;
        }
    } else {
        iTagNum = gi.Tag_NumForName(edict->tiki, "Bip01 R Foot");
        if (iTagNum >= 0) {
            if (G_TIKI_IsOnGround(edict, iTagNum, 13.461539f)) {
                BroadcastAIEvent(AI_EVENT_FOOTSTEP, G_AIEventRadius(AI_EVENT_FOOTSTEP));
                // simulate footstep sounds
                Footstep("Bip01 L Foot", (iAnimFlags & TAF_AUTOSTEPS_RUNNING), (iAnimFlags & TAF_AUTOSTEPS_EQUIPMENT));
                m_bFootOnGround_Right = true;
            }
        } else {
            m_bFootOnGround_Right = true;
        }
    }

    if (m_bFootOnGround_Left) {
        iTagNum = gi.Tag_NumForName(edict->tiki, "Bip01 L Foot");
        if (iTagNum >= 0) {
            m_bFootOnGround_Left = G_TIKI_IsOnGround(edict, iTagNum, 13.653847f);
        } else {
            m_bFootOnGround_Left = true;
        }
    } else {
        iTagNum = gi.Tag_NumForName(edict->tiki, "Bip01 L Foot");
        if (iTagNum >= 0) {
            if (G_TIKI_IsOnGround(edict, iTagNum, 13.461539f)) {
                BroadcastAIEvent(AI_EVENT_FOOTSTEP, G_AIEventRadius(AI_EVENT_FOOTSTEP));
                // simulate footstep sounds
                Footstep("Bip01 R Foot", (iAnimFlags & TAF_AUTOSTEPS_RUNNING), (iAnimFlags & TAF_AUTOSTEPS_EQUIPMENT));
                m_bFootOnGround_Left = true;
            }
        } else {
            m_bFootOnGround_Left = true;
        }
    }
}

qboolean Sentient::AIDontFace() const
{
    return qfalse;
}

void Sentient::EventDropItems(Event *ev)
{
    DropInventoryItems();
}

void Sentient::EventDontDropWeapons(Event *ev)
{
    if (ev->NumArgs() > 0) {
        m_bDontDropWeapons = ev->GetBoolean(1);
        // HZM coop [flplay98] 2 = keep the held gun on the corpse (DropInventoryItems); an older game.dll reads 2 as true
        m_bHzmKeepWeaponsOnCorpse = ev->IsNumericAt(1) && ev->GetInteger(1) == 2;
    } else {
        m_bDontDropWeapons = true;
        m_bHzmKeepWeaponsOnCorpse = false;
    }
}

// HZM coop [flplay98 2026-12-03] `alpha` on a sentient: as Entity::SetAlpha; on a corpse that kept the gun in his hand
// (dontdropweapons 2) the gun takes the same alpha, so coop_mod/corpse.scr's fade-out fades it with the body instead of
// leaving it solid until the body is removed. Everything else: unchanged
void Sentient::EventHzmSetAlpha(Event *ev)
{
    Entity::SetAlpha(ev);

    if (deadflag && m_bHzmKeepWeaponsOnCorpse) {
        for (int h = 0; h < MAX_ACTIVE_WEAPONS; h++) {
            Weapon *w = GetActiveWeapon((weaponhand_t)h);
            if (w) {
                w->setAlpha(edict->s.alpha);
            }
        }
    }
}

void Sentient::EventForceDropWeapon(Event *ev)
{
    if (ev->NumArgs() > 0) {
        m_bForceDropWeapon = ev->GetBoolean(1);
    } else {
        m_bForceDropWeapon = true;
    }
}

void Sentient::EventForceDropHealth(Event *ev)
{
    if (ev->NumArgs() > 0) {
        m_bForceDropHealth = ev->GetBoolean(1);
    } else {
        m_bForceDropHealth = true;
    }
}

void Sentient::EventGetForceDropWeapon(Event *ev)
{
    ev->AddInteger(m_bForceDropWeapon);
}

void Sentient::EventGetForceDropHealth(Event *ev)
{
    ev->AddInteger(m_bForceDropHealth);
}

void Sentient::SetViewAngles(Vector angles) {}

void Sentient::SetTargetViewAngles(Vector angles) {}

Vector Sentient::GetViewAngles(void)
{
    return angles;
}

void Sentient::AddViewVariation(const Vector& vVariation)
{
    m_vViewVariation += vVariation;
}

void Sentient::SetMinViewVariation(const Vector& vVariation)
{
    m_vViewVariation.x = Q_min(m_vViewVariation.x, vVariation.x);
    m_vViewVariation.y = Q_min(m_vViewVariation.y, vVariation.y);
    m_vViewVariation.z = Q_min(m_vViewVariation.z, vVariation.z);
}

void Sentient::SetHolsteredByCode(bool holstered)
{
    weapons_holstered_by_code = holstered;
}

Vehicle *Sentient::GetVehicle() const
{
    return m_pVehicle;
}

void Sentient::SetVehicle(Vehicle *pVehicle)
{
    m_pVehicle = NULL;
}

TurretGun *Sentient::GetTurret() const
{
    return m_pTurret;
}

void Sentient::SetTurret(TurretGun *pTurret)
{
    m_pTurret = pTurret;
}

Entity *Sentient::GetLadder() const
{
    return m_pLadder;
}

#define GROUND_DISTANCE        8
#define WATER_NO_SPLASH_HEIGHT 16

void Sentient::EventClientLanding(Event *ev)
{
    float fVolume    = ev->NumArgs() >= 1 ? ev->GetFloat(1) : 1;
    int   iEquipment = ev->NumArgs() >= 2 ? ev->GetInteger(2) : 1;

    LandingSound(fVolume, iEquipment);
}

void Sentient::FootstepMain(trace_t *trace, int iRunning, int iEquipment)
{
    int    contents;
    int    surftype;
    float  fVolume;
    vec3_t vPos;
    vec3_t midlegs;
    str    sSoundName;

    VectorCopy(trace->endpos, vPos);
    sSoundName = "snd_step_";

    contents = gi.pointcontents(trace->endpos, -1);
    if (contents & MASK_WATER) {
        // take our ground position and trace upwards
        VectorCopy(trace->endpos, midlegs);
        midlegs[2] += WATER_NO_SPLASH_HEIGHT;
        contents = gi.pointcontents(midlegs, -1);
        if (contents & MASK_WATER) {
            sSoundName += "wade";
        } else {
            sSoundName += "puddle";
        }
    } else {
        surftype = trace->surfaceFlags & MASK_SURF_TYPE;
        switch (surftype) {
        case SURF_FOLIAGE:
            sSoundName += "foliage";
            break;
        case SURF_SNOW:
            sSoundName += "snow";
            break;
        case SURF_CARPET:
            sSoundName += "carpet";
            break;
        case SURF_SAND:
            sSoundName += "sand";
            break;
        case SURF_PUDDLE:
            sSoundName += "puddle";
            break;
        case SURF_GLASS:
            sSoundName += "glass";
            break;
        case SURF_GRAVEL:
            sSoundName += "gravel";
            break;
        case SURF_MUD:
            sSoundName += "mud";
            break;
        case SURF_DIRT:
            sSoundName += "dirt";
            break;
        case SURF_GRILL:
            sSoundName += "grill";
            break;
        case SURF_GRASS:
            sSoundName += "grass";
            break;
        case SURF_ROCK:
            sSoundName += "stone";
            break;
        case SURF_PAPER:
            sSoundName += "paper";
            break;
        case SURF_WOOD:
            sSoundName += "wood";
            break;
        case SURF_METAL:
            sSoundName += "metal";
            break;
        default:
            sSoundName += "stone";
            break;
        }
    }

    if (iRunning) {
        if (iRunning == -1) {
            fVolume = 0.5;
        } else {
            fVolume = 1.0;
        }
    } else {
        fVolume = 0.25;
    }

    if (!iRunning && g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    PlayNonPvsSound(sSoundName, fVolume);

    if (iEquipment && random() < 0.3) {
        // also play equipment sound
        PlayNonPvsSound("snd_step_equipment", fVolume);
    }
}

void Sentient::Footstep(const char *szTagName, int iRunning, int iEquipment)
{
    int           i;
    int           iTagNum;
    vec3_t        vStart, vEnd;
    vec3_t        midlegs;
    vec3_t        vMins, vMaxs;
    str           sSoundName;
    trace_t       trace;
    orientation_t oTag;

    // send a trace down from the player to the ground
    VectorCopy(this->origin, vStart);
    vStart[2] += GROUND_DISTANCE;

    if (szTagName) {
        iTagNum = gi.Tag_NumForName(this->edict->tiki, szTagName);
        if (iTagNum != -1) {
            oTag = G_TIKI_Orientation(this->edict, iTagNum);

            for (i = 0; i < 2; i++) {
                VectorMA(vStart, oTag.origin[i], this->orientation[i], vStart);
            }
        }
    }

    if (iRunning == -1) {
        AngleVectors(this->angles, midlegs, NULL, NULL);
        VectorMA(vStart, -16, midlegs, vStart);
        VectorMA(vStart, 64, midlegs, vEnd);

        VectorSet(vMins, -2, -2, -8);
        VectorSet(vMaxs, 2, 2, 8);
    } else {
        VectorSet(vMins, -4, -4, 0);
        VectorSet(vMaxs, 4, 4, 2);

        // add 16 units above feets
        vStart[2] += 16.0;
        VectorCopy(vStart, vEnd);
        vEnd[2] -= 64.0;
    }

    if (IsSubclassOfPlayer()) {
        trace = G_Trace(vStart, vMins, vMaxs, vEnd, edict, MASK_PLAYERSOLID, qtrue, "Player Footsteps");
    } else {
        trace = G_Trace(vStart, vMins, vMaxs, vEnd, edict, MASK_MONSTERSOLID, qfalse, "Monster Footsteps");
    }

    if (trace.fraction == 1.0f) {
        return;
    }

    FootstepMain(&trace, iRunning, iEquipment);
}

void Sentient::LandingSound(float volume, int iEquipment)
{
    int           contents;
    int           surftype;
    vec3_t        vStart, vEnd;
    vec3_t        midlegs;
    str           sSoundName;
    trace_t       trace;
    static vec3_t g_vFootstepMins = {-4, -4, 0};
    static vec3_t g_vFootstepMaxs = {4, 4, 2};

    if (this->iNextLandTime > level.inttime) {
        this->iNextLandTime = level.inttime + 200;
        return;
    }

    this->iNextLandTime = level.time + 200;
    VectorCopy(this->origin, vStart);
    vStart[2] += GROUND_DISTANCE;

    VectorCopy(vStart, vEnd);
    vEnd[2] -= 64.0;

    if (IsSubclassOfPlayer()) {
        trace =
            G_Trace(vStart, g_vFootstepMins, g_vFootstepMaxs, vEnd, edict, MASK_PLAYERSOLID, qtrue, "Player Footsteps");
    } else {
        trace = G_Trace(
            vStart, g_vFootstepMins, g_vFootstepMaxs, vEnd, edict, MASK_MONSTERSOLID, qfalse, "Monster Footsteps"
        );
    }

    if (trace.fraction == 1.0) {
        return;
    }

    sSoundName += "snd_landing_";

    contents = gi.pointcontents(trace.endpos, -1);
    if (contents & MASK_WATER) {
        // take our ground position and trace upwards
        VectorCopy(trace.endpos, midlegs);
        midlegs[2] += WATER_NO_SPLASH_HEIGHT;
        contents = gi.pointcontents(midlegs, -1);
        if (contents & MASK_WATER) {
            sSoundName += "wade";
        } else {
            sSoundName += "puddle";
        }
    } else {
        surftype = trace.surfaceFlags & MASK_SURF_TYPE;
        switch (surftype) {
        case SURF_FOLIAGE:
            sSoundName += "foliage";
            break;
        case SURF_SNOW:
            sSoundName += "snow";
            break;
        case SURF_CARPET:
            sSoundName += "carpet";
            break;
        case SURF_SAND:
            sSoundName += "sand";
            break;
        case SURF_PUDDLE:
            sSoundName += "puddle";
            break;
        case SURF_GLASS:
            sSoundName += "glass";
            break;
        case SURF_GRAVEL:
            sSoundName += "gravel";
            break;
        case SURF_MUD:
            sSoundName += "mud";
            break;
        case SURF_DIRT:
            sSoundName += "dirt";
            break;
        case SURF_GRILL:
            sSoundName += "grill";
            break;
        case SURF_GRASS:
            sSoundName += "grass";
            break;
        case SURF_ROCK:
            sSoundName += "stone";
            break;
        case SURF_PAPER:
            sSoundName += "paper";
            break;
        case SURF_WOOD:
            sSoundName += "wood";
            break;
        case SURF_METAL:
            sSoundName += "metal";
            break;
        default:
            sSoundName += "stone";
            break;
        }
    }

    PlayNonPvsSound(sSoundName, volume);

    if (iEquipment && random() < 0.5) {
        PlayNonPvsSound("snd_step_equipment", volume);
    }
}

// [dismember-60, coordinator QA 2026-12-16] "an unmistakable pool, 40-80 u across, spreading under the stump within
// ~5 s". Ten rings 0.5 s apart, r 10 -> 36, each traced straight DOWN from where the stump is NOW (the body falls
// and settles in the first 0.4 s, so the rings gather under the resting stump, never along the shot). Colour: the
// pool decal's vertex colour IS the rendered colour (the texture only gives the alpha), so a dark wet red that
// reads on white gravel and on grass - 0.06 was a black hole on snow, 0.082/0.008 near-black maroon.
// [dismember-70] the decal roll that lines its t axis up with <want> on a surface (the G_CoopBloodMark recipe)
static float CoopDecalDegAlong(const Vector& normal, Vector want)
{
    vec3_t nq, perp, rot, ax, c;
    Vector vN(normal);
    float  deg = G_Random(360.0f);

    ByteToDir(DirToByte(vN), nq);
    want = want - Vector(nq) * DotProduct(want, nq);
    if (want.length() >= 0.2f) {
        want.normalize();
        want.copyTo(ax);
        PerpendicularVector(perp, nq);
        CrossProduct(perp, ax, c);
        deg = RAD2DEG(atan2(DotProduct(c, nq), DotProduct(perp, ax)));
        RotatePointAroundVector(rot, nq, perp, deg);
        if (DotProduct(rot, ax) < 0.9f) {
            deg = -deg;
        }
    }
    if (deg < 0.0f) {
        deg += 360.0f;
    }
    return deg < 0.01f ? 0.01f : deg;
}

void Sentient::EventCoopLimbPoolGrow(Event *ev)
{
    // [dismember-60/67] step 1..10: one ring of the stump pool; step 0 (cut -1): the blast pool, laid once the body
    // has come to rest (it used to go down at the hit, where he STOOD - coordinator QA 2026-12-16).
    // The rings are not concentric discs any more (QA: "an almost perfect circle with ring banding"): each ring's
    // centre walks a little downhill plus a random lobe offset, each has its own aspect and rotation, and the texture
    // has no rim band, so the overlap reads as one uneven spill.
    static cvar_t *pDbg = NULL;
    int            step = ev->GetInteger(1), cut = ev->GetInteger(2), t, k;
    orientation_t  o;
    trace_t        tr;
    Vector         p, downhill;

    if (!pDbg) {
        pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0);
    }
    if (step < 0 || step > 10 || cut < -1 || cut > COOP_LIMB_NECK || !edict->tiki || (step == 0) != (cut == -1)) {
        return;
    }
    p = centroid;
    if (cut >= 0 && (t = gi.Tag_NumForName(edict->tiki, s_coopLimbRoot[cut])) >= 0) {
        GetTagPositionAndOrientation(t, &o);
        p = Vector(o.origin);
    }
    tr = G_Trace(p + Vector(0, 0, 16), vec_zero, vec_zero, p - Vector(0, 0, 128), this, MASK_DEADSOLID, qfalse,
                 "CoopLimbPoolGrow");
    G_CoopDrawnFloor(tr);
    // [dismember-70] up to ~50 deg (coordinator: blood runs downhill on steep rock), stretched downhill there
    if (tr.fraction < 1.0f && !tr.startsolid && tr.plane.normal[2] > 0.64f) {
        int   n   = step ? 1 : 3;
        bool  steep = tr.plane.normal[2] < 0.9f;
        float rad = step ? 10.0f + 26.0f * (float)(step - 1) / 9.0f : 0.0f;
        bool  flow = G_CoopPoolFlow();
        if (flow && step) {
            rad = 36.0f; // [gore109] the last ring's size at once: the cgame spreads it
        }
        rad *= (cut == COOP_LIMB_WAIST) ? 1.5f : 1.0f; // [dismember C3] the waist bleeds a lake

        downhill = Vector(tr.plane.normal[0], tr.plane.normal[1], 0);
        if (downhill.length() > 0.02f) {
            downhill.normalize();
        } else {
            downhill = vec_zero;
        }
        for (k = 0; k < n; k++) {
            Decal *d = new Decal;
            float  r = step ? rad * (0.85f + G_Random(0.3f)) : (k ? 14.0f + G_Random(8.0f) : 26.0f + G_Random(8.0f));
            Vector off = downhill * (step ? (steep ? 2.4f : 1.4f) * step : (steep ? 10.0f : 6.0f) * k) + Vector(G_CRandom(r * 0.35f), G_CRandom(r * 0.35f), 0);

            d->setShader("coop_limbbloodpool");
            d->setColor(0.19f, 0.012f, 0.008f);
            if (G_CoopSnowTrace(tr)) {
                d->setColor(0.72f, 0.03f, 0.02f); // [gore109] bright red on snow (QA gal42x: 0.42 lit dark)
            }
            d->setOrigin(Vector(tr.endpos) + off + Vector(tr.plane.normal) * 0.25f);
            d->setDirection(tr.plane.normal);
            if (steep && downhill.length() > 0.5f) {
                // [dismember-70] steep rock: long axis down the fall line, a tongue rather than a lobe
                d->setAngles(Vector(0, 0, CoopDecalDegAlong(Vector(tr.plane.normal), Vector(0, 0, -1))));
                d->setRadius(r);
                d->edict->s.surfaces[2] = (int)((1.25f + G_Random(0.3f)) * 32.0f + 0.5f);
            } else {
                d->setOrientation("random");
                d->setRadius(r);
                d->edict->s.surfaces[2] = (int)((0.65f + G_Random(0.75f)) * 32.0f + 0.5f); // aspect: a lobe, not a disc
            }
            if (flow) {
                G_CoopPoolFlowSet(d, Vector(tr.plane.normal), step ? 5.0f : 3.0f);
            }
        }
        if (pDbg->integer) {
            gi.Printf("^~^~^ LIMBPOOL ent=%d ring %d r=%.0f at (%.0f %.0f %.0f) surf=%x nz=%.2f%s\n", entnum, step,
                      step ? rad : 26.0f, tr.endpos[0], tr.endpos[1], tr.endpos[2], tr.surfaceFlags, tr.plane.normal[2],
                      steep ? " steep" : "");
        }
    } else if (pDbg->integer) {
        gi.Printf("^~^~^ LIMBPOOL ent=%d ring %d NO FLOOR under (%.0f %.0f %.0f) frac=%.2f ss=%d\n", entnum, step, p[0], p[1],
                  p[2], tr.fraction, tr.startsolid);
    }
    if (step >= 1 && step < 10 && !G_CoopPoolFlow()) {
        Event *e = new Event(EV_Sentient_CoopLimbPoolGrow);
        e->AddInteger(step + 1);
        e->AddInteger(cut);
        PostEvent(e, 0.5f);
    }
}

// [dismember-66] the drawn terrain of the current map, for blood that lands on a nodraw clip slab under it (m5l1a's
// rubble banks: the collision skips those terrain squares and the slab is ~20 u lower). A pool laid on the slab was
// invisible or showed through the bank; it now goes on the surface the player sees, up to 32 u above the slab.
extern "C" {
#include "../qcommon/hzm_terheight.h"
}
static hzmTerHeight_t s_gTer;

static void G_CoopTerLoad(void)
{
    if (Q_stricmp(s_gTer.map, level.mapname.c_str())) {
        void *buf = NULL;
        long  len = gi.FS_ReadFile(va("maps/%s.bsp", level.mapname.c_str()), &buf, qtrue);
        Q_strncpyz(s_gTer.map, level.mapname.c_str(), sizeof(s_gTer.map));
        HZM_TerHeight_Parse(&s_gTer, (const unsigned char *)buf, buf ? len : 0);
        if (buf) {
            gi.FS_FreeFile(buf);
        }
    }
}

float G_CoopDrawnHeight(float x, float y)
{
    G_CoopTerLoad();
    return HZM_TerHeight_At(&s_gTer, x, y);
}

// [dismember-74] dev: walk the box on a 16 u grid with the limb piece's own collision mask and print every spot where
// the collision floor lies 4-32 u under the drawn terrain - where a landed piece needs the cgame's drawn-terrain lift
void G_CoopTerLiftScan(Entity *ignore, float x0, float y0, float x1, float y1)
{
    int   m = (MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP)) | CONTENTS_PLAYERCLIP | CONTENTS_MONSTERCLIP;
    int   n = 0, tot = 0;
    float x, y, h;

    G_CoopTerLoad();
    for (x = x0; x <= x1; x += 16.0f) {
        for (y = y0; y <= y1; y += 16.0f) {
            if (!fmodf(x, 64.0f) || !fmodf(y, 64.0f)) {
                continue; // a patch seam / square edge: two surfaces meet there, not a skipped square
            }
            h = HZM_TerHeight_At(&s_gTer, x, y);
            if (h == HZM_TER_NONE) {
                continue;
            }
            tot++;
            trace_t tr = G_Trace(Vector(x, y, h + 48), vec_zero, vec_zero, Vector(x, y, h - 64), ignore, m, qfalse,
                                 "G_CoopTerLiftScan");
            if (tr.fraction < 1.0f && !tr.startsolid && h - tr.endpos[2] >= 4.0f && h - tr.endpos[2] <= 32.0f && n < 1500) {
                // the piece's own lift gate (object.cpp FloorKind): a nodraw floor with no drawn solid face at its height
                trace_t vis = G_Trace(Vector(x, y, h + 48), vec_zero, vec_zero, Vector(x, y, h - 64), ignore, CONTENTS_SOLID, qfalse,
                                      "G_CoopTerLiftScan");
                if (!(tr.surfaceFlags & SURF_NODRAW)
                    || (vis.fraction < 1.0f && !(vis.surfaceFlags & SURF_NODRAW) && fabs(vis.endpos[2] - tr.endpos[2]) < 4.0f)) {
                    continue;
                }
                gi.Printf("^~^~^ LIFTSPOT %.0f %.0f drawn=%.1f floor=%.1f under=%.1f nodraw=%d\n", x, y, h, tr.endpos[2],
                          h - tr.endpos[2], (tr.surfaceFlags & SURF_NODRAW) ? 1 : 0);
                n++;
            }
        }
    }
    gi.Printf("^~^~^ LIFTSCAN done %d spots of %d\n", n, tot);
}

void G_CoopDrawnFloor(trace_t& tr)
{
    float h;

    if (tr.fraction >= 1.0f || tr.startsolid || !(tr.surfaceFlags & SURF_NODRAW)) {
        return;
    }
    if (Q_stricmp(s_gTer.map, level.mapname.c_str())) {
        void *buf = NULL;
        long  len = gi.FS_ReadFile(va("maps/%s.bsp", level.mapname.c_str()), &buf, qtrue);
        Q_strncpyz(s_gTer.map, level.mapname.c_str(), sizeof(s_gTer.map));
        HZM_TerHeight_Parse(&s_gTer, (const unsigned char *)buf, buf ? len : 0);
        if (buf) {
            gi.FS_FreeFile(buf);
        }
    }
    h = HZM_TerHeight_At(&s_gTer, tr.endpos[0], tr.endpos[1]);
    if (h == HZM_TER_NONE || h - tr.endpos[2] <= 0.5f || h - tr.endpos[2] > 32.0f) {
        return;
    }
    {
        // the terrain normal from the heights 8 u around the point
        float hx = HZM_TerHeight_At(&s_gTer, tr.endpos[0] + 8, tr.endpos[1]);
        float hy = HZM_TerHeight_At(&s_gTer, tr.endpos[0], tr.endpos[1] + 8);
        Vector n(hx == HZM_TER_NONE ? 0 : h - hx, hy == HZM_TER_NONE ? 0 : h - hy, 8.0f);
        n.normalize();
        n.copyTo(tr.plane.normal);
    }
    tr.endpos[2] = h;
    tr.surfaceFlags &= ~SURF_NODRAW;
}
