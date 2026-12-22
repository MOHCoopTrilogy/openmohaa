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

// object.cpp : Object (used by common TIKIs)

#include "g_local.h"
#include "object.h"
#include "sentient.h"
#include "misc.h"
#include "explosion.h"
#include "decals.h" // HZM coop [dismember C2] the landed limb's pool
#include "gibs.h"
#include "specialfx.h"
#include "g_phys.h"
#include "game.h"
#include "../script/scriptexception.h"

Event EV_Object_HandleSetModel
(
    "handlespawn",
    EV_DEFAULT,
    NULL,
    NULL,
    "Internal usage",
    EV_NORMAL
);

CLASS_DECLARATION(Animate, Object, NULL) {
    {NULL, NULL}
};

Event EV_InteractObject_Setup
(
    "_setup",
    EV_DEFAULT,
    NULL,
    NULL,
    "Sets up an object."
);

Event EV_InteractObject_KilledEffect
(
    "killedeffect",
    EV_DEFAULT,
    NULL,
    NULL,
    "Sets the tiki it will spawn when it's destroyed",
    EV_NORMAL
);

Event EV_InteractObject_HitEffect
(
    "hiteffect",
    EV_DEFAULT,
    NULL,
    NULL,
    "Sets the tiki it will spawn when it's hit",
    EV_NORMAL
);

CLASS_DECLARATION(Animate, InteractObject, "interactobject") {
    {&EV_Damage,                      &InteractObject::Damaged          },
    {&EV_Killed,                      &InteractObject::Killed           },
    {&EV_InteractObject_Setup,        &InteractObject::Setup            },
    {&EV_InteractObject_HitEffect,    &InteractObject::EventHitEffect   },
    {&EV_InteractObject_KilledEffect, &InteractObject::EventKilledEffect},
    {NULL,                            NULL                              }
};

InteractObject::InteractObject() {}

void InteractObject::Setup(Event *ev)
{
    if (!health) {
        // Set the bounding box as health
        health = (maxs - mins).length();
    }

    max_health = health;
    deadflag   = DEAD_NO;

    NewAnim("idle");
    link();
}

void InteractObject::EventHitEffect(Event *ev)
{
    m_sHitEffect = ev->GetString(1);
}

void InteractObject::EventKilledEffect(Event *ev)
{
    m_sKilledEffect = ev->GetString(1);
}

void InteractObject::Damaged(Event *ev)
{
    if (m_sHitEffect.length()) {
        // Spawn a temporary hit effect
        Animate *temp = new Animate();
        temp->PostEvent(EV_Remove, 1.f);
        temp->setModel(m_sHitEffect);
        temp->NewAnim("idle");
    }

    Entity::DamageEvent(ev);
}

void InteractObject::Killed(Event *ev)
{
    Entity     *ent;
    Entity     *attacker;
    Vector      dir;
    const char *name;

    takedamage = DAMAGE_NO;
    deadflag   = DEAD_NO;
    setSolidType(SOLID_NOT);
    edict->s.renderfx |= RF_DONTDRAW;

    if (edict->solid == SOLID_NOT || edict->solid == SOLID_TRIGGER) {
        edict->r.svFlags |= SVF_NOCLIENT;
    }

    if (m_sKilledEffect.length()) {
        // Spawn a temporary killed effect
        Animate *temp = new Animate();
        temp->PostEvent(EV_Remove, 1.f);
        temp->setModel(m_sKilledEffect);
        temp->NewAnim("idle");
    }

    attacker = ev->GetEntity(1);
    if (killtarget.c_str() && killtarget[0]) {
        // Kill all targets
        for (ent = G_FindTarget(NULL, killtarget.c_str()); ent; ent = G_FindTarget(ent, killtarget.c_str())) {
            ent->PostEvent(EV_Remove, 0);
        }
    }

    if (target.c_str() && target[0]) {
        // Activate all targets
        for (ent = G_FindTarget(NULL, target.c_str()); ent; ent = G_FindTarget(ent, target.c_str())) {
            Event *event = new Event(EV_Activate);
            event->AddEntity(attacker);

            ent->ProcessEvent(event);
        }
    }

    // Remove ourself
    PostEvent(EV_Remove, 0);
}

void InteractObject::Archive(Archiver& arc)
{
    Animate::Archive(arc);

    arc.ArchiveString(&m_sHitEffect);
    arc.ArchiveString(&m_sKilledEffect);
}

/*****************************************************************************/
/*QUAKED func_throwobject (0 0.25 0.5) (-16 -16 0) (16 16 32)

This is an object you can pickup and throw at people
******************************************************************************/

Event EV_ThrowObject_Pickup
(
    "pickup",
    EV_DEFAULT,
    "es",
    "entity tag_name",
    "Picks up this throw object and attaches it to the entity.",
    EV_NORMAL
);
Event EV_ThrowObject_Throw
(
    "throw",
    EV_DEFAULT,
    "efeF",
    "owner speed targetent grav",
    "Throw this throw object.",
    EV_NORMAL
);
Event EV_ThrowObject_PickupOffset
(
    "pickupoffset",
    EV_DEFAULT,
    "v",
    "pickup_offset",
    "Sets the pickup_offset.",
    EV_NORMAL
);
Event EV_ThrowObject_ThrowSound
(
    "throwsound",
    EV_DEFAULT,
    "s",
    "throw_sound",
    "Sets the sound to play when object is thrown.",
    EV_NORMAL
);

CLASS_DECLARATION(Animate, ThrowObject, "func_throwobject") {
    {&EV_Touch,                    &ThrowObject::Touch       },
    {&EV_ThrowObject_Pickup,       &ThrowObject::Pickup      },
    {&EV_ThrowObject_Throw,        &ThrowObject::Throw       },
    {&EV_ThrowObject_PickupOffset, &ThrowObject::PickupOffset},
    {&EV_ThrowObject_ThrowSound,   &ThrowObject::ThrowSound  },
    {NULL,                         NULL                      }
};

ThrowObject::ThrowObject()
{
    if (LoadingSavegame) {
        // Archive function will setup all necessary data
        return;
    }
    pickup_offset = vec_zero;
}

void ThrowObject::PickupOffset(Event *ev)
{
    pickup_offset = edict->s.scale * ev->GetVector(1);
}

void ThrowObject::ThrowSound(Event *ev)
{
    throw_sound = ev->GetString(1);
}

void ThrowObject::Touch(Event *ev)
{
    Entity *other;

    if (movetype != MOVETYPE_BOUNCE) {
        return;
    }

    other = ev->GetEntity(1);
    assert(other);

    if (other->isSubclassOf(Teleporter)) {
        return;
    }

    if (other->entnum == owner) {
        return;
    }

    if (throw_sound.length()) {
        StopLoopSound();
    }

    if (other->takedamage) {
        other->Damage(
            this,
            G_GetEntity(owner),
            size.length() * velocity.length() / 400,
            origin,
            velocity,
            level.impact_trace.plane.normal,
            32,
            0,
            MOD_THROWNOBJECT
        );
    }

    Damage(this, this, max_health, origin, velocity, level.impact_trace.plane.normal, 32, 0, MOD_THROWNOBJECT);
}

void ThrowObject::Throw(Event *ev)
{
    Entity   *owner;
    Sentient *targetent;
    float     speed;
    float     traveltime;
    float     vertical_speed;
    Vector    target;
    Vector    dir;
    float     grav;
    Vector    xydir;
    Event    *e;

    owner = ev->GetEntity(1);
    assert(owner);

    if (!owner) {
        ScriptError("owner == NULL");
        return;
    }

    speed = ev->GetFloat(2);
    if (!speed) {
        speed = 1;
    }

    targetent = (Sentient *)ev->GetEntity(3);
    assert(targetent);
    if (!targetent) {
        ScriptError("targetent == NULL");
        return;
    }

    if (ev->NumArgs() == 4) {
        grav = ev->GetFloat(4);
    } else {
        grav = 1;
    }

    e = new Event(EV_Detach);
    ProcessEvent(e);

    this->owner       = owner->entnum;
    edict->r.ownerNum = owner->entnum;

    gravity = grav;

    if (targetent->IsSubclassOfSentient()) {
        target = targetent->origin;
        target.z += targetent->viewheight;
    } else {
        target = targetent->centroid;
    }

    setMoveType(MOVETYPE_BOUNCE);
    setSolidType(SOLID_BBOX);
    edict->clipmask = MASK_PROJECTILE;

    dir            = target - origin;
    xydir          = dir;
    xydir.z        = 0;
    traveltime     = xydir.length() / speed;
    vertical_speed = (dir.z / traveltime) + (0.5f * gravity * sv_gravity->value * traveltime);
    xydir.normalize();

    // setup ambient flying sound
    if (throw_sound.length()) {
        LoopSound(throw_sound.c_str());
    }

    velocity   = speed * xydir;
    velocity.z = vertical_speed;

    angles = velocity.toAngles();
    setAngles(angles);

    avelocity.x = crandom() * 200;
    avelocity.y = crandom() * 200;
    takedamage  = DAMAGE_YES;
}

void ThrowObject::Pickup(Event *ev)
{
    Entity *ent;
    Event  *e;
    str     bone;

    ent = ev->GetEntity(1);

    assert(ent);
    if (!ent) {
        return;
    }
    bone = ev->GetString(2);

    setOrigin(pickup_offset);

    e = new Event(EV_Attach);
    e->AddEntity(ent);
    e->AddString(bone);
    ProcessEvent(e);

    edict->s.renderfx &= ~RF_FRAMELERP;
}

void ThrowObject::Archive(Archiver& arc)
{
    Animate::Archive(arc);

    arc.ArchiveInteger(&owner);
    arc.ArchiveVector(&pickup_offset);
    arc.ArchiveString(&throw_sound);
}

CLASS_DECLARATION(Entity, HelmetObject, "helmetobject") {
    // HZM coop: G_Physics_Toss delivers EV_Stop (not EV_Touch) when a SOLID_NOT toss entity
    // lands (g_phys.cpp ~1162), so this settle handler was unreachable dead code.
    {&EV_Stop, &HelmetObject::HelmetTouch},
    {NULL,     NULL                      }
};

HelmetObject::HelmetObject()
{
    // HZM coop: popped helmets vanished after 5s, easy to miss mid-firefight
    static cvar_t *g_helmetlife = NULL;

    if (LoadingSavegame) {
        return;
    }

    setSolidType(SOLID_NOT);
    setMoveType(MOVETYPE_TOSS);
    setSize(Vector(-2, -2, -2), Vector(2, 2, 2));
    // HZM coop [2026-10-25, bug-4211] "helmets sometimes still float in the air after someone is killed". MASK_VIEWSOLID carries
    // CONTENTS_TRIGGER and CONTENTS_PLAYERCLIP, so a popped helmet stops (EV_Stop -> parked MOVETYPE_NONE) on any invisible clip
    // brush or trigger volume it meets, which maps are carpeted in - the very defect that froze severed heads in mid-air
    // (HeadGibObject, bug-1915) and stranded magazines (CoopMagObject). Same recipe as the magazine: real world + fence only,
    // and not a walking soldier's body either. NOT plain MASK_SOLID: a live actor carries CONTENTS_NOBOTCLIP, so a helmet popped
    // inside the head of a man who has not finished dying would start solid and never fall (measured: 34 of 40 hung at head height).
    edict->clipmask = MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP);

    if (!g_helmetlife) {
        g_helmetlife = gi.Cvar_Get("g_helmetlife", "30", 0);
    }

    PostEvent(EV_Remove, g_helmetlife->value > 0 ? g_helmetlife->value : 5);
}

Event EV_CoopHeadSettle
(
    "_coop_head_settle",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop - trace the severed head down onto the floor and park it",
    EV_NORMAL
);

CLASS_DECLARATION(Entity, HeadGibObject, "headgibobject") {
    {&EV_Stop,           &HeadGibObject::HeadGibStop  },
    {&EV_CoopHeadSettle, &HeadGibObject::CoopHeadSettle},
    {NULL,               NULL                         }
};

/*
=================
HeadGibObject::CoopHeadSettle   (HZM coop [user 2026-08-17])

"severed heads do not seem to still land."

Two attempts at fixing this through the collision box failed, so this stops relying on the box at
all. The gib draws a whole body in bind pose with only the head visible, so the head MESH is
displaced from the entity ORIGIN by m_vCoopHeadOfs - and physics only ever knows about the origin.

This traces DOWNWARD FROM THE VISIBLE HEAD, and when it finds floor within reach it places the
entity so that the head - not the origin - rests just above that floor, then stops the physics. It
re-posts itself a few times a second while the head is still moving, so it catches the landing
whether the box behaved or not, and it gives up after a bounded number of tries so a head thrown
off a cliff cannot poll forever.
=================
*/
void HeadGibObject::CoopHeadSettle(Event *ev)
{
    Vector  headPos, start, end;
    trace_t tr;

    if (movetype == MOVETYPE_NONE) {
        return; // already parked
    }

    m_iCoopSettleTries++;
    if (m_iCoopSettleTries > 120) {
        return; // ~30s of falling: it is not coming back, let the fade remove it
    }

    headPos = origin + m_vCoopHeadOfs;

    //
    // [user 2026-08-18] THE ALLSOLID FREEZE - bug-1915, and the real reason four earlier fixes each
    // changed nothing. g_phys.cpp already documents this for bug-923: an allsolid trace returns
    // fraction 0 and a ZEROED plane, so the `normal[2] > 0.7` ground test can never pass and the
    // entity's position freezes at its drop origin while avelocity keeps spinning it. That unstick
    // was written for MOVETYPE_TOSS items and EXPLICITLY EXCLUDES gibs.
    //
    // Our head hits it every time, because its collision box is deliberately offset ~60 units UP
    // onto the head mesh - which leaves the ORIGIN down at the corpse's feet, at floor level and
    // frequently in solid. So the head froze the moment it spawned and the mesh drew a head-height
    // above that frozen origin: "floats where the body was". The solid type, the settle think and
    // the clipmask all governed how it FELL, which is why fixing each of them was invisible.
    //
    // Detect the freeze the way bug-923 does - the origin not moving - and snap the HEAD, not the
    // origin, down onto real ground. MASK_SOLID excludes CONTENTS_BODY, so unlike the first version
    // of this think it cannot park on the corpse it just came off.
    //
    if ((origin - m_vCoopLastOrigin).lengthSquared() < 1.0f) {
        m_iCoopStuckFrames++;
    } else {
        m_iCoopStuckFrames = 0;
        m_vCoopLastOrigin  = origin;
    }

    if (m_iCoopStuckFrames >= 3) {
        tr = G_Trace(headPos, Vector(-2, -2, -2), Vector(2, 2, 2), headPos - Vector(0, 0, 8192),
                     this, MASK_SOLID, qfalse, "HeadGibObject::CoopHeadSettle_stuck");
        if (!tr.startsolid && tr.fraction < 1.0f) {
            setOrigin(Vector(tr.endpos) + Vector(0, 0, 3) - m_vCoopHeadOfs);
        }
        velocity  = vec_zero;
        avelocity = vec_zero;
        setMoveType(MOVETYPE_NONE);
        return;
    }

    // normal landing: once the head itself is falling onto ground, rest it there
    if (velocity[2] <= 0.0f) {
        start = headPos + Vector(0, 0, 2);
        end   = headPos - Vector(0, 0, 6);
        tr    = G_Trace(start, Vector(-2, -2, -2), Vector(2, 2, 2), end, this, MASK_SOLID, qfalse,
                        "HeadGibObject::CoopHeadSettle");
        if (tr.fraction < 1.0f && !tr.startsolid && !tr.allsolid && tr.plane.normal[2] > 0.7f) {
            setOrigin(Vector(tr.endpos) + Vector(0, 0, 3) - m_vCoopHeadOfs);
            velocity  = vec_zero;
            avelocity = vec_zero;
            setMoveType(MOVETYPE_NONE);
            return;
        }
    }

    PostEvent(EV_CoopHeadSettle, 0.1f);
}

