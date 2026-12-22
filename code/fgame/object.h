/*
===========================================================================
Copyright (C) 2008 the OpenMoHAA team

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

// object.h: Object (used by common TIKIs)

#pragma once

#include "animate.h"

class Object : public Animate
{
public:
    CLASS_PROTOTYPE(Object);

    void EventRemoveObjectModel(Event *ev);
    void EventHandleSpawn(Event *ev);
};

class InteractObject : public Animate
{
private:
    str m_sHitEffect;
    str m_sKilledEffect;

public:
    CLASS_PROTOTYPE(InteractObject);

    InteractObject();
    void Damaged(Event *ev);
    void Killed(Event *ev) override;
    void Setup(Event *ev);
    void EventHitEffect(Event *ev);
    void EventKilledEffect(Event *ev);
    void Archive(Archiver& arc) override;
};

extern Event EV_ThrowObject_Pickup;
extern Event EV_ThrowObject_Throw;

// Fixed in 2.0
//  Before 2.0, ThrowObject was inheriting from Object.
//  This caused issue when spawning the ThrowObject from script.
class ThrowObject : public Animate
{
private:
    int    owner;
    Vector pickup_offset;
    str    throw_sound;

public:
    CLASS_PROTOTYPE(ThrowObject);

    ThrowObject();
    void Touch(Event *ev);
    void Throw(Event *ev);
    void Pickup(Event *ev);
    void PickupOffset(Event *ev);
    void ThrowSound(Event *ev);
    void Archive(Archiver& arc) override;
};

class HelmetObject : public Entity
{
public:
    CLASS_PROTOTYPE(HelmetObject);

    HelmetObject();
    void HelmetTouch(Event *ev);
};

// HZM coop [user 2026-08-17] - DECAPITATION. Mirrors HelmetObject exactly: SOLID_NOT so it can
// never block a player or an AI's path, MASK_VIEWSOLID so it still lands on the world, EV_Stop
// (not EV_Touch) because G_Physics_Toss delivers Stop when a SOLID_NOT toss entity settles, and a
// SHORT self-remove. Never animated - the head renders in its bind pose, which is the whole trick
// that lets a severed head exist without any new art.
class HeadGibObject : public Entity
{
public:
    CLASS_PROTOTYPE(HeadGibObject);

    HeadGibObject();
    void HeadGibStop(Event *ev);

    // HZM coop [user 2026-08-17] - the head MESH sits this far from the entity origin (bind-pose
    // displacement, measured by CoopGoreTryDecapitate). Everything about landing this thing depends
    // on it, so it is carried here rather than recomputed.
    Vector m_vCoopHeadOfs;
    int    m_iCoopSettleTries;
    Vector m_vCoopLastOrigin;   // to detect the allsolid freeze (bug-1915)
    int    m_iCoopStuckFrames;
    void   CoopHeadSettle(Event *ev);
};

// HZM coop [dismember C2] A FLYING LIMB. The victim's own model frozen in his pose at the cut, drawn through the renderer's
// KEEP mask (s.surfaces[30] = 0x01 | cut << 4 | 0x04 next joint gone | 0x08 hand/foot gone): only the severed chain, capped.
// Physics is its own and simple, on the limb's PIVOT (mid-bone), not on the origin: the bind-pose limb hangs far from
// the model origin, so the origin is re-derived every think from the pivot and the spin - origin = pivot - J * axis.
// SOLID_NOT (nothing walks into it, nothing shoots it); it traces its own pivot with the world-only mask. It leaks: a
// drip emitter rides the root (the trail), and a small pool grows where it lands. A global ring (coop_limbGibMax)
// fades the oldest.
class CoopLimbGib : public Entity
{
public:
    CLASS_PROTOTYPE(CoopLimbGib);

    CoopLimbGib();
    ~CoopLimbGib();
    void Launch(
        Entity *victim, const str& modelName, int cut, int keepBits, const char *rootName, const char *nextName, const Vector& vel,
        const Vector& avel, qboolean bleeds
    );
    void Think(Event *ev);
    void Pool(Event *ev);
    void Drop(Event *ev);
    void LiftScan(Event *ev);
    void DrawnRest(void); // [dismember-72] dev: drop from a chosen spot

    Vector          m_vPivot;    // world pivot
    Vector          m_vVel;
    Vector          m_vAng;      // entity angles
    Vector          m_vAvel;
    Vector          m_vJ;        // model-space pivot (scaled)
    Vector          m_vAxisM;    // model-space bone direction (root -> next joint), unit
    Vector          m_vRootM;    // model-space root joint (scaled)
    Vector          m_vBendM;    // [gore109 rest] model-space bend of a whole arm / leg (elbow / knee off the
                                 // shoulder-hand / hip-foot line), zero = straight: it lies with the bend flat
    int             m_iSteps;
    int             m_iRootTag;
    int             m_iPools;
    qboolean        m_bLanded;
    SafePtr<Entity> m_pDrip;
    void            Place(void);
    // [dismember-34, user 2026-12-16] "never fall off the map": a real bounce / roll / slide on its pivot, a last good
    // position it snaps back to whenever it ends up in solid, smears where it hits, floats in water
    Vector          m_vGood;
    float           m_fHalf;   // half the bone length (rest: both ends traced to the floor)
    float           m_fRad;    // [dismember C3] how far the pivot rides over its floor (a limb 3.5, the torso more)
    int             m_iRest;
    int             m_iStuck;
    int             m_iSmears;
    float           m_fSpawnZ;
    Vector          m_vSpawn;  // [dismember-43] where it came off (open air): the rest spot must be in sight of it or
                               // above any floor between them
    Vector          m_vVisGround; // [dismember-44] the last spot it touched VISIBLE ground (not nodraw / sky)
    qboolean        m_bVisGround;
    float           m_fWaterZ;  // [dismember-48] the water surface it went in at (-99999 = never): floats THERE
    int             m_iSlides;  // [dismember-49] times it was pushed off a ledge it could not rest on
    qboolean        Settle(void); // qtrue = it cannot rest here (thin ledge / steep): slide on
};

// HZM coop [user 2026-09-04] MAGAZINE EJECT. "on reload, magazines drop to the floor and bounce
// realistically ... enemies and allies do it too ... lets make sure people dont be getting stuck on
// them." Same family as HelmetObject / HeadGibObject above, with three deliberate differences:
//
//  - MOVETYPE_BOUNCE, not MOVETYPE_TOSS. G_Physics_Toss gives TOSS backoff 1.0 (g_phys.cpp:1184) -
//    "clip the velocity and stop", no rebound at all; the helmet only LOOKS lively because of its
//    avelocity. BOUNCE gets backoff 1.4 (:1180) plus horizontal damping (:1191) and settles into
//    EV_Stop below speed 40 (:1204). It is the movetype the shipping gore chunks already use
//    (Sentient::CoopGoreThrowChunks, sentient.cpp).
//
//  - NOBODY GETS STUCK, and SOLID_NOT is the whole guarantee. setSolidType(SOLID_NOT) zeroes the
//    entity's CONTENTS, and SV_ClipMoveToEntities skips solid == SOLID_NOT unconditionally BEFORE
//    any contentmask test (server/sv_world.c:555, and again in the sight-trace path at :662). No
//    player move, no AI move, no bullet and no line-of-sight trace can reach one; AI pathing is
//    unaffected for a second reason, it runs on precomputed pathnodes and not on world entities.
//    It still LANDS because G_PushEntity traces with the MOVER'S OWN clipmask (g_phys.cpp:486) -
//    the mover's solidity is irrelevant to its own trace.
//
//  - The clipmask is MASK_SOLID minus the two body bits, and nothing is ADDED to it. Not
//    MASK_VIEWSOLID, which carries CONTENTS_TRIGGER and would strand magazines on the trigger
//    volumes maps are carpeted in - that is exactly what froze severed heads in mid-air
//    (HeadGibObject, 2026-08-18). And not `| CONTENTS_PLAYERCLIP` either: MASK_SOLID does not
//    contain it (bg_public.h:643), so adding it would strand them on invisible playerclip brushes.
//    The two body bits come out so a magazine never comes to rest on a walking soldier's bbox,
//    which is two feet away a second later.
class CoopMagObject : public Entity
{
public:
    CLASS_PROTOTYPE(CoopMagObject);

    CoopMagObject();
    void CoopMagStop(Event *ev);

    // HZM coop [gorefloat, user 2026-12-20] "floating magazines". Every clip model is modelled in the gun's or the
    // hand's space, so the mesh sits up to 15 units away from its origin, while the physics (a +-1 box) and the tumble
    // both worked on the ORIGIN. The magazine now falls, turns and lies down on the middle of its own mesh.
    void CoopMagLaunch(const Vector& vAt, const Vector& vSafe);
    void CoopMagThink(Event *ev);

private:
    Vector MagCentre() const;
    void   MagPlace();
    void   MagSettle();
    trace_t MagTrace(const Vector& vFrom, const Vector& mn, const Vector& mx, const Vector& vTo, const char *szWhy);
    void   MagRide();

    SafePtr<Entity> m_pRide;                // m_iRest 2: what it lies on, and where that was last frame
    Vector          m_vRideOrg, m_vRideAng;
    Vector          m_vLocMid, m_vLocHalf; // mesh box in model space: middle and half size
    Vector          m_vPos, m_vVel, m_vSpin; // the middle of the mesh, its velocity, its turn rate
    Vector          m_vSafe;                 // a point inside the owner: known to be open air
    Vector          m_vStillAt;
    float           m_fLast, m_fStart, m_fStill;
    int             m_iBounces;
    int             m_iRest;    // 0 falling, 1 at rest on the world, 2 at rest on something that can move away
    bool            m_bLanded;  // the landing sound has been played
};
