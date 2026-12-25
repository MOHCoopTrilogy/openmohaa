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

// weaputils.cpp: General Weapon Utility Functions

#include "g_phys.h"
#include "g_spawn.h"
#include "weaputils.h"
#include "specialfx.h"
#include "sentient.h"
#include "actor.h"
#include "decals.h"
#include "weapon.h"
#include "player.h"
#include "VehicleCollisionEntity.h"
#include "weapturret.h"
#include "vehicleturret.h"
#include "earthquake.h"
#include "trigger.h"
#include "debuglines.h"
#include "smokegrenade.h"
#include "scriptmaster.h"

#include <chrono> // HZM coop [shrapnel] coop_shrapnelDbg burst cost
extern int    g_iCoopBlastCtx;     // HZM coop [dismember C1] sentient.cpp: the blast in progress
extern vec3_t g_vCoopBlastOrigin;

constexpr unsigned long MAX_TRAVEL_DIST = 16216;

static void FlashPlayers(Vector org, float r, float g, float b, float a, float rad, float time, int type);

// HZM coop [shrapnel] see CoopShrapnelBurst (defined next to RadiusDamage)
static bool g_bHzmShrapnelRepeat = false;
static void CoopShrapnelBurst(
    const Vector& origin, Entity *inflictor, Entity *attacker, float damage, Entity *ignore, int mod, float radius,
    bool hurtOwnerOnly
);

qboolean MeleeAttack(
    Vector               pos,
    Vector               end,
    float                damage,
    Entity              *attacker,
    meansOfDeath_t       means_of_death,
    float                attack_width,
    float                attack_min_height,
    float                attack_max_height,
    float                knockback,
    qboolean             hit_dead,
    Container<Entity *> *victimlist
)
{
    trace_t             trace;
    Entity             *victim;
    Vector              dir;
    float               world_dist;
    Vector              new_pos;
    Entity             *skip_ent;
    qboolean            hit_something = false;
    Vector              mins;
    Vector              maxs;
    Container<Entity *> potential_victimlist;
    int                 i;
    int                 num_traces;
    Vector              start;

    // See how far the world is away

    dir        = end - pos;
    world_dist = dir.length();

    new_pos = pos;

    skip_ent = attacker;

    num_traces = 0;

    while (new_pos != end) {
        trace = G_Trace(pos, vec_zero, vec_zero, end, skip_ent, MASK_SOLID, false, "MeleeAttack - World test");

        num_traces++;

        if (trace.fraction < 1) {
            if ((trace.entityNum == ENTITYNUM_WORLD)
                || (trace.ent && trace.ent->entity && !trace.ent->entity->takedamage)) {
                dir        = trace.endpos - pos;
                world_dist = dir.length();
                break;
            } else {
                // Make sure we don't go backwards any in our trace
                if (Vector(new_pos - pos).length() + 0.001 >= Vector(trace.endpos - pos).length()) {
                    break;
                }

                if (num_traces > 10) {
                    // We have done too many traces, stop here
                    dir        = trace.endpos - pos;
                    world_dist = dir.length();
                    break;
                }

                new_pos = trace.endpos;

                if (trace.ent) {
                    skip_ent = trace.ent->entity;
                }
            }
        } else {
            break;
        }
    }

    // Find things hit

    dir = end - pos;
    dir.normalize();
    end = pos + (dir * world_dist);

    start   = pos - dir * (attack_width * 1.2f);
    start.z = pos.z - dir.z * (end.z - start.z);

    victim = NULL;

    mins = Vector(-attack_width, -attack_width, attack_min_height);
    maxs = Vector(attack_width, attack_width, attack_max_height);

    G_TraceEntities(pos, mins, maxs, end, &potential_victimlist, MASK_MELEE);

    /*int previous_contents = attacker->edict->r.contents;
    attacker->edict->r.contents = 0;
    trace = G_Trace( pos, mins, maxs, end, ( ( Sentient * )attacker )->GetActiveWeapon( WEAPON_MAIN ), MASK_MELEE, false, "MeleeAttack" );

    if( trace.ent && trace.ent->entity )
    {
        gi.Printf( "HIT\n" );
        potential_victimlist.AddObject( trace.ent->entity );
    }

    attacker->edict->r.contents = previous_contents;*/

    for (i = 1; i <= potential_victimlist.NumObjects(); i++) {
        victim = potential_victimlist.ObjectAt(i);

        if (victim && victim->takedamage && victim != attacker) {
            dir = end - pos;
            dir.normalize();

            if (dir == vec_zero) {
                dir = victim->centroid - pos;
                dir.normalize();
            }

            if (victim->IsSubclassOfSentient() && !victim->IsDead()) {
                hit_something = true;
            }

            if (victim->health > 0 || hit_dead) {
                if (victimlist && victim->IsSubclassOfSentient() && !victim->IsDead()) {
                    victimlist->AddObject(victim);
                }

                victim->Damage(attacker, attacker, damage, pos, dir, vec_zero, knockback, 0, means_of_death);

                if (!(victim->edict->r.contents & CONTENTS_CLAYPIDGEON)) {
                    victim->Sound("pistol_hit");
                }
            }
        }
    }

    return hit_something;
}

#define DEFAULT_SWORD_DAMAGE    10
#define DEFAULT_SWORD_KNOCKBACK 50

Event EV_Projectile_Speed
(
    "speed",
    EV_DEFAULT,
    "f",
    "projectileSpeed",
    "set the speed of the projectile",
    EV_NORMAL
);
Event EV_Projectile_MinSpeed
(
    "minspeed",
    EV_DEFAULT,
    "f",
    "minspeed",
    "set the minimum speed of the projectile (this is for charge up weapons)",
    EV_NORMAL
);
Event EV_Projectile_ChargeSpeed
(
    "chargespeed",
    EV_DEFAULT,
    NULL,
    NULL,
    "set the projectile's speed to be determined by the charge time",
    EV_NORMAL
);
Event EV_Projectile_Damage
(
    "hitdamage",
    EV_DEFAULT,
    "f",
    "projectileHitDamage",
    "set the damage a projectile does when it hits something",
    EV_NORMAL
);
Event EV_Projectile_Life
(
    "life",
    EV_DEFAULT,
    "f",
    "projectileLife",
    "set the life of the projectile",
    EV_NORMAL
);
Event EV_Projectile_DMLife
(
    "dmlife",
    EV_DEFAULT,
    "f",
    "projectileLife",
    "set the life of the projectile in DM",
    EV_NORMAL
);
Event EV_Projectile_MinLife
(
    "minlife",
    EV_DEFAULT,
    "f",
    "minProjectileLife",
    "set the minimum life of the projectile (this is for charge up weapons)",
    EV_NORMAL
);
Event EV_Projectile_ChargeLife
(
    "chargelife",
    EV_DEFAULT,
    NULL,
    NULL,
    "set the projectile's life to be determined by the charge time",
    EV_NORMAL
);
// Added in 2.0
Event EV_Projectile_SetFuse
(
    "fuse",
    EV_DEFAULT,
    "i",
    "fuse",
    "set the projectile's life to be determined by the charge time",
    EV_NORMAL
);
Event EV_Projectile_Knockback
(
    "knockback",
    EV_DEFAULT,
    "f",
    "projectileKnockback",
    "set the knockback of the projectile when it hits something",
    EV_NORMAL
);
Event EV_Projectile_DLight
(
    "dlight",
    EV_DEFAULT,
    "ffff",
    "red green blue intensity",
    "set the color and intensity of the dynamic light on the projectile",
    EV_NORMAL
);
Event EV_Projectile_Avelocity
(
    "avelocity",
    EV_DEFAULT,
    "SFSFSF",
    "[random|crandom] yaw [random|crandom] pitch [random|crandom] roll",
    "set the angular velocity of the projectile",
    EV_NORMAL
);
Event EV_Projectile_MeansOfDeath
(
    "meansofdeath",
    EV_DEFAULT,
    "s",
    "meansOfDeath",
    "set the meansOfDeath of the projectile",
    EV_NORMAL
);
Event EV_Projectile_BeamCommand
(
    "beam",
    EV_DEFAULT,
    "sSSSSSS",
    "command arg1 arg2 arg3 arg4 arg5 arg6",
    "send a command to the beam of this projectile",
    EV_NORMAL
);
Event EV_Projectile_UpdateBeam
(
    "updatebeam",
    EV_DEFAULT,
    NULL,
    NULL,
    "Update the attached beam",
    EV_NORMAL
);
Event EV_Projectile_BounceTouch
(
    "bouncetouch",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile bounce when it hits a non-damageable solid",
    EV_NORMAL
);
Event EV_Projectile_BounceSound
(
    "bouncesound",
    EV_DEFAULT,
    NULL,
    NULL,
    "Set the name of the sound that is played when the projectile bounces",
    EV_NORMAL
);
Event EV_Projectile_BounceSound_Metal
(
    "bouncesound_metal",
    EV_DEFAULT,
    NULL,
    NULL,
    "Set the name of the sound that is played when the projectile bounces off metal",
    EV_NORMAL
);
Event EV_Projectile_BounceSound_Hard
(
    "bouncesound_hard",
    EV_DEFAULT,
    NULL,
    NULL,
    "Set the name of the sound that is played when the projectile bounces off hard surfaces",
    EV_NORMAL
);
Event EV_Projectile_BounceSound_Water
(
    "bouncesound_water",
    EV_DEFAULT,
    NULL,
    NULL,
    "Set the name of the sound that is played when the projectile bounces off water",
    EV_NORMAL
);
Event EV_Projectile_Explode
(
    "explode",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile explode",
    EV_NORMAL
);
Event EV_Projectile_ImpactMarkShader
(
    "impactmarkshader",
    EV_DEFAULT,
    "s",
    "shader",
    "Set the impact mark of the shader",
    EV_NORMAL
);
Event EV_Projectile_ImpactMarkRadius
(
    "impactmarkradius",
    EV_DEFAULT,
    "f",
    "radius",
    "Set the radius of the impact mark",
    EV_NORMAL
);
Event EV_Projectile_ImpactMarkOrientation
(
    "impactmarkorientation",
    EV_DEFAULT,
    "f",
    "degrees",
    "Set the orientation of the impact mark",
    EV_NORMAL
);
Event EV_Projectile_SetExplosionModel
(
    "explosionmodel",
    EV_DEFAULT,
    "s",
    "modelname",
    "Set the modelname of the explosion to be spawned",
    EV_NORMAL
);
Event EV_Projectile_SetAddVelocity
(
    "addvelocity",
    EV_DEFAULT,
    "fff",
    "velocity_x velocity_y velocity_z",
    "Set a velocity to be added to the projectile when it is created",
    EV_NORMAL
);
Event EV_Projectile_AddOwnerVelocity
(
    "addownervelocity",
    EV_DEFAULT,
    "b",
    "bool",
    "Set whether or not the owner's velocity is added to the projectile's velocity",
    EV_NORMAL
);
Event EV_Projectile_HeatSeek
(
    "heatseek",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile heat seek",
    EV_NORMAL
);
Event EV_Projectile_Drunk
(
    "drunk",
    EV_DEFAULT,
    "ff",
    "amount rate",
    "Make the projectile drunk",
    EV_NORMAL
);
Event EV_Projectile_Prethink
(
    "prethink",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile think to update it's velocity",
    EV_NORMAL
);
Event EV_Projectile_SetCanHitOwner
(
    "canhitowner",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile be able to hit its owner",
    EV_NORMAL
);
Event EV_Projectile_ClearOwner
(
    "clearowner",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile be able to hit its owner now",
    EV_NORMAL
);
Event EV_Projectile_RemoveWhenStopped
(
    "removewhenstopped",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile get removed when it stops",
    EV_NORMAL
);
Event EV_Projectile_ExplodeOnTouch
(
    "explodeontouch",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile explode when it touches something damagable",
    EV_NORMAL
);
Event EV_Projectile_NoTouchDamage
(
    "notouchdamage",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the projectile not blow up or deal damage when it touches a damagable object",
    EV_NORMAL
);
Event EV_Projectile_SetSmashThroughGlass(
    "smashthroughglass",
    EV_DEFAULT,
    "i",
    "speed",
    "Makes the projectile smash through windows & other damageble glass objects when going above a set speed",
    EV_NORMAL
);
Event EV_Projectile_SmashThroughGlass
(
    "_smashthroughglass",
    EV_DEFAULT,
    NULL,
    NULL,
    "Think function for smashing through glass",
    EV_NORMAL
);
// Added in 2.0
Event EV_Projectile_ArcToTarget
(
    "arctotarget",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile follow a normal arc on its way to its target",
    EV_NORMAL
);
// Added in 2.0
Event EV_Projectile_BecomeBomb
(
    "becomebomb",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile into a bomb",
    EV_NORMAL
);
// Added in 2.30
Event EV_Projectile_DieInWater
(
    "dieinwater",
    EV_DEFAULT,
    NULL,
    NULL,
    "Make the projectile die when gets wet",
    EV_NORMAL
);

CLASS_DECLARATION(Animate, Projectile, NULL) {
    {&EV_Touch,                            &Projectile::Touch                   },
    {&EV_Projectile_Speed,                 &Projectile::SetSpeed                },
    {&EV_Projectile_MinSpeed,              &Projectile::SetMinSpeed             },
    {&EV_Projectile_ChargeSpeed,           &Projectile::SetChargeSpeed          },
    {&EV_Projectile_Damage,                &Projectile::SetDamage               },
    {&EV_Projectile_Life,                  &Projectile::SetLife                 },
    {&EV_Projectile_DMLife,                &Projectile::SetDMLife               },
    {&EV_Projectile_MinLife,               &Projectile::SetMinLife              },
    {&EV_Projectile_ChargeLife,            &Projectile::SetChargeLife           },
    {&EV_Projectile_SetFuse,               &Projectile::SetFuse                 },
    {&EV_Projectile_Knockback,             &Projectile::SetKnockback            },
    {&EV_Projectile_DLight,                &Projectile::SetDLight               },
    {&EV_Projectile_Avelocity,             &Projectile::SetAvelocity            },
    {&EV_Projectile_MeansOfDeath,          &Projectile::SetMeansOfDeath         },
    {&EV_Projectile_BounceTouch,           &Projectile::SetBounceTouch          },
    {&EV_Projectile_BounceSound,           &Projectile::SetBounceSound          },
    {&EV_Projectile_BounceSound_Metal,     &Projectile::SetBounceSoundMetal     },
    {&EV_Projectile_BounceSound_Hard,      &Projectile::SetBounceSoundHard      },
    {&EV_Projectile_BounceSound_Water,     &Projectile::SetBounceSoundWater     },
    {&EV_Projectile_BeamCommand,           &Projectile::BeamCommand             },
    {&EV_Projectile_UpdateBeam,            &Projectile::UpdateBeam              },
    {&EV_Projectile_Explode,               &Projectile::Explode                 },
    {&EV_Projectile_ImpactMarkShader,      &Projectile::SetImpactMarkShader     },
    {&EV_Projectile_ImpactMarkRadius,      &Projectile::SetImpactMarkRadius     },
    {&EV_Projectile_ImpactMarkOrientation, &Projectile::SetImpactMarkOrientation},
    {&EV_Projectile_SetExplosionModel,     &Projectile::SetExplosionModel       },
    {&EV_Projectile_SetAddVelocity,        &Projectile::SetAddVelocity          },
    {&EV_Projectile_AddOwnerVelocity,      &Projectile::AddOwnerVelocity        },
    {&EV_Projectile_HeatSeek,              &Projectile::HeatSeek                },
    {&EV_Projectile_Drunk,                 &Projectile::Drunk                   },
    {&EV_Projectile_Prethink,              &Projectile::Prethink                },
    {&EV_Projectile_SetCanHitOwner,        &Projectile::SetCanHitOwner          },
    {&EV_Projectile_ClearOwner,            &Projectile::ClearOwner              },
    {&EV_Projectile_RemoveWhenStopped,     &Projectile::RemoveWhenStopped       },
    {&EV_Projectile_ExplodeOnTouch,        &Projectile::ExplodeOnTouch          },
    {&EV_Projectile_NoTouchDamage,         &Projectile::SetNoTouchDamage        },
    {&EV_Projectile_SetSmashThroughGlass,  &Projectile::SetSmashThroughGlass    },
    {&EV_Projectile_SmashThroughGlass,     &Projectile::SmashThroughGlassThink  },
    {&EV_Projectile_BecomeBomb,            &Projectile::BecomeBomb              },
    {&EV_Killed,                           &Projectile::Explode                 },
    {&EV_Stop,                             &Projectile::Stopped                 },
    {&EV_Projectile_ArcToTarget,           &Projectile::ArcToTarget             },
    {&EV_Projectile_DieInWater,            &Projectile::DieInWater              },
    {NULL,                                 NULL                                 }
};

Projectile::Projectile()
{
    entflags |= ECF_PROJECTILE;

    m_fCoopKickOk = 0; // HZM coop: grenade kick gate
    m_fExplodeAt  = 0; // HZM bot telemetry - before the savegame return: not archived
    m_iBotNadeId  = 0;

    if (LoadingSavegame) {
        // Archive function will setup all necessary data
        return;
    }

    minlife              = 0;
    m_beam               = NULL;
    speed                = 0;
    minspeed             = 0;
    damage               = 0;
    life                 = 5;
    dmlife               = 0;
    knockback            = 0;
    dlight_radius        = 0;
    dlight_color         = Vector(1, 1, 1);
    avelocity            = Vector(0, 0, 0);
    mins                 = Vector(-1, -1, -1);
    maxs                 = Vector(1, 1, 1);
    meansofdeath         = MOD_NONE;
    projFlags            = 0;
    fLastBounceTime      = 0;
    gravity              = 0;
    impactmarkradius     = 10;
    charge_fraction      = 1.0;
    target               = NULL;
    addownervelocity     = false;
    fDrunk               = 0;
    fDrunkRate           = 0;
    can_hit_owner        = false;
    remove_when_stopped  = false;
    m_bExplodeOnTouch    = false;
    m_bHurtOwnerOnly     = false;
    m_bHzmSpareOwner     = false; // HZM coop [bug-3416]
    m_iSmashThroughGlass = 0;
    takedamage           = DAMAGE_NO;
    owner                = ENTITYNUM_NONE;
    edict->r.ownerNum    = ENTITYNUM_NONE;

    // Added in 2.0
    m_bArcToTarget = false;
    // Added in 2.30
    m_bDieInWater = false;

    // make this shootable but non-solid on the client
    setContents(CONTENTS_SHOOTONLY);

    //
    // touch triggers by default
    //
    flags |= FL_TOUCH_TRIGGERS;

    m_iTeam = 0;

    // Added in OPM
    m_bHadPlayerOwner = false;
}

float Projectile::ResolveMinimumDistance(Entity *potential_target, float currmin)
{
    float  currdist;
    float  dot;
    Vector angle;
    Vector delta;
    Vector norm;
    float  sine = 0.4f;

    delta = potential_target->centroid - this->origin;

    norm = delta;
    norm.normalize();

    // Test if the target is in front of the missile
    dot = norm * orientation[0];
    if (dot < 0) {
        return currmin;
    }

    // Test if we're within the rocket's viewcone (45 degree cone)
    dot = norm * orientation[1];
    if (fabs(dot) > sine) {
        return currmin;
    }

    dot = norm * orientation[2];
    if (fabs(dot) > sine) {
        return currmin;
    }

    currdist = delta.length();
    if (currdist < currmin) {
        currmin = currdist;
        target  = potential_target;
    }

    return currmin;
}

float Projectile::AdjustAngle(float maxadjust, float currangle, float targetangle)
{
    float dangle;
    float magangle;

    dangle = currangle - targetangle;

    if (dangle) {
        magangle = (float)fabs(dangle);

        while (magangle >= 360.0f) {
            magangle -= 360.0f;
        }

        if (magangle < maxadjust) {
            currangle = targetangle;
        } else {
            if (magangle > 180.0f) {
                maxadjust = -maxadjust;
            }
            if (dangle > 0) {
                maxadjust = -maxadjust;
            }
            currangle += maxadjust;
        }
    }

    while (currangle >= 360.0f) {
        currangle -= 360.0f;
    }

    while (currangle < 0.0f) {
        currangle += 360.0f;
    }

    return currangle;
}

void Projectile::Drunk(Event *ev)
{
    if (fDrunk) {
        return;
    }

    fDrunk     = ev->GetFloat(1);
    fDrunkRate = ev->GetFloat(2);

    PostEvent(EV_Projectile_Prethink, 0);
}

void Projectile::HeatSeek(Event *ev)
{
    float   mindist;
    Entity *ent;
    trace_t trace;
    Vector  delta;
    Vector  v;
    int     n;
    int     i;

    if ((!target) || (target == world)) {
        mindist = 8192.0f;

        n = SentientList.NumObjects();
        for (i = 1; i <= n; i++) {
            ent = SentientList.ObjectAt(i);
            if (ent->entnum == owner) {
                continue;
            }

            if (((ent->takedamage != DAMAGE_AIM) || (ent->health <= 0))) {
                continue;
            }

            trace = G_Trace(
                this->origin, vec_zero, vec_zero, ent->centroid, this, MASK_SHOT, qfalse, "DrunkMissile::HeatSeek"
            );
            if ((trace.fraction != 1.0) && (trace.ent != ent->edict)) {
                continue;
            }

            mindist = ResolveMinimumDistance(ent, mindist);
        }
    } else {
        float angspeed;

        delta = target->centroid - this->origin;
        v     = delta.toAngles();

        angspeed = 5.0f;
        angles.x = AdjustAngle(angspeed, angles.x, v.x);
        angles.y = AdjustAngle(angspeed, angles.y, v.y);
        angles.z = AdjustAngle(angspeed, angles.z, v.z);
    }
    PostEvent(EV_Projectile_HeatSeek, 0.1f);
    PostEvent(EV_Projectile_Prethink, 0);
}

void Projectile::Prethink(Event *ev)
{
    Vector end;

    if (fDrunk >= 0.0f) {
        if (fDrunk) {
            float rnd1 = G_Random();
            float rnd2 = G_Random();

            angles += Vector((rnd1 + rnd1 - 1.0f) * fDrunk, (rnd2 + rnd2 - 1.0f) * fDrunk, 0);

            speed *= 0.98f;
            fDrunk += fDrunkRate;
            if (speed < 500.0f) {
                fDrunk = -fDrunk;
            }
        }

        setAngles(angles);
        velocity = Vector(orientation[0]) * speed;
    } else {
        fDrunk *= 0.80f;

        if (fDrunk > -1.0f) {
            fDrunk = -1.0f;
        }

        //float rnd1 = rand() & 0x7FFF;
        //float rnd2 = rand() & 0x7FFF;

        //angles += Vector( ( rnd1 * 0.00003f + rnd1 * 0.00003f - 1.0f ) * fDrunk, ( rnd2 * 0.00003f + rnd2 * 0.00003f - 1.0f ) * fDrunk, 0 );
        velocity[2] -= 0.05f * sv_gravity->integer * 0.15f;

        angles = velocity.toAngles();
        setAngles(angles);
    }

    PostEvent(EV_Projectile_Prethink, 0.05f);
}

void Projectile::AddOwnerVelocity(Event *ev)
{
    addownervelocity = ev->GetBoolean(1);
}

void Projectile::SetAddVelocity(Event *ev)
{
    addvelocity.x = ev->GetFloat(1);
    addvelocity.y = ev->GetFloat(2);
    addvelocity.z = ev->GetFloat(3);
}

