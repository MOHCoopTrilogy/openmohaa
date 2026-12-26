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

// weapon.cpp: Source file for Weapon class.  The weapon class is the base class for
// all weapons in Sin.  Any entity created from a class derived from the weapon
// class will be usable by any Sentient (players and monsters) as a weapon.
//

#include "g_local.h"
#include "g_phys.h"
#include "entity.h"
#include "item.h"
#include "weapon.h"
#include "scriptmaster.h"
#include "sentient.h"
#include "misc.h"
#include "specialfx.h"
#include "actor.h"
#include "weaputils.h"
#include "player.h"
#include "vehicleturret.h"
#include "g_bot.h" // HZM coop use-to-loot: bots keep touch pickup (G_IsBot)
#include "debuglines.h"
#include "g_spawn.h"

Event EV_Weapon_Shoot
(
    "shoot",
    EV_DEFAULT,
    "S",
    "mode",
    "Shoot the weapon",
    EV_NORMAL
);
Event EV_Weapon_DoneRaising
(
    "ready",
    EV_DEFAULT,
    NULL,
    NULL,
    "Signals the end of the ready animation so the weapon can be used",
    EV_NORMAL
);
Event EV_Weapon_DoneFiring
(
    "donefiring",
    EV_DEFAULT,
    NULL,
    NULL,
    "Signals the end of the fire animation",
    EV_NORMAL
);
Event EV_Weapon_Idle
(
    "idle",
    EV_DEFAULT,
    NULL,
    NULL,
    "Puts the weapon into an idle state",
    EV_NORMAL
);
Event EV_Weapon_IdleInit
(
    "idleinit",
    EV_DEFAULT,
    NULL,
    NULL,
    "Puts the weapon into an idle state and clears all the anim slots",
    EV_NORMAL
);
Event EV_Weapon_SecondaryUse
(
    "secondaryuse",
    EV_DEFAULT,
    NULL,
    NULL,
    "Puts the weapon into its secondary mode of operation",
    EV_NORMAL
);
Event EV_Weapon_DoneReloading
(
    "donereloading",
    EV_DEFAULT,
    NULL,
    NULL,
    "Signals the end of the reload animation",
    EV_NORMAL
);
Event EV_Weapon_SetAmmoClipSize
(
    "clipsize",
    EV_DEFAULT,
    "i",
    "ammoClipSize",
    "Set the amount of rounds a clip of the weapon holds",
    EV_NORMAL
);
// [v1.10.47] user: "for the weapons that you spawned in the storage room, can you ensure they are press F to pickup so people dont
// accidentally grab all of them". Makes a placed gun a USE-TO-LOOT gun, exactly like an enemy's dropped one (tap Use = take it,
// hold = its ammo; walking over it does nothing). Guns with a magazine only - a grenade keeps touch pickup.
Event EV_Weapon_CoopUseLoot
(
    "coopuseloot",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: this gun is picked up with Use (like an enemy's dropped gun), never by walking over it",
    EV_NORMAL
);
// HZM coop [squadgun]: read back what ammo_in_clip sets (coop_mod/leftgun_eng.scr: a dismantled machine gun keeps its count)
Event EV_Weapon_CoopGetClip
(
    "coopclip",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: rounds in the magazine now",
    EV_GETTER
);
Event EV_Weapon_CoopRounds
(
    "cooprounds",
    EV_DEFAULT,
    "i",
    "rounds",
    "HZM coop: this gun has exactly so many rounds with it when it lies on the ground; whoever takes it with Use gets those and "
    "no more, whoever drops it leaves his with it. -1 = an ordinary gun again",
    EV_NORMAL
);
Event EV_Weapon_CoopGetRounds
(
    "cooprounds",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: what the cooprounds of this gun was last set to, -1 = not a counted gun",
    EV_GETTER
);
Event EV_Weapon_SetAmmoInClip
(
    "ammo_in_clip",
    EV_DEFAULT,
    "i",
    "ammoInClip",
    "Set the amount of ammo in the clip",
    EV_NORMAL
);
Event EV_Weapon_SetShareClip
(
    "shareclip",
    EV_DEFAULT,
    "i",
    "shareClip",
    "Sets the weapon to share the same clip between all fire modes",
    EV_NORMAL
);
Event EV_Weapon_FillClip
(
    "clip_fill",
    EV_DEFAULT,
    NULL,
    NULL,
    "Fills the weapons ammo clip with ammo from its owner",
    EV_NORMAL
);
Event EV_Weapon_EmptyClip
(
    "clip_empty",
    EV_DEFAULT,
    NULL,
    NULL,
    "Empties the weapon's clip of ammo,"
    "returning it to the owner",
    EV_NORMAL
);
Event EV_Weapon_AddToClip
(
    "clip_add",
    EV_DEFAULT,
    "i",
    "ammoAmount",
    "Add to the weapons ammo clip with ammo from its owner",
    EV_NORMAL
);
Event EV_Weapon_SetMaxRange
(
    "maxrange",
    EV_DEFAULT,
    "f",
    "maxRange",
    "Set the maximum range of a weapon so the AI knows how to use it",
    EV_NORMAL
);
Event EV_Weapon_SetMinRange
(
    "minrange",
    EV_DEFAULT,
    "f",
    "minRange",
    "Set the minimum range of a weapon so the AI knows how to use it",
    EV_NORMAL
);
Event EV_Weapon_FireDelay
(
    "firedelay",
    EV_DEFAULT,
    "f",
    "fFireDelay",
    "Set the minimum time between shots from the weapon",
    EV_NORMAL
);
Event EV_Weapon_DMSetFireDelay
(
    "dmfiredelay",
    EV_DEFAULT,
    "f",
    "fFireDelay",
    "Set the minimum time between shots from the weapon",
    EV_NORMAL
);
Event EV_Weapon_NotDroppable
(
    "notdroppable",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes a weapon not droppable"
);
// [v1.10.49] the reverse, for script: the coop itemhandler marks every world-spawned gun notdroppable when it initialises, so a gun a
// script hands a player (Norway storage room: "all of those weapons should drop when people die but always be pickupable") would
// otherwise vanish with him
Event EV_Weapon_Droppable
(
    "droppable",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: makes a weapon droppable again (undoes notdroppable)"
);
Event EV_Weapon_SetAimAnim
(
    "setaimanim",
    EV_DEFAULT,
    "si",
    "aimAnimation aimFrame",
    "Set the aim animation and frame for when a weapon fires",
    EV_NORMAL
);
Event EV_Weapon_SetRank
(
    "rank",
    EV_DEFAULT,
    "ii",
    "iOrder iRank",
    "Set the order value and power ranking for the weapon"
);
Event EV_Weapon_SetFireType
(
    "firetype",
    EV_DEFAULT,
    "s",
    "firingType",
    "Set the firing type of the weapon (projectile or bullet)",
    EV_NORMAL
);
Event EV_Weapon_SetAIRange
(
    "airange",
    EV_DEFAULT,
    "s",
    "airange",
    "Set the range of this gun for the ai: short, medium, long, sniper",
    EV_NORMAL
);
Event EV_Weapon_SetProjectile
(
    "projectile",
    EV_DEFAULT,
    "s",
    "projectileModel",
    "Set the model of the projectile that this weapon fires",
    EV_NORMAL
);
Event EV_Weapon_SetDMProjectile
(
    "dmprojectile",
    EV_DEFAULT,
    "s",
    "projectileModel",
    "Set the model of the projectile that this weapon fires",
    EV_NORMAL
);
Event EV_Weapon_SetBulletDamage
(
    "bulletdamage",
    EV_DEFAULT,
    "f",
    "bulletDamage",
    "Set the damage that the bullet causes",
    EV_NORMAL
);
Event EV_Weapon_SetDMBulletDamage
(
    "dmbulletdamage",
    EV_DEFAULT,
    "f",
    "bulletDamage",
    "Set the damage that the bullet causes",
    EV_NORMAL
);
Event EV_Weapon_SetBulletLarge
(
    "bulletlarge",
    EV_DEFAULT,
    "i",
    "bulletType",
    "Set if the bullets fired are rifle bullets(1), artillery(2) or larger tracers(3)",
    EV_NORMAL
);
Event EV_Weapon_SetTracerSpeed
(
    "tracerspeed",
    EV_DEFAULT,
    "f",
    "speed",
    "Scale factor of how fast a tracer should travel (valid ranges 0-2)",
    EV_NORMAL
);
Event EV_Weapon_SetBulletKnockback
(
    "bulletknockback",
    EV_DEFAULT,
    "f",
    "bulletKnockback",
    "Set the knockback that the bullet causes",
    EV_NORMAL
);
Event EV_Weapon_SetDMBulletKnockback
(
    "dmbulletknockback",
    EV_DEFAULT,
    "f",
    "bulletKnockback",
    "Set the knockback that the bullet causes",
    EV_NORMAL
);
Event EV_Weapon_SetBulletThroughWood
(
    "throughwood",
    EV_DEFAULT,
    "f",
    "dist",
    "Sets how far the bullets can go through wood",
    EV_NORMAL
);
Event EV_Weapon_SetBulletThroughMetal
(
    "throughmetal",
    EV_DEFAULT,
    "f",
    "dist",
    "Sets how far the bullets can go through metal",
    EV_NORMAL
);
Event EV_Weapon_SetBulletCount
(
    "bulletcount",
    EV_DEFAULT,
    "f",
    "bulletCount",
    "Set the number of bullets this weapon shoots when fired",
    EV_NORMAL
);
Event EV_Weapon_SetDMBulletCount
(
    "dmbulletcount",
    EV_DEFAULT,
    "f",
    "bulletCount",
    "Set the number of bullets this weapon shoots when fired",
    EV_NORMAL
);
Event EV_Weapon_SetBulletRange
(
    "bulletrange",
    EV_DEFAULT,
    "f",
    "bulletRange",
    "Set the range of the bullets",
    EV_NORMAL
);
Event EV_Weapon_SetDMBulletRange
(
    "dmbulletrange",
    EV_DEFAULT,
    "f",
    "bulletRange",
    "Set the range of the bullets",
    EV_NORMAL
);
Event EV_Weapon_SetBulletSpread
(
    "bulletspread",
    EV_DEFAULT,
    "ffFF",
    "bulletSpreadX bulletSpreadY bulletSpreadXmax bulletSpreadYmax",
    "Set the min & optional max spread of the bullet in the x and y axis",
    EV_NORMAL
);
Event EV_Weapon_SetDMBulletSpread
(
    "dmbulletspread",
    EV_DEFAULT,
    "ffFF",
    "bulletSpreadX bulletSpreadY bulletSpreadXmax bulletSpreadYmax",
    "Set the min & optional max spread of the bullet in the x and y axis",
    EV_NORMAL
);
Event EV_Weapon_SetZoomSpreadMult
(
    "zoomspreadmult",
    EV_DEFAULT,
    "f",
    "scale",
    "Sets the spread multiplier for when using the zoom on a zooming weapon",
    EV_NORMAL
);
Event EV_Weapon_SetDMZoomSpreadMult
(
    "dmzoomspreadmult",
    EV_DEFAULT,
    "f",
    "scale",
    "Sets the spread multiplier for when using the zoom on a zooming weapon",
    EV_NORMAL
);
Event EV_Weapon_SetFireSpreadMult
(
    "firespreadmult",
    EV_DEFAULT,
    "ffff",
    "scaleadd falloff cap maxtime",
    "Sets a time decayed multiplyer to spread when the weapon is fired",
    EV_NORMAL
);
Event EV_Weapon_SetDMFireSpreadMult
(
    "dmfirespreadmult",
    EV_DEFAULT,
    "ffff",
    "scaleadd falloff cap maxtime",
    "Sets a time decayed multiplyer to spread when the weapon is fired",
    EV_NORMAL
);
Event EV_Weapon_SetTracerFrequency
(
    "tracerfrequency",
    EV_DEFAULT,
    "f",
    "frequenct",
    "Set the frequency of making tracers",
    EV_NORMAL
);
Event EV_Weapon_SetRange
(
    "range",
    EV_DEFAULT,
    "f",
    "range",
    "Set the range of the weapon",
    EV_NORMAL
);
Event EV_Weapon_Secondary
(
    "secondary",
    EV_DEFAULT,
    "SSSSSSSS",
    "arg1 arg2 arg3 arg4 arg5 arg6 arg7 arg8",
    "Set the secondary mode of the weapon, by passing commands through",
    EV_NORMAL
);
Event EV_Weapon_AmmoType
(
    "ammotype",
    EV_DEFAULT,
    "s",
    "name",
    "Set the type of ammo this weapon uses",
    EV_NORMAL
);
Event EV_Weapon_StartAmmo
(
    "startammo",
    EV_DEFAULT,
    "i",
    "amount",
    "Set the starting ammo of this weapon",
    EV_NORMAL
);
Event EV_Weapon_DMStartAmmo
(
    "dmstartammo",
    EV_DEFAULT,
    "i",
    "amount",
    "Set the starting ammo of this weapon",
    EV_NORMAL
);
Event EV_Weapon_AmmoRequired
(
    "ammorequired",
    EV_DEFAULT,
    "i",
    "amount",
    "Set the amount of ammo this weapon requires to fire",
    EV_NORMAL
);
Event EV_Weapon_DMAmmoRequired
(
    "dmammorequired",
    EV_DEFAULT,
    "i",
    "amount",
    "Set the amount of ammo this weapon requires to fire",
    EV_NORMAL
);
Event EV_Weapon_MaxChargeTime
(
    "maxchargetime",
    EV_DEFAULT,
    "i",
    "time",
    "Set the maximum time the weapon may be charged up",
    EV_NORMAL
);
Event EV_Weapon_MinChargeTime
(
    "minchargetime",
    EV_DEFAULT,
    "i",
    "time",
    "Set the minimum time the weapon must be charged up",
    EV_NORMAL
);
Event EV_Weapon_AddAdditionalStartAmmo
(
    "additionalstartammo",
    EV_DEFAULT,
    "si",
    "ammotype amount",
    "Gives some additional start ammo of the specified type",
    EV_NORMAL
);
Event EV_Weapon_AddStartItem
(
    "startitem",
    EV_DEFAULT,
    "s",
    "itemname",
    "Adds an item to the starting loadout of the weapon",
    EV_NORMAL
);
Event EV_Weapon_GiveStartingAmmo
(
    "startingammotoowner",
    EV_DEFAULT,
    NULL,
    NULL,
    "Internal event used to give ammo to the owner of the weapon",
    EV_NORMAL
);
Event EV_Weapon_AutoAim
(
    "autoaim",
    EV_DEFAULT,
    NULL,
    NULL,
    "Turn on auto aiming for the weapon",
    EV_NORMAL
);
Event EV_Weapon_Crosshair
(
    "crosshair",
    EV_DEFAULT,
    "b",
    "bool",
    "Turn on/off the crosshair for this weapon",
    EV_NORMAL
);
Event EV_Weapon_DMCrosshair
(
    "dmcrosshair",
    EV_DEFAULT,
    "b",
    "bool",
    "Turn on/off the crosshair for this weapon",
    EV_NORMAL
);
Event EV_Weapon_SetQuiet
(
    "quiet",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the weapon make no noise.",
    EV_NORMAL
);
Event EV_Weapon_SetSecondaryAmmoInHud
(
    "secondaryammoinhud",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the weapon show its secondary ammo to the hud.",
    EV_NORMAL
);
Event EV_Weapon_SetLoopFire
(
    "loopfire",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the weapon fire by looping the fire animation.",
    EV_NORMAL
);
Event EV_Weapon_OffHandAttachToTag
(
    "offhandattachtotag",
    EV_DEFAULT,
    "s",
    "tagname",
    "Set the name of the tag to attach this to it's owner's off hand.",
    EV_NORMAL
);
Event EV_Weapon_MainAttachToTag
(
    "mainattachtotag",
    EV_DEFAULT,
    "s",
    "tagname",
    "Set the name of the tag to attach this to it's owner when being used.",
    EV_NORMAL
);
Event EV_Weapon_HolsterTag
(
    "holstertag",
    EV_DEFAULT,
    "s",
    "tagname",
    "Set the name of the tag to attach this to when the weapon is holstered.",
    EV_NORMAL
);
Event EV_Weapon_HolsterOffset
(
    "holsteroffset",
    EV_DEFAULT,
    "v",
    "offset",
    "Set the positional offset when it is holstered",
    EV_NORMAL
);
Event EV_Weapon_HolsterAngles
(
    "holsterangles",
    EV_DEFAULT,
    "v",
    "angles",
    "Set the angles of this weapon when it is holstered",
    EV_NORMAL
);
Event EV_Weapon_HolsterScale
(
    "holsterscale",
    EV_DEFAULT,
    "f",
    "scale",
    "Set the scale of this weapon when it is holstered",
    EV_NORMAL
);
Event EV_Weapon_AutoPutaway
(
    "autoputaway",
    EV_DEFAULT,
    "b",
    "bool",
    "Set the weapon to be automatically put away when out of ammo",
    EV_NORMAL
);
Event EV_Weapon_UseNoAmmo
(
    "usenoammo",
    EV_DEFAULT,
    "b",
    "bool",
    "Set the weapon to be able to be used when it's out of ammo",
    EV_NORMAL
);
Event EV_Weapon_SetMeansOfDeath
(
    "meansofdeath",
    EV_DEFAULT,
    "s",
    "meansOfDeath",
    "Set the meansOfDeath of the weapon.",
    EV_NORMAL
);
Event EV_Weapon_SetWorldHitSpawn
(
    "worldhitspawn",
    EV_DEFAULT,
    "s",
    "modelname",
    "Set a model to be spawned when the weapon strikes the world->",
    EV_NORMAL
);
Event EV_Weapon_MakeNoise
(
    "makenoise",
    EV_DEFAULT,
    "FB",
    "noise_radius force",
    "Makes the weapon make noise that actors can hear.",
    EV_NORMAL
);
Event EV_Weapon_SetType
(
    "weapontype",
    EV_DEFAULT,
    "s",
    "weapon_type",
    "Sets the weapon type",
    EV_NORMAL
);
Event EV_Weapon_SetGroup
(
    "weapongroup",
    EV_DEFAULT,
    "s",
    "weapon_group",
    "Sets the weapon group, a set of animations for actor animations scripts to use",
    EV_NORMAL
);
Event EV_Weapon_SetZoom
(
    "zoom",
    EV_DEFAULT,
    "iI",
    "zoomfov autozoom",
    "Sets fov to zoom to on a secondary fire",
    EV_NORMAL
);
Event EV_Weapon_SetSemiAuto
(
    "semiauto",
    EV_DEFAULT,
    NULL,
    NULL,
    "Sets the weapon to fire semi-auto",
    EV_NORMAL
);
Event EV_Weapon_AttachToHand
(
    "attachtohand",
    EV_DEFAULT,
    "s",
    "weapon_hand",
    "Attaches an active weapon to the specified hand",
    EV_NORMAL
);
Event EV_Weapon_CantPartialReload
(
    "cantpartialreload",
    EV_DEFAULT,
    NULL,
    NULL,
    "Prevents the weapon from being reloaded part way through a clip",
    EV_NORMAL
);
Event EV_Weapon_DMCantPartialReload
(
    "dmcantpartialreload",
    EV_DEFAULT,
    NULL,
    NULL,
    "Prevents the weapon from being reloaded part way through a clip for DM",
    EV_NORMAL
);
// HZM coop [sndhooks101] the release tail of a burst (Weapon::CoopArmRelTail)
Event EV_Weapon_CoopRelTail
(
    "_coopreltail",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop: plays this gun's release tail <model>_reltail (posted after every round, so it sounds once the burst stops)",
    EV_NORMAL
);

Event EV_Weapon_FallingAngleAdjust
(
    "fallingangleadjust",
    EV_DEFAULT,
    0,
    0,
    "Adjusts the weapons angles as it falls to the ground",
    EV_NORMAL
);
Event EV_Weapon_SetViewKick
(
    "viewkick",
    EV_DEFAULT,
    "ffFF",
    "pitchmin pitchmax yawmin yawmax",
    "Adds kick to the view of the owner when fired.",
    EV_NORMAL
);
Event EV_Weapon_MovementSpeed
(
    "movementspeed",
    EV_DEFAULT,
    "f",
    "speedmult",
    "Alters the movement speed of the player when he has the weapon out",
    EV_NORMAL
);
Event EV_Weapon_DMMovementSpeed
(
    "dmmovementspeed",
    EV_DEFAULT,
    "f",
    "speedmult",
    "Alters the movement speed of the player when he has the weapon out",
    EV_NORMAL
);
Event EV_Weapon_MaxFireMovement
(
    "maxfiremovement",
    EV_DEFAULT,
    "f",
    "speedmult",
    "Sets the max speed the player can be moving to fire the weapon (fraction of weapon's running speed)",
    EV_NORMAL
);
Event EV_Weapon_ZoomMovement
(
    "zoommovement",
    EV_DEFAULT,
    "f",
    "speedmult",
    "Sets the max speed the player can move while zoomed (fraction of weapon's running speed)",
    EV_NORMAL
);
Event EV_Weapon_AmmoPickupSound
(
    "ammopickupsound",
    EV_DEFAULT,
    "s",
    "name",
    "sets the weapon's ammo pickup sound alias",
    EV_NORMAL
);
Event EV_Weapon_NoAmmoSound
(
    "noammosound",
    EV_DEFAULT,
    "s",
    "name",
    "sets the weapon's dry fire sound alias",
    EV_NORMAL
);
Event EV_Weapon_MaxMovementSound
(
    "maxmovementsound",
    EV_DEFAULT,
    "s",
    "name",
    "sets the weapon's movement fire prevention sound alias",
    EV_NORMAL
);
Event EV_Weapon_NumFireAnims
(
    "numfireanims",
    EV_DEFAULT,
    "i",
    "value",
    "Sets the number of fire animations this weapon uses.",
    EV_NORMAL
);
Event EV_Weapon_SetCurrentFireAnim
(
    "setcurrentfireanim",
    EV_DEFAULT,
    "i",
    "value",
    "Sets the current firing animation.",
    EV_NORMAL
);
Event EV_Weapon_SubType
(
    "weaponsubtype",
    EV_DEFAULT,
    "i",
    "subtype",
    "sets the weapon's sub-type. Used by smoke grenades.",
    EV_NORMAL
);
Event EV_SetCookTime
(
    "cooktime",
    EV_DEFAULT,
    "f",
    "cooktime",
    "sets weapons cook time.",
    EV_NORMAL
);
Event EV_OverCooked
(
    "overcooked",
    EV_DEFAULT,
    NULL,
    NULL,
    "used when the cookable weapon has been over cooked.",
    EV_NORMAL
);
Event EV_OverCooked_Warning
(
    "overcooked_warning",
    EV_DEFAULT,
    NULL,
    NULL,
    "causes a warning sound to play that the grenade is about to be overcooked.",
    EV_NORMAL
);

//
// Added in OPM
//

Event EV_Weapon_DoneAnimating
(
    "doneanimating",
    EV_DEFAULT,
    NULL,
    NULL,
    "Signals the end of animation",
    EV_NORMAL
);

Event EV_Weapon_GetPutaway
(
    "putaway",
    EV_DEFAULT,
    NULL,
    NULL,
    "Returns whether or not the given weapon is being put away",
    EV_GETTER
);

CLASS_DECLARATION(Item, Weapon, NULL) {
    {&EV_SetAnim,                       &Weapon::SetWeaponAnimEvent     },
    {&EV_Item_Pickup,                   &Weapon::PickupWeapon           },
    // HZM coop [user 2026-10-05] use-to-loot: both ways a player reaches Trigger::TriggerStuff on a weapon
    // (walking into it, and Player::DoUse's EV_Use) pass the gate first; it is a plain pass-through for
    // every weapon an AI did not drop in a coop session. Subclasses with their own EV_Use (turrets) keep it.
    {&EV_Touch,                         &Weapon::CoopLootTrigger        },
    {&EV_Use,                           &Weapon::CoopLootTrigger        },
    {&EV_Weapon_DoneRaising,            &Weapon::DoneRaising            },
    {&EV_Weapon_DoneFiring,             &Weapon::DoneFiring             },
    {&EV_Weapon_Idle,                   &Weapon::Idle                   },
    {&EV_Weapon_IdleInit,               &Weapon::IdleInit               },
    {&EV_BroadcastAIEvent,              &Weapon::WeaponSound            },
    {&EV_Weapon_DoneReloading,          &Weapon::DoneReloading          },
    {&EV_Weapon_SetAmmoClipSize,        &Weapon::SetAmmoClipSize        },
    {&EV_Weapon_SetAmmoInClip,          &Weapon::SetAmmoInClip          },
    {&EV_Weapon_CoopUseLoot,            &Weapon::EventCoopUseLoot       },
    {&EV_Weapon_CoopGetClip,            &Weapon::EventCoopGetClip       },
    {&EV_Weapon_CoopRounds,             &Weapon::EventCoopRounds        },
    {&EV_Weapon_CoopGetRounds,          &Weapon::EventCoopGetRounds     },
    {&EV_Weapon_SetShareClip,           &Weapon::SetShareClip           },
    {&EV_Weapon_FillClip,               &Weapon::FillAmmoClip           },
    {&EV_Weapon_EmptyClip,              &Weapon::EmptyAmmoClip          },
    {&EV_Weapon_AddToClip,              &Weapon::AddToAmmoClip          },
    {&EV_Weapon_SetMaxRange,            &Weapon::SetMaxRangeEvent       },
    {&EV_Weapon_SetMinRange,            &Weapon::SetMinRangeEvent       },
    {&EV_Weapon_FireDelay,              &Weapon::SetFireDelay           },
    {&EV_Weapon_NotDroppable,           &Weapon::NotDroppableEvent      },
    {&EV_Weapon_Droppable,              &Weapon::DroppableEvent         },
    {&EV_Weapon_SetAimAnim,             &Weapon::SetAimAnim             },
    {&EV_Weapon_Shoot,                  &Weapon::Shoot                  },
    {&EV_Weapon_SetRank,                &Weapon::SetRankEvent           },
    {&EV_Weapon_SetFireType,            &Weapon::SetFireType            },
    {&EV_Weapon_SetAIRange,             &Weapon::SetAIRange             },
    {&EV_Weapon_SetProjectile,          &Weapon::SetProjectile          },
    {&EV_Weapon_SetDMProjectile,        &Weapon::SetDMProjectile        },
    {&EV_Weapon_SetBulletDamage,        &Weapon::SetBulletDamage        },
    {&EV_Weapon_SetBulletLarge,         &Weapon::SetBulletLarge         },
    {&EV_Weapon_SetTracerSpeed,         &Weapon::SetTracerSpeed         },
    {&EV_Weapon_SetBulletCount,         &Weapon::SetBulletCount         },
    {&EV_Weapon_SetBulletKnockback,     &Weapon::SetBulletKnockback     },
    {&EV_Weapon_SetBulletThroughWood,   &Weapon::SetBulletThroughWood   },
    {&EV_Weapon_SetBulletThroughMetal,  &Weapon::SetBulletThroughMetal  },
    {&EV_Weapon_SetBulletRange,         &Weapon::SetBulletRange         },
    {&EV_Weapon_SetRange,               &Weapon::SetRange               },
    {&EV_Weapon_SetBulletSpread,        &Weapon::SetBulletSpread        },
    {&EV_Weapon_SetTracerFrequency,     &Weapon::SetTracerFrequency     },
    {&EV_Weapon_Secondary,              &Weapon::Secondary              },
    {&EV_Weapon_AmmoType,               &Weapon::SetAmmoType            },
    {&EV_Weapon_StartAmmo,              &Weapon::SetStartAmmo           },
    {&EV_Weapon_AmmoRequired,           &Weapon::SetAmmoRequired        },
    {&EV_Weapon_MaxChargeTime,          &Weapon::SetMaxChargeTime       },
    {&EV_Weapon_MinChargeTime,          &Weapon::SetMinChargeTime       },
    {&EV_Weapon_AddAdditionalStartAmmo, &Weapon::AddAdditionalStartAmmo },
    {&EV_Weapon_AddStartItem,           &Weapon::AddStartItem           },
    {&EV_Weapon_GiveStartingAmmo,       &Weapon::GiveStartingAmmoToOwner},
    {&EV_Weapon_AutoAim,                &Weapon::AutoAim                },
    {&EV_Weapon_Crosshair,              &Weapon::Crosshair              },
    {&EV_Weapon_MainAttachToTag,        &Weapon::MainAttachToTag        },
    {&EV_Weapon_OffHandAttachToTag,     &Weapon::OffHandAttachToTag     },
    {&EV_Weapon_HolsterTag,             &Weapon::HolsterAttachToTag     },
    {&EV_Weapon_HolsterOffset,          &Weapon::SetHolsterOffset       },
    {&EV_Weapon_HolsterAngles,          &Weapon::SetHolsterAngles       },
    {&EV_Weapon_HolsterScale,           &Weapon::SetHolsterScale        },
    {&EV_Weapon_SetQuiet,               &Weapon::SetQuiet               },
    {&EV_Weapon_SetLoopFire,            &Weapon::SetLoopFire            },
    {&EV_Weapon_AutoPutaway,            &Weapon::SetAutoPutaway         },
    {&EV_Weapon_UseNoAmmo,              &Weapon::SetUseNoAmmo           },
    {&EV_Weapon_SetMeansOfDeath,        &Weapon::SetMeansOfDeath        },
    {&EV_Weapon_SetWorldHitSpawn,       &Weapon::SetWorldHitSpawn       },
    {&EV_Weapon_MakeNoise,              &Weapon::MakeNoise              },
    {&EV_Weapon_SetType,                &Weapon::SetWeaponType          },
    {&EV_Weapon_SetGroup,               &Weapon::SetWeaponGroup         },
    {&EV_Weapon_SetZoom,                &Weapon::SetZoom                },
    {&EV_Weapon_SetSemiAuto,            &Weapon::SetSemiAuto            },
    {&EV_Weapon_AttachToHand,           &Weapon::AttachToHand           },
    {&EV_Weapon_CantPartialReload,      &Weapon::SetCantPartialReload   },
    {&EV_Weapon_FallingAngleAdjust,     &Weapon::FallingAngleAdjust     },
    {&EV_Weapon_CoopRelTail,            &Weapon::CoopRelTail            },
    {&EV_Weapon_SetViewKick,            &Weapon::SetViewKick            },
    {&EV_Weapon_DMSetFireDelay,         &Weapon::SetDMFireDelay         },
    {&EV_Weapon_SetDMBulletDamage,      &Weapon::SetDMBulletDamage      },
    {&EV_Weapon_SetDMBulletCount,       &Weapon::SetDMBulletCount       },
    {&EV_Weapon_SetDMBulletSpread,      &Weapon::SetDMBulletSpread      },
    {&EV_Weapon_SetZoomSpreadMult,      &Weapon::SetZoomSpreadMult      },
    {&EV_Weapon_SetDMZoomSpreadMult,    &Weapon::SetDMZoomSpreadMult    },
    {&EV_Weapon_SetFireSpreadMult,      &Weapon::SetFireSpreadMult      },
    {&EV_Weapon_SetDMFireSpreadMult,    &Weapon::SetDMFireSpreadMult    },
    {&EV_Weapon_DMAmmoRequired,         &Weapon::SetDMAmmoRequired      },
    {&EV_Weapon_DMCantPartialReload,    &Weapon::SetDMCantPartialReload },
    {&EV_Weapon_DMStartAmmo,            &Weapon::SetDMStartAmmo         },
    {&EV_Weapon_SetDMBulletRange,       &Weapon::SetDMBulletRange       },
    {&EV_Weapon_DMCrosshair,            &Weapon::DMCrosshair            },
    {&EV_Weapon_MovementSpeed,          &Weapon::SetMovementSpeed       },
    {&EV_Weapon_DMMovementSpeed,        &Weapon::SetDMMovementSpeed     },
    {&EV_Weapon_MaxFireMovement,        &Weapon::SetMaxFireMovement     },
    {&EV_Weapon_ZoomMovement,           &Weapon::SetZoomMovement        },
    {&EV_Weapon_AmmoPickupSound,        &Weapon::EventAmmoPickupSound   },
    {&EV_Weapon_NoAmmoSound,            &Weapon::EventNoAmmoSound       },
    {&EV_Weapon_MaxMovementSound,       &Weapon::EventMaxMovementSound  },
    {&EV_Weapon_NumFireAnims,           &Weapon::SetNumFireAnims        },
    {&EV_Weapon_NumFireAnims,           &Weapon::SetWeaponSubtype       },
    {&EV_SetCookTime,                   &Weapon::SetCookTime            },
    {&EV_OverCooked,                    &Weapon::OnOverCooked           },
    {&EV_OverCooked_Warning,            &Weapon::OnOverCookedWarning    },
    {&EV_Weapon_SetCurrentFireAnim,     &Weapon::SetCurrentFireAnim     },
    {&EV_Weapon_SetSecondaryAmmoInHud,  &Weapon::SetSecondaryAmmoInHud  },
    //
    // Added in OPM
    //
    {&EV_Weapon_DoneAnimating,          &Weapon::DoneAnimating          },
    {&EV_Weapon_GetPutaway,             &Weapon::EventGetPutaway        },
    {NULL,                              NULL                            }
};

//======================
//Weapon::Weapon
//======================
Weapon::Weapon()
{
    entflags |= ECF_WEAPON;
    m_pCoopRof         = NULL; // HZM coop [real rof] looked up lazily, once the model is set (not archived)
    m_iCoopRofResolved = 0;

    mAIRange = RANGE_SHORT;

    // [2026-08-21] BEFORE the LoadingSavegame return, and these two are not archived - left
    // after it they would be indeterminate on a savegame load, and an uninitialised time makes
    // the term latch at maximum spread permanently.
    m_fCoopSubNext        = 0.0f;   // player memory is not zeroed - seed every member
    m_iCoopTailKnown      = 0;      // HZM coop [sndhooks101]
    m_fCoopTailLast       = -1;
    m_fCoopMoveSpread     = 0.0f;
    m_fCoopMoveSpreadTime = 0.0f;
    // HZM coop [user 2026-09-04] QUICK-DRAW SIDEARM. Same rule as the three above and for the same
    // reason: BEFORE the LoadingSavegame return, and deliberately not archived. A garbage
    // m_bCoopQDrawPosed on a savegame load would restore a junk angle onto a weapon in the
    // player's hands the first time anything called CoopQDrawUnpose().
    m_vCoopQDrawAng       = Vector(0, 0, 0);
    m_bCoopQDrawPosed     = false;
    // HZM coop [user 2026-10-05] use-to-loot: same rule - seeded before the savegame return, not archived
    m_bCoopUseLoot       = false;
    m_bCoopKeepLoot      = false;
    m_iCoopRounds        = -1;
    m_fCoopHandHeat      = 0;
    m_fCoopHandHeatT     = 0;
    m_fCoopHandLock      = 0;
    m_bCoopHandHot       = false;
    m_iCoopHandHeatGun   = -1;
    m_iCoopLootGrantTo   = -1;
    m_fCoopLootGrantTime = 0.0f;

    if (LoadingSavegame) {
        // Archive function will setup all necessary data
        return;
    }

    // Set the weapon class to item by default
    weapon_class = WEAPON_CLASS_ITEM;
    order        = 0;

    // Owner of the weapon
    owner = NULL;

    // Fixed in 2.0
    //  Clear fire spread multiplier values
    // Maximum spread multiplier while firing
    m_fFireSpreadMultTimeCap[0] = 0;
    m_fFireSpreadMultTimeCap[1] = 0;

    // Starting rank of the weapon
    rank = 0;

    // Amount of ammo required for weapon
    INITIALIZE_WEAPONMODE_VAR(ammorequired, 0);

    // Starting ammo of the weapon
    INITIALIZE_WEAPONMODE_VAR(startammo, 0);

    // Amount of ammo the clip can hold
    INITIALIZE_WEAPONMODE_VAR(ammo_clip_size, 0);

    // Amount of ammo in clip
    INITIALIZE_WEAPONMODE_VAR(ammo_in_clip, 0);

    // Amount of time to pass before broadcasting a weapon sound again
    nextweaponsoundtime = 0;

    // Last fire state
    m_fLastFireTime = 0;
    m_eLastFireMode = (firemode_t)-11;

    // The initial state of the weapon
    weaponstate = WEAPON_HOLSTERED;

    // Is the weapon droppable when the owner is killed
    notdroppable = false;

    // Aim animation for behavior of monsters
    aimanim  = -1;
    aimframe = 0;

    m_iAnimSlot = 0;

    // start off unattached
    attached = false;

    // maximum effective firing distance (for autoaim)
    maxrange = 1000;

    // minimum safe firing distance (for AI)
    minrange = 0;

    // speed of the projectile (0 == infinite speed)
    memset(projectilespeed, 0, sizeof(projectilespeed));

    // Weapons don't move
    setMoveType(MOVETYPE_NONE);

    // What type of ammo this weapon fires
    INITIALIZE_WEAPONMODE_VAR(firetype, FT_NONE);

    INITIALIZE_WEAPONMODE_VAR(fire_delay, 0.1f);

    // Init the bullet specs
    INITIALIZE_WEAPONMODE_VAR(projectilespeed, 0);
    INITIALIZE_WEAPONMODE_VAR(bulletdamage, 0);
    INITIALIZE_WEAPONMODE_VAR(bulletlarge, 0);
    INITIALIZE_WEAPONMODE_VAR(bulletcount, 1);
    INITIALIZE_WEAPONMODE_VAR(bulletrange, 4096);
    INITIALIZE_WEAPONMODE_VAR(bulletknockback, 0);
    INITIALIZE_WEAPONMODE_VAR(bulletthroughwood, 0);
    INITIALIZE_WEAPONMODE_VAR(bulletthroughmetal, 0);
    INITIALIZE_WEAPONMODE_VAR(ammo_type, "");
    INITIALIZE_WEAPONMODE_VAR(loopfire, false);
    INITIALIZE_WEAPONMODE_VAR(quiet, qfalse);
    INITIALIZE_WEAPONMODE_VAR(loopfire, qfalse);
    INITIALIZE_WEAPONMODE_VAR(tracercount, 0);
    INITIALIZE_WEAPONMODE_VAR(tracerfrequency, 0);
    INITIALIZE_WEAPONMODE_VAR(tracerspeed, 1);

    for (int i = 0; i < MAX_FIREMODES; i++) {
        INITIALIZE_WEAPONMODE_VAR(viewkickmin[i], 0);
        INITIALIZE_WEAPONMODE_VAR(viewkickmax[i], 0);
    }

    INITIALIZE_WEAPONMODE_VAR(m_fFireSpreadMultAmount, 0);
    INITIALIZE_WEAPONMODE_VAR(m_fFireSpreadMultFalloff, 0);
    INITIALIZE_WEAPONMODE_VAR(m_fFireSpreadMultCap, 0);
    INITIALIZE_WEAPONMODE_VAR(m_fFireSpreadMultTime, 0);
    INITIALIZE_WEAPONMODE_VAR(m_fFireSpreadMult, 0);

    // Init the max amount of time a weapon may be charged (5 seconds)
    INITIALIZE_WEAPONMODE_VAR(min_charge_time, 0);
    INITIALIZE_WEAPONMODE_VAR(max_charge_time, 5);
    charge_fraction = 1.0f;

    // Tag to attach this weapon to on its owner when used in the left hand and in the right hand
    attachToTag_offhand = "tag_weapon_left";
    attachToTag_main    = "tag_weapon_right";
    m_iCoopDiscHold     = 0; // HZM coop [sofix 2026-12-23]

    // putaway is flagged true when the weapon should be put away by state machine
    putaway = false;

    // This is used for setting alternate fire functionality when initializing stuff
    firemodeindex = FIRE_PRIMARY;

    // Name and index
    setName("Unnamed Weapon");

    m_bCanPartialReload = qtrue;
    m_bShareClip        = qfalse;

    // do better lighting on all weapons
    edict->s.renderfx |= RF_EXTRALIGHT;

    // Weapons do not auto aim automatically
    autoaim = false;

    // No crosshair visible
    crosshair = false;

    m_iZoom           = 0;
    m_bAutoZoom       = false;
    m_fZoomSpreadMult = 1.0f;
    m_bSemiAuto       = false;

    // Weapons default to making noise
    next_noise_time       = 0;
    next_noammo_time      = 0;
    next_maxmovement_time = 0;

    // Obviously mustn't reload at first
    m_bShouldReload = false;

    // Used to keep track of last angles and scale before holstering
    lastValid    = qfalse;
    lastScale    = 1.0f;
    holsterScale = 1.0f;

    // Weapon will not be putaway by default when out of ammo
    auto_putaway = qfalse;

    // Weapon will be able to be used when it has no ammo
    use_no_ammo = qtrue;

    INITIALIZE_WEAPONMODE_VAR(meansofdeath, MOD_NONE);

    // Set the stats
    m_iNumShotsFired    = 0;
    m_iNumHits          = 0;
    m_iNumGroinShots    = 0;
    m_iNumHeadShots     = 0;
    m_iNumLeftArmShots  = 0;
    m_iNumRightArmShots = 0;
    m_iNumLeftLegShots  = 0;
    m_iNumRightLegShots = 0;
    m_iNumTorsoShots    = 0;

    // Set the default weapon group
    m_csWeaponGroup    = STRING_EMPTY;
    m_fMovementSpeed   = 1.0f;
    m_fMaxFireMovement = 1.0f;
    m_fZoomMovement    = 1.0f;

    m_sAmmoPickupSound  = "snd_pickup_";
    m_NoAmmoSound       = "snd_noammo";
    m_sMaxMovementSound = "snd_maxmovement";

    // Always has a fire animation
    m_iNumFireAnims    = 1;
    m_iCurrentFireAnim = 0;

    // Default tag to use for muzzle and special effects
    m_sTagBarrel = "tag_barrel";

    m_iWeaponSubtype = 0;

    // Not cooking by default
    m_fCookTime      = 0;
    m_eCookModeIndex = FIRE_PRIMARY;
    // Defaults to no secondary HUD
    m_bSecondaryAmmoInHud = false;

    PostEvent(EV_Weapon_IdleInit, 0);

    last_owner_trigger_time = 0;
}

//======================
//Weapon::Weapon
//======================
Weapon::Weapon(const char *file)
{
    // The tik file holds all the information available for a weapon
    Weapon();
}

//======================
//Weapon::~Weapon
//======================
Weapon::~Weapon()
{
    DetachGun();

    if (owner) {
        RemoveFromOwner();
    }

    entflags &= ~ECF_WEAPON;
}

//======================
//Weapon::Delete
//======================
void Weapon::Delete(void)
{
    if (g_iInThinks) {
        DetachGun();
    }

    Item::Delete();
}

//======================
//Weapon::SetRankEvent
//======================
void Weapon::SetRankEvent(Event *ev)
{
    SetRank(ev->GetInteger(1), ev->GetInteger(2));
}

//======================
//Weapon::SetWeaponType
//======================
void Weapon::SetWeaponType(Event *ev)
{
    weapon_class = G_WeaponClassNameToNum(ev->GetString(1));
}

//======================
//Weapon::SetWeaponGroup
//======================
void Weapon::SetWeaponGroup(Event *ev)
{
    m_csWeaponGroup = ev->GetConstString(1);
}

//======================
//Weapon::SetZoom
//======================
void Weapon::SetZoom(Event *ev)
{
    m_iZoom = ev->GetInteger(1);

    if (ev->NumArgs() > 1) {
        int autozoom = ev->GetInteger(2);

        if (autozoom) {
            m_bAutoZoom = qtrue;
        }
    }
}

//======================
//Weapon::SetSemiAuto
//======================
void Weapon::SetSemiAuto(Event *ev)
{
    m_bSemiAuto = qtrue;
}

//======================
//Weapon::SetAutoPutaway
//======================
void Weapon::SetAutoPutaway(Event *ev)
{
    auto_putaway = ev->GetBoolean(1);
}

//======================
//Weapon::SetUseNoAmmo
//======================
void Weapon::SetUseNoAmmo(Event *ev)
{
    use_no_ammo = ev->GetBoolean(1);
}

//======================
//Weapon::SetStartAmmo
//======================
void Weapon::SetStartAmmo(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    startammo[firemodeindex] = ev->GetInteger(1);
}

//======================
//Weapon::SetDMStartAmmo
//======================
void Weapon::SetDMStartAmmo(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    startammo[firemodeindex] = ev->GetInteger(1);
}

//======================
//Weapon::SetMaxChargeTime
//======================
void Weapon::SetMaxChargeTime(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    max_charge_time[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetMaxChargeTime
//======================
void Weapon::SetMinChargeTime(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    min_charge_time[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::GetMinChargeTime
//======================
float Weapon::GetMinChargeTime(firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));
    return min_charge_time[mode];
}

//======================
//Weapon::GetMinChargeTime
//======================
float Weapon::GetMaxChargeTime(firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));
    return max_charge_time[mode];
}

//======================
//Weapon::SetAmmoRequired
//======================
void Weapon::SetAmmoRequired(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    ammorequired[firemodeindex] = ev->GetInteger(1);
}

//======================
//Weapon::SetDMAmmoRequired
//======================
void Weapon::SetDMAmmoRequired(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    ammorequired[firemodeindex] = ev->GetInteger(1);
}

//======================
//Weapon::GetAmmoType
//======================
str Weapon::GetAmmoType(firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    mode = m_bShareClip ? FIRE_PRIMARY : mode;
    return ammo_type[mode];
}

//======================
//Weapon::SetAmmoType
//======================
void Weapon::SetAmmoType(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));

    if ((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES)) {
        ammo_type[firemodeindex] = ev->GetString(1);
    } else {
        warning("Weapon::SetAmmoType", "Invalid mode %d\n", firemodeindex);
        return;
    }
}