HeadGibObject::HeadGibObject()
{
    // HZM coop [user 2026-08-17] - lifetime is deliberately SHORT. The first decap attempt
    // (bug-856) left 30s entities behind and, on a count-scaled horde, the survivors piled up and
    // hitched the fixed-rate server sim - which surfaced as every AI stuttering and not shooting.
    static cvar_t *pLife = NULL;

    if (LoadingSavegame) {
        return;
    }

    // [user 2026-08-17] "severed heads didnt land on the ground". SOLID_NOT was the whole
    // problem: a non-solid entity does not collide with the world, so MOVETYPE_TOSS just fell
    // forever and no amount of tuning the settle trace could catch it - the head was never going
    // to stop. This is the engine's OWN gib recipe from gibs.cpp:64-65 (MOVETYPE_GIB +
    // SOLID_BBOX), which falls, lands, and does not block players. Copy the working recipe rather
    // than invent a third physics setup.
    setSolidType(SOLID_BBOX);
    setMoveType(MOVETYPE_GIB);
    // [user 2026-08-17] "the head does come off but it clips thru the ground". The box was +/-3, so
    // it settled with the ORIGIN only 3 units above the floor - and a head is far bigger than that,
    // so most of the mesh ended up buried. Dropping mins.z well below the origin makes the box rest
    // higher and lifts the whole head clear. Width is widened to match a head rather than a marble,
    // so it also stops rolling into thin geometry. coop_decapHeadRise tunes the sit height live if
    // it still looks buried or now floats.
    // A provisional box only - CoopGoreTryDecapitate re-sizes this onto the head's bind-pose
    // position the moment the model is known, which is what actually makes it land correctly.
    setSize(Vector(-6, -6, -6), Vector(6, 6, 6));
    // [user 2026-08-17] "heads still float when they get shot off and then eventually disappear",
    // AFTER the SOLID_BBOX + MOVETYPE_GIB fix was genuinely compiled in. The physics setup was
    // right by then; the CLIPMASK was not. MASK_VIEWSOLID includes CONTENTS_TRIGGER
    // (bg_public.h:642), so the head's falling trace stopped on the first TRIGGER BRUSH it touched
    // - and maps are carpeted in trigger volumes, many of them covering the whole play area. The
    // head hit one immediately, stopped in mid-air, and sat there until its lifetime expired.
    // The engine's own Gib sets NO clipmask at all and so inherits Entity's default MASK_SOLID
    // (entity.cpp:1749), which is solid + playerclip + fence and no triggers. Copy the recipe that
    // works rather than keep a mask that was only ever meant for view traces.
    edict->clipmask = MASK_SOLID;

    if (!pLife) {
        pLife = gi.Cvar_Get("coop_decapLife", "0", CVAR_ARCHIVE); // 0 = persist like a corpse
    }

    m_vCoopHeadOfs      = vec_zero; // filled in by CoopGoreTryDecapitate once the model is known
    m_iCoopSettleTries  = 0;
    m_vCoopLastOrigin   = vec_zero;
    m_iCoopStuckFrames  = 0;
    // [user 2026-08-18] The settle think is SCHEDULED AGAIN. It was unscheduled on 08-17 because it
    // parked the head on the corpse - but the real defect there was tracing with MASK_VIEWSOLID,
    // and MASK_SOLID excludes CONTENTS_BODY so it cannot hit a corpse at all. It has to exist:
    // MOVETYPE_GIB is excluded from the bug-923 allsolid unstick in g_phys.cpp, and our offset
    // collision box puts the head's ORIGIN at floor level, so it hits that freeze every single
    // time (bug-1915). The think is what detects it and snaps the head down to real ground.
    PostEvent(EV_CoopHeadSettle, 0.1f);
    // [user 2026-08-17] "I think they should last way longer before they despawn" - and corpses in
    // this mod already persist for the whole map (coop_corpseLife 0 = keep forever), so a head
    // evaporating next to a body that does not was inconsistent anyway.
    //
    // coop_decapLife 0 (the new default) = NO timer at all: the head stays like the corpse does.
    // What keeps that from becoming the entity leak that the 4-second original was guarding against
    // is a global CAP on live heads instead - see CoopDecapRegisterHead in sentient.cpp, which fades
    // the oldest once coop_decapMax are on the ground. Bounded either way, but bounded by COUNT
    // rather than by a stopwatch, which is what actually matters to the entity pool.
    if (pLife->value > 0) {
        Event *fade = new Event(EV_Fade);
        fade->AddFloat(1.5f); // seconds to fade out, then it removes itself
        PostEvent(fade, pLife->value);
    }
}

void HeadGibObject::HeadGibStop(Event *ev)
{
    avelocity = vec_zero;
    setMoveType(MOVETYPE_NONE);
}

// HZM coop [user 2026-09-04] MAGAZINE EJECT - see the class comment in object.h for why SOLID_NOT,
// why MOVETYPE_BOUNCE and why this clipmask and not another.
Event EV_CoopMagThink
(
    "_coop_mag_think",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop - fall, bounce and rest of a dropped magazine",
    EV_NORMAL
);

CLASS_DECLARATION(Entity, CoopMagObject, "coopmagobject") {
    {&EV_Stop,         &CoopMagObject::CoopMagStop },
    {&EV_CoopMagThink, &CoopMagObject::CoopMagThink},
    {NULL,             NULL                        }
};

// HZM coop [gorefloat] THE REAL MESH BOXES of everything CoopEjectMagazine can be given, in model space at scale 1 of
// the entity (the tik's own scale included), skinned at frame 0 of the model's idle. The TIKI bounds cannot be used: they
// are the .skc's, which always take the origin in and for several retail clips belong to the whole weapon the clip was
// cut out of (mp40_clip: -26.7 .. 23.4 for a 12 unit magazine). Measured by docs/proposals/gorefloat_2026-12-20/magtab.py.
typedef struct {
    const char *name;
    vec3_t      mins, maxs;
} coopMagBox_t;

static const coopMagBox_t s_coopMagBoxes[] = {
    {"bar_clip.tik", {-0.48f, -1.43f, -3.21f}, {4.09f, 0.11f, 3.63f}},
    {"colt_clip.tik", {0.11f, 0.25f, -2.12f}, {7.10f, 1.24f, 0.24f}},
    {"enfield_clip1.tik", {-0.29f, -0.04f, 0.05f}, {2.12f, 0.40f, 3.80f}},
    {"enfield_clip2.tik", {-0.37f, -0.06f, 0.07f}, {2.75f, 0.52f, 4.94f}},
    {"g43_clip.tik", {-10.06f, -1.90f, -0.50f}, {-5.32f, 1.92f, 0.46f}},
    {"it_w_beretta_clip.tik", {-2.27f, -0.53f, -6.61f}, {1.57f, 0.51f, 0.39f}},
    {"it_w_carcano_clip.tik", {-1.81f, -0.23f, -1.36f}, {1.80f, 0.20f, 1.36f}},
    {"kar98_clip_reload.tik", {-3.61f, -3.87f, -2.07f}, {1.29f, -0.76f, 0.43f}},
    {"mp40_clip.tik", {-0.86f, -0.45f, -4.22f}, {0.86f, 0.45f, 7.82f}},
    {"mp44_clip.tik", {0.09f, -1.41f, -3.35f}, {4.80f, 1.98f, 9.48f}},
    {"nagant_pistol_shell.tik", {-0.26f, -0.26f, -0.71f}, {0.26f, 0.26f, 0.71f}},
    {"p38_clip.tik", {1.19f, 0.20f, -2.92f}, {8.24f, 1.15f, -0.17f}},
    {"silencedpistol_clip.tik", {1.60f, -0.01f, -3.07f}, {9.83f, 1.20f, 1.23f}},
    {"springfield_clip_reload.tik", {-1.70f, -2.39f, -1.84f}, {3.03f, -1.36f, -0.72f}},
    {"sten_clip.tik", {-14.56f, 3.49f, -13.33f}, {-1.79f, 4.98f, -11.11f}},
    {"thompson_clip.tik", {-6.08f, -0.02f, -1.06f}, {5.44f, 1.00f, 1.14f}},
};

CoopMagObject::CoopMagObject()
{
    static cvar_t *pLife = NULL;

    m_fLast = m_fStart = m_fStill = 0;
    m_iBounces = 0;
    m_iRest    = 0;
    m_bLanded  = false;

    if (LoadingSavegame) {
        return;
    }

    if (!pLife) {
        pLife = gi.Cvar_Get("coop_magEjectLife", "20", CVAR_ARCHIVE);
    }

    setSolidType(SOLID_NOT);
    setMoveType(MOVETYPE_BOUNCE);
    edict->clipmask = MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX);
    // NO setSize HERE ON PURPOSE. Entity::setModel zeroes mins/maxs, calls SetSize(), and then
    // overwrites both from gi.TIKI_CalculateBounds (entity.cpp:2098-2102), so a box set in a
    // constructor is dead the moment the model is known. Sentient::CoopEjectMagazine sizes it
    // immediately AFTER setModel instead, which is the only place it survives.

    PostEvent(EV_Remove, pLife->value > 0 ? pLife->value : 20.0f);
}

// HZM coop [user 2026-09-13, bug-2566 + bug-2568] THE LANDING SOUND OF A SMALL PROP, BY SURFACE.
// Shared by the dropped magazine (CoopMagObject) and the shot-off helmet (HelmetObject). Both come to rest through
// EV_Stop from G_Physics_Toss, once, and both end in MOVETYPE_NONE - so this runs once per object.
//
// ONLY WHEN SOMEONE CAN HEAR IT. A server sound is queued to every active client with no distance cull
// (sv_snd.c:66-85) and each client holds 64 per snapshot, so a landing nobody is near would still spend a slot on
// every client - in a firefight, which is exactly when the list is full and gunfire gets dropped.
//
// WHAT IT LANDED ON. The impact trace is already gone - G_Impact zeroes level.impact_trace (g_phys.cpp:192) before
// EV_Stop runs, and no surface flags are kept - so probe straight down. From the object's OWN BOTTOM EDGE: a
// magazine's box is +-1, but a helmet is resized by setModel to its TIKI bounds, and a fixed distance from the
// origin might never reach the floor it rests on. A flat 2x2 probe cannot start inside the surface.
//
// THE PICK is retail Projectile::Touch's order (weaputils.cpp:1180-1245) as BIT tests - the footstep switch is an
// exact match and sends a side with two material bits to the default. METAL before ROCK because cm_load.c ORs
// SURF_METAL into steel brush sides. Four classes because that is all the small-object impact audio retail ships:
// wood and glass share hard, snow and carpet share soft.
//
// No channel or volume is passed - the alias owns both (argstype 0, entity.cpp:3752-3757). Deliberately NO
// BroadcastAIEvent, unlike the grenade code this is modelled on: AI must not turn toward a falling helmet.
qboolean G_CoopSndHooks(void)
{
    static cvar_t *pHooks = NULL;

    if (!pHooks) {
        pHooks = gi.Cvar_Get("coop_sndHooks", "1", 0);
    }
    return pHooks->integer != 0;
}

qboolean G_CoopAliasExists(const char *name)
{
    AliasListNode_t *ret = NULL;

    return name && name[0] && gi.GlobalAlias_FindRandom(name, &ret) && ret;
}

// the footstep surface names (Sentient::FootstepMain: an EXACT match on the surface-type bits, "stone" by default)
const char *G_CoopSurfName(int surfaceFlags)
{
    switch (surfaceFlags & MASK_SURF_TYPE) {
    case SURF_FOLIAGE:
        return "foliage";
    case SURF_SNOW:
        return "snow";
    case SURF_CARPET:
        return "carpet";
    case SURF_SAND:
        return "sand";
    case SURF_PUDDLE:
        return "puddle";
    case SURF_GLASS:
        return "glass";
    case SURF_GRAVEL:
        return "gravel";
    case SURF_MUD:
        return "mud";
    case SURF_DIRT:
        return "dirt";
    case SURF_GRILL:
        return "grill";
    case SURF_GRASS:
        return "grass";
    case SURF_PAPER:
        return "paper";
    case SURF_WOOD:
        return "wood";
    case SURF_METAL:
        return "metal";
    case SURF_ROCK:
    default:
        return "stone";
    }
}

// the lower-case model name without path and extension: the key of every per-model hook alias
str G_CoopModelBase(Entity *ent)
{
    char        buf[MAX_QPATH];
    const char *s;

    if (!ent || !ent->model.length()) {
        return "";
    }
    s = COM_SkipPath(ent->model.c_str());
    COM_StripExtension(s, buf, sizeof(buf));
    Q_strlwr(buf);
    return buf;
}

// HZM coop [sndhooks101 2026-12-04] A LANDING BY SURFACE, THE DISC'S WAY. The European Assault original names a
// landing "<projectile>_<surface>" and falls back to "<projectile>" when the surface has no event of its own
// (DEFAULT.XBE 0x143670-0x143706). Here: "<family>_<footstep surface name>" (wood, snow, stone, metal ...), then the
// four classes CoopPropLandSound always used (water / metal / hard / soft), then "<family>" alone; the first that
// EXISTS plays. qfalse = no alias at all (the caller keeps its old sound).
qboolean G_CoopSurfSound(Entity *self, const char *szFamily, int surfaceFlags, qboolean bWater, Vector *pOrigin)
{
    const char *szClass;
    str         sName;

    if (!G_CoopSndHooks()) {
        return qfalse;
    }

    if (bWater || (surfaceFlags & SURF_PUDDLE)) {
        szClass = "water";
    } else if (surfaceFlags & (SURF_METAL | SURF_GRILL)) {
        szClass = "metal";
    } else if (surfaceFlags & (SURF_ROCK | SURF_WOOD | SURF_GLASS)) {
        szClass = "hard";
    } else if (surfaceFlags & MASK_SURF_TYPE) {
        szClass = "soft";
    } else {
        szClass = "hard";
    }

    sName = va("%s_%s", szFamily, bWater ? "water" : G_CoopSurfName(surfaceFlags));
    if (!G_CoopAliasExists(sName.c_str())) {
        sName = va("%s_%s", szFamily, szClass);
        if (!G_CoopAliasExists(sName.c_str())) {
            sName = szFamily;
            if (!G_CoopAliasExists(sName.c_str())) {
                return qfalse;
            }
        }
    }
    self->Sound(sName, CHAN_AUTO, -1, -1, pOrigin);
    return qtrue;
}