void Projectile::SetExplosionModel(Event *ev)
{
    explosionmodel = ev->GetString(1);
}

void Projectile::SetImpactMarkShader(Event *ev)
{
    impactmarkshader = ev->GetString(1);
}

void Projectile::SetImpactMarkRadius(Event *ev)
{
    impactmarkradius = ev->GetFloat(1);
}

void Projectile::SetImpactMarkOrientation(Event *ev)
{
    impactmarkorientation = ev->GetString(1);
}

ScriptDelegate Projectile::scriptDelegate_explode(
    "projectile_exploded",
    "HZM: a projectile went off; self = the projectile, args: origin, explosion model, owner"
);

// HZM coop [EA decode 2026-11-23] set for the one ExplosionAttack call of a projectile whose delegate handler asked to
// hide the stock explosion (self.coop_hideStockFx): the Explosion entity is not sent to clients, its damage is unchanged
static bool g_bHzmHideStockExplosion = false;
// HZM coop [wirewpn 2026-12-03] the same handler may set the blast itself (self.coop_blastDamage / coop_blastRadius, > 0):
// a converted disc mission's own ThrownBulletType damage and radius (Their Dying Breath, FIDELITY C124). Read once per
// blast like coop_hideStockFx, they replace the Explosion tik's radiusdamage / radius for that one ExplosionAttack (and
// its damage-every-frame repeats, which read the same fields). Unset: the stock blast
static float g_fHzmBlastDamage = 0.0f;
static float g_fHzmBlastRadius = 0.0f;
// HZM coop [bug-14100] self.coop_blastFeet = units per metre (> 0, only next to coop_blastDamage): the original's own
// falloff and cover for this one blast (European Assault, XBE 0x182c10 / 0x182840), for players and soldiers. Distance to
// the FEET, full damage to a quarter of the radius, then damage x (1 - distance / radius); no damage only when all three
// sight lines (head, waist, feet) are blocked. Unset: the stock blast.
static float g_fHzmBlastFeet = 0.0f;
// HZM coop [bug-14108] self.coop_blastHalf = a soldier's share of the damage (> 0, only next to coop_blastDamage): the rule
// of the other original, Frontline (XBE 0x94e60), for this one blast: everyone in the radius with a clear line takes
// damage x (1 - distance / radius), never less than half; nothing beyond the radius. Unset: the stock blast.
static float g_fHzmBlastHalf = 0.0f;

static float HzmBlastHalfPoints(const Vector& origin, Entity *ent, float damage, float radius, float share)
{
    float fFrac = (ent->centroid - origin).length() / radius;

    if (fFrac > 1.0f) {
        return 0.0f;
    }

    return damage * (ent->IsSubclassOfPlayer() ? 1.0f : share) * Q_max(0.5f, 1.0f - fFrac);
}

static float HzmBlastFeetPoints(const Vector& origin, Entity *inflictor, Entity *ent, float damage, float radius)
{
    // up / to the side, in metres (0x323890, 0x2ff224, 0x30076c, 0x3043cc, 0x319db4); the heights are for a 1.6 m man
    static const float vLine[3][2] = {{1.6f, 0.25f}, {0.8f, -0.25f}, {0.016f, 0.0f}};
    Vector vOff  = ent->origin - origin;
    float  fFrac = vOff.length() / radius;
    float  fTall = 1.0f;
    Vector vSide;
    int    i;

    if (fFrac > 1.0f) {
        return 0.0f;
    }

    if (!ent->IsSubclassOfPlayer()) {
        fTall = Q_max(0.0f, ent->maxs[2]) / g_fHzmBlastFeet * 0.625f; // a soldier's own height; a player's is fixed
    }

    vSide   = Vector(vOff[1], -vOff[0], 0);
    vSide.normalize();
    vSide *= g_fHzmBlastFeet;

    for (i = 0; i < 3; i++) {
        Vector vUp(0, 0, vLine[i][0] * fTall * g_fHzmBlastFeet);

        if (G_SightTrace(
                origin + vUp, vec_zero, vec_zero, ent->origin + vUp + vSide * vLine[i][1], inflictor, ent, MASK_EXPLOSION,
                false, "HzmBlastFeet"
            )) {
            return fFrac <= 0.25f ? damage : damage * (1.0f - fFrac);
        }
    }

    return 0.0f;
}

void Projectile::Explode(Event *ev)
{
    Entity *owner;
    Entity *ignoreEnt = NULL;

    if (!CheckTeams()) {
        PostEvent(EV_Remove, EV_REMOVE);
        return;
    }

    if (ev->NumArgs() == 1) {
        ignoreEnt = ev->GetEntity(1);
    }

    // Get the owner of this projectile
    owner = G_GetEntity(this->owner);

    // If the owner's not here, make the world the owner
    if (!owner) {
        owner = world;
    }

    if (owner->IsDead() || owner == world) {
        weap = NULL;
    }

    // [coverlook] coop_coverProbe 1: where a player's grenade/projectile went off
    if (owner->IsSubclassOfPlayer() && gi.Cvar_Get("coop_coverProbe", "0", 0)->integer) {
        gi.Printf("^~^~^ NADEBOOM t=%.2f org=%.0f %.0f %.0f\n", level.time, origin[0], origin[1], origin[2]);
    }

    health     = 0;
    deadflag   = DEAD_DEAD;
    takedamage = DAMAGE_NO;

    // HZM [bot room-clear step 1] a bot grenade going off: log where (BOTNADEDET) and tag the damage it does, so a
    // self-hit (BOTFFHARM) names its throw. ExplosionAttack reaches Pain synchronously.
    if (m_iBotNadeId) {
        BotNadeOnExplode(this);
        g_iBotNadeDetId = m_iBotNadeId;
    }

    // Spawn an explosion model
    if (explosionmodel.length()) {
        // Move the projectile back off the surface a bit so we can see
        // explosion effects.
        Vector dir, v;
        dir = velocity;
        if (dir.normalize() == 0) {
            vec3_t forward;
            AngleVectors(angles, forward, NULL, NULL);
            dir = forward;
        }
        v = origin;

        // HZM coop [v1.10.63 dailies] N8: a KICKED grenade's blast - stamp the kicker (now the owner) before the damage lands,
        // so coop_mod/daily.scr can tell a Special Delivery kill (MOD_GRENADE + coop_kickBoomT == this frame)
        if (owner != world && owner->IsSubclassOfPlayer() && Vars()->GetVariable("coop_kicked")) {
            owner->Vars()->SetVariable("coop_kickBoomT", level.time);
        }
        // HZM coop [bug-3416] a carried script gun's round spares its carrier (ExplosionAttack -> RadiusDamage is synchronous)
        // HZM coop [EA decode 2026-11-23] the "projectile_exploded" script delegate (map effect packages at the blast:
        // Their Dying Breath plays the original's grenade / rocket / shell impact packages here)
        {
            Event hzmEv(EV_Listener_ExecuteScript, 3);
            ScriptVariable *hide;

            hzmEv.AddVector(v);
            hzmEv.AddString(explosionmodel);
            hzmEv.AddEntity(owner);
            scriptDelegate_explode.Trigger(this, hzmEv);
            hide                     = Vars()->GetVariable("coop_hideStockFx");
            g_bHzmHideStockExplosion = hide && hide->booleanNumericValue();
            hide                     = Vars()->GetVariable("coop_blastDamage");
            g_fHzmBlastDamage        = (hide && hide->GetType() != VARIABLE_NONE) ? hide->floatValue() : 0.0f;
            hide                     = Vars()->GetVariable("coop_blastRadius");
            g_fHzmBlastRadius        = (hide && hide->GetType() != VARIABLE_NONE) ? hide->floatValue() : 0.0f;
            hide                     = Vars()->GetVariable("coop_blastFeet");
            g_fHzmBlastFeet          = (g_fHzmBlastDamage > 0.0f && hide && hide->GetType() != VARIABLE_NONE) ? hide->floatValue() : 0.0f;
            hide                     = Vars()->GetVariable("coop_blastHalf");
            g_fHzmBlastHalf          = (g_fHzmBlastDamage > 0.0f && hide && hide->GetType() != VARIABLE_NONE) ? hide->floatValue() : 0.0f;

            // [bug-14108] the one it struck has taken its hit damage and is left out of the blast: there a direct hit is the
            // blast at no distance, so he takes what is missing to that
            if (g_fHzmBlastHalf > 0.0f && ignoreEnt && ignoreEnt->IsSubclassOfSentient() && !ignoreEnt->IsDead()) {
                const float fMore = g_fHzmBlastDamage * (ignoreEnt->IsSubclassOfPlayer() ? 1.0f : g_fHzmBlastHalf) - this->damage;

                if (fMore > 0.0f) {
                    ignoreEnt->Damage(this, owner, fMore, v, dir, vec_zero, 0, 0, meansofdeath);
                }
            }
        }
        g_pHzmSpareSplash = (m_bHzmSpareOwner && owner != world) ? owner : NULL;
        ExplosionAttack(v, owner, explosionmodel, dir, ignoreEnt, 1.0f, weap, m_bHurtOwnerOnly);
        g_pHzmSpareSplash = NULL;
        g_bHzmHideStockExplosion = false;
        g_fHzmBlastDamage        = 0.0f;
        g_fHzmBlastRadius        = 0.0f;
        g_fHzmBlastFeet          = 0.0f;
        g_fHzmBlastHalf          = 0.0f;
    }
    g_iBotNadeDetId = 0;

    CancelEventsOfType(EV_Projectile_UpdateBeam);

    // Kill the beam
    if (m_beam) {
        m_beam->ProcessEvent(EV_Remove);
        m_beam = NULL;
    }

    // Remove the projectile
    PostEvent(EV_Remove, level.frametime);
}

void Projectile::SetBounceTouch(Event *ev)
{
    projFlags |= P_BOUNCE_TOUCH;
    setMoveType(MOVETYPE_BOUNCE);
}

void Projectile::SetNoTouchDamage(Event *ev)
{
    projFlags |= P_NO_TOUCH_DAMAGE;
}

void Projectile::SetSmashThroughGlass(Event *ev)
{
    m_iSmashThroughGlass = ev->GetInteger(1);

    PostEvent(EV_Projectile_SmashThroughGlass, level.frametime);
}

void Projectile::SmashThroughGlassThink(Event *ev)
{
    SmashThroughGlassThink();

    PostEvent(EV_Projectile_SmashThroughGlass, level.frametime);
}

void Projectile::SmashThroughGlassThink()
{
    if (velocity.length() > m_iSmashThroughGlass) {
        Vector  vEnd;
        trace_t trace;

        Entity *ent = G_GetEntity(owner);

        vEnd = velocity * level.frametime + velocity * level.frametime + origin;

        trace = G_Trace(origin, vec_zero, vec_zero, vEnd, ent, MASK_BEAM, false, "SmashThroughGlassThink");

        if ((trace.ent) && (trace.ent->entity != world)) {
            Entity *obj = trace.ent->entity;

            if ((trace.surfaceFlags & SURF_GLASS) && (obj->takedamage)) {
                obj->Damage(
                    this, ent, obj->health + 1, origin, velocity, trace.plane.normal, knockback, 0, meansofdeath
                );
            }
        }
    }
}

void Projectile::BeamCommand(Event *ev)
{
    int i;

    if (!m_beam) {
        m_beam = new FuncBeam;

        m_beam->setOrigin(this->origin);
        m_beam->Ghost(NULL);
    }

    Event *beamev = new Event(ev->GetToken(1));

    for (i = 2; i <= ev->NumArgs(); i++) {
        beamev->AddToken(ev->GetToken(i));
    }

    m_beam->ProcessEvent(beamev);
    PostEvent(EV_Projectile_UpdateBeam, level.frametime);
}

void Projectile::UpdateBeam(Event *ev)
{
    if (m_beam) {
        m_beam->setOrigin(this->origin);
        PostEvent(EV_Projectile_UpdateBeam, level.frametime);
    }
}

void Projectile::SetBounceSound(Event *ev)
{
    bouncesound = ev->GetString(1);
}

void Projectile::SetBounceSoundMetal(Event *ev)
{
    bouncesound_metal = ev->GetString(1);
}

void Projectile::SetBounceSoundHard(Event *ev)
{
    bouncesound_hard = ev->GetString(1);
}

void Projectile::SetBounceSoundWater(Event *ev)
{
    bouncesound_water = ev->GetString(1);
}

void Projectile::SetChargeLife(Event *ev)
{
    if (ev->NumArgs() <= 0 || ev->GetInteger(1)) {
        projFlags |= P_CHARGE_LIFE;
    } else {
        // Added in 2.0
        //  Allow disabling the charge life when set to 0
        projFlags &= ~P_CHARGE_LIFE;
    }
}

void Projectile::SetFuse(Event *ev)
{
    if (ev->GetInteger(1)) {
        projFlags |= P_FUSE;
    } else {
        projFlags &= ~P_FUSE;
    }
}

void Projectile::SetMinLife(Event *ev)
{
    minlife = ev->GetFloat(1);
    if (minlife > 0) {
        projFlags |= P_CHARGE_LIFE;
    } else {
        // Added in 2.0
        //  Allow disabling the charge life when set to 0
        projFlags &= ~P_CHARGE_LIFE;
    }
}

void Projectile::SetLife(Event *ev)
{
    life = ev->GetFloat(1);
}

void Projectile::SetDMLife(Event *ev)
{
    dmlife = ev->GetFloat(1);
}

void Projectile::SetSpeed(Event *ev)
{
    speed = ev->GetFloat(1);
}

void Projectile::SetMinSpeed(Event *ev)
{
    minspeed = ev->GetFloat(1);
    projFlags |= P_CHARGE_SPEED;
}

void Projectile::SetChargeSpeed(Event *ev)
{
    projFlags |= P_CHARGE_SPEED;
}

void Projectile::SetAvelocity(Event *ev)
{
    int i = 1;
    int j = 0;
    str vel;

    if (ev->NumArgs() < 3) {
        warning("ClientGameCommandManager::SetAngularVelocity", "Expecting at least 3 args for command randvel");
    }

    while (j < 3) {
        vel = ev->GetString(i++);
        if (vel == "crandom") {
            avelocity[j++] = ev->GetFloat(i++) * crandom();
        } else if (vel == "random") {
            avelocity[j++] = ev->GetFloat(i++) * random();
        } else {
            avelocity[j++] = atof(vel.c_str());
        }
    }
}

void Projectile::SetDamage(Event *ev)
{
    damage = ev->GetFloat(1);
}

void Projectile::SetKnockback(Event *ev)
{
    knockback = ev->GetFloat(1);
}

void Projectile::SetDLight(Event *ev)
{
    dlight_color[0] = ev->GetFloat(1);
    dlight_color[1] = ev->GetFloat(2);
    dlight_color[2] = ev->GetFloat(3);
    dlight_radius   = ev->GetFloat(4);
}

void Projectile::SetMeansOfDeath(Event *ev)
{
    meansofdeath = (meansOfDeath_t)MOD_string_to_int(ev->GetString(1));
}

void Projectile::DoDecal(void)
{
    if (impactmarkshader.length()) {
        Decal *decal = new Decal;
        decal->setShader(impactmarkshader);
        decal->setOrigin(level.impact_trace.endpos);
        decal->setDirection(level.impact_trace.plane.normal);
        decal->setOrientation(impactmarkorientation);
        decal->setRadius(impactmarkradius);
    }
}

void Projectile::Touch(Event *ev)
{
    Entity *other;
    Entity *owner;
    str     realname;

    // Other is what got hit
    other = ev->GetEntity(1);
    assert(other);

    // HZM: the assert above is compiled out in release. A projectile impact can deliver
    // a NULL 'other' (root-caused on e3l4's airstrike: bombs impacting world/removed
    // entities), and the isSubclassOf() below then dereferences NULL -> access violation
    // (cdb: AV 0xC0000005 at weaputils.cpp:1148, surfaced as 0xC0000409 via abort). Nothing
    // valid to touch -> bail.
    if (!other) {
        return;
    }

    // Don't touch teleporters
    if (other->isSubclassOf(Teleporter)) {
        return;
    }

    // Can't hit yourself with a projectile
    if (other->entnum == this->owner) {
        return;
    }

    // Remove it if we hit the sky
    if (HitSky()) {
        PostEvent(EV_Remove, 0);
        return;
    }

    if (!CheckTeams()) {
        PostEvent(EV_Remove, EV_REMOVE);
        return;
    }

    // Bouncy Projectile
    if ((projFlags & P_BOUNCE_TOUCH)) {
        str snd;
        int flags;

        if (level.time - fLastBounceTime < 0.1f) {
            fLastBounceTime = level.time;
            return;
        }

        if (level.impact_trace.surfaceFlags & SURF_PUDDLE
            || (gi.pointcontents(level.impact_trace.endpos, 0) & (CONTENTS_WATER | CONTENTS_SLIME | CONTENTS_LAVA))) {
            if (bouncesound_water.length()) {
                this->Sound(bouncesound_water, CHAN_BODY);
            }

            //
            // Added in 2.30
            //
            if (m_bDieInWater) {
                PostEvent(EV_Remove, 0.5f);
            }

            return;
        }

        if (bouncesound_metal.length()) {
            snd = bouncesound_metal;
        } else if (bouncesound_hard.length()) {
            snd = bouncesound_hard;
        } else {
            snd = bouncesound;
        }

        flags = level.impact_trace.surfaceFlags;

        if (flags & SURF_MUD) {
            if (bouncesound.length()) {
                Sound(bouncesound, CHAN_BODY);
            }
        } else if (flags & SURF_ROCK) {
            if (bouncesound_hard.length()) {
                Sound(bouncesound_hard, CHAN_BODY);
            }
        } else if (flags & SURF_GRILL) {
            if (bouncesound_metal.length()) {
                Sound(bouncesound_metal, CHAN_BODY);
            }
        } else if (flags & SURF_WOOD) {
            if (bouncesound_hard.length()) {
                Sound(bouncesound_hard, CHAN_BODY);
            }
        } else if (flags & SURF_METAL) {
            if (bouncesound_metal.length()) {
                Sound(bouncesound_metal, CHAN_BODY);
            }
        } else if (flags & SURF_GLASS) {
            if (bouncesound_hard.length()) {
                Sound(bouncesound_hard, CHAN_BODY);
            }
        } else {
            if (bouncesound.length()) {
                Sound(bouncesound, CHAN_BODY);
            }
        }

        BroadcastAIEvent(AI_EVENT_WEAPON_IMPACT);
        fLastBounceTime = level.time;

        return;
    }

    if (!m_bExplodeOnTouch && damage == 0.0f) {
        return;
    }

    // Get the owner of this projectile
    owner = G_GetEntity(this->owner);

    // If the owner's not here, make the world the owner
    if (!owner) {
        owner = world;
    }

    if (owner->IsDead() || owner == world) {
        weap = NULL;
    }

    // Damage the thing that got hit
    if (other->takedamage) {
        other->Damage(
            this, owner, damage, origin, velocity, level.impact_trace.plane.normal, knockback, 0, meansofdeath
        );

        if (g_gametype->integer == GT_SINGLE_PLAYER && weap) {
            if (other->IsSubclassOfSentient() || other->IsSubclassOfVehicle() || other->IsSubclassOfVehicleTank()
                || other->isSubclassOf(VehicleCollisionEntity)) {
                weap->m_iNumHits++;
                weap->m_iNumTorsoShots++;

                if (weap->IsSubclassOfVehicleTurretGun()) {
                    VehicleTurretGun *t = (VehicleTurretGun *)weap.Pointer();
                    Player           *p = (Player *)t->GetRemoteOwner().Pointer();

                    if (p && p->IsSubclassOfPlayer()) {
                        p->m_iNumHits++;
                        p->m_iNumTorsoShots++;
                    }
                }
            }
        }
    }

    if (!m_bExplodeOnTouch) {
        return;
    }

    // Make the projectile not solid
    setSolidType(SOLID_NOT);
    setMoveType(MOVETYPE_NONE);
    hideModel();

    // Do a decal
    DoDecal();

    BroadcastAIEvent(AI_EVENT_WEAPON_FIRE);

    // Remove the projectile
    PostEvent(EV_Remove, 0);

    // Call the explosion event
    Event *explEv;
    explEv = new Event(EV_Projectile_Explode);
    explEv->AddEntity(other);
    ProcessEvent(explEv);

    //
    // Added in 2.30
    //  Check for projectile vulnerability
    //

    Vehicle *pVehicle = NULL;

    if (other->IsSubclassOfVehicle()) {
        pVehicle = static_cast<Vehicle *>(other);
    } else if (other->IsSubclassOfVehicleTurretGun()) {
        VehicleTurretGun *pTurret = static_cast<VehicleTurretGun *>(other);
        Entity           *pEnt    = pTurret->GetVehicle();
        if (pEnt && pEnt->IsSubclassOfVehicle()) {
            pVehicle = static_cast<Vehicle *>(pEnt);
        }
    } else if (other->isSubclassOf(VehicleCollisionEntity)) {
        VehicleCollisionEntity *pCollision = static_cast<VehicleCollisionEntity *>(other);

        if (pCollision && pCollision->GetOwner()->IsSubclassOfVehicle()) {
            pVehicle = static_cast<Vehicle *>(pCollision->GetOwner());
        }
    }

    if (pVehicle && pVehicle->GetProjectileHitsRemaining() > 0) {
        pVehicle->DoProjectileVulnerability(this, owner, meansofdeath);
    }
}

void Projectile::SetCanHitOwner(Event *ev)
{
    can_hit_owner = true;
}

void Projectile::ClearOwner(Event *ev)
{
    this->owner       = ENTITYNUM_NONE;
    edict->r.ownerNum = ENTITYNUM_NONE;
}

void Projectile::RemoveWhenStopped(Event *ev)
{
    remove_when_stopped = true;
}

void Projectile::ExplodeOnTouch(Event *ev)
{
    m_bExplodeOnTouch = true;
}

Sentient *Projectile::GetOwner(void)
{
    Sentient *pOwner = (Sentient *)G_GetEntity(owner);
    if (!pOwner || !pOwner->IsSubclassOfSentient()) {
        return NULL;
    } else {
        return pOwner;
    }
}

void Projectile::SetOwner(Entity *owner)
{
    if (owner) {
        this->owner       = owner->entnum;
        edict->r.ownerNum = owner->entnum;

        if (owner->IsSubclassOfPlayer()) {
            Player *p = (Player *)owner;
            m_iTeam   = p->GetTeam();
            // Added in OPM
            //  this was added to prevent glitches, like when the player
            //  disconnects or when the player spectates
            m_bHadPlayerOwner = true;
        }

        m_pOwnerPtr = owner;
    }
}

void Projectile::ArcToTarget(Event *ev)
{
    m_bArcToTarget = true;
    PostEvent(EV_Projectile_Prethink, 0);
}

void Projectile::BecomeBomb(Event *ev)
{
    if (ev->NumArgs() > 0) {
        Entity *ent = ev->GetEntity(1);
        if (ent) {
            owner = ent->entnum;
            setOrigin(ent->origin - Vector(0, 0, 48));
            setAngles(ent->angles);
            velocity = ent->velocity;
        }
    }

    m_bExplodeOnTouch = true;
    gravity           = 1.f;
    setMoveType(MOVETYPE_BOUNCE);
    setSolidType(SOLID_BBOX);
    edict->clipmask = MASK_PROJECTILE;
    setSize(mins, maxs);
}