//======================
//Weapon::SetAmmoAmount
//======================
void Weapon::SetAmmoAmount(int amount, firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    mode = m_bShareClip ? FIRE_PRIMARY : mode;

    // If the clip can hold ammo, then set the amount in the clip to the specified amount
    if (ammo_clip_size[mode]) {
        ammo_in_clip[mode] = amount;
    }
}

//======================
//Weapon::GetClipSize
//======================
int Weapon::GetClipSize(firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    mode = m_bShareClip ? FIRE_PRIMARY : mode;

    if ((mode >= 0) && (mode < MAX_FIREMODES)) {
        return ammo_clip_size[mode];
    } else {
        warning("Weapon::GetClipSize", "Invalid mode %d\n", mode);
        return 0;
    }
}

//======================
//Weapon::UseAmmo
//======================
void Weapon::UseAmmo(int amount, firemode_t mode)
{
    mode = m_bShareClip ? FIRE_PRIMARY : mode;

    if (UnlimitedAmmo(mode) && (!owner || !owner->isClient())) {
        return;
    }

    // Remove ammo from the clip if it's available
    if (ammo_clip_size[mode]) {
        ammo_in_clip[mode] -= amount;
        if (ammo_in_clip[mode] < 0) {
            warning("UseAmmo", "Used more ammo than in clip.\n");
            ammo_in_clip[mode] = 0;
        }
        if (!ammo_in_clip[mode]) {
            SetShouldReload(qtrue);
        }
        owner->AmmoAmountInClipChanged(ammo_type[mode], ammo_in_clip[mode]);
    } else {
        assert(owner);
        if (owner && owner->isClient() && !UnlimitedAmmo(mode)) {
            // Remove ammo from the player's inventory
            owner->UseAmmo(ammo_type[mode], ammorequired[mode]);
        }
    }
}

/*
//======================
//Weapon::GetMuzzlePosition
//======================
void Weapon::GetMuzzlePosition
	(
   Vector *position,
	Vector *forward,
	Vector *right,
	Vector *up
	)

	{
   orientation_t  weap_or, barrel_or, orient;
   Vector         pos;
   vec3_t         mat[3]={0,0,0,0,0,0,0,0,0};
   vec3_t         orient[3];
   int            i, mi, tagnum;
   
	assert( owner );

	// We should always have an owner
	if ( !owner )
		{
		return;
		}

   // Get the owner's weapon orientation ( this is custom code and doesn't use the GetTag function
   // because we need to use the saved off fire_frame and fire_animation indexes from the owner
   mi = owner->edict->s.modelindex;
   
   tagnum = gi.Tag_NumForName( mi, current_attachToTag.c_str() );

   if ( tagnum < 0 )
      {
      warning( "Weapon::GetMuzzlePosition", "Could not find tag \"%s\"", current_attachToTag.c_str() );
      pos = owner->centroid;
      AnglesToAxis( owner->angles, mat );
      goto out;
      }

   // Get the orientation based on the frame and anim stored off in the owner.
   // This is to prevent weird timing with getting orientations on different frames of firing
   // animations and the orientations will not be consistent.
   
   AnglesToAxis( owner->angles, owner->orientation );

   orient = gi.Tag_OrientationEx( mi,
                              owner->CurrentAnim( legs ),
                              owner->CurrentFrame( legs ),
                              tagnum & TAG_MASK, 
                              owner->edict->s.scale,
                              owner->edict->s.bone_tag,
                              owner->edict->s.bone_quat,
                              0,
                              0, 
                              1.0f,
                              ( owner->edict->s.anim & ANIM_BLEND ) != 0, 
                              ( owner->edict->s.torso_anim & ANIM_BLEND ) != 0, 
                              owner->GetFiringAnim(),
                              owner->GetFiringFrame(),
                              0,
                              0,
                              1.0f
                            );
   
   // Transform the weapon's orientation through the owner's orientation
   // Player orientation is normally based on the player's view, but we need
   // it to be based on the model's orientation, so we calculate it here.
   AnglesToAxis( owner->angles, orient );
   VectorCopy( owner->origin, weap_or.origin );
   for ( i=0;  i<3; i++ ) 
      {
      VectorMA( weap_or.origin, orient.origin[i], orient[i], weap_or.origin );
      }

   MatrixMultiply( orient.axis, orient, weap_or.axis );

   // For debugging
   G_DrawCoordSystem( weap_or.origin, weap_or.axis[0], weap_or.axis[1], weap_or.axis[2], 50 );
   
   // Get the tag_barrel orientation from the weapon
   if ( !this->GetRawTag( "tag_barrel", &barrel_or ) )
      {
      //warning( "Weapon::GetMuzzlePosition", "Could not find tag_barrel\n" );
      pos = owner->centroid;
      AnglesToAxis( owner->angles, mat );
      goto out;      
      }
   
   //gi.DPrintf( "anim:%d frame:%d\n", this->CurrentAnim(), this->CurrentFrame() );

   // Translate the barrel's orientation through the weapon's orientation
   VectorCopy( weap_or.origin, pos );

   for ( i = 0 ; i < 3 ; i++ ) 
      {
		VectorMA( pos, barrel_or.origin[i], weap_or.axis[i], pos );
	   }

   MatrixMultiply( barrel_or.axis, weap_or.axis, mat );

#if 0
   gi.DPrintf( "own_angles: %0.2f %0.2f %0.2f\n", owner->angles[0], owner->angles[1], owner->angles[2] );
   gi.DPrintf( "own_orient: %0.2f %0.2f %0.2f\n", owner->orientation[0][0], owner->orientation[0][1], owner->orientation[0][2] );
   gi.DPrintf( "bone forward:  %0.2f %0.2f %0.2f\n", orient.axis[0][0], orient.axis[0][1], orient.axis[0][2] );
   gi.DPrintf( "barrel forward: %0.2f %0.2f %0.2f\n", barrel_or.axis[0][0], barrel_or.axis[0][1], barrel_or.axis[0][2] );
   gi.DPrintf( "weapon forward: %0.2f %0.2f %0.2f\n", weap_or.axis[0][0], weap_or.axis[0][1], weap_or.axis[0][2] );
   gi.DPrintf( "mat forward: %0.2f %0.2f %0.2f\n \n", mat[0][0], mat[0][1], mat[0][2] );
#endif

   // For debugging
   G_DrawCoordSystem( pos, mat[0], mat[1], mat[2], 30 );

   // Ok - we now have a position, forward, right, and up
out:
   if ( position )
		{
		*position = pos;
		}

	if ( forward )
		{
		*forward = mat[0];
		}

	if ( right )
		{
		*right = mat[1];
		}

	if ( up )
		{
		*up = mat[2];
		}
   }
*/

//======================
//Weapon::GetMuzzlePosition
//======================
void Weapon::GetMuzzlePosition(vec3_t position, vec3_t vBarrelPos, vec3_t forward, vec3_t right, vec3_t up)
{
    orientation_t weap_or, barrel_or, orient;
    Vector        delta;
    Vector        aim_angles;
    int           tagnum;
    int           i;

    owner = (Player *)this->owner.Pointer();

    // We should always have an owner
    if (!owner) {
        if (IsSubclassOfVehicleTurretGun()) {
            VehicleTurretGun *t = (VehicleTurretGun *)this;
            owner               = (Player *)t->GetRemoteOwner().Pointer();
        }
    }

    if (owner) {
        tagnum = gi.Tag_NumForName(owner->edict->tiki, current_attachToTag.c_str());

        // Get the orientation based on the frame and anim stored off in the owner.
        // This is to prevent weird timing with getting orientations on different frames of firing
        // animations and the orientations will not be consistent.
        AnglesToAxis(owner->angles, owner->orientation);

        orient = G_TIKI_Orientation(owner->edict, tagnum);

        if (owner->IsSubclassOfPlayer()) {
            Player *player;

            // Use the player's torso angles to determine direction, but use the actual barrel to determine position

            player = static_cast<Player *>(owner.Pointer());

            if (forward || right || up) {
                AngleVectors(player->m_vViewAng, forward, right, up);
            }

            VectorCopy(player->m_vViewPos, position);

            // HZM coop - BLIND FIRE over LOW cover [214]: the crouched eye (m_vViewPos, ~48u)
            // sits level with the obstacle the player is tucked behind, so shots would hit the
            // cover itself. The blind-fire anim holds the gun OVERHEAD - raise the fire origin
            // to match (coop_blindfireRaise units, default clears any pose-valid obstacle, whose
            // top is always below the 58u head trace). Wall blind-fire shoots away from the wall
            // and needs no offset.
            // [user 2026-08-07] Gate on the POSE, not on IsCoopBlindfiring(). The blind-fire flag
            // clears the instant the trigger is released or the clip runs dry, but the COVER_*_FIRE
            // ANIMATION keeps emitting its remaining "fire" frame commands - and those trailing
            // rounds lost the raise and went straight into the cover. Both reported symptoms (the
            // last shot on ammo-out, and a few shots after letting go of auto fire) are that.
            // While crouched in low cover the gun is held overhead regardless, so the raise is
            // correct for any shot from that pose. Peek is excluded: RMB stands the player up for
            // real aimed fire and must not be offset.
            if (player->IsCoopCoverLow() && !player->IsCoopCoverPeek()) {
                cvar_t *pRaise = gi.Cvar_Get("coop_blindfireRaise", "32", CVAR_ARCHIVE);

                position[2] += pRaise ? pRaise->value : 26.0f;
            }

            if (this->GetRawTag(GetTagBarrel(), &barrel_or) && vBarrelPos) {
                VectorCopy(owner->origin, vBarrelPos);
                for (i = 0; i < 3; i++) {
                    VectorMA(vBarrelPos, orient.origin[i], owner->orientation[i], vBarrelPos);
                }

                MatrixMultiply(orient.axis, owner->orientation, weap_or.axis);
                for (i = 0; i < 3; i++) {
                    VectorMA(vBarrelPos, barrel_or.origin[i], weap_or.axis[i], vBarrelPos);
                }
            } else if (vBarrelPos) {
                VectorCopy(position, vBarrelPos);
            }
        } else {
            VectorCopy(owner->origin, position);

            for (i = 0; i < 3; i++) {
                VectorMA(position, orient.origin[i], owner->orientation[i], position);
            }

            MatrixMultiply(orient.axis, owner->orientation, weap_or.axis);

            if (this->GetRawTag(GetTagBarrel(), &barrel_or)) {
                for (i = 0; i < 3; i++) {
                    VectorMA(position, barrel_or.origin[i], weap_or.axis[i], position);
                }
            }

            if (vBarrelPos) {
                VectorCopy(position, vBarrelPos);
            }

            // HZM coop [sofix 2026-12-23] bug-14004: a stock gun hangs on tag_weapon_right, whose x axis IS the barrel.
            // The disc-hold copies hang on the hand bone itself (Bip01 L / R Hand), whose x axis lies 14 to 34 degrees
            // beside the barrel, so GunTarget took the barrel for off target and sent the round along the hand. There
            // the barrel's direction is the gun's own tag_barrel, drawn through the hand.
            Vector vBarrelDir = weap_or.axis[0];

            if (!Q_stricmpn(current_attachToTag.c_str(), "Bip01", 5) && this->GetRawTag(GetTagBarrel(), &barrel_or)) {
                vBarrelDir = vec_zero;
                for (i = 0; i < 3; i++) {
                    vBarrelDir += Vector(weap_or.axis[i]) * barrel_or.axis[0][i];
                }
            }

            delta      = owner->GunTarget(false, position, vBarrelDir) - position;
            aim_angles = delta.toAngles();

            if (forward || right || up) {
                AngleVectors(aim_angles, forward, right, up);
            }
        }
    } else {
        if (forward || right || up) {
            AngleVectors(angles, forward, right, up);
        }

        VectorCopy(origin, position);

        if (this->GetRawTag(GetTagBarrel(), &barrel_or)) {
            AnglesToAxis(angles, weap_or.axis);

            for (i = 0; i < 3; i++) {
                VectorMA(position, barrel_or.origin[i], weap_or.axis[i], position);
            }
        }

        if (vBarrelPos) {
            VectorCopy(position, vBarrelPos);
        }
    }
}

//======================
//Weapon::SetAmmoClipSize
//======================
void Weapon::SetAmmoClipSize(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    ammo_clip_size[firemodeindex] = ev->GetInteger(1);
}

//======================
//Weapon::SetAmmoInClip
//======================
void Weapon::SetAmmoInClip(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    ammo_in_clip[firemodeindex] = ev->GetInteger(1);
}

//======================
//Weapon::SetShareClip
//======================
void Weapon::SetShareClip(Event *ev)
{
    m_bShareClip = qtrue;
}

//======================
//Weapon::SetTagBarrel
//======================
void Weapon::SetTagBarrel(const char *tagBarrel)
{
    m_sTagBarrel = tagBarrel;
}

//======================
//Weapon::GetTagBarrel
//======================
str Weapon::GetTagBarrel() const
{
    return m_sTagBarrel;
}

//======================
//Weapon::Shoot
//======================
// [coverlook] the blind-fire / cover-throw probe (BG_CoopBlindfireAimEx): nothing solid between two points.
// ctx = the player (passent). MASK_SOLID: world brushes and solid brush entities, never bodies.
qboolean G_CoopCoverClear(const vec3_t s, const vec3_t e, void *ctx)
{
    trace_t tr = G_Trace(Vector(s), vec_zero, vec_zero, Vector(e), (Entity *)ctx, MASK_SOLID, qfalse, "CoopBfClear");

    return (tr.fraction >= 1.0f && !tr.startsolid && !tr.allsolid) ? qtrue : qfalse;
}

int g_coopAiShots = 0; // HZM [v1.10.64] coop_aiStat: rounds fired by AI (A/B probe for coop_ffLine)