static void CoopPropLandSound(Entity *self, const char *szFamily, const Vector& vAt, float fBelow)
{
    const char *szClass = "hard";
    qboolean    bNear   = qfalse;
    trace_t     tr;
    vec3_t      vPt;
    int         f;
    int         i;

    for (i = 0; i < game.maxclients; i++) {
        gentity_t *ent = &g_entities[i];

        if (!ent->inuse || !ent->entity) {
            continue;
        }
        if ((ent->entity->origin - self->origin).lengthSquared() < 1000.0f * 1000.0f) {
            bNear = qtrue;
            break;
        }
    }
    if (!bNear) {
        return;
    }

    tr = G_Trace(
        vAt,
        Vector(-1, -1, 0),
        Vector(1, 1, 0),
        vAt - Vector(0, 0, fBelow),
        self,
        self->edict->clipmask,
        qfalse,
        "CoopPropLand"
    );
    f = (tr.fraction < 1.0f && !tr.startsolid) ? tr.surfaceFlags : 0;
    VectorCopy(vAt, vPt);

    // HZM coop [sndhooks101] a disc mission's own landing, by surface name first (G_CoopSurfSound); its aliases come
    // from the map's override file (ubersound/maps/<map>.scr), which replaces the mod's pools of the same name
    {
        AliasListNode_t *ret = NULL;
        const char      *szS = G_CoopSurfName(f);
        str              sS  = va("%s_%s", szFamily, (gi.pointcontents(vPt, 0) & MASK_WATER) ? "water" : szS);

        if (G_CoopSndHooks() && gi.GlobalAlias_FindRandom(sS.c_str(), &ret) && ret) {
            self->Sound(sS);
            return;
        }
    }

    if ((gi.pointcontents(vPt, 0) & MASK_WATER) || (f & SURF_PUDDLE)) {
        szClass = "water";
    } else if (f & (SURF_METAL | SURF_GRILL)) {
        szClass = "metal";
    } else if (f & (SURF_ROCK | SURF_WOOD | SURF_GLASS)) {
        szClass = "hard";
    } else if (f & MASK_SURF_TYPE) {
        szClass = "soft";
    } else {
        szClass = "hard"; // no material bit: footsteps and bullet holes treat that as stone too
    }

    self->Sound(va("%s_%s", szFamily, szClass));
}

void CoopMagObject::CoopMagStop(Event *ev)
{
    static cvar_t *pSurf = NULL;
    static cvar_t *pFlat = NULL;

    avelocity = vec_zero;
    if (m_fStart <= 0) { // coop_magRest 0: the old rest
    angles.x  = 0;
    angles.z  = 0;
    // HZM coop [reload audit phase B] magazine rest: pitch 0 / roll 0 is the in-the-well pose (long axis up), so the
    // magazine stood on its end on the floor. Lie it on a random side; coop_magRestFlat 0 = the old upright rest.
    if (!pFlat) {
        pFlat = gi.Cvar_Get("coop_magRestFlat", "1", CVAR_ARCHIVE);
    }
    if (pFlat->integer) {
        angles.z = (G_Random() < 0.5f) ? 90.0f : -90.0f;
    }
    setAngles(angles);
    }
    setMoveType(MOVETYPE_NONE);

    if (!pSurf) {
        pSurf = gi.Cvar_Get("coop_magLandSurface", "1", CVAR_ARCHIVE);
    }
    if (!pSurf->integer) {
        // the old behaviour, exactly. Note the volume and channel below never did anything: argstype 0 takes
        // both from the alias (entity.cpp:3752-3757), which is why the replacement passes neither (bug-2567).
        Sound("grenade_bounce_metal", CHAN_BODY, 0.35f);
        return;
    }

    // HZM coop [user 2026-09-13, bug-2566] "Can we make magazine drops sound based on whatever type of ground
    // it's hitting (metal, wood, dirt, water etc)". The pick lives in CoopPropLandSound above, shared with helmets.
    if (m_fStart > 0) {
        CoopPropLandSound(this, "coop_magland", m_vPos, m_vLocHalf.length() + 6.0f);
    } else {
        CoopPropLandSound(this, "coop_magland", origin, 6.0f - mins.z);
    }
}

// HZM coop [gorefloat, user 2026-12-20] "floating magazines from weapons after you or anyone reloads including AI".
// What was wrong with the shared bounce physics (G_Physics_Toss) for this object:
//  1. it parks the ORIGIN on the ground, and no clip model has its mesh on its origin (sten_clip: 15 units off);
//  2. a bounce that leaves the velocity pointing along or into the ground keeps `groundentity` set, and the next frame
//     returns at the "if onground" test before EV_Stop is ever sent - the magazine hangs there, still turning, for life;
//  3. the rest pose was level whatever the slope, and a magazine born in solid froze where it was.
Vector CoopMagObject::MagCentre() const
{
    vec3_t ax[3];

    AnglesToAxis(angles, ax);
    return origin + Vector(ax[0]) * m_vLocMid[0] + Vector(ax[1]) * m_vLocMid[1] + Vector(ax[2]) * m_vLocMid[2];
}

// put the entity where its MESH is centred on m_vPos under the current angles
void CoopMagObject::MagPlace()
{
    vec3_t ax[3];

    AnglesToAxis(angles, ax);
    setOrigin(m_vPos - Vector(ax[0]) * m_vLocMid[0] - Vector(ax[1]) * m_vLocMid[1] - Vector(ax[2]) * m_vLocMid[2]);
}

// [gorehead bug-13826] a trace that only stops on what the magazine can be SEEN to lie on: the world and brush models
// (doors, lifts, a vehicle's collision model). A vehicle without one, a man or a player is a plain box to the server,
// wider and taller than its mesh - a magazine at rest on that box hangs in the air, so it falls past it instead.
trace_t CoopMagObject::MagTrace(const Vector& vFrom, const Vector& mn, const Vector& mx, const Vector& vTo, const char *szWhy)
{
    Entity *pSkip = this;
    trace_t tr;
    int     i;

    for (i = 0; i < 4; i++) {
        tr = G_Trace(vFrom, mn, mx, vTo, pSkip, edict->clipmask, qfalse, szWhy);
        if (!tr.ent || tr.ent->s.number == ENTITYNUM_WORLD || !tr.ent->entity || tr.ent->solid == SOLID_BSP
            || (tr.fraction >= 1.0f && !tr.startsolid)) {
            break;
        }
        pSkip = tr.ent->entity;
    }
    return tr;
}

// lying on something that moves (a truck bed, a lift, a door): it goes along with it
void CoopMagObject::MagRide()
{
    vec3_t ax[3], off[3], out[3], ang;
    Vector d;
    int    i, k, m;

    if (!m_pRide || (m_pRide->origin == m_vRideOrg && m_pRide->angles == m_vRideAng)) {
        return;
    }
    // offset and axes in the carrier's old frame -> the same in its new one
    AnglesToAxis(m_vRideAng, off);
    AnglesToAxis(m_pRide->angles, ax);
    d = m_vPos - m_vRideOrg;
    m_vPos = m_pRide->origin;
    for (i = 0; i < 3; i++) {
        m_vPos += Vector(ax[i]) * DotProduct(d, Vector(off[i]));
    }
    {
        vec3_t me[3];

        AnglesToAxis(angles, me);
        for (k = 0; k < 3; k++) {
            VectorClear(out[k]);
            for (i = 0; i < 3; i++) {
                float f = DotProduct(me[k], off[i]);

                for (m = 0; m < 3; m++) {
                    out[k][m] += f * ax[i][m];
                }
            }
        }
    }
    MatrixToEulerAngles(out, ang);
    setAngles(ang);
    MagPlace();
    m_vRideOrg = m_pRide->origin;
    m_vRideAng = m_pRide->angles;
}

void CoopMagObject::CoopMagLaunch(const Vector& vAt, const Vector& vSafe)
{
    static cvar_t *pNew = NULL;
    char           base[MAX_QPATH];
    vec3_t         mn, mx;
    trace_t        tr;
    int            i;

    if (!pNew) {
        pNew = gi.Cvar_Get("coop_magRest", "1", 0); // 0 = the old origin-based fall and rest
    }
    VectorSet(mn, -1, -1, -1);
    VectorSet(mx, 1, 1, 1);
    Q_strncpyz(base, COM_SkipPath(model.c_str()), sizeof(base));
    for (i = 0; i < (int)ARRAY_LEN(s_coopMagBoxes); i++) {
        if (!Q_stricmp(base, s_coopMagBoxes[i].name)) {
            VectorCopy(s_coopMagBoxes[i].mins, mn);
            VectorCopy(s_coopMagBoxes[i].maxs, mx);
            break;
        }
    }
    if (i == (int)ARRAY_LEN(s_coopMagBoxes) && edict->tiki) {
        vec3_t tmn, tmx;

        // not in the table: the TIKI box, unless it is plainly not a magazine's
        gi.TIKI_CalculateBounds(edict->tiki, edict->s.scale, tmn, tmx);
        if (tmx[0] - tmn[0] < 16 && tmx[1] - tmn[1] < 16 && tmx[2] - tmn[2] < 16 && tmx[0] > tmn[0]) {
            VectorCopy(tmn, mn);
            VectorCopy(tmx, mx);
        }
    }
    if (gi.Cvar_Get("coop_magEjectDebug", "0", 0)->integer && i == (int)ARRAY_LEN(s_coopMagBoxes)) {
        orientation_t orr;

        GetTagPositionAndOrientation(0, &orr); // bone 0 of a model the table does not know: what a new row needs
        gi.Printf("^~^~^ MAGBOX unknown %s box (%.2f %.2f %.2f) (%.2f %.2f %.2f) bone0 at (%.2f %.2f %.2f) ax (%.2f %.2f %.2f) (%.2f %.2f %.2f) (%.2f %.2f %.2f) org (%.2f %.2f %.2f) ang (%.1f %.1f %.1f)\n",
            model.c_str(), mn[0], mn[1], mn[2], mx[0], mx[1], mx[2], orr.origin[0], orr.origin[1], orr.origin[2], orr.axis[0][0],
            orr.axis[0][1], orr.axis[0][2], orr.axis[1][0], orr.axis[1][1], orr.axis[1][2], orr.axis[2][0], orr.axis[2][1],
            orr.axis[2][2], origin[0], origin[1], origin[2], angles[0], angles[1], angles[2]);
    }
    m_vLocMid  = (Vector(mn) + Vector(mx)) * 0.5f;
    m_vLocHalf = (Vector(mx) - Vector(mn)) * 0.5f;
    m_vSafe    = vSafe;
    PostEvent(EV_CoopMagThink, level.frametime);
    if (!pNew->integer) {
        return;
    }

    setMoveType(MOVETYPE_NONE);
    m_vVel    = velocity;
    m_vSpin   = avelocity;
    velocity  = vec_zero;
    avelocity = vec_zero;
    m_fStart = m_fStill = m_fLast = level.time;
    {
        float r = m_vLocMid.length() + m_vLocHalf.length(); // for linking only: SOLID_NOT

        setSize(Vector(-r, -r, -r), Vector(r, r, r));
    }
    m_vPos = vAt;
    tr     = MagTrace(vSafe, Vector(-1, -1, -1), Vector(1, 1, 1), vAt, "CoopMagLaunch");
    if (tr.startsolid) {
        tr = MagTrace(vSafe, vec_zero, vec_zero, vAt, "CoopMagLaunch2");
    }
    if (!tr.startsolid && tr.fraction < 1.0f) {
        m_vPos = tr.endpos;
    }
    m_vStillAt = m_vPos;
    MagPlace();
}

void CoopMagObject::CoopMagThink(Event *ev)
{
    static cvar_t *pDbg = NULL;
    trace_t        tr;
    Vector         vEnd;
    float          dt;

    if (!pDbg) {
        pDbg = gi.Cvar_Get("coop_magEjectDebug", "0", 0);
    }

    if (m_fStart <= 0) { // the old physics (coop_magRest 0): report only
        if (pDbg->integer) {
            if (m_fLast++ == 80) {
                Vector c = MagCentre();

                tr = MagTrace(c + Vector(0, 0, 2), vec_zero, vec_zero, c - Vector(0, 0, 400), "MagDbg");
                gi.Printf("^~^~^ MAGREST old %s movetype %d spin %.0f centre (%.1f %.1f %.1f) ground %.2f under it, n.z %.2f ss %d\n",
                    model.c_str(), movetype, avelocity.length(), c[0], c[1], c[2], tr.fraction * 402.0f - 2.0f, tr.plane.normal[2],
                    tr.startsolid);
            }
            PostEvent(EV_CoopMagThink, level.frametime);
        }
        return;
    }

    if (m_iRest == 1) {
        return;
    }
    if (m_iRest == 2) {
        MagRide();
        // lying on a door, a lift, a vehicle: when that goes, fall again instead of staying behind in the air
        tr = MagTrace(m_vPos, vec_zero, vec_zero, m_vPos - Vector(0, 0, m_vLocHalf.length() + 1.5f), "CoopMagRest");
        if (tr.startsolid || tr.fraction < 1.0f) {
            if (pDbg->integer > 1 && m_pRide) {
                Vector l = m_vPos - m_pRide->origin;

                gi.Printf("^~^~^ MAGRIDE ent %d carrier %d %s at (%.1f %.1f %.1f) mag at (%.1f %.1f %.1f) off %.2f gap %.2f\n", entnum,
                    m_pRide->entnum, m_pRide->getClassname(), m_pRide->origin[0], m_pRide->origin[1], m_pRide->origin[2],
                    m_vPos[0], m_vPos[1], m_vPos[2], l.length(), tr.startsolid ? -99.0f : tr.fraction * (m_vLocHalf.length() + 1.5f));
            }
            PostEvent(EV_CoopMagThink, m_pRide ? level.frametime : 0.2f);
            return;
        }
        m_iRest    = 0;
        m_pRide    = NULL;
        m_iBounces = 0;
        m_vVel     = vec_zero;
        m_vSpin    = Vector(G_CRandom(90), 0, G_CRandom(90));
        m_fStart = m_fStill = m_fLast = level.time;
    }

    dt      = level.time - m_fLast;
    m_fLast = level.time;
    if (dt > 0.1f) {
        dt = 0.1f;
    }
    if (dt > 0) {
        m_vVel[2] -= sv_gravity->value * dt;
        vEnd = m_vPos + m_vVel * dt;
        tr   = MagTrace(m_vPos, Vector(-0.75f, -0.75f, -0.75f), Vector(0.75f, 0.75f, 0.75f), vEnd,
                       "CoopMagFall");
        if (tr.startsolid) {
            MagSettle();
            return;
        }
        m_vPos = tr.endpos;
        setAngles(angles + m_vSpin * dt);
        if (tr.fraction < 1.0f) {
            Vector n    = tr.plane.normal;
            float  into = DotProduct(m_vVel, n);

            m_vVel = (m_vVel - n * (into * 1.4f)) * 0.8f; // the old bounce (1.4), and a scuffed rather than an icy floor
            m_vSpin *= 0.6f;
            m_iBounces++;
            if (n[2] > 0.7f && (m_vVel.length() < 45.0f || m_iBounces > 8)) {
                MagSettle();
                return;
            }
        }
        MagPlace();
    }
    // wedged on something too steep to lie on, or grinding along: lie down where it is
    if ((m_vPos - m_vStillAt).lengthSquared() > 1.0f) {
        m_vStillAt = m_vPos;
        m_fStill   = level.time;
    } else if (level.time - m_fStill > 0.35f) {
        MagSettle();
        return;
    }
    if (level.time - m_fStart > 8.0f) {
        PostEvent(EV_Remove, 0); // fell out of the world
        return;
    }
    PostEvent(EV_CoopMagThink, level.frametime);
}