void Projectile::DieInWater(Event *ev)
{
    m_bDieInWater = true;
}

void Projectile::Stopped(Event *ev)
{
    if (remove_when_stopped) {
        PostEvent(EV_Remove, 0);
    }
}

void Projectile::Think()
{
    float angle, spin;

    avelocity.x *= 1.3f;
    angle = AngleNormalize180(angles.x);
    spin  = avelocity.x * level.frametime + angle;

    if ((angle >= 0 || spin <= 0) && (angle <= 0 || spin >= 0)) {
        angle = AngleNormalize360(angles.x);
        spin  = avelocity.x * level.frametime + angle;

        if ((angle < 180 && spin > 180) || (angle > 180 && spin < 180)) {
            setAngles(Vector(0, angles.y + 180, angles.z));
            avelocity = vec_zero;
            flags &= ~FL_THINK;
        }
    } else {
        setAngles(Vector(0, angles.y, angles.z));
        avelocity = vec_zero;
        flags &= ~FL_THINK;
    }
}

bool Projectile::CheckTeams(void)
{
    Player *pOwner;

    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        // Ignore in single-player mode
        return true;
    }

    pOwner = (Player *)m_pOwnerPtr.Pointer();

    if (!pOwner) {
        // Owner disconnected
        if (m_bHadPlayerOwner) {
            return false;
        } else {
            return true;
        }
    }

    if (pOwner->IsSubclassOfPlayer()) {
        if (m_iTeam != TEAM_NONE && m_iTeam != pOwner->GetTeam()) {
            return false;
        }
    } else if (pOwner->IsSubclassOfSentient()) {
        // HZM coop - SetOwner never assigns m_iTeam for AI owners (Player-only, :1378), so this
        // compared 0 against the actor's real team and every AI-thrown grenade in MP was silently
        // REMOVED instead of exploding (retail never saw it: the check is skipped in SP, and our
        // GrenadeWillHurtTeamAt fix is what first let AI throw at all). Mirror the Player branch's
        // TEAM_NONE exemption - the check exists to stop player team-switch griefing, not AI.
        if (m_iTeam != TEAM_NONE && m_iTeam != pOwner->m_Team) {
            return false;
        }
    }

    return true;
}

Event EV_Explosion_Radius
(
    "radius",
    EV_DEFAULT,
    "f",
    "projectileRadius",
    "set the radius for the explosion",
    EV_NORMAL
);
Event EV_Explosion_ConstantDamage
(
    "constantdamage",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the explosion do constant damage over the radius",
    EV_NORMAL
);
Event EV_Explosion_DamageEveryFrame
(
    "damageeveryframe",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes the explosion damage every frame",
    EV_NORMAL
);
Event EV_Explosion_DamageAgain
(
    "damageagain",
    EV_DEFAULT,
    NULL,
    NULL,
    "This event is generated each frame if explosion is set to damage each frame",
    EV_NORMAL
);
Event EV_Explosion_Flash
(
    "flash",
    EV_DEFAULT,
    "fffff",
    "time r g b radius",
    "Flash player screens",
    EV_NORMAL
);
Event EV_Explosion_RadiusDamage
(
    "radiusdamage",
    EV_DEFAULT,
    "f",
    "radiusDamage",
    "set the radius damage an explosion does",
    EV_NORMAL
);
Event EV_Explosion_Effect
(
    "explosioneffect",
    EV_DEFAULT,
    "s",
    "explosiontype",
    "Make an explosionType explosion effect",
    EV_NORMAL
);

CLASS_DECLARATION(Projectile, Explosion, NULL) {
    {&EV_Explosion_Radius,           &Explosion::SetRadius          },
    {&EV_Explosion_ConstantDamage,   &Explosion::SetConstantDamage  },
    {&EV_Explosion_DamageEveryFrame, &Explosion::SetDamageEveryFrame},
    {&EV_Explosion_DamageAgain,      &Explosion::DamageAgain        },
    {&EV_Explosion_Flash,            &Explosion::SetFlash           },
    {&EV_Explosion_RadiusDamage,     &Explosion::SetRadiusDamage    },
    {&EV_Explosion_Effect,           &Explosion::MakeExplosionEffect},
    {NULL,                           NULL                           }
};

Explosion::Explosion()
{
    if (LoadingSavegame) {
        // Archive function will setup all necessary data
        return;
    }

    flash_r            = 0;
    flash_g            = 0;
    flash_b            = 0;
    flash_a            = 0;
    flash_radius       = 0;
    radius             = 0;
    constant_damage    = false;
    damage_every_frame = false;
    flash_time         = 0;
    flash_type         = 0;
    owner              = ENTITYNUM_NONE;
    hurtOwnerOnly      = false;
}

void Explosion::SetFlash(Event *ev)
{
    flash_time   = ev->GetFloat(1);
    flash_r      = ev->GetFloat(2);
    flash_g      = ev->GetFloat(3);
    flash_b      = ev->GetFloat(4);
    flash_a      = ev->GetFloat(5);
    flash_radius = ev->GetFloat(6);
    flash_type   = 0;

    if (ev->NumArgs() > 6) {
        str t = ev->GetString(7);

        if (!t.icmp("addblend")) {
            flash_type = 1;
        } else if (!t.icmp("alphablend")) {
            flash_type = 0;
        }
    }
}

void Explosion::SetRadius(Event *ev)
{
    radius = ev->GetFloat(1);
}

void Explosion::SetRadiusDamage(Event *ev)
{
    radius_damage = ev->GetFloat(1);
}

void Explosion::SetConstantDamage(Event *ev)
{
    constant_damage = true;
}

void Explosion::SetDamageEveryFrame(Event *ev)
{
    damage_every_frame = true;
}

void Explosion::DamageAgain(Event *ev)
{
    Entity *owner_ent;
    Weapon *weapon;
    float   dmg;
    float   rad;

    if (!CheckTeams()) {
        PostEvent(EV_Remove, EV_REMOVE);
        return;
    }

    owner_ent = G_GetEntity(owner);

    if (!owner_ent) {
        owner_ent = world;
    }

    weapon = weap;

    if (owner_ent == world || owner_ent->IsDead()) {
        weap = NULL;
    }

    dmg = radius_damage;
    rad = radius;

    if (rad == 0.0f) {
        rad = radius_damage + 60.0f;
    }

    g_bHzmShrapnelRepeat = true; // HZM coop [shrapnel] a damage-every-frame repeat throws no new fragments
    RadiusDamage(origin, this, owner_ent, dmg, NULL, meansofdeath, rad, knockback, constant_damage, weapon, false);
    g_bHzmShrapnelRepeat = false;

    PostEvent(EV_Explosion_DamageAgain, level.frametime);
}

void Explosion::MakeExplosionEffect(Event *ev)
{
    str sEffect = ev->GetString(1);

    gi.SetBroadcastAll();

    if (!sEffect.icmp("grenade")) {
        gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_EXPLOSION_EFFECT_1));
    } else {
        if (g_protocol >= protocol_e::PROTOCOL_MOHTA_MIN) {
            if (!sEffect.icmp("heavyshell")) {
                gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_EXPLOSION_EFFECT_3));
            } else if (!sEffect.icmp("tank")) {
                gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_EXPLOSION_EFFECT_4));
            } else {
                gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_EXPLOSION_EFFECT_2));
            }
        } else {
            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_EXPLOSION_EFFECT_2));
        }
    }

    gi.MSG_WriteCoord(origin[0]);
    gi.MSG_WriteCoord(origin[1]);
    gi.MSG_WriteCoord(origin[2]);
    gi.MSG_EndCGM();
}

Entity *FindDefusableObject(const Vector& dir, Entity *owner, float maxdist)
{
    Vector startOrg;
    Vector endOrg;
    Vector mins, maxs;
    float  fCos;
    int    numAreaEntities;
    int    i;
    int    entNums[MAX_GENTITIES];

    startOrg = owner->origin;
    endOrg   = startOrg + dir * maxdist;

    if (startOrg.z > endOrg.z) {
        endOrg.z -= 10;
        startOrg.z += 10;
    } else {
        startOrg.z -= 10;
        endOrg.z += 10;
    }

    fCos = cos(M_PI / 3);

    for (i = 0; i < 3; i++) {
        if (endOrg[i] > startOrg[i]) {
            mins[i] = startOrg[i] - 1;
            maxs[i] = endOrg[i] + 1;
        } else {
            mins[i] = endOrg[i] - 1;
            maxs[i] = startOrg[i] + 1;
        }
    }

    if (endOrg.x > startOrg.x) {
        mins[0] = startOrg.x - 1;
        maxs[0] = endOrg.x + 1;
    } else {
        mins[0] = endOrg.x - 1;
        maxs[0] = startOrg.x + 1;
    }

    numAreaEntities = gi.AreaEntities(mins, maxs, entNums, ARRAY_LEN(entNums));
    for (i = 0; i < numAreaEntities; i++) {
        gentity_t *pgEnt = &g_entities[entNums[i]];
        Entity    *pEnt;
        vec3_t     delta;

        if (!pgEnt->solid) {
            continue;
        }

        pEnt = pgEnt->entity;

        VectorSubtract(pEnt->centroid, startOrg, delta);
        VectorNormalize(delta);

        if (pEnt == owner) {
            continue;
        }

        if (DotProduct(delta, dir) > fCos && pEnt->Vars()->VariableExists("defuseThread")) {
            return pEnt;
        }
    }

    return NULL;
}

void DefuseObject(const Vector& dir, Entity *owner, float maxdist)
{
    Entity         *defusableObj = FindDefusableObject(dir, owner, maxdist);
    ScriptVariable *defuseThreadVar;
    str             defuseThreadName;

    if (!defusableObj) {
        return;
    }

    defuseThreadVar = defusableObj->Vars()->GetVariable("defuseThread");
    if (defuseThreadVar) {
        defuseThreadName = defuseThreadVar->stringValue();
    }

    ScriptThreadLabel label;
    label.Set(defuseThreadName);
    label.Execute(defusableObj, owner, ListenerPtr());
}

qboolean CanPlaceLandmine(const Vector& origin, Entity *owner)
{
    Vector  vEnd;
    Vector  vDelta;
    trace_t trace;

    if (!level.RoundStarted()) {
        gi.DPrintf("Can't place landmine until the round starts\n");
        return qfalse;
    }

    vEnd = origin - Vector(0, 0, 256);

    trace = G_Trace(origin, vec_zero, vec_zero, vEnd, owner, MASK_LANDMINE_PLACE, qfalse, "LandminePlace", qtrue);

    vDelta = origin - trace.endpos;
    if (vDelta.length() > 90) {
        gi.DPrintf("Too high to place landmine\n");
        return qfalse;
    }

    if (trace.surfaceFlags & SURF_WOOD) {
        gi.DPrintf("Can't place landmine on wood\n");
        return qfalse;
    } else if (trace.surfaceFlags & SURF_METAL) {
        gi.DPrintf("Can't place landmine on metal\n");
        return qfalse;
    } else if (trace.surfaceFlags & SURF_ROCK) {
        gi.DPrintf("Can't place landmine on rock\n");
        return qfalse;
    } else if (trace.surfaceFlags & SURF_GRILL) {
        gi.DPrintf("Can't place landmine on grill\n");
        return qfalse;
    } else if (trace.surfaceFlags & SURF_GLASS) {
        gi.DPrintf("Can't place landmine on glass\n");
        return qfalse;
    } else if (trace.surfaceFlags & SURF_CARPET) {
        gi.DPrintf("Can't place landmine on carpet\n");
        return qfalse;
    }

    if (!(trace.contents & CONTENTS_SOLID)) {
        gi.DPrintf("Can't place landmine on nonsolid things\n");
        return qfalse;
    }

    return qtrue;
}

void PlaceLandmine(const Vector& origin, Entity *owner, const str& model, Weapon *weap)
{
    SpawnArgs        args;
    Listener        *l;
    TriggerLandmine *trigger;

    if (!model.length()) {
        gi.DPrintf("PlaceLandmine : No model specified for PlaceLandmine");
        return;
    }

    args.setArg("model", model.c_str());
    args.setArg("setthread", "global/landmine.scr::steppedOn");
    args.setArg("$defuseThread", "global/landmine.scr::defuse");
    args.setArg("targetname", "landmine");

    l = args.Spawn();
    if (!l) {
        gi.DPrintf("PlaceLandmine model '%s' not found\n", model.c_str());
        return;
    }

    if (!l->inheritsFrom(&TriggerLandmine::ClassInfo)) {
        gi.DPrintf("%s is not of class trigger_landmine\n", model.c_str());
        return;
    }

    trigger = static_cast<TriggerLandmine *>(l);
    trigger->droptofloor(256);
    trigger->ProcessInitCommands();
    trigger->SetDamageable(qtrue);
    if (owner) {
        trigger->edict->r.ownerNum = owner->entnum;
    }

    trigger->setOrigin(origin);
    VectorCopy(trigger->origin, trigger->edict->s.origin2);

    if (owner->isSubclassOf(Player)) {
        if (g_gametype->integer >= GT_TEAM) {
            Player *p = static_cast<Player *>(owner);
            trigger->SetTeam(p->GetTeam());
        } else {
            trigger->SetTeam(0);
        }
    }

    trigger->NewAnim("idle");

    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        if (!owner) {
            weap = NULL;
        } else if (owner->IsDead() || owner == world) {
            weap = NULL;
        }

        if (weap) {
            weap->m_iNumShotsFired++;

            if (owner && owner->IsSubclassOfPlayer() && weap->IsSubclassOfTurretGun()) {
                Player *p = static_cast<Player *>(owner);
                p->m_iNumShotsFired++;
            }
        }
    }
}

Projectile *ProjectileAttack(
    Vector start, Vector dir, Entity *owner, str projectileModel, float fraction, float real_speed, Weapon *weap
)
{
    Event      *ev;
    Projectile *proj = NULL;
    float       newspeed, newlife;
    SpawnArgs   args;
    Entity     *obj;
    float       dot = 0;

    if (!projectileModel.length()) {
        gi.DPrintf("ProjectileAttack : No model specified for ProjectileAttack");
        return NULL;
    }

    // HZM coop [eapass 2026-12-14] a map may give a projectile another tik: level.coop_proj_<name> = "models/...tik"
    // (<name> = the file name, lower case, no extension). The converted disc missions throw the disc's own grenade this way.
    // Nothing set (every other map): the model asked for, as always.
    if (level.Vars()) {
        char szBase[MAX_QPATH];

        COM_StripExtension(COM_SkipPath(projectileModel.c_str()), szBase, sizeof(szBase));
        Q_strlwr(szBase);

        ScriptVariable *pSwap = level.Vars()->GetVariable(str("coop_proj_") + szBase);
        // [eawire 2026-12-17] a script string literal is a VARIABLE_CONSTSTRING: testing VARIABLE_STRING alone
        // skipped every swap the map script set (the walks logged the stock steilhandgranate_ai.tik exploding)
        if (pSwap && (pSwap->GetType() == VARIABLE_STRING || pSwap->GetType() == VARIABLE_CONSTSTRING)
            && pSwap->stringValue().length()) {
            projectileModel = pSwap->stringValue();
        }
    }

    args.setArg("model", projectileModel);
    // Added in 2.0
    //  Set the projectile targetname
    //  so they can be managed from scripts
    args.setArg("targetname", "projectile");

    obj = (Entity *)args.Spawn();

    if (!obj) {
        gi.DPrintf("projectile model '%s' not found\n", projectileModel.c_str());
        return NULL;
    }

    if (obj->isSubclassOf(Projectile)) {
        proj = (Projectile *)obj;
    } else {
        gi.DPrintf("%s is not of class projectile\n", projectileModel.c_str());
    }

    if (!proj) {
        return NULL;
    }

    // Create a new projectile entity and set it off
    proj->setMoveType(MOVETYPE_BOUNCE);
    proj->ProcessInitCommands();
    proj->SetOwner(owner);
    proj->angles          = dir.toAngles();
    proj->charge_fraction = fraction;
    proj->weap            = weap;

    if (!real_speed) {
        if (proj->projFlags & P_CHARGE_SPEED) {
            newspeed = proj->minspeed + (proj->speed - proj->minspeed) * fraction;
        } else {
            newspeed = proj->speed;
        }
    } else {
        newspeed = real_speed;
    }

    if (proj->addownervelocity) {
        dot = DotProduct(owner->velocity, dir);
        if (dot < 0) {
            dot = 0;
        }
    }

    proj->velocity = dir * (newspeed + dot);
    proj->velocity += proj->addvelocity;
    proj->setAngles(proj->angles);
    proj->setSolidType(SOLID_BBOX);

    proj->edict->clipmask = MASK_PROJECTILE;

    proj->setSize(proj->mins, proj->maxs);
    proj->setOrigin(start);
    proj->origin.copyTo(proj->edict->s.origin2);

    if (proj->m_beam) {
        proj->m_beam->setOrigin(start);
        proj->m_beam->origin.copyTo(proj->m_beam->edict->s.origin2);
    }

    if (proj->dlight_radius) {
        G_SetConstantLight(
            &proj->edict->s.constantLight,
            &proj->dlight_color[0],
            &proj->dlight_color[1],
            &proj->dlight_color[2],
            &proj->dlight_radius
        );
    }

    // Calc the life of the projectile
    if (proj->projFlags & P_CHARGE_LIFE) {
        if (g_gametype->integer != GT_SINGLE_PLAYER && proj->dmlife) {
            newlife = proj->dmlife * (1 - fraction);
        } else {
            newlife = proj->life * (1 - fraction);
        }

        if (newlife < proj->minlife) {
            newlife = proj->minlife;
        }
    } else {
        if (g_gametype->integer != GT_SINGLE_PLAYER && proj->dmlife) {
            newlife = proj->dmlife;
        } else {
            newlife = proj->life;
        }
    }

    // Remove the projectile after it's life expires
    ev = new Event(EV_Projectile_Explode);
    proj->PostEvent(ev, newlife);
    proj->m_fExplodeAt = level.time + newlife;
    BotNadeOnSpawn(proj, owner, weap, fraction, newlife, "throw"); // HZM bot telemetry (the ACT)

    proj->NewAnim("idle");

    // If can hit owner clear the owner of this projectile in a second

    if (proj->can_hit_owner) {
        proj->PostEvent(EV_Projectile_ClearOwner, 1);
    }

    if (owner) {
        if (owner->IsDead() || owner == world) {
            // clear the weapon as the owner died
            weap = NULL;
        }
    } else {
        // clear the weapon as there is no owner
        weap = NULL;
    }

    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        if (weap) {
            weap->m_iNumShotsFired++;
            if (owner->IsSubclassOfPlayer() && weap->IsSubclassOfTurretGun()) {
                Player *p = (Player *)owner;
                p->m_iNumShotsFired++;
            }
        }
    }

    return proj;
}

void BulletAttack_Stat(Entity *owner, Entity *target, trace_t *trace, Weapon *weap)
{
    Sentient *targetSen;

    if (!target->IsSubclassOfSentient() || !weap) {
        return;
    }

    targetSen                 = static_cast<Sentient *>(target);
    targetSen->m_iLastHitTime = level.inttime;
    weap->m_iNumHits++;

    switch (trace->location) {
    case HITLOC_HEAD:
    case HITLOC_HELMET:
    case HITLOC_NECK:
        weap->m_iNumHeadShots++;
        break;
    case HITLOC_TORSO_UPPER:
    case HITLOC_TORSO_MID:
    case HITLOC_TORSO_LOWER:
        weap->m_iNumTorsoShots++;
        break;
    case HITLOC_PELVIS:
        weap->m_iNumGroinShots++;
        break;
    case HITLOC_R_ARM_UPPER:
    case HITLOC_R_ARM_LOWER:
    case HITLOC_R_HAND:
        weap->m_iNumRightArmShots++;
        break;
    case HITLOC_L_ARM_UPPER:
    case HITLOC_L_ARM_LOWER:
    case HITLOC_L_HAND:
        weap->m_iNumLeftArmShots++;
        break;
    case HITLOC_R_LEG_UPPER:
    case HITLOC_R_LEG_LOWER:
    case HITLOC_R_FOOT:
        weap->m_iNumRightLegShots++;
        break;
    case HITLOC_L_LEG_UPPER:
    case HITLOC_L_LEG_LOWER:
    case HITLOC_L_FOOT:
        weap->m_iNumLeftLegShots++;
        break;
    default:
        weap->m_iNumTorsoShots++;
        break;
    }

    if (owner && owner->IsSubclassOfPlayer() && weap->IsSubclassOfTurretGun()) {
        Player *p = static_cast<Player *>(owner);

        p->m_iNumHits++;

        switch (trace->location) {
        case HITLOC_HEAD:
        case HITLOC_HELMET:
        case HITLOC_NECK:
            p->m_iNumHeadShots++;
            break;
        case HITLOC_TORSO_UPPER:
        case HITLOC_TORSO_MID:
        case HITLOC_TORSO_LOWER:
            p->m_iNumTorsoShots++;
            break;
        case HITLOC_PELVIS:
            p->m_iNumGroinShots++;
            break;
        case HITLOC_R_ARM_UPPER:
        case HITLOC_R_ARM_LOWER:
        case HITLOC_R_HAND:
            p->m_iNumRightArmShots++;
            break;
        case HITLOC_L_ARM_UPPER:
        case HITLOC_L_ARM_LOWER:
        case HITLOC_L_HAND:
            p->m_iNumLeftArmShots++;
            break;
        case HITLOC_R_LEG_UPPER:
        case HITLOC_R_LEG_LOWER:
        case HITLOC_R_FOOT:
            p->m_iNumRightLegShots++;
            break;
        case HITLOC_L_LEG_UPPER:
        case HITLOC_L_LEG_LOWER:
        case HITLOC_L_FOOT:
            p->m_iNumLeftLegShots++;
            break;
        default:
            p->m_iNumTorsoShots++;
            break;
        }
    }
}