void Weapon::Shoot(Event *ev)
{
    if (owner && owner->IsSubclassOfActor()) {
        g_coopAiShots++;
    }
    Vector     pos, forward, right, up, vBarrel, delta;
    firemode_t mode = FIRE_PRIMARY;
    qboolean   mc;
    // [v1.10.51] carried-MG heat: every round fired adds its share; a cook-off locks the gun and hisses (turret recipe)
    if (CoopHandHeatGun()) {
        CoopHandHeatDecay();
        m_fCoopHandHeat += BG_CoopHandHeatPerRound(item_name.c_str()) * (m_bCoopHandHot ? 2.5f : 1.0f);   // [v1.10.64] per-gun table
        if (m_fCoopHandHeat >= 100.0f) {
            m_fCoopHandHeat = 100.0f;
            if (!m_bCoopHandHot) {
                m_bCoopHandHot  = true;
                m_fCoopHandLock = level.time + 2.0f;
                // HZM coop [v1.10.63 dailies] N9: the carrier's last cook-off time (Cool Barrel resets its run on it)
                if (owner && owner->IsSubclassOfPlayer()) {
                    owner->Vars()->SetVariable("coop_mgCookT", level.time);
                }
                Sound("coop_mg_overheat");
                if (gi.Cvar_Get("coop_fireDebug", "0", 0)->integer) {
                    gi.Printf("^~^~^ HANDHEAT cooked %s t=%.2f\n", item_name.c_str(), level.time);
                }
            }
        }
    }


    // HZM coop [user 07-12] fire diagnostics counterpart: confirms a shot actually reached Shoot
    {
        static cvar_t *pFireDbg = NULL;
        if (!pFireDbg) { pFireDbg = gi.Cvar_Get("coop_fireDebug", "0", 0); }
        if (pFireDbg->integer) {
            gi.Printf("^~^~^ FIREDBG SHOOT %s args=%d\n", item_name.c_str(), ev->NumArgs());
        }
    }

    if (ev->NumArgs() > 0) {
        mode = WeaponModeNameToNum(ev->GetString(1));

        if (mode == FIRE_ERROR) {
            return;
        }

        if (ev->NumArgs() > 1) {
            SetTagBarrel(ev->GetString(2));
        }
    }

    if (owner && owner->IsSubclassOfSentient() && owner->m_bOvercookDied) {
        owner->m_bOvercookDied = false;
        return;
    }

    // HZM coop [user 2026-08-28] GUN SUB LAYER. Retail gunfire carries no low end at all: the aliases
    // are a crack and a tail, and the shot has no body. This adds the missing half a shot ABOVE the
    // existing alias rather than replacing it - the sub is felt, not heard, so it must layer under the
    // sound the player already recognises.
    //
    // Server-side and per-weapon, because this is the only place the exact weapon is known. The cgame
    // bullet hook that carries the distance tail sees only iLarge (a 2-bit bullet size), which cannot
    // tell a Luger from a Panzerschreck - and weight is the entire point of the feature.
    //
    // RATE LIMITED, and that is not just budget: an MG at 600 RPM would fire ten of these a second and
    // the low end would turn to mud. A periodic thump under sustained fire reads as a heavy weapon far
    // better than one thump per round does, and it keeps the sound-channel cost near a pistol's.
    {
        static cvar_t *pSub = NULL, *pSubGap = NULL, *pSubVol = NULL;
        if (!pSub) {
            pSub    = gi.Cvar_Get("coop_gunSub", "1", CVAR_ARCHIVE);
            pSubGap = gi.Cvar_Get("coop_gunSubGap", "0.11", CVAR_ARCHIVE);   // seconds between thumps
            pSubVol = gi.Cvar_Get("coop_gunSubVol", "1.0", CVAR_ARCHIVE);
        }
        // HZM coop [eagunbass 2026-12-03] not for an AI shooter on a European Assault disc mission: its gun plays the
        // disc's own pre-mixed NPC shot (eadiscsfx), which already carries the original's thump and boom layers with
        // their own falloffs; this 90-116 Hz sub on top took an AI MP40 shot at 10-25 m from 54 % to 61-63 % of its
        // energy under 250 Hz, where the original is 7-50 % ('Ea guns sound bass heavy when they shoot at me').
        const bool bDiscAi = owner && owner->IsSubclassOfActor() && !Q_stricmpn(level.mapname.c_str(), "coop_ea_", 8);
        if (pSub->integer && !bDiscAi && level.time >= m_fCoopSubNext) {
            int         cls = GetWeaponClass();
            const char *pAl = NULL;

            if (cls & WEAPON_CLASS_HEAVY)                             { pAl = "snd_gun_sub_massive"; }
            // WEAPON_CLASS_ITEM is deliberately absent: thrown items route through Shoot too, and a
            // chest-thump on a grenade toss would be plainly wrong. No alias = no layer, which is right.
            else if (cls & WEAPON_CLASS_MG)                           { pAl = "snd_gun_sub_heavy"; }
            else if (cls & WEAPON_CLASS_RIFLE)                        { pAl = "snd_gun_sub_mid"; }
            else if (cls & (WEAPON_CLASS_PISTOL | WEAPON_CLASS_SMG))  { pAl = "snd_gun_sub_light"; }

            if (pAl) {
                // heft already encodes this weapon's weight for recoil, droop and movement - reuse it
                // so the sub cannot drift out of agreement with the rest of the feel.
                float fVol = pSubVol->value * (0.55f + 0.75f * CoopHeft());
                float fGap = (pSubGap->value > 0.01f) ? pSubGap->value : 0.11f;

                m_fCoopSubNext = level.time + fGap;
                Sound(pAl, CHAN_AUTO, fVol);
            }
        }
    }

    mc = MuzzleClear();

    // If we are in loopfire, we need to keep checking ammo and using it up
    if (loopfire[mode]) {
        if (HasAmmo(mode) && mc) {
            // Use up the appropriate amount of ammo, it's already been checked that we have enough
            UseAmmo(ammorequired[mode], mode);
        } else {
            ForceIdle();
        }
    }

    // If the muzzle is not clear, then change to a clear animation, otherwise punt out.
    if (!mc) {
        ForceIdle();
        return;
    }

    CoopArmRelTail(mode); // HZM coop [sndhooks101] a round left: (re)arm the burst's release tail

    GetMuzzlePosition(pos, vBarrel, forward, right, up);

    if (owner && owner->IsSubclassOfPlayer()) {
        const char *wg = Director.GetString(GetWeaponGroup());
        if (!Q_stricmp("binoculars", wg)) {
            trace_t trace;
            Vector  vEnd = pos + forward * 16384.0f;
            trace = G_Trace(pos, vec_zero, vec_zero, vEnd, owner, MASK_SHOT, qfalse, "coop_binoculars");
            Event parms(EV_Listener_ExecuteScript, 2);
            parms.AddEntity((Entity *)owner.Pointer());
            parms.AddVector(trace.endpos);
            Director.ExecuteThread("coop_mod/officer.scr", "binoculars_fired", parms);
            return;
        }
    }

    ApplyFireKickback(forward, 1000.0);

    if (firetype[mode] != FT_LANDMINE || CanPlaceLandmine(pos, owner)) {
        if (m_fFireSpreadMultAmount[mode] != 0.0f) {
            float fTime = level.time - m_fFireSpreadMultTime[mode];

            if (fTime <= m_fFireSpreadMultTimeCap[mode]) {
                float fDecay = fTime * m_fFireSpreadMultFalloff[mode];

                if (m_fFireSpreadMult[mode] <= 0.0f) {
                    m_fFireSpreadMult[mode] -= fDecay;

                    if (m_fFireSpreadMult[mode] > 0.0f) {
                        m_fFireSpreadMult[mode] = 0.0f;
                    }
                } else {
                    m_fFireSpreadMult[mode] -= fDecay;

                    if (m_fFireSpreadMult[mode] < 0.0f) {
                        m_fFireSpreadMult[mode] = 0.0f;
                    }
                }
            } else {
                m_fFireSpreadMult[mode] = 0.0f;
            }

            m_fFireSpreadMultTime[mode] = level.time;
        }

        switch (firetype[mode]) {
        case FT_PROJECTILE:
            // [coverlook] coop_coverProbe 1: where a player's projectile left from and along what
            if (owner && owner->IsSubclassOfPlayer() && gi.Cvar_Get("coop_coverProbe", "0", 0)->integer) {
                gi.Printf("^~^~^ NADETHROW t=%.2f cover=%d pos=%.0f %.0f %.0f dir=%.2f %.2f %.2f charge=%.2f\n", level.time,
                          (((Player *)owner.Pointer())->IsCoopCoverWall() ? 1 : 0) + (((Player *)owner.Pointer())->IsCoopCoverLow() ? 2 : 0),
                          pos[0], pos[1], pos[2], forward[0], forward[1], forward[2], charge_fraction);
            }
            {
                Projectile *pr = ProjectileAttack(pos, forward, owner, projectileModel[mode], charge_fraction, 0, this);

                // [coverlook] a grenade thrown from cover goes to the cue point (Player::CoopCoverThrowSolve)
                if (pr && owner && owner->IsSubclassOfPlayer() && (GetWeaponClass() & WEAPON_CLASS_GRENADE)
                    && ((Player *)owner.Pointer())->CoopCoverThrowActive()) {
                    ((Player *)owner.Pointer())->CoopCoverThrowApply(pr);
                }
            }
            break;
        case FT_LANDMINE:
            PlaceLandmine(pos, owner, projectileModel[mode], this);
            break;
        case FT_DEFUSE:
            DefuseObject(forward, owner, bulletrange[mode]);
            break;
        case FT_BULLET:
            {
                Vector            vSpread;
                float             fSpreadFactor;
                int               tracerFrequency;
                SafePtr<Sentient> ownerPtr;

                if (owner) {
                    if (owner->client) {
                        Player *player = (Player *)owner.Pointer();

                        fSpreadFactor = GetSpreadFactor(mode);

                        vSpread       = bulletspreadmax[mode] * fSpreadFactor;
                        fSpreadFactor = 1.0f - fSpreadFactor;
                        vSpread += bulletspread[mode] * fSpreadFactor;
                        // HZM coop [user 2026-08-27] MOUNTED KILLS THE SUSTAINED-FIRE BLOOM.
                        // m_fFireSpreadMult is the cone opening up as you hold the trigger, and it is
                        // the single reason a machine gun is useless in long bursts here. Every game
                        // that ships weapon mounting lets a rested MG hold a burst without the cone
                        // blowing out - that IS the reason to mount one. The BASE spread is untouched;
                        // only the growth term is suppressed, so a mounted gun is not more accurate on
                        // the first round, it just stops getting worse on the twentieth.
                        {
                            static cvar_t *pBB = NULL;
                            float          fBr = player->CoopBraceEnv();
                            float          fBloom = m_fFireSpreadMult[mode];
                            if (!pBB) { pBB = gi.Cvar_Get("coop_braceBloom", "0.85", CVAR_ARCHIVE); }
                            if (fBr > 0.0f) {
                                fBloom *= 1.0f - fBr * ((pBB ? pBB->value : 0.85f));
                            }
                            vSpread *= fBloom + 1.0f;
                        }

                        // HZM coop [user 2026-08-24] STANCE ACCURACY. This chain had NO stance term at
                        // all - it lerped on VELOCITY alone, so crouched-still and standing-still shot
                        // identically and going prone bought nothing. Braced on the ground is the
                        // biggest real accuracy gain there is, so it should feel decisive.
                        // Applied AFTER the sustained-fire bloom so it scales the whole spread instead
                        // of being erased by the next multiplier. Both fire paths get it - there are
                        // two copies of this block and patching one would work in SP and not MP.
                        {
                            static cvar_t *pPr = NULL, *pCr = NULL;
                            if (!pPr) { pPr = gi.Cvar_Get("coop_proneSpread", "0.35", CVAR_ARCHIVE); }
                            if (!pCr) { pCr = gi.Cvar_Get("coop_crouchSpread", "0.80", CVAR_ARCHIVE); }
                            if (player->m_bCoopProne) {
                                vSpread *= (pPr->value > 0.02f) ? pPr->value : 0.02f;
                            } else if (player->client->ps.pm_flags & PMF_DUCKED) {
                                vSpread *= (pCr->value > 0.02f) ? pCr->value : 0.02f;
                            }
                        }

                        // HZM coop [user 2026-08-27] BRACED - the gun is resting on something.
                        // Stacks with the stance term above rather than replacing it, so braced
                        // crouch beats plain crouch but still loses to prone: the stance ladder
                        // keeps its order. Prone never braces (gated server-side), so the two
                        // cannot compound into a free sniper rifle. Same both-copies rule as the
                        // block above - patching one works in SP and not MP.
                        {
                            static cvar_t *pBs = NULL;
                            float          fBr = player->CoopBraceEnv();
                            if (!pBs) { pBs = gi.Cvar_Get("coop_braceSpread", "0.35", CVAR_ARCHIVE); }
                            if (fBr > 0.0f) {
                                float m = (pBs->value > 0.02f) ? pBs->value : 0.02f;
                                vSpread *= 1.0f - fBr * (1.0f - m);
                            }
                        }

                        // HZM coop [user 2026-08-27] AIMING DOWN THE SIGHTS MAKES YOU ACCURATE.
                        //
                        // It did not. This chain had terms for sustained fire, stance, bracing,
                        // movement, breath, stress, zoom and blindfire - and nothing at all for the
                        // ADS button, so hip-firing an MG42 standing still was exactly as accurate as
                        // aiming it. That inverts the reward for the mod's flagship system: every
                        // other feature assumes sights are worth using.
                        //
                        // Multiplicative like every other term, so it composes with stance and brace
                        // rather than overriding them. Both fire-path copies, per the warning above.
                        {
                            static cvar_t *pAds = NULL;
                            int            btn  = player->GetLastButtons();
                            if (!pAds) { pAds = gi.Cvar_Get("coop_adsSpread", "0.55", CVAR_ARCHIVE); }
                            // HZM MP - Aim Down Sights OFF (host realism toggle): drop the iron-sight ADS
                            // accuracy bonus so RMB reads as stock (MP only, 0 in coop). SCOPED rifles keep
                            // it - their zoom is IsZoomed(), not this button (decision H2).
                            if ((player->IsZoomed() || ((btn & BUTTON_COOPADS) && !player->CoopMpRealismOff(MPREALISM_NOADS))) && pAds->value > 0.02f
                                && pAds->value < 1.0f) {
                                vSpread *= pAds->value;
                            }
                        }

                        // HZM coop [user 2026-08-21] MOVEMENT PUNISHMENT. "If you move, the gun
                        // bounces out of true alignment... to hit a target you must fully stop, wait
                        // a brief fraction of a second for your soldier to steady the weapon."
                        //
                        // The SETTLE is the feature, not the penalty. A penalty keyed only on current
                        // velocity would make stopping instantly accurate, which teaches nothing and
                        // feels like a switch. Instead the term rises immediately with speed and then
                        // bleeds off over coop_moveSpreadSettle seconds, so the moment after you stop
                        // is still unsteady and holding still is an actual decision.
                        //
                        // Sampled per shot rather than per frame: no think, no timer to leak, and the
                        // elapsed time since the previous shot is exactly the settle window. A player
                        // who stops and waits before firing gets the full recovery for free.
                        {
                            static cvar_t *pMS = NULL, *pMSSet = NULL;
                            float          mv, settle, dtq;

                            if (!pMS)    { pMS    = gi.Cvar_Get("coop_moveSpread", "1.0", CVAR_ARCHIVE); }
                            if (!pMSSet) { pMSSet = gi.Cvar_Get("coop_moveSpreadSettle", "0.6", CVAR_ARCHIVE); }

                            if (pMS->value > 0.0f) {
                                settle = (pMSSet->value > 0.05f) ? pMSSet->value : 0.6f;
                                // lengthXY, not length: a glued vehicle rider inherits the
                                // vehicle velocity and a falling player has a large Z - either
                                // would sit at maximum spread through no choice of their own.
                                mv     = player->velocity.lengthXY()
                                         / ((sv_runspeed->integer > 0) ? sv_runspeed->integer : 287);
                                if (player->client
                                    && (player->client->ps.pm_flags & PMF_NO_MOVE)) {
                                    mv = 0.0f; // glued rider: not their movement
                                }
                                if (mv > 1.0f) {
                                    mv = 1.0f;
                                }
                                dtq = level.time - m_fCoopMoveSpreadTime;
                                if (dtq < 0.0f) {
                                    dtq = 0.0f; // level restart
                                }
                                m_fCoopMoveSpreadTime = level.time;

                                if (mv > m_fCoopMoveSpread) {
                                    m_fCoopMoveSpread = mv; // moving costs you immediately
                                } else {
                                    m_fCoopMoveSpread -= dtq / settle; // ... and recovers on a clock
                                    if (m_fCoopMoveSpread < mv) {
                                        m_fCoopMoveSpread = mv;
                                    }
                                }
                                if (m_fCoopMoveSpread < 0.0f) { m_fCoopMoveSpread = 0.0f; }
                                else if (m_fCoopMoveSpread > 1.0f) { m_fCoopMoveSpread = 1.0f; }

                                vSpread *= 1.0f + m_fCoopMoveSpread * 2.5f * pMS->value;
                            }
                        }

                        // HZM coop [user 2026-08-17] HOLD-BREATH ACCURACY. The breath-hold already
                        // existed but was PURELY COSMETIC: cg_view.c steadies the ADS sway on the
                        // client and the server never knew, so where the round actually went was
                        // unchanged. Steadying the picture without steadying the shot is the worst
                        // of both - it looks like it should help and does not.
                        //
                        // No new networking needed: the condition is ADS + the run key and BOTH are
                        // already in the usercmd the server holds (BUTTON_COOPADS is bit 13 from the
                        // ADS rework, BUTTON_RUN is stock). Reading them off last_ucmd makes the
                        // state inherently self-clearing - let go and the very next shot uses normal
                        // spread, which is exactly "should be undone when you let go of breathe",
                        // with no timer to leak and no flag to get stuck.
                        //
                        // SEMI-AUTO ONLY, per the request: m_bSemiAuto is the weapon's own flag, so
                        // a held-breath Thompson or MG42 still sprays. Spread is MULTIPLIED, never
                        // zeroed - dead-zero reads as hitscan-perfect and strips the weapon of its
                        // character; 0.10 leaves a tenth of the cone, effectively point-of-aim at
                        // rifle range. Live-tunable via coop_breathAccuracy.
                        if (m_bSemiAuto) {
                            static cvar_t *pBreathAcc = NULL;
                            if (!pBreathAcc) {
                                pBreathAcc = gi.Cvar_Get("coop_breathAccuracy", "0.10", CVAR_ARCHIVE);
                            }
                            if (pBreathAcc->value > 0.0f && pBreathAcc->value < 1.0f) {
                                // [user 2026-08-17] Ask the PLAYER, not the raw buttons. Two bugs
                                // in one: the old test read BUTTON_RUN as "walk key held" when the
                                // sense is INVERTED (with always-run the bit is CLEARED while the
                                // walk key is down), so the bonus applied when NOT holding breath;
                                // and it ignored the hold-time budget, so it outlived the sway.
                                // Player::TickCoopBreath now runs the same state machine the client
                                // uses for the sway, so the two end on the same frame.
                                if (player->IsCoopBreathSteady()) {
                                    vSpread *= pBreathAcc->value;
                                }
                            }
                        }

                        // HZM coop [user 2026-08-25] STRESS WIDENS THE CONE.
                        //
                        // The stress system moved the view weapon and nothing else, which the user
                        // called correctly: "the gun obviously shakes a lot, but the actual crosshair
                        // is steady which means its still practically perfect aim". The cgame comment
                        // had flagged exactly this as deliberate - "COSMETIC ONLY ... making it
                        // functional is a combat-balance change and a separate decision" - and this is
                        // that decision, taken by the user on 2026-08-25.
                        //
                        // SERVER stress, never the client's: cg_view.c's scalar is built partly from a
                        // client re-simulation of stamina that its own comment calls 'known to diverge'.
                        // Player::TickCoopStress recomputes the same weights from authoritative state.
                        //
                        // Multiplied like every other term in this chain (prone/crouch, movement,
                        // breath, zoom) so it composes instead of overriding: a calm player is exactly
                        // as accurate as before, which keeps this from being a stealth nerf.
                        {
                            static cvar_t *pStrSp = NULL;
                            if (!pStrSp) {
                                pStrSp = gi.Cvar_Get("coop_stressSpread", "1.0", CVAR_ARCHIVE);
                            }
                            if (pStrSp->value > 0.0f) {
                                vSpread *= 1.0f + player->CoopStress() * pStrSp->value;
                            }
                        }

                        if (m_iZoom) {
                            if (player->IsSubclassOfPlayer() && player->IsZoomed()) {
                                vSpread *= 1.0f + fSpreadFactor * (m_fZoomSpreadMult - 1.0f);
                            }
                        }

                        // HZM coop - BLIND FIRE [214]: while the shooter is spraying from the
                        // take-cover pose (Player::TickCoopCover sets m_bCoopBlindfire), scale the
                        // bullet spread up by coop_blindfireSpread - unaimed fire is a suppression
                        // tool, not a free accurate shot. Live-tunable for feel.
                        if (player->IsSubclassOfPlayer() && player->IsCoopBlindfiring()) {
                            cvar_t *pBlind  = gi.Cvar_Get("coop_blindfireSpread", "3.0", CVAR_ARCHIVE);
                            float   fBlind  = pBlind ? pBlind->value : 3.0f;

                            if (fBlind > 0.0f) {
                                vSpread *= fBlind;
                            }
                        }
                    }
                } else {
                    vSpread = (bulletspreadmax[mode] + bulletspread[mode]) * 0.5f;
                }

                // Don't display tracers if the owner is a player for non-turret weapons
                // It would have some artifacts for the first person model, as the tracer is created from the world model
                if ((g_target_game == TG_MOH || g_gametype->integer == GT_SINGLE_PLAYER) && owner
                    && owner->IsSubclassOfPlayer()) {
                    if (IsSubclassOfTurretGun()) {
                        tracerFrequency = 3;
                    } else {
                        tracerFrequency = 0;
                    }
                } else {
                    tracerFrequency = tracerfrequency[mode];
                }

                ownerPtr = owner;

                if (!owner && IsSubclassOfVehicleTurretGun()) {
                    VehicleTurretGun *turretGun = static_cast<VehicleTurretGun *>(this);
                    ownerPtr                    = turretGun->GetRemoteOwner();
                }

                // HZM coop [user 2026-11-01] COVER v3 BLIND FIRE AIM: "the gun points along the open side,
                // never into the wall". Bent by the SAME shared function the cgame crosshair projects with
                // (BG_CoopBlindfireAim), from the cover pack pmove maintains - wall at an edge: the round
                // leaves from the corner itself into the open sector past it; wall without an edge: out
                // from the wall only; low: forward over the top, never down into it. Gated on the POSE (not
                // the blindfire flag) for the same reason as the low-cover muzzle raise: the cover-fire
                // clip's trailing "fire" frames run after the trigger lifts. Peek (RMB) is real aimed fire
                // and never gets here. Replaces the v2 50-degree swing, which steered from a side the
                // client could not see and so could never be shown on the crosshair.
                if (ownerPtr && ownerPtr->IsSubclassOfPlayer()) {
                    Player          *pBf = static_cast<Player *>(ownerPtr.Pointer());
                    coopCoverState_t cs;

                    if ((pBf->IsCoopCoverWall() || pBf->IsCoopCoverLow()) && !pBf->IsCoopCoverPeek() && pBf->client
                        && BG_CoopCoverUnpack(&pBf->client->ps, &cs)) {
                        vec3_t vF, vP, vO;
                        Vector vNewR, vNewU;

                        forward.copyTo(vF);
                        pos.copyTo(vP);
                        pBf->origin.copyTo(vO);
                        BG_CoopBlindfireAimEx(&cs, vO, vF, vF, vP, G_CoopCoverClear, pBf);
                        forward = Vector(vF);
                        vNewR   = Vector(vF[1], -vF[0], 0); // flat right of the new aim
                        if (vNewR.length() < 0.01f) {
                            vNewR = right;
                        }
                        vNewR.normalize();
                        vNewU = Vector(vNewR[1] * vF[2] - vNewR[2] * vF[1], vNewR[2] * vF[0] - vNewR[0] * vF[2],
                                       vNewR[0] * vF[1] - vNewR[1] * vF[0]);
                        if (vNewU[2] < 0) {
                            vNewU = vNewU * -1.0f;
                        }
                        right = vNewR;
                        up    = vNewU;
                        if (!(Vector(vP) == pos)) {
                            pos     = Vector(vP);
                            vBarrel = pos; // the tracer leaves from the corner too
                        }
                        // coop_coverProbe 1: one line per blind round - where it left from, where it hit, and how
                        // far that hit is in front of the cover face (< ~4 would be a round into the wall itself)
                        if (gi.Cvar_Get("coop_coverProbe", "0", 0)->integer) {
                            trace_t tb = G_Trace(pos, vec_zero, vec_zero, pos + forward * 4096.0f, pBf, MASK_SHOT, false,
                                                 "coop blindfire probe");
                            float   fN = DotProduct(Vector(tb.endpos) - pBf->origin, Vector(cs.normal)) + 17.0f;
                            gi.Printf("^~^~^ COVERBF type=%d side=%d edge=%d org=%.0f %.0f %.0f dir=%.2f %.2f %.2f "
                                      "hit=%.0f %.0f %.0f dist=%.0f faceN=%.1f\n",
                                      cs.type, cs.side, cs.edge, pos[0], pos[1], pos[2], forward[0], forward[1], forward[2],
                                      tb.endpos[0], tb.endpos[1], tb.endpos[2], tb.fraction * 4096.0f, fN);
                        }
                    }
                }

                // HZM coop - PLAYER bullet penetration. WOOD: always punch through (g_bulletThroughWood power,
                // since guns default to 0). ANY HARD MATERIAL (metal, grill, rock, concrete, stone, brick -
                // anything, not just metal): rifles & MGs get a SMALL random chance per shot (g_penChance) to
                // also penetrate it, with g_bulletThroughAny power. AI keep their own values, so cover still
                // protects you FROM enemies.
                {
                    float fThroughWood  = bulletthroughwood[mode];
                    float fThroughMetal = bulletthroughmetal[mode];
                    float fThroughAny   = 0.0f;
                    if (ownerPtr && ownerPtr->IsSubclassOfPlayer()) {
                        if (fThroughWood <= 0.0f) {
                            cvar_t *pTW = gi.Cvar_Get("g_bulletThroughWood", "100", CVAR_ARCHIVE);
                            fThroughWood = pTW ? pTW->value : 0.0f;
                        }
                        if (GetWeaponClass() & (WEAPON_CLASS_RIFLE | WEAPON_CLASS_MG)) {
                            cvar_t *pPC     = gi.Cvar_Get("g_penChance", "0.1", CVAR_ARCHIVE);
                            float   fChance = pPC ? pPC->value : 0.0f;
                            if (fChance > 0.0f && random() < fChance) {
                                cvar_t *pTA = gi.Cvar_Get("g_bulletThroughAny", "70", CVAR_ARCHIVE);
                                fThroughAny = pTA ? pTA->value : 0.0f;
                            }
                        }
                    }

                    // HZM coop [user 2026-08-19] bug-1940 PROOF PROBE: coop_fireDebug 1 prints the
                    // spread actually handed to BulletAttack. For an AI-manned turret vSpread was
                    // provably (0,0) regardless of bulletspread[] - this line is how a playtest log
                    // confirms the diagnosis and the fix (m_vAIBulletSpread disperses at the muzzle,
                    // so vSpread stays 0 here BY DESIGN for AI; the probe prints both).
                    {
                        static cvar_t *pTurDbg = NULL;
                        if (!pTurDbg) { pTurDbg = gi.Cvar_Get("coop_fireDebug", "0", 0); }
                        if (pTurDbg->integer && IsSubclassOfTurretGun()) {
                            TurretGun *pTG = static_cast<TurretGun *>(this);
                            gi.Printf("^~^~^ TURSPREAD %s ownerclient=%d vSpread=(%.1f %.1f) aiSpread=(%.1f %.1f) dmg=%.1f\n",
                                item_name.c_str(), (owner && owner->client) ? 1 : 0,
                                vSpread.x, vSpread.y,
                                pTG->GetAIBulletSpreadX(), pTG->GetAIBulletSpreadY(),
                                bulletdamage[mode]);
                        }
                    }
                    BulletAttack(
                        pos,
                        vBarrel,
                        forward,
                        right,
                        up,
                        bulletrange[mode],
                        CoopShotDamage(mode), // HZM coop [real rof] the TTK-holding retune of a re-rated gun
                        bulletlarge[mode],
                        bulletknockback[mode],
                        0,
                        GetMeansOfDeath(mode),
                        vSpread,
                        (int)CoopShotCount(mode), // HZM coop [real rof] MG42 / M1919: one real round = one bullet
                        ownerPtr,
                        tracerFrequency,
                        &tracercount[mode],
                        fThroughWood,
                        fThroughMetal,
                        fThroughAny,
                        this,
                        tracerspeed[mode]
                    );
                }
            }
            break;
        case FT_FAKEBULLET:
            {
                Vector vSpread;
                float  fSpreadFactor;

                if (owner) {
                    if (owner->client) {
                        Player *player = (Player *)owner.Pointer();

                        fSpreadFactor = player->velocity.length() / sv_runspeed->integer;

                        if (fSpreadFactor > 1.0f) {
                            fSpreadFactor = 1.0f;
                        }

                        vSpread       = bulletspreadmax[mode] * fSpreadFactor;
                        fSpreadFactor = 1.0f - fSpreadFactor;
                        vSpread += bulletspread[mode] * fSpreadFactor;
                        // HZM coop [user 2026-08-27] MOUNTED KILLS THE SUSTAINED-FIRE BLOOM.
                        // m_fFireSpreadMult is the cone opening up as you hold the trigger, and it is
                        // the single reason a machine gun is useless in long bursts here. Every game
                        // that ships weapon mounting lets a rested MG hold a burst without the cone
                        // blowing out - that IS the reason to mount one. The BASE spread is untouched;
                        // only the growth term is suppressed, so a mounted gun is not more accurate on
                        // the first round, it just stops getting worse on the twentieth.
                        {
                            static cvar_t *pBB = NULL;
                            float          fBr = player->CoopBraceEnv();
                            float          fBloom = m_fFireSpreadMult[mode];
                            if (!pBB) { pBB = gi.Cvar_Get("coop_braceBloom", "0.85", CVAR_ARCHIVE); }
                            if (fBr > 0.0f) {
                                fBloom *= 1.0f - fBr * ((pBB ? pBB->value : 0.85f));
                            }
                            vSpread *= fBloom + 1.0f;
                        }

                        // HZM coop [user 2026-08-24] STANCE ACCURACY. This chain had NO stance term at
                        // all - it lerped on VELOCITY alone, so crouched-still and standing-still shot
                        // identically and going prone bought nothing. Braced on the ground is the
                        // biggest real accuracy gain there is, so it should feel decisive.
                        // Applied AFTER the sustained-fire bloom so it scales the whole spread instead
                        // of being erased by the next multiplier. Both fire paths get it - there are
                        // two copies of this block and patching one would work in SP and not MP.
                        {
                            static cvar_t *pPr = NULL, *pCr = NULL;
                            if (!pPr) { pPr = gi.Cvar_Get("coop_proneSpread", "0.35", CVAR_ARCHIVE); }
                            if (!pCr) { pCr = gi.Cvar_Get("coop_crouchSpread", "0.80", CVAR_ARCHIVE); }
                            if (player->m_bCoopProne) {
                                vSpread *= (pPr->value > 0.02f) ? pPr->value : 0.02f;
                            } else if (player->client->ps.pm_flags & PMF_DUCKED) {
                                vSpread *= (pCr->value > 0.02f) ? pCr->value : 0.02f;
                            }
                        }

                        // HZM coop [user 2026-08-27] BRACED - the gun is resting on something.
                        // Stacks with the stance term above rather than replacing it, so braced
                        // crouch beats plain crouch but still loses to prone: the stance ladder
                        // keeps its order. Prone never braces (gated server-side), so the two
                        // cannot compound into a free sniper rifle. Same both-copies rule as the
                        // block above - patching one works in SP and not MP.
                        {
                            static cvar_t *pBs = NULL;
                            float          fBr = player->CoopBraceEnv();
                            if (!pBs) { pBs = gi.Cvar_Get("coop_braceSpread", "0.35", CVAR_ARCHIVE); }
                            if (fBr > 0.0f) {
                                float m = (pBs->value > 0.02f) ? pBs->value : 0.02f;
                                vSpread *= 1.0f - fBr * (1.0f - m);
                            }
                        }

                        // HZM coop [user 2026-08-27] AIMING DOWN THE SIGHTS MAKES YOU ACCURATE.
                        //
                        // It did not. This chain had terms for sustained fire, stance, bracing,
                        // movement, breath, stress, zoom and blindfire - and nothing at all for the
                        // ADS button, so hip-firing an MG42 standing still was exactly as accurate as
                        // aiming it. That inverts the reward for the mod's flagship system: every
                        // other feature assumes sights are worth using.
                        //
                        // Multiplicative like every other term, so it composes with stance and brace
                        // rather than overriding them. Both fire-path copies, per the warning above.
                        {
                            static cvar_t *pAds = NULL;
                            int            btn  = player->GetLastButtons();
                            if (!pAds) { pAds = gi.Cvar_Get("coop_adsSpread", "0.55", CVAR_ARCHIVE); }
                            // HZM MP - Aim Down Sights OFF (host realism toggle): drop the iron-sight ADS
                            // accuracy bonus so RMB reads as stock (MP only, 0 in coop). SCOPED rifles keep
                            // it - their zoom is IsZoomed(), not this button (decision H2).
                            if ((player->IsZoomed() || ((btn & BUTTON_COOPADS) && !player->CoopMpRealismOff(MPREALISM_NOADS))) && pAds->value > 0.02f
                                && pAds->value < 1.0f) {
                                vSpread *= pAds->value;
                            }
                        }

                        // HZM coop [user 2026-08-17] HOLD-BREATH ACCURACY. The breath-hold already
                        // existed but was PURELY COSMETIC: cg_view.c steadies the ADS sway on the
                        // client and the server never knew, so where the round actually went was
                        // unchanged. Steadying the picture without steadying the shot is the worst
                        // of both - it looks like it should help and does not.
                        //
                        // No new networking needed: the condition is ADS + the run key and BOTH are
                        // already in the usercmd the server holds (BUTTON_COOPADS is bit 13 from the
                        // ADS rework, BUTTON_RUN is stock). Reading them off last_ucmd makes the
                        // state inherently self-clearing - let go and the very next shot uses normal
                        // spread, which is exactly "should be undone when you let go of breathe",
                        // with no timer to leak and no flag to get stuck.
                        //
                        // SEMI-AUTO ONLY, per the request: m_bSemiAuto is the weapon's own flag, so
                        // a held-breath Thompson or MG42 still sprays. Spread is MULTIPLIED, never
                        // zeroed - dead-zero reads as hitscan-perfect and strips the weapon of its
                        // character; 0.10 leaves a tenth of the cone, effectively point-of-aim at
                        // rifle range. Live-tunable via coop_breathAccuracy.
                        if (m_bSemiAuto) {
                            static cvar_t *pBreathAcc = NULL;
                            if (!pBreathAcc) {
                                pBreathAcc = gi.Cvar_Get("coop_breathAccuracy", "0.10", CVAR_ARCHIVE);
                            }
                            if (pBreathAcc->value > 0.0f && pBreathAcc->value < 1.0f) {
                                // [user 2026-08-17] Ask the PLAYER, not the raw buttons. Two bugs
                                // in one: the old test read BUTTON_RUN as "walk key held" when the
                                // sense is INVERTED (with always-run the bit is CLEARED while the
                                // walk key is down), so the bonus applied when NOT holding breath;
                                // and it ignored the hold-time budget, so it outlived the sway.
                                // Player::TickCoopBreath now runs the same state machine the client
                                // uses for the sway, so the two end on the same frame.
                                if (player->IsCoopBreathSteady()) {
                                    vSpread *= pBreathAcc->value;
                                }
                            }
                        }

                        // HZM coop [user 2026-08-25] STRESS WIDENS THE CONE.
                        //
                        // The stress system moved the view weapon and nothing else, which the user
                        // called correctly: "the gun obviously shakes a lot, but the actual crosshair
                        // is steady which means its still practically perfect aim". The cgame comment
                        // had flagged exactly this as deliberate - "COSMETIC ONLY ... making it
                        // functional is a combat-balance change and a separate decision" - and this is
                        // that decision, taken by the user on 2026-08-25.
                        //
                        // SERVER stress, never the client's: cg_view.c's scalar is built partly from a
                        // client re-simulation of stamina that its own comment calls 'known to diverge'.
                        // Player::TickCoopStress recomputes the same weights from authoritative state.
                        //
                        // Multiplied like every other term in this chain (prone/crouch, movement,
                        // breath, zoom) so it composes instead of overriding: a calm player is exactly
                        // as accurate as before, which keeps this from being a stealth nerf.
                        {
                            static cvar_t *pStrSp = NULL;
                            if (!pStrSp) {
                                pStrSp = gi.Cvar_Get("coop_stressSpread", "1.0", CVAR_ARCHIVE);
                            }
                            if (pStrSp->value > 0.0f) {
                                vSpread *= 1.0f + player->CoopStress() * pStrSp->value;
                            }
                        }

                        if (m_iZoom) {
                            if (player->IsSubclassOfPlayer() && player->IsZoomed()) {
                                vSpread *= 1.0f + fSpreadFactor * (m_fZoomSpreadMult - 1.0f);
                            }
                        }
                    }
                } else {
                    vSpread = (bulletspreadmax[mode] + bulletspread[mode]) * 0.5f;
                }

                FakeBulletAttack(
                    pos,
                    vBarrel,
                    forward,
                    right,
                    up,
                    bulletrange[mode],
                    bulletdamage[mode],
                    bulletlarge[mode],
                    vSpread,
                    bulletcount[mode],
                    owner,
                    tracerfrequency[mode],
                    &tracercount[mode],
                    tracerspeed[mode]
                );
            }
            break;
        case FT_SPECIAL_PROJECTILE:
            SpecialFireProjectile(pos, forward, right, up, owner, projectileModel[mode], charge_fraction);
            break;
        case FT_CLICKITEM:
            ClickItemAttack(pos, forward, bulletrange[mode], owner);
            break;
        case FT_HEAVY:
            if (owner || !IsSubclassOfVehicleTurretGun()) {
                HeavyAttack(pos, forward, projectileModel[mode], 0, owner, this);
            } else {
                VehicleTurretGun *turret = (VehicleTurretGun *)this;

                if (turret->UseRemoteControl() && turret->GetRemoteOwner()) {
                    HeavyAttack(pos, forward, projectileModel[mode], 0, turret->GetRemoteOwner(), this);
                } else {
                    HeavyAttack(pos, forward, projectileModel[mode], 0, this, this);
                }
            }
            break;
        case FT_MELEE:
            {
                Vector         melee_pos, melee_end;
                Vector         dir;
                float          damage;
                meansOfDeath_t meansofdeath;
                float          knockback;

                if (owner) {
                    dir = owner->centroid - pos;
                } else {
                    dir = centroid - pos;
                }

                dir.z = 0;

                melee_pos = pos - forward * dir.length();
                melee_end = melee_pos + forward * bulletrange[mode];

                damage    = bulletdamage[mode];
                knockback = 0;

                meansofdeath = GetMeansOfDeath(mode);

                Container<Entity *> victimlist;

                m_iNumShotsFired++;
                if (MeleeAttack(
                        melee_pos, melee_end, damage, owner, meansofdeath, 8, -8, 8, knockback, true, &victimlist
                    )) {
                    m_iNumHits++;
                    m_iNumTorsoShots++;
                }
            }
            break;
        default:
            // none or unsupported
            break;
        }

        if (!quiet[mode] && next_noise_time <= level.time) {
            if (g_gametype->integer == GT_SINGLE_PLAYER) {
                BroadcastAIEvent(AI_EVENT_WEAPON_FIRE, 1500);
            } else if (level.m_bStealthNative) {
                // HZM [user 2026-08-12] E1 - SINGLE-PLAYER PARITY ON A STEALTH-NATIVE MAP.
                // The OPM branch below scales the audible radius with the world size, up to 8000
                // units - more than five times what this game shipped with in SP. On a map the size
                // of m6l2a that means one shot anywhere alerts AI most of the way across the town,
                // which makes a stealth failure unrecoverable and a firefight non-local: the whole
                // garrison converges instead of the street you are actually in.
                // This restores the value the game was designed and tuned around. It is NOT a nerf
                // invented for coop - 1500 is literally the SP constant on the line above.
                // Reachable only when a map script has set level.stealthnative, which Level::Init
                // clears on every map load, so m2l2a, m6l1c and every other map take the OPM branch
                // exactly as before.
                BroadcastAIEvent(AI_EVENT_WEAPON_FIRE, 1500);
            } else {
                //
                // Added in OPM
                //  Weapon firing sounds can be heard up to 8000 units away
                //  (from ubersound.scr)
                // [weight 10] the AI was calibre-blind: a silenced Welrod and an MG42 alerted exactly
                // the same distance. Scaling the radius by the weapon's weight makes the choice of gun
                // a stealth decision as well as a damage one - and it is the only weight cue the ENEMY
                // responds to, which is what the user asked for when they said 'how the world responds'.
                {
                    static cvar_t *pHH = NULL;
                    float          fRad = Q_clamp_float(world->GetRadius() * 0.5, 1500, 8000);
                    if (!pHH) { pHH = gi.Cvar_Get("coop_heftHearing", "0.8", CVAR_ARCHIVE); }
                    fRad *= 1.0f + CoopHeft() * pHH->value;
                    BroadcastAIEvent(AI_EVENT_WEAPON_FIRE, fRad);
                }
            }
            next_noise_time = level.time + 1;
        }

        if (owner && owner->client) {
            Vector vAngles = owner->GetViewAngles();

            if (viewkickmin[mode][0] != 0.0f || viewkickmax[mode][0] != 0.0f) {
                vAngles[0] += random() * (viewkickmax[mode][0] - viewkickmin[mode][0]) + viewkickmin[mode][0];
            }

            // HZM coop [2026-08-27, bug-2138] upstream index bug: the YAW guard tested firemode 1's
            // PITCH ([1][0]) while the body applies this mode's YAW ([mode][1]). So a weapon with a
            // yaw kick and no pitch kick on firemode 1 was silently skipped, and a weapon with
            // firemode 1 pitch data got a yaw kick applied on EVERY firemode. Inert today because
            // nothing declares the server-side viewkick, but load-bearing the moment per-gun recoil
            // is wired to the authored TIKI data - fixed now, while it costs nothing.
            if (viewkickmin[mode][1] != 0.0f || viewkickmax[mode][1] != 0.0f) {
                vAngles[1] += random() * (viewkickmax[mode][1] - viewkickmin[mode][1]) + viewkickmin[mode][1];
            }

            owner->SetViewAngles(vAngles);
        }

        if (m_fFireSpreadMultAmount[mode]) {
            m_fFireSpreadMult[mode] += m_fFireSpreadMultAmount[mode];

            if (m_fFireSpreadMultCap[mode] > 0) {
                if (m_fFireSpreadMult[mode] > m_fFireSpreadMultCap[mode]) {
                    m_fFireSpreadMult[mode] = m_fFireSpreadMultCap[mode];
                } else if (m_fFireSpreadMult[mode] < 0) {
                    m_fFireSpreadMult[mode] = 0;
                }
            } else if (m_fFireSpreadMultCap[mode] < 0) {
                if (m_fFireSpreadMult[mode] < m_fFireSpreadMultCap[mode]) {
                    m_fFireSpreadMult[mode] = m_fFireSpreadMultCap[mode];
                } else if (m_fFireSpreadMult[mode] > 0) {
                    m_fFireSpreadMult[mode] = 0;
                }
            }
        }

        // HZM coop [real rof, measured 2026-11-10] KEEP THE CADENCE. Rounds can only leave on a server frame (25 ms at
        // sv_fps 40) and ReadyToFire wants level.time STRICTLY past last + delay, so stamping the fire time with the frame
        // rounded every interval UP to whole frames: a 1,200 rpm MG 42 (50 ms) fired every 75 ms = 800 rpm, the PPSh 800
        // instead of 1,050, the MP40 480 instead of 500 (server round trace). While the trigger is held, the next round is
        // now due one real interval after the last one was DUE, not after the frame it happened to leave on - the average
        // is the real rate. Never banks: a pause, a mode change or a late frame restarts from now. Real-rate guns only.
        {
            float fDelay = FireDelay(mode);
            if (mode == FIRE_PRIMARY && CoopRof() && m_eLastFireMode == mode && fDelay > 0.0f
                && level.time - m_fLastFireTime <= fDelay + level.frametime + 0.001f) {
                m_fLastFireTime += fDelay;
                if (m_fLastFireTime > level.time) { m_fLastFireTime = level.time; }
            } else {
                m_fLastFireTime = level.time;
            }
        }
        m_eLastFireMode = mode;
    } else {
        // Landmine weapon
        if (ammo_clip_size[mode]) {
            UseAmmo(-ammorequired[mode], mode);
        } else if (owner && owner->isClient() && !UnlimitedAmmo(mode)) {
            owner->UseAmmo(ammo_type[mode], -ammorequired[mode]);
        }
    }
}