// Lie down on the biggest face, on the ground that is really there: along its slope, clear of walls and stair risers.
void CoopMagObject::MagSettle()
{
    vec3_t  ax[3], out[3];
    trace_t tr, te;
    Vector  n, A, B, C, H, start;
    float   a, b, t, hp, hm, sgn;
    int     kT = 0, kL = 0, kM, i, pass;

    // thin, long and middle axis of the mesh box
    for (i = 1; i < 3; i++) {
        if (m_vLocHalf[i] < m_vLocHalf[kT] - 0.02f) {
            kT = i;
        }
    }
    kL = (kT + 1) % 3;
    for (i = 0; i < 3; i++) {
        if (i != kT && m_vLocHalf[i] > m_vLocHalf[kL]) {
            kL = i;
        }
    }
    kM = 3 - kT - kL;
    a  = m_vLocHalf[kL];
    b  = m_vLocHalf[kM];
    t  = m_vLocHalf[kT];

    // the ground under it; a magazine stuck in solid looks from a little higher, then from inside its owner
    start = m_vPos;
    for (pass = 0;; pass++) {
        tr = MagTrace(start, vec_zero, vec_zero, start - Vector(0, 0, 4096), "CoopMagSettle");
        if (!tr.startsolid) {
            break;
        }
        if (pass == 2) {
            PostEvent(EV_Remove, 0);
            return;
        }
        start = pass ? m_vSafe : m_vPos + Vector(0, 0, 12);
    }
    if (tr.fraction >= 1.0f) {
        PostEvent(EV_Remove, 0);
        return;
    }
    if (tr.fraction * 4096.0f > 24.0f && m_iBounces < 60) {
        // stuck against something in mid-air: not on the ground yet, keep falling (bounded by the 8 s lifetime)
        m_iBounces = 60;
        m_vPos     = start;
        m_vVel     = vec_zero;
        m_fStill   = level.time;
        MagPlace();
        PostEvent(EV_CoopMagThink, level.frametime);
        return;
    }
    n = tr.plane.normal;
    if (n[2] < 0.5f) {
        n = Vector(0, 0, 1);
    }
    H = tr.endpos;

    // keep the heading and the side it is already showing
    AnglesToAxis(angles, ax);
    sgn = DotProduct(Vector(ax[kT]), n) < 0 ? -1.0f : 1.0f;
    A   = Vector(ax[kL]) - n * DotProduct(Vector(ax[kL]), n);
    if (A.length() < 0.2f) {
        A = Vector(ax[kM]) - n * DotProduct(Vector(ax[kM]), n);
    }
    A.normalize();

    for (pass = 0; pass < 4; pass++) {
        Vector shove = vec_zero;
        bool   tight = false;
        int    k;

        B.CrossProduct(n, A);
        // a thin slab the height of the whole magazine: a stair nosing above the bottom face counts as a wall (bug-13579)
        C = H + n * 0.4f;
        Vector wmin(-0.2f, -0.2f, 0.0f), wmax(0.2f, 0.2f, t * 2.0f > 0.7f ? t * 2.0f - 0.5f : 0.2f);
        for (k = 0; k < 2; k++) {
            const Vector& d   = k ? B : A;
            float         len = k ? b : a;
            float         fp, fm;

            te = MagTrace(C, wmin, wmax, C + d * len, "CoopMagWall");
            fp = te.startsolid ? 1.0f : te.fraction;
            te = MagTrace(C, wmin, wmax, C - d * len, "CoopMagWall");
            fm = te.startsolid ? 1.0f : te.fraction;
            if (fp < 1.0f && fm < 1.0f) {
                tight = true;
            }
            shove += d * ((fp - 1.0f) * len + (1.0f - fm) * len);
        }
        if (!tight && shove.length() < 0.05f) {
            break;
        }
        te = MagTrace(C, wmin, wmax, C + shove, "CoopMagShove");
        C  = te.endpos;
        te = MagTrace(C, vec_zero, vec_zero, C - Vector(0, 0, 64), "CoopMagShoveDown");
        if (!te.startsolid && te.fraction < 1.0f && te.plane.normal[2] > 0.5f) {
            tr = te;
            H  = te.endpos;
            n  = te.plane.normal;
        }
        if (tight) { // both ends blocked: turn it
            A = A * 0.7071f + B * 0.7071f;
        }
        A = A - n * DotProduct(A, n);
        A.normalize();
    }

    // both ends over ground that is not in one plane with the middle (a dip, a crest): lie on the line through the ends
    te = MagTrace(H + A * a + n * 3.0f, vec_zero, vec_zero, H + A * a - n * 3.0f, "CoopMagEnd");
    hp = (!te.startsolid && te.fraction < 1.0f) ? 3.0f - 6.0f * te.fraction : -99.0f;
    te = MagTrace(H - A * a + n * 3.0f, vec_zero, vec_zero, H - A * a - n * 3.0f, "CoopMagEnd");
    hm = (!te.startsolid && te.fraction < 1.0f) ? 3.0f - 6.0f * te.fraction : -99.0f;
    if (hp > -90.0f && hm > -90.0f && a > 0.5f) {
        float s = (hp - hm) / (2.0f * a);

        if (hp + hm > 0) {
            H += n * ((hp + hm) * 0.5f);
        }
        A = A + n * s;
        A.normalize();
        n = n - A * DotProduct(n, A);
        n.normalize();
    }

    // model axes -> world: long along A, thin along +-n, the middle one completes a right-handed frame
    VectorCopy(A, out[kL]);
    VectorCopy(n * sgn, out[kT]);
    CrossProduct(out[(kM + 1) % 3], out[(kM + 2) % 3], out[kM]);
    {
        vec3_t ang;

        MatrixToEulerAngles(out, ang);
        setAngles(ang);
    }
    m_vPos = H + n * (t - 0.05f);
    MagPlace();
    m_vVel = m_vSpin = vec_zero;

    m_iRest = (tr.ent && tr.ent->s.number != ENTITYNUM_WORLD) ? 2 : 1;
    m_pRide = NULL;
    if (m_iRest == 2) {
        m_pRide = tr.ent->entity;
        if (m_pRide) {
            m_vRideOrg = m_pRide->origin;
            m_vRideAng = m_pRide->angles;
        }
        PostEvent(EV_CoopMagThink, level.frametime);
    }
    if (!m_bLanded) {
        m_bLanded = true;
        CoopMagStop(NULL);
    }
    if (gi.Cvar_Get("coop_magEjectDebug", "0", 0)->integer) {
        // proof line: how far the lowest face is above the ground at the middle and at both ends
        float g[3];

        for (i = -1; i <= 1; i++) {
            Vector p = m_vPos - n * t + A * (a * 0.95f * i);

            // from inside the magazine's own thickness: -99 = that end of the magazine is in solid
            te       = MagTrace(p + n * (t * 1.6f), vec_zero, vec_zero, p - n * 30.0f, "MagDbg");
            g[i + 1] = te.startsolid ? -99.0f : te.fraction * (30.0f + t * 1.6f) - t * 1.6f;
        }
        gi.Printf("^~^~^ MAGREST new %s at (%.1f %.1f %.1f) n.z %.2f gap end/mid/end %.2f %.2f %.2f bounces %d t %.2f rest %d\n",
            model.c_str(), m_vPos[0], m_vPos[1], m_vPos[2], n[2], g[0], g[1], g[2], m_iBounces, level.time - m_fStart, m_iRest);
    }
}

void HelmetObject::HelmetTouch(Event *ev)
{
    avelocity = vec_zero;

    angles.x = 0;
    angles.z = 0;
    setAngles(angles);
    // Stop moving
    setMoveType(MOVETYPE_NONE);

    // HZM coop [user 2026-09-13, bug-2568] "Fix helmet landing sound." This was grenade_bounce_metal, which the
    // mod's ubersound registers only for some maps - silent on e1l2, e1l3, every Spearhead map and the lobby
    // (bug-2567) - and always metal whatever it hit. Now the same surface pick as the magazine, with its own heavier
    // coop_helmland_* family. coop_magLandSurface 0 restores the old clatter here too.
    {
        static cvar_t *pSurf = NULL;

        if (!pSurf) {
            pSurf = gi.Cvar_Get("coop_magLandSurface", "1", CVAR_ARCHIVE);
        }
        if (!pSurf->integer) {
            Sound("grenade_bounce_metal", CHAN_BODY);
            return;
        }
    }
    CoopPropLandSound(this, "coop_helmland", origin, 6.0f - mins.z);
}

// ------------------------------------------------------------------------------------------------------------------
// HZM coop [dismember C2] CoopLimbGib - a flying limb (see object.h)
// ------------------------------------------------------------------------------------------------------------------
Event EV_CoopLimbGib_Think
(
    "_coop_limbgib_think",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop - one physics step of a flying limb",
    EV_NORMAL
);
Event EV_CoopLimbGib_Pool
(
    "_coop_limbgib_pool",
    EV_DEFAULT,
    NULL,
    NULL,
    "HZM coop - one ring of the small pool under a landed limb",
    EV_NORMAL
);

Event EV_CoopLimbGib_Drop
(
    "coop_limbgib_drop",
    EV_DEFAULT,
    "v",
    "spot",
    "HZM coop dev [dismember-72] - drop this piece from <spot> and let it come to rest (a chosen ground for a test)",
    EV_NORMAL
);

Event EV_CoopLimbGib_LiftScan
(
    "coop_limbgib_liftscan",
    EV_DEFAULT,
    "ffff",
    "x0 y0 x1 y1",
    "HZM coop dev [dismember-74] - list the spots where a piece would rest under the drawn terrain (a lift case)",
    EV_NORMAL
);

void G_CoopTerLiftScan(Entity *ignore, float x0, float y0, float x1, float y1);

CLASS_DECLARATION(Entity, CoopLimbGib, "coop_limbgib") {
    {&EV_CoopLimbGib_LiftScan, &CoopLimbGib::LiftScan},
    {&EV_CoopLimbGib_Drop,  &CoopLimbGib::Drop },
    {&EV_CoopLimbGib_Think, &CoopLimbGib::Think},
    {&EV_CoopLimbGib_Pool,  &CoopLimbGib::Pool },
    {NULL,                  NULL               }
};

#define COOP_LIMBGIB_RING 24
static SafePtr<Entity> s_coopLimbGibs[COOP_LIMBGIB_RING];
static int             s_coopLimbGibNext = 0;

CoopLimbGib::CoopLimbGib()
{
    if (LoadingSavegame) {
        return;
    }
    setSolidType(SOLID_NOT);
    setMoveType(MOVETYPE_NONE); // Think() moves it
    m_iSteps  = 0;
    m_iPools  = 0;
    m_bLanded = qfalse;
    m_fHalf   = 6.0f;
    m_fRad    = 3.5f;
    m_iRest   = 0;
    m_iStuck  = 0;
    m_iSmears = 0;
    m_fWaterZ = -99999.0f;
    m_iSlides = 0;
    m_vBendM  = vec_zero;
}

CoopLimbGib::~CoopLimbGib()
{
    if (m_pDrip) {
        m_pDrip->PostEvent(EV_Remove, 0);
    }
}

static void CoopLimbGib_Register(Entity *gib)
{
    static cvar_t *pMax = NULL;
    int            cap, i, live = 0;

    if (!pMax) {
        pMax = gi.Cvar_Get("coop_limbGibMax", "24", CVAR_ARCHIVE);
    }
    cap = pMax->integer < 1 ? 1 : (pMax->integer > COOP_LIMBGIB_RING ? COOP_LIMBGIB_RING : pMax->integer);
    for (i = 0; i < COOP_LIMBGIB_RING; i++) {
        if (s_coopLimbGibs[i]) {
            live++;
        }
    }
    if (live >= cap) { // retire the oldest: the piece just thrown is the one the player is watching
        for (i = 0; i < COOP_LIMBGIB_RING; i++) {
            int idx = (s_coopLimbGibNext + i) % COOP_LIMBGIB_RING;
            if (s_coopLimbGibs[idx]) {
                Event *fade = new Event(EV_Fade);
                fade->AddFloat(1.0f);
                s_coopLimbGibs[idx]->PostEvent(fade, 0.0f);
                s_coopLimbGibs[idx] = NULL;
                break;
            }
        }
    }
    s_coopLimbGibs[s_coopLimbGibNext] = gib;
    s_coopLimbGibNext                 = (s_coopLimbGibNext + 1) % COOP_LIMBGIB_RING;
}

static Vector CoopLimbGib_RowMul(const Vector& m, const float ax[3][3])
{
    return Vector(ax[0]) * m[0] + Vector(ax[1]) * m[1] + Vector(ax[2]) * m[2];
}

void CoopLimbGib::Place(void)
{
    float ax[3][3];

    // [dismember-63] the piece is the WHOLE body model posed to show one limb: its blob shadow was a body-sized black
    // disc under every landed piece (cu44-cu49 top-down stills read as a black hole with a shard in it)
    edict->s.renderfx &= ~RF_SHADOW;
    {
        // [dismember-71] a piece that comes to rest inside a detail/solid volume (m5l1a rubble banks: the drawn bank
        // sits over a solid brush, the piece rests on the terrain collision below its top) links its box only into
        // solid leaves: no cluster in any PVS, and the server never sent it - the tank-shell pieces were invisible
        // while their pools showed (cu62/cu63; pointcontents at pivot+16 = SOLID). Pieces are capped (coop_limbGibMax)
        // and static once landed, so send them to every client: delta-compressed they cost next to nothing.
        static cvar_t *pBc = NULL;
        if (!pBc) {
            pBc = gi.Cvar_Get("coop_limbGibBroadcast", "1", 0);
        }
        if (pBc->integer) {
            edict->r.svFlags |= SVF_BROADCAST;
        }
    }

    AnglesToAxis(m_vAng, ax);
    {
        // link it by a box that holds the PIECE, not only the (hidden) body's origin: a SOLID_NOT entity is sent to the
        // clusters its absbox touches, and an origin left in a wall or under the floor dropped the piece from every
        // snapshot - it "fell through the map" (dismember-34)
        Vector rel = CoopLimbGib_RowMul(m_vJ, ax), mn, mx;
        for (int i = 0; i < 3; i++) {
            mn[i] = (rel[i] < 0.0f ? rel[i] : 0.0f) - 24.0f;
            mx[i] = (rel[i] > 0.0f ? rel[i] : 0.0f) + 24.0f;
        }
        setSize(mn, mx);
    }
    setOrigin(m_vPivot - CoopLimbGib_RowMul(m_vJ, ax));
    setAngles(m_vAng);
    {
        // [dismember-51] light it where the piece IS: the origin is the hidden body's root (in rubble / under the
        // floor) and the piece drew pure black. cgame reads origin2 as the lighting point of a KEEP piece. Raised a
        // little off the pivot and pulled back out of any solid it touches.
        Vector  lp = m_vPivot + Vector(0, 0, 10);
        trace_t lt = G_Trace(m_vPivot + Vector(0, 0, 1), vec_zero, vec_zero, lp, this, MASK_SOLID, qfalse, "CoopLimbGib::Light");
        lp         = Vector(lt.endpos) - Vector(0, 0, lt.fraction < 1.0f ? 1.0f : 0.0f);
        lp.copyTo(edict->s.origin2);
    }
    if (m_bLanded) {
        Vars()->SetVariable("pivot", m_vPivot); // dev hooks: where the piece itself lies (the origin is not on it)
    }
}