// HZM coop - DEV PROBE (coop_hstest N, default 0, not archived): self-driving headshot-kill
// verification. Every 1.5s while the counter is positive, fire ONE engine-authentic bullet at the
// nearest living enemy actor's head bone, owned by the host player - from a point 80u out on the
// player's side of the head, so the trace hits the head LBD sphere no matter where the player
// stands. Exercises the FULL chain a real trigger pull uses: BulletAttack -> Damage ->
// pain-handler overkill -> confirmed-kill cue + CoopHeadshotKillFx -> CGM flesh/tracer messages ->
// the cgame UV-wound funnel -> helmet pop. Counter decrements per shot; probe recipe pattern =
// coop_helmtest / coop_maptest. Driven via rcon; logs ^~^~^ HSTEST per shot.
void CoopHeadshotTestTick(void)
{
    static cvar_t *pHT = NULL;
    static float   fNext;
    Player        *player = NULL;
    Entity        *e;
    Actor         *best      = NULL;
    float          fBestDist = 999999.0f;
    int            i;
    int            tagnum;
    orientation_t  tagOr;

    if (!pHT) {
        pHT = gi.Cvar_Get("coop_hstest", "0", 0);
    }
    if (pHT->integer <= 0) {
        return;
    }
    if (level.time < fNext) {
        return;
    }
    fNext = level.time + 1.5f;

    for (i = 0; i < game.maxclients; i++) {
        if (g_entities[i].inuse && g_entities[i].client && g_entities[i].entity) {
            player = (Player *)g_entities[i].entity;
            break;
        }
    }
    if (!player || player->IsDead()) {
        gi.Printf("^~^~^ HSTEST armed but no live player yet (player=%d)\n", player ? 1 : 0);
        return;
    }

    for (e = findradius(NULL, player->origin, 4096); e; e = findradius(e, player->origin, 4096)) {
        if (!e->IsSubclassOfActor() || e->IsDead() || e->health <= 0) {
            continue;
        }
        // dormant / not-yet-activated spawner actors sit non-solid with full health - bullets
        // pass straight through them (observed live: 6 volleys through a static head, health
        // untouched). Only target actors a real bullet can actually hit.
        if (e->getSolidType() == SOLID_NOT || e->takedamage == DAMAGE_NO) {
            continue;
        }
        if (static_cast<Sentient *>(e)->m_Team == static_cast<Sentient *>(player)->m_Team) {
            continue;
        }
        float d = (e->origin - player->origin).length();
        if (d < fBestDist) {
            fBestDist = d;
            best      = static_cast<Actor *>(e);
        }
    }
    if (!best) {
        gi.Printf("^~^~^ HSTEST no living enemy actor within 4096u - waiting\n");
        return;
    }

    // aim at the head: prefer the animated head bone, but a far / never-rendered actor can
    // return a STALE tag thousands of units from its real origin (observed live: a running
    // enemy's tag stayed frozen at its spawn pose and 7 shots flew into dirt) - fall back to
    // the origin-derived eye position whenever the tag diverges from the body.
    Vector headPos;
    tagnum = gi.Tag_NumForName(best->edict->tiki, "Bip01 Head");
    if (tagnum >= 0) {
        best->GetTagPositionAndOrientation(tagnum, &tagOr);
        headPos = Vector(tagOr.origin);
    }
    if (tagnum < 0 || (headPos - best->origin).length() > 128.0f) {
        headPos = best->EyePosition();
    }
    Vector toPlayer = player->centroid - headPos;
    if (toPlayer.length() < 32.0f) {
        toPlayer = Vector(64, 0, 8);
    }
    toPlayer.normalize();

    // anchor-warp the host next to the victim FIRST, eyes on the head (aicombat driver
    // pattern; run the harness host in noclip so placement never embeds/falls), so every
    // feedback channel actually renders on the host's screen: UV stamps need the victim's
    // surfaces SKINNED by the client, and the acceptance bar is VISIBLE feedback.
    {
        Vector anchor = headPos + toPlayer * 140.0f;
        player->setOrigin(anchor);
        player->velocity = vec_zero;
        Vector vLook = headPos - anchor;
        player->SetViewAngles(vLook.toAngles());
    }

    // bullet start = first CLEAR point within 80u of the head toward the (warped) player.
    // The naive headPos + dir*80 can sit inside a dune/building when the victim hugs cover -
    // observed as whole volleys swallowed by terrain with no flesh hit.
    trace_t ct = G_Trace(
        headPos, vec_zero, vec_zero, headPos + toPlayer * 80.0f, best, MASK_SHOT, false, "hstest-start"
    );
    Vector  start = Vector(ct.endpos) - toPlayer * 2.0f;
    Vector  dir   = toPlayer * -1.0f;
    Weapon *weap  = player->GetActiveWeapon(WEAPON_MAIN);

    gi.Printf(
        "^~^~^ HSTEST shot -> ent=%d model=%s org=(%.0f %.0f %.0f) head=(%.0f %.0f %.0f) start=(%.0f %.0f %.0f) "
        "clear=%.2f dist=%.0f remaining=%d\n",
        best->entnum, best->model.c_str(), best->origin.x, best->origin.y, best->origin.z, headPos.x, headPos.y,
        headPos.z, start.x, start.y, start.z, ct.fraction, fBestDist, pHT->integer - 1
    );
    // damage 2000: one-shot lethal through BOTH kill paths - a worn helmet absorbs 90%
    // (2000 -> 200 real HP damage = pain-handler overkill kill), a bare head multiplies
    // (2000 x 4-5 >= the 5000 aihandler buffer = direct engine kill) - so the 10-kill run
    // exercises the confirmed-kill hook on the script AND the engine path.
    float fPrevHealth = best->health;
    BulletAttack(
        start, start, dir, vec_zero, vec_zero, 512.0f, 2000.0f, 1, 0.0f, DAMAGE_BULLET, MOD_BULLET, vec_zero, 1,
        player, 0, NULL, 0.0f, 0.0f, 0.0f, weap, 1.0f
    );
    gi.Printf(
        "^~^~^ HSTEST post ent=%d health=%.0f dead=%d\n", best->entnum, best->health, best->IsDead() ? 1 : 0
    );

    // consume a counter tick only when the bullet actually CONNECTED (kill, or health moved
    // before the pain handler restores the 5000 buffer) - a swallowed volley retries instead
    // of silently burning the run
    if (best->IsDead() || best->health < fPrevHealth) {
        gi.cvar_set("coop_hstest", va("%d", pHT->integer - 1));
    }
}



// ============================================================================================
// HZM coop [user 2026-08-24] ENGAGEMENT-DISTANCE HISTOGRAM  (coop_shotdist)
// ============================================================================================
// The caliber falloff curves were set from judgement, not from this game. Nobody knows the range
// players actually fight at here, and that decides whether ANY distance system is worth having:
// at 25 m every WW2 round drops under 5 cm and every falloff curve is still near 1.0, so if these
// maps are fought inside 30 m the whole direction is an elaborate no-op and the honest move is to
// revert the aggressive falloff rather than add bullet drop on top of it.
//
// So: measure first. This counts every bullet that CONNECTS with a damageable entity, bucketed by
// range and weapon class, split player-fired vs AI-fired.
//
// LIMITATION, stated rather than discovered later: this samples HITS, not shots. Rounds that miss
// are not counted, so a class that sprays and misses at range is under-represented. That is the
// right bias for calibrating FALLOFF and DROP (both only ever act on a round that connects), but
// it is the wrong statistic for 'how far away do players open fire'. Do not reuse it for that.
//
// Accumulates in memory and prints only on demand - bug-2012 is the standing warning about a probe
// whose own logging perturbs the thing it measures.
#define COOP_SD_CLASSES 6
#define COOP_SD_BUCKETS 12
static int   s_coopSdHist[2][COOP_SD_CLASSES][COOP_SD_BUCKETS]; // [isPlayer][class][bucket]
static int   s_coopSdTotal[2];
static float s_coopSdSum[2][COOP_SD_CLASSES];   // running sum of metres, for a mean
static float s_coopSdMax[2][COOP_SD_CLASSES];

// bucket upper bounds in METRES; the last bucket is everything beyond
static const float s_coopSdEdge[COOP_SD_BUCKETS] = {
    5.f, 10.f, 15.f, 20.f, 30.f, 40.f, 50.f, 75.f, 100.f, 150.f, 200.f, 1e9f
};
static const char *s_coopSdClassName[COOP_SD_CLASSES] = {
    "pistol", "rifle", "smg", "mg", "heavy", "other"
};

static int CoopSdClassIndex(Weapon *weap)
{
    int c;

    if (!weap) {
        return 5;
    }
    c = weap->GetWeaponClass();
    if (c & WEAPON_CLASS_PISTOL) { return 0; }
    if (c & WEAPON_CLASS_RIFLE)  { return 1; }
    if (c & WEAPON_CLASS_SMG)    { return 2; }
    if (c & WEAPON_CLASS_MG)     { return 3; }
    if (c & WEAPON_CLASS_HEAVY)  { return 4; }
    return 5;
}

void CoopShotDistRecord(Weapon *weap, Entity *owner, float distUnits, float rangeUnits)
{
    static cvar_t *pOn = NULL;
    int            iPly, iCls, b;
    float          m;

    if (!pOn) { pOn = gi.Cvar_Get("coop_shotDist", "1", CVAR_ARCHIVE); }
    if (!pOn->integer) { return; }

    // ANOMALY GUARD. vTraceEnd is always start + dir*range, so a recorded distance CANNOT exceed
    // range - yet a 232 m hit appeared on m3l1b with a 4000 u (102 m) weapon. Rather than reason
    // about which of the two BulletAttack callers or the 5-layer penetration continuation did it,
    // print the actual numbers the one time it happens. An unexplained sample would otherwise
    // quietly widen the tail that this whole histogram exists to measure.
    if (rangeUnits > 0.0f && distUnits > rangeUnits * 1.05f) {
        static int s_nWarn = 0;
        if (s_nWarn < 8) {
            s_nWarn++;
            gi.Printf("^~^~^ SHOTDIST ANOMALY dist=%.0fu (%.1fm) > range=%.0fu  weap=%s owner=%s\n",
                      distUnits, distUnits / 39.37f, rangeUnits,
                      (weap && weap->model.length()) ? weap->model.c_str() : "<none>",
                      owner ? owner->getClassname() : "<none>");
        }
    }

    iPly = (owner && owner->IsSubclassOfPlayer()) ? 1 : 0;
    iCls = CoopSdClassIndex(weap);
    m    = distUnits / 39.37f; // 1 world unit ~ 1 inch

    for (b = 0; b < COOP_SD_BUCKETS; b++) {
        if (m <= s_coopSdEdge[b]) { break; }
    }
    if (b >= COOP_SD_BUCKETS) { b = COOP_SD_BUCKETS - 1; }

    s_coopSdHist[iPly][iCls][b]++;
    s_coopSdTotal[iPly]++;
    s_coopSdSum[iPly][iCls] += m;
    if (m > s_coopSdMax[iPly][iCls]) { s_coopSdMax[iPly][iCls] = m; }
}

void CoopShotDistDump(void)
{
    int   iPly, c, b, n;
    char  line[512];

    gi.Printf("^~^~^ SHOTDIST begin (hits on damageable entities, bucketed by metres)\n");
    for (iPly = 1; iPly >= 0; iPly--) {
        gi.Printf("^~^~^ SHOTDIST --- %s --- %d hit(s)\n",
                  iPly ? "PLAYER-FIRED" : "AI-FIRED", s_coopSdTotal[iPly]);
        if (!s_coopSdTotal[iPly]) { continue; }
        gi.Printf("^~^~^ SHOTDIST %-7s %5s%5s%5s%5s%5s%5s%5s%5s%5s%5s%5s%5s  mean   max\n",
                  "class", "<5", "10", "15", "20", "30", "40", "50", "75", "100", "150", "200", "+");
        for (c = 0; c < COOP_SD_CLASSES; c++) {
            n = 0;
            for (b = 0; b < COOP_SD_BUCKETS; b++) { n += s_coopSdHist[iPly][c][b]; }
            if (!n) { continue; }
            {
                int len = 0;
                len += Com_sprintf(line + len, sizeof(line) - len, "^~^~^ SHOTDIST %-7s", s_coopSdClassName[c]);
                for (b = 0; b < COOP_SD_BUCKETS; b++) {
                    len += Com_sprintf(line + len, sizeof(line) - len, "%5d", s_coopSdHist[iPly][c][b]);
                }
                Com_sprintf(line + len, sizeof(line) - len, "  %5.1f %5.1f",
                            s_coopSdSum[iPly][c] / (float)n, s_coopSdMax[iPly][c]);
                gi.Printf("%s\n", line);
            }
        }
    }
    gi.Printf("^~^~^ SHOTDIST end\n");
}

void CoopShotDistReset(void)
{
    memset(s_coopSdHist, 0, sizeof(s_coopSdHist));
    memset(s_coopSdTotal, 0, sizeof(s_coopSdTotal));
    memset(s_coopSdSum, 0, sizeof(s_coopSdSum));
    memset(s_coopSdMax, 0, sizeof(s_coopSdMax));
    gi.Printf("^~^~^ SHOTDIST reset\n");
}
// ============================================================================================
// HZM coop [user 2026-08-24] CALIBERS + RANGE DAMAGE FALLOFF
// ============================================================================================
// Two gaps, and they are really one system, so they are built as one.
//
// 1. THERE WAS NO DAMAGE FALLOFF AT ALL. `bulletrange` is NOT a damage range - the tik comments
//    say so plainly ("the range at which bulletspread is applied") and the code agrees: it is the
//    trace length and the reference distance the spread offsets are measured at
//    (`vTraceEnd = start + dir*range + right*spread.x ...`). 371 of 551 weapons ship 4000 for it.
//    So a Thompson hit exactly as hard at 100 m as at 5 m, and nothing except spread distinguished
//    an SMG from a rifle at distance.
//
// 2. THERE WERE NO CALIBERS. Measured across every weapon tik in main/mainta/maintt: of the 245
//    that declare penetration, 244 use `throughmetal 8` and 236 use `throughwood 24`. A Colt .45
//    and a BAR punched cover identically. 306 more declare neither, so their penetration was 0.
//
// A caliber IS a falloff profile plus a penetration power, so one table carries both. Rows are
// searched in order: a per-weapon row (substring of the tik path) wins, otherwise the first row
// matching the weapon CLASS. Untabled and unmatched weapons are left completely alone.
//
// Units are world units (~1 inch), so 4000 ~ 100 m. Damage scales linearly from 1.0 at nearR down
// to farFrac at farR, then holds flat - never to zero, because a round that reaches you should
// still hurt, and a hard cutoff is the thing that makes ranged combat feel arbitrary.
typedef struct {
    const char *tik;     // substring of the weapon model path; NULL = a class-default row
    int         wclass;  // WEAPON_CLASS_* (only consulted on class-default rows)
    float       nearR;   // full damage at or inside this
    float       farR;    // farFrac damage at or beyond this
    float       farFrac; // damage multiplier once past farR
    float       penWood; // caliber penetration; 0 = leave the tiki value alone
    float       penMetal;
} coopCaliber_t;

// [user 2026-08-24] farR CLAMPED TO <= 4000 UNITS AFTER MEASURING. Direct fire cannot exceed the
// weapon's own bulletrange - BulletAttack traces `start + dir*range` and NO weapon in the trilogy
// declares more than 4000 (~102 m; 371 of 551 sit exactly there). Several rows were originally
// written with farR of 6000-8000, i.e. 152-203 m, which is UNREACHABLE: those weapons could never
// arrive at their floor and their falloff was quietly doing a fraction of the intended work. The
// rifle row was the worst - farR 6000 meant it only ever reached ~0.88 instead of its 0.75 floor.
static const coopCaliber_t s_coopCalibers[] = {
    // ---- per-weapon rows. Substring match, so skin/finish variants inherit for free ----
    // (thompsonsmg_camo_woodland.tik still matches "thompson"), which is the same variant
    // normalisation problem bug-2011 solved client-side with CoopStripSkinSuffix.
    // VERIFIED 2026-08-24 by matching every row against all 551 weapon tik paths in
    // main/mainta/maintt, in this same first-match-wins order. Two rows were DEAD on the first
    // pass and are gone: "bren" (no Bren ships at all) and "stg44" (the StG 44 ships as mp44.tik,
    // so the mp44 row below already covers it - do NOT re-add stg44 thinking it is uncovered).
    // "bar" was the collision risk and is clean: it matches 13 BAR files and never barrel/bazooka.
    {"shotgun",      0,  260, 1100, 0.12f,  6.0f,  1.0f}, // buckshot: lethal close, useless far
    {"bar",          0, 2400, 3800, 0.78f, 40.0f, 15.0f}, // .30-06 automatic rifle
    {"johnson_m1941",0, 2400, 3800, 0.78f, 40.0f, 15.0f}, // .30-06 LMG, same role as the BAR
    {"dp28",         0, 2400, 3800, 0.78f, 40.0f, 15.0f}, // 7.62x54R LMG - full-power round
    {"springfield",  0, 3000, 4000, 0.90f, 44.0f, 18.0f}, // scoped .30-06
    {"kar98sniper",  0, 3000, 4000, 0.90f, 42.0f, 17.0f}, // plain kar98 is NOT matched - class rifle
    {"enfieldsniper",0, 3000, 4000, 0.90f, 42.0f, 17.0f},
    {"mosin",        0, 2600, 3900, 0.80f, 40.0f, 16.0f}, // long barrel, but a line rifle not a sniper
    {"mp44",         0, 1600, 3800, 0.60f, 26.0f,  9.0f}, // 7.92 Kurz: between SMG and rifle. ALSO the StG44.
    {"carbine",      0, 1700, 3600, 0.62f, 26.0f,  9.0f}, // .30 Carbine is NOT a full-power rifle round
    {"thompson",     0,  800, 2600, 0.36f, 18.0f,  5.0f}, // .45 ACP: heavy, slow, sheds energy fastest
    {"ppsh",         0, 1100, 3400, 0.50f, 22.0f,  7.0f}, // 7.62x25: the fastest pistol round here
    {"mauser_c96",   0,  900, 2800, 0.55f, 20.0f,  6.0f}, // 7.63x25 carbine-ish pistol
    {"30cal",        0, 2200, 3800, 0.74f, 38.0f, 14.0f},
    {"mg42",         0, 2200, 3800, 0.74f, 38.0f, 14.0f},
    {"panzerschreck",0, 4000, 9000, 0.95f,  0.0f,  0.0f},

    // ---- class defaults ----
    {NULL, WEAPON_CLASS_PISTOL,  600, 2400, 0.45f, 16.0f,  5.0f},
    {NULL, WEAPON_CLASS_SMG,     900, 3000, 0.42f, 20.0f,  6.0f},
    {NULL, WEAPON_CLASS_RIFLE,  2200, 3800, 0.75f, 34.0f, 12.0f},
    {NULL, WEAPON_CLASS_MG,     1800, 3600, 0.66f, 30.0f, 10.0f},
    {NULL, WEAPON_CLASS_HEAVY,  2400, 3900, 0.88f, 48.0f, 20.0f},
};

// Resolve once per fire event, never per bullet - a shotgun fires 12 pellets through this.
static const coopCaliber_t *CoopFindCaliber(Weapon *weap)
{
    const char *pModel;
    int         wclass, i;
    size_t      n = sizeof(s_coopCalibers) / sizeof(s_coopCalibers[0]);

    if (!weap) {
        return NULL;
    }
    pModel = weap->model.c_str();
    wclass = weap->GetWeaponClass();

    if (pModel && *pModel) {
        for (i = 0; i < (int)n; i++) {
            if (s_coopCalibers[i].tik && strstr(pModel, s_coopCalibers[i].tik)) {
                return &s_coopCalibers[i];
            }
        }
    }
    for (i = 0; i < (int)n; i++) {
        if (!s_coopCalibers[i].tik && (wclass & s_coopCalibers[i].wclass)) {
            return &s_coopCalibers[i];
        }
    }
    return NULL; // untabled: behave exactly as before
}

// One line per DISTINCT weapon, on coop_caliberDebug 1. This exists because the whole table hangs
// on weap->model actually being the tik path server-side - playerbot.cpp:1102 feeds it straight to
// `use "%s"`, so it should be - and "should be" is exactly the assumption that has cost this project
// its worst days. If the row column reads CLASS for a gun that has its own row, the substring never
// matched and every per-weapon caliber is silently inert.
static void CoopCaliberDebug(Weapon *weap, const coopCaliber_t *cal)
{
    static cvar_t *pDbg = NULL;
    static char    s_seen[16][64];
    static int     s_nSeen = 0;
    const char    *pModel;
    int            i;

    if (!pDbg) { pDbg = gi.Cvar_Get("coop_caliberDebug", "0", 0); }
    if (!pDbg->integer || !weap) { return; }
    pModel = weap->model.c_str();
    if (!pModel || !*pModel) { pModel = "<EMPTY MODEL - table cannot match>"; }
    for (i = 0; i < s_nSeen; i++) {
        if (!strcmp(s_seen[i], pModel)) { return; }
    }
    if (s_nSeen < 16) { Q_strncpyz(s_seen[s_nSeen++], pModel, 64); }
    if (cal) {
        gi.Printf("^~^~^ CALIBER %s class=0x%x row=%s near=%.0f far=%.0f farFrac=%.2f wood=%.0f metal=%.0f\n",
                  pModel, weap->GetWeaponClass(), cal->tik ? cal->tik : "CLASS",
                  cal->nearR, cal->farR, cal->farFrac, cal->penWood, cal->penMetal);
    } else {
        gi.Printf("^~^~^ CALIBER %s class=0x%x row=NONE - untabled, unchanged\n",
                  pModel, weap->GetWeaponClass());
    }
}

