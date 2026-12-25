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

// actor_noclip.cpp

#include "actor.h"

/*
===============
The rescue ("failsafe") move, one rule for bug-14044 / bug-14099 (a man set down inside a player), bug-13985 (men through
the beach obstacles)

The move itself has no collision. So:
- before it starts his way is swept against everything solid, and he goes round (Actor::CoopRescueSpot);
- on the way he never steps into a living player, nor into a man who stands where he wants to end. Other men he passes,
  as in stock: two men in a corridor would hold each other for ever otherwise;
- a comrade who has waited for the same player three times (about 5 s) changes places with him: he passes, and only to a
  spot that is free, behind the player where there is one. For 15 s after that no comrade waits for this player again. Without it a partisan on the lowest cellar step and a player who wants to go up held each other for
  a minute (bug-14099). An enemy never does;
- when he has to wait he leaves the move after a second and it is tried again; he never hangs in it;
- somebody keeps standing where he wants to end: after four tries he goes to the nearest free spot beside him;
- no free way at all: after a while (4 s unseen, 12 s in a player's view) he takes the old straight move, but only to a
  spot that is free. A rule that refused for good stranded men (559 refusals for one man on 1_11). Never on m3l1a: there
  nobody passes through an obstacle, however long he waits (bug-13985).

coop_rescueClear: -1 (default) = the converted disc maps and m3l1a, 1 = every map, 0 = stock.
coop_rescuePlayer: 0 (default) = players do not stop him, as in stock: he
goes through and is not solid while he is in one (Actor::SafeSetOrigin). 1 = the part about players (he waits, he changes
places). Not the default: with 1 a player was held on the cellar stairs for 10 to 18 s, with 0 not at all (bug-14099).
===============
*/
struct coopRescue_t {
    float spawn;
    int   nextTry;            // no new move before this
    int   heldSince, heldLast; // no free way
    int   waitSince, waitLast; // somebody in the way during the move
    int   gaveWay, gaveWayLast; // moves in a row that ended in waiting for a man
    int   gavePlayer, gavePlayerLast; // the same for a player of his own side
    int   pass, passUntil;     // the player he may pass, and how long
    int   printLast;
};

static coopRescue_t s_rescue[MAX_GENTITIES];

// a player whom a comrade had to change places with: for a while no comrade waits for him again. In a cellar stair the
// whole squad comes one behind the other, and each of them held him for the five seconds
static const int COOP_PASS_TIME = 15000;
static int       s_passPlayer[MAX_CLIENTS];

static bool CoopPassOpen(int entnum)
{
    return entnum >= 0 && entnum < MAX_CLIENTS && s_passPlayer[entnum] > level.inttime
        && s_passPlayer[entnum] <= level.inttime + COOP_PASS_TIME;
}

static coopRescue_t& CoopRescueState(const Actor *self)
{
    coopRescue_t& r = s_rescue[self->entnum];

    // another man in this slot, or another map
    if (r.spawn != self->edict->spawntime || r.heldLast > level.inttime || r.waitLast > level.inttime
        || r.gaveWayLast > level.inttime || r.gavePlayerLast > level.inttime || r.printLast > level.inttime
        || r.passUntil > level.inttime + 5000 || r.nextTry > level.inttime + 5000) {
        memset(&r, 0, sizeof(r));
        r.spawn = self->edict->spawntime;
    }

    return r;
}

bool Actor::CoopRescueOn(void)
{
    static cvar_t *pOn = NULL;
    const char    *mn;

    if (!pOn) {
        pOn = gi.Cvar_Get("coop_rescueClear", "-1", 0);
    }
    if (pOn->integer >= 0) {
        return pOn->integer != 0;
    }

    mn = level.mapname.c_str();
    return !Q_stricmpn(mn, "coop_ea_", 8) || !Q_stricmpn(mn, "coop_fl_", 8) || !Q_stricmp(mn, "m3l1a");
}

// does his body box at vAt meet the box of that one? One unit of air, so that he is not left touching either; fAir -1 = only
// when they are really in each other (a player who presses against him touches him)
static bool CoopBoxesMeet(const Actor *self, const Vector& vAt, const Entity *ent, float fAir = 1.0f)
{
    return vAt[0] + self->mins[0] - fAir < ent->origin[0] + ent->maxs[0] && vAt[0] + self->maxs[0] + fAir > ent->origin[0] + ent->mins[0]
        && vAt[1] + self->mins[1] - fAir < ent->origin[1] + ent->maxs[1] && vAt[1] + self->maxs[1] + fAir > ent->origin[1] + ent->mins[1]
        && vAt[2] + self->mins[2] < ent->origin[2] + ent->maxs[2] && vAt[2] + self->maxs[2] > ent->origin[2] + ent->mins[2];
}