// victim: the body it came off (same model); rootName / nextName: the cut joint and the next joint down the limb
// (NULL for a hand / foot: the pivot is then a little past the wrist / ankle)
void CoopLimbGib::Launch(
    Entity *victim, const str& modelName, int cut, int keepBits, const char *rootName, const char *nextName, const Vector& vel,
    const Vector& avel, qboolean bleeds
)
{
    static cvar_t *pDrip = NULL;
    orientation_t  ob, ov, on;
    int            tR, tN, i, j, k, ns, nv;
    float          E[3][3];
    Vector         nextM, J;

    if (!pDrip) {
        pDrip = gi.Cvar_Get("coop_limbDripTime", "30", CVAR_ARCHIVE);
    }
    model                                  = modelName;
    level.skel_index[edict->s.number]      = -1;
    gi.setmodel(edict, model.c_str()); // gi.setmodel directly: Entity::setModel would prefix "models/" (decap notes)
    // [dismember-72] ...which leaves the entity ET_GENERAL, and cgame draws ET_GENERAL with CG_General: frameInfo[0]
    // alone (not the victim's blended pose the server's tag maths use, so the drawn limb was not where the server
    // rested it), no lighting point, no drawn-terrain lift. Entity::setModel / attach promote skeletal models to
    // ET_MODELANIM; do the same, so the piece takes CG_ModelAnim like any posed body.
    edict->s.eType = ET_MODELANIM;
    setScale(victim->edict->s.scale);
    // FROZEN in the victim's pose at the cut. Not the bind pose (the head gib's trick): a skd bind pose is every bone
    // at identity rotation, fine for a one-bone head but a crushed ribbon for a multi-bone arm (measured 2026-12-16).
    // An Entity never advances s.frameInfo, so the copied times hold and client and server keep this pose.
    for (i = 0; i < MAX_FRAMEINFOS; i++) {
        edict->s.frameInfo[i] = victim->edict->s.frameInfo[i];
    }
    edict->s.actionWeight = victim->edict->s.actionWeight;
    // no bone controllers (head / torso aim): the client applies them to the spine and everything under it, the
    // server tag maths need not - one disagreement there and the piece lands where the server does not think it is
    for (i = 0; i < NUM_BONE_CONTROLLERS; i++) {
        edict->s.bone_tag[i] = -1;
        VectorClear(edict->s.bone_angles[i]);
        edict->s.bone_quat[i][0] = edict->s.bone_quat[i][1] = edict->s.bone_quat[i][2] = 0.0f;
        edict->s.bone_quat[i][3] = 1.0f;
    }
    if (!edict->tiki || (tR = gi.Tag_NumForName(edict->tiki, rootName)) < 0) {
        PostEvent(EV_Remove, 0);
        return;
    }
    // the victim's skin tier (soaked / tier-2 gore skins) on the piece, matched by surface name
    ns = gi.TIKI_NumSurfaces(edict->tiki);
    nv = gi.TIKI_NumSurfaces(victim->edict->tiki);
    ns = ns > 30 ? 30 : ns;
    nv = nv > 30 ? 30 : nv;
    for (i = 0; i < ns; i++) {
        const char *sn = gi.Surface_NumToName(edict->tiki, i);
        for (j = 0; sn && j < nv; j++) {
            const char *vn = gi.Surface_NumToName(victim->edict->tiki, j);
            if (vn && !Q_stricmp(sn, vn)) {
                // [dismember C3] the torso also keeps what was hidden on the body (a blast decap ran first on a corpse:
                // no second head) and the third skin bit (gloves, bug-2080)
                edict->s.surfaces[i] = victim->edict->s.surfaces[j]
                                     & (MDL_SURFACE_SKINOFFSET_BIT0 | MDL_SURFACE_SKINOFFSET_BIT1
                                        | (cut >= 12 ? (MDL_SURFACE_NODRAW | MDL_SURFACE_SKINOFFSET_BIT2) : 0));
                break;
            }
        }
    }
    edict->s.surfaces[31] = 0;
    edict->s.surfaces[30] = (byte)(0x01 | ((cut & 0xf) << 4) | keepBits); // bit 0 KEEP: 0x80 is a body's L-ankle cut (dismember-28)
    if (cut == 13) {
        // [gore109 coop_headDamage, user 2026-12-19 "the face itself deformed... think how rdr2 does it"] the severed head
        // is destroyed, one of two ways, picked here and sent in the crater bytes s.surfaces[25..29] so every client
        // draws the same head (renderer hzm_limb_core.inl):
        //   A  one side of the skull blown open - a crater on the head bone (zone 1 + 13 * 4 + side, size in bits 6-7),
        //      capped meat and bone, no see-through
        //   B  the jaw smashed - zone 63: the jaw hangs down and to one side, soaked
        // coop_headDamage 0 = the v1.10.107 head ("leave some face"). Dev: 2 = always A (coop_headDamageSide 0-3 /
        // coop_headDamageSize 0-2 when set >= 0), 3 = always B.
        static cvar_t *pHD = NULL, *pSide = NULL, *pSize = NULL;
        int            v, side, size;

        if (!pHD) {
            pHD   = gi.Cvar_Get("coop_headDamage", "1", CVAR_ARCHIVE);
            pSide = gi.Cvar_Get("coop_headDamageSide", "-1", 0);
            pSize = gi.Cvar_Get("coop_headDamageSize", "-1", 0);
        }
        byte     face[5]; // [goreface] what was done to the head before it came off stays on it
        int      nFace = 0;

        for (i = 25; i < 30; i++) {
            int z = victim->edict->s.surfaces[i] & 63;
            if (z >= 57 && z <= 62) {
                face[nFace++] = victim->edict->s.surfaces[i];
            }
        }
        for (i = 25; i < 30; i++) {
            edict->s.surfaces[i] = 0;
        }
        if (nFace) {
            for (i = 0; i < nFace; i++) {
                edict->s.surfaces[25 + i] = face[i];
            }
        } else if (pHD->integer) {
            v = pHD->integer == 2 ? 0 : (pHD->integer == 3 ? 1 : (G_Random() < 0.5f ? 0 : 1));
            if (v == 0) {
                side = pSide->integer >= 0 ? (pSide->integer & 3) : (int)G_Random(4.0f) & 3;
                size = pSize->integer >= 0 ? (pSize->integer > 2 ? 2 : pSize->integer) : 1 + (G_Random() < 0.5f ? 1 : 0);
                edict->s.surfaces[25] = (byte)((1 + 13 * 4 + side) | (size << 6));
            } else {
                edict->s.surfaces[25] = (byte)(63 | (2 << 6));
            }
        }
    }

    // bind pose, measured at angles 0
    setAngles(vec_zero);
    setOrigin(victim->origin);
    GetTagPositionAndOrientation(tR, &ob);
    m_vRootM = Vector(ob.origin) - origin;
    tN       = nextName ? gi.Tag_NumForName(edict->tiki, nextName) : -1;
    if (tN >= 0) {
        GetTagPositionAndOrientation(tN, &on);
        nextM = Vector(on.origin) - origin;
    } else {
        nextM = m_vRootM + Vector(ob.axis[0]) * 7.0f; // a hand / foot: its bone runs along its own +X
    }
    m_vAxisM = nextM - m_vRootM;
    if (m_vAxisM.length() < 0.01f) {
        m_vAxisM = Vector(ob.axis[0]);
    }
    m_vAxisM.normalize();
    m_vJ    = m_vRootM + (nextM - m_vRootM) * 0.5f;
    m_fHalf = (nextM - m_vRootM).length() * 0.5f;
    m_fHalf = m_fHalf < 3.0f ? 3.0f : (m_fHalf > 14.0f ? 14.0f : m_fHalf);
    m_fRad  = cut == 12 ? 6.0f : (cut == 13 ? 4.5f : 3.5f); // [dismember C3] a chest is ~11 u deep: its spine rides ~6 u over the floor; a head ~9 u
    m_vBendM = vec_zero;
    if (cut >= 0 && cut < 8 && tN >= 0 && !(keepBits & ((cut & 1) ? 0x08 : 0x04))
        && gi.Cvar_Get("coop_limbRestBend", "1", CVAR_ARCHIVE)->integer) { // 0 = the v1.10.107 rest (rollback)
        // [gore109 rest, user playtest 2026-12-19 "arms and legs probably wouldnt stand up like that"] a whole arm / leg
        // came off bent (a crouch, a kneel: knee or elbow at ~90 deg). Only the upper bone (thigh / upper arm) was laid
        // level, and the roll that turned the hidden body's origin up stood the shin / forearm straight up on it - a leg
        // upright with the boot sole to the sky. Lie it on the shoulder-hand / hip-foot line instead, and (Think) roll
        // the bend flat, so hip, knee and foot all touch the floor.
        // [gore109 rest, coordinator: "the two standing forearms show hands up"] a forearm / shin with its hand / foot on
        // (cuts 1/3/5/7): the same lie on the elbow-fingers / knee-toes line, so a bent wrist or ankle rolls flat too
        static const char *const endName[8] = {"Bip01 R Hand",    "Bip01 R Finger1", "Bip01 L Hand", "Bip01 L Finger1",
                                                "Bip01 R Foot",    "Bip01 R Toe0",    "Bip01 L Foot", "Bip01 L Toe0"};
        int tE = gi.Tag_NumForName(edict->tiki, endName[cut]);
        if (tE >= 0) {
            orientation_t oe;
            Vector        A, An, nr;
            float         L;

            GetTagPositionAndOrientation(tE, &oe);
            A = Vector(oe.origin) - origin - m_vRootM;
            L = A.length();
            if (L > (nextM - m_vRootM).length() + 2.0f) {
                An       = A * (1.0f / L);
                nr       = nextM - m_vRootM;
                m_vAxisM = An;
                m_vBendM = nr - An * (nr * An);
                if (m_vBendM.length() < 0.08f * L) {
                    m_vBendM = vec_zero; // straight enough: the old roll
                }
                m_vJ    = m_vRootM + A * 0.5f;
                m_fHalf = L * 0.5f;
                m_fHalf = m_fHalf < 3.0f ? 3.0f : (m_fHalf > 20.0f ? 20.0f : m_fHalf);
            }
        }
    }

    // the victim's joint, now: the piece starts exactly where it was, turned the way it was
    ((Animate *)victim)->GetTagPositionAndOrientation(tR, &ov);
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            E[i][j] = 0.0f;
            for (k = 0; k < 3; k++) {
                E[i][j] += ob.axis[k][i] * ov.axis[k][j]; // Mb^T * Mv (rows = forward / left / up)
            }
        }
    }
    MatrixToEulerAngles(E, m_vAng);
    J        = m_vJ - m_vRootM;
    m_vPivot = Vector(ov.origin) + CoopLimbGib_RowMul(J, E);
    m_vVel   = vel;
    m_vAvel  = avel;
    {
        // spawn safety: the joint can sit inside a wall the body leant on - start from the body's centre line instead
        trace_t st = G_Trace(victim->centroid, Vector(-7, -7, -3), Vector(7, 7, 3), m_vPivot, victim,
                             MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP), qfalse, "CoopLimbGib::Spawn");
        if (st.startsolid || st.allsolid) {
            m_vPivot = victim->centroid;
        } else if (st.fraction < 1.0f) {
            m_vPivot = Vector(st.endpos);
        }
    }
    m_vGood  = m_vPivot;
    m_fSpawnZ = m_vPivot[2];
    m_vSpawn  = victim->centroid;
    m_bVisGround = qfalse;
    // a human tiki's init can make the entity solid: a piece is never solid (each piece's box now holds the whole
    // piece, so a solid sibling would put every trace of the others in startsolid)
    setSolidType(SOLID_NOT);
    edict->r.contents = 0;
    Place();
    m_iRootTag = tR;
    {
        static cvar_t *pDbg = NULL;
        orientation_t  oc;

        if (!pDbg) {
            pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0);
        }
        if (pDbg->integer) {
            GetTagPositionAndOrientation(tR, &oc);
            gi.Printf(
                "^~^~^ LIMBGIB launch ent=%d cut=%d victim_joint=(%.1f %.1f %.1f) gib_joint=(%.1f %.1f %.1f) pivot=(%.1f %.1f %.1f) "
                "rootM=(%.1f %.1f %.1f) ang=(%.0f %.0f %.0f)\n",
                entnum, cut, ov.origin[0], ov.origin[1], ov.origin[2], oc.origin[0], oc.origin[1], oc.origin[2],
                m_vPivot[0], m_vPivot[1], m_vPivot[2], m_vRootM[0], m_vRootM[1], m_vRootM[2], m_vAng[0], m_vAng[1], m_vAng[2]
            );
        }
    }

    if (bleeds && pDrip->value > 0.0f) {
        Animate *drip = new Animate;

        drip->setModel("models/fx/coop_blooddrip.tik");
        drip->setSolidType(SOLID_NOT);
        if (drip->attach(entnum, tR, qfalse, Vector(1.0f, 0, 0))) {
            drip->PostEvent(EV_Remove, pDrip->value);
            m_pDrip = drip;
        } else {
            delete drip;
        }
    }
    Vars()->SetVariable("pivot", m_vPivot);
    Vars()->SetVariable("cut", cut); // dev hooks: which cut this piece is (12 = the torso, dismember.scr "viewcut")
    SetTargetName("coop_limbgib"); // $coop_limbgib: the dev hooks look at the pieces (dismember.scr "viewgib")
    CoopLimbGib_Register(this);
    PostEvent(EV_CoopLimbGib_Think, level.frametime);
}

// in solid the way the piece's own motion trace sees it (pointcontents also reads entity contents: the corpse's own
// body around the pivot read as solid on every step - dismember-35)
static bool CoopLimbGib_InSolid(Entity *self, const Vector& p)
{
    trace_t tr = G_Trace(p, vec_zero, vec_zero, p, self, MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP),
                         qfalse, "CoopLimbGib::InSolid");
    return tr.startsolid || tr.allsolid;
}

float G_CoopDrawnHeight(float x, float y);