// 1.0 inside nearR, easing to farFrac at farR, flat after. Never returns 0.
static float CoopCaliberFalloff(const coopCaliber_t *cal, float dist)
{
    float t, f;

    if (!cal || cal->farR <= cal->nearR) {
        return 1.0f;
    }
    if (dist <= cal->nearR) {
        return 1.0f;
    }
    if (dist >= cal->farR) {
        return cal->farFrac;
    }
    t = (dist - cal->nearR) / (cal->farR - cal->nearR);
    f = 1.0f - t * (1.0f - cal->farFrac);
    return f;
}
float BulletAttack(
    Vector  start,
    Vector  vBarrel,
    Vector  dir,
    Vector  right,
    Vector  up,
    float   range,
    float   damage,
    int     bulletlarge,
    float   knockback,
    int     dflags,
    int     meansofdeath,
    Vector  spread,
    int     count,
    Entity *owner,
    int     iTracerFrequency,
    int    *piTracerCount,
    float   bulletthroughwood,
    float   bulletthroughmetal,
    float   bulletthroughany,
    Weapon *weap,
    float   tracerspeed
)
{
    Vector  vDir;
    Vector  vTmpEnd;
    Vector  vOldTmpEnd;
    Vector  vTraceStart;
    Vector  vTraceEnd;
    int     i;
    int     iTravelDist;
    trace_t trace;
    Entity *ent;
    Entity *newowner;
    //Entity        *tmpSkipEnt;
    float    damage_total = 0;
    float    original_value;
    qboolean bBulletDone;
    qboolean bThroughThing;
    int      iContinueCount;
    vec3_t   vEndArray[64];
    int      iTracerCount = 0;
    int      iNumHit;
    int      lastSurfaceFlags;
    float    bulletdist;
    float    newdamage;
    float    throughThingFrac;
    float    oldfrac;
    int      bulletbits;

    lastSurfaceFlags = 0;
    iNumHit          = 0;
    int iCoopFoeHits = 0; // [squadatk] hits on a sentient of the other side (coop_aiShotLog)

    // HZM coop [aircraft 2026-10-05] shootable coop aircraft: a ray-vs-sphere test that does not stop at the sky
    // brush and does not depend on the scaled-down model's tiny link box (scriptslave.cpp).
    G_HZM_AircraftBulletHits(start, dir, range, damage, count, dflags, meansofdeath, owner, weap);

    // HZM coop [user 2026-08-25] PLAYER SUPPRESSION - the inverse of the block below. An ENEMY round
    // cracking past a player feeds that player's server-side stress, which now widens their weapon
    // spread (Player::TickCoopStress / coop_stressSpread). Until this, stress moved the view weapon and
    // nothing else: "the gun obviously shakes a lot, but the actual crosshair is steady which means its
    // still practically perfect aim".
    //
    // CLOSEST APPROACH TO THE PATH, not a radius around the impact. The AI block below uses
    // findradius(endpos) because "shots landing near me" is the right cue for an actor; the player cue
    // is the CRACK OF A ROUND GOING PAST, which is what the client already reports (cg_parsemsg.cpp
    // computes closest approach and spikes the FX by (1 - dist/255) * 0.75). Reusing that exact curve
    // keeps the screen effect and the accuracy penalty rising together, so the player can SEE the thing
    // costing them their aim instead of being quietly nerfed.
    //
    // BulletAttack only - FakeBulletAttack fires cosmetic rounds that do no damage and must not suppress.
    if (owner && !owner->IsSubclassOfPlayer()) {
        static cvar_t *pPsOn = gi.Cvar_Get("coop_stressSuppress", "1", CVAR_ARCHIVE);
        if (pPsOn->integer) {
            static cvar_t *pPsR = gi.Cvar_Get("coop_stressSuppressRadius", "255", CVAR_ARCHIVE);
            float   rad  = (pPsR->value > 1.0f) ? pPsR->value : 255.0f;
            Vector  vAim = dir;
            trace_t sTr;
            int     i;

            vAim.normalize();
            sTr = G_Trace(start, vec_zero, vec_zero, start + vAim * range, owner, MASK_SHOT_TRIG, false,
                          "CoopPlayerSuppress", true);
            {
                Vector vSeg  = Vector(sTr.endpos) - start;
                float  fLen2 = vSeg * vSeg;

                for (i = 0; i < game.maxclients; i++) {
                    gentity_t *pe = &g_entities[i];
                    Player    *pl;
                    Vector     vTo;
                    float      t, d;

                    if (!pe->client || !pe->inuse || !pe->entity) {
                        continue;
                    }
                    pl = (Player *)pe->entity;
                    if (pl == owner || pl->health <= 0 || pl->deadflag) {
                        continue;
                    }

                    // project the player's centre onto the bullet segment, clamped to its ends
                    vTo = pl->centroid - start;
                    t   = (fLen2 > 0.001f) ? ((vTo * vSeg) / fLen2) : 0.0f;
                    if (t < 0.0f) { t = 0.0f; } else if (t > 1.0f) { t = 1.0f; }
                    d = (vTo - vSeg * t).length();

                    if (d < rad) {
                        pl->CoopAddSuppression((1.0f - (d / rad)) * 0.75f);
                        pl->CoopCoverDangerFrom(owner, MOD_BULLET); // [covaware] auto cover: he is being shot at
                    }
                }
            }
        }
    }
    if (owner && owner->IsSubclassOfPlayer()) {
        static_cast<Player *>(owner)->CoopCoverOwnShot(); // [covaware] auto cover: he is shooting
    }
    // HZM coop - REACTIVE SUPPRESSION: when a PLAYER's shot lands near ENEMY AI, briefly degrade their aim
    // (sets m_fSuppressTime; the penalty is applied in actor.cpp's aim code) so they keep their head down /
    // spray and you can push or flank. One trace + one radius scan per fire event (cheap). Friendly AI are
    // skipped via the team check. coop_aiSuppress 0 = off.
    if (owner && owner->IsSubclassOfPlayer()) {
        static cvar_t *pSupOn = gi.Cvar_Get("coop_aiSuppress", "1", CVAR_ARCHIVE);
        if (pSupOn->integer) {
            static cvar_t *pSupR = gi.Cvar_Get("coop_aiSuppressRadius", "150", CVAR_ARCHIVE);
            static cvar_t *pSupT = gi.Cvar_Get("coop_aiSuppressTime", "1.5", CVAR_ARCHIVE);
            int     ownTeam = static_cast<Sentient *>(owner)->m_Team;
            float   rad     = (pSupR->value > 1.0f) ? pSupR->value : 150.0f;

            // [weight 13] a round from something heavy is more frightening to be near, so it keeps
            // more heads down. This is the PLAYER-fires-at-AI path, which is the one where the
            // player's own weapon is the right thing to scale by - an earlier attempt patched the
            // enemy-fire-suppresses-player block by mistake, where it would have meant nothing.
            {
                static cvar_t *pHS = NULL;
                if (!pHS) { pHS = gi.Cvar_Get("coop_heftSuppress", "0.6", CVAR_ARCHIVE); }
                rad *= 1.0f + static_cast<Player *>(owner)->CoopActiveHeft() * pHS->value;
            }
            Vector  vAim    = dir;
            trace_t sTr;
            Entity *e;

            vAim.normalize();
            sTr = G_Trace(start, vec_zero, vec_zero, start + vAim * range, owner, MASK_SHOT_TRIG, false, "AISuppress", true);
            for (e = findradius(NULL, Vector(sTr.endpos), rad); e; e = findradius(e, Vector(sTr.endpos), rad)) {
                if (e != owner && e->IsSubclassOfActor() && e->health > 0
                    && static_cast<Sentient *>(e)->m_Team != ownTeam) {
                    static_cast<Actor *>(e)->m_fSuppressTime = level.time + pSupT->value;
                    // [user 2026-08-18] export the moment to script (precedent g_client.cpp:818):
                    // m_fSuppressTime itself is invisible to the script VM, and the suppression-
                    // reactive dive/prone lives script-side where the anim machinery is proven.
                    e->Vars()->SetVariable("coop_suppressedAt", level.time);
                }
            }
        }
    }

    if (g_protocol >= protocol_e::PROTOCOL_MOHTA_MIN) {
        bulletbits = 2;
    } else {
        bulletlarge = damage >= 41.f;
        bulletbits  = 1;
    }

    if (count > 63) {
        count = 63;
    }

    if (!owner || owner->IsDead() || owner == world) {
        weap = NULL;
    }

    // HZM coop - SMG WALL-PUNCH: a small % of player-fired SMG rounds punch THROUGH any surface (not just the
    // soft/wood/metal the weapon is normally rated for). We raise bulletthroughany for this fire event when the
    // roll hits, and the existing penetration loop (the `bulletthroughany > 0` branch, capped at 5 layers)
    // carries the round through walls with the normal distance-based damage falloff. Player-only so enemies
    // can't wallbang you. coop_smgPenetrate 0 = off; Chance = per-shot probability; Power = punch strength
    // (higher = less damage lost through the wall).
    if (weap && owner && owner->IsSubclassOfPlayer() && (weap->GetWeaponClass() & WEAPON_CLASS_SMG)) {
        static cvar_t *pSmgOn = gi.Cvar_Get("coop_smgPenetrate", "1", CVAR_ARCHIVE);
        if (pSmgOn->integer) {
            static cvar_t *pSmgCh  = gi.Cvar_Get("coop_smgPenetrateChance", "0.1", CVAR_ARCHIVE);
            static cvar_t *pSmgPow = gi.Cvar_Get("coop_smgPenetratePower", "8", CVAR_ARCHIVE);
            if (G_Random() < pSmgCh->value) {
                float pw = pSmgPow->value;
                if (pw < 1.0f) { pw = 1.0f; }
                if (bulletthroughany < pw) {
                    bulletthroughany = pw;
                }
            }
        }
    }

    // HZM coop [user 2026-08-24] CALIBER PENETRATION. Resolve the row once for this whole fire
    // event (a shotgun sends 12 pellets through the loop below) and let it replace the tiki's
    // penetration numbers. Overriding authored data is normally wrong, but here the authored data
    // is two constants repeated across the entire arsenal - 244 of 245 weapons at throughmetal 8 -
    // so there is nothing to preserve, and 306 tiks declare none at all, which reads as 0 = cannot
    // penetrate anything. coop_caliber 0 restores the tiki values exactly.
    {
        static cvar_t *pCal = NULL;
        if (!pCal) { pCal = gi.Cvar_Get("coop_caliber", "1", CVAR_ARCHIVE); }
        if (pCal->integer) {
            const coopCaliber_t *cal = CoopFindCaliber(weap);
            CoopCaliberDebug(weap, cal);
            if (cal) {
                if (cal->penWood  > 0.0f) { bulletthroughwood  = cal->penWood; }
                if (cal->penMetal > 0.0f) { bulletthroughmetal = cal->penMetal; }
            }
        }
    }

    // HZM coop - PLAYER RIFLE ACCURACY: tighten the PLAYER's own rifle bullet spread without touching enemy AI,
    // who fire the same rifle models. Player-only (IsSubclassOfPlayer) + rifle-class-only so SMGs/pistols are
    // unaffected. coop_playerRifleSpread < 1 = tighter grouping (0.5 = half spread; set 1 to disable). spread is
    // passed BY VALUE so scaling it here only affects this fire event.
    if (weap && owner && owner->IsSubclassOfPlayer() && (weap->GetWeaponClass() & WEAPON_CLASS_RIFLE)) {
        static cvar_t *pRifleAcc = gi.Cvar_Get("coop_playerRifleSpread", "0.5", CVAR_ARCHIVE);
        float rsc = pRifleAcc->value;
        if (rsc < 0.0f) { rsc = 0.0f; }
        if (rsc != 1.0f) {
            spread.x *= rsc;
            spread.y *= rsc;
        }
    }

    for (i = 0; i < count; i++) {
        trace_t tracethrough;

        vTraceEnd = start + (dir * range) + (right * grandom() * spread.x) + (up * grandom() * spread.y);

        vDir = vTraceEnd - start;

        VectorNormalizeFast(vDir);
        {
            // HZM coop [recoil] coop_recoilDebug 1: every player round's real direction (after spread), for the impact sheets
            static cvar_t *pRpDbg = NULL;
            if (!pRpDbg) { pRpDbg = gi.Cvar_Get("coop_recoilDebug", "0", 0); }
            if (pRpDbg->integer && owner && owner->IsSubclassOfPlayer()) {
                Vector vA = vDir.toAngles();
                gi.Printf("^~^~^ RECOILSHOT t=%.3f pitch=%.3f yaw=%.3f from=%.1f\n", level.time, vA[0], vA[1],
                          start.z - owner->origin.z);
                if (pRpDbg->integer == 4 && owner->client) {
                    // [omahawater] 4: where it starts and what it meets first, with the clock of the client's own command
                    trace_t hit = G_Trace(start, vec_zero, vec_zero, start + vDir * 4000.0f, owner, MASK_SHOT_TRIG, false, "recoilDebug", true);
                    gi.Printf("^~^~^ SHOTHIT ent=%d cmd=%d org %.2f %.2f %.2f start %.2f %.2f %.2f hit %.2f %.2f %.2f on %d %s\n", owner->entnum,
                              owner->client->ps.commandTime, owner->origin.x, owner->origin.y, owner->origin.z, start.x, start.y, start.z, hit.endpos[0],
                              hit.endpos[1], hit.endpos[2], hit.entityNum, (hit.ent && hit.ent->entity) ? hit.ent->entity->TargetName().c_str() : "-");
                }
            } else if (pRpDbg->integer >= 2 && owner && owner->IsSubclassOfActor() && i == 0) {
                // [real rof] coop_recoilDebug 2: every AI round too, so the measured rate can be compared with a player's
                gi.Printf("^~^~^ AISHOT t=%.3f ent=%d weap=%s\n", level.time, owner->entnum,
                          weap ? weap->GetItemName() : "?");
            }
        }

        iContinueCount = 0;
        iTravelDist    = 0;
        bBulletDone    = qfalse;
        bThroughThing  = qfalse;
        qboolean bPenetratedAny = qfalse; // HZM coop - wallbang: set once this round passes through any solid
        newowner       = owner;
        newdamage      = damage;

        while (!bBulletDone && iTravelDist < MAX_TRAVEL_DIST) {
            iTravelDist += MAX_TRAVEL_DIST;
            vTraceStart = start;
            vTraceEnd   = start + vDir * iTravelDist;
            vOldTmpEnd  = vTraceStart;

            memset(&trace, 0, sizeof(trace_t));

            oldfrac = -1;

            while (trace.fraction < 1.0f) {
                Vector vDeltaTrace;

                trace = G_Trace(
                    vTraceStart, vec_zero, vec_zero, vTraceEnd, newowner, MASK_SHOT_TRIG, false, "BulletAttack", true
                );

                vTmpEnd = trace.endpos;

                if (bThroughThing) {
                    bThroughThing = qfalse;
                    bPenetratedAny = qtrue; // HZM coop - wallbang: this round has punched through a solid

                    tracethrough = G_Trace(
                        vTmpEnd,
                        vec_zero,
                        vec_zero,
                        vTraceStart + vDir * -4,
                        newowner,
                        MASK_SHOT,
                        qfalse,
                        "BulletAttack2",
                        qtrue
                    );

                    if (!(tracethrough.surfaceFlags & (SURF_FOLIAGE | SURF_GLASS | SURF_PUDDLE | SURF_PAPER))
                        && (!(tracethrough.surfaceFlags & SURF_WOOD) || !bulletthroughwood)
                        && (!(tracethrough.surfaceFlags & (SURF_GRILL | SURF_METAL)) || !bulletthroughmetal)
                        && bulletthroughany <= 0.0f) {
                        vTmpEnd        = vTraceStart + vDir * -4;
                        trace.fraction = 1.f;
                        bBulletDone    = qtrue;

                        if (g_showbullettrace->integer) {
                            bThroughThing = qtrue;
                        }
                        break;
                    }

                    // HZM coop: unified per-surface penetration power. Wood uses bulletthroughwood,
                    // metal/grill uses bulletthroughmetal, and ANY other (untyped/rock/concrete) surface
                    // uses bulletthroughany (the "punch through any hard material" power). Averaging the
                    // entry/exit surface powers reproduces the stock wood/metal math exactly while
                    // extending it to arbitrary materials. Guards keep it divide-by-zero safe.
                    {
                        float powLast = (lastSurfaceFlags & SURF_WOOD)            ? bulletthroughwood
                                      : ((lastSurfaceFlags & (SURF_GRILL | SURF_METAL)) ? bulletthroughmetal : 0.f);
                        float powCur  = (tracethrough.surfaceFlags & SURF_WOOD)   ? bulletthroughwood
                                      : ((tracethrough.surfaceFlags & (SURF_GRILL | SURF_METAL)) ? bulletthroughmetal : 0.f);
                        if (powLast <= 0.f) {
                            powLast = bulletthroughany;
                        }
                        if (powCur <= 0.f) {
                            powCur = bulletthroughany;
                        }
                        if (powLast + powCur <= 0.f) {
                            throughThingFrac = 1.f;
                        } else {
                            throughThingFrac = 2.f / (powLast + powCur);
                        }
                    }

                    bulletdist = (tracethrough.endpos - vTraceStart).length() + 4.f;

                    if (g_showbullettrace->integer) {
                        gi.Printf("Bullet damage: %.2f : %.2f -> ", bulletdist, damage);
                    }

                    newdamage -= damage * bulletdist * throughThingFrac;

                    if (g_showbullettrace->integer) {
                        gi.Printf("%.2f\n", newdamage);
                    }

                    if (newdamage < 1.f) {
                        vTmpEnd        = vTraceStart + vDir * -4;
                        trace.fraction = 1.f;
                        bBulletDone    = qtrue;

                        if (g_showbullettrace->integer) {
                            bThroughThing = qtrue;
                        }
                        break;
                    }

                    if (g_showbullettrace->integer) {
                        G_DebugLine(
                            tracethrough.endpos + Vector(8, 0, 0),
                            tracethrough.endpos - Vector(8, 0, 0),
                            0.5f,
                            0.5f,
                            1.f,
                            1.f
                        );
                        G_DebugLine(
                            tracethrough.endpos + Vector(0, 8, 0),
                            tracethrough.endpos - Vector(0, 8, 0),
                            0.5f,
                            0.5f,
                            1.f,
                            1.f
                        );
                        G_DebugLine(
                            tracethrough.endpos + Vector(0, 0, 8),
                            tracethrough.endpos - Vector(0, 0, 8),
                            0.5f,
                            0.5f,
                            1.f,
                            1.f
                        );
                    }
                }

                if (trace.ent) {
                    ent = trace.ent->entity;
                } else {
                    ent = NULL;
                }

                if (ent && ent != world && ent != owner) {
                    if (ent->takedamage) {
                        if (g_gametype->integer == GT_SINGLE_PLAYER && !iNumHit) {
                            BulletAttack_Stat(owner, ent, &trace, weap);
                        }

                        iNumHit++;
                        if (owner && ent->IsSubclassOfSentient() && owner->IsSubclassOfSentient()
                            && static_cast<Sentient *>(ent)->m_Team != static_cast<Sentient *>(owner)->m_Team) {
                            iCoopFoeHits++;
                        }

                        // HZM coop - wallbang XP: flag the target when this PLAYER round reached it THROUGH a
                        // solid (bPenetratedAny), so xp.scr::xp_ai_killed can pay the through-wall kill bonus.
                        // Set on every player hit (0 when clean) so the value is fresh for the killing shot.
                        if (owner && owner->IsSubclassOfPlayer()) {
                            ent->Vars()->SetVariable("coop_wallbang", bPenetratedAny ? 1 : 0);
                        }

                        // Get the original value of the victims health or water

                        original_value = ent->health;

                        // HZM coop [user 2026-08-24] RANGE FALLOFF, applied here rather than to
                        // `damage` up front, so it composes with - instead of replacing - the
                        // penetration loss already baked into newdamage. Distance is measured from
                        // the SHOT ORIGIN to the impact, so a round that punched two walls to reach
                        // you is correctly weakened for both the walls and the travel.
                        //
                        // Applies to AI fire as well as the player's, deliberately: enemies hosing
                        // full-damage rounds across a map is the same defect from the other side,
                        // and it is a large part of why distant fire feels arbitrary. coop_dmgFalloffAI 0
                        // makes it player-only if that turns out to change difficulty too much.
                        {
                            static cvar_t *pFo = NULL, *pFoAI = NULL;
                            if (!pFo)   { pFo   = gi.Cvar_Get("coop_dmgFalloff", "1", CVAR_ARCHIVE); }
                            if (!pFoAI) { pFoAI = gi.Cvar_Get("coop_dmgFalloffAI", "1", CVAR_ARCHIVE); }
                            if (pFo->integer
                                && (pFoAI->integer || (owner && owner->IsSubclassOfPlayer()))) {
                                const coopCaliber_t *cal = CoopFindCaliber(weap);
                                if (cal) {
                                    float fDist = (Vector(trace.endpos) - start).length();
                                    newdamage *= CoopCaliberFalloff(cal, fDist);
                                }
                            }
                        }

                        // measurement is INDEPENDENT of the falloff switch: turning falloff off to
                        // A/B it must not also stop the data collection that decides its numbers.
                        CoopShotDistRecord(weap, owner, (Vector(trace.endpos) - start).length(), range);

                        ent->Damage(
                            world,
                            owner,
                            newdamage,
                            trace.endpos,
                            dir,
                            trace.plane.normal,
                            knockback,
                            dflags,
                            meansofdeath,
                            trace.location
                        );

                        // Get the new value of the victims health or water

                        damage_total += original_value - ent->health;

                        // HZM coop: the headshot-KILL confirm (cue + burst FX) moved to
                        // Sentient::ArmorDamage. Checking ent->health here only ever saw
                        // ENGINE-side kills - rank-and-file AI carry the aihandler 5000-health
                        // buffer, so their real killing blow is the pain handler's scripted
                        // overkill, which never passes through BulletAttack. ArmorDamage sees
                        // both paths (the overkill preserves attacker/MOD/location).
                    }

                    if (ent->edict->solid == SOLID_BBOX && !(trace.contents & CONTENTS_CLAYPIDGEON)) {
                        if (trace.surfaceFlags & MASK_SURF_TYPE) {
                            gi.SetBroadcastVisible(vTmpEnd, vBarrel); // HZM coop: also broadcast to the SHOOTER's PVS (muzzle), not just the impact's, so bullet impact effects (wall holes + flesh BLOOD) reach a distant shooter - was (vTmpEnd, NULL) = impact PVS only = no blood on far targets
                            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_6));
                            gi.MSG_WriteCoord(vTmpEnd[0]);
                            gi.MSG_WriteCoord(vTmpEnd[1]);
                            gi.MSG_WriteCoord(vTmpEnd[2]);
                            gi.MSG_WriteDir(trace.plane.normal);
                            gi.MSG_WriteBits(bulletlarge, bulletbits);
                            gi.MSG_EndCGM();
                        } else if (trace.location >= 0 && ent->IsSubclassOfSentient()) {
                            // HZM coop - diagnostic (coop_bloodDebug 1): confirm a distant flesh hit actually
                            // registers + sends the blood message. If this prints with a big dist when you
                            // shoot a far enemy, blood IS spawning (so it's a visibility/size problem); if it
                            // never prints at range, the hit itself isn't registering.
                            {
                                static cvar_t *pBD = NULL;
                                if (!pBD) { pBD = gi.Cvar_Get("coop_bloodDebug", "0", CVAR_ARCHIVE); }
                                if (pBD && pBD->integer && owner && owner->IsSubclassOfPlayer()) {
                                    Vector vd = Vector(vTmpEnd) - owner->origin;
                                    gi.Printf("^~^~^ FLESHHIT dist=%.0f loc=%d pos=(%.0f %.0f %.0f)\n",
                                              vd.length(), trace.location, vTmpEnd[0], vTmpEnd[1], vTmpEnd[2]);
                                }
                            }
                            gi.SetBroadcastVisible(vTmpEnd, vBarrel); // HZM coop: also broadcast to the SHOOTER's PVS (muzzle), not just the impact's, so bullet impact effects (wall holes + flesh BLOOD) reach a distant shooter - was (vTmpEnd, NULL) = impact PVS only = no blood on far targets
                            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_8));
                            gi.MSG_WriteCoord(vTmpEnd[0]);
                            gi.MSG_WriteCoord(vTmpEnd[1]);
                            gi.MSG_WriteCoord(vTmpEnd[2]);
                            {
                                // [2026-08-20] THE FLESH-HIT DIRECTION WAS NEVER A DIRECTION. On the
                                // deep-trace path (the bone-accurate one every flesh hit takes) the only
                                // plane writer is the coarse pre-test in cm_trace_lbd.cpp: it inflates the
                                // box +40u on every axis, traces in the CORPSE'S YAW-LOCAL frame, and never
                                // rotates the plane back; the bone-sphere test writes only fraction. So this
                                // field carried one of three CONSTANTS - most often (0,0,-1), i.e. straight
                                // down into the floor - regardless of where the shooter stood. Measured
                                // consequence: a rifle round swung a corpse's forearm 2.34deg, against
                                // 10.05deg with a real direction and 0.05deg for a body never shot at all.
                                // Send the true impact-facing normal: from the wound back toward the muzzle,
                                // which is what every consumer already expects (the client negates it to get
                                // the travel direction). Falls back to the old value if the barrel is unset.
                                Vector vHitDir = Vector(vBarrel) - Vector(vTmpEnd);
                                if (vHitDir.lengthSquared() > 1.0f) {
                                    vHitDir.normalize();
                                    gi.MSG_WriteDir(vHitDir);
                                } else {
                                    gi.MSG_WriteDir(trace.plane.normal);
                                }
                            }
                            gi.MSG_WriteBits(bulletlarge, bulletbits);
                            gi.MSG_EndCGM();

                            // HZM coop [sndhooks101 2026-12-04] A ROUND ON A HELMET. The European Assault original plays
                            // ProjType_Bullet_Helmet (PC_ProjType_Bullet_Helmet for the player's own shot) when a round
                            // strikes a soldier's helmet; MOHAA has the location (HITLOC_HELMET, the sphere above the head
                            // bone) but no sound for it. Keyed by the TARGET's model: "<model>_bh_helmet" (+ "_pc" when a
                            // player fired), so only a model the converter gives a helmet hit (one that wears a helmet on
                            // the disc) plays one. Positional at the impact; the flesh hit still plays beside it.
                            if (trace.location == HITLOC_HELMET && G_CoopSndHooks()) {
                                str sHelm = G_CoopModelBase(ent) + "_bh_helmet";
                                str sPc   = sHelm + "_pc";
                                Vector vHelm(vTmpEnd);

                                if (owner && owner->IsSubclassOfPlayer() && G_CoopAliasExists(sPc.c_str())) {
                                    ent->Sound(sPc, CHAN_AUTO, -1, -1, &vHelm);
                                } else if (G_CoopAliasExists(sHelm.c_str())) {
                                    ent->Sound(sHelm, CHAN_AUTO, -1, -1, &vHelm);
                                }
                            }
                        } else if (ent->edict->r.contents & CONTENTS_SOLID) {
                            gi.SetBroadcastVisible(vTmpEnd, vBarrel); // HZM coop: also broadcast to the SHOOTER's PVS (muzzle), not just the impact's, so bullet impact effects (wall holes + flesh BLOOD) reach a distant shooter - was (vTmpEnd, NULL) = impact PVS only = no blood on far targets
                            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_7));
                            gi.MSG_WriteCoord(vTmpEnd[0]);
                            gi.MSG_WriteCoord(vTmpEnd[1]);
                            gi.MSG_WriteCoord(vTmpEnd[2]);
                            gi.MSG_WriteDir(trace.plane.normal);
                            gi.MSG_WriteBits(bulletlarge, bulletbits);
                            gi.MSG_EndCGM();
                        }
                    } else if (ent->edict->solid == SOLID_BSP && !(trace.contents & CONTENTS_CLAYPIDGEON)) {
                        gi.SetBroadcastVisible(vTmpEnd, vBarrel); // HZM coop: also broadcast to the SHOOTER's PVS (muzzle), not just the impact's, so bullet impact effects (wall holes + flesh BLOOD) reach a distant shooter - was (vTmpEnd, NULL) = impact PVS only = no blood on far targets
                        gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_6));
                        gi.MSG_WriteCoord(vTmpEnd[0]);
                        gi.MSG_WriteCoord(vTmpEnd[1]);
                        gi.MSG_WriteCoord(vTmpEnd[2]);
                        gi.MSG_WriteDir(trace.plane.normal);
                        gi.MSG_WriteBits(bulletlarge, bulletbits);
                        gi.MSG_EndCGM();
                    }
                }

                if (trace.fraction < 1.0f) {
                    if (trace.surfaceFlags & (SURF_FOLIAGE | SURF_GLASS | SURF_PUDDLE | SURF_PAPER)
                        || trace.contents & (CONTENTS_CLAYPIDGEON | CONTENTS_WATER)
                        || (g_protocol < protocol_e::PROTOCOL_MOHTA && trace.startsolid)
                        || (bulletlarge && trace.ent
                            && (g_protocol < protocol_e::PROTOCOL_MOHTA || (trace.ent->r.contents & CONTENTS_BBOX))
                            && !trace.ent->r.bmodel && trace.ent->entity->takedamage)
                        || ((trace.surfaceFlags & SURF_WOOD) && bulletthroughwood)
                        || ((trace.surfaceFlags & (SURF_GRILL | SURF_METAL)) && bulletthroughmetal
                            && iContinueCount < 5)
                        || (bulletthroughany > 0.0f && iContinueCount < 5)) {
                        if (((trace.surfaceFlags & SURF_WOOD) && bulletthroughwood)
                            || ((trace.surfaceFlags & (SURF_GRILL | SURF_METAL)) && bulletthroughmetal)
                            || bulletthroughany > 0.0f) {
                            if (trace.contents & CONTENTS_FENCE) {
                                float damageMultiplier;

                                if ((lastSurfaceFlags & SURF_WOOD) && bulletthroughwood) {
                                    damageMultiplier = 1.f / bulletthroughwood;
                                } else if ((lastSurfaceFlags & (SURF_GRILL | SURF_METAL)) && bulletthroughmetal) {
                                    damageMultiplier = 1.f / bulletthroughmetal;
                                } else if (bulletthroughany > 0.0f) {
                                    damageMultiplier = 1.f / bulletthroughany;
                                } else {
                                    damageMultiplier = 1.f;
                                }

                                newdamage -= damageMultiplier * 2 * damage;

                                if (newdamage < 0) {
                                    trace.fraction = 1;
                                    bBulletDone    = qtrue;

                                    if (g_showbullettrace->integer) {
                                        bThroughThing = qtrue;
                                        VectorScale(vDir, 2, tracethrough.endpos);
                                        VectorAdd(tracethrough.endpos, vTmpEnd, tracethrough.endpos);
                                    }
                                } else {
                                    trace.fraction = 1;
                                    bBulletDone    = qtrue;

                                    if (g_showbullettrace->integer) {
                                        bThroughThing = qtrue;
                                        VectorScale(vDir, 2, tracethrough.endpos);
                                        VectorAdd(tracethrough.endpos, vTmpEnd, tracethrough.endpos);
                                    }
                                }
                            } else {
                                bThroughThing    = qtrue;
                                lastSurfaceFlags = trace.surfaceFlags;
                            }
                        }

                        if (!bBulletDone) {
                            vTraceStart = vTmpEnd + vDir * 4;

                            if (trace.ent) {
                                newowner = trace.ent->entity;
                            } else {
                                newowner = NULL;
                            }

                            if (g_showbullettrace->integer) {
                                G_DebugLine(vTmpEnd + Vector(8, 0, 0), vTmpEnd - Vector(8, 0, 0), 1, 0.5f, 0.5f, 1.f);
                                G_DebugLine(vTmpEnd + Vector(0, 8, 0), vTmpEnd - Vector(0, 8, 0), 1, 0.5f, 0.5f, 1.f);
                                G_DebugLine(vTmpEnd + Vector(0, 0, 8), vTmpEnd - Vector(0, 0, 8), 1, 0.5f, 0.5f, 1.f);
                            }

                            iContinueCount++;
                        }
                    } else {
                        trace.fraction = 1;
                        bBulletDone    = qtrue;
                    }
                }

                if (oldfrac != trace.fraction) {
                    oldfrac = trace.fraction;
                } else {
                    trace.fraction = 1;
                }

                vDeltaTrace = vTmpEnd - vOldTmpEnd;
                if (!bBulletDone && DotProduct(vDeltaTrace, vDir) < 0) {
                    // Fixed in OPM
                    //  Make sure the new trace doesn't start behind the last one
                    //  This can happen in rare circumstances if the trace is out of the world limit
                    //  Or if entities being shot are almost at the same origin
                    break;
                }

                vOldTmpEnd = vTmpEnd;
            }
        }

        if (bBulletDone && g_showbullettrace->integer && bThroughThing) {
            G_DebugLine(
                tracethrough.endpos + Vector(8, 0, 0), tracethrough.endpos - Vector(8, 0, 0), 0.25f, 0.25f, 0.5f, 1.f
            );
            G_DebugLine(
                tracethrough.endpos + Vector(0, 8, 0), tracethrough.endpos - Vector(0, 8, 0), 0.25f, 0.25f, 0.5f, 1.f
            );
            G_DebugLine(
                tracethrough.endpos + Vector(0, 0, 8), tracethrough.endpos - Vector(0, 0, 8), 0.25f, 0.25f, 0.5f, 1.f
            );
        }

        VectorCopy(vTmpEnd, vEndArray[i]);

        if (iTracerFrequency && piTracerCount) {
            (*piTracerCount)++;

            if (*piTracerCount == iTracerFrequency) {
                iTracerCount++;
                *piTracerCount = 0;
            }
        }

        // Draw a debug trace line to show bullet fire
        if (g_showbullettrace->integer) {
            G_DebugLine(start, vTmpEnd, 1, 1, 1, 1);
            G_DebugLine(vTmpEnd + Vector(8, 0, 0), vTmpEnd - Vector(8, 0, 0), 0.5f, 0.25f, 0.25f, 1.f);
            G_DebugLine(vTmpEnd + Vector(0, 8, 0), vTmpEnd - Vector(0, 8, 0), 0.5f, 0.25f, 0.25f, 1.f);
            G_DebugLine(vTmpEnd + Vector(0, 0, 8), vTmpEnd - Vector(0, 0, 8), 0.5f, 0.25f, 0.25f, 1.f);
            G_DebugLine(vTmpEnd, vTraceEnd, 0.4f, 0.4f, 0.4f, 1.f);
        }
    }

    if (g_gametype->integer == GT_SINGLE_PLAYER && weap) {
        weap->m_iNumShotsFired++;
        if (owner && owner->IsSubclassOfPlayer() && weap->IsSubclassOfTurretGun()) {
            Player *p = (Player *)owner;
            p->m_iNumShotsFired++;
        }
    }

    gi.SetBroadcastVisible(start, vEndArray[0]);

    if (count == 1) {
        if (iTracerCount) {
            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_1));

            gi.MSG_WriteCoord(vBarrel[0]);
            gi.MSG_WriteCoord(vBarrel[1]);
            gi.MSG_WriteCoord(vBarrel[2]);
        } else {
            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_2));
        }

        gi.MSG_WriteCoord(start[0]);
        gi.MSG_WriteCoord(start[1]);
        gi.MSG_WriteCoord(start[2]);
        gi.MSG_WriteCoord(vEndArray[0][0]);
        gi.MSG_WriteCoord(vEndArray[0][1]);
        gi.MSG_WriteCoord(vEndArray[0][2]);
        gi.MSG_WriteBits(bulletlarge, bulletbits);

        if (g_protocol >= protocol_e::PROTOCOL_MOHTA_MIN) {
            if (tracerspeed == 1.f) {
                gi.MSG_WriteBits(0, 1);
            } else {
                int speed;

                speed = tracerspeed * (1 << 9);

                gi.MSG_WriteBits(1, 1);
                gi.MSG_WriteBits(Q_clamp(speed, 1, 1023), 10);
            }
        }
    } else {
        if (iTracerCount) {
            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_3));

            gi.MSG_WriteCoord(vBarrel[0]);
            gi.MSG_WriteCoord(vBarrel[1]);
            gi.MSG_WriteCoord(vBarrel[2]);

            if (iTracerCount > 63) {
                iTracerCount = 63;
            }

            gi.MSG_WriteBits(Q_min(iTracerCount, 63), 6);
        } else {
            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_4));
        }

        gi.MSG_WriteCoord(start[0]);
        gi.MSG_WriteCoord(start[1]);
        gi.MSG_WriteCoord(start[2]);
        gi.MSG_WriteBits(bulletlarge, bulletbits);

        if (g_protocol >= protocol_e::PROTOCOL_MOHTA_MIN) {
            if (tracerspeed == 1.f) {
                gi.MSG_WriteBits(0, 1);
            } else {
                int speed;

                speed = tracerspeed * (1 << 9);

                gi.MSG_WriteBits(1, 1);
                gi.MSG_WriteBits(Q_clamp(speed, 1, 1023), 10);
            }
        }

        gi.MSG_WriteBits(count, 6);

        for (int i = 0; i < count; i++) {
            gi.MSG_WriteCoord(vEndArray[i][0]);
            gi.MSG_WriteCoord(vEndArray[i][1]);
            gi.MSG_WriteCoord(vEndArray[i][2]);
        }
    }

    gi.MSG_EndCGM();

    // HZM coop - ALLYFIRE debug: log every ALLIED-AI fire event (paratroopers etc.) with hit count + damage
    // dealt, to answer "are the paratroopers actually hitting / damaging the germans?". Player and german-AI
    // fire are not logged. coop_allyFireDebug 0 = off.
    if (owner && !owner->IsSubclassOfPlayer() && owner->IsSubclassOfSentient()
        && static_cast<Sentient *>(owner)->m_Team == TEAM_AMERICAN) {
        static cvar_t *pAllyDbg = gi.Cvar_Get("coop_allyFireDebug", "0", 0);
        if (pAllyDbg->integer) {
            gi.Printf(
                "^~^~^ ALLYFIRE owner=%d '%s' hits=%d dmg=%.0f t=%.1f\n",
                owner->entnum, owner->TargetName().c_str(), iNumHit, damage_total, level.time
            );
        }
    }

    // HZM coop [squadatk 2026-12-01] AISHOT: every AI fire event, both sides, for the squad accuracy measurement
    // (H:\hzm_work\squadatk): rays, hits on the other side, damage, his enemy, whether he sees him, the order flag,
    // the miss distance of the shot line from the enemy's centre, accuracy and think. coop_aiShotLog 1 = on (off: silent)
    if (owner && owner->IsSubclassOfActor()) {
        static cvar_t *pShotLog = gi.Cvar_Get("coop_aiShotLog", "0", 0);
        if (pShotLog->integer) {
            Actor *ac  = static_cast<Actor *>(owner);
            Sentient *en = ac->m_Enemy;
            float  miss = -1.0f, edist = -1.0f;
            if (en) {
                Vector vd = dir;
                Vector to = en->centroid - start;
                vd.normalize();
                float  along = to * vd;
                Vector perp  = to - vd * along;
                miss  = along > 0.0f ? perp.length() : -2.0f;
                edist = to.length();
            }
            gi.Printf(
                "^~^~^ AISHOT ent %d team %d rays %d foehits %d dmg %.0f enemy %d edist %.0f miss %.1f see %d order %d acc %.0f think %d st %d t %.2f\n",
                owner->entnum, ac->m_Team, count, iCoopFoeHits, damage_total, en ? en->entnum : -1, edist, miss,
                en ? (int)ac->CanSeeEnemy(0) : -1, ac->m_iCoopOrderUntil ? 1 : 0, ac->mAccuracy * 100.0f,
                (int)ac->CurrentThink(), (int)ac->m_State, level.time
            );
        }
    }

    if (damage_total > 0) {
        return damage_total;
    } else {
        return 0;
    }
}