//======================
//Weapon::ApplyFireKickback
//======================
// HZM coop [user 2026-08-27] the authored per-weapon recoil table, loaded once.
typedef struct coopRecoil_s {
    char  name[64];
    float pitchMin, pitchMax, yawMin, yawMax, recenter;
    char  pattern;                 // 'T' = independent yaw, 'V' = yaw proportional to the climb
    float pitchClamp, yawClamp, scatterPitch;
    float minDecay, maxDecay;      // [vet] the cgame's own rate bounds - 12/25 when unstated
} coopRecoil_t;

// [vet] 473 rows now that the extractor reads the TIK the engine really loads and includes the
// mod's own weapons - the old 128 cap would have silently dropped three quarters of them, which
// is the same class of failure as the variant-suffix miss: a feature that works on whatever you
// happen to test with and is absent everywhere else.
// [discguns 2026-11-16] 1024: the table stood at 502 of 512 rows before the European Assault disc variants that need
// rows of their own (most variants share their base gun's rows by tik stem; new guns and renamed bases do not).
#define COOP_RECOIL_MAX 1024
static coopRecoil_t s_coopRecoil[COOP_RECOIL_MAX];
static int          s_coopRecoilCount = -1;

static void CoopLoadRecoilTable(void)
{
    char *buf = NULL;
    int   len;

    s_coopRecoilCount = 0;
    len = gi.FS_ReadFile("coop_mod/recoil_table.txt", (void **)&buf, qtrue);
    if (len <= 0 || !buf) {
        return;
    }
    {
        char *p = buf;
        while (*p && s_coopRecoilCount < COOP_RECOIL_MAX) {
            char  line[256];
            int   i = 0;
            while (*p && *p != '\n' && i < 255) { line[i++] = *p++; }
            if (*p == '\n') { p++; }
            line[i] = 0;
            if (line[0] && line[0] != '/' && line[0] != '\r') {
                coopRecoil_t *r = &s_coopRecoil[s_coopRecoilCount];
                char          pat[8] = {0};
                if (sscanf(line, "%63s %f %f %f %f %f %7s %f %f %f %f %f", r->name,
                           &r->pitchMin, &r->pitchMax, &r->yawMin, &r->yawMax, &r->recenter,
                           pat, &r->pitchClamp, &r->yawClamp, &r->scatterPitch,
                           &r->minDecay, &r->maxDecay) == 12) {
                    r->pattern = (pat[0] == 'V' || pat[0] == 'v') ? 'V' : 'T';
                    s_coopRecoilCount++;
                }
            }
        }
    }
    gi.FS_FreeFile(buf);
    gi.Printf("coop: loaded %d authored weapon recoil entries\n", s_coopRecoilCount);
    if (s_coopRecoilCount >= COOP_RECOIL_MAX) {
        gi.Printf("coop: WARNING recoil table hit the %d row cap - some weapons will fall back to the flat kick\n", COOP_RECOIL_MAX);
    }
}

// Apply this weapon's authored kick. Returns false when the weapon has no entry, so the caller
// falls through to the legacy flat kick and nothing regresses.
const coopRecoil_t *Weapon::CoopFindRecoil()
{
    // [recoil 2026-11-10] plain char buffers: the str version (key = key.c_str() + slash, then str(key.c_str(), ...))
    // returned the row on one call and NULL on the next for the same weapon - measured on the pattern lookup, which
    // was a copy of this code (RECOILPATON flapped 1/0 every think; with char buffers it is stable)
    char        key[128];
    const char *m, *base;
    int         i, len;

    if (s_coopRecoilCount < 0) {
        CoopLoadRecoilTable();
    }
    if (s_coopRecoilCount <= 0) {
        return NULL;
    }
    // model is 'models/weapons/<name>.tik' - match on the bare name the table is keyed by
    m    = model.c_str();
    base = m;
    for (; *m; m++) {
        if (*m == '/' || *m == 92) { base = m + 1; } // 92 = backslash
    }
    Q_strncpyz(key, base, sizeof(key));
    len = (int)strlen(key);
    if (len > 4 && !Q_stricmp(key + len - 4, ".tik")) {
        key[len - 4] = 0;
    }
    // [vet, bug-2140] THE VARIANT SUFFIX, for the fifth time in this project's history (TRAPS.md).
    // The mod ships 481 weapon TIKs, but only ~41 are base guns - the rest are finish variants named
    // <base>_<finish>, like G43_dhg43fleck. An exact match on the model name therefore found nothing
    // for 428 of them, and today's per-gun recoil was inert on almost every weapon a player can
    // actually unlock. Cutting at the first underscore would be wrong the other way: real names like
    // m1_garand and svt_rifle contain one. So try the whole name, then drop trailing _segments one at
    // a time - which resolves a variant to its base and never truncates a base gun, because the base
    // matched before any stripping could happen.
    for (;;) {
        char *cut;
        for (i = 0; i < s_coopRecoilCount; i++) {
            if (!Q_stricmp(s_coopRecoil[i].name, key)) {
                return &s_coopRecoil[i];
            }
        }
        cut = strrchr(key, '_');
        if (!cut || cut == key) {
            break;   // no underscore left to drop
        }
        *cut = 0;
    }
    return NULL;
}
// HZM coop [real rof, user 2026-11-10] "set every gun's rate of fire to its real-world value, and do the same for enemy and
// friendly AI using those guns." The tik fire delays were tuned for feel (MP40 750 rpm against a real 500, PPSh 667
// against a measured 1050). Rather than hand-editing ~1,000 weapon tiks, the real rate is a GENERATED table -
// docs/tools/gen_weapon_rof.py -> coop_mod/weapon_rof.txt (rates from the recoil research, measured beats spec) - read
// here, with the per-shot damage retune that keeps time-to-kill in line and the AI burst length. Finish variants share
// their base row by suffix stripping, the recoil-pattern way. coop_realRof 0 = every tik's own numbers exactly.
// (coopRof_t is declared in weapon.h - TurretGun reads it too)

#define COOP_ROF_MAX 128
static coopRof_t s_coopRof[COOP_ROF_MAX];
static int       s_coopRofCount = -1;

static void CoopLoadRof(void)
{
    char *buf = NULL;
    int   len;

    s_coopRofCount = 0;
    len = gi.FS_ReadFile("coop_mod/weapon_rof.txt", (void **)&buf, qtrue);
    if (len <= 0 || !buf) {
        gi.Printf("coop: no coop_mod/weapon_rof.txt - the tiks' own fire rates are used\n");
        return;
    }
    {
        char *p = buf;
        while (*p && s_coopRofCount < COOP_ROF_MAX) {
            char line[256];
            int  i = 0;
            while (*p && *p != '\n' && i < 255) { line[i++] = *p++; }
            while (*p && *p != '\n') { p++; }
            if (*p == '\n') { p++; }
            line[i] = 0;
            if (line[0] && line[0] != '/' && line[0] != '\r' && line[0] != '#') {
                coopRof_t *r = &s_coopRof[s_coopRofCount];
                if (sscanf(line, "%63s %f %f %f %d %d", r->name, &r->rpm, &r->delay, &r->dmgScale, &r->count, &r->aiBurst) == 6
                    && r->delay >= 0.02f && r->delay <= 2.0f) {
                    if (r->dmgScale < 0.25f || r->dmgScale > 4.0f) { r->dmgScale = 1.0f; }
                    if (r->count < 0 || r->count > 16) { r->count = 0; }
                    if (r->aiBurst < 0) { r->aiBurst = 0; } // 0 = a turret row: no hand-held AI burst
                    s_coopRofCount++;
                }
            }
        }
    }
    gi.FS_FreeFile(buf);
    gi.Printf("coop: loaded %d real fire-rate rows\n", s_coopRofCount);
}

const coopRof_t *Weapon::CoopRof()
{
    static cvar_t *pOn = NULL;
    if (!pOn) { pOn = gi.Cvar_Get("coop_realRof", "1", CVAR_ARCHIVE); }
    if (!pOn->integer) {
        return NULL;
    }
    if (!m_iCoopRofResolved && model.length()) {
        char        key[128];
        const char *m, *base;
        int         i, len;

        m_iCoopRofResolved = 1;
        m_pCoopRof         = NULL;
        if (s_coopRofCount < 0) {
            CoopLoadRof();
        }
        m    = model.c_str();
        base = m;
        for (; *m; m++) {
            if (*m == '/' || *m == 92) { base = m + 1; }
        }
        Q_strncpyz(key, base, sizeof(key));
        len = (int)strlen(key);
        if (len > 4 && !Q_stricmp(key + len - 4, ".tik")) {
            key[len - 4] = 0;
        }
        for (;;) {
            char *cut;
            for (i = 0; i < s_coopRofCount; i++) {
                if (!Q_stricmp(s_coopRof[i].name, key)) {
                    m_pCoopRof = &s_coopRof[i];
                    break;
                }
            }
            if (m_pCoopRof) { break; }
            cut = strrchr(key, '_');
            if (!cut || cut == key) { break; }
            *cut = 0;
        }
    }
    return m_pCoopRof;
}

float Weapon::CoopShotDamage(firemode_t mode)
{
    const coopRof_t *r = (mode == FIRE_PRIMARY) ? CoopRof() : NULL;
    return r ? bulletdamage[mode] * r->dmgScale : bulletdamage[mode];
}

float Weapon::CoopShotCount(firemode_t mode)
{
    const coopRof_t *r = (mode == FIRE_PRIMARY) ? CoopRof() : NULL;
    return (r && r->count > 0) ? (float)r->count : bulletcount[mode];
}

int Weapon::CoopAiBurst()
{
    const coopRof_t *r = CoopRof();
    return r ? r->aiBurst : 0;
}

// HZM coop [recoil, user 2026-11-10] "We can make recoil patterns realistic to their actual weapons."
//
// A LEARNABLE recoil PATTERN per real gun. The authored-kick model above rolls every shot uniformly inside the TIK's
// viewkick box, so no two bursts climb alike and there is nothing to learn - and its recovery floor (12 deg/s, running
// between rounds) erased most of an SMG's climb mid-burst while the cgame camera rode an 8.5 deg climb the rounds never
// followed. A pattern is mostly deterministic: round N of a burst kicks the same way every time (a first-round kick, a
// climb that builds and then tapers once the stock is in the shoulder, a horizontal drift and sway), plus a little jitter.
// The numbers come from the real weapon (cartridge impulse, weight, rate, stock line, muzzle device; measured where a
// measurement exists): docs/tools/recoil_research.tsv + recoil_measured.tsv + recoil_shape.tsv ->
// docs/tools/gen_recoil_pattern.py -> coop_mod/recoil_pattern.txt. Never hand-edit the table; edit a source and rerun.
//
// Server-authoritative like the model it replaces: the kick moves the real view (SetViewAngles) after the round has left,
// so every round goes where the crosshair was and the next one where the climbed crosshair is - what you see is what you
// hit, on a listen host and a remote client alike (the client renders the server's angles; nothing is predicted twice).
typedef struct coopRecoilPat_s {
    char  name[64];
    float kick1;    // first round's climb, deg
    float kick;     // the sustained per-round climb, deg
    float grow;     // the climb builds by this fraction ...
    float growN;    // ... over this many rounds
    float plateau;  // from this round on the climb tapers (the stock is in the shoulder), 0 = never
    float platMul;  //   to this share of itself
    float drift;    // horizontal drift per round, share of that round's climb, + = right
    float sway;     // horizontal sway amplitude, share of the climb
    float period;   //   over this many rounds
    float phase;    //   starting at this fraction of the period
    float jitP;     // random share of the climb, +-
    float jitY;     // random horizontal, share of the climb, +-
    float cap;      // the accumulated climb never exceeds this, deg
    float yawCap;   // nor the accumulated drift this
    float hip;      // hip fire (no sights) multiplier
    float ret;      // the share of the un-fought climb the recovery hands back
    float recenter; // recovery speed, 1/s of the owed climb ...
    float minDecay; //   ... at least this many deg/s
    float maxDecay; //   ... at most this many
    float settle;   // seconds off the trigger before the pattern is back at round one
} coopRecoilPat_t;

#define COOP_RECOILPAT_MAX 256
static coopRecoilPat_t s_coopRecoilPat[COOP_RECOILPAT_MAX];
static int             s_coopRecoilPatCount = -1;

static void CoopLoadRecoilPatterns(void)
{
    char *buf = NULL;
    int   len;

    s_coopRecoilPatCount = 0;
    len = gi.FS_ReadFile("coop_mod/recoil_pattern.txt", (void **)&buf, qtrue);
    if (len <= 0 || !buf) {
        gi.Printf("coop: no coop_mod/recoil_pattern.txt - recoil patterns off, the authored kick is used\n");
        return;
    }
    {
        char *p = buf;
        while (*p && s_coopRecoilPatCount < COOP_RECOILPAT_MAX) {
            char line[512];
            int  i = 0;
            while (*p && *p != '\n' && i < 511) { line[i++] = *p++; }
            while (*p && *p != '\n') { p++; } // an over-long line is dropped whole, never parsed as two
            if (*p == '\n') { p++; }
            line[i] = 0;
            if (line[0] && line[0] != '/' && line[0] != '\r' && line[0] != '#') {
                coopRecoilPat_t *r = &s_coopRecoilPat[s_coopRecoilPatCount];
                if (sscanf(line, "%63s %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f", r->name, &r->kick1,
                           &r->kick, &r->grow, &r->growN, &r->plateau, &r->platMul, &r->drift, &r->sway, &r->period,
                           &r->phase, &r->jitP, &r->jitY, &r->cap, &r->yawCap, &r->hip, &r->ret, &r->recenter,
                           &r->minDecay, &r->maxDecay, &r->settle) == 21) {
                    // sanity: a broken row degrades to a mild kick, never a teleport or a divide by zero
                    if (r->growN < 1.0f) { r->growN = 1.0f; }
                    if (r->period < 1.0f) { r->period = 1.0f; }
                    if (r->settle < 0.05f) { r->settle = 0.05f; }
                    if (r->cap <= 0.0f || r->cap > 20.0f) { r->cap = 20.0f; }
                    if (r->yawCap <= 0.0f || r->yawCap > 10.0f) { r->yawCap = 10.0f; }
                    if (r->ret < 0.0f) { r->ret = 0.0f; } else if (r->ret > 1.0f) { r->ret = 1.0f; }
                    s_coopRecoilPatCount++;
                }
            }
        }
    }
    gi.FS_FreeFile(buf);
    gi.Printf("coop: loaded %d recoil pattern rows\n", s_coopRecoilPatCount);
}

// the same lookup as CoopFindRecoil: the exact name, then trailing _segments dropped one at a time (finish variants
// share their base gun's pattern; a model variant that is a different real gun - thompsonsmg_tommy28 - has its own row
// and matches before any stripping)
const coopRecoilPat_t *Weapon::CoopFindRecoilPattern()
{
    // plain char buffers, no str juggling: the stem of models/weapons/<stem>.tik, then trailing _segments dropped
    char        key[128];
    const char *m, *base;
    int         i, len;

    if (s_coopRecoilPatCount < 0) {
        CoopLoadRecoilPatterns();
    }
    if (s_coopRecoilPatCount <= 0) {
        return NULL;
    }
    m    = model.c_str();
    base = m;
    for (; *m; m++) {
        if (*m == '/' || *m == 92) { base = m + 1; } // 92 = backslash
    }
    Q_strncpyz(key, base, sizeof(key));
    len = (int)strlen(key);
    if (len > 4 && !Q_stricmp(key + len - 4, ".tik")) {
        key[len - 4] = 0;
    }
    for (;;) {
        char *cut;
        for (i = 0; i < s_coopRecoilPatCount; i++) {
            if (!Q_stricmp(s_coopRecoilPat[i].name, key)) {
                return &s_coopRecoilPat[i];
            }
        }
        cut = strrchr(key, '_');
        if (!cut || cut == key) {
            break;   // no underscore left to drop
        }
        *cut = 0;
    }
    return NULL;
}