// a living player or man whose body is really there
static bool CoopIsBody(const Actor *self, Sentient *who)
{
    return who && who != self && !who->IsDead() && who->getSolidType() != SOLID_NOT && who->edict->s.parent == ENTITYNUM_NONE;
}

Sentient *Actor::CoopRescueBodyAt(const Vector& vAt, float fAir)
{
    for (int i = 1; i <= SentientList.NumObjects(); i++) {
        Sentient *who = SentientList.ObjectAt(i);

        if (CoopIsBody(this, who) && CoopBoxesMeet(this, vAt, who, fAir)) {
            return who;
        }
    }

    return NULL;
}

static bool CoopRescuePlayers(void)
{
    static cvar_t *pOn = NULL;

    if (!pOn) {
        pOn = gi.Cvar_Get("coop_rescuePlayer", "0", 0);
    }
    return pOn->integer != 0;
}

// who stops the step from vFrom to vTo. A step that leads out of somebody is always allowed
Sentient *Actor::CoopRescueInWay(const Vector& vFrom, const Vector& vTo)
{
    for (int i = 1; i <= SentientList.NumObjects(); i++) {
        Sentient *who = SentientList.ObjectAt(i);

        if (!CoopIsBody(this, who) || !CoopBoxesMeet(this, vTo, who)) {
            continue;
        }
        if (who->IsSubclassOfPlayer() && !CoopRescuePlayers()) {
            continue;
        }
        if (!who->IsSubclassOfPlayer() && !CoopBoxesMeet(this, Vector(m_NoClipDest), who)) {
            continue; // a man on the way, not at its end
        }
        if ((vTo - who->origin).lengthXYSquared() > (vFrom - who->origin).lengthXYSquared()) {
            continue;
        }
        return who;
    }

    return NULL;
}

// stock asked for client 0 only: a man in any other player stayed solid round him
bool Actor::CoopTouchesPlayer(void)
{
    for (int i = 0; i < game.maxclients; i++) {
        Entity *who = G_GetEntity(i);

        if (who && who->IsSubclassOfPlayer() && who->getSolidType() != SOLID_NOT && IsTouching(who)) {
            return true;
        }
    }

    return false;
}

// the free spot nearest to vAt, at most fMax from it: room for his body, ground below, nobody there
bool Actor::CoopRescueNear(const Vector& vAt, float fMax, Vector& vOut)
{
    Vector p;

    if (CoopRescueGround(vAt, 32, p) && CoopRescueFits(p) && !CoopRescueBodyAt(p)) {
        vOut = p;
        return true;
    }

    for (float d = 16; d <= fMax; d += 16) {
        for (int i = 0; i < 12; i++) {
            const float a = DEG2RAD(angles[1] + 30.0f * i);

            if (CoopRescueGround(vAt + Vector(cos(a), sin(a), 0) * d, 32, p) && CoopRescueFits(p) && !CoopRescueBodyAt(p)) {
                vOut = p;
                return true;
            }
        }
    }

    return false;
}

// the place behind a player he changes places with, on his own way. His next way point is often nearer than that, and
// then the two only stand before each other again
bool Actor::CoopRescuePast(int iPlayer, const Vector& vDest, Vector& vOut)
{
    Entity *who = G_GetEntity(iPlayer);
    Vector  vDir, vGo, p;

    if (!who || !who->IsSubclassOfPlayer()) {
        return false;
    }

    vDir    = who->origin - origin;
    vDir[2] = 0;
    vGo     = vDest - origin;
    vGo[2]  = 0;
    if (vDir.length() < 1.0f || Vector::Dot(vDir, vGo) <= 0.0f) {
        return false;
    }
    vDir.normalize();

    for (float d = 40; d <= 88; d += 16) {
        for (int i = 0; i < 2; i++) {
            // a stair may climb as steeply as 45 degrees
            if (CoopRescueGround(who->origin + vDir * d, i ? 18.0f + d : 32.0f, p) && CoopRescueFits(p) && !CoopRescueBodyAt(p)
                && CoopRescueWay(origin, p) >= 1.0f) {
                vOut = p;
                return true;
            }
        }
    }

    return false;
}