void FakeBulletAttack(
    Vector  start,
    Vector  vBarrel,
    Vector  dir,
    Vector  right,
    Vector  up,
    float   range,
    float   damage,
    int     large,
    Vector  spread,
    int     count,
    Entity *owner,
    int     iTracerFrequency,
    int    *piTracerCount,
    float   tracerspeed
)
{
    Vector vDir;
    Vector vTraceEnd;
    int    i;
    int    bulletbits;

    if (g_protocol >= protocol_e::PROTOCOL_MOHTA_MIN) {
        bulletbits = 2;
    } else {
        large      = damage >= 41.f;
        bulletbits = 1;
    }

    for (i = 0; i < count; i++) {
        vTraceEnd = start + (dir * range) + (right * grandom() * spread.x) + (up * grandom() * spread.y);

        vDir = vTraceEnd - start;
        VectorNormalize(vDir);
        vTraceEnd = start + vDir * 9216.0f;

        gi.SetBroadcastVisible(start, vTraceEnd);
        if (iTracerFrequency && piTracerCount) {
            (*piTracerCount)++;
            if (*piTracerCount == iTracerFrequency) {
                gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_NO_BARREL_1));
                gi.MSG_WriteCoord(vBarrel[0]);
                gi.MSG_WriteCoord(vBarrel[1]);
                gi.MSG_WriteCoord(vBarrel[2]);
                *piTracerCount = 0;
            } else {
                gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_NO_BARREL_2));
            }
        } else {
            gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, CGM_BULLET_NO_BARREL_2));
        }

        gi.MSG_WriteCoord(start[0]);
        gi.MSG_WriteCoord(start[1]);
        gi.MSG_WriteCoord(start[2]);
        gi.MSG_WriteCoord(vTraceEnd[0]);
        gi.MSG_WriteCoord(vTraceEnd[1]);
        gi.MSG_WriteCoord(vTraceEnd[2]);
        gi.MSG_WriteBits(large, bulletbits);

        if (g_protocol >= protocol_e::PROTOCOL_MOHTA_MIN) {
            if (tracerspeed == 1.f) {
                gi.MSG_WriteBits(0, 1);
            } else {
                int speed;

                speed = tracerspeed * (1 << 9);

                gi.MSG_WriteBits(1, 1);
                gi.MSG_WriteBits(Q_clamp(speed, 1, 1023), 10);
            }
        }

        gi.MSG_EndCGM();
    }
}

void ClickItemAttack(Vector vStart, Vector vForward, float fRange, Entity *pOwner)
{
    Event  *ev;
    Vector  vEnd;
    trace_t trace;

    vEnd = vStart + vForward * fRange;

    trace = G_Trace(vStart, vec_zero, vec_zero, vEnd, pOwner, MASK_CLICKITEM, qfalse, "ClickItemAttack");

    if (g_showbullettrace->integer) {
        //G_DebugLine(vStart, vEnd, 1, 1, 1, 1);
        // Added in OPM
        //  White line between start and end trace position
        G_DebugLine(vStart, trace.endpos, 1, 1, 1, 1);
        G_DebugLine(trace.endpos, vEnd, 1, 0, 0, 1);
    }

    if (trace.entityNum == ENTITYNUM_WORLD || !trace.ent || !trace.ent->entity
        || !trace.ent->entity->isSubclassOf(TriggerClickItem)) {
        ScriptThreadLabel failThread;

        // Try to execute a fail thread
        if (failThread.TrySet("clickitem_fail")) {
            failThread.Execute();
        }

        return;
    }

    ev = new Event(EV_Activate);
    ev->AddEntity(pOwner);
    trace.ent->entity->PostEvent(ev, 0);
}

Projectile *HeavyAttack(Vector start, Vector dir, str projectileModel, float real_speed, Entity *owner, Weapon *weap)
{
    Event      *ev;
    Projectile *proj = NULL;
    float       newspeed, newlife;
    SpawnArgs   args;
    Entity     *obj;
    float       dot = 0;

    if (!projectileModel.length()) {
        gi.DPrintf("ProjectileAttack : No model specified for ProjectileAttack");
        return NULL;
    }

    args.setArg("model", projectileModel);
    obj = (Entity *)args.Spawn();

    if (!obj) {
        gi.DPrintf("projectile model '%s' not found\n", projectileModel.c_str());
        return NULL;
    }

    if (obj->IsSubclassOfProjectile()) {
        proj = (Projectile *)obj;
    } else {
        gi.DPrintf("%s is not of class projectile\n", projectileModel.c_str());
    }

    if (!proj) {
        return NULL;
    }

    // Create a new projectile entity and set it off
    proj->setModel(projectileModel);
    proj->setMoveType(MOVETYPE_BOUNCE);
    proj->ProcessInitCommands();
    proj->SetOwner(owner);
    proj->edict->r.ownerNum = owner->entnum;
    proj->angles            = dir.toAngles();
    proj->charge_fraction   = 1.0f;

    newspeed = real_speed;
    if (real_speed == 0.0f) {
        newspeed = proj->speed;
    }

    if (proj->addownervelocity) {
        dot = DotProduct(owner->velocity, dir);
        if (dot < 0) {
            dot = 0;
        }
    }

    proj->velocity = dir * (newspeed + dot);
    proj->velocity += proj->addvelocity;
    proj->setAngles(proj->angles);
    proj->setSolidType(SOLID_BBOX);

    proj->edict->clipmask = MASK_PROJECTILE;

    proj->setSize(proj->mins, proj->maxs);
    proj->setOrigin(start);
    proj->origin.copyTo(proj->edict->s.origin2);

    if (proj->m_beam) {
        proj->m_beam->setOrigin(start);
        proj->m_beam->origin.copyTo(proj->m_beam->edict->s.origin2);
    }

    if (proj->dlight_radius) {
        G_SetConstantLight(
            &proj->edict->s.constantLight,
            &proj->dlight_color[0],
            &proj->dlight_color[1],
            &proj->dlight_color[2],
            &proj->dlight_radius
        );
    }

    // Calc the life of the projectile
    if (proj->projFlags & P_CHARGE_LIFE) {
        if (g_gametype->integer != GT_SINGLE_PLAYER && proj->dmlife) {
            newlife = proj->dmlife;
        } else {
            newlife = proj->life;
        }

        if (newlife < proj->minlife) {
            newlife = proj->minlife;
        }
    } else {
        if (g_gametype->integer != GT_SINGLE_PLAYER && proj->dmlife) {
            newlife = proj->dmlife;
        } else {
            newlife = proj->life;
        }
    }

    // Remove the projectile after it's life expires
    ev = new Event(EV_Projectile_Explode);
    proj->PostEvent(ev, newlife);
    proj->m_fExplodeAt = level.time + newlife; // HZM bot telemetry

    proj->NewAnim("idle");

    if (g_gametype->integer == GT_SINGLE_PLAYER) {
        if (weap) {
            weap->m_iNumShotsFired++;
            if (owner->IsSubclassOfPlayer() && weap->IsSubclassOfTurretGun()) {
                Player *p = (Player *)owner;
                p->m_iNumShotsFired++;
            }
        }
    }

    return proj;
}

void ExplosionAttack(
    Vector  pos,
    Entity *owner,
    str     explosionModel,
    Vector  dir,
    Entity *ignore,
    float   scale,
    Weapon *weap,
    bool    hurtOwnerOnly
)
{
    Explosion *explosion;
    Event     *ev;

    if (!owner) {
        owner = world;
    }

    if (owner->IsDead() || owner == world) {
        weap = NULL;
    }

    if (explosionModel.length() && gi.modeltiki(CanonicalTikiName(explosionModel))) {
        SpawnArgs sp;
        ClassDef *c;

        sp.setArg("model", explosionModel);
        c = sp.getClassDef();
        if (c && c != Explosion::classinfostatic() && checkInheritance(Entity::classinfostatic(), c)) {
            Entity *newent = static_cast<Entity *>(c->newInstance());

            newent->setModel(explosionModel);
            newent->setSolidType(SOLID_NOT);
            newent->setOrigin(pos);
            newent->setAngles(dir.toAngles());
            newent->ProcessInitCommands();

            if (c == SmokeGrenade::classinfostatic()) {
                //
                // try to set the owner of the smoke grenade
                //
                SmokeGrenade *smoke = static_cast<SmokeGrenade *>(newent);

                if (owner && owner->IsSubclassOfSentient()) {
                    smoke->setOwner(static_cast<Sentient *>(owner));
                }

                gi.Printf("COOP_SMOKE_CHECK: SmokeGrenade at (%.0f %.0f %.0f) owner_is_player=%d\n",
                    pos.x, pos.y, pos.z,
                    (owner && owner->IsSubclassOfPlayer()) ? 1 : 0);

                if (owner && owner->IsSubclassOfPlayer()) {
                    gi.Printf("COOP_SMOKE_FIRE: calling smokeDropZone\n");
                    Event parms(EV_Listener_ExecuteScript, 1);
                    parms.AddVector(pos);
                    Director.ExecuteThread("coop_mod/paradrop.scr", "smokeDropZone", parms);
                }
            }
        } else {
            explosion = new Explosion;

            // Create a new explosion entity and set it off
            explosion->setModel(explosionModel);

            explosion->setSolidType(SOLID_NOT);

            // Process the INIT commands right away
            explosion->ProcessInitCommands();

            explosion->SetOwner(owner);

            explosion->edict->r.ownerNum = owner->entnum;
            explosion->angles            = dir.toAngles();
            explosion->velocity          = dir * explosion->speed;
            explosion->edict->s.scale    = scale;
            explosion->setAngles(explosion->angles);
            explosion->setMoveType(MOVETYPE_FLYMISSILE);
            explosion->edict->clipmask = MASK_PROJECTILE;
            explosion->setSize(explosion->mins, explosion->maxs);
            explosion->setOrigin(pos);
            explosion->origin.copyTo(explosion->edict->s.origin2);
            explosion->hurtOwnerOnly = hurtOwnerOnly;
            if (g_bHzmHideStockExplosion) {
                // HZM coop [EA decode 2026-11-23] the map plays its own effect for this blast
                explosion->edict->r.svFlags |= SVF_NOCLIENT;
            }
            if (g_fHzmBlastDamage > 0.0f) {
                // HZM coop [wirewpn 2026-12-03] the disc's own blast damage / radius (see g_fHzmBlastDamage)
                explosion->radius_damage = g_fHzmBlastDamage;
                if (g_fHzmBlastRadius > 0.0f) {
                    explosion->radius = g_fHzmBlastRadius;
                }
                if (gi.Cvar_Get("developer", "0", 0)->integer) {
                    gi.Printf("^~^~^ HZMBLAST %s damage %.0f radius %.0f\n", explosionModel.c_str(), explosion->radius_damage, explosion->radius);
                }
            }

            if (explosion->dlight_radius) {
                G_SetConstantLight(
                    &explosion->edict->s.constantLight,
                    &explosion->dlight_color[0],
                    &explosion->dlight_color[1],
                    &explosion->dlight_color[2],
                    &explosion->dlight_radius
                );
            }

            explosion->BroadcastAIEvent(AI_EVENT_WEAPON_FIRE);
            explosion->NewAnim("idle");

            RadiusDamage(
                explosion->origin,
                explosion,
                owner,
                explosion->radius_damage * scale,
                ignore,
                explosion->meansofdeath,
                explosion->radius * scale,
                explosion->knockback,
                explosion->constant_damage,
                weap,
                explosion->hurtOwnerOnly
            );

            if (explosion->flash_radius) {
                FlashPlayers(
                    explosion->origin,
                    explosion->flash_r,
                    explosion->flash_g,
                    explosion->flash_b,
                    explosion->flash_a,
                    explosion->flash_radius * scale,
                    explosion->flash_time,
                    explosion->flash_type
                );
            }

            if (explosion->damage_every_frame) {
                explosion->PostEvent(EV_Explosion_DamageAgain, FRAMETIME);
            }

            // Remove explosion after the life has expired
            if (explosion->life || (g_gametype->integer != GT_SINGLE_PLAYER && explosion->dmlife)) {
                ev = new Event(EV_Remove);

                if (g_gametype->integer != GT_SINGLE_PLAYER && explosion->dmlife) {
                    explosion->PostEvent(ev, explosion->dmlife);
                } else {
                    explosion->PostEvent(ev, explosion->life);
                }
            }
        }
    }
}