// One round of the pattern. fMult carries the shooter terms the authored kick already applies (coop_recoilScale, the
// breath hold, the brace / bipod cut), so a pattern never undoes a balance decision made there.
qboolean Weapon::CoopApplyPatternKick(Player *player, float fMult)
{
    static cvar_t *pCrouch = NULL, *pProne = NULL, *pHip = NULL, *pMax = NULL, *pDbg = NULL;
    const coopRecoilPat_t *r = CoopFindRecoilPattern();
    float                  dt, interval, excess, v, h, fStance, fCap, fHoldGap;
    int                    n;
    int                    btn;
    qboolean               bAimed;

    if (!r) {
        return qfalse;
    }
    if (!pCrouch) {
        pCrouch = gi.Cvar_Get("coop_recoilCrouch", "0.80", CVAR_ARCHIVE);
        pProne  = gi.Cvar_Get("coop_recoilProne", "0.55", CVAR_ARCHIVE);
        pHip    = gi.Cvar_Get("coop_recoilHip", "1.0", CVAR_ARCHIVE);
        pMax    = gi.Cvar_Get("coop_recoilMaxClimb", "12", CVAR_ARCHIVE);
        pDbg    = gi.Cvar_Get("coop_recoilDebug", "0", 0);
    }

    // where in the pattern this round falls. The heat is the round count; off the trigger it bleeds away over the gun's
    // settle time (linear, so a short pause resumes part-way up the pattern and a full one starts again at round one).
    interval = FireDelay(FIRE_PRIMARY);
    if (interval < 0.03f) { interval = 0.03f; }
    if (player->m_pCoopRecoilPatRow != (const void *)r) {
        player->m_pCoopRecoilPatRow = r;
        player->m_fCoopRecoilHeat   = 0.0f;
    }
    dt     = level.time - player->m_fCoopRecoilShotT;
    // [measured] rounds leave on server frames (sv_fps 40 = 0.025 s), so a 0.09 s fire delay fires every 0.1 - 0.125 s:
    // 1.25 x the delay bled the heat a little every round and a PPSh's pattern never got past round 3. The burst counts
    // as unbroken for 1.5 x the delay plus two server frames.
    excess = dt - (interval * 1.5f + 0.05f);
    if (excess > 0.0f) {
        float k = 1.0f - excess / r->settle;
        player->m_fCoopRecoilHeat *= (k > 0.0f) ? k : 0.0f;
    }
    n = (int)player->m_fCoopRecoilHeat;

    // the climb
    if (n <= 0) {
        v = r->kick1;
    } else {
        float g = (float)(n - 1) / r->growN;
        if (g > 1.0f) { g = 1.0f; }
        v = r->kick * (1.0f + r->grow * g);
        if (r->plateau > 0.0f && n >= (int)r->plateau) {
            v *= r->platMul;
        }
    }
    // the drift and sway - deterministic, keyed by the round number
    h = v * (r->drift + r->sway * (float)sin(2.0 * M_PI * ((double)n / r->period + r->phase)));
    // a little life in it
    v *= 1.0f + r->jitP * crandom();
    h += v * r->jitY * crandom();

    // the shooter: stance, sights
    btn    = player->GetLastButtons();
    bAimed = (qboolean)(player->IsZoomed() || ((btn & BUTTON_COOPADS) && !player->CoopMpRealismOff(MPREALISM_NOADS)));
    if (player->m_bCoopProne) {
        fStance = pProne->value;
    } else if (player->client && (player->client->ps.pm_flags & PMF_DUCKED)) {
        fStance = pCrouch->value;
    } else {
        fStance = 1.0f;
    }
    if (fStance < 0.05f) { fStance = 0.05f; } else if (fStance > 2.0f) { fStance = 2.0f; }
    fMult *= fStance;
    if (!bAimed) {
        fMult *= r->hip * ((pHip->value > 0.0f) ? pHip->value : 1.0f);
    }
    v *= fMult;
    h *= fMult;

    fCap = r->cap;
    if (pMax->value > 0.0f && fCap > pMax->value) { fCap = pMax->value; }

    player->m_fCoopRecoilHeat += 1.0f;
    player->m_fCoopRecoilShotT = level.time;
    // recovery waits while the burst runs - one and a half fire intervals and a beat after this round. Capped, so a bolt
    // action's 1.5 s cycle does not leave its kick hanging: a single shot starts coming back within a quarter second.
    // A semi-auto / bolt / pistol cadence (fire delay 0.125 s and over) recovers between deliberate rounds: only a beat.
    // [real rof] an automatic is one the real-rate table knows (a 450 rpm M3 fires at 0.133 s - over the old 0.125 line)
    if (CoopRof() || interval < 0.125f) {
        fHoldGap = interval * 1.5f;
        if (fHoldGap > 0.2f) { fHoldGap = 0.2f; }
        fHoldGap += 0.05f;
    } else {
        fHoldGap = 0.06f;
    }
    player->m_fCoopRecoilHold = level.time + fHoldGap;
    player->m_fCoopRecoilRet  = r->ret;
    player->m_bCoopRecoilPat  = true;

    // climb = negative pitch; drift right = negative yaw (Quake yaw turns left as it grows)
    player->CoopAddRecoil(-v, -h, qfalse, fCap, r->yawCap, r->recenter, r->minDecay, r->maxDecay);

    if (pDbg->integer) {
        gi.Printf("^~^~^ RECOILPAT gun=%s n=%d v=%.3f h=%.3f mult=%.2f aimed=%d prone=%d duck=%d owed=%.2f,%.2f\n", r->name, n,
                  v, h, fMult, (int)bAimed, (int)player->m_bCoopProne,
                  (player->client && (player->client->ps.pm_flags & PMF_DUCKED)) ? 1 : 0, player->m_vCoopRecoilOwed[0],
                  player->m_vCoopRecoilOwed[1]);
    }
    return qtrue;
}
// 0 = a pistol, 1 = a launcher. The one scalar every weight cue multiplies.
//
// [vet, bug-2141] THIRD DERIVATION, AND THE FIRST TWO WERE BOTH INVERTED - worth recording why.
//
// Attempt 1 read weight out of the authored recoil climb. Wrong because climb carries mass in the
// DENOMINATOR: a heavier weapon absorbs more of the same impulse and climbs LESS, so the launchers
// scored zero.
//
// Attempt 2 read `movementspeed`, on the reasoning that how much a gun slows you IS its mass. Right
// in principle and wrong in this project, for two reasons found by measurement rather than argument:
// this mod also uses that field as a SCRIPTED movement penalty, so dbno_pistol - the down-but-not-out
// sidearm - was the heaviest object in the game at a perfect 1.00; and the M1 Garand and Kar98, the
// two most-carried weapons here, are authored at 1.05, which was the zero anchor, so every weight cue
// was silently inert on the standard rifle while a Colt .45 outweighed it.
//
// So: the CLASS is the spine. It cannot be poisoned by a per-weapon script tuning and it orders
// correctly by construction. Movement speed is kept only as a one-way HEAVY detector - a genuinely
// low value does mean real encumbrance, and only the launchers and the BAR reach down there - and
// pistols are capped outright, because nothing in a holster should ever read as heavy no matter what
// a script does to its speed.
float Weapon::CoopHeft()
{
    int   cls = GetWeaponClass();
    float ms  = GetMovementSpeed();
    float h;

    if (cls & WEAPON_CLASS_PISTOL)      { h = 0.10f; }
    else if (cls & WEAPON_CLASS_SMG)    { h = 0.28f; }
    else if (cls & WEAPON_CLASS_RIFLE)  { h = 0.45f; }
    else if (cls & WEAPON_CLASS_MG)     { h = 0.82f; }
    else if (cls & WEAPON_CLASS_HEAVY)  { h = 0.70f; }
    else                                { h = 0.35f; }

    // one-way: a low movement speed can only ever make something read HEAVIER, never lighter
    if (ms > 0.05f && ms < 0.90f) {
        float bump = (0.90f - ms) / 0.15f;
        if (bump > 1.0f) { bump = 1.0f; }
        h += (1.0f - h) * bump * 0.9f;
    }

    if ((cls & WEAPON_CLASS_PISTOL) && h > 0.20f) {
        h = 0.20f;   // dbno_pistol's scripted crawl speed must not make it a Panzerschreck
    }
    if (h < 0.0f) { h = 0.0f; } else if (h > 1.0f) { h = 1.0f; }
    return h;
}
qboolean Weapon::CoopApplyAuthoredKick(Player *player)
{
    static cvar_t *pOn = NULL, *pScale = NULL;
    const coopRecoil_t *r;
    float               fPitch, fYaw, fMult;

    if (!pOn) {
        pOn    = gi.Cvar_Get("coop_recoilPerGun", "1", CVAR_ARCHIVE);
        pScale = gi.Cvar_Get("coop_recoilScale", "1.0", CVAR_ARCHIVE);
    }
    if (!pOn->integer) {
        return qfalse;
    }
    r = CoopFindRecoil();
    if (!r && !CoopFindRecoilPattern()) {
        return qfalse;
    }

    // the same maths the cgame has always used for the camera (cg_commands.cpp EventViewKick)
    // [vet, bug-2139] the V pattern multiplies by the ACCUMULATED climb, not this one shot - that
    // growth IS what bends the walk into a V. Computed here from a single shot, every V weapon (the
    // MP40, Thompson, Sten, every pistol - most of the table) drifted in a straight line instead.
    // The factor is handed down and resolved where the accumulator lives.
    fPitch = r ? r->pitchMin + random() * (r->pitchMax - r->pitchMin) : 0.0f;
    fYaw   = r ? r->yawMin + random() * (r->yawMax - r->yawMin) : 0.0f;

    // the existing steadiness multipliers still apply - they are about the shooter, not the weapon
    fMult = (pScale ? pScale->value : 1.0f);
    {
        // [vet] the AUTHORITATIVE breath flag, not the raw button pair. TickCoopBreath owns a real
        // budget with a cooldown; testing ADS-plus-walk directly kept paying the recoil discount for
        // as long as the keys were held, long after the hold had actually run out.
        if (player->IsCoopBreathSteady()) {
            cvar_t *pBR = gi.Cvar_Get("g_breathRecoilMult", "0.4", CVAR_ARCHIVE);
            fMult *= (pBR ? pBR->value : 0.4f);
        }
    }
    {
        float fBr = player->CoopBraceEnv();
        if (fBr > 0.0f && (GetWeaponClass() & WEAPON_CLASS_MG)) {
            // [v1.10.51] user 2026-11-01: "when you deploy the mount for mg42/30cal the recoil needs to be way less" - an MG on its
            // bipod: the support takes almost all of the climb
            cvar_t *pBKM = gi.Cvar_Get("coop_braceKickMG", "0.92", 0);
            fBr *= (pBKM ? pBKM->value : 0.92f) / 0.75f;
            if (fBr > 1.0f / 0.75f) { fBr = 1.0f / 0.75f; }
        }
        if (fBr > 0.0f) {
            cvar_t *pBK = gi.Cvar_Get("coop_braceKick", "0.75", CVAR_ARCHIVE);
            fMult *= 1.0f - fBr * ((pBK ? pBK->value : 0.75f));
        }
    }
    // HZM coop [recoil] the learnable per-gun PATTERN (coop_recoilPattern 1, default) - same shooter terms, its own shape
    {
        static cvar_t *pPat = NULL;
        if (!pPat) { pPat = gi.Cvar_Get("coop_recoilPattern", "1", CVAR_ARCHIVE); }
        if (pPat->integer && CoopApplyPatternKick(player, fMult)) {
            return qtrue;
        }
    }
    if (!r) {
        return qfalse;
    }
    player->m_bCoopRecoilPat = false; // the owed recoil is the authored kick's again: no pull-down accounting

    fPitch *= fMult;
    fYaw   *= fMult;

    // [vet] A SINGLE SHOT MAY NOT EXCEED ITS OWN AUTHORED CEILING. The accumulator clamp in
    // CoopAddRecoil bounds the running total, which is not the same guarantee: with the debt sitting
    // at +8 and a rolled yaw of -16, the sum lands at -8 and passes unclamped, so one round throws
    // the view the full 16 degrees. That is exactly how the bad Spearhead rows got past every check
    // and reached the aim. Bound the shot as well as the sum, so a mis-authored row degrades into a
    // hard kick instead of a teleport.
    if (r->pitchClamp > 0.0f) {
        if (fPitch >  r->pitchClamp) { fPitch =  r->pitchClamp; }
        else if (fPitch < -r->pitchClamp) { fPitch = -r->pitchClamp; }
    }
    if (r->yawClamp > 0.0f) {
        if (fYaw >  r->yawClamp) { fYaw =  r->yawClamp; }
        else if (fYaw < -r->yawClamp) { fYaw = -r->yawClamp; }
    }

    // authored pitch is NEGATIVE for a climb (the view pitches up); clamp to the authored ceiling
    player->CoopAddRecoil(fPitch, fYaw, (qboolean)(r->pattern == 'V'), r->pitchClamp,
                          r->yawClamp, r->recenter, r->minDecay, r->maxDecay);
    return qtrue;
}

void Weapon::ApplyFireKickback(const Vector& org, float kickback)
{
    // HZM coop - REAL recoil: push the firing player's VIEW up a little on each shot so the aim physically
    // climbs and ACCUMULATES (sustained fire walks upward; you compensate by pulling down). Uses
    // SetViewAngles - the engine's proven view-force (death cam / scripted views) - so it moves the actual
    // aim for the local listen-server host too (a raw delta_angles nudge blipped-and-recovered invisibly).
    // g_adsRecoilKick = degrees of climb per shot (0 = off). No auto-recover by design - it inches up.
    Player *player;
    cvar_t *pKick;
    float   amt;
    Vector  vAng;

    if (!owner || !owner->IsSubclassOfPlayer()) {
        return;
    }
    player = (Player *)owner.Pointer();

    // HZM coop [user 2026-08-27] PER-GUN RECOIL FROM THE AUTHORED DATA.
    //
    // EA hand-tuned a nine-parameter recoil model for every weapon - pitch and yaw ranges, a recentre
    // speed, a 'T' or 'V' climb pattern and absolute clamps - and then only ever RENDERED it: the
    // cgame accumulates and recentres those numbers for the camera while the shots ignore them
    // completely. What actually moved your aim was the flat pitch-only constant below, identical for
    // a Colt .45 and a BAR. So the camera kicked per gun and the bullets did not care - the same
    // see-one-thing-get-another inversion the stress system was already corrected for.
    //
    // The table is extracted from those TIKs (coop_mod/recoil_table.txt, 70 weapons) and applied here
    // with the client's own maths, so the recoil you see is the recoil you get. Anything not in the
    // table falls through to the flat constant, so nothing regresses.
    if (CoopApplyAuthoredKick(player)) {
        return;
    }

    pKick = gi.Cvar_Get("g_adsRecoilKick", "0.5", CVAR_ARCHIVE);
    amt   = pKick ? pKick->value : 0.0f;
    if (amt <= 0.0f) {
        return;
    }

    // HZM coop - HOLD BREATH reduces recoil. When the player is aiming (ADS = its own button held, or
    // scoped sniper) AND holding the walk key (BUTTON_RUN clear = the breath-hold input, matching the cgame
    // breath logic), scale the kick down by g_breathRecoilMult so steadying your aim also tames muzzle climb.
    {
        // [vet] the AUTHORITATIVE breath flag, not the raw button pair. TickCoopBreath owns a real
        // budget with a cooldown; testing ADS-plus-walk directly kept paying the recoil discount for
        // as long as the keys were held, long after the hold had actually run out.
        if (player->IsCoopBreathSteady()) {
            cvar_t *pBR = gi.Cvar_Get("g_breathRecoilMult", "0.4", CVAR_ARCHIVE);
            amt *= (pBR ? pBR->value : 0.4f);
        }
    }

    // HZM coop [user 2026-08-27] BRACED tames muzzle climb, exactly like the breath hold above and
    // for the same physical reason: the recoil is going into the surface instead of your shoulder.
    // Deliberately mid-pack (-40% at full brace) where the genre ships -50 to -90 - ours is granted
    // automatically rather than committed to with a button, so it is priced lower.
    // [user 2026-08-27] "when you brace the gun recoil still exists we just need to portray it like
    // it's recoil on a braced gun". Exactly right, and the split is which recoil. THIS is the server
    // kick, and it is a PERMANENT change to where you are pointing - the climb you have to drag back
    // down by hand. A rested weapon does not do that: the support eats the impulse and the sights
    // come back to the same place. So the permanent part is cut hard here, while the cgame keeps (and
    // slightly sharpens) the VISIBLE punch and snaps it back fast. You still see and feel every shot;
    // you just do not have to fight the gun afterwards.
    {
        float fBr = player->CoopBraceEnv();
        if (fBr > 0.0f && (GetWeaponClass() & WEAPON_CLASS_MG)) {
            // [v1.10.51] user 2026-11-01: "when you deploy the mount for mg42/30cal the recoil needs to be way less" - an MG on its
            // bipod: the support takes almost all of the climb
            cvar_t *pBKM = gi.Cvar_Get("coop_braceKickMG", "0.92", 0);
            fBr *= (pBKM ? pBKM->value : 0.92f) / 0.75f;
            if (fBr > 1.0f / 0.75f) { fBr = 1.0f / 0.75f; }
        }
        if (fBr > 0.0f) {
            cvar_t *pBK = gi.Cvar_Get("coop_braceKick", "0.75", CVAR_ARCHIVE);
            amt *= 1.0f - fBr * ((pBK ? pBK->value : 0.75f));
        }
    }

    vAng    = player->GetViewAngles();
    vAng[0] -= amt; // pitch up (negative pitch) -> the aim climbs
    player->SetViewAngles(vAng);
}

//======================
//Weapon::SetAimAnim
//======================
void Weapon::SetAimAnim(Event *ev)
{
    str anim;

    anim     = ev->GetString(1);
    aimanim  = gi.Anim_NumForName(edict->tiki, anim.c_str());
    aimframe = ev->GetInteger(2);
}

//======================
//Weapon::SetOwner
//======================
void Weapon::SetOwner(Sentient *ent)
{
    assert(ent);
    if (!ent) {
        // return to avoid any buggy behaviour
        return;
    }

    Item::SetOwner(ent);

    setOrigin(vec_zero);
    setAngles(vec_zero);
}

//======================
//Weapon::AmmoAvailable
//======================
int Weapon::AmmoAvailable(firemode_t mode)
{
    // Returns the amount of ammo the owner has that is available for use
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    mode = m_bShareClip ? FIRE_PRIMARY : mode;

    // Make sure there is an owner before querying the amount of ammo
    if (owner) {
        return owner->AmmoCount(ammo_type[mode]);
    } else {
        if (ammo_clip_size[mode]) {
            return ammo_clip_size[mode];
        } else {
            return ammorequired[mode];
        }
    }
}

//======================
//Weapon::UnlimitedAmmo
//======================
qboolean Weapon::UnlimitedAmmo(firemode_t mode)
{
    if (!owner) {
        return true;
    }

    if (!owner->isClient() || DM_FLAG(DF_INFINITE_AMMO)) {
        return true;
    } else if (!Q_stricmp(ammo_type[mode], "None")) {
        return true;
    }

    return false;
}

//======================
//Weapon::HasAmmo
//======================
qboolean Weapon::HasAmmo(firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    if (!((mode >= 0) && (mode < MAX_FIREMODES))) {
        warning("Weapon::HasAmmo", "Invalid mode %d\n", mode);
        return false;
    }

    if (m_bShareClip) {
        // share the clip
        mode = FIRE_PRIMARY;
    }

    if (UnlimitedAmmo(mode)) {
        return true;
    }

    // If the weapon uses a clip, check for ammo in the right clip
    if (ammo_clip_size[mode] && HasAmmoInClip(mode)) {
        return true;
    } else // Otherwise check if ammo is available in general
    {
        if (!ammorequired[mode]) {
            return true;
        }

        return (AmmoAvailable(mode) >= ammorequired[mode]);
    }
}

//======================
//Weapon::HasAmmoInClip
//======================
qboolean Weapon::HasAmmoInClip(firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    if (!((mode >= 0) && (mode < MAX_FIREMODES))) {
        warning("Weapon::HasAmmoInClip", "Invalid mode %d\n", mode);
    }

    mode = m_bShareClip ? FIRE_PRIMARY : mode;

    if (ammo_clip_size[mode]) {
        if (ammo_in_clip[mode] >= ammorequired[mode]) {
            return true;
        }
    } else {
        if (!ammorequired[mode]) {
            return true;
        }

        return (AmmoAvailable(mode) >= ammorequired[mode]);
    }

    return false;
}

//======================
//Weapon::ReadyToFire
//======================
//======================
// [v1.10.51] carried-MG heat (see weapon.h). coop_handMgHeat 0 switches it off.
//======================
bool Weapon::CoopHandHeatGun(void)
{
    static cvar_t *pOn = NULL;
    if (!pOn) { pOn = gi.Cvar_Get("coop_handMgHeat", "1", 0); }
    if (!pOn->integer) { return false; }
    if (m_iCoopHandHeatGun < 0) {
        // [v1.10.64 wpnfix] every carried MG in the bg_misc.cpp heat table (was: the MG42 / .30 cal models only)
        m_iCoopHandHeatGun = BG_CoopHandHeatPerRound(item_name.c_str()) > 0.0f ? 1 : 0;
    }
    return m_iCoopHandHeatGun == 1 && owner && owner->IsSubclassOfPlayer();
}

void Weapon::CoopHandHeatDecay(void)
{
    float dt = level.time - m_fCoopHandHeatT;
    m_fCoopHandHeatT = level.time;
    if (dt <= 0.0f) { return; }
    if (dt > 30.0f) { dt = 30.0f; }
    if (m_bCoopHandHot && level.time < m_fCoopHandLock) {
        m_fCoopHandHeat -= 25.0f * dt;          // cooling through the lock
    } else {
        m_fCoopHandHeat -= (m_bCoopHandHot ? 25.0f : 8.0f) * dt;
    }
    if (m_fCoopHandHeat <= 0.0f) {
        m_fCoopHandHeat = 0.0f;
        m_bCoopHandHot  = false;
    }
}

qboolean Weapon::ReadyToFire(firemode_t mode, qboolean playsound)
{
    // [v1.10.51] a cooked carried MG is dead for its 2 s lock, like the mounted guns
    if (CoopHandHeatGun()) {
        CoopHandHeatDecay();
        if (m_bCoopHandHot && level.time < m_fCoopHandLock) {
            return qfalse;
        }
    }
    // HZM coop [user 07-12] FIRE DIAGNOSTICS: `set coop_fireDebug 1` prints (rate-limited) every value
    // this function decides on, into the console/qconsole.log - no `developer` needed. Added to hunt
    // the "imported guns only fire in ADS" bug; zero cost when off.
    {
        static cvar_t *pFireDbg = NULL;
        static float   fNextDbg = 0;
        if (!pFireDbg) { pFireDbg = gi.Cvar_Get("coop_fireDebug", "0", 0); }
        if (pFireDbg->integer && level.time > fNextDbg) {
            fNextDbg = level.time + 0.4f;
            gi.Printf(
                "^~^~^ FIREDBG %s mode=%d lastMode=%d time=%.2f lastFire=%.2f delay=%.2f clip=%d zoom=%d "
                "maxFireMove=%.2f moveSpd=%.2f velXY=%.1f runspd=%.0f\n",
                item_name.c_str(), (int)mode, (int)m_eLastFireMode, level.time, m_fLastFireTime,
                FireDelay(mode), (int)HasAmmoInClip(mode), m_iZoom, m_fMaxFireMovement, m_fMovementSpeed,
                owner ? owner->velocity.lengthXY() : -1.0f, sv_runspeed->value
            );
        }
    }

    if (owner && owner->IsSubclassOfSentient()) {
        // Clear the cook flag
        owner->m_bOvercookDied = false;
    }

    if (!level.playerfrozen && m_iZoom && mode == FIRE_SECONDARY) {
        return qtrue;
    }

    // Make sure the weapon is in the ready state and the weapon has ammo
    // [real rof] an exactly-due round of a real-rate gun is due (float: the strict '>' dropped it to the next frame)
    if (m_eLastFireMode != mode || level.time > (m_fLastFireTime + FireDelay(mode)) - ((mode == FIRE_PRIMARY && CoopRof()) ? 0.001f : 0.0f)) {
        if (HasAmmoInClip(mode)) {
            if (m_fMaxFireMovement >= 1.f) {
                return qtrue;
            }

            if (!owner) {
                return qtrue;
            }

            if ((owner->velocity.lengthXY() / sv_runspeed->value) <= (m_fMovementSpeed * m_fMaxFireMovement)) {
                return qtrue;
            }

            if (playsound) {
                if (level.time > next_maxmovement_time) {
                    Sound(m_sMaxMovementSound);
                }
                next_maxmovement_time = level.time + level.frametime + 0.5;
            }
        } else if (playsound) {
            if (level.time > next_noammo_time) {
                Sound(m_NoAmmoSound);
            }
            next_noammo_time = level.time + level.frametime + FireDelay(mode);
        }
    }
    return qfalse;
}

//======================
//Weapon::PutAway
//======================
// HZM coop [user 2026-09-04] QUICK-DRAW SIDEARM: an AUTHORED equip delay, with no statemap state.
//
// Weapon::ReadyToFire has NO weaponstate gate. Its only time test is
//     m_eLastFireMode != mode || level.time > (m_fLastFireTime + FireDelay(mode))
// so pinning BOTH fields turns that one existing line into a draw timer whose length I choose.
// That is what makes the acceptance test ("faster than a reload AND faster than a manual swap")
// winnable by design: the torso stays in STAND, whose attack rows are live immediately, so
// without this the draw would cost a single server frame - not a trade, a teleport.
//
// NEVER SHORTENS an existing gate: if the gun already owes more delay than we are asking for
// (it just fired), the larger value stands. FIRE_SECONDARY (rifle bash / pistol whip) is
// deliberately unaffected - for that mode the first clause of the test is true and lets it
// straight through, so a parked player can still bash.
void Weapon::CoopSetDrawDelay(float fSeconds)
{
    float fTarget;

    if (fSeconds <= 0.0f) {
        return;
    }

    fTarget         = level.time + fSeconds - FireDelay(FIRE_PRIMARY);
    m_eLastFireMode = FIRE_PRIMARY;
    if (m_fLastFireTime < fTarget) {
        m_fLastFireTime = fTarget;
    }
}

// HZM coop [user 2026-09-04] QUICK-DRAW SIDEARM carry pose. AttachGun cannot do this: its
// non-holster branch is a bare attach(owner->entnum, tag_num) with no offset - only the
// HOLSTERING branch passes holsterOffset. So re-attach explicitly, using the holster path as the
// precedent (setAngles then attach with use_angles + offset).
//
// Both attach_use_angles and attach_offset are entityState_t fields (q_shared.h:2289-2290), so the
// pose REPLICATES: teammates on a dedicated server see the parked gun exactly where the shooter
// does, drawn by the ordinary world-model branch on their copy of tag_weapon_left.
//
// The parent/tag are read back off the entity rather than looked up by name, so a weapon whose
// TIK overrides attachToTag_offhand still parks on its own tag; and if ActivateWeapon's attach
// silently failed (tag not found -> warning, no parent) this does nothing instead of guessing.
void Weapon::CoopQDrawPark(int iParentNum, const Vector& vOfs, const Vector& vAng)
{
    int iTag;

    if (edict->s.parent != iParentNum) {
        return;
    }

    iTag = edict->s.tag_num;

    // SAVE UNCONDITIONALLY. The flag exists purely so CoopQDrawUnpose() is a no-op on a weapon this
    // feature never posed - that is the only job weapon.h claims for it - and making the SAVE
    // conditional on it too was a latch bug: CoopQDrawExit's live path only unposes while
    // `pPrimary->GetOwner() == this`, so a rifle dropped, removed or taken by a script mid-draw
    // keeps m_bCoopQDrawPosed true for the life of that Weapon (the stranded-slot sweep cannot
    // reach it either - that walks WEAPON_OFFHAND, which the exit already NULLed). Re-acquire the
    // rifle, draw again, and the conditional would decline to refresh the angle and later restore
    // the one captured during the FIRST draw. The condition bought nothing in the healthy case
    // either: CoopQDrawPose is called exactly once per CoopQDrawEnter and entry requires
    // !m_bCoopQDrawActive, so `angles` here is always the current in-hand angle.
    m_vCoopQDrawAng   = angles;
    m_bCoopQDrawPosed = true;

    setAngles(vAng);
    // Entity::attach detaches from the old parent itself, so no explicit detach() is needed.
    attach(iParentNum, iTag, qtrue, vOfs);
}

void Weapon::CoopQDrawUnpose(void)
{
    if (!m_bCoopQDrawPosed) {
        return;   // never posed by us - do NOT touch this weapon's angles
    }

    m_bCoopQDrawPosed = false;
    setAngles(m_vCoopQDrawAng);
}

void Weapon::PutAway(void)
{
    // set the putaway flag to true, so the state machine know to put this weapon away
    putaway = true;
}

//======================
//Weapon::DetachFromOwner
//======================
void Weapon::DetachFromOwner(void)
{
    DetachGun();
    weaponstate = WEAPON_HOLSTERED;
}

//======================
//Weapon::AttachToOwner
//======================
void Weapon::AttachToOwner(weaponhand_t hand)
{
    AttachGun(hand);
    ForceIdle();
}

//======================
//Weapon::AttachToHolster
//======================
void Weapon::AttachToHolster(weaponhand_t hand)
{
    AttachGun(hand, qtrue);
    SetWeaponAnim("holster", EV_Weapon_Idle);
}