// [dismember-76] REST ON THE DRAWN GROUND. The lie-down (Settle) traces collision only. On m5l1a's rubble banks the
// terrain squares have no collision (cm_terrain eMode 0, dismember-66): the pivot lay on real collision while the
// forearm and hand ran on under the drawn rubble (cu81: only the stump end showed). Walk the kept chain's joints (and
// the half-way points, and a hand / foot tip), and where one lies under the drawn terrain with no collision at that
// height and no drawn solid face there (the cu78 sidewalk: heightmap over an undrawn square), raise it: the pivot by
// a lift, the rest by a tilt about the pivot. Up to 3 passes, the tilt capped at 50 deg, a lift at 32 u.
void CoopLimbGib::DrawnRest(void)
{
    static const char *const s_arm[3] = {"UpperArm", "Forearm", "Hand"};
    static const char *const s_leg[4] = {"Thigh", "Calf", "Foot", "Toe0"};
    int   fm = (MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP)) | CONTENTS_PLAYERCLIP | CONTENTS_MONSTERCLIP;
    int   cut = (edict->s.surfaces[30] >> 4) & 0xf, side, arm, first, last, pass, i, k, n;
    float lifted = 0, tilted = 0;
    char  name[64];

    if (cut >= 12 || !edict->tiki) {
        return;
    }
    side  = cut < 8 ? cut / 2 : cut - 8;
    arm   = side < 2;
    first = cut < 8 ? (cut & 1) : 2;
    last  = arm ? 2 : 3;
    if ((edict->s.surfaces[30] & 0x04) && cut < 8 && !(cut & 1)) {
        last = first + 1; // its next joint already went: the chain ends there
    }
    if ((edict->s.surfaces[30] & 0x08) && cut < 8) {
        last = 2; // the hand / foot already went: the chain ends at the wrist / ankle
    }
    for (pass = 0; pass < 3; pass++) {
        Vector pts[12];
        float  need[12], bestAng = 0, pivNeed = 0;
        int    np = 0, bi = -1;
        Vector prev;
        qboolean havePrev = qfalse;

        for (k = first; k <= last && np < 10; k++) {
            orientation_t o;
            int           t;
            Q_strncpyz(name, va("Bip01 %c %s", (side == 0 || side == 2) ? 'R' : 'L', arm ? s_arm[k] : s_leg[k]), sizeof(name));
            t = gi.Tag_NumForName(edict->tiki, name);
            if (t < 0) {
                continue;
            }
            GetTagPositionAndOrientation(t, &o);
            if (havePrev) {
                pts[np++] = (prev + Vector(o.origin)) * 0.5f;
            }
            pts[np++] = Vector(o.origin);
            if (k == last && arm && k == 2 && np >= 2 && np < 12) {
                pts[np] = pts[np - 1] + (pts[np - 1] - pts[np - 2 >= 0 ? np - 2 : 0]) * 0.6f; // the fingers past the wrist
                np++;
            }
            prev     = Vector(o.origin);
            havePrev = qtrue;
        }
        pts[np++] = m_vPivot - Vector(0, 0, 1.0f); // the bone's middle (the pivot rides 3.5 over its floor)
        for (i = 0; i < np; i++) {
            float   h = G_CoopDrawnHeight(pts[i][0], pts[i][1]), nd, top;
            trace_t c, v;
            need[i] = 0;
            if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer > 2) {
                gi.Printf("^~^~^ LIMBDRS0 ent=%d pass=%d s=%d/%d p=(%.1f %.1f %.1f) drawn=%.1f\n", entnum, pass, i, np, pts[i][0], pts[i][1],
                          pts[i][2], h);
            }
            // the joints past the bone's two ends (forearm, hand, foot) were never traced by the lie-down: a joint
            // under a REAL floor (collision above it) goes up to that floor; under the DRAWN terrain where the
            // collision is missing (eMode 0 squares), up to the drawn surface - unless a drawn solid face is the floor
            // there (the cu78 sidewalk under an undrawn heightmap square). Joint centre 2.5 u over (the limb is ~4 u).
            top = h < -90000.0f ? pts[i][2] + 24.0f : (h + 4.0f > pts[i][2] + 24.0f ? h + 4.0f : pts[i][2] + 24.0f);
            c = G_Trace(Vector(pts[i][0], pts[i][1], top), vec_zero, vec_zero, Vector(pts[i][0], pts[i][1], pts[i][2] - 8), this, fm,
                        qfalse, "CoopLimbGib::DrawnRestC");
            if (c.startsolid) {
                continue;
            }
            if (c.fraction < 1.0f && c.endpos[2] + 2.5f - pts[i][2] > 0.5f && c.endpos[2] - pts[i][2] < 12.0f && c.plane.normal[2] > 0.5f) {
                nd = c.endpos[2] + 2.5f - pts[i][2]; // inside a real floor
            } else if (h > -90000.0f) {
                nd = h + 2.5f - pts[i][2];
                if (nd <= 0.5f || (c.fraction < 1.0f && c.endpos[2] >= h - 3.0f)) {
                    continue; // over the drawn surface, or real collision at the drawn height
                }
                v = G_Trace(Vector(pts[i][0], pts[i][1], h + 4), vec_zero, vec_zero, Vector(pts[i][0], pts[i][1], pts[i][2] - 8),
                            this, CONTENTS_SOLID, qfalse, "CoopLimbGib::DrawnRestV");
                if (v.fraction < 1.0f && !v.startsolid && !(v.surfaceFlags & SURF_NODRAW)) {
                    continue; // a drawn solid floor under it (the heightmap lies over an undrawn square there)
                }
            } else {
                continue;
            }
            if (nd > 32.0f) {
                continue; // a cellar / tunnel: not this floor
            }
            need[i] = nd;
            if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer > 1) {
                gi.Printf("^~^~^ LIMBDRS ent=%d pass=%d s=%d p=(%.1f %.1f %.1f) drawn=%.1f floor=%.1f need=%.1f\n", entnum, pass, i,
                          pts[i][0], pts[i][1], pts[i][2], h, c.fraction < 1.0f ? c.endpos[2] : -99999.0f, nd);
            }
        }
        pivNeed = need[np - 1];
        if (pivNeed > 0.5f) {
            m_vPivot[2] += pivNeed;
            lifted += pivNeed;
            Place();
            continue; // re-sample from the raised pivot
        }
        for (i = 0; i < np - 1; i++) {
            Vector d = pts[i] - m_vPivot;
            float  len = d.length(), a;
            if (need[i] <= 0.5f || len < 4.0f) {
                continue;
            }
            a = RAD2DEG(atan2(d[2] + need[i], sqrt(d[0] * d[0] + d[1] * d[1]))) - RAD2DEG(atan2(d[2], sqrt(d[0] * d[0] + d[1] * d[1])));
            if (a > bestAng) {
                bestAng = a;
                bi      = i;
            }
        }
        if (bi < 0 || tilted >= 50.0f) {
            break;
        }
        if (tilted + bestAng > 50.0f) {
            bestAng = 50.0f - tilted;
        }
        {
            Vector cur = pts[bi] - m_vPivot, want, r;
            float  ax[3][3], rows[3][3], deg = bestAng;
            vec3_t t;
            float  hl = sqrt(cur[0] * cur[0] + cur[1] * cur[1]);

            want = cur;
            want[2] = (float)(hl * tan(atan2(cur[2], hl) + DEG2RAD(bestAng)));
            cur.normalize();
            want.normalize();
            r.CrossProduct(cur, want);
            if (r.length() < 0.001f) {
                break;
            }
            r.normalize();
            RotatePointAroundVector(t, r, cur, deg);
            if (Vector(t) * want < 0.99f) {
                deg = -deg;
            }
            AnglesToAxis(m_vAng, ax);
            for (n = 0; n < 3; n++) {
                RotatePointAroundVector(rows[n], r, ax[n], deg);
            }
            MatrixToEulerAngles(rows, m_vAng);
            tilted += bestAng;
            Place();
        }
        {
            // the other end must not go under its floor: raise the whole piece by what it sank (at most 8 u)
            float sink = 0;
            havePrev = qfalse;
            for (k = first; k <= last; k++) {
                orientation_t o;
                int           t;
                Q_strncpyz(name, va("Bip01 %c %s", (side == 0 || side == 2) ? 'R' : 'L', arm ? s_arm[k] : s_leg[k]), sizeof(name));
                t = gi.Tag_NumForName(edict->tiki, name);
                if (t < 0) {
                    continue;
                }
                GetTagPositionAndOrientation(t, &o);
                trace_t f = G_Trace(Vector(o.origin) + Vector(0, 0, 24), vec_zero, vec_zero, Vector(o.origin) - Vector(0, 0, 4), this, fm,
                                    qfalse, "CoopLimbGib::DrawnRestF");
                if (f.fraction < 1.0f && !f.startsolid && f.endpos[2] + 1.5f - o.origin[2] > sink) {
                    sink = f.endpos[2] + 1.5f - o.origin[2];
                }
            }
            if (sink > 0.5f) {
                if (sink > 8.0f) {
                    sink = 8.0f;
                }
                m_vPivot[2] += sink;
                lifted += sink;
                Place();
            }
        }
    }
    if ((lifted > 0 || tilted > 0) && gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
        gi.Printf("^~^~^ LIMBDRAWN ent=%d lift=%.1f tilt=%.1f pivot=(%.1f %.1f %.1f)\n", entnum, lifted, tilted, m_vPivot[0], m_vPivot[1],
                  m_vPivot[2]);
    }
}

void CoopLimbGib::LiftScan(Event *ev)
{
    G_CoopTerLiftScan(this, ev->GetFloat(1), ev->GetFloat(2), ev->GetFloat(3), ev->GetFloat(4));
}

void CoopLimbGib::Drop(Event *ev)
{
    Vector v = ev->GetVector(1);

    CancelEventsOfType(EV_CoopLimbGib_Think);
    m_vPivot     = v;
    m_vGood      = v;
    m_vSpawn     = v;
    m_fSpawnZ    = v[2];
    m_vVel       = Vector(0, 0, -40);
    m_vAvel      = vec_zero;
    m_bLanded    = qfalse;
    m_bVisGround = qfalse;
    m_iSteps     = 0;
    edict->s.surfaces[30] &= ~0x02;
    Place();
    PostEvent(EV_CoopLimbGib_Think, level.frametime);
}