/*
===============
Actor::CoopRescueStart

May he start a rescue move to vDest now, and where does it lead? False = he stays, it is asked again.
===============
*/
bool Actor::CoopRescueStart(const Vector& vDest, Vector& vSpot)
{
    coopRescue_t& r = CoopRescueState(this);
    bool          bBeach;
    int           limit;

    vSpot = vDest;
    if (!CoopRescueOn()) {
        return true;
    }
    if (level.inttime < r.nextTry) {
        return false;
    }

    if (r.gaveWay >= 4 && level.inttime - r.gaveWayLast < 5000 && CoopRescueNear(vDest, 64, vSpot)
        && CoopRescueWay(origin, vSpot) >= 1.0f) {
        r.gaveWay = 0;
        return true;
    }

    if (r.gavePlayer >= (CoopPassOpen(r.pass) ? 1 : 3) && level.inttime - r.gavePlayerLast < 5000
        && (CoopRescuePast(r.pass, vDest, vSpot)
            || (CoopRescueNear(vDest, 64, vSpot) && CoopRescueWay(origin, vSpot) >= 1.0f))) {
        r.gavePlayer = 0;
        r.passUntil  = level.inttime + 4000;
        if (r.pass < MAX_CLIENTS) {
            s_passPlayer[r.pass] = level.inttime + COOP_PASS_TIME;
        }
        Com_Printf(
            "^~^~^ RESCUE PASS ent=%d '%s' at %.0f %.0f %.0f changes places with entnum %d, to %.0f %.0f %.0f\n", entnum,
            targetname.c_str(), origin[0], origin[1], origin[2], r.pass, vSpot[0], vSpot[1], vSpot[2]
        );
        return true;
    }

    if (CoopRescueSpot(vDest, vSpot)) {
        r.heldSince = 0;
        if (vSpot != vDest) {
            Com_Printf(
                "^~^~^ RESCUE ROUND ent=%d '%s' from %.0f %.0f %.0f over %.0f %.0f %.0f to %.0f %.0f %.0f\n", entnum,
                targetname.c_str(), origin[0], origin[1], origin[2], vSpot[0], vSpot[1], vSpot[2], vDest[0], vDest[1], vDest[2]
            );
        }
        return true;
    }

    if (!r.heldSince || level.inttime - r.heldLast > 2000) {
        r.heldSince = level.inttime;
    }
    r.heldLast = level.inttime;
    r.nextTry  = level.inttime + 500;

    bBeach = !Q_stricmp(level.mapname.c_str(), "m3l1a");
    limit  = 4000;
    if (!bBeach && level.inttime - r.heldSince >= limit && CoopSeenByPlayer()) {
        limit = 12000;
    }
    if (!bBeach && level.inttime - r.heldSince >= limit && CoopRescueNear(vDest, 64, vSpot)) {
        gi.Printf(
            "^~^~^ RESCUE THROUGH ent=%d '%s' from %.0f %.0f %.0f to %.0f %.0f %.0f after %d ms\n", entnum, targetname.c_str(),
            origin[0], origin[1], origin[2], vSpot[0], vSpot[1], vSpot[2], level.inttime - r.heldSince
        );
        r.heldSince = 0;
        return true;
    }

    // every try with the test aid on, else once in 10 s for each man
    if (!r.printLast || level.inttime - r.printLast >= 10000 || gi.Cvar_Get("coop_actorSolidDebug", "0", 0)->integer) {
        // what stands in the straight way?
        const Vector vUp = Vector(0, 0, 19); // COOP_RESCUE_LIFT
        trace_t      tr  = G_Trace(
            origin + vUp, mins, Vector(maxs[0], maxs[1], maxs[2] - 19), vDest + vUp, this, CoopRescueMask(), true,
            "CoopRescueHold"
        );
        gentity_t *e = tr.entityNum < ENTITYNUM_WORLD ? &g_entities[tr.entityNum] : NULL;

        r.printLast = level.inttime;
        Com_Printf(
            "^~^~^ RESCUE HOLD ent=%d '%s' at %.0f %.0f %.0f: no free way to %.0f %.0f %.0f, stopped at %.0f %.0f %.0f by %s %s\n",
            entnum, targetname.c_str(), origin[0], origin[1], origin[2], vDest[0], vDest[1], vDest[2], tr.endpos[0],
            tr.endpos[1], tr.endpos[2], e && e->entity ? e->entity->getClassname() : (tr.fraction < 1 ? "world" : "nothing"),
            e && e->entity ? e->entity->model.c_str() : ""
        );
    }

    return false;
}