//======================
//Weapon::Drop
//======================
qboolean Weapon::Drop(void)
{
    Vector temp;

    if (!owner) {
        return false;
    }

    if (!IsDroppable()) {
        return false;
    }

    // HZM coop [squadgun] a counted gun of a dead player: the coop's own drop lays it at the body (itemhandler.scr
    // coop_deathDropPickups). A second one from here would double it
    if (m_iCoopRounds >= 0 && owner->isClient() && owner->deadflag) {
        return false;
    }

    if (attached) {
        Vector        vAng;
        orientation_t oTag;
        Entity       *pParent;

        if (edict->s.parent == ENTITYNUM_NONE || edict->s.tag_num < 0) {
            pParent = owner;
            vAng    = pParent->angles;
        } else {
            vAng    = vec_zero;
            pParent = G_GetEntity(edict->s.parent);

            AnglesToAxis(pParent->angles, pParent->orientation);
            pParent->GetTag(edict->s.tag_num, &oTag);
            MatrixToEulerAngles(oTag.axis, vAng);
        }

        setAngles(vAng);
        DetachGun();
    } else {
        temp[2] = 40;

        setOrigin(owner->origin + temp);
        setAngles(owner->angles);
    }

    setSize(Vector(-12, -12, -2), Vector(12, 12, 12));

    // stop animating
    StopWeaponAnim();

    // drop the weapon
    PlaceItem();
    // HZM coop [2026-10-25, bug-4211] "dropped weapons sometimes still float in the air". MASK_ITEM carries CONTENTS_PLAYERCLIP and
    // CONTENTS_TRIGGER, and maps are carpeted in invisible clip brushes (measured on m1l1: a DETAIL|MONSTERCLIP|PLAYERCLIP brush
    // hanging 90 u over the visible floor - a gun and a helmet both came to rest ON it, nodraw, in mid-air). A DROPPED item lands on
    // what is visible and solid only: world + fence. (Map-placed items keep MASK_ITEM.) Same lesson as severed heads (bug-1915).
    edict->clipmask = MASK_ITEM & ~(CONTENTS_TRIGGER | CONTENTS_PLAYERCLIP);

    temp    = centroid - owner->centroid;
    temp[2] = 0;

    VectorNormalize(temp);

    temp *= 75.0f;

    temp[0] += G_CRandom(25);
    temp[1] += G_CRandom(25);
    temp[2]  = G_CRandom(50) + 150;
    velocity = owner->velocity * 0.5 + temp;

    avelocity = Vector(0, G_CRandom(120), 0);
    spawnflags |= DROPPED_PLAYER_ITEM;

    // HZM coop [user 2026-10-05] USE-TO-LOOT. DROPPED_PLAYER_ITEM above is set for EVERY owner, so it cannot
    // tell an enemy's gun from a player's: this flag can. Only a gun with a magazine that an Actor dropped in a
    // coop session - grenades, binoculars and detectors (clipsize 0) keep touch pickup, and so does anything a
    // player drops, including a looted gun dropped again (the flag is rewritten on every drop).
    m_bCoopUseLoot     = (owner && !owner->isClient() && owner->IsSubclassOfActor() && ammo_clip_size[FIRE_PRIMARY] > 0
                      && !(weapon_class & WEAPON_CLASS_THROWABLE) && G_CoopLootActive());
    // [v1.10.49] a gun a script made loot (Norway storage room) stays loot when a PLAYER dies with it: a walk-over pickup of a second
    // primary is refused in team games (TouchStuff "doesn't have a primary weapon on DM modes"), only the loot tap gets past that
    if (m_bCoopKeepLoot && ammo_clip_size[FIRE_PRIMARY] > 0 && !(weapon_class & WEAPON_CLASS_THROWABLE) && G_CoopLootActive()) {
        m_bCoopUseLoot = true;
    }
    m_iCoopLootGrantTo = -1;

    if (owner && owner->isClient()) {
        if (m_iCoopRounds >= 0) {
            // HZM coop [squadgun] a counted gun: its belt and up to two spare ones go with it, the rest of that
            // ammunition (another gun of his may use it) stays his
            const int iSpare = Q_min(AmmoAvailable(FIRE_PRIMARY), 2 * ammo_clip_size[FIRE_PRIMARY]);

            m_iCoopRounds              = ammo_in_clip[FIRE_PRIMARY] + iSpare;
            ammo_in_clip[FIRE_PRIMARY] = 0;
            startammo[FIRE_PRIMARY]    = 0;
            owner->UseAmmo(ammo_type[FIRE_PRIMARY], iSpare);
            // itemhandler.scr makes every gun in a player's inventory nottriggerable; on the ground anybody may take it
            triggerable = qtrue;
        } else if (owner->deadflag && g_dropclips->integer > 0) {
            int ammo;

            if (ammo_clip_size[FIRE_PRIMARY]) {
                // Fixed in OPM
                //  Always drop at least 1 because of grenades
                startammo[FIRE_PRIMARY] = g_dropclips->integer * Q_max(ammo_in_clip[FIRE_PRIMARY], 1);
            } else {
                startammo[FIRE_PRIMARY] = g_dropclips->integer;
            }

            // Fixed in OPM
            //  Use the max between the available ammo and the ammo in clip
            ammo = Q_max(AmmoAvailable(FIRE_PRIMARY), ammo_in_clip[FIRE_PRIMARY]);
            if (startammo[FIRE_PRIMARY] > ammo) {
                startammo[FIRE_PRIMARY] = ammo;
            }

            if (ammo_clip_size[FIRE_SECONDARY]) {
                startammo[FIRE_SECONDARY] = g_dropclips->integer * Q_max(ammo_in_clip[FIRE_SECONDARY], 1);
            } else {
                startammo[FIRE_SECONDARY] = g_dropclips->integer;
            }

            ammo = Q_max(AmmoAvailable(FIRE_SECONDARY), ammo_in_clip[FIRE_SECONDARY]);
            if (startammo[FIRE_SECONDARY] > ammo) {
                startammo[FIRE_SECONDARY] = ammo;
            }

            ammo_in_clip[FIRE_PRIMARY]   = 0;
            ammo_in_clip[FIRE_SECONDARY] = 0;
        } else {
            startammo[FIRE_PRIMARY] = AmmoAvailable(FIRE_PRIMARY);
            owner->takeAmmoType(ammo_type[FIRE_PRIMARY]);
        }
    } else {
        if (ammo_clip_size[FIRE_PRIMARY] && ammo_in_clip[FIRE_PRIMARY]) {
            startammo[FIRE_PRIMARY] = ammo_in_clip[FIRE_PRIMARY];
        } else {
            startammo[FIRE_PRIMARY] >>= 2;
        }

        if (ammo_clip_size[FIRE_SECONDARY] && ammo_in_clip[FIRE_SECONDARY]) {
            startammo[FIRE_SECONDARY] = ammo_in_clip[FIRE_SECONDARY];
        } else {
            startammo[FIRE_SECONDARY] >>= 2;
        }

        if (startammo[FIRE_PRIMARY] == 0) {
            startammo[FIRE_PRIMARY] = 1;
        }

        if (startammo[FIRE_SECONDARY] == 0) {
            startammo[FIRE_SECONDARY] = 1;
        }
    }

    // Wait some time before the last owner can pickup this weapon
    last_owner              = owner;
    last_owner_trigger_time = level.time + 2.0f;

    // Cancel reloading events
    CancelEventsOfType(EV_Weapon_DoneReloading);

    // Remove this from the owner's item list
    RemoveFromOwner();

    if (g_droppeditemlife->value > 0) {
        PostEvent(EV_Remove, g_droppeditemlife->value);
    }

    PostEvent(EV_Weapon_FallingAngleAdjust, level.frametime);
    return true;
}

//======================
//Weapon::Charge
//======================
void Weapon::Charge(firemode_t mode)
{
    if (mode == FIRE_PRIMARY) {
        if (m_fCookTime > 0) {
            m_eCookModeIndex = mode;
            //
            // Post cook event
            //
            PostEvent(EV_OverCooked, m_fCookTime);
            PostEvent(EV_OverCooked_Warning, m_fCookTime - 1);
        }
        SetWeaponAnim("charge");
    } else if (mode == FIRE_SECONDARY) {
        if (m_fCookTime > 0) {
            m_eCookModeIndex = mode;
            //
            // Post cook event
            //
            PostEvent(EV_OverCooked, m_fCookTime);
            PostEvent(EV_OverCooked_Warning, m_fCookTime - 1);
        }
        SetWeaponAnim("secondarycharge");
    }
}

//======================
//Weapon::OnOverCookedWarning
//======================
void Weapon::OnOverCookedWarning(Event *ev) {}

//======================
//Weapon::OnOverCooked
//======================
void Weapon::OnOverCooked(Event *ev)
{
    if (!owner) {
        return;
    }

    if (projectileModel[m_eCookModeIndex].length()) {
        Entity *spawnedEnt;

        SpawnArgs sp;
        sp.setArg("model", projectileModel[m_eCookModeIndex]);

        spawnedEnt = static_cast<Entity *>(sp.Spawn());
        if (spawnedEnt && spawnedEnt->IsSubclassOfProjectile()) {
            Event      *newev;
            Projectile *proj = static_cast<Projectile *>(spawnedEnt);
            trace_t     trace;

            proj->origin            = owner->origin;
            proj->angles            = owner->angles;
            proj->owner             = owner->entnum;
            proj->edict->r.ownerNum = owner->entnum;

            trace = G_Trace(
                proj->origin,
                vec_zero,
                vec_zero,
                owner->origin,
                static_cast<Entity *>(owner.Pointer()),
                owner->edict->clipmask,
                qfalse,
                "Weapon::OnOverCooked"
            );

            if (trace.ent && trace.ent->entity->entnum == world->entnum) {
                proj->origin = owner->origin;
            }

            newev = new Event(EV_Projectile_Explode);
            newev->AddEntity(NULL);
            if (g_gametype->integer == GT_SINGLE_PLAYER) {
                newev->AddFloat(1000.0);
            }

            if (owner->IsSubclassOfSentient()) {
                owner->m_bOvercookDied = true;
            }

            // HZM [bot room-clear step 1] a bot that held a cook to 5.5s: log it (the grenade goes off in its hand)
            proj->m_fExplodeAt = level.time;
            BotNadeOnSpawn(proj, owner, this, 1.0f, 0.0f, "overcook");

            proj->ProcessEvent(newev);
        }
    }
}

//======================
//Weapon::ReleaseFire
//======================
void Weapon::ReleaseFire(firemode_t mode, float charge_time)
{
    // Make sure to stop the wepaon from cooking
    CancelEventsOfType(EV_OverCooked);
    CancelEventsOfType(EV_OverCooked_Warning);

    // Calculate and store off the charge fraction to use when the weapon actually shoots

    // Clamp to max_charge_time
    if (charge_time - min_charge_time[mode] >= 0.0f) {
        if (charge_time <= max_charge_time[mode]) {
            charge_fraction = charge_time / max_charge_time[mode];
        } else {
            charge_fraction = 1.0f;
        }
    } else {
        charge_fraction = 0.0f;
    }

    // Call regular fire function
    Fire(mode);
}

//======================
//Weapon::GetFireAnim
//======================
const char *Weapon::GetFireAnim() const
{
    if (m_iNumFireAnims > 1) {
        static char tagname[256];

        Com_sprintf(tagname, sizeof(tagname), "fire_%d", m_iCurrentFireAnim + 1);
        return tagname;
    } else {
        return "fire";
    }
}

//======================
//Weapon::Fire
//======================
void Weapon::Fire(firemode_t mode)
{
    Event *done_event = NULL;
    Vector pos;

    // Sanity check the mode
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    // If we are in loopfire mode, then we don't pass a DoneFiring event
    if (!loopfire[mode]) {
        // The DoneFiring event requires to know the firing mode so save that off in the event
        done_event = new Event(EV_Weapon_DoneFiring);
        done_event->AddInteger(mode);
    }

    if (!MuzzleClear()) {
        SetWeaponAnim("clear", done_event);
        weaponstate = WEAPON_READY;
        return;
    }

    // Use up the appropriate amount of ammo, it's already been checked that we have enough
    UseAmmo(ammorequired[mode], mode);

    // Set the state of the weapon to FIRING
    weaponstate = WEAPON_FIRING;

    // Cancel any old done firing events
    CancelEventsOfType(EV_Weapon_DoneFiring);

    // Play the correct animation
    if (mode == FIRE_PRIMARY) {
        if (m_iNumFireAnims > 1) {
            m_iCurrentFireAnim++;

            if (m_iCurrentFireAnim >= m_iNumFireAnims) {
                m_iCurrentFireAnim = 0;
            }
        }
        if (ammo_clip_size[FIRE_PRIMARY] && !ammo_in_clip[FIRE_PRIMARY] && HasAnim("fire_empty")) {
            SetWeaponAnim("fire_empty", done_event);
        } else {
            SetWeaponAnim(GetFireAnim(), done_event);
        }
    } else if (mode == FIRE_SECONDARY) {
        if (((!m_bShareClip && ammo_clip_size[FIRE_SECONDARY] && !ammo_in_clip[FIRE_SECONDARY])
             || (m_bShareClip && ammo_clip_size[FIRE_PRIMARY] && !ammo_in_clip[FIRE_PRIMARY]))
            && HasAnim("secondaryfire_empty")) {
            SetWeaponAnim("secondaryfire_empty", done_event);
        } else {
            SetWeaponAnim("secondaryfire", done_event);
        }
    }
}

//======================
//Weapon::DetachGun
//======================
void Weapon::DetachGun(void)
{
    if (attached) {
        if (m_iZoom && owner && owner->IsSubclassOfPlayer()) {
            Player *p = (Player *)owner.Pointer();
            p->ZoomOff();
        }
        // HZM coop - WEAPDBG: trace AI weapon detach/hide (hunting the "friendly's gun absent from hands"
        // bug). AI owners only so player weapon churn doesn't spam. coop_weapDebug 0 = off.
        {
            static cvar_t *pWeapDbg = gi.Cvar_Get("coop_weapDebug", "0", 0);
            if (pWeapDbg->integer && owner && !owner->IsSubclassOfPlayer()) {
                gi.Printf(
                    "^~^~^ WEAPDBG DETACH+HIDE weap='%s' owner=%d '%s' t=%.1f\n",
                    model.c_str(), owner->entnum, owner->TargetName().c_str(), level.time
                );
            }
        }
        StopSound(CHAN_WEAPONIDLE);
        attached = false;
        detach();
        hideModel();
    }
}

//======================
//Weapon::AttachGun
//======================
void Weapon::AttachGun(weaponhand_t hand, qboolean holstering)
{
    int tag_num;

    CoopDiscHoldModel(true); // HZM coop [sofix 2026-12-23] its tags and holster place are those of the pinned copy

    if (!owner) {
        current_attachToTag = "";
        return;
    }

    if (attached) {
        DetachGun();
    }

    if (holstering) {
        // Save off these values if we are holstering the weapon.  We will restore them when
        // the users raises the weapons again.
        // HZM coop (bug-623): NEVER overwrite a pending saved state. The weapons-on-back pass can
        // re-holster a weapon that was detached WHILE holstered (its angles are already the holster
        // rotation); re-saving here poisoned lastAngles with 0/185/-25 and the next raise put the
        // gun in the player's hands BACKWARDS ("out of nowhere im holding my guns backwards").
        if (!lastValid) {
            lastAngles = this->angles;
            lastScale  = this->edict->s.scale;
            lastValid  = qtrue;
        }
    } else if (lastValid) {
        // Restore the last
        setScale(lastScale);
        setAngles(lastAngles);
        lastValid = qfalse;
    }

    switch (hand) {
    case WEAPON_MAIN:
        if (holstering) {
            current_attachToTag = holster_attachToTag;
            setAngles(holsterAngles);
            setScale(holsterScale);
        } else {
            current_attachToTag = attachToTag_main;
        }
        break;
    case WEAPON_OFFHAND:
        if (holstering) {
            current_attachToTag = holster_attachToTag;
            setAngles(holsterAngles);
            setScale(holsterScale);
        } else {
            current_attachToTag = attachToTag_offhand;
        }
        break;
    default:
        warning("Weapon::AttachGun", "Invalid hand for attachment of weapon specified");
        break;
    }

    // HZM coop - WEAPDBG (see DetachGun): log every AI attach outcome, incl. the two SILENT hidden-gun paths
    // (empty holster tag -> return with the model still hidden from DetachGun; tag lookup failure).
    {
        static cvar_t *pWeapDbg2 = gi.Cvar_Get("coop_weapDebug", "0", 0);
        if (pWeapDbg2->integer && owner && !owner->IsSubclassOfPlayer()) {
            gi.Printf(
                "^~^~^ WEAPDBG ATTACH weap='%s' owner=%d '%s' holster=%d tag='%s' t=%.1f\n",
                model.c_str(), owner->entnum, owner->TargetName().c_str(), holstering,
                current_attachToTag.c_str(), level.time
            );
        }
    }

    if (!current_attachToTag.length()) {
        return;
    }

    if (owner->edict->tiki) {
        tag_num = gi.Tag_NumForName(owner->edict->tiki, this->current_attachToTag.c_str());

        NoLerpThisFrame();
        if (tag_num >= 0) {
            attached = true;
            if (holstering) {
                // HZM coop - the TIKs author per-gun holsteroffset but it was stored and never
                // passed to attach(), so holstered weapons sat half-inside the torso.
                attach(owner->entnum, tag_num, qtrue, holsterOffset);
            } else {
                attach(owner->entnum, tag_num);
            }
            showModel();
            setOrigin();
        } else {
            warning(
                "Weapon::AttachGun",
                "Attachment of weapon to tag \"%s\": Tag Not Found\n",
                this->current_attachToTag.c_str()
            );
        }
    }

    if (m_bAutoZoom && owner->IsSubclassOfPlayer()) {
        Player *p = (Player *)owner.Pointer();
        p->ToggleZoom(m_iZoom);
    }
}

//======================
//Weapon::CoopDiscHoldModel
//
// HZM coop [sofix 2026-12-23] The converted Frontline men have two files of each gun: coop_fl11_<gun>_d.tik, pinned to the
// hand bone as the disc does it, for the disc's own clips, and the plain coop_fl11_<gun>.tik on tag_weapon_right. A clip
// of the stock game (a quarter of the time: runs, crates, pains) knows nothing of the disc's grip: there the pinned rifle
// stood 41 to 63 degrees off the hands and its rounds flew beside the enemy (bug-14004). Same skeleton, same animations,
// so only the model index and the tag change; the init commands of the tik are not run again.
// True when the model was changed.
//======================
bool Weapon::CoopDiscHoldModel(bool bDisc)
{
    str         sPlain;
    dtiki_t    *pTiki;
    const char *szModel;
    size_t      n;

    if (m_iCoopDiscHold < 0) {
        return false;
    }

    szModel = model.c_str();
    n       = strlen(szModel);
    if (!m_iCoopDiscHold) {
        if (n && (n < 7 || Q_stricmp(szModel + n - 6, "_d.tik"))) {
            m_iCoopDiscHold = -1;
            return false;
        }
        if (!n || Q_stricmpn(attachToTag_main.c_str(), "Bip01", 5)) {
            return false; // its tik's init commands have not run yet: look again
        }
        m_iCoopDiscHold    = 1;
        m_sCoopDiscTagMain = attachToTag_main;
        m_sCoopDiscTagOff  = attachToTag_offhand;
    }

    if ((m_iCoopDiscHold == 1) == bDisc) {
        return false;
    }

    if (bDisc) {
        sPlain = model;
    } else {
        sPlain = str(model, 0, (int)n - 6) + ".tik";
    }

    pTiki = gi.modeltiki(sPlain.c_str());
    if (!pTiki || !gi.setmodel(edict, sPlain.c_str())) {
        gi.setmodel(edict, model.c_str());
        m_iCoopDiscHold = -1;
        return false;
    }

    m_iCoopDiscHold     = bDisc ? 1 : 2;
    attachToTag_main    = bDisc ? m_sCoopDiscTagMain : str("tag_weapon_right");
    attachToTag_offhand = bDisc ? m_sCoopDiscTagOff : str("tag_weapon_left");
    return true;
}

//======================
//Weapon::CoopDiscHold
//
// HZM coop [sofix 2026-12-23] called for the gun in an actor's hand, every frame: bDisc = a disc clip moves his arms
//======================
void Weapon::CoopDiscHold(bool bDisc)
{
    int tagnum;

    if (!owner || !attached || !owner->edict->tiki || current_attachToTag != attachToTag_main) {
        return; // holstered, laid down, in the other hand
    }

    if (!CoopDiscHoldModel(bDisc)) {
        return;
    }

    current_attachToTag = attachToTag_main;
    tagnum              = gi.Tag_NumForName(owner->edict->tiki, current_attachToTag.c_str());
    if (tagnum >= 0) {
        NoLerpThisFrame();
        attach(owner->entnum, tagnum);
        setOrigin();
    }
}

//======================
//Weapon::AttachToHand
//======================
void Weapon::AttachToHand(Event *ev)
{
    str tag;

    if (!owner || !attached) {
        return;
    }

    weaponhand_t hand = WeaponHandNameToNum(ev->GetString(1));

    if (hand == WEAPON_ERROR) {
        return;
    }

    if (hand == WEAPON_OFFHAND) {
        tag = attachToTag_offhand;
    } else {
        tag = attachToTag_main;
    }

    current_attachToTag = tag;

    int tagnum = gi.Tag_NumForName(owner->edict->tiki, tag);
    if (tagnum < 0) {
        warning(
            "Weapon::AttachToHand",
            "Attachment of weapon '%s' to tag \"%s\": Tag Not Found\n",
            getName().c_str(),
            tag.c_str()
        );
    } else {
        attach(owner->entnum, tagnum);
        setOrigin();
    }
}

//======================
//Weapon::SetCantPartialReload
//======================
void Weapon::SetCantPartialReload(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    m_bCanPartialReload = qfalse;
}

//======================
//Weapon::SetDMCantPartialReload
//======================
void Weapon::SetDMCantPartialReload(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    m_bCanPartialReload = qfalse;
}

//======================
//Weapon::AddAdditionalStartAmmo
//======================
void Weapon::AddAdditionalStartAmmo(Event *ev)
{
    m_additionalStartAmmoTypes.AddObject(ev->GetString(1));
    m_additionalStartAmmoAmounts.AddObject(ev->GetInteger(2));
}

//======================
//Weapon::AddStartItem
//======================
void Weapon::AddStartItem(Event *ev)
{
    m_startItems.AddObject(ev->GetString(1));
}

/*
HZM coop [2026-12-26, bug-14442] A GUN BRINGS NO GRENADES IN COOP. The gun tiks of the multiplayer campaigns carry
"additionalstartammo grenade N" and "smokegrenade N": the grenades that belong to the gun's kit in a match. In coop
the kit, the crates and the resupply hand out grenades. The script took a gun's grenades back by adding six and
removing six again; the six up stop at the maximum of five, the six down do not, and everyone who carried German
grenades was left with a count of -1 and could not throw one.
Every nation's grenade is one of these three types (agrenade = the US frag and the Mills of the campaigns, grenade =
all the others, smokegrenade = all smoke). Grenades themselves and a gun's own ammunition are not touched.
No test of g_gametype: the kit is handed out while the script has it at 0.
*/
static bool HZM_CoopGunBringsNoGrenades(const Weapon *pWeapon, const str& type, Entity *pOwner)
{
    ScriptVariable *pCoop;

    if (!pOwner || !pOwner->IsSubclassOfPlayer() || !level.vars) {
        return false;
    }
    if (str::icmp(type, "grenade") && str::icmp(type, "agrenade") && str::icmp(type, "smokegrenade")) {
        return false;
    }
    if (pWeapon->GetWeaponClass() & WEAPON_CLASS_GRENADE) {
        return false;
    }
    pCoop = level.vars->GetVariable("coop_mainScriptLoaded");
    return pCoop && pCoop->GetType() != VARIABLE_NONE;
}

//======================
//Weapon::GiveStartingAmmoToOwner
//======================
void Weapon::GiveStartingAmmoToOwner(Event *ev)
{
    str ammotype;
    int mode;
    int i;

    if (!owner) {
        return;
    }

    // Give the player the starting ammo
    for (mode = FIRE_PRIMARY; mode < MAX_FIREMODES; mode++) {
        ammotype = GetAmmoType((firemode_t)(mode));
        if (ammotype.length()) {
            int start_ammo = this->GetStartAmmo((firemode_t)mode);

            if (ammo_clip_size[mode]) {
                int ammo = ammo_clip_size[mode] - ammo_in_clip[mode];

                if (ammo > 0) {
                    if (ammo < start_ammo) {
                        start_ammo -= ammo;
                        ammo_in_clip[mode] = ammo + ammo_in_clip[mode];
                    } else {
                        ammo_in_clip[mode] = start_ammo + ammo_in_clip[mode];
                        start_ammo         = 0;
                    }
                }
            }

            if (start_ammo) {
                owner->GiveAmmo(ammotype, start_ammo);
            }
        }
    }

    if (m_additionalStartAmmoTypes.NumObjects()) {
        for (i = 1; i <= m_additionalStartAmmoTypes.NumObjects(); i++) {
            const str& type            = m_additionalStartAmmoTypes.ObjectAt(i);
            int        startAmmoAmount = m_additionalStartAmmoAmounts.ObjectAt(i);

            if (type.length() && startAmmoAmount && !HZM_CoopGunBringsNoGrenades(this, type, owner)) {
                owner->GiveAmmo(type, startAmmoAmount);
            }
        }

        m_additionalStartAmmoTypes.ClearObjectList();
        m_additionalStartAmmoAmounts.ClearObjectList();
    }

    if (m_startItems.NumObjects()) {
        for (i = 1; i <= m_startItems.NumObjects(); i++) {
            const str& itemName = m_startItems.ObjectAt(i);

            if (itemName.length()) {
                owner->giveItem(itemName);
            }
        }

        m_startItems.ClearObjectList();
    }
}

//======================
//Weapon::IsSecondaryWeapon
//======================
qboolean Weapon::IsSecondaryWeapon(void)
{
    return (weapon_class & WEAPON_CLASS_SECONDARY);
}

//======================
//Weapon::PickupWeapon
//======================
// HZM coop [user 2026-11-03] "We need a weapon pickup noise to play when you pick up a weapon off the ground be it one we place or one
// an enemy drops so there is confirmation". The stock pickup cue is the weapon's own tik alias (pickupsound <prefix>_snd_pickup,
// ammopickupsound <prefix>_snd_pickup_ammo), but in the DROPPED-gun branch of PickupWeapon it was played on the GUN after the gun had
// been hidden, moved to (0 0 0) and put in the inventory - so it sounded at the map origin and nobody heard it (a loot tap and a touch
// pickup of an enemy's gun both take that branch). Played on the taker instead, CHAN_ITEM, at the alias's own soundparms (160 / 1000:
// the taker hears it, a player close by a little), as CoopLootTakeAmmo and Ammo::Pickup already do. A weapon whose alias is not loaded
// on this map falls back to the generic one (ubersound/coop_pickup.scr loads every pickup alias on every coop map).
static void s_hzmPickupSound(Sentient *pTaker, Weapon *pWeap, const str& sAlias, const char *pszFallback)
{
    static cvar_t   *s_probe = NULL;
    AliasListNode_t *pNode   = NULL;
    const char      *pszUse  = sAlias.c_str();

    if (!pTaker) {
        return;
    }
    if (!sAlias.length() || !gi.GlobalAlias_FindRandom(sAlias.c_str(), &pNode) || !pNode) {
        pszUse = pszFallback;
    }
    pTaker->Sound(pszUse, CHAN_ITEM);
    if (!s_probe) {
        s_probe = gi.Cvar_Get("coop_lootProbe", "0", 0);
    }
    if (s_probe->integer) {
        pNode = NULL;
        gi.Printf(
            "^~^~^ PICKSND e=%d gun=%d name=%s alias=%s played=%s resolved=%d\n", pTaker->entnum, pWeap ? pWeap->entnum : -1,
            pWeap ? pWeap->getName().c_str() : "-", sAlias.c_str(), pszUse,
            gi.GlobalAlias_FindRandom(pszUse, &pNode) && pNode ? 1 : 0
        );
    }
}