static float radiusdamage_origin[3];

static int radiusdamage_compare(const void *elem1, const void *elem2)
{
    Entity *e1, *e2;
    float   delta[3];
    float   d1, d2;

    e1 = *(Entity **)elem1;
    e2 = *(Entity **)elem2;

    VectorSubtract(radiusdamage_origin, e1->origin, delta);
    d1 = VectorLengthSquared(delta);

    VectorSubtract(radiusdamage_origin, e2->origin, delta);
    d2 = VectorLengthSquared(delta);

    if (d2 <= d1) {
        return d1 > d2;
    } else {
        return -1;
    }
}

Entity *g_pHzmSpareSplash = NULL; // HZM coop [bug-3416] see weaputils.h

// ==========================================================================================================
// HZM coop - SHRAPNEL (coop_shrapnel, host cvar; 0 off, 1 on). [shrapnel 2026-12-01]
//
// Every blast funnels through RadiusDamage; after the stock damage loop has run, unchanged, this throws a burst
// of fragment TRACES from the blast. Server-side line traces only: no fragment entities, nothing new on the
// wire. Each fragment is stopped by the first thing it meets (wall, crate, cover, another man), so a man behind
// solid cover is safe, and a man in the open can be hit beyond the stock blast radius.
//
// Two kinds of fragment, both real traces:
//  * the SPRAY - a fixed number of rays outward, leaning low and upward from a ground burst (fragments driven
//    into the ground do nothing), stratified in yaw so the pocks ring the blast. It hits whatever it meets.
//  * the AIMED fragments - a burst sends hundreds of real fragments and a 24-ray spray would almost never meet a
//    man past ~150 u, so for each live Sentient in reach the expected number of hits is worked out from the
//    solid angle he fills (neff * w*h/d^2 / 6.9 sr, the spray's sphere share), drawn as a Poisson count, and that
//    many traces are fired at random points on his box. A trace that meets cover first marks the cover.
// Damage falls off with distance, lands on the struck hit location with the blast's own means of death, and
// goes through Entity::Damage - so the coop same-team filter, the PvP / MP team rules, pain, death and the AI
// health buffer all apply exactly as they do to a bullet. Dead bodies stop a fragment and take nothing.
// World / object hits send CGM_BULLET_6 (the stock "bullet hit a wall" message: the surface's own puff, sound
// and a small mark), flesh hits CGM_BULLET_8 (blood), under a per-blast cap. Every client since retail knows
// both messages, so an older client sees exactly the same pocks and blood.
//
// Left out: the own-disc missions (coop_fl_* / coop_ea_*: they match the original game), Omaha Beach
// (m3l1a / m3l1b: stock), damage-every-frame repeats, and repeated world-attributed blasts on one spot (script
// fire / damage loops). Capped per server frame (COOP_SHRAP_FRAME_TRACES) so a barrage cannot spike a frame.
// coop_shrapnelDbg 1 prints one ^~^~^ SHRAP line per burst with its trace count and cost.
// ==========================================================================================================
struct coopShrapClass_t {
    const char *name;
    int         spray;     // spray rays
    float       reachK;    // reach = stock radius * reachK, clamped to [reachMin, reachMax]
    float       reachMin;
    float       reachMax;
    float       fragDmg;   // one fragment at the blast, before falloff
    float       neff;      // effective fragment count for the aimed fragments
    int         marks;     // wall / object impact effects per burst
    int         perTarget; // aimed fragments per man, at most
};

static const coopShrapClass_t s_coopShrapClass[2] = {
    // hand / rifle grenade, bazooka / Panzerschreck rocket (their explosion tiks carry meansofdeath explosion)
    {"grenade", 24, 1.6f, 400.0f, 700.0f, 38.0f, 200.0f, 10, 3},
    // artillery / mortar / tank shell, big script blasts, vehicle wrecks
    {"shell",   36, 2.1f, 600.0f, 1200.0f, 55.0f, 420.0f, 16, 4},
};

#define COOP_SHRAP_FRAME_TRACES 320 // all bursts in one server frame together
#define COOP_SHRAP_AIMED_MAX    40  // aimed traces in one burst
#define COOP_SHRAP_FLESH_MAX    8   // blood messages in one burst
#define COOP_SHRAP_MASK         (MASK_SHOT & ~CONTENTS_TRIGGER)

static int s_iShrapFrame  = -1;
static int s_iShrapTraces = 0;

struct coopShrapBurst_t {
    const coopShrapClass_t *cls;
    Entity                 *inflictor;
    Entity                 *attacker;
    Entity                 *ignore;
    Entity                 *pass;
    int                     mod;
    float                   reach;
    Vector                  start;
    int                     marks;
    int                     ncand;
    Vector                  candPos[64];
    Vector                  candNorm[64];
    float                   candDist[64];
    int                     flesh;
    int                     hits;
    int                     traces;
    float                   dmg;
    int                     dbg;
};

static void CoopShrapFx(int cgm, Vector pos, Vector dir, Vector from)
{
    int    bits = (g_protocol >= protocol_e::PROTOCOL_MOHTA_MIN) ? 2 : 1;
    Vector vis  = pos + (from - pos) * (2.0f / ((from - pos).length() + 0.01f));

    // the PVS test point is 2 u back toward the blast: a point ON a wall can sit in a solid leaf (cluster -1) and
    // then no client gets the message (seen: marks=10 sent, nothing drawn). The blast point is the second test.
    gi.SetBroadcastVisible(vis, from);
    gi.MSG_StartCGM(BG_MapCGMToProtocol(g_protocol, cgm));
    gi.MSG_WriteCoord(pos[0]);
    gi.MSG_WriteCoord(pos[1]);
    gi.MSG_WriteCoord(pos[2]);
    gi.MSG_WriteDir(dir);
    gi.MSG_WriteBits(0, bits); // small: a fragment pock, not a rifle hole
    gi.MSG_EndCGM();
}

// Wall / object pocks are queued and sent at most COOP_SHRAP_MARKS_FRAME per server frame (CoopShrapnelFlush, from
// G_RunFrame). Every cgame since retail, our v1.10.95 one included, handles a frame with MORE than 4 CGM_BULLET_6 wall
// impacts on a "loud" path that plays a couple of sounds and draws no hole for an impact of unknown surface type
// (cg_parsemsg.cpp CG_AddBulletImpacts: wall_impact_type -1 is passed to MakeEffect_Normal) - seen as marks=10 sent,
// nothing on the wall. Four a frame takes the per-impact path (surface puff, sound and mark each), so a burst's
// pocks land over 2-4 frames, which reads as a spray.
#define COOP_SHRAP_MARKS_FRAME 4
#define COOP_SHRAP_QUEUE       64
struct coopShrapMark_t {
    Vector pos;
    Vector normal;
    Vector from;
    int    frame;
};
static coopShrapMark_t s_shrapQ[COOP_SHRAP_QUEUE];
static int             s_iShrapQHead  = 0;
static int             s_iShrapQCount = 0;

static void CoopShrapQueueMark(const Vector& pos, const Vector& normal, const Vector& from)
{
    if (s_iShrapQCount >= COOP_SHRAP_QUEUE) {
        return; // a barrage: the oldest pocks are still waiting, drop this one
    }
    coopShrapMark_t& m = s_shrapQ[(s_iShrapQHead + s_iShrapQCount) % COOP_SHRAP_QUEUE];
    m.pos              = pos;
    m.normal           = normal;
    m.from             = from;
    m.frame            = level.framenum;
    s_iShrapQCount++;
}

void CoopShrapnelFlush(void)
{
    int sent = 0;

    while (s_iShrapQCount > 0 && sent < COOP_SHRAP_MARKS_FRAME) {
        coopShrapMark_t& m = s_shrapQ[s_iShrapQHead];
        s_iShrapQHead      = (s_iShrapQHead + 1) % COOP_SHRAP_QUEUE;
        s_iShrapQCount--;
        if (m.frame > level.framenum || level.framenum - m.frame > 20) {
            continue; // left over from another map, or a backlog older than a second
        }
        CoopShrapFx(CGM_BULLET_6, m.pos, m.normal, m.from);
        sent++;
    }
}

// a pock candidate; after the burst the NEAREST ones are queued (CoopShrapQueueNearest), so the per-burst cap goes to
// the walls round the blast, where the player is looking, not to whichever rays happened to be traced first
static void CoopShrapCandidate(coopShrapBurst_t& b, const Vector& pos, const Vector& normal, float dist)
{
    if (b.ncand < 64) {
        b.candPos[b.ncand]  = pos;
        b.candNorm[b.ncand] = normal;
        b.candDist[b.ncand] = dist;
        b.ncand++;
    }
}

static void CoopShrapQueueNearest(coopShrapBurst_t& b)
{
    while (b.marks < b.cls->marks && b.ncand > 0) {
        int best = 0;
        for (int i = 1; i < b.ncand; i++) {
            if (b.candDist[i] < b.candDist[best]) {
                best = i;
            }
        }
        CoopShrapQueueMark(b.candPos[best], b.candNorm[best], b.start);
        b.marks++;
        b.ncand--;
        b.candPos[best]  = b.candPos[b.ncand];
        b.candNorm[best] = b.candNorm[b.ncand];
        b.candDist[best] = b.candDist[b.ncand];
    }
}

// one fragment: trace (through foliage, at most twice), then damage / mark what it met
static void CoopShrapFragment(coopShrapBurst_t& b, const Vector& dir, float len)
{
    trace_t tr;
    Vector  s   = b.start;
    Vector  end = b.start + dir * len;
    Entity *ent;
    int     k;

    for (k = 0; k < 3; k++) {
        tr = G_Trace(s, vec_zero, vec_zero, end, b.pass, COOP_SHRAP_MASK, qfalse, "Shrapnel", qtrue);
        b.traces++;
        s_iShrapTraces++;
        if (tr.startsolid || tr.allsolid || tr.fraction >= 1.0f) {
            return;
        }
        ent = tr.ent ? tr.ent->entity : NULL;
        if ((tr.surfaceFlags & SURF_FOLIAGE) && (!ent || ent == world || !ent->takedamage) && k < 2) {
            s = Vector(tr.endpos) + dir * 4.0f; // leaves and grass do not stop a fragment
            continue;
        }
        break;
    }
    if (k >= 3 || (tr.surfaceFlags & SURF_SKY)) {
        return;
    }

    Vector pos(tr.endpos);
    Vector normal(tr.plane.normal);
    float  dist = (pos - b.start).length();

    ent = tr.ent ? tr.ent->entity : NULL;
    if (ent && ent != world
        && (ent->IsSubclassOfVehicle() || ent->IsSubclassOfVehicleTank() || ent->isSubclassOf(VehicleCollisionEntity))) {
        // armour: a fragment pings off a tank or truck and does nothing (vehicle health drives map objectives)
        CoopShrapCandidate(b, pos, normal, dist);
        return;
    }
    if (ent && ent != world && ent->takedamage) {
        bool bSentient = ent->IsSubclassOfSentient();

        if (b.dbg >= 2) {
            gi.Printf(
                "^~^~^ SHRAPHIT ent=%d class=%s tn='%s' hp=%.0f loc=%d dist=%.0f\n",
                ent->entnum, ent->getClassname(), ent->TargetName().c_str(), ent->health, tr.location, dist
            );
        }

        if (bSentient && (ent->health <= 0 || ent->deadflag != DEAD_NO)) {
            return; // a body stops the fragment and takes nothing (no extra gibbing)
        }
        if (ent == b.ignore || (g_pHzmSpareSplash && ent == g_pHzmSpareSplash)) {
            return;
        }

        float pts = b.cls->fragDmg * (1.0f - 0.7f * (dist / b.reach));
        if (pts < 1.0f) {
            pts = 1.0f;
        }
        if (ent == b.attacker) {
            pts *= 0.9f; // as RadiusDamage: a little less for self-damage
        }

        int loc = tr.location;
        {
            int iPrevCtx = g_iCoopBlastCtx; // HZM coop [dismember C1]: a fragment pools by its hit location
            g_iCoopBlastCtx = 2;
            ent->Damage(
            b.inflictor ? b.inflictor : world,
            b.attacker ? b.attacker : world,
            pts,
            pos,
            dir,
            normal,
            0,
            0,
            b.mod,
            loc
        );
            g_iCoopBlastCtx = iPrevCtx;
        }
        b.hits++;
        b.dmg += pts;

        if (bSentient) {
            if (loc >= 0 && b.flesh < COOP_SHRAP_FLESH_MAX) {
                b.flesh++;
                CoopShrapFx(CGM_BULLET_8, pos, dir * -1.0f, b.start); // wound back toward the blast, as BulletAttack sends
            }
        } else {
            CoopShrapCandidate(b, pos, normal, dist);
        }
        return;
    }

    CoopShrapCandidate(b, pos, normal, dist);
}

static int CoopShrapPoisson(float lam, int cap)
{
    float L = expf(-lam);
    float p = 1.0f;
    int   k = 0;

    do {
        k++;
        p *= random();
    } while (p > L && k <= cap);
    k--;
    return k < cap ? k : cap;
}

static void CoopShrapnelBurst(
    const Vector& origin, Entity *inflictor, Entity *attacker, float damage, Entity *ignore, int mod, float radius,
    bool hurtOwnerOnly
)
{
    static cvar_t *pOn  = NULL;
    static cvar_t *pDbg = NULL;
    static Vector  s_vRecent[8];
    static float   s_fRecent[8];
    static int     s_iRecent = 0;

    if (!pOn) {
        pOn  = gi.Cvar_Get("coop_shrapnel", "1", CVAR_ARCHIVE);
        pDbg = gi.Cvar_Get("coop_shrapnelDbg", "0", 0);
    }
    if (!pOn->integer || g_bHzmShrapnelRepeat || hurtOwnerOnly) {
        return;
    }
    if (mod != MOD_EXPLOSION && mod != MOD_EXPLODEWALL && mod != MOD_GRENADE && mod != MOD_ROCKET
        && mod != MOD_LANDMINE) {
        return;
    }
    if (damage < 60.0f || radius < 96.0f) {
        return; // fires, small script pokes
    }
    {
        const char *m = level.mapname.c_str();
        if (!Q_stricmpn(m, "coop_fl_", 8) || !Q_stricmpn(m, "coop_ea_", 8) || !Q_stricmp(m, "m3l1a")
            || !Q_stricmp(m, "m3l1b")) {
            return;
        }
    }

    bool bWorldBlast = (!attacker || attacker == world);
    if (bWorldBlast) {
        // script damage loops call radiusdamage on one spot over and over: one burst per spot per second
        for (int r = 0; r < 8; r++) {
            float age = level.time - s_fRecent[r]; // negative = left over from an earlier map
            if (age >= 0.0f && age < 1.0f && (s_vRecent[r] - origin).lengthSquared() < 48.0f * 48.0f) {
                return;
            }
        }
        s_vRecent[s_iRecent] = origin;
        s_fRecent[s_iRecent] = level.time;
        s_iRecent            = (s_iRecent + 1) & 7;
    }

    if (level.framenum != s_iShrapFrame) {
        s_iShrapFrame  = level.framenum;
        s_iShrapTraces = 0;
    }
    if (s_iShrapTraces >= COOP_SHRAP_FRAME_TRACES - 8) {
        return; // this frame's fragment budget is spent: the stock blast above still did its damage
    }

    auto tStart = std::chrono::steady_clock::now();

    int iClass;
    if (mod == MOD_GRENADE || mod == MOD_LANDMINE || mod == MOD_ROCKET) {
        iClass = (damage >= 400.0f) ? 1 : 0;
    } else {
        iClass = (damage >= 250.0f || radius >= 450.0f) ? 1 : 0;
    }

    coopShrapBurst_t b;
    b.cls       = &s_coopShrapClass[iClass];
    b.inflictor = inflictor;
    b.attacker  = attacker;
    b.ignore    = ignore;
    b.pass      = (inflictor && inflictor != world) ? inflictor : NULL;
    b.mod       = mod;
    b.reach     = radius * b.cls->reachK;
    if (b.reach < b.cls->reachMin) {
        b.reach = b.cls->reachMin;
    } else if (b.reach > b.cls->reachMax) {
        b.reach = b.cls->reachMax;
    }
    b.marks = b.flesh = b.hits = b.traces = b.ncand = 0;
    b.dmg                                 = 0;
    b.dbg                                 = pDbg->integer;

    // start a little above the blast (a grenade at rest sits on the floor); under a low ceiling, half way up
    trace_t tr = G_Trace(origin, vec_zero, vec_zero, origin + Vector(0, 0, 12), b.pass, MASK_SOLID, qfalse,
                         "ShrapnelLift", qfalse);
    b.start    = origin + (Vector(tr.endpos) - origin) * 0.75f;
    tr = G_Trace(b.start, vec_zero, vec_zero, b.start - Vector(0, 0, 40), b.pass, MASK_SOLID, qfalse,
                 "ShrapnelGround", qfalse);
    bool bGround = tr.fraction < 1.0f;
    s_iShrapTraces += 2;

    // ---- aimed fragments: the men in reach
    int aimed = 0;
    {
        Container<EntityPtr> men;
        Entity              *e;

        for (e = findradius(NULL, b.start, b.reach); e; e = findradius(e, b.start, b.reach)) {
            if (!e->takedamage || !e->IsSubclassOfSentient() || e->health <= 0 || e->deadflag != DEAD_NO
                || e == ignore || e == inflictor || (g_pHzmSpareSplash && e == g_pHzmSpareSplash)) {
                continue;
            }
            men.AddObject(EntityPtr(e));
        }

        aimed = 0;
        for (int i = 1; i <= men.NumObjects() && aimed < COOP_SHRAP_AIMED_MAX; i++) {
            e = men.ObjectAt(i);
            if (!e || e->health <= 0 || e->deadflag != DEAD_NO) {
                continue; // an earlier fragment finished him
            }
            Vector d    = e->centroid - b.start;
            float  dist = d.length();
            if (dist > b.reach) {
                continue;
            }
            if (dist < 16.0f) {
                dist = 16.0f;
            }
            float w = e->maxs[0] - e->mins[0];
            if (w < e->maxs[1] - e->mins[1]) {
                w = e->maxs[1] - e->mins[1];
            }
            float h   = e->maxs[2] - e->mins[2];
            float sa  = (w * h) / (dist * dist);
            if (sa > 2.0f) {
                sa = 2.0f;
            }
            float lam = b.cls->neff * sa / 6.9f;
            if (bGround && d[2] < -0.35f * dist) {
                lam *= 0.3f; // below a ground burst: most of that cone went into the ground
            }
            int n = CoopShrapPoisson(lam, b.cls->perTarget);
            for (int f = 0; f < n && aimed < COOP_SHRAP_AIMED_MAX; f++) {
                if (s_iShrapTraces >= COOP_SHRAP_FRAME_TRACES) {
                    break;
                }
                e = men.ObjectAt(i);
                if (!e) {
                    break;
                }
                Vector p;
                p[0] = e->absmin[0] + (e->absmax[0] - e->absmin[0]) * (0.3f + 0.4f * random());
                p[1] = e->absmin[1] + (e->absmax[1] - e->absmin[1]) * (0.3f + 0.4f * random());
                p[2] = e->absmin[2] + (e->absmax[2] - e->absmin[2]) * (0.15f + 0.75f * random()); // the body, not the empty corners of his box (a deep trace misses those)
                Vector dir = p - b.start;
                float  pl  = dir.normalize();
                CoopShrapFragment(b, dir, pl + 48.0f);
                aimed++;
            }
        }
    }

    // ---- the spray: what it meets (walls, crates, objects, anyone the aimed pass left out)
    {
        int n      = b.cls->spray;
        int budget = COOP_SHRAP_FRAME_TRACES - s_iShrapTraces;
        if (n > budget) {
            n = budget;
        }
        for (int i = 0; i < n; i++) {
            float yaw = DEG2RAD((360.0f / b.cls->spray) * (i + random()));
            float el;
            if (bGround) {
                el = -8.0f + 63.0f * powf(random(), 1.5f); // low and upward, most of them near flat
            } else {
                el = -60.0f + 120.0f * random(); // an air burst throws all round
            }
            el = DEG2RAD(el);
            Vector dir(cosf(el) * cosf(yaw), cosf(el) * sinf(yaw), sinf(el));
            CoopShrapFragment(b, dir, b.reach);
        }
    }

    CoopShrapQueueNearest(b);

    if (pDbg->integer) {
        long long us =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - tStart).count();
        gi.Printf(
            "^~^~^ SHRAP class=%s mod=%d dmg=%.0f rad=%.0f reach=%.0f traces=%d aimed=%d hits=%d fragdmg=%.0f marks=%d "
            "flesh=%d frame=%d us=%lld at (%.0f %.0f %.0f) t=%.2f\n",
            b.cls->name, mod, damage, radius, b.reach, b.traces, aimed, b.hits, b.dmg, b.marks, b.flesh, s_iShrapTraces, us,
            origin[0], origin[1], origin[2], level.time
        );
    }
}