void CoopLimbGib::Think(Event *ev)
{
    float   dt = level.frametime, ax[3][3];
    Vector  np;
    trace_t tr;
    int     mask = MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP);

    qboolean water;

    if (m_bLanded) {
        return;
    }
    // [dismember-48] ROOT CAUSE of the m5l1a "through the terrain" pieces: the creek. Its water brush is a thin
    // layer at the surface with an undrawn bed 70 u below; pointcontents only saw water INSIDE that layer, so a
    // piece fell through it to the nodraw hull and the camera there saw the water from underneath. Now the surface
    // is found where it goes in (a water-only trace of the move) and it floats at that height.
    if (m_fWaterZ < -90000.0f) {
        Vector  np0 = m_vPivot + m_vVel * dt + Vector(0, 0, -800.0f * dt * dt);
        trace_t wt  = G_Trace(m_vPivot, vec_zero, vec_zero, np0, this, MASK_WATER, qfalse, "CoopLimbGib::Water");
        // a TERRAIN patch answers every trace mask (CM_TraceThroughLeaf tests terrain without a contents check), so a
        // water-only trace "hit water" at every terrain bounce: only real water contents count
        if (wt.fraction < 1.0f && !wt.startsolid && wt.plane.normal[2] > 0.7f && (wt.contents & MASK_WATER)) {
            m_fWaterZ = wt.endpos[2];
        } else if (gi.pointcontents(m_vPivot, 0) & MASK_WATER) {
            trace_t ws = G_Trace(m_vPivot + Vector(0, 0, 64), vec_zero, vec_zero, m_vPivot, this, MASK_WATER, qfalse,
                                 "CoopLimbGib::WaterTop");
            m_fWaterZ = ws.startsolid ? m_vPivot[2] : ws.endpos[2];
        }
        if (m_fWaterZ > -90000.0f && gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
            gi.Printf("^~^~^ LIMBGIB water ent=%d surface z=%.1f at step %d\n", entnum, m_fWaterZ, m_iSteps);
        }
    }
    water = (m_fWaterZ > -90000.0f && m_vPivot[2] < m_fWaterZ + 4.0f
             && (Vector(m_vPivot[0], m_vPivot[1], 0) - Vector(m_vGood[0], m_vGood[1], 0)).length() < 400.0f)
              ? qtrue
              : qfalse;
    if (water && !(gi.pointcontents(Vector(m_vPivot[0], m_vPivot[1], m_fWaterZ - 2.0f), 0) & MASK_WATER)) {
        water      = qfalse; // drifted out of the creek onto the bank
        m_fWaterZ  = -99999.0f;
    }
    if (water) {
        qboolean under = m_vPivot[2] < m_fWaterZ - 1.0f ? qtrue : qfalse;
        m_vVel[2] += (under ? 420.0f : -200.0f) * dt;
        m_vVel *= 0.8f;
        m_vAvel *= 0.85f;
        if (m_vVel.length() < 12.0f && ++m_iRest >= 20) {
            m_bLanded = qtrue; // bobbing at the surface: done
        }
    } else {
        m_vVel[2] -= 800.0f * dt;
    }
    np = m_vPivot + m_vVel * dt;
    // [dismember-44] 14 u wide (was 6): a 6 u box slipped into the crack between a terrain edge and a wall foot and
    // fell to the hidden hull floor 120 u down (m5l1a gate wall); HeadGibObject's proven box is 12 u
    tr = G_Trace(m_vPivot, Vector(-7, -7, -3), Vector(7, 7, 3), np, this, mask, qfalse, "CoopLimbGib::Think");
    {
        // [dismember-47] ROOT CAUSE (m5l1a, measured cu21/cu25 with per-step traces): past a terrain patch's edge the
        // ground everyone walks on is a nodraw PLAYERCLIP|MONSTERCLIP slab laid just over terrain that is drawn but has
        // no collision; under both is only the caulk hull 100 u down. The piece mask (MASK_SOLID: no clip contents,
        // on purpose - bug-4211 helmets parked in mid-air on clip brushes) went straight through the slab. Not the step
        // (8 u a step, box traces clean), not a start in solid (ss=0 all the way). So a clip slab IS a floor when
        // falling through it would leave the world: what lies under it is the nodraw / sky hull, or nothing.
        trace_t cl = G_Trace(m_vPivot, Vector(-7, -7, -3), Vector(7, 7, 3), np, this, CONTENTS_PLAYERCLIP | CONTENTS_MONSTERCLIP,
                             qfalse, "CoopLimbGib::Clip");
        if (!cl.startsolid && !cl.allsolid && cl.fraction < tr.fraction && cl.plane.normal[2] > 0.7f) {
            trace_t un = G_Trace(Vector(cl.endpos) - Vector(0, 0, 4), vec_zero, vec_zero, Vector(cl.endpos) - Vector(0, 0, 256),
                                 this, mask, qfalse, "CoopLimbGib::ClipUnder");
            if (!un.startsolid
                && (un.fraction >= 1.0f || ((un.surfaceFlags & (SURF_NODRAW | SURF_SKY)) && un.endpos[2] < cl.endpos[2] - 48.0f))) {
                if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
                    gi.Printf("^~^~^ LIMBGIB clipfloor ent=%d at (%.0f %.0f %.1f) under=%.1f fl=%x\n", entnum, cl.endpos[0],
                              cl.endpos[1], cl.endpos[2], un.endpos[2], un.surfaceFlags);
                }
                cl.surfaceFlags &= ~(SURF_NODRAW | SURF_SKY); // counts as visible ground for the off-map catch
                tr = cl;
            }
        }
    }
    if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer >= 2) {
        trace_t up = G_Trace(m_vPivot, vec_zero, vec_zero, m_vPivot + Vector(0, 0, 400), this, mask, qfalse, "CoopLimbGib::DbgUp");
        trace_t dn = G_Trace(m_vPivot, vec_zero, vec_zero, m_vPivot - Vector(0, 0, 400), this, mask, qfalse, "CoopLimbGib::DbgDn");
        gi.Printf("^~^~^ LIMBSTEP ent=%d s=%d p=(%.1f %.1f %.1f) v=(%.0f %.0f %.0f) box frac=%.3f ss=%d n=(%.2f %.2f %.2f) fl=%x "
                  "ct=%x ent=%d | up %.3f nz=%.2f fl=%x ss=%d | dn z=%.1f nz=%.2f fl=%x ss=%d\n",
                  entnum, m_iSteps, m_vPivot[0], m_vPivot[1], m_vPivot[2], m_vVel[0], m_vVel[1], m_vVel[2], tr.fraction,
                  tr.startsolid, tr.plane.normal[0], tr.plane.normal[1], tr.plane.normal[2], tr.surfaceFlags, tr.contents,
                  tr.ent ? tr.ent->s.number : -1, up.fraction, up.plane.normal[2], up.surfaceFlags, up.startsolid,
                  dn.endpos[2], dn.plane.normal[2], dn.surfaceFlags, dn.startsolid);
        {
            int     all = MASK_ALL & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP | CONTENTS_TRIGGER);
            trace_t da  = G_Trace(m_vPivot + Vector(0, 0, 200), vec_zero, vec_zero, m_vPivot - Vector(0, 0, 400), this, all, qfalse,
                                  "CoopLimbGib::DbgAll");
            trace_t dc = G_Trace(m_vPivot, vec_zero, vec_zero, m_vPivot - Vector(0, 0, 400), this,
                                 CONTENTS_PLAYERCLIP | CONTENTS_MONSTERCLIP, qfalse, "CoopLimbGib::DbgClip");
            gi.Printf("^~^~^ LIMBSTEPALL ent=%d s=%d from+200 down: z=%.1f ct=%x fl=%x nz=%.2f ss=%d ent=%d pc=%x | clipdn z=%.1f ss=%d ct=%x\n",
                      entnum, m_iSteps, da.endpos[2], da.contents, da.surfaceFlags, da.plane.normal[2], da.startsolid,
                      da.ent ? da.ent->s.number : -1, gi.pointcontents(m_vPivot, 0), dc.endpos[2], dc.startsolid, dc.contents);
        }
    }
    if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
        // [dismember-47] where does it cross the ground? The floor under the pivot BEFORE the move, then where the
        // move ends: an end below that floor (same spot) is a crossing - print what the move trace said
        trace_t g0 = G_Trace(m_vPivot, vec_zero, vec_zero, m_vPivot - Vector(0, 0, 256), this, mask, qfalse, "CoopLimbGib::Dbg0");
        Vector  e  = tr.startsolid ? m_vPivot : Vector(tr.endpos);
        if (!g0.startsolid && g0.fraction < 1.0f && e[2] < g0.endpos[2] - 2.0f
            && (Vector(e[0], e[1], 0) - Vector(m_vPivot[0], m_vPivot[1], 0)).length() < 24.0f) {
            trace_t pt = G_Trace(m_vPivot, vec_zero, vec_zero, np, this, mask, qfalse, "CoopLimbGib::Dbg1");
            gi.Printf("^~^~^ LIMBCROSS ent=%d step=%d from=(%.1f %.1f %.1f) to=(%.1f %.1f %.1f) floor=%.1f n=%.2f flags=%x "
                      "box: frac=%.3f ss=%d as=%d end=%.1f | point: frac=%.3f ss=%d end=%.1f | vel=%.0f\n",
                      entnum, m_iSteps, m_vPivot[0], m_vPivot[1], m_vPivot[2], np[0], np[1], np[2], g0.endpos[2],
                      g0.plane.normal[2], g0.surfaceFlags, tr.fraction, tr.startsolid, tr.allsolid, tr.endpos[2],
                      pt.fraction, pt.startsolid, pt.endpos[2], m_vVel.length());
        }
    }
    m_vAng += m_vAvel * dt;
    if (tr.startsolid || tr.allsolid) {
        if (m_iStuck == 0 && gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
            gi.Printf("^~^~^ LIMBGIB stuck ent=%d step=%d in ent %d contents=%x\n", entnum, m_iSteps,
                      tr.ent ? tr.ent->s.number : -1, tr.contents);
        }
        // inside something (a door swung through it, a mover): back to the last good spot, falling from there
        m_vPivot = m_vGood + Vector(0, 0, 2.0f * (m_iStuck + 1));
        m_vVel   = Vector(0, 0, 0);
        if (++m_iStuck > 4) {
            m_vPivot  = m_vGood;
            m_bLanded = qtrue;
        }
    } else if (tr.fraction < 1.0f) {
        Vector n(tr.plane.normal), vt;
        float  vn = m_vVel * n;

        m_vPivot = Vector(tr.endpos) + n * 0.1f;
        vt       = m_vVel - n * vn;
        if (-vn > 110.0f && m_iSmears < 3 && m_pDrip) {
            // it hits wet: a smear along the way it was going
            if (G_CoopBloodMark(Vector(tr.endpos), n, vt.length() > 1.0f ? vt : m_vVel, -vn > 260.0f ? 1 : 2,
                                7.0f + 0.02f * -vn, 0)) {
                m_iSmears++;
            }
        }
        if (n[2] > 0.7f && !(tr.surfaceFlags & (SURF_NODRAW | SURF_SKY))) {
            m_vVisGround = m_vPivot;
            m_bVisGround = qtrue;
        }
        if (n[2] > 0.7f) {
            // ground: a soft bounce, friction on the slide, and the spin turns into a roll
            m_vVel = vt * 0.72f - n * (vn * 0.28f);
            m_vAvel *= 0.55f;
            m_vAvel[0] *= 0.6f;
            m_vAvel[2] *= 0.6f;
            // at rest only on ground it would not slide down (~30 deg); on a steeper slope gravity keeps it going
            // [dismember-57] meat has friction: slow on any walkable slope (n.z > 0.7) it stops. Rest needed > 0.86, so
            // a piece crept 1.8 u a step down a 42 deg terrain bank for 200 steps and slid in under a weaponclip lid
            // into the hidden hull (cu33)
            if (-vn < 90.0f && vt.length() < 60.0f) {
                m_vVel = n * (-vn * 0.1f > 0.0f ? -vn * 0.1f : 0.0f);
            }
            if (-vn < 90.0f && vt.length() < 60.0f) {
                if (++m_iRest >= 2) {
                    m_bLanded = qtrue;
                }
            } else {
                m_iRest = 0;
            }
        } else {
            m_vVel = vt * 0.8f - n * (vn * 0.45f); // a wall: off it, losing most of the push
            m_vAvel *= 0.7f;
        }
    } else {
        m_vPivot = np;
        if (!water) {
            m_iRest = 0;
        }
    }
    {
        // [dismember-43] the last good spot is a CHAIN: only a spot reached from the previous good one by a clean box
        // trace. A point test alone accepted a spot just under a terrain surface (a point below terrain is not
        // "solid"), the stuck reset went there, and the piece fell through to the caulk floor 120 u below.
        trace_t ct = G_Trace(m_vGood, Vector(-7, -7, -3), Vector(7, 7, 3), m_vPivot, this, mask, qfalse,
                             "CoopLimbGib::Chain");
        if (!ct.startsolid && !ct.allsolid && (ct.fraction >= 1.0f || (Vector(ct.endpos) - m_vPivot).length() < 0.5f)
            && !CoopLimbGib_InSolid(this, m_vPivot)) {
            m_vGood = m_vPivot;
        }
    }
    if (m_vPivot[2] < m_fSpawnZ - 4096.0f || fabs(m_vPivot[0]) > 16000.0f || fabs(m_vPivot[1]) > 16000.0f
        || fabs(m_vPivot[2]) > 16000.0f) {
        gi.Printf("^~^~^ LIMBGIB out-of-world ent=%d pivot=(%.0f %.0f %.0f)\n", entnum, m_vPivot[0], m_vPivot[1], m_vPivot[2]);
        PostEvent(EV_Remove, 0); // out of the world: gone, never a piece hanging in the void
        return;
    }
    if (++m_iSteps > 400) {
        m_bLanded = qtrue; // ~20 s of tumbling: rest where it is (the land pass below puts it on the floor)
    }
    if (m_bLanded && gi.Cvar_Get("coop_limbGibTest", "0", 0)->integer >= 2) {
        Place(); // dev: no lie-down, the piece keeps the pose it came off in
        return;
    }
    if (m_bLanded) {
        // lie it down: turn the bone level so neither end sinks into the floor or sticks up in the air
        Vector d, r;
        float  rows[3][3];

        AnglesToAxis(m_vAng, ax);
        d = CoopLimbGib_RowMul(m_vAxisM, ax);
        r = Vector(d[1], -d[0], 0.0f); // d x up
        if (r.length() <= 0.01f) {
            r = Vector(1, 0, 0); // it came down end-on: any level axis tips it over
        }
        if (fabs(d[2]) > 0.03f) {
            float deg = RAD2DEG(asin(fabs(d[2]) > 1.0f ? 1.0f : fabs(d[2])));
            vec3_t dd;

            r.normalize();
            RotatePointAroundVector(dd, r, d, deg);
            if (fabs(dd[2]) > fabs(d[2])) {
                deg = -deg;
            }
            for (int i = 0; i < 3; i++) {
                RotatePointAroundVector(rows[i], r, ax[i], deg);
            }
            MatrixToEulerAngles(rows, m_vAng);
        }
        // then roll it about its own bone so the rest of the (hidden) body sits ABOVE it: the entity is lit from its
        // origin's light grid, and an origin under the floor lit the piece black
        {
            Vector   o, op, up(0, 0, 1);
            float    rows2[3][3], th;
            qboolean bendR = qfalse;
            vec3_t t;

            AnglesToAxis(m_vAng, ax);
            d = CoopLimbGib_RowMul(m_vAxisM, ax);
            d.normalize();
            o  = Vector(0, 0, 0) - CoopLimbGib_RowMul(m_vJ, ax);
            op = o - d * (o * d);
            if (((edict->s.surfaces[30] >> 4) & 0xf) == 12) {
                // [dismember C3] the torso lies on its back or its front (whichever it is nearer), never on its side
                // with an arm under it: its chest (the model's +X, square to the spine) turned straight up or down
                o  = CoopLimbGib_RowMul(Vector(1, 0, 0), ax);
                op = o - d * (o * d);
                if (op * up < 0.0f) {
                    op = op * -1.0f;
                }
                op = op * 10.0f;
            }
            if (((edict->s.surfaces[30] >> 4) & 0xf) != 12 && m_vBendM.length() > 0.5f) {
                // [gore109 rest] a bent arm / leg: the knee / elbow goes out to the side, level with both ends
                o     = CoopLimbGib_RowMul(m_vBendM, ax);
                op    = o - d * (o * d);
                bendR = qtrue;
            }
            if (op.length() > 0.5f) {
                Vector upp = up - d * (up * d), cr;

                op.normalize();
                if (upp.length() > 0.01f) {
                    upp.normalize();
                    if (bendR) {
                        upp.CrossProduct(d, up); // the level direction square to the long axis, the side the bend is on
                        upp.normalize();
                        if (upp * op < 0.0f) {
                            upp = upp * -1.0f;
                        }
                    }
                    cr.CrossProduct(op, upp);
                    th = RAD2DEG(atan2(cr * d, op * upp));
                    RotatePointAroundVector(t, d, op, th);
                    if (Vector(t) * upp < 0.99f) {
                        th = -th;
                    }
                    for (int i = 0; i < 3; i++) {
                        RotatePointAroundVector(rows2[i], d, ax[i], th);
                    }
                    MatrixToEulerAngles(rows2, m_vAng);
                }
            }
        }
        m_vVel = m_vAvel = vec_zero;
        if (Settle()) {
            // pushed off a ledge: keep simulating
            m_bLanded = qfalse;
            m_iRest   = 0;
            m_iStuck  = 0;
            if (m_iSteps > 360) {
                m_iSteps = 360;
            }
            Place();
            PostEvent(EV_CoopLimbGib_Think, dt);
            return;
        }
        Place();
        DrawnRest(); // [dismember-76]
        {
            static cvar_t *pDbg = NULL;
            orientation_t  oc;

            if (!pDbg) {
                pDbg = gi.Cvar_Get("coop_goreDebug", "0", 0);
            }
            Vars()->SetVariable("pivot", m_vPivot); // [dismember-72] the dev hooks' rest point, also after a re-drop
            {
                // [dismember-74] s.surfaces[30] bit 1 (the DYING cue on a body; unused on a piece) = it rests on a NODRAW
                // floor (m5l1a's clip slab under skipped terrain squares), so the cgame may lift it to the drawn terrain.
                // On a visible floor it must not: cu78 lifted a forearm 8 u off a concrete slab that the terrain
                // heightmap lay over but did not draw over.
                int     fm = (MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP)) | CONTENTS_PLAYERCLIP
                       | CONTENTS_MONSTERCLIP;
                trace_t fl = G_Trace(m_vPivot + Vector(0, 0, 4), vec_zero, vec_zero, m_vPivot - Vector(0, 0, 48), this, fm, qfalse,
                                     "CoopLimbGib::FloorKind"); // 48: DrawnRest may have lifted it 30 u off the slab (dismember-77)
                trace_t vis = G_Trace(m_vPivot + Vector(0, 0, 4), vec_zero, vec_zero, m_vPivot - Vector(0, 0, 48), this,
                                      CONTENTS_SOLID, qfalse, "CoopLimbGib::FloorVis");
                // a drawn solid face at the same height (a sidewalk brush under a coincident clip face, cu78) is a floor
                // the player sees: no lift
                qboolean bVis = vis.fraction < 1.0f && !vis.startsolid && !(vis.surfaceFlags & SURF_NODRAW)
                             && fabs(vis.endpos[2] - fl.endpos[2]) < 4.0f;
                if (fl.fraction < 1.0f && !fl.startsolid && (fl.surfaceFlags & SURF_NODRAW) && !bVis) {
                    edict->s.surfaces[30] |= 0x02;
                } else {
                    edict->s.surfaces[30] &= ~0x02;
                }
            }
            if (pDbg->integer) {
                GetTagPositionAndOrientation(m_iRootTag, &oc);
                gi.Printf("^~^~^ LIMBGIB land ent=%d pivot=(%.1f %.1f %.1f) joint=(%.1f %.1f %.1f) origin=(%.1f %.1f %.1f) "
                          "steps=%d stuck=%d smears=%d solid=%d\n",
                          entnum, m_vPivot[0], m_vPivot[1], m_vPivot[2], oc.origin[0], oc.origin[1], oc.origin[2],
                          origin[0], origin[1], origin[2], m_iSteps, m_iStuck, m_iSmears, (int)edict->solid);
                gi.Printf("^~^~^ LIMBGIB link ent=%d abs=(%.0f %.0f %.0f)-(%.0f %.0f %.0f) cont_pivot+16=%x cont_origin=%x svf=%x\n",
                          entnum, absmin[0], absmin[1], absmin[2], absmax[0], absmax[1], absmax[2],
                          gi.pointcontents(m_vPivot + Vector(0, 0, 16), 0), gi.pointcontents(origin, 0), edict->r.svFlags);
                {
                    // [dismember-54] the rest pose against the ground: the long axis must lie along the surface (never
                    // up on the cut end / a boot tip) and the piece must touch it (no hover). Flag > 25 deg or > 4 u.
                    float   axr[3][3], off, hov;
                    Vector  la;
                    int     m = (MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP)) | CONTENTS_PLAYERCLIP
                          | CONTENTS_MONSTERCLIP; // the clip slab it may rest on (dismember-47)
                    trace_t g  = G_Trace(m_vPivot + Vector(0, 0, 4), vec_zero, vec_zero, m_vPivot - Vector(0, 0, 48), this, m,
                                         qfalse, "CoopLimbGib::PoseCheck");
                    AnglesToAxis(m_vAng, axr);
                    la = CoopLimbGib_RowMul(m_vAxisM, axr);
                    la.normalize();
                    off = g.fraction < 1.0f ? RAD2DEG(asin(fabs(la * Vector(g.plane.normal)) > 1.0f ? 1.0f
                                                                                                   : fabs(la * Vector(g.plane.normal))))
                                            : -1.0f;
                    hov = g.fraction < 1.0f ? m_vPivot[2] - g.endpos[2] : 99.0f;
                    // [dismember-77] a piece lifted to the DRAWN surface (s30 bit1: it rests over a nodraw floor) is measured
                    // against what the player sees, not the hidden collision under it (river hole: false "BAD hover 25.1")
                    if (edict->s.surfaces[30] & 0x02) {
                        float hd = G_CoopDrawnHeight(m_vPivot[0], m_vPivot[1]);
                        if (hd > -90000.0f && (g.fraction >= 1.0f || hd > g.endpos[2])) {
                            hov = m_vPivot[2] - hd;
                        }
                    }
                    // [dismember-74] REST pose for the drawn-vs-rest comparison (cgame PIECEPOSE): tilt of the long axis from
                    // the horizontal, the axis itself, and the cut joint where the server's tag maths put it
                    gi.Printf("^~^~^ LIMBREST ent=%d tilt=%.0f axis=(%.2f %.2f %.2f) joint=(%.1f %.1f %.1f)\n", entnum,
                              RAD2DEG(asin(fabs(la[2]) > 1.0f ? 1.0f : fabs(la[2]))), la[0], la[1], la[2], oc.origin[0], oc.origin[1],
                              oc.origin[2]);
                    {
                        // [gore109 rest] how high the knee / elbow and the foot / hand ended over the pivot: a limb lying
                        // flat has all of them within a few units; one standing up has the far end 15-30 u up
                        static const char *const nm[8][2] = {{"Bip01 R Forearm", "Bip01 R Hand"}, {"Bip01 R Hand", "Bip01 R Finger1"},
                            {"Bip01 L Forearm", "Bip01 L Hand"}, {"Bip01 L Hand", "Bip01 L Finger1"}, {"Bip01 R Calf", "Bip01 R Foot"},
                            {"Bip01 R Foot", "Bip01 R Toe0"}, {"Bip01 L Calf", "Bip01 L Foot"}, {"Bip01 L Foot", "Bip01 L Toe0"}};
                        int           ck = (edict->s.surfaces[30] >> 4) & 0xf, q;
                        float         dz[2] = {-99.0f, -99.0f};
                        orientation_t oq;
                        for (q = 0; ck < 8 && q < 2; q++) {
                            int tq = nm[ck][q] ? gi.Tag_NumForName(edict->tiki, nm[ck][q]) : -1;
                            if (tq >= 0) {
                                GetTagPositionAndOrientation(tq, &oq);
                                dz[q] = oq.origin[2] - m_vPivot[2];
                            }
                        }
                        gi.Printf("^~^~^ LIMBEND ent=%d cut=%d bend=%.1f mid_dz=%.1f end_dz=%.1f %s\n", entnum, ck, m_vBendM.length(),
                                  dz[0], dz[1], (fabs(dz[0]) > 12.0f && dz[0] > -98.0f) || (fabs(dz[1]) > 12.0f && dz[1] > -98.0f) ? "UPRIGHT" : "flat");
                    }
                    gi.Printf("^~^~^ LIMBPOSE ent=%d surf30=%x off=%.0f deg hover=%.1f water=%d %s\n", entnum, edict->s.surfaces[30], off, hov,
                              m_fWaterZ > -90000.0f ? 1 : 0,
                              (m_fWaterZ < -90000.0f && (off > 25.0f || off < 0.0f || hov > 4.0f + m_fRad)) ? "BAD" : "ok");
                }
            }
        }
        if (m_pDrip) {
            PostEvent(EV_CoopLimbGib_Pool, 0.2f);
        }
        return;
    }
    Place();
    PostEvent(EV_CoopLimbGib_Think, dt);
}