/*
===============
Actor::CoopRescueWait

Called for each step of the move. True = he does not take it.
===============
*/
bool Actor::CoopRescueWait(const Vector& vTo)
{
    coopRescue_t& r = CoopRescueState(this);
    Sentient     *who;
    Vector        vFree;
    int           waited;

    if (!CoopRescueOn()) {
        return false;
    }

    who = CoopRescueInWay(origin, vTo);
    if (!who) {
        return false;
    }
    if (((who->entnum == r.pass && level.inttime < r.passUntil)
         || (who->IsSubclassOfPlayer() && who->m_Team == m_Team && CoopPassOpen(who->entnum)))
        && !CoopBoxesMeet(this, Vector(m_NoClipDest), who)) {
        if (r.passUntil < level.inttime + 250) {
            r.passUntil = level.inttime + 250; // his pace, Think_NoClip
        }
        return false; // changes places with him; the end of the way is clear of him
    }

    if (!r.waitSince || level.inttime - r.waitLast > 500) {
        r.waitSince = level.inttime;
    }
    r.waitLast = level.inttime;
    waited     = level.inttime - r.waitSince;

    VectorClear(velocity);

    if (waited < 1000) {
        return true;
    }

    if (CoopRescueFits(origin) && !CoopRescueBodyAt(origin, -1.0f)) {
        // there is room where he is: out of the move, on his own feet, and again a little later
        if (!who->IsSubclassOfPlayer()) {
            r.gaveWay     = level.inttime - r.gaveWayLast < 5000 ? r.gaveWay + 1 : 1;
            r.gaveWayLast = level.inttime;
        } else if (who->m_Team == m_Team) {
            r.gavePlayer     = r.pass == who->entnum && level.inttime - r.gavePlayerLast < 5000 ? r.gavePlayer + 1 : 1;
            r.gavePlayerLast = level.inttime;
            r.pass           = who->entnum;
        }
        r.waitSince = 0;
        r.nextTry   = level.inttime + 500;
        Com_Printf("(entnum %d, radnum %d) failsafe waits for entnum %d\n", entnum, radnum, who->entnum);
        EndCurrentThinkState();
        return true;
    }

    // he stands in something here: to the nearest free spot instead
    if (CoopRescueNear(origin, 96, vFree)) {
        VectorCopy(vFree, m_NoClipDest);
    }
    r.waitSince = 0;

    return true;
}

void Actor::InitNoClip(GlobalFuncs_t *func)
{
    func->ThinkState = &Actor::Think_NoClip;
    func->IsState    = &Actor::IsIdleState;
}

void Actor::Think_NoClip(void)
{
    float  frame_dist;
    vec3_t frame_offset;
    float  total_dist;
    vec3_t total_offset;
    Vector newOrigin;
    bool   done = false;

    m_pszDebugState = "";

    ContinueAnimationAllowNoPath();

    CheckUnregister();
    UpdateAngles();
    UpdateAnim();

    VectorSubtract(m_NoClipDest, origin, total_offset);
    total_dist = VectorNormalize2(total_offset, frame_offset);
    frame_dist = VectorLength(frame_delta);

    if (frame_dist > m_maxspeed * level.frametime) {
        frame_dist = m_maxspeed * level.frametime;
    }

    // HZM [bug-14044] the pace comes from his animation; a man who has been waiting stands in an idle one (1 u/s) and would
    // stay inside the player he changes places with: at least a walk
    if (CoopRescueOn() && CoopRescueState(this).passUntil > level.inttime && frame_dist < 120 * level.frametime) {
        frame_dist = 120 * level.frametime;
    }

    if (frame_dist < total_dist) {
        VectorScale(frame_offset, frame_dist, frame_offset);
        VectorAdd(origin, frame_offset, newOrigin);
    } else {
        VectorCopy(m_NoClipDest, newOrigin);
        done = true;
    }

    if (CoopRescueWait(newOrigin)) {
        UpdateBoneControllers();
        return;
    }

    SafeSetOrigin(newOrigin);

    velocity[0] = frame_offset[0] / level.frametime;
    velocity[1] = frame_offset[1] / level.frametime;
    velocity[2] = frame_offset[2] / level.frametime;

    if (VectorLengthSquared(velocity) < 1) {
        VectorClear(velocity);
        done = true;
    }
    groundentity = NULL;

    if (done) {
        Com_Printf("(entnum %d, radnum %d) failsafe finished\n", entnum, radnum);
        EndCurrentThinkState();
    }

    UpdateBoneControllers();
    UpdateFootsteps();
}