void Weapon::PickupWeapon(Event *ev)
{
    Sentient *sen;
    Entity   *other;
    qboolean  hasweapon;
    qboolean  hasclass;
    int       iGiveAmmo;
    str       realname;

    other = ev->GetEntity(1);
    assert(other);

    if (!other->IsSubclassOfSentient()) {
        return;
    }

    sen = (Sentient *)other;

    // If this is the last owner, check to see if he can pick it up
    if ((sen == last_owner) && (level.time < last_owner_trigger_time)) {
        return;
    }

    hasweapon = sen->HasItem(item_name);
    hasclass  = sen->HasWeaponClass(weapon_class);

    // [user 2026-08-08] COOP LOOT ECONOMY. Two changes, both behind coop_pickupOneMag.
    //
    // 1) A pickup grants ONE MAGAZINE, not the deathmatch stockpile. The tik authors both
    //    `sp startammo` and `dm startammo`; coop runs g_gametype 2, so the engine only ever sees
    //    the dm figure - a looted Kar98 was worth 80 rounds instead of 5. The sp value cannot be
    //    read back at runtime (the TIKI sp/dm prefix filter discards the losing line before the
    //    engine parses it), so "one magazine" is taken from clipsize, which IS the sp figure for
    //    every retail weapon (kar98 5, mp40 32, mp44 30, garand 8, bar 20, p38 8, springfield 5).
    //    It deliberately differs on the imported guns, where sp startammo is many magazines
    //    (DeLisle 70/clip 7, Breda 200/clip 20, Carcano 72/clip 6) - one mag is the intent there.
    //    Clamped to startammo so a pickup can never exceed what the weapon authored.
    //
    // 2) A weapon you ALREADY carry can always be picked up for that one magazine. Retail refuses
    //    outright when both firemodes are at max ammo, leaving the corpse's rifle un-lootable.
    //
    // Bullets only. Grenades, binoculars and the mine detector have no clip (clipsize 0) and keep
    // their authored amount - a "magazine" is meaningless for a thrown or single-use item.
    static cvar_t *coop_onemag = NULL;
    if (!coop_onemag) {
        coop_onemag = gi.Cvar_Get("coop_pickupOneMag", "1", 0);
    }
    const bool bOneMag = (coop_onemag && coop_onemag->integer && ammo_clip_size[FIRE_PRIMARY] > 0);

    // HZM coop [user 2026-10-05] USE-TO-LOOT: "you can pick it up if you don't already own the weapon itself".
    // bLootGrant = Player::TickCoopLoot let THIS player's tap through a moment ago. Stock rules would turn that
    // tap into an ammo take whenever the player carries another gun of the same class (a Garand owner tapping a
    // Kar98), and would refuse a second primary of another class outright (the script then flips the gametype
    // to 0 for a frame to force it). A granted tap on a gun the player does not own is simply a new gun.
    const bool bLoot      = (m_bCoopUseLoot && G_CoopLootActive());
    const bool bLootGrant = (bLoot && other->isClient() && m_iCoopLootGrantTo == other->entnum
                             && level.time - m_fCoopLootGrantTime < 0.5f);
    bool       bLootNew   = false;
    if (bLootGrant && !hasweapon) {
        hasclass = false;
    }
    if (bLoot && !bLootGrant && other->isClient() && !G_IsBot(other->edict) && CoopLootGrantPending(other->entnum)) {
        return; // granted to another player this very moment
    }

    if (!bLootGrant && (g_gametype->integer || g_realismmode->integer) && !hasclass && !IsSecondaryWeapon()
        && sen->HasPrimaryWeapon()) {
        // Make sure the sentient doesn't have a primary weapon on DM modes
        return;
    }

    if ((g_gametype->integer || g_realismmode->integer) && other->IsSubclassOfPlayer()
        && (weapon_class & WEAPON_CLASS_GRENADE) && !hasweapon && hasclass) {
        hasclass = false;
    }

    if (!hasweapon && !hasclass) {
        if (other->IsSubclassOfPlayer()) {
            // HZM coop [user 2026-10-06, feed round 2] feed line in a coop mission (g_utils.cpp G_CoopFeedPrint)
            str sPicked = gi.LV_ConvertString(va("Picked Up %s", item_name.c_str()));

            if (!G_CoopFeedPrint(other->edict - g_entities, 2, "wpn", sPicked.c_str(), true)) {
                gi.SendServerCommand(
                    other->edict - g_entities, "print \"" HUD_MESSAGE_YELLOW "%s\n\"", sPicked.c_str()
                );
            }
        }

        if (!(spawnflags & DROPPED_PLAYER_ITEM) && !(spawnflags & DROPPED_ITEM)) {
            ItemPickup(other);
            return;
        }

        if (!Pickupable(other)) {
            return;
        }

        setMoveType(MOVETYPE_NONE);
        setSolidType(SOLID_NOT);

        hideModel();

        velocity  = vec_zero;
        avelocity = vec_zero;

        CancelEventsOfType(EV_Remove);
        CancelEventsOfType(EV_Weapon_FallingAngleAdjust);

        DetachFromOwner();
        current_attachToTag        = "";
        lastValid                  = qfalse;
        edict->s.tag_num           = -1;
        edict->s.attach_use_angles = qfalse;
        VectorClear(edict->s.attach_offset);

        setOrigin(vec_zero);
        setAngles(vec_zero);
        SetOwner(sen);

        sen->AddItem(this);
        sen->ReceivedItem(this);

        iGiveAmmo = startammo[FIRE_PRIMARY];
        if (bOneMag && iGiveAmmo > ammo_clip_size[FIRE_PRIMARY]) {
            iGiveAmmo = ammo_clip_size[FIRE_PRIMARY];
        }
        // HZM coop [user 2026-10-05, decision 2] a looted gun arrives with its loaded magazine and nothing
        // else: one clip's worth, the same as taking its ammo instead. (Touch pickup gave the magazine in the
        // gun PLUS up to another clip of reserve.)
        if (bLoot) {
            ammo_in_clip[FIRE_PRIMARY] = ammo_clip_size[FIRE_PRIMARY];
            iGiveAmmo                  = 0;
            bLootNew                   = true;
        }
        if (m_iCoopRounds >= 0) {
            // HZM coop [squadgun] a counted gun: what lay with it, no more
            iGiveAmmo                  = Q_max(0, m_iCoopRounds - ammo_clip_size[FIRE_PRIMARY]);
            ammo_in_clip[FIRE_PRIMARY] = m_iCoopRounds - iGiveAmmo;
            bLootNew                   = iGiveAmmo == 0;
        }

        s_hzmPickupSound(sen, this, sPickupSound, "snd_pickup");
    } else {
        bool bSameAmmo[MAX_FIREMODES] = {false};

        if (sen->AmmoCount(ammo_type[FIRE_PRIMARY]) == sen->MaxAmmoCount(ammo_type[FIRE_PRIMARY])) {
            bSameAmmo[FIRE_PRIMARY] = true;
            if (ammo_type[0] == ammo_type[1]) {
                bSameAmmo[FIRE_SECONDARY] = true;
            }
        }

        if (!bSameAmmo[FIRE_SECONDARY]) {
            if (sen->AmmoCount(ammo_type[FIRE_SECONDARY]) == sen->MaxAmmoCount(ammo_type[FIRE_SECONDARY])) {
                bSameAmmo[FIRE_SECONDARY] = true;
            }
        }

        // Retail refuses the pickup outright when both firemodes are already full, so a rifle you
        // already carry cannot be taken off a corpse at all. Under coop_pickupOneMag it is always
        // takeable - GiveAmmo still caps at the max, so a full player simply gains nothing.
        // [bug-13943] Not a gun that comes back (a supply launcher): it is there again at once, so a full player standing
        // on it took nothing on every touch and read "Got 1 Heavy Rounds" for as long as he stood there.
        if (bSameAmmo[FIRE_PRIMARY] && bSameAmmo[FIRE_SECONDARY] && (!bOneMag || Respawnable())) {
            return;
        }

        if (bSameAmmo[FIRE_PRIMARY]) {
            startammo[FIRE_PRIMARY] = 0;
        }

        if (bSameAmmo[FIRE_SECONDARY]) {
            startammo[FIRE_SECONDARY] = 0;
        }

        iGiveAmmo = ammo_in_clip[FIRE_PRIMARY] + startammo[FIRE_PRIMARY];
        if (bOneMag) {
            // one magazine, regardless of what the corpse's clip + dm stockpile added up to
            iGiveAmmo = ammo_clip_size[FIRE_PRIMARY];
        }
        if (m_iCoopRounds >= 0) {
            iGiveAmmo = m_iCoopRounds; // HZM coop [squadgun]
            if (!iGiveAmmo) {
                return;
            }
        }

        if (!iGiveAmmo && !startammo[FIRE_SECONDARY] && !bOneMag) {
            // Fixed in OPM
            //  Don't let the sentient pick the ammo up if it already has the weapon in inventory
            //  and the player would get no ammo.
            //  This can only be picked up as a new weapon.
            return;
        }

        setSolidType(SOLID_NOT);
        hideModel();

        CancelEventsOfType(EV_Item_DropToFloor);
        CancelEventsOfType(EV_Item_Respawn);
        CancelEventsOfType(EV_FadeOut);
        CancelEventsOfType(EV_Remove);
        CancelEventsOfType(EV_Weapon_FallingAngleAdjust);

        if (Respawnable()) {
            PostEvent(EV_Item_Respawn, 0);
        } else {
            PostEvent(EV_Remove, 0);
        }

        s_hzmPickupSound(sen, this, m_sAmmoPickupSound, "coop_snd_pickup_ammo");
    }

    // bOneMag can legitimately reach here with startammo zeroed - the branch above clears it when
    // that firemode is already full - so gate on the amount actually being granted, or the weapon
    // would be consumed while handing over nothing.
    if (!bLootNew && (startammo[FIRE_PRIMARY] || ((bOneMag || m_iCoopRounds >= 0) && iGiveAmmo)) && ammo_type[FIRE_PRIMARY].length()
        && other->isClient()) {
        str        sMessage;
        const str& sAmmoType = ammo_type[FIRE_PRIMARY];

        sen->GiveAmmo(sAmmoType, iGiveAmmo);

        if (!sAmmoType.icmp("grenade") || !sAmmoType.icmp("agrenade")) {
            if (iGiveAmmo == 1) {
                sMessage = gi.LV_ConvertString("Got 1 Grenade");
            } else {
                sMessage = gi.LV_ConvertString(va("Got %i Grenades", iGiveAmmo));
            }
        } else {
            sMessage = gi.LV_ConvertString(va("Got %i %s Rounds", iGiveAmmo, GetCapitalized(sAmmoType).c_str()));
        }

        // HZM coop [feed round 2] one feed line per ammo type, so a gun's two ammo lines never replace each other
        if (!G_CoopFeedPrint(other->edict - g_entities, 2, va("am_%s", sAmmoType.c_str()), sMessage.c_str(), true)) {
            gi.SendServerCommand(
                other->edict - g_entities, "print \"" HUD_MESSAGE_YELLOW "%s\n\"", sMessage.c_str()
            );
        }
    }

    if (ammo_type[FIRE_SECONDARY] != ammo_type[FIRE_PRIMARY] && str::icmp(ammo_type[FIRE_SECONDARY], "none")) {
        if (startammo[FIRE_SECONDARY] && ammo_type[FIRE_SECONDARY].length() && other->isClient()) {
            str        sMessage;
            const str& sAmmoType = ammo_type[FIRE_SECONDARY];

            iGiveAmmo = startammo[FIRE_SECONDARY];

            sen->GiveAmmo(sAmmoType, iGiveAmmo);

            if (!sAmmoType.icmp("grenade") || !sAmmoType.icmp("agrenade")) {
                if (iGiveAmmo == 1) {
                    sMessage = gi.LV_ConvertString("Got 1 Grenade");
                } else {
                    sMessage = gi.LV_ConvertString(va("Got %i Grenades", iGiveAmmo));
                }
            } else if (!sAmmoType.icmp("riflegrenade")) {
                if (iGiveAmmo == 1) {
                    sMessage = gi.LV_ConvertString("Got 1 Rifle Grenade");
                } else {
                    sMessage = gi.LV_ConvertString(va("Got %i Rifle Grenades", iGiveAmmo));
                }
            } else {
                sMessage = gi.LV_ConvertString(
                    va("Got %i %s Rounds", startammo[FIRE_PRIMARY], GetCapitalized(sAmmoType).c_str())
                );
            }

            if (!G_CoopFeedPrint(other->edict - g_entities, 2, va("am_%s", sAmmoType.c_str()), sMessage.c_str(), true)) {
                gi.SendServerCommand(
                    other->edict - g_entities, "print \"" HUD_MESSAGE_YELLOW "%s\n\"", sMessage.c_str()
                );
            }
        }
    }

    if (bLoot) {
        static cvar_t *s_probe = NULL;
        if (!s_probe) {
            s_probe = gi.Cvar_Get("coop_lootProbe", "0", 0);
        }
        if (s_probe->integer) {
            // (the ammo branch posted EV_Remove and has no owner; the new-gun branch is now in the inventory)
            gi.Printf(
                "^~^~^ LOOT picked e=%d gun=%d name=%s asNewGun=%d granted=%d inClip=%d pool_%s=%d\n", other->entnum, entnum,
                item_name.c_str(), bLootNew ? 1 : 0, bLootGrant ? 1 : 0, ammo_in_clip[FIRE_PRIMARY],
                ammo_type[FIRE_PRIMARY].c_str(), sen->AmmoCount(ammo_type[FIRE_PRIMARY])
            );
        }
    }

    Unregister(STRING_PICKUP);
}

/*
====================
HZM coop [user 2026-10-05] USE-TO-LOOT - docs/proposals/use_pickup_2026-10-05/PLAN.md

"When an enemy drops a weapon instead of it auto picking up the ammo or weapon, you get prompted" - the weapon half.
Player::TickCoopLoot (player.cpp) picks the target under the crosshair, times press against hold, and calls the
two actions below; everything here is the dropped gun's side of it.

G_CoopLootActive: coop only. The coop framework sets level.coop_mainScriptLoaded on every coop map and the
multiplayer framework refuses to start where it is set (HZM_CoopJoinSession in player.cpp is the same test), so
this is false on every multiplayer arena - campaign-map arenas included, which run global/ambient.scr in place
of the map script - and in single player. Tested by TYPE, never by value. coop_lootUse 0 = the old touch pickup.
====================
*/
bool G_CoopLootActive(void)
{
    static cvar_t  *s_on = NULL;
    ScriptVariable *pCoop;

    if (!s_on) {
        s_on = gi.Cvar_Get("coop_lootUse", "1", 0);
    }
    if (!s_on->integer || g_gametype->integer == GT_SINGLE_PLAYER || !level.vars) {
        return false;
    }
    pCoop = level.vars->GetVariable("coop_mainScriptLoaded");
    return (pCoop && pCoop->GetType() != VARIABLE_NONE);
}

// "Full" needs the pool to exist: Sentient::MaxAmmoCount is 0 for a type the player has never held, and
// 0 >= 0 would read as full for exactly the player who has none of it.
bool G_CoopLootAmmoFull(Sentient *pSen, const str& sType)
{
    int iMax;

    if (!pSen || !sType.length()) {
        return true;
    }
    iMax = pSen->MaxAmmoCount(sType);
    return (iMax > 0 && pSen->AmmoCount(sType) >= iMax);
}

// A gun the loot tick may offer: flagged at the drop, still lying there (no owner, visible), and made
// triggerable by the script (coop_mod/itemhandler.scr::enableWeapon does that for the gun the enemy held; the
// spare guns off his back stay untriggerable, exactly as they were for touch pickup).
void Weapon::EventCoopUseLoot(Event *ev)
{
    m_bCoopKeepLoot    = true;
    m_bCoopUseLoot     = ammo_clip_size[FIRE_PRIMARY] > 0 && !(weapon_class & WEAPON_CLASS_THROWABLE);
    m_iCoopLootGrantTo = -1;
}

bool Weapon::CoopLootCandidate(void)
{
    return m_bCoopUseLoot && !owner && triggerable && edict && edict->inuse && !hidden()
        && ammo_clip_size[FIRE_PRIMARY] > 0 && ammo_type[FIRE_PRIMARY].length();
}

// The gate. A human player neither walks into a loot gun nor "uses" it through Player::DoUse (which sends
// EV_Use to everything in its 32-unit box): only the tap that TickCoopLoot granted gets through, and only for
// that player. Bots keep touch pickup (decision 6), and so does everything when coop_lootUse is turned off.
void Weapon::CoopLootTrigger(Event *ev)
{
    if (m_bCoopUseLoot && !owner) {
        Entity *other = ev->GetEntity(1);

        if (other && other->isClient() && !G_IsBot(other->edict) && G_CoopLootActive()
            && !(m_iCoopLootGrantTo == other->entnum && level.time - m_fCoopLootGrantTime < 0.05f)) {
            return;
        }
    }
    Trigger::TriggerStuff(ev);
}

// TAKEN ONCE. A tap does not take the gun there and then: Trigger::TriggerStuff POSTS the pickup, so for the rest
// of that server frame the gun still lies there, unowned. Without this a second player whose tap or hold completed
// in the same frame got it too (the gun for one, a magazine of its ammo for the other). While a grant is pending
// the gun belongs to the player it was granted to and nobody else can act on it.
bool Weapon::CoopLootGrantPending(int iExceptEntnum)
{
    return m_iCoopLootGrantTo >= 0 && m_iCoopLootGrantTo != iExceptEntnum && level.time - m_fCoopLootGrantTime < 0.5f;
}

// HOLD (since v1.10.74 usefix; a TAP until then) on a gun the player does not own. Runs the unchanged chain - Trigger::TriggerStuff -> EV_Trigger_Effect ->
// Item::ItemTouch -> Weapon::PickupWeapon, plus the script's `trigger` / `pickup` waittills - so
// coop_mod/itemhandler.scr sees exactly what it sees for a touch pickup and registers the gun in the player's
// coop inventory. trigger_time is cleared first: nothing has been allowed to touch this gun, but a stale
// retrigger delay must not swallow the one press that is.
void Weapon::CoopLootPickup(Sentient *pTaker)
{
    Event *e;

    if (!pTaker || !CoopLootCandidate() || CoopLootGrantPending(pTaker->entnum)) {
        return; // (someone else's tap on this gun is already on its way: it is theirs)
    }
    m_iCoopLootGrantTo   = pTaker->entnum;
    m_fCoopLootGrantTime = level.time;
    trigger_time         = 0;

    e = new Event(EV_Use);
    e->AddListener(pTaker);
    ProcessEvent(e);
}

// TAP (since v1.10.74 usefix; a HOLD until then). "Cycling ammo just lets you take the ammo type and will apply to whatever guns you already have of that
// ammo type ... you should only get one clips worth." One magazine goes into the pool (pooled per type, so every
// owned gun of that type can fire it) and the dropped gun is consumed (decision 1) - the retail rule for touching
// a gun you already carry. Returns the rounds actually gained, or -1 when that pool is already full.
int Weapon::CoopLootTakeAmmo(Sentient *pTaker)
{
    const str& sType = ammo_type[FIRE_PRIMARY];
    int        iBefore, iGot, iGive;
    str        sMessage;

    if (!pTaker || !CoopLootCandidate() || CoopLootGrantPending(pTaker->entnum) || G_CoopLootAmmoFull(pTaker, sType)) {
        return -1;
    }
    // HZM coop [squadgun] a counted gun has only what lies with it, and what is not taken stays with it
    iGive = m_iCoopRounds >= 0 ? Q_min(m_iCoopRounds, ammo_clip_size[FIRE_PRIMARY]) : ammo_clip_size[FIRE_PRIMARY];
    if (iGive <= 0) {
        return -1;
    }
    iBefore = pTaker->AmmoCount(sType);
    pTaker->GiveAmmo(sType, iGive);
    iGot = pTaker->AmmoCount(sType) - iBefore;
    {
        static cvar_t *s_probe = NULL;
        if (!s_probe) {
            s_probe = gi.Cvar_Get("coop_lootProbe", "0", 0);
        }
        if (s_probe->integer) {
            gi.Printf(
                "^~^~^ LOOT ammotake e=%d gun=%d name=%s type=%s clip=%d pool %d -> %d (max %d)\n", pTaker->entnum, entnum,
                item_name.c_str(), sType.c_str(), ammo_clip_size[FIRE_PRIMARY], iBefore, iBefore + iGot,
                pTaker->MaxAmmoCount(sType)
            );
        }
    }

    if (iGot == 1) {
        sMessage = gi.LV_ConvertString(va("Got 1 %s Round", GetCapitalized(sType).c_str()));
    } else {
        sMessage = gi.LV_ConvertString(va("Got %i %s Rounds", iGot, GetCapitalized(sType).c_str()));
    }
    if (!G_CoopFeedPrint(pTaker->edict - g_entities, 2, va("am_%s", sType.c_str()), sMessage.c_str(), true)) {
        gi.SendServerCommand(pTaker->edict - g_entities, "print \"" HUD_MESSAGE_YELLOW "%s\n\"", sMessage.c_str());
    }
    // on the taker, not on this gun: it is removed before the next snapshot and its sound would go with it
    s_hzmPickupSound(pTaker, this, m_sAmmoPickupSound, "coop_snd_pickup_ammo");

    if (m_iCoopRounds >= 0) {
        m_iCoopRounds -= iGot;
        if (m_iCoopRounds > 0) {
            return iGot;
        }
    }

    setSolidType(SOLID_NOT);
    hideModel();
    CancelEventsOfType(EV_Item_DropToFloor);
    CancelEventsOfType(EV_Item_Respawn);
    CancelEventsOfType(EV_FadeOut);
    CancelEventsOfType(EV_Remove);
    CancelEventsOfType(EV_Weapon_FallingAngleAdjust);
    PostEvent(EV_Remove, 0);
    return iGot;
}

//======================
//Weapon::ForceIdle
//======================
void Weapon::ForceIdle(void)
{
    SetWeaponIdleAnim();

    // Force the weapon to the idle animation
    weaponstate = WEAPON_READY;

    // Fixed in OPM
    //  Stop the weapon from charging/cooking
    CancelEventsOfType(EV_OverCooked);
    CancelEventsOfType(EV_OverCooked_Warning);
    charge_fraction = 0;
}

//======================
//Weapon::SetWeaponIdleAnim
//======================
void Weapon::SetWeaponIdleAnim(void)
{
    if (m_bShareClip) {
        if (ammo_clip_size[FIRE_PRIMARY] && !ammo_in_clip[FIRE_PRIMARY]) {
            if (SetWeaponAnim("idle_empty")) {
                return;
            }
        }

        SetWeaponAnim("idle");
    } else {
        if (ammo_clip_size[FIRE_PRIMARY] && !ammo_in_clip[FIRE_PRIMARY]) {
            if (SetWeaponAnim("idle_empty")) {
                return;
            }
        }
    }

    SetWeaponAnim("idle");
}

//======================
//Weapon::SetWeaponIdleAnimEvent
//======================
void Weapon::SetWeaponIdleAnimEvent(Event *ev)
{
    SetWeaponIdleAnim();
}

//======================
//Weapon::SetWeaponAnimEvent
//======================
void Weapon::SetWeaponAnimEvent(Event *ev)
{
    //SetWeaponAnim(ev->GetString(1));
    SetWeaponAnim(ev->GetString(1), EV_Weapon_DoneAnimating);
}

//======================
//Weapon::SetWeaponAnim
//======================
qboolean Weapon::SetWeaponAnim(const char *anim, Event *ev)
{
    int animnum = gi.Anim_NumForName(edict->tiki, anim);

    if (animnum == -1) {
        if (ev) {
            delete ev;
        }

        return qfalse;
    }

    StopAnimating(m_iAnimSlot);
    RestartAnimSlot(m_iAnimSlot);

    int idleanim = gi.Anim_NumForName(edict->tiki, "idle");

    edict->s.frameInfo[m_iAnimSlot].index = idleanim;
    m_iAnimSlot                           = (m_iAnimSlot + 1) % MAX_WEAPON_ANIM_SLOTS;
    edict->s.frameInfo[m_iAnimSlot].index = idleanim;

    if (ev) {
        NewAnim(animnum, ev, m_iAnimSlot);
    } else {
        NewAnim(animnum, m_iAnimSlot);
    }

    SetOnceType(m_iAnimSlot);
    RestartAnimSlot(m_iAnimSlot);

    return qtrue;
}

//======================
//Weapon::SetWeaponAnim
//======================
qboolean Weapon::SetWeaponAnim(const char *anim, Event& ev)
{
    Event *event = new Event(ev);

    return SetWeaponAnim(anim, event);
}

//======================
//Weapon::StopWeaponAnim
//======================
void Weapon::StopWeaponAnim(void)
{
    int animnum;

    RestartAnimSlot(m_iAnimSlot);
    StopAnimating(m_iAnimSlot);

    animnum = gi.Anim_NumForName(edict->tiki, "idle");
    StartAnimSlot(m_iAnimSlot, animnum, 1.f);

    m_iAnimSlot = (m_iAnimSlot + 1) % MAX_WEAPON_ANIM_SLOTS;
}

//======================
//Weapon::DoneRaising
//======================
void Weapon::DoneRaising(Event *ev)
{
    weaponstate = WEAPON_READY;
    ForceIdle();

    if (!owner) {
        PostEvent(EV_Remove, 0);
        return;
    }
}

//======================
//Weapon::ClientFireDone
//======================
void Weapon::ClientFireDone(void)
{
    // This is called when the client's firing animation is done
}

//======================
//Weapon::DoneFiring
//======================
void Weapon::DoneFiring(Event *ev)
{
    // This is called when the weapon's firing animation is done
    ForceIdle();

    // Check to see if the auto_putaway flag is set, and the weapon is out of ammo.  If so, then putaway the
    // weapon.
    if (!HasAmmo(FIRE_PRIMARY) && auto_putaway) {
        PutAway();
    }
}

//======================
//Weapon::FillAmmoClip
//======================
void Weapon::FillAmmoClip(Event *ev)
{
    int amount;
    int amount_used;

    if (!ammo_clip_size[0] || !owner) {
        return;
    }

    if (UnlimitedAmmo(FIRE_PRIMARY)) {
        // reload directly
        ammo_in_clip[FIRE_PRIMARY] = ammo_clip_size[0];
    } else {
        // Calc the amount the clip should get
        amount = ammo_clip_size[FIRE_PRIMARY] - ammo_in_clip[FIRE_PRIMARY];

        // use up the ammo from the player
        amount_used = owner->UseAmmo(ammo_type[FIRE_PRIMARY], amount);

        // Stick it in the clip
        ammo_in_clip[FIRE_PRIMARY] = amount_used + ammo_in_clip[FIRE_PRIMARY];
    }

    owner->AmmoAmountInClipChanged(ammo_type[FIRE_PRIMARY], ammo_in_clip[FIRE_PRIMARY]);

    SetShouldReload(qfalse);
}

//======================
//Weapon::EmptyAmmoClip
//======================
void Weapon::EmptyAmmoClip(Event *ev)
{
    if (!ammo_clip_size[FIRE_PRIMARY]) {
        return;
    }

    if (!owner) {
        return;
    }

    owner->GiveAmmo(ammo_type[FIRE_PRIMARY], ammo_in_clip[FIRE_PRIMARY]);
    ammo_in_clip[FIRE_PRIMARY] = 0;

    SetShouldReload(qtrue);

    owner->AmmoAmountInClipChanged(ammo_type[FIRE_PRIMARY], ammo_in_clip[FIRE_PRIMARY]);
}

//======================
//Weapon::AddToAmmoClip
//======================
void Weapon::AddToAmmoClip(Event *ev)
{
    int amount;
    int amount_used;

    if (!ammo_clip_size[FIRE_PRIMARY] || !owner) {
        return;
    }

    // Calc the amount the clip should get
    amount = ev->GetInteger(1);

    if (amount > ammo_clip_size[FIRE_PRIMARY] - ammo_in_clip[FIRE_PRIMARY]) {
        amount = ammo_clip_size[FIRE_PRIMARY] - ammo_in_clip[FIRE_PRIMARY];
    }

    if (UnlimitedAmmo(FIRE_PRIMARY)) {
        // Stick it in the clip
        ammo_in_clip[FIRE_PRIMARY] = amount + ammo_in_clip[FIRE_PRIMARY];
    } else {
        // use up the ammo from the player
        amount_used = owner->UseAmmo(ammo_type[FIRE_PRIMARY], amount);

        // Stick it in the clip
        ammo_in_clip[FIRE_PRIMARY] = amount_used + ammo_in_clip[FIRE_PRIMARY];
    }

    owner->AmmoAmountInClipChanged(ammo_type[FIRE_PRIMARY], ammo_in_clip[FIRE_PRIMARY]);

    SetShouldReload(qfalse);
}

//======================
//Weapon::SetIdleState
//======================
void Weapon::SetIdleState(int state)
{
    if (!owner) {
        return;
    }

    switch (state) {
    case 0:
    default:
        SetWeaponAnim("idle0");
        break;
    case 1:
        SetWeaponAnim("idle1");
        break;
    case 2:
        SetWeaponAnim("idle2");
        break;
    }
}

//======================
//Weapon::StartReloading
//======================
void Weapon::StartReloading(void)
{
    if (!ammo_clip_size[0] || !owner) {
        return;
    }

    // HZM coop [stress reload 2026-10-25] the row the owner's pick asks for (Player::CoopReloadPick): `reload_s` /
    // `reload_m` when this tik has it, else the plain `reload` - a gun without the sibling rows reloads as ever (a
    // missing row would fill the clip instantly, so the name is tested first).
    const char *szReload = "reload";
    if (owner->isSubclassOf(Player)) {
        int v = static_cast<Player *>(owner.Pointer())->CoopReloadVar();
        if (v > 0) {
            const char *szAlt = (v == 2) ? "reload_m" : "reload_s";
            if (gi.Anim_NumForName(edict->tiki, szAlt) != -1) {
                szReload = szAlt;
            }
        }
    }

    if (SetWeaponAnim(szReload, EV_Weapon_DoneReloading)) {
        weaponstate = WEAPON_RELOADING;
    } else {
        ProcessEvent(EV_Weapon_FillClip);
        ProcessEvent(EV_Weapon_DoneReloading);
    }

    m_fFireSpreadMult[FIRE_PRIMARY] = 0;
}

//======================
//Weapon::DoneReloading
//======================
void Weapon::DoneReloading(Event *ev)
{
    if (owner && owner->isSubclassOf(Player)) {
        static_cast<Player *>(owner.Pointer())->CoopReloadClear(); // HZM coop [stress reload]
    }
    SetShouldReload(qfalse);
    weaponstate = WEAPON_READY;

    // Added in OPM
    //  Set to idle when done reloading
    SetWeaponIdleAnim();
}

//======================
//Weapon::CheckReload
//======================
qboolean Weapon::CheckReload(firemode_t mode)
{
    // Check to see if the weapon needs to be reloaded
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    mode = m_bShareClip ? FIRE_PRIMARY : mode;

    if (putaway) {
        return false;
    }

    if (ammo_in_clip[mode] < ammo_clip_size[mode] && AmmoAvailable(mode)
        && (m_bCanPartialReload || ammo_in_clip[mode] <= 0)) {
        return true;
    }

    return false;
}

//======================
//Weapon::SetShouldReload
//======================
void Weapon::SetShouldReload(qboolean should_reload)
{
    m_bShouldReload = should_reload;
}

//======================
//Weapon::ShouldReload
//======================
qboolean Weapon::ShouldReload(void)
{
    if (m_bShouldReload) {
        return qtrue;
    } else {
        if (ammo_clip_size[FIRE_PRIMARY] && !ammo_in_clip[FIRE_PRIMARY] && AmmoAvailable(FIRE_PRIMARY)) {
            return qtrue;
        }
    }

    return qfalse;
}

//======================
//Weapon::Idle
//======================
void Weapon::Idle(Event *ev)
{
    ForceIdle();
}

//======================
//Weapon::IdleInit
//======================
void Weapon::IdleInit(Event *ev)
{
    for (int i = 7; i >= 0; i--) {
        SetWeaponAnim("idle");
    }

    weaponstate = WEAPON_READY;
}

//======================
//Weapon::GetMaxRange
//======================
float Weapon::GetMaxRange(void)
{
    return maxrange;
}

//======================
//Weapon::GetMinRange
//======================
float Weapon::GetMinRange(void)
{
    return minrange;
}

//======================
//Weapon::SetMaxRangeEvent
//======================
void Weapon::SetMaxRangeEvent(Event *ev)
{
    maxrange = ev->GetFloat(1);
}

//======================
//Weapon::SetMinRangeEvent
//======================
void Weapon::SetMinRangeEvent(Event *ev)
{
    minrange = ev->GetFloat(1);
}

//======================
//Weapon::NotDroppableEvent
//======================
void Weapon::DroppableEvent(Event *ev)
{
    notdroppable = false;
}

void Weapon::NotDroppableEvent(Event *ev)
{
    notdroppable = true;
}

//======================
//Weapon::SetMaxRange
//======================
void Weapon::SetMaxRange(float val)
{
    maxrange = val;
}

//======================
//Weapon::SetMinRange
//======================
void Weapon::SetMinRange(float val)
{
    minrange = val;
}

//======================
//Weapon::WeaponSound
//======================
void Weapon::WeaponSound(Event *ev)
{
    // Broadcasting a sound can be time consuming.  Only do it once in a while on really fast guns.
    if (nextweaponsoundtime > level.time) {
        if (owner) {
            owner->BroadcastAIEvent(AI_EVENT_WEAPON_FIRE);
        } else {
            BroadcastAIEvent(AI_EVENT_WEAPON_FIRE);
        }
        return;
    }

    if (owner) {
        owner->ProcessEvent(*ev);
    } else {
        Item::BroadcastAIEvent(AI_EVENT_WEAPON_FIRE);
    }

    // give us some breathing room
    nextweaponsoundtime = level.time + 0.4;
}

//======================
//Weapon::Removable
//======================
qboolean Weapon::Removable(void)
{
    if (((int)(dmflags->integer) & DF_WEAPONS_STAY) && !(spawnflags & (DROPPED_ITEM | DROPPED_PLAYER_ITEM))) {
        return false;
    } else {
        return true;
    }
}

//======================
//Weapon::Pickupable
//======================
qboolean Weapon::Pickupable(Entity *other)
{
    Sentient *sen;

    if (!other->IsSubclassOfSentient()) {
        return false;
    } else if (!other->isClient()) {
        return false;
    }

    sen = (Sentient *)other;

    // If we have the weapon and weapons stay, then don't pick it up
    if (((int)(dmflags->integer) & DF_WEAPONS_STAY) && !(spawnflags & (DROPPED_ITEM | DROPPED_PLAYER_ITEM))) {
        Weapon *weapon;

        weapon = (Weapon *)sen->FindItem(getName());

        if (weapon) {
            return false;
        }
    }

    return true;
}