// [dismember-34] rest ON the surface: both ends of the bone traced to the floor, the bone tilted to match (a slope, a
// step), the pivot a half-thickness above. No floor within reach (a ledge edge, the water surface) keeps it where it is;
// a pivot that is somehow in solid goes back to the last good spot.
qboolean CoopLimbGib::Settle(void)
{
    int     mask = MASK_SOLID & ~(CONTENTS_BODY | CONTENTS_BBOX | CONTENTS_NOBOTCLIP);
    float   ax[3][3], h[2];
    Vector  d, e[2];
    trace_t tr;
    int     i, got = 0;

    if (m_fWaterZ > -90000.0f && fabs(m_vPivot[2] - m_fWaterZ) < 8.0f) {
        return qfalse; // floating on the creek: no floor under it to settle on
    }
    if (CoopLimbGib_InSolid(this, m_vPivot)) {
        if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
            gi.Printf("^~^~^ LIMBGIB settle-in-solid ent=%d back to (%.0f %.0f %.0f)\n", entnum, m_vGood[0], m_vGood[1], m_vGood[2]);
        }
        m_vPivot = m_vGood;
    }
    // [dismember-43] under the floor: an upward-facing surface just above it that also hides it from where it came
    // off means it went THROUGH the ground (terrain), not under a bridge. Back to the chain's last good spot, and if
    // that is under too, onto that surface.
    for (i = 0; i < 2; i++) {
        trace_t up = G_Trace(m_vPivot + Vector(0, 0, 160), vec_zero, vec_zero, m_vPivot + Vector(0, 0, 1), this, mask,
                             qfalse, "CoopLimbGib::Floor");
        if (up.startsolid || up.allsolid || up.fraction >= 1.0f || up.plane.normal[2] < 0.7f
            || up.endpos[2] - m_vPivot[2] < 12.0f) {
            break; // open sky above (or a ceiling / solid block: not a floor it fell through)
        }
        trace_t see = G_Trace(m_vSpawn, vec_zero, vec_zero, m_vPivot + Vector(0, 0, 2), this, mask, qfalse,
                              "CoopLimbGib::FloorSee");
        if (see.fraction >= 1.0f && !see.startsolid) {
            break; // in sight of where it came off: under a bridge / overhang for real
        }
        if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
            gi.Printf("^~^~^ LIMBGIB under-floor ent=%d pivot=(%.0f %.0f %.0f) floor=%.0f pass=%d\n", entnum, m_vPivot[0],
                      m_vPivot[1], m_vPivot[2], up.endpos[2], i);
        }
        if (i == 0 && (m_vGood - m_vPivot).length() > 1.0f) {
            m_vPivot = m_vGood;
            continue;
        }
        m_vPivot = Vector(up.endpos) + Vector(0, 0, m_fRad);
        break;
    }
    {
        // [dismember-44] off the map: resting on a nodraw / sky floor is resting on the hidden hull under the terrain
        // (a gap at a wall foot let it roll under; the camera there sees the void colour). Back to the last visible
        // ground it touched, or under the body it came off.
        trace_t fl = G_Trace(m_vPivot + Vector(0, 0, 1), vec_zero, vec_zero, m_vPivot - Vector(0, 0, 64), this, mask,
                             qfalse, "CoopLimbGib::FloorKind");
        trace_t sg = G_Trace(m_vSpawn, vec_zero, vec_zero, m_vSpawn - Vector(0, 0, 256), this, mask, qfalse,
                             "CoopLimbGib::SpawnGround");
        // [dismember-58] only a nodraw floor well BELOW the ground he stood on is the hidden hull: m2l1's snow ground
        // is itself a nodraw brush (0x40000a0 = snow|nodraw|nomarks, the drawn snow is a separate surface), and every
        // piece of a grenade there was "caught" and piled under the body (cu41)
        if (!fl.startsolid && fl.fraction < 1.0f && (fl.surfaceFlags & (SURF_NODRAW | SURF_SKY))
            && (sg.fraction >= 1.0f || fl.endpos[2] < sg.endpos[2] - 48.0f)) {
            Vector to;
            if (m_bVisGround) {
                to = m_vVisGround;
            } else {
                trace_t sp = G_Trace(m_vSpawn, vec_zero, vec_zero, m_vSpawn - Vector(0, 0, 256), this, mask, qfalse,
                                     "CoopLimbGib::FloorSpawn");
                to = Vector(sp.endpos) + Vector(0, 0, m_fRad);
            }
            if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
                gi.Printf("^~^~^ LIMBGIB off-map ent=%d pivot=(%.0f %.0f %.0f) flags=%x back to (%.0f %.0f %.0f) vis=%d\n",
                          entnum, m_vPivot[0], m_vPivot[1], m_vPivot[2], fl.surfaceFlags, to[0], to[1], to[2],
                          m_bVisGround);
            }
            m_vPivot = to;
        }
    }
    if (gi.pointcontents(m_vPivot, 0) & MASK_WATER) {
        return qfalse; // floating
    }
    AnglesToAxis(m_vAng, ax);
    d    = CoopLimbGib_RowMul(m_vAxisM, ax);
    d[2] = 0.0f;
    if (d.length() < 0.01f) {
        d = Vector(1, 0, 0);
    }
    d.normalize();
    {
        // [dismember-47] resting on an accepted clip slab (nothing but the hull under it): settle on the slab too
        trace_t m0 = G_Trace(m_vPivot + Vector(0, 0, 12), vec_zero, vec_zero, m_vPivot - Vector(0, 0, 40), this, mask, qfalse,
                             "CoopLimbGib::SettleReal");
        if (m0.fraction >= 1.0f) {
            mask |= CONTENTS_PLAYERCLIP | CONTENTS_MONSTERCLIP;
        }
    }
    for (i = 0; i < 2; i++) {
        e[i] = m_vPivot + d * (i ? m_fHalf : -m_fHalf);
        tr   = G_Trace(e[i] + Vector(0, 0, 12), vec_zero, vec_zero, e[i] - Vector(0, 0, 40), this, mask, qfalse,
                     "CoopLimbGib::Settle");
        if (tr.fraction < 1.0f && !tr.startsolid && !tr.allsolid) {
            h[i] = tr.endpos[2];
            got |= 1 << i;
        }
    }
    tr = G_Trace(m_vPivot + Vector(0, 0, 12), vec_zero, vec_zero, m_vPivot - Vector(0, 0, 40), this, mask, qfalse,
                 "CoopLimbGib::SettleMid");
    if (tr.fraction >= 1.0f || tr.startsolid) {
        return qfalse; // nothing under the middle: leave it as it lies
    }
    if ((got == 0 || tr.plane.normal[2] < 0.7f) && m_iSlides < 3) {
        // [dismember-49] balanced on a thin ledge (a wall top: both ends over a drop) or on a near-vertical face:
        // nothing holds it there. Push it off toward the lower side and let it fall on (a forearm "hung" on the gate
        // wall's coping in cu13/cu15).
        Vector side(-d[1], d[0], 0), push;
        trace_t a = G_Trace(m_vPivot + side * 16.0f, vec_zero, vec_zero, m_vPivot + side * 16.0f - Vector(0, 0, 200), this,
                            mask, qfalse, "CoopLimbGib::LedgeA");
        trace_t b = G_Trace(m_vPivot - side * 16.0f, vec_zero, vec_zero, m_vPivot - side * 16.0f - Vector(0, 0, 200), this,
                            mask, qfalse, "CoopLimbGib::LedgeB");
        push = (a.endpos[2] <= b.endpos[2]) ? side : side * -1.0f;
        if (tr.plane.normal[2] < 0.7f) {
            push = Vector(tr.plane.normal[0], tr.plane.normal[1], 0);
            push.normalize();
        }
        m_vVel = push * 90.0f + Vector(0, 0, 40);
        m_iSlides++;
        if (gi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
            gi.Printf("^~^~^ LIMBGIB ledge ent=%d pivot=(%.0f %.0f %.0f) got=%d nz=%.2f slide %d\n", entnum, m_vPivot[0],
                      m_vPivot[1], m_vPivot[2], got, tr.plane.normal[2], m_iSlides);
        }
        return qtrue;
    }
    if (got != 3) {
        h[0] = h[1] = tr.endpos[2]; // one end over an edge: lie level on the middle
    }
    {
        float mid = tr.endpos[2], top = h[0] > h[1] ? h[0] : h[1];
        float dz  = h[1] - h[0];
        // the pivot rides the higher of the middle and the ends' average: the bone never sinks into a step or a rise
        float z = (h[0] + h[1]) * 0.5f;
        if (mid > z) {
            z = mid;
        }
        if (top - z > 6.0f) {
            // [dismember-46] a step under one end (a wall foot, a ledge): lie level on the MIDDLE's floor. Riding the
            // higher end lifted a forearm onto a ledge it was not over and it hung in the air by the gate wall (cu13).
            dz = 0.0f;
            z  = mid;
        }
        if (dz > 1.2f * m_fHalf) {
            dz = 1.2f * m_fHalf; // at most ~31 deg: a lower leg stood upright against the wall foot (cu13)
        } else if (dz < -1.2f * m_fHalf) {
            dz = -1.2f * m_fHalf;
        }
        m_vPivot[2] = z + m_fRad;
        if (fabs(dz) > 0.5f) {
            // tilt the bone to the slope: rotate every axis about (d x up) so the far end goes up/down by dz
            Vector want = d * (2.0f * m_fHalf) + Vector(0, 0, dz), r;
            float  rows[3][3], deg;
            vec3_t t;
            Vector cur = CoopLimbGib_RowMul(m_vAxisM, ax);

            want.normalize();
            r.CrossProduct(cur, want);
            if (r.length() > 0.001f) {
                r.normalize();
                deg = RAD2DEG(acos(cur * want > 1.0f ? 1.0f : (cur * want < -1.0f ? -1.0f : cur * want)));
                RotatePointAroundVector(t, r, cur, deg);
                if (Vector(t) * want < 0.99f) {
                    deg = -deg;
                }
                for (i = 0; i < 3; i++) {
                    RotatePointAroundVector(rows[i], r, ax[i], deg);
                }
                MatrixToEulerAngles(rows, m_vAng);
            }
        }
    }
    return qfalse;
}

qboolean G_CoopPoolFlow(void);                                            // [gore109 pools] sentient.cpp
bool     G_CoopSnowTrace(const trace_t& tr);                                // [gore109 pools] sentient.cpp
void     G_CoopPoolFlowSet(Decal *d, const Vector& normal, float secs); // [gore109 pools] sentient.cpp

void CoopLimbGib::Pool(Event *ev)
{
    trace_t tr;
    Decal  *decal;

    tr = G_Trace(m_vPivot + Vector(0, 0, 4), vec_zero, vec_zero, m_vPivot - Vector(0, 0, 40), this, MASK_SOLID | CONTENTS_PLAYERCLIP, qfalse,
                 "CoopLimbGib::Pool");
    G_CoopDrawnFloor(tr); // [dismember-66]
    if (tr.fraction >= 1.0f || tr.startsolid) {
        return;
    }
    decal = new Decal;
    // [dismember-65] the piece's own little pool: on coop_bloodpool (rgbGen identity, baked near-black) it was the
    // black blot under every landed piece (cu44-cu53); the dismember pool shader takes the decal's dark red
    decal->setShader("coop_limbbloodpool");
    decal->setColor(0.19f, 0.012f, 0.008f);
    decal->setOrigin(Vector(tr.endpos) + Vector(tr.plane.normal) * 0.25f);
    decal->setDirection(tr.plane.normal);
    decal->setOrientation("random");
    if (G_CoopPoolFlow()) {
        // [gore109 pools] the piece's pool at its last ring's size, spread by the cgame over 6 s
        if (G_CoopSnowTrace(tr)) {
            decal->setColor(0.72f, 0.03f, 0.02f); // [gore109] bright red on snow (QA gal42x)
        }
        decal->setRadius(15.0f + G_Random(1.5f));
        G_CoopPoolFlowSet(decal, Vector(tr.plane.normal), 6.0f);
        return;
    }
    decal->setRadius(5.0f + 2.5f * m_iPools + G_Random(1.5f));
    if (++m_iPools < 5) {
        PostEvent(EV_CoopLimbGib_Pool, 1.2f + 0.6f * m_iPools);
    }
}