void RadiusDamage(
    Vector   origin,
    Entity  *inflictor,
    Entity  *attacker,
    float    damage,
    Entity  *ignore,
    int      mod,
    float    radius,
    float    knockback,
    qboolean constant_damage,
    Weapon  *weap,
    bool     hurtOwnerOnly
)
{
    float               points;
    Entity             *ent;
    Vector              org;
    Vector              dir;
    float               dist;
    int                 i;
    Container<Entity *> ents;
    const float         fHzmFeet = g_fHzmBlastFeet; // [bug-14100] taken here: a blast set off by this one is a stock blast
    const float         fHzmHalf = g_fHzmBlastHalf; // [bug-14108] the same

    g_fHzmBlastFeet = 0.0f;
    g_fHzmBlastHalf = 0.0f;

    if (g_showdamage->integer) {
        Com_Printf("radiusdamage");
        Com_Printf("{\n");
        Com_Printf("origin: %f %f %f\n", origin[0], origin[1], origin[2]);

        if (inflictor) {
            Com_Printf("inflictor: (entnum %d, radnum %d)\n", inflictor->entnum, inflictor->radnum);
        }

        if (attacker) {
            Com_Printf("attacker: (entnum %d, radnum %d)\n", attacker->entnum, attacker->radnum);
        }

        Com_Printf("damage: %f\n", damage);

        if (ignore) {
            Com_Printf("ignore: (entnum %d, radnum %d)\n", ignore->entnum, ignore->radnum);
        }

        Com_Printf("mod: %d\n", mod);
        Com_Printf("radius: %f\n", radius);
        Com_Printf("knockback: %f\n", knockback);
        Com_Printf("constant_damage: %d\n", constant_damage);

        if (weap) {
            Com_Printf("weapon %s\n", weap->getName().c_str());
        }

        Com_Printf("hurtOwnerOnly: %d\n", hurtOwnerOnly);
        Com_Printf("}\n");
    }

    // HZM coop - TINNITUS BLAST-PROXIMITY PING. Every explosion (grenade / rocket / barrel / landmine / script
    // radiusdamage / vehicle wreck) funnels through RadiusDamage, so flag every nearby PLAYER right here -
    // REGARDLESS of whether they actually take damage. Behind cover, outside the blast's damage radius, or with
    // the big coop HP pool soaking it up, the ears still ring. We publish a per-player script var
    // coop_blastPing = closeness (0..1, 1 = point-blank); coop_mod/tinnitus.scr reads it each frame and rings +
    // muffles scaled by it, then clears it. Distance ONLY, no sight trace - concussion/sound wraps around cover.
    // coop_tinnitusBlast 0 disables; coop_tinnitusBlastRange = the audible radius (default 500). Keep the
    // STRONGEST ping if several blasts land in the same frame.
    {
        cvar_t *pTB = gi.Cvar_Get("coop_tinnitusBlast", "1", CVAR_ARCHIVE);
        if (pTB && pTB->integer) {
            cvar_t *pTBR    = gi.Cvar_Get("coop_tinnitusBlastRange", "500", CVAR_ARCHIVE);
            float   fRange  = (pTBR && pTBR->value > 0.0f) ? pTBR->value : 500.0f;
            int     pi;
            for (pi = 0; pi < game.maxclients; pi++) {
                gentity_t *ped = &g_entities[pi];
                if (!ped->inuse || !ped->client || !ped->entity) {
                    continue;
                }
                Entity *plent = ped->entity;
                if (!plent->IsSubclassOfPlayer() || plent->health <= 0) {
                    continue;
                }
                float fDist = (plent->centroid - origin).length();
                if (fDist >= fRange) {
                    continue;
                }
                float           fClose = 1.0f - (fDist / fRange); // 0..1, nearer = louder / longer
                ScriptVariable *pv     = plent->Vars()->GetVariable("coop_blastPing");
                // bug-948: NEVER floatValue() an untyped slot. A script read of an unset field
                // leaves the variable existing as VARIABLE_NONE; casting that throws a
                // ScriptException OUT OF RadiusDamage, killing the whole calling chain
                // (crater fires, ThrobbingBox BlowUp -> e1l2 artillery objective stuck).
                float fPrev = -1.0f;
                if (pv && (pv->GetType() == VARIABLE_FLOAT || pv->GetType() == VARIABLE_INTEGER)) {
                    fPrev = pv->floatValue();
                }
                if (fClose > fPrev) {
                    plent->Vars()->SetVariable("coop_blastPing", fClose);
                }
            }
        }
    }

    ent = findradius(NULL, origin, radius);

    while (ent) {
        // Add ents that has contents
        if (ent->getContents()) {
            ents.AddObject(ent);
        }

        ent = findradius(ent, origin, radius);
    }

    // Sort by the nearest to the fartest entity
    if (ents.NumObjects()) {
        VectorCopy(origin, radiusdamage_origin);
        ents.Sort(radiusdamage_compare);
    }

    for (i = 1; i <= ents.NumObjects(); i++) {
        ent = ents.ObjectAt(i);

        if (ent == ignore || !(ent->takedamage) || (hurtOwnerOnly && ent != attacker)) {
            continue;
        }
        if (g_pHzmSpareSplash && ent == g_pHzmSpareSplash) { // HZM coop [bug-3416] carried gun: spare the carrier
            continue;
        }

        // Add this in for deathmatch maybe

        const bool bFeet = fHzmFeet > 0.0f && !constant_damage && radius > 0.0f && ent->IsSubclassOfSentient(); // [bug-14100]

        if (bFeet || ent->getContents() == CONTENTS_CLAYPIDGEON
            || G_SightTrace(
                origin, vec_zero, vec_zero, ent->centroid, inflictor, ent, MASK_EXPLOSION, false, "RadiusDamage"
            )) {
            if (constant_damage) {
                points = damage;
            } else {
                float ent_rad;

                ent_rad = fabs(ent->maxs[0] - ent->mins[0]);

                if (ent_rad < fabs(ent->maxs[1] - ent->mins[1])) {
                    ent_rad = fabs(ent->maxs[1] - ent->mins[1]);
                }

                if (ent_rad < fabs(ent->maxs[2] - ent->mins[2])) {
                    ent_rad = fabs(ent->maxs[2] - ent->mins[2]);
                }

                org = ent->centroid;
                dir = org - origin;

                dist = dir.length() - ent_rad;
                if (dist < 0.0f) {
                    dist = 0.0f;
                }

                points = damage - damage * (dist / radius);

                knockback -= knockback * (dist / radius);

                if (points < 0) {
                    points = 0;
                }

                if (knockback < 0) {
                    knockback = 0;
                }
            }

            // reduce the damage a little for self-damage
            if (ent == attacker) {
                points *= 0.9f;
            }

            if (bFeet) { // the original's rule, without the stock self-damage discount
                g_fHzmBlastFeet = fHzmFeet;
                points          = HzmBlastFeetPoints(origin, inflictor, ent, damage, radius);
                g_fHzmBlastFeet = 0.0f;
            } else if (fHzmHalf > 0.0f && !constant_damage && radius > 0.0f && ent->IsSubclassOfSentient()) { // [bug-14108]
                points = HzmBlastHalfPoints(origin, ent, damage, radius, fHzmHalf);
            }

            if (points > 0) {
                // HZM coop - BLAST REACTION STAMP (blastreact1025). Only this loop knows how far the blast was
                // from the victim, so it tells a LIVE actor how hard it was hit BEFORE Damage() sends the
                // survivor its pain event (the pain scripts start synchronously inside Damage and copy these
                // script vars into self.fact; coop_mod/blastreact.scr turns them into flinch / stagger /
                // knockdown). Vars are cleared again right after. Dead bodies are left to the ragdoll path.
                EntityPtr blastPtr;
                bool      bBlastStamped = false;
                if (ent->IsSubclassOfActor() && ent->deadflag == DEAD_NO && ent->health > 0 && radius > 0
                    && (mod == MOD_EXPLOSION || mod == MOD_EXPLODEWALL || mod == MOD_GRENADE || mod == MOD_ROCKET
                        || mod == MOD_LANDMINE || mod == MOD_THROWNOBJECT)) {
                    cvar_t *pBR = gi.Cvar_Get("coop_blastReact", "1", CVAR_ARCHIVE);
                    if (pBR && pBR->integer) {
                        float  fBr  = radius;
                        float  fRd  = fabs(ent->maxs[0] - ent->mins[0]);
                        Vector vBrd = ent->centroid - origin;
                        float  fFrac, fKnock, fStag, fMinDmg;
                        int    iTier;

                        if (fRd < fabs(ent->maxs[1] - ent->mins[1])) {
                            fRd = fabs(ent->maxs[1] - ent->mins[1]);
                        }
                        fFrac = 1.0f - (vBrd.length() - fRd) / fBr;
                        if (fFrac > 1.0f) {
                            fFrac = 1.0f;
                        }
                        if (fFrac > 0.0f) {
                            cvar_t *pK = gi.Cvar_Get("coop_blastKnock", "0.45", CVAR_ARCHIVE);
                            cvar_t *pS = gi.Cvar_Get("coop_blastStagger", "0.22", CVAR_ARCHIVE);
                            cvar_t *pM = gi.Cvar_Get("coop_blastMinDmg", "60", CVAR_ARCHIVE);
                            fKnock     = pK ? pK->value : 0.45f;
                            fStag      = pS ? pS->value : 0.22f;
                            fMinDmg    = pM ? pM->value : 60.0f;

                            iTier = 1;
                            if (damage >= fMinDmg) {
                                if (fFrac >= fKnock || (damage >= 300.0f && fFrac >= fKnock * 0.73f)) {
                                    iTier = 3;
                                } else if (fFrac >= fStag) {
                                    iTier = 2;
                                }
                            }

                            vBrd.z = 0;
                            vBrd.normalize();
                            blastPtr = ent;
                            ent->Vars()->SetVariable("coop_blastDir", vBrd);
                            ent->Vars()->SetVariable("coop_blastFrac", fFrac);
                            ent->Vars()->SetVariable("coop_blastDmg", damage);
                            ent->Vars()->SetVariable("coop_blastTier", iTier);
                            bBlastStamped = true;
                        }
                    }
                }

                // HZM coop [eng102 2026-12-05] the Frontline blast throw (FL FIDELITY AN54 / AN59 / AN60). The disc
                // (XBE 0x94e60, per victim): d = his distance from the blast, R its radius; d < 0.8 R throws him -
                // event 176, which SoldierA_Roamer's behaviour turns into a thrown death (b0 66 -> 67 -> 68 -> b1 888 /
                // 897) except while he is on a gun (b0 20 / 22-24 ignore it). k = max(0.5, 1 - d / R); direction =
                // his normalised offset from the blast with its up set to 0.5 k + 0.5, normalised again; speed
                // 30 k + 20, / 512 m per disc tick. A blast made by script (CREATEEXPLOSION: barrels, set pieces,
                // [blast+0x40] = 1) also takes the def's multipliers on a soldier: up x1.0, speed x2.0 (read on xemu
                // at 0x1b8d50 / 0x1b8cd0); a projectile's (grenade, rocket) does not. Side: the blast record's +8 =
                // (his offset . his forward > 0) = the blast behind him -> 897, else 888. The script that dies him
                // (anim/fl_blast.scr) reads the stamp; only men a map script marked coop_flThrowable 1 qualify.
                if (ent->IsSubclassOfActor() && ent->deadflag == DEAD_NO && ent->health > 0 && radius > 0) {
                    ScriptVariable *pThr = ent->Vars()->GetVariable("coop_flThrowable");
                    ScriptVariable *pMg  = ent->Vars()->GetVariable("flmg");
                    cvar_t         *pOn  = gi.Cvar_Get("coop_flBlastThrow", "1", 0);
                    bool            bThr = pThr && (pThr->GetType() == VARIABLE_INTEGER || pThr->GetType() == VARIABLE_FLOAT)
                                && pThr->intValue() == 1;
                    bool bMg = pMg && (pMg->GetType() == VARIABLE_INTEGER || pMg->GetType() == VARIABLE_FLOAT)
                            && pMg->intValue() == 1;
                    if (bThr && !bMg && pOn && pOn->integer) {
                        Vector vOff = ent->origin - origin;
                        float  fD   = vOff.length();
                        if (fD < 0.8f * radius) {
                            float  fK = 1.0f - fD / radius;
                            float  fH, fV;
                            Vector vN = vOff, vFwd;
                            bool   bScr = !(mod == MOD_GRENADE || mod == MOD_ROCKET);
                            if (fK < 0.5f) {
                                fK = 0.5f;
                            }
                            fH = 0.5f * fK + 0.5f;
                            fV = 30.0f * fK + 20.0f;
                            if (bScr) {
                                fH *= 1.0f;
                                fV *= 2.0f;
                            }
                            if (vN.normalize() <= 0.0f) {
                                AngleVectors(ent->angles, vFwd, NULL, NULL);
                                vN = vFwd * -1.0f;
                            }
                            vN[2] = fH;
                            vN.normalize();
                            vN *= fV * (48.0f * 60.0f / 512.0f); // m / tick -> units / s (48 u / m, 60 ticks / s)
                            AngleVectors(ent->angles, vFwd, NULL, NULL);
                            ent->Vars()->SetVariable("coop_flThrowVel", vN);
                            ent->Vars()->SetVariable("coop_flThrowSide", DotProduct(vOff, vFwd) > 0.0f ? 1 : 0);
                            ent->Vars()->SetVariable("coop_flThrowT", level.time);
                            ent->Vars()->SetVariable("coop_flThrowK", fK);
                            // the disc's throw is always a death; [user 2026-12-05] default coop_flBlastKill 0 = MOHAA's own damage decides
                            // (a survivor is not thrown: the disc has no recovery from 888 / 897; FIDELITY AN60 deviation)
                            cvar_t *pKill = gi.Cvar_Get("coop_flBlastKill", "0", 0);
                            if (pKill && pKill->integer && points < ent->health + 1) {
                                points = ent->health + 1;
                            }
                            Com_Printf(
                                "^~^~^ FLTHROW %d d %.0f R %.0f k %.2f mod %d scr %d side %d vel %.0f %.0f %.0f t %.2f\n",
                                ent->entnum, fD, radius, fK, mod, bScr ? 1 : 0, DotProduct(vOff, vFwd) > 0.0f ? 1 : 0,
                                vN[0], vN[1], vN[2], level.time
                            );
                        }
                    }
                }

                {
                    // HZM coop [dismember C1]: the victim's limb rule needs the REAL blast centre (the position
                    // passed on is his centroid); nested blasts (a pain script blowing a barrel) save / restore.
                    int    iPrevCtx = g_iCoopBlastCtx;
                    vec3_t vPrevOrg;

                    VectorCopy(g_vCoopBlastOrigin, vPrevOrg);
                    g_iCoopBlastCtx = 1;
                    VectorCopy(origin, g_vCoopBlastOrigin);
                    ent->Damage(inflictor, attacker, points, org, dir, vec_zero, knockback, DAMAGE_RADIUS, mod);
                    g_iCoopBlastCtx = iPrevCtx;
                    VectorCopy(vPrevOrg, g_vCoopBlastOrigin);
                }

                if (bBlastStamped && blastPtr) {
                    blastPtr->Vars()->SetVariable("coop_blastTier", 0);
                    blastPtr->Vars()->SetVariable("coop_blastFrac", 0.0f);
                }

                if (g_gametype->integer == GT_SINGLE_PLAYER && weap) {
                    if (ent->IsSubclassOfPlayer() || ent->IsSubclassOfVehicle() || ent->IsSubclassOfVehicleTank()
                        || ent->isSubclassOf(VehicleCollisionEntity)) {
                        weap->m_iNumHits++;
                        weap->m_iNumTorsoShots++;

                        if (attacker && attacker->IsSubclassOfPlayer() && weap->IsSubclassOfTurretGun()) {
                            Player *player = static_cast<Player *>(attacker);

                            player->m_iNumHits++;
                            player->m_iNumTorsoShots++;
                        }
                    }
                }
            }
        }
    }

    if (mod == MOD_EXPLOSION) {
        // Create an earthquake
        new ViewJitter(
            origin, radius + 128.0f, 0.05f, Vector(damage * 0.05f, damage * 0.05f, damage * 0.06f), 0, vec_zero, 0
        );
    }

    // HZM coop - CORPSE IMPULSE: blasts shove settled corpses, so explosions actually THROW bodies
    // instead of leaving them glued where they fell. g_corpseImpulse 0 disables; the value scales it.
    //
    // WHAT A COOP CORPSE ACTUALLY IS, since both of this function's impulse comments used to get it
    // wrong (one said "takedamage off", this one said "SOLID_NOT + MOVETYPE_NONE"): since
    // coop_corpseShootable landed (actor.cpp, bug-1321) a coop AI corpse is SOLID_BBOX +
    // CONTENTS_WEAPONCLIP with the bbox flattened to (-32,-32,0)..(32,32,16), it keeps takedamage
    // DAMAGE_AIM so it can still be shot and gibbed, and it keeps the live MASK_MONSTERSOLID
    // clipmask. Only MOVETYPE_NONE was right, and only once the body has parked on real ground. The
    // old SOLID_NOT + CONTENTS_TRIGGER description is now just the single-player / corpseShootable 0
    // branch. Corpses therefore are NOT skipped by the damage loop above any more - they take radius
    // damage like anything else - so nothing about that loop justifies a second impulse down here.
    //
    // SINGLE AUTHORITY (bug-1974). There used to be TWO of these: this sweep (added 07-04) and an
    // independent copy inside the sorted damage loop above (added 07-01). Neither knew about the
    // other - the comment here used to claim corpses were "skipped by the damage loop above", which
    // was never true of that loop's own impulse block. Both gates matched the same AI corpse, so
    // every blast applied the impulse TWICE, and g_corpseImpulse scaled an effect that landed twice.
    // The loop copy is deleted; this is the only corpse impulse in RadiusDamage.
    //
    // MEASURED, not reasoned (2026-08-20, m3l3, instrumented A/B on the SAME corpse restored to the
    // SAME spot between shots, blast at a fixed offset so frac is identical; each fixed-run repeated
    // after the legacy run and reproducing to the decimal, so the trial has no drift):
    //   blast at frac 0.80   one impulse 240 h / 168 v   both 490 h / 293 v   (exactly this + the loop copy)
    //   blast at frac 0.90   one impulse 270 h / 189 v   both 552 h / 330 v
    // The impulse is 2.04x horizontal and 1.75x vertical. What that does to the THROW depends
    // entirely on what is in the way, which is why the velocity above is the honest number:
    //   flat open ground   121 u -> 441 u   (3.65x further - range goes as horizontal speed x hang time)
    //   partly obstructed   29 u ->  63 u   (2.2x)
    //   body against geometry  32 u -> 32 u  (no difference at all; it is blocked either way)
    //
    // WHY THIS ONE. deadflag == DEAD_DEAD is the honest "settled corpse" test and loses no coverage
    // versus the deleted block's health <= 0: DEAD_DYING is only ever set on Player (player.cpp),
    // while actors go straight to DEAD_DEAD in Actor::Killed (actor.cpp). Excluding players is the
    // point, not an oversight - Player::Killed deliberately parks a dead player as CONTENTS_CORPSE +
    // MASK_DEADSOLID + MOVETYPE_TOSS, and the deleted block was stomping that clipmask down to
    // MASK_SOLID, dropping dead players through playerclip and fences.
    //
    // The clipmask line below is the one thing the deleted block did that this one did not, kept so
    // removing it changes only the impulse and not how a flying body collides: an actor corpse still
    // carries the LIVE MASK_MONSTERSOLID from actor.cpp, which includes body/monsterclip contents, so
    // without this a tossed body snags on living AI and on monsterclip brushes instead of arcing over
    // the world. G_PushEntity only falls back to MASK_SOLID when clipmask is 0, so it must be set.
    //
    // NOT the whole story: an explosive KILL also gets a separate death impulse in Actor::Killed
    // (actor.cpp, up to 420 * g_corpseImpulse along the blast normal). That one still stacks with
    // this sweep on the killing blast. Deliberately left alone - it is a different feature with its
    // own tuning, and collapsing it is a separate decision.
    if (g_corpseImpulse->value > 0 && radius > 0) {
        Entity *pBody;

        for (pBody = findradius(NULL, origin, radius); pBody; pBody = findradius(pBody, origin, radius)) {
            Vector vPush;
            float  fFrac;

            if (!pBody->IsSubclassOfSentient() || pBody->IsSubclassOfPlayer()
                || pBody->deadflag != DEAD_DEAD) {
                continue;
            }

            vPush = pBody->centroid - origin;
            fFrac = 1.0f - vPush.length() / radius;
            if (fFrac <= 0) {
                continue;
            }

            vPush.z = 0;
            vPush.normalize();
            pBody->setMoveType(MOVETYPE_TOSS);
            pBody->edict->clipmask = MASK_SOLID;
            pBody->velocity += vPush * (300.0f * fFrac * g_corpseImpulse->value);
            pBody->velocity.z += 210.0f * fFrac * g_corpseImpulse->value;
        }
    }

    // HZM coop - SHRAPNEL (coop_shrapnel). Runs AFTER the stock blast above, which is left exactly as it was.
    CoopShrapnelBurst(origin, inflictor, attacker, damage, ignore, mod, radius, hurtOwnerOnly);
}

void FlashPlayers(Vector org, float r, float g, float b, float a, float radius, float time, int type)
{
    trace_t    trace;
    Vector     delta;
    float      length;
    Player    *player;
    gentity_t *ed;
    int        i;
    Entity    *ent;
    float      newa = 1;

    for (i = 0; i < game.maxclients; i++) {
        ed = &g_entities[i];
        if (!ed->inuse || !ed->entity) {
            continue;
        }

        ent = ed->entity;
        if (!ent->IsSubclassOfPlayer()) {
            continue;
        }

        player = (Player *)ent;

        if (!player->WithinDistance(org, radius)) {
            continue;
        }

        trace = G_Trace(org, vec_zero, vec_zero, player->origin, player, MASK_OPAQUE, qfalse, "FlashPlayers");
        if (trace.fraction != 1.0) {
            continue;
        }

        delta  = org - trace.endpos;
        length = delta.length();

        // If alpha is specified, then modify it by the amount of distance away from the flash the player is
        if (a != -1) {
            newa = a * (1 - length / radius);
        }

        level.m_fade_alpha      = newa;
        level.m_fade_color[0]   = r;
        level.m_fade_color[1]   = g;
        level.m_fade_color[2]   = b;
        level.m_fade_time       = time;
        level.m_fade_time_start = time;

        if (type == 1) {
            level.m_fade_style = additive;
        } else {
            level.m_fade_style = alphablend;
        }

        //      gi.SendServerCommand( NULL, va( "fadein %0.2f %0.2f %0.2f %0.2f %i",time*1000,r*newa,g*newa,b*newa,type ) );
    }
}

const char *G_LocationNumToDispString(int iLocation)
{
    switch (iLocation) {
    case -2:
    case -1:
        return "";
    case 0:
        return "head";
    case 1:
        return "helmet";
    case 2:
        return "neck";
    case 3:
        return "upper torso";
    case 4:
        return "middle torso";
    case 5:
        return "lower torso";
    case 6:
        return "pelvis";
    case 7:
        return "upper right arm";
    case 8:
        return "upper left arm";
    case 9:
        return "upper right leg";
    case 10:
        return "upper left leg";
    case 11:
        return "lower right arm";
    case 12:
        return "lower left arm";
    case 13:
        return "lower right leg";
    case 14:
        return "lower left leg";
    case 15:
        return "right hand";
    case 16:
        return "left hand";
    case 17:
        return "right foot";
    case 18:
        return "left foot";
    default:
        return "";
    }
}