//======================
//Weapon::AutoChange
//======================
qboolean Weapon::AutoChange(void)
{
    return true;
}

// HZM coop [squadgun, user 2026-12-22] A machine gun a player took from its dead crew never gains a round by changing hands: the
// stock rules hand out a full magazine (a loot gun), a clip's worth of the pool, or a new gun's startammo. m_iCoopRounds is
// the number that lies on the ground with it; Drop writes it, PickupWeapon gives it out.
void Weapon::EventCoopRounds(Event *ev)
{
    m_iCoopRounds = ev->GetInteger(1);
    if (m_iCoopRounds >= 0) {
        m_bCoopKeepLoot = true;
    }
}

void Weapon::EventCoopGetRounds(Event *ev)
{
    ev->AddInteger(m_iCoopRounds);
}

// HZM coop [squadgun]
void Weapon::EventCoopGetClip(Event *ev)
{
    ev->AddInteger(ammo_in_clip[FIRE_PRIMARY]);
}

//======================
//Weapon::ClipAmmo
//======================
int Weapon::ClipAmmo(firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    mode = m_bShareClip ? FIRE_PRIMARY : mode;

    if (ammo_clip_size[mode]) {
        return ammo_in_clip[mode];
    } else {
        return -1;
    }
}

//======================
//Weapon::SetFireDelay
//======================
void Weapon::SetFireDelay(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    fire_delay[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetDMFireDelay
//======================
void Weapon::SetDMFireDelay(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    fire_delay[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::FireDelay
//======================
float Weapon::FireDelay(firemode_t mode)
{
    // HZM coop [real rof] the real cyclic rate of an automatic (coop_mod/weapon_rof.txt) - primary fire only, never the bash
    if (mode == FIRE_PRIMARY) {
        const coopRof_t *r = CoopRof();
        if (r) {
            return r->delay;
        }
    }
    return fire_delay[mode];
}

//======================
//Weapon::IsDroppable
//======================
qboolean Weapon::IsDroppable(void)
{
    if (notdroppable) {
        return false;
    } else {
        return true;
    }
}

//======================
//Weapon::SetFireType
//======================
void Weapon::SetFireType(Event *ev)
{
    str ftype;

    ftype = ev->GetString(1);

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));

    if (!ftype.icmp("projectile")) {
        firetype[firemodeindex] = FT_PROJECTILE;
    } else if (!ftype.icmp("bullet")) {
        firetype[firemodeindex] = FT_BULLET;
    } else if (!ftype.icmp("fakebullet")) {
        firetype[firemodeindex] = FT_FAKEBULLET;
    } else if (!ftype.icmp("melee")) {
        firetype[firemodeindex] = FT_MELEE;
    } else if (!ftype.icmp("special_projectile")) {
        firetype[firemodeindex] = FT_SPECIAL_PROJECTILE;
    } else if (!ftype.icmp("clickitem")) {
        firetype[firemodeindex] = FT_CLICKITEM;
    } else if (!ftype.icmp("heavy")) {
        firetype[firemodeindex] = FT_HEAVY;
    } else if (!ftype.icmp("landmine")) {
        firetype[firemodeindex] = FT_LANDMINE;
    } else if (!ftype.icmp("defuse")) {
        firetype[firemodeindex] = FT_DEFUSE;
    } else if (!ftype.icmp("none")) {
        firetype[firemodeindex] = FT_NONE;
    } else {
        warning("Weapon::SetFireType", "unknown firetype: %s\n", ftype.c_str());
    }
}

//======================
//Weapon::GetFireType
//======================
firetype_t Weapon::GetFireType(firemode_t mode)
{
    return firetype[mode];
}

firemode_t Weapon::GetFireMode()
{
    return firemodeindex;
}

//======================
//Weapon::SetProjectile
//======================
void Weapon::SetProjectile(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    projectileModel[firemodeindex] = ev->GetString(1);
    CacheResource(projectileModel[firemodeindex].c_str());
}

//======================
//Weapon::SetDMProjectile
//======================
void Weapon::SetDMProjectile(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    projectileModel[firemodeindex] = ev->GetString(1);
    CacheResource(projectileModel[firemodeindex].c_str());
}

//======================
//Weapon::SetBulletDamage
//======================
void Weapon::SetBulletDamage(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletdamage[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetBulletLarge
//======================
void Weapon::SetBulletLarge(Event *ev)
{
    bulletlarge[firemodeindex] = ev->GetInteger(1);
}

//======================
//Weapon::SetBulletLarge
//======================
void Weapon::SetTracerSpeed(Event *ev)
{
    tracerspeed[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetDMBulletDamage
//======================
void Weapon::SetDMBulletDamage(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletdamage[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetBulletKnockback
//======================
void Weapon::SetBulletKnockback(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletknockback[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetDMBulletKnockback
//======================
void Weapon::SetDMBulletKnockback(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletknockback[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetBulletThroughWood
//======================
void Weapon::SetBulletThroughWood(Event *ev)
{
    bulletthroughwood[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetBulletThroughMetal
//======================
void Weapon::SetBulletThroughMetal(Event *ev)
{
    bulletthroughmetal[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetBulletRange
//======================
void Weapon::SetBulletRange(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletrange[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetDMBulletRange
//======================
void Weapon::SetDMBulletRange(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletrange[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetRange
//======================
void Weapon::SetRange(Event *ev)
{
    SetBulletRange(ev);
}

//======================
//Weapon::SetBulletCount
//======================
void Weapon::SetBulletCount(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletcount[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetDMBulletCount
//======================
void Weapon::SetDMBulletCount(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletcount[firemodeindex] = ev->GetFloat(1);
}

//======================
//Weapon::SetBulletSpread
//======================
void Weapon::SetBulletSpread(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletspread[firemodeindex].x = ev->GetFloat(1);
    bulletspread[firemodeindex].y = ev->GetFloat(2);

    if (ev->NumArgs() > 2) {
        bulletspreadmax[firemodeindex].x = ev->GetFloat(3);
        bulletspreadmax[firemodeindex].y = ev->GetFloat(4);
    }
}

//======================
//Weapon::SetDMBulletSpread
//======================
void Weapon::SetDMBulletSpread(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    bulletspread[firemodeindex].x = ev->GetFloat(1);
    bulletspread[firemodeindex].y = ev->GetFloat(2);

    if (ev->NumArgs() > 2) {
        bulletspreadmax[firemodeindex].x = ev->GetFloat(3);
        bulletspreadmax[firemodeindex].y = ev->GetFloat(4);
    }
}

//======================
//Weapon::SetZoomSpreadMult
//======================
void Weapon::SetZoomSpreadMult(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    m_fZoomSpreadMult = ev->GetFloat(1);
}

//======================
//Weapon::SetDMZoomSpreadMult
//======================
void Weapon::SetDMZoomSpreadMult(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    m_fZoomSpreadMult = ev->GetFloat(1);
}

//======================
//Weapon::SetZoomSpreadMult
//======================
void Weapon::SetFireSpreadMult(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    m_fFireSpreadMultAmount[firemodeindex]  = ev->GetFloat(1);
    m_fFireSpreadMultFalloff[firemodeindex] = ev->GetFloat(2);
    m_fFireSpreadMultCap[firemodeindex]     = ev->GetFloat(3);
    m_fFireSpreadMultTimeCap[firemodeindex] = ev->GetFloat(4);
}

//======================
//Weapon::SetDMZoomSpreadMult
//======================
void Weapon::SetDMFireSpreadMult(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    m_fFireSpreadMultAmount[firemodeindex]  = ev->GetFloat(1);
    m_fFireSpreadMultFalloff[firemodeindex] = ev->GetFloat(2);
    m_fFireSpreadMultCap[firemodeindex]     = ev->GetFloat(3);
    m_fFireSpreadMultTimeCap[firemodeindex] = ev->GetFloat(4);
}

//======================
//Weapon::SetTracerFrequency
//======================
void Weapon::SetTracerFrequency(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    tracerfrequency[firemodeindex] = ev->GetInteger(1);
}

//======================
//Weapon::Secondary
//======================
void Weapon::Secondary(Event *ev)
{
    int i;

    Event *altev = new Event(ev->GetToken(1));

    firemodeindex = FIRE_SECONDARY;

    for (i = 2; i <= ev->NumArgs(); i++) {
        altev->AddToken(ev->GetToken(i));
    }

    ProcessEvent(altev);
    firemodeindex = FIRE_PRIMARY;
}

//====================
//Weapon::AutoAim
//====================
void Weapon::AutoAim(Event *ev)
{
    autoaim = true;
}

//====================
//Weapon::Crosshair
//====================
void Weapon::Crosshair(Event *ev)
{
    crosshair = ev->GetBoolean(1);
}

//====================
//Weapon::DMCrosshair
//====================
void Weapon::DMCrosshair(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    crosshair = ev->GetBoolean(1);
}

//====================
//Weapon::MainAttachToTag
//====================
void Weapon::MainAttachToTag(Event *ev)
{
    attachToTag_main = ev->GetString(1);
}

//====================
//Weapon::OffHandAttachToTag
//====================
void Weapon::OffHandAttachToTag(Event *ev)
{
    attachToTag_offhand = ev->GetString(1);
}

//====================
//Weapon::HolsterAttachToTag
//====================
void Weapon::HolsterAttachToTag(Event *ev)
{
    holster_attachToTag = ev->GetString(1);
}

//====================
//Weapon::SetHolsterOffset
//====================
void Weapon::SetHolsterOffset(Event *ev)
{
    holsterOffset = ev->GetVector(1);
}

//====================
//Weapon::SetHolsterAngles
//====================
void Weapon::SetHolsterAngles(Event *ev)
{
    holsterAngles = ev->GetVector(1);
}

//====================
//Weapon::SetHolsterScale
//====================
void Weapon::SetHolsterScale(Event *ev)
{
    holsterScale = ev->GetFloat(1);
}

//====================
//Weapon::SetQuiet
//====================
void Weapon::SetQuiet(Event *ev)
{
    quiet[firemodeindex] = true;
}

//====================
//Weapon::SetLoopFire
//====================
void Weapon::SetLoopFire(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    loopfire[firemodeindex] = true;
}

//======================
//Weapon::SetMeansOfDeath
//======================
void Weapon::SetMeansOfDeath(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    meansofdeath[firemodeindex] = (meansOfDeath_t)MOD_string_to_int(ev->GetString(1));
}

//======================
//Weapon::GetMeansOfDeath
//======================
meansOfDeath_t Weapon::GetMeansOfDeath(firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));

    if ((mode >= 0) && (mode < MAX_FIREMODES)) {
        return meansofdeath[mode];
    } else {
        warning("Weapon::GetMeansOfDeath", "Invalid mode %d\n", mode);
        return MOD_NONE;
    }
}

//======================
//Weapon::SetAimTarget
//======================
void Weapon::SetAimTarget(Entity *ent)
{
    aim_target = ent;
}

//======================
//Weapon::WorldHitSpawn
//======================
void Weapon::WorldHitSpawn(firemode_t mode, Vector origin, Vector angles, float life) {}

//======================
//Weapon::SetWorldHitSpawn
//======================
void Weapon::SetWorldHitSpawn(Event *ev)
{
    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));
    worldhitspawn[firemodeindex] = ev->GetString(1);
}

//======================
//Weapon::MakeNoise
//======================
void Weapon::MakeNoise(Event *ev)
{
    float    radius = 500;
    qboolean force  = false;

    if (ev->NumArgs() > 0) {
        radius = ev->GetFloat(1);
    }

    if (ev->NumArgs() > 1) {
        force = ev->GetBoolean(2);
    }

    if (attached && (next_noise_time <= level.time || force)) {
        BroadcastAIEvent(AI_EVENT_MISC, radius);
        next_noise_time = level.time + 1;
    }
}

//======================
//Weapon::ShowInfo
//======================
void Weapon::ShowInfo(float fDot, float fDist) {}

// HZM coop [sndhooks101 2026-12-04] A BURST'S RELEASE TAIL. The disc missions' guns play the original's fire LOOP
// one loop period per round (eadiscsfx slices it), and the original ends a held burst with "<gun>_END" - the echo and
// mechanism after the trigger lets go (European Assault WpnFire_NPC_MP40_END, _PPSH_END, _MG42_END; the PC_ pair for
// the player). MOHAA has no release event, so the tail is armed by every round and cancelled by the next: it sounds
// one fire interval + one frame after the LAST round (a 1-round "burst" gets its tail too, as on the disc). Keyed by
// this weapon's model: "<model>_reltail" (and "<model>_reltail_pc" for a player shooter, when the map has one), plus
// "<tail>_far" when declared (the disc's far layers keep their own falloff). Positional on the gun; no alias = inert.
void Weapon::CoopArmRelTail(firemode_t mode)
{
    bool bPc;

    if (!G_CoopSndHooks()) {
        return;
    }

    bPc = owner && owner->IsSubclassOfPlayer();
    if (m_iCoopTailKnown != (bPc ? 2 : 1)) {
        str sBase = G_CoopModelBase(this) + "_reltail";

        m_sCoopTail = "";
        if (bPc && G_CoopAliasExists((sBase + "_pc").c_str())) {
            m_sCoopTail = sBase + "_pc";
        } else if (G_CoopAliasExists(sBase.c_str())) {
            m_sCoopTail = sBase;
        }
        m_iCoopTailKnown = bPc ? 2 : 1;
    }
    if (!m_sCoopTail.length()) {
        return;
    }

    // the tail sounds once no round follows within the burst's own cadence: the measured gap since the last round
    // (a round lands on a server frame, so it is often longer than firedelay), else firedelay, plus 2 frames
    float fGap = FireDelay(mode);
    if (m_fCoopTailLast >= 0 && level.time - m_fCoopTailLast < 0.5f && level.time - m_fCoopTailLast > fGap) {
        fGap = level.time - m_fCoopTailLast;
    }
    m_fCoopTailLast = level.time;
    CancelEventsOfType(EV_Weapon_CoopRelTail);
    PostEvent(EV_Weapon_CoopRelTail, fGap + 2 * level.frametime);
}

void Weapon::CoopRelTail(Event *ev)
{
    str sFar;

    if (!m_sCoopTail.length()) {
        return;
    }
    Sound(m_sCoopTail, CHAN_AUTO);
    sFar = m_sCoopTail + "_far";
    if (G_CoopAliasExists(sFar.c_str())) {
        Sound(sFar, CHAN_AUTO);
    }
    if (gi.Cvar_Get("coop_fireDebug", "0", 0)->integer) {
        gi.Printf("^~^~^ RELTAIL %s t=%.3f\n", m_sCoopTail.c_str(), level.time);
    }
}

//======================
//Weapon::FallingAngleAdjust
//======================
void Weapon::FallingAngleAdjust(Event *ev)
{
    Vector  vTmp;
    Vector  vDir;
    trace_t trace;

    if (owner) {
        return;
    }

    if (groundentity && (groundentity->entity == world || groundentity->r.bmodel)) {
        Vector vEnd = origin - Vector(0, 0, 128);

        trace = G_Trace(
            origin, vec_zero, vec_zero, vEnd, last_owner, edict->clipmask, qfalse, "Weapon::FallingAngleAdjust"
        );

        if (trace.fraction < 1.0f) {
            Vector vAng = Vector(0, angles[1], 0);
            Vector vCross;

            /*vAng.AngleVectorsLeft( &vDir );

			CrossProduct( vAng, vDir, vCross );
			CrossProduct( vDir, vCross, vAng );
			vAng = vAng.toAngles();*/

            if (angles[2] <= 0.0f) {
                vAng[2] = anglemod(vAng[2] - 90.0f);
            } else {
                vAng[2] = anglemod(vAng[2] + 90.0f);
            }

            setAngles(vAng);
        }

        // HZM coop [sndhooks101 2026-12-04] a disc mission's dropped-weapon landing (European Assault ProjType_Weapon
        // + _Snow / _Concrete / _DirtDry): coop_weapland_<surface>, then its class, when the map declares them
        if (!G_CoopSurfSound(
                this,
                "coop_weapland",
                trace.fraction < 1.0f ? trace.surfaceFlags : 0,
                (gi.pointcontents(origin, 0) & MASK_WATER) != 0,
                NULL
            )
            && weapon_class >= 0) {
            Sound(G_WeaponClassNumToName(weapon_class) + "_drop");
        }

        return;
    }

    // HZM 07-20 (bug-923): ported upstream PR #796 (openmoh/openmohaa commit c2519c86, fixes
    // upstream issue #323 "dropped weapon rotating in the air"). The old branches had no clamps
    // at their convergence targets, so the settle-flat rotation overshot, anglemod-wrapped,
    // flipped branch, and oscillated forever - the endless mid-air spin on weapons dropped by
    // dying AI/players that never acquire a world groundentity (e.g. resting on solid landmine
    // trigger boxes in the e1l2 minefield).
    angles[0] = anglemod(angles[0]);
    if (angles[0] > 180) {
        angles[0] -= 180;
    }

    if (fabs(angles[0]) >= 90) {
        if (angles[0] > 0) {
            angles[0] += level.frametime * 160;
            if (angles[0] > 180) {
                angles[0] = 180;
            }
        } else {
            angles[0] -= level.frametime * 160;
            if (angles[0] < -180) {
                angles[0] = 180;
            }
        }
    } else {
        if (angles[0] > 0.0f) {
            angles[0] -= level.frametime * 160;
            if (angles[0] < 0) {
                angles[0] = 0;
            }
        } else {
            angles[0] += level.frametime * 160;
            if (angles[0] > 0) {
                angles[0] = 0;
            }
        }
    }

    angles[2] = anglemod(angles[2]);
    if (angles[2] > 180) {
        angles[2] -= 180;
    }

    if (angles[2] < 0) {
        if (angles[2] > -90) {
            angles[2] -= level.frametime * 160;
            if (angles[2] < -90) {
                angles[2] = -90;
            }
        } else {
            angles[2] += level.frametime * 160;
            if (angles[2] > -90) {
                angles[2] = -90;
            }
        }
    } else {
        if (angles[2] > 90.0f) {
            angles[2] -= level.frametime * 160;
            if (angles[2] < 90) {
                angles[2] = 90;
            }
        } else {
            angles[2] += level.frametime * 160;
            if (angles[2] > 90) {
                angles[2] = 90;
            }
        }
    }

    angles[0] = anglemod(angles[0]);
    angles[2] = anglemod(angles[2]);
    setAngles(angles);
    PostEvent(EV_Weapon_FallingAngleAdjust, level.frametime);
}

//======================
//Weapon::GetUseCrosshair
//======================
qboolean Weapon::GetUseCrosshair() const
{
    if (g_protocol < protocol_e::PROTOCOL_MOHTA_MIN) {
        // Always show the crosshair in 1.11 and below
        return qtrue;
    }

    if (m_fMaxFireMovement >= 1.f) {
        return crosshair;
    }

    if (!owner || (owner->velocity.lengthXY() / sv_runspeed->value) <= (m_fMaxFireMovement * m_fMovementSpeed)) {
        return crosshair;
    }

    return qfalse;
}

//======================
//Weapon::SetAIRange
//======================
void Weapon::SetAIRange(Event *ev)
{
    str s = ev->GetString(1);

    if (!s.icmp("short")) {
        mAIRange = RANGE_SHORT;
    } else if (!s.icmp("medium")) {
        mAIRange = RANGE_MEDIUM;
    } else if (!s.icmp("long")) {
        mAIRange = RANGE_LONG;
    } else if (!s.icmp("sniper")) {
        mAIRange = RANGE_SNIPER;
    } else {
        warning("Weapon::SetAIRange", "unknown range: %s.  Should be short, medium, long, or sniper\n", s.c_str());
    }
}

//======================
//Weapon::SetViewKick
//======================
void Weapon::SetViewKick(Event *ev)
{
    float pitchmin, pitchmax;
    float yawmin, yawmax;

    assert((firemodeindex >= 0) && (firemodeindex < MAX_FIREMODES));

    pitchmin = ev->GetFloat(1);
    pitchmax = ev->GetFloat(2);

    if (pitchmin <= pitchmax) {
        viewkickmin[firemodeindex][0] = pitchmin;
        viewkickmax[firemodeindex][0] = pitchmax;
    } else {
        viewkickmin[firemodeindex][0] = pitchmax;
        viewkickmax[firemodeindex][0] = pitchmin;
    }

    if (ev->NumArgs() > 2) {
        yawmin = ev->GetFloat(3);
        yawmax = ev->GetFloat(4);

        if (pitchmin <= pitchmax) {
            viewkickmin[firemodeindex][1] = yawmin;
            viewkickmax[firemodeindex][1] = yawmax;
        } else {
            viewkickmin[firemodeindex][1] = yawmax;
            viewkickmax[firemodeindex][1] = yawmin;
        }
    }
}

//======================
//Weapon::SetMovementSpeed
//======================
void Weapon::SetMovementSpeed(Event *ev)
{
    if (g_protocol <= protocol_e::PROTOCOL_MOH && g_gametype->integer != GT_SINGLE_PLAYER) {
        return;
    }

    m_fMovementSpeed = ev->GetFloat(1);
}

//======================
//Weapon::SetDMMovementSpeed
//======================
void Weapon::SetDMMovementSpeed(Event *ev)
{
    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        return;
    }

    m_fMovementSpeed = ev->GetFloat(1);
}

//======================
//Weapon::SetMaxFireMovement
//======================
void Weapon::SetMaxFireMovement(Event *ev)
{
    m_fMaxFireMovement = ev->GetFloat(1);
    if (m_fMaxFireMovement > 1.0) {
        // Cap at 1.0
        m_fMaxFireMovement = 1.0;
    }
}

//======================
//Weapon::SetZoomMovement
//======================
void Weapon::SetZoomMovement(Event *ev)
{
    m_fZoomMovement = ev->GetFloat(1);
    if (m_fZoomMovement > 1.0) {
        // Cap at 1.0
        m_fZoomMovement = 1.0;
    }
}

//======================
//Weapon::EventAmmoPickupSound
//======================
void Weapon::EventAmmoPickupSound(Event *ev)
{
    m_sAmmoPickupSound = ev->GetString(1);
}

//======================
//Weapon::EventNoAmmoSound
//======================
void Weapon::EventNoAmmoSound(Event *ev)
{
    m_NoAmmoSound = ev->GetString(1);
}

//======================
//Weapon::EventMaxMovementSound
//======================
void Weapon::EventMaxMovementSound(Event *ev)
{
    m_sMaxMovementSound = ev->GetString(1);
}

//======================
//Weapon::SetNumFireAnims
//======================
void Weapon::SetNumFireAnims(Event *ev)
{
    m_iNumFireAnims = ev->GetInteger(1);
}

//======================
//Weapon::SetWeaponSubtype
//======================
void Weapon::SetWeaponSubtype(Event *ev)
{
    m_iWeaponSubtype = ev->GetInteger(1);
}

//======================
//Weapon::SetCookTime
//======================
void Weapon::SetCookTime(Event *ev)
{
    m_fCookTime = ev->GetFloat(1);
}

//======================
//Weapon::SetCurrentFireAnim
//======================
void Weapon::SetCurrentFireAnim(Event *ev)
{
    m_iCurrentFireAnim = ev->GetInteger(1);
}

//======================
//Weapon::SetSecondaryAmmoInHud
//======================
void Weapon::SetSecondaryAmmoInHud(Event *ev)
{
    m_bSecondaryAmmoInHud = qtrue;
}

//======================
//Weapon::SetRank
//======================
void Weapon::SetRank(int order, int rank)
{
    this->order = order;
    this->rank  = rank;
}

//======================
//Weapon::GetRank
//======================
int Weapon::GetRank(void)
{
    return rank;
}

//======================
//Weapon::GetOrder
//======================
int Weapon::GetOrder(void)
{
    return order;
}

//======================
//Weapon::GetWeaponClass
//======================
int Weapon::GetWeaponClass(void) const
{
    return weapon_class;
}

//======================
//Weapon::GetWeaponGroup
//======================
const_str Weapon::GetWeaponGroup(void) const
{
    return m_csWeaponGroup;
};

//======================
//Weapon::SetItemSlot
//======================
void Weapon::SetItemSlot(int slot)
{
    weapon_class &= ~WEAPON_CLASS_ITEM_SLOT_BITS;
    weapon_class |= slot & WEAPON_CLASS_ITEM_SLOT_BITS;
}

//======================
//Weapon::GetPutaway
//======================
qboolean Weapon::GetPutaway(void)
{
    return putaway;
}

//======================
//Weapon::SetPutAway
//======================
void Weapon::SetPutAway(qboolean p)
{
    putaway = p;
}

//======================
//Weapon::GetState
//======================
weaponstate_t Weapon::GetState(void)
{
    return weaponstate;
}

//======================
//Weapon::SpecialFireProjectile
//======================
void Weapon::SpecialFireProjectile(
    Vector pos, Vector forward, Vector right, Vector up, Entity *owner, str projectileModel, float charge_fraction
)
{
    // Does nothing
}

//======================
//Weapon::GetCurrentAttachToTag
//======================
str Weapon::GetCurrentAttachToTag(void)
{
    return current_attachToTag;
}

//======================
//Weapon::SetCurrentAttachToTag
//======================
void Weapon::SetCurrentAttachToTag(str s)
{
    current_attachToTag = s;
}

//======================
//Weapon::GetHolsterTag
//======================
str Weapon::GetHolsterTag(void)
{
    return holster_attachToTag;
}

//======================
//Weapon::GetUseNoAmmo
//======================
qboolean Weapon::GetUseNoAmmo(void)
{
    return use_no_ammo;
}

//====================
//Weapon::GetZoom
//====================
int Weapon::GetZoom(void)
{
    return m_iZoom;
}

//====================
//Weapon::GetAutoZoom
//====================
qboolean Weapon::GetAutoZoom(void)
{
    return m_bAutoZoom;
}

//======================
//Weapon::GetMovementSpeed
//======================
float Weapon::GetMovementSpeed() const
{
    return m_fMovementSpeed;
}

//======================
//Weapon::IsCarryableTurret
//======================
bool Weapon::IsCarryableTurret() const
{
    return false;
}

//======================
//Weapon::GetStartAmmo
//======================
int Weapon::GetStartAmmo(firemode_t mode)
{
    assert((mode >= 0) && (mode < MAX_FIREMODES));
    return startammo[mode];
}

//======================
//Weapon::IsSemiAuto
//======================
qboolean Weapon::IsSemiAuto(void)
{
    return m_bSemiAuto;
}

//======================
//Weapon::ForceState
//======================
void Weapon::ForceState(weaponstate_t state)
{
    weaponstate = state;
}

//======================
//Weapon::MuzzleClear
//======================
qboolean Weapon::MuzzleClear(void)
{
    return qtrue;
}

//======================
//Weapon::GetBulletRange
//======================
float Weapon::GetBulletRange(firemode_t mode)
{
    return bulletrange[mode];
}

//======================
//Weapon::GetSpreadFactor
//======================
float Weapon::GetSpreadFactor(firemode_t mode)
{
    float fSpreadFactor;

    if (owner && owner->client) {
        Player *player = (Player *)owner.Pointer();

        fSpreadFactor = player->velocity.length() / sv_runspeed->integer;

        if (fSpreadFactor > 1.0f) {
            fSpreadFactor = 1.0f;
        }
    } else {
        fSpreadFactor = 0.5f;
    }

    return fSpreadFactor;
}

//======================
//Weapon::GetChargeFraction
//======================
float Weapon::GetChargeFraction(void) const
{
    return charge_fraction;
}

//======================
//Weapon::GetCurrentFireSpreadMult
//======================
float Weapon::GetCurrentFireSpreadMult(firemode_t mode) const
{
    const float fTime = level.time - m_fFireSpreadMultTime[mode];

    if (m_fFireSpreadMultAmount[mode] != 0.0f) {
        if (fTime > m_fFireSpreadMultTimeCap[mode]) {
            return 0;
        }

        const float fDecay = fTime * m_fFireSpreadMultFalloff[mode];
        if (m_fFireSpreadMult[mode] <= 0.0f) {
            if (m_fFireSpreadMult[mode] > 0) {
                return 0;
            }

            return m_fFireSpreadMult[mode] - fDecay;
        } else {
            if (m_fFireSpreadMult[mode] < 0.0f) {
                return 0;
            }

            return m_fFireSpreadMult[mode] - fDecay;
        }
    }

    if (fTime >= m_fFireSpreadMultTimeCap[mode]) {
        return 0;
    }

    return m_fFireSpreadMult[mode];
}

//======================
//Weapon::GetCurrentFireSpreadMultTime
//======================
float Weapon::GetCurrentFireSpreadMultTime(firemode_t mode) const
{
    return m_fFireSpreadMultTime[mode];
}

//======================
//Weapon::GetFireSpreadMultAmount
//======================
float Weapon::GetFireSpreadMultAmount(firemode_t mode) const
{
    return m_fFireSpreadMultAmount[mode];
}

//======================
//Weapon::GetFireSpreadMultFalloff
//======================
float Weapon::GetFireSpreadMultFalloff(firemode_t mode) const
{
    return m_fFireSpreadMultFalloff[mode];
}

//======================
//Weapon::GetFireSpreadMultCap
//======================
float Weapon::GetFireSpreadMultCap(firemode_t mode) const
{
    return m_fFireSpreadMultCap[mode];
}

//======================
//Weapon::GetFireSpreadMultTimecap
//======================
float Weapon::GetFireSpreadMultTimeCap(firemode_t mode) const
{
    return m_fFireSpreadMultTimeCap[mode];
}

//======================
//Weapon::GetScriptOwner
//======================
Listener *Weapon::GetScriptOwner(void)
{
    return owner;
}

//======================
//Weapon::DoneAnimating
//======================
void Weapon::DoneAnimating(Event *ev)
{
    // Added in OPM
    //  Set to idle when done reloading
    SetWeaponIdleAnim();
}

//======================
//Weapon::GetMaxFireMovementMult
//======================
void Weapon::EventGetPutaway(Event *ev)
{
    // Added in OPM
    //  Set to idle when done reloading
    ev->AddInteger(GetPutaway());
}

//======================
//Weapon::GetMaxFireMovementMult
//======================
float Weapon::GetMaxFireMovementMult() const
{
    return m_fMaxFireMovement * m_fMovementSpeed;
}

//======================
//Weapon::GetMaxFireMovementMult
//======================
float Weapon::GetZoomMovement() const
{
    return m_fZoomMovement * m_fMovementSpeed;
}

//======================
//Weapon::GetMaxFireMovement
//======================
float Weapon::GetMaxFireMovement() const
{
    return m_fMaxFireMovement;
}
