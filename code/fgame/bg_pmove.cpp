/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.
Copyright (C) 2024 the OpenMoHAA team

This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Quake III Arena source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Quake III Arena source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/
//
// bg_pmove.c -- both games player movement code
// takes a playerstate and a usercmd as input and returns a modifed playerstate

#include "../qcommon/q_shared.h"
#include "bg_public.h"
#include "bg_local.h"

pmove_t *pm;
pml_t    pml;

// movement parameters
float pm_stopspeed = 50.0f;
float pm_duckScale = 0.25f;
float pm_swimScale = 1.0f;
float pm_wadeScale = 0.70f;

// HZM coop [user 2026-08-21] MOVEMENT MOMENTUM. "momentum and acceleration to movement would make
// it feel less like a moving camera."
//
// At the stock 8.0/6.0 a player reaches full speed in roughly 130ms and stops in about the same,
// which is what makes the view read as a camera being dragged rather than a body being moved. These
// are deliberately CONSTANTS and not cvars: bg_pmove is shared code compiled into BOTH cgame.dll
// and game.dll, and pmove must produce bit-identical results on the client predictor and the
// server or every step mispredicts. A cvar could differ between the two; a constant cannot, as long
// as the two DLLs ship together - which build.ps1 enforces.
//
// 5.5/4.5 puts the ramp near 190ms each way. That is a real GAMEPLAY change - peeking, strafing and
// dodging all carry more inertia - so it is the one item in this batch to A/B deliberately rather
// than to judge on feel alone. Stock values are 8.0 and 6.0 if it needs reverting.
float pm_accelerate      = 5.5f;
float pm_airaccelerate   = 1.0f;
float pm_wateraccelerate = 8.0f;

float pm_friction         = 4.5f; // HZM coop [2026-08-21] was 6.0 - see pm_accelerate above
float pm_waterfriction    = 2.0f;
float pm_slipperyfriction = 0.25f;
float pm_strafespeed      = 0.85f;
float pm_backspeed        = 0.72f;  // [coop directional] was 0.80 - see PM_CmdScale
float pm_flightfriction   = 3.0f;
float PM_NOCLIPfriction   = 5.0f;

const vec3_t MINS = {-15, -15, 0};
const vec3_t MAXS = {15, 15, 94};

int c_pmove = 0;

/*
===============
PM_AddEvent

===============
*/
void PM_AddEvent(int newEvent) {}

/*
===============
PM_AddTouchEnt
===============
*/
void PM_AddTouchEnt(int entityNum)
{
    int i;

    if (entityNum == ENTITYNUM_WORLD) {
        return;
    }

    if (pm->numtouch == MAXTOUCH) {
        return;
    }

    // see if it is already added
    for (i = 0; i < pm->numtouch; i++) {
        if (pm->touchents[i] == entityNum) {
            return;
        }
    }

    // add it
    pm->touchents[pm->numtouch] = entityNum;
    pm->numtouch++;
}

/*
===================
PM_StartTorsoAnim
===================
*/
static void PM_StartTorsoAnim(int anim) {}

static void PM_StartLegsAnim(int anim) {}

static void PM_ContinueLegsAnim(int anim) {}

static void PM_ContinueTorsoAnim(int anim) {}

static void PM_ForceLegsAnim(int anim) {}

/*
==================
PM_ClipVelocity

Slide off of the impacting surface
==================
*/
void PM_ClipVelocity(vec3_t in, vec3_t normal, vec3_t out, float overbounce)
{
    float backoff;
    float dir_z;
    float normal2[3];

    if (normal[2] >= MIN_WALK_NORMAL) {
        // Fixed in OPM
        //  VectorNormalize has a minimum length,
        //  so avoid returning a NaN velocity
        //if (in[0] == 0.0f && in[1] == 0.0f) {
        if (VectorLength2DSquared(in) < 0.005) {
            VectorClear(out);
            return;
        }

        normal2[0] = in[0] * DotProduct2D(in, normal);
        normal2[1] = in[1] * DotProduct2D(in, normal);
        normal2[2] = normal[2] * DotProduct2D(in, in);

        VectorNormalize(normal2);

        dir_z = -normal2[2];
        assert(dir_z < fEpsilon() || dir_z > fEpsilon());

        out[0] = in[0];
        out[1] = in[1];
        out[2] = DotProduct2D(in, normal2) / dir_z;
    } else {
        backoff = DotProduct(in, normal);

        if (backoff < 0) {
            backoff *= overbounce;
        } else {
            backoff /= overbounce;
        }

        out[0] = in[0] - normal[0] * backoff;
        out[1] = in[1] - normal[1] * backoff;
        out[2] = in[2] - normal[2] * backoff;
    }
}

/*
==================
PM_Friction

Handles both ground friction and water friction
==================
*/
static void PM_Friction(void)
{
    vec3_t vec;
    float *vel;
    float  speed, newspeed, control;
    float  drop;

    vel = pm->ps->velocity;

    VectorCopy(vel, vec);
    if (pml.walking) {
        // ignore slope movement
        vec[2] = 0;
    }

    speed = VectorLength(vec);
    if (speed < 1) {
        // allow sinking underwater
        vel[0] = 0;
        vel[1] = 0;
        // HZM coop [2026-11-23] slope grip (PM_WalkMove): stopped on walkable, non-slick ground means
        // stopped - a leftover vz would be clipped back into a downhill drift on the next frame
        if (pml.walking && pml.groundTrace.plane.normal[2] >= MIN_WALK_NORMAL
            && !(pml.groundTrace.surfaceFlags & SURF_SLICK)) {
            vel[2] = 0;
        }

        return;
    }

    drop = 0;

    if (pml.walking) {
        // HZM coop [user 2026-08-25] THE FRICTION FLOOR MUST SCALE WITH THE STANCE.
        //
        // pm_stopspeed is a FLAT 50 no matter how slowly you are trying to move, and PM_Accelerate only
        // pushes by (pm_accelerate * wishspeed). So movement is possible at all only when
        //     5.5 * wishspeed  >  50 * 4.5   =>  wishspeed > ~41
        // Crawl speed was 45. That is 1.09x the threshold: net acceleration ~22 against 225 of drag, so
        // a prone player took SECONDS to reach walking pace and any extra loss - a few degrees of slope,
        // gravity - tipped it under and stopped them dead. Measured: at ps.speed 45 velocity sat at 1-5
        // while nrmZ was 0.97-1.00 (essentially flat) and walking stayed 1; at 172 velocity matched the
        // cap exactly. It read as a terrain bug and was never terrain.
        //
        // Scaling the floor with the cap fixes slow stances without touching anything else: the floor
        // only drops below 50 once ps.speed falls under ~83, so standing (287) and crouching (~107) are
        // bit-for-bit unchanged, and prone gets a 27 floor against its 45 cap - a real 2x margin.
        {
            float floorSpeed = (float)pm->ps->speed * 0.6f;
            if (floorSpeed > pm_stopspeed || floorSpeed <= 0.0f) {
                floorSpeed = pm_stopspeed;
            }
            control = (speed < floorSpeed) ? floorSpeed : speed;
        }

        // if getting knocked back, no friction
        if (pml.groundTrace.surfaceFlags & SURF_SLICK) {
            drop += control * pm_slipperyfriction * pml.frametime;
        } else {
            drop += control * pm_friction * pml.frametime;
        }
    }

    // apply water friction even if just wading
    if (pm->waterlevel) {
        if (pm->watertype & CONTENTS_SLIME) {
            drop += speed * pm_waterfriction * 5 * pm->waterlevel * pml.frametime;
        } else {
            drop += speed * pm_waterfriction * pm->waterlevel * pml.frametime;
        }
    }

    // scale the velocity
    newspeed = speed - drop;
    if (newspeed < 0) {
        newspeed = 0;
    }

    newspeed /= speed;

    vel[0] = vel[0] * newspeed;
    vel[1] = vel[1] * newspeed;
    vel[2] = vel[2] * newspeed;
}

/*
==============
PM_Accelerate

Handles user intended acceleration
==============
*/
static void PM_Accelerate(vec3_t wishdir, float wishspeed, float accel)
{
    vec3_t wishVelocity;
    vec3_t pushDir;
    float  pushLen;
    float  canPush;

    VectorScale(wishdir, wishspeed, wishVelocity);
    VectorSubtract(wishVelocity, pm->ps->velocity, pushDir);
    pushLen = VectorNormalize(pushDir);

    canPush = accel * pml.frametime * wishspeed;
    if (canPush > pushLen) {
        canPush = pushLen;
    }

    VectorMA(pm->ps->velocity, canPush, pushDir, pm->ps->velocity);
}

/*
============
PM_CmdScale

Returns the scale factor to apply to cmd movements
This allows the clients to use axial -127 to 127 values for all directions
without getting a sqrt(2) distortion in speed.
============
*/
static float PM_CmdScale(usercmd_t *cmd)
{
    float max;   // [coop directional] was int - the blended limit is fractional, and truncating it
                 // toward zero cost up to 0.8% of speed on every direction that is not straight forward
    float total;
    float scale;
    float fmove, smove;

    PM_GetMove(&fmove, &smove);

    // [coop directional] The vanilla magnitude was max(|fmove|, |smove|, |upmove|) taken AFTER
    // PM_GetMove had already scaled each axis by pm_backspeed / pm_strafespeed. Because a max only
    // ever reports one axis, the penalty on the OTHER axis was discarded whenever both were held:
    // W+D ran at a full 1.00 with the strafe penalty gone, and - the actual defect - S+D ran at 0.85,
    // making a diagonal backpedal FASTER than a straight one. The directional limits existed but were
    // escapable by holding a second key, which is precisely what a player does while fighting.
    //
    // Instead: take the magnitude from the raw stick/key deflection, then apply ONE multiplier blended
    // across the direction actually being asked for, weighted L1 so the weights sum to 1. Pure inputs
    // reproduce vanilla exactly (1.00 / 0.72 / 0.85); a diagonal now interpolates between its two
    // limits rather than inheriting the kinder one. The magnitude still comes from a max rather than a
    // length, so the classic sqrt(2) diagonal speed-up stays fixed - that is what this max was FOR,
    // and it is kept.
    //
    // Weight is deliberately NOT reintroduced here. It already multiplies ps->speed upstream, so it
    // rides through this term proportionally; a second factor would double-dip and quietly make heavy
    // weapons twice as slow as the tuned table says.
    {
        float fRawF = pm->cmd.forwardmove;
        float fRawS = pm->cmd.rightmove;
        float fL1   = fabs(fRawF) + fabs(fRawS);
        float fMag, fDir;

        if (fL1 < 1.0f) {
            // no horizontal input at all - fall back to the vertical axis exactly as vanilla did, so
            // crouch/jump-only frames keep their existing scale
            max = fabs(cmd->upmove);
            if (max < 0.5f) {
                return 0;
            }
        } else {
            fMag = fabs(fRawF);
            if (fabs(fRawS) > fMag) {
                fMag = fabs(fRawS);
            }
            fDir = (fabs(fRawF) / fL1) * ((fRawF < 0) ? pm_backspeed : 1.0f)
                 + (fabs(fRawS) / fL1) * pm_strafespeed;
            max = fMag * fDir;
            if (max < 0.5f) {
                return 0;
            }
        }
    }

    total = sqrt((float)(fmove * fmove + smove * smove + cmd->upmove * cmd->upmove));
    scale = (float)pm->ps->speed * max / (127.0f * total);

    return scale;
}

//============================================================================

/*
=============
PM_CheckTerminalVelocity
=============
*/
#define TERMINAL_VELOCITY 1200

void PM_CheckTerminalVelocity(void)
{
    float oldspeed;
    float speed;

    //
    // how fast were we falling
    //
    oldspeed = -pml.previous_velocity[2];

    //
    // how fast are we falling
    //
    speed = -pm->ps->velocity[2];

    if (speed <= 0) {
        return;
    }

    if ((oldspeed <= TERMINAL_VELOCITY) && (speed > TERMINAL_VELOCITY)) {
        pm->pmoveEvent = EV_TERMINAL_VELOCITY;
    }
}

/*
{
	int			i;
	vec3_t		wishvel;
	float		fmove, smove;
	vec3_t		wishdir;
	float		wishspeed;
	float		scale;
	usercmd_t	cmd;

	PM_Friction();

	fmove = pm->cmd.forwardmove;
	smove = pm->cmd.rightmove;

	cmd = pm->cmd;
	scale = PM_CmdScale( &cmd );

	// set the movementDir so clients can rotate the legs for strafing
	PM_SetMovementDir();

	// project moves down to flat plane
	pml.forward[ 2 ] = 0;
	pml.right[ 2 ] = 0;
	VectorNormalize( pml.forward );
	VectorNormalize( pml.right );

	for( i = 0; i < 2; i++ ) {
		wishvel[ i ] = pml.forward[ i ] * fmove + pml.right[ i ] * smove;
	}
	wishvel[ 2 ] = 0;

	VectorCopy( wishvel, wishdir );
	wishspeed = VectorNormalize( wishdir );
	wishspeed *= scale;

	// not on ground, so little effect on velocity
	PM_Accelerate( wishdir, wishspeed, pm_airaccelerate );

	// we may have a ground plane that is very steep, even
	// though we don't have a groundentity
	// slide along the steep plane
	if( pml.groundPlane ) {
		PM_ClipVelocity( pm->ps->velocity, pml.groundTrace.plane.normal,
			pm->ps->velocity, OVERCLIP );
	}

	PM_StepSlideMove( qtrue );
}
*/

/*
===================
PM_GetMove

===================
*/
void PM_GetMove(float *pfForward, float *pfRight)
{
    *pfForward = pm->cmd.forwardmove;
    if (*pfForward < 0) {
        *pfForward *= pm_backspeed;
    }
    *pfRight = pm->cmd.rightmove * pm_strafespeed;
}

/*
===================
PM_AirMove

===================
*/
static void PM_AirMove(void)
{
    vec3_t    wishvel;
    float     fmove;
    float     smove;
    vec3_t    wishdir;
    float     wishspeed;
    float     scale;
    usercmd_t cmd;

    PM_GetMove(&fmove, &smove);

    pm->ps->pm_time = 0;

    cmd   = pm->cmd;
    scale = PM_CmdScale(&cmd);

    wishvel[0] = pml.flat_forward[0] * fmove - pml.flat_left[0] * smove;
    wishvel[1] = pml.flat_forward[1] * fmove - pml.flat_left[1] * smove;
    wishvel[2] = 0;

    VectorCopy(wishvel, wishdir);
    wishspeed = VectorNormalize(wishdir);
    wishspeed *= scale;

    // not on ground, so little effect on velocity
    PM_Accelerate(wishdir, wishspeed, pm_airaccelerate);

    // we may have a ground plane that is very steep, even
    // though we don't have a groundentity
    // slide along the steep plane
    if (pml.groundPlane) {
        PM_ClipVelocity(pm->ps->velocity, pml.groundTrace.plane.normal, pm->ps->velocity, OVERCLIP);
    }

    PM_StepSlideMove(qtrue);

    PM_CheckTerminalVelocity();
}

static vec3_t min3x3             = {-8, 0, 0};
static vec3_t max3x3             = {4, 4, 8};
static vec3_t base_rightfoot_pos = {-5.25301f, -3.10885f, 0};
static vec3_t base_leftfoot_pos  = {-0.123711f, 10.4893f, 0};

qboolean PM_FeetOnGround(vec3_t pos)
{
    vec3_t  start;
    vec3_t  end;
    trace_t trace;

    VectorCopy(pos, start);
    VectorCopy(pos, end);
    end[2] -= 16.01f;

    pm->trace(&trace, start, min3x3, max3x3, end, pm->ps->clientNum, pm->tracemask, true, false);

    return trace.fraction != 1.0f;
}

qboolean PM_FindBestFallPos(vec3_t pos, vec3_t bestdir)
{
    trace_t  trace;
    vec3_t   ang;
    vec3_t   dir;
    vec3_t   start;
    vec3_t   end;
    vec3_t   move;
    int      i;
    qboolean set;
    float    radius;

    VectorClear(bestdir);

    set = qfalse;

    radius = pm->maxs[0] - pm->mins[0] + 1.0f;

    VectorCopy(pos, start);
    start[2] -= 16.1f;

    VectorSet(ang, 0, pm->ps->viewangles[1], 0);
    for (i = 0; i < 16; i++, ang[1] += 22.5f) {
        AngleVectorsLeft(ang, dir, NULL, NULL);
        VectorMA(pos, radius, dir, move);

        pm->trace(&trace, pos, pm->mins, pm->maxs, move, pm->ps->clientNum, pm->tracemask, qtrue, qfalse);

        VectorCopy(trace.endpos, end);
        end[2] = start[2];

        pm->trace(&trace, trace.endpos, pm->mins, pm->maxs, end, pm->ps->clientNum, pm->tracemask, qtrue, qfalse);
        if (trace.fraction == 1.0f) {
            VectorCopy(trace.endpos, end);
            pm->trace(&trace, end, pm->mins, pm->maxs, start, pm->ps->clientNum, pm->tracemask, qtrue, qfalse);

            if (trace.fraction < 1.0f) {
                VectorAdd(bestdir, trace.plane.normal, bestdir);
                set = qtrue;
            }
        }
    }

    if (!set || !VectorNormalize(bestdir)) {
        return qfalse;
    }

    return qtrue;
}

void PM_CheckFeet(vec3_t vWishdir)
{
    vec3_t  temp;
    trace_t trace;

    if (pm->stepped) {
        pm->ps->feetfalling = 0;
        return;
    }

    if (!pm->ps->walking) {
        return;
    }

    VectorMA(pm->ps->origin, 0.2f, pm->ps->velocity, temp);
    temp[2] = pm->ps->origin[2] + 2;
    if (PM_FeetOnGround(pm->ps->origin) || PM_FeetOnGround(temp)) {
        pm->ps->feetfalling = 0;
        return;
    }

    if (pm->ps->feetfalling > 0) {
        pm->ps->feetfalling--;
    }

    if (!pm->ps->feetfalling) {
        if (!PM_FindBestFallPos(pm->ps->origin, pm->ps->falldir)) {
            return;
        }

        pm->ps->feetfalling = 5;
    }

    VectorMA(pm->ps->origin, 15.0f * pml.frametime, pm->ps->falldir, temp);

    pm->trace(&trace, pm->ps->origin, pm->mins, pm->maxs, temp, pm->ps->clientNum, pm->tracemask, qtrue, qfalse);
    if (trace.fraction == 0) {
        pm->ps->feetfalling = 0;
        return;
    }

    if ((vWishdir[0] == 0.0f && vWishdir[1] == 0.0f) || DotProduct(vWishdir, pm->ps->falldir) > 0.0f) {
        pm->ps->walking = qfalse;
        VectorCopy(trace.endpos, pm->ps->origin);
    }
}

/*
===================
PM_WalkMove

===================
*/
static void PM_WalkMove(void)
{
    int       i;
    vec3_t    wishvel;
    float     fmove, smove;
    vec3_t    wishdir;
    float     wishspeed;
    float     scale;
    usercmd_t cmd;
    float     accelerate;

    PM_Friction();

    PM_GetMove(&fmove, &smove);

    cmd   = pm->cmd;
    scale = PM_CmdScale(&cmd);

    if ((pm->cmd.buttons & BUTTON_RUN) && fmove && !smove) {
        pm->ps->pm_time += pml.msec;
    } else {
        pm->ps->pm_time = 0;
    }

    // project the forward and right directions onto the ground plane
    PM_ClipVelocity(pml.flat_forward, pml.groundTrace.plane.normal, pml.flat_forward, OVERCLIP);
    PM_ClipVelocity(pml.flat_left, pml.groundTrace.plane.normal, pml.flat_left, OVERCLIP);
    //
    VectorNormalize(pml.flat_forward);
    VectorNormalize(pml.flat_left);

    for (i = 0; i < 3; i++) {
        wishvel[i] = pml.flat_forward[i] * fmove - pml.flat_left[i] * smove;
    }

    VectorCopy(wishvel, wishdir);
    wishspeed = VectorNormalize(wishdir);
    wishspeed *= scale;

    // clamp the speed lower if wading or walking on the bottom
    if (pm->waterlevel) {
        float waterScale;

        if (pm->waterlevel == 1.0f) {
            waterScale = 0.80f;
        } else {
            waterScale = 0.5f;
        }

        if (wishspeed > pm->ps->speed * waterScale) {
            wishspeed = pm->ps->speed * waterScale;
        }
    }

    if (pml.groundTrace.surfaceFlags & SURF_SLICK) {
        accelerate = pm_airaccelerate;
    } else {
        accelerate = pm_accelerate;
    }

    // HZM coop [user 2026-11-23] SLOPE GRIP. "Our weight system makes you slide down hills ... and makes
    // it harder to move up hills, as well as prone or crouch up them."
    //
    // Gravity ran INSIDE the walk: PM_StepSlideMove(qtrue) subtracts g*dt from vz every frame and clips
    // it onto the ground plane, which turns it into a downhill push of g*nz*sqrt(1-nz^2) - up to
    // 400 u/s^2 on a walkable slope. Ground friction is the only thing holding a player against it, and
    // the momentum tuning (pm_friction 6.0 -> 4.5, see pm_accelerate) cut that to 225 u/s^2 standing
    // (stop-speed floor 50) and ~120 prone (bug-2103's floor 27). So once moving on anything past
    // ~18 deg (nz < 0.95) - ~9 deg prone - nothing could stop you and you slid, and the same push
    // came straight off the uphill speed: 5.5*wishspeed of acceleration minus friction minus gravity
    // left a crawl with no way up a medium hill (bug-2900's crouched bot climbed at 1-9 u/s).
    //
    // On walkable, non-slick ground the walk is now gravity-free - Quake 3's own PM_WalkMove recipe,
    // and the one cover v3 already uses (PM_CoopCoverMove, "standing still in cover on a slope crept
    // ~12 u/s downhill"). The velocity is clipped to the plane, so walking still follows the slope,
    // and PmoveSingle's step-down snap keeps the feet on crests and stairs. Gravity returns the frame
    // GroundTrace loses the ground (a ledge, a jump), and steep (nz < 0.7) and slick ground keep the
    // stock slide exactly. Flat ground moves identically: there the clip removed the whole of g*dt
    // anyway (only the -g*dt left in ps.velocity[2] after the move is gone).
    //
    // Climbing keeps a small, explicit grade cost instead of the gravity tax: up to 10% of the stance's
    // speed straight up the steepest walkable grade, scaled by how far up the fall line you head and by
    // the grade, so a hill still reads as a hill without wading. Shared bg code, deterministic.
    {
        const float *n     = pml.groundTrace.plane.normal;
        qboolean     bGrip = !(pml.groundTrace.surfaceFlags & SURF_SLICK) && n[2] >= MIN_WALK_NORMAL;

        if (bGrip && n[2] < 0.999f && wishspeed > 0.0f) {
            float fH = sqrt(n[0] * n[0] + n[1] * n[1]);
            // uphill = against the horizontal normal; wishdir already lies in the ground plane
            float fUp    = -(wishdir[0] * n[0] + wishdir[1] * n[1]) / fH;
            float fGrade = (1.0f - n[2]) / (1.0f - MIN_WALK_NORMAL);

            if (fUp > 0.0f) {
                if (fUp > 1.0f) {
                    fUp = 1.0f;
                }
                if (fGrade > 1.0f) {
                    fGrade = 1.0f;
                }
                wishspeed *= 1.0f - 0.10f * fUp * fGrade;
            }
        }

        PM_Accelerate(wishdir, wishspeed, accelerate);

        if (pml.groundTrace.surfaceFlags & SURF_SLICK) {
            pm->ps->velocity[2] -= pm->ps->gravity * pml.frametime;
        }

        // slide along the ground plane
        PM_ClipVelocity(pm->ps->velocity, pml.groundTrace.plane.normal, pm->ps->velocity, OVERCLIP);

        // don't do anything if standing still
        if (pm->ps->velocity[0] || pm->ps->velocity[1]) {
            PM_StepSlideMove(bGrip ? qfalse : qtrue);
        } else if (bGrip) {
            // at rest on good ground: no leftover along-plane vz for the next frame's clip to turn back
            // into a downhill creep
            pm->ps->velocity[2] = 0;
        }
    }

    PM_CheckFeet(wishdir);
}

/*
==============
PM_DeadMove
==============
*/
static void PM_DeadMove(void)
{
    float forward;

    if (!pml.walking) {
        return;
    }

    // extra friction

    forward = VectorLength(pm->ps->velocity);
    forward -= 20;
    if (forward <= 0) {
        VectorClear(pm->ps->velocity);
    } else {
        VectorNormalize(pm->ps->velocity);
        VectorScale(pm->ps->velocity, forward, pm->ps->velocity);
    }
}

/*
===============
PM_NoclipMove
===============
*/
static void PM_NoclipMove(void)
{
    float  speed;
    float  drop;
    float  friction;
    float  control;
    float  newspeed;
    int    i;
    vec3_t wishvel;
    float  fmove;
    float  smove;
    vec3_t wishdir;
    float  wishspeed;
    float  scale;

    pm->ps->viewheight      = DEFAULT_VIEWHEIGHT;
    pm->ps->groundEntityNum = ENTITYNUM_NONE;

    // friction

    speed = VectorLength(pm->ps->velocity);
    if (speed < 1) {
        VectorCopy(vec3_origin, pm->ps->velocity);
    } else {
        drop = 0;

        // extra friction
        friction = pm_friction * 1.5;

        control = speed < pm_stopspeed ? pm_stopspeed : speed;
        drop += control * friction * pml.frametime;

        // scale the velocity
        newspeed = speed - drop;
        if (newspeed < 0) {
            newspeed = 0;
        }
        newspeed /= speed;

        VectorScale(pm->ps->velocity, newspeed, pm->ps->velocity);
    }

    // accelerate
    // allow the player to move twice as fast in noclip
    scale = PM_CmdScale(&pm->cmd) * 2;

    PM_GetMove(&fmove, &smove);

    pm->ps->pm_time = 0;

    for (i = 0; i < 3; i++) {
        wishvel[i] = pml.flat_forward[i] * fmove - pml.flat_left[i] * smove;
    }

    wishvel[2] += pm->cmd.upmove;

    VectorCopy(wishvel, wishdir);
    wishspeed = VectorNormalize(wishdir);
    wishspeed *= scale;

    PM_Accelerate(wishdir, wishspeed, pm_accelerate);

    // move
    VectorMA(pm->ps->origin, pml.frametime, pm->ps->velocity, pm->ps->origin);

    // Added in 2.0
    //  If the player is out of bounds in noclip mode,
    //  teleport it back to the (0,0,0) coordinates
    for (i = 0; i < 3; i++) {
        if (fabs(pm->ps->origin[i]) >= MAX_MAP_BOUNDS - 512) {
            VectorClear(pm->ps->origin);
            break;
        }
    }
}

//============================================================================

/*
=================
PM_CrashLand

Check for hard landings that generate sound events
=================
*/
static void PM_CrashLand(void)
{
    float delta;
    float dist;
    float vel;
    float acc;
    float t;
    float a, b, c, den;

    // calculate the exact velocity on landing
    dist = pm->ps->origin[2] - pml.previous_origin[2];
    vel  = pml.previous_velocity[2];
    acc  = -pm->ps->gravity;

    a = acc / 2;
    b = vel;
    c = -dist;

    den = b * b - 4 * a * c;
    if (den < 0) {
        return;
    }

    //t = ( -b - sqrt( den ) ) / ( 2 * a );
    t = sqrt(den) + vel;

    //delta = vel + t * acc;
    delta = vel - t;
    delta = delta * delta * 0.0001;

    // reduce falling damage if there is standing water
    if (pm->waterlevel == 2) {
        delta *= 0.25f;
    }

    if (pm->waterlevel == 1) {
        delta *= 0.5f;
    }

    if (delta < 1) {
        return;
    }

    // SURF_NODAMAGE is used for bounce pads where you don't ever
    // want to take damage or play a crunch sound
    if (!(pml.groundTrace.surfaceFlags & SURF_NODAMAGE)) {
        if (delta > 100) {
            pm->pmoveEvent = EV_FALL_FATAL;
        } else if (delta > 80) {
            pm->pmoveEvent = EV_FALL_FAR;
        } else if (delta > 40) {
            pm->pmoveEvent = EV_FALL_MEDIUM;
        } else if (delta > 20) {
            pm->pmoveEvent = EV_FALL_SHORT;
        }
    }
}

/*
=============
PM_CheckStuck
=============
*/
/*
void PM_CheckStuck(void) {
	trace_t trace;

	pm->trace (&trace, pm->ps->origin, pm->mins, pm->maxs, pm->ps->origin, pm->ps->clientNum, pm->tracemask);
	if (trace.allsolid) {
		//int shit = qtrue;
	}
}
*/

/*
=============
PM_CorrectAllSolid
=============
*/
static int PM_CorrectAllSolid(trace_t *trace)
{
    int    i, j, k;
    vec3_t point;

    if (pm->debugLevel) {
        Com_Printf("%i:allsolid\n", c_pmove);
    }

    // jitter around
    for (i = -1; i <= 1; i++) {
        for (j = -1; j <= 1; j++) {
            for (k = -1; k <= 1; k++) {
                VectorCopy(pm->ps->origin, point);
                point[0] += (float)i;
                point[1] += (float)j;
                point[2] += (float)k;
                pm->trace(trace, point, pm->mins, pm->maxs, point, pm->ps->clientNum, pm->tracemask, qtrue, false);
                if (!trace->allsolid && !trace->startsolid) {
                    point[0] = pm->ps->origin[0];
                    point[1] = pm->ps->origin[1];
                    point[2] = pm->ps->origin[2] - 0.25;

                    pm->trace(
                        trace, pm->ps->origin, pm->mins, pm->maxs, point, pm->ps->clientNum, pm->tracemask, qtrue, false
                    );
                    pml.groundTrace     = *trace;
                    pm->ps->groundTrace = *trace;
                    return qtrue;
                }
            }
        }
    }

    //pm->ps->groundEntityNum = ENTITYNUM_NONE;
    //pml.groundPlane = qfalse;
    //pml.walking = qfalse;

    return qfalse;
}

/*
=============
PM_GroundTrace
=============
*/
static void PM_GroundTrace(void)
{
    // HZM coop diagnostic - published every ground trace, read by the CRAWL probe
    pm->coopDbgGroundNormalZ = pml.groundTrace.plane.normal[2];
    vec3_t  point;
    trace_t trace;

    point[0] = pm->ps->origin[0];
    point[1] = pm->ps->origin[1];
    point[2] = pm->ps->origin[2] - 0.25f;

    pm->trace(&trace, pm->ps->origin, pm->mins, pm->maxs, point, pm->ps->clientNum, pm->tracemask, qtrue, qfalse);

    pml.groundTrace     = trace;
    pm->ps->groundTrace = trace;

    // do something corrective if the trace starts in a solid...
    if (trace.allsolid || trace.startsolid) {
        if (!PM_CorrectAllSolid(&trace)) {
            trace.fraction = 1.0f;
        }
    }

    // if the trace didn't hit anything, we are in free fall
    if (trace.fraction == 1.0) {
        pm->ps->groundEntityNum = ENTITYNUM_NONE;
        pml.groundPlane         = qfalse;
        pml.walking             = qfalse;

        pm->ps->walking     = pml.walking;
        pm->ps->groundPlane = pml.groundPlane;
        return;
    }

    // check if getting thrown off the ground
    if (pm->ps->velocity[2] > 0.0f && DotProduct(pm->ps->velocity, trace.plane.normal) > 150.0f) {
        if (pm->debugLevel) {
            Com_Printf("%i:kickoff\n", c_pmove);
        }

        pm->ps->groundEntityNum = ENTITYNUM_NONE;
        pml.groundPlane         = qfalse;
        pml.walking             = qfalse;

        pm->ps->walking     = pml.walking;
        pm->ps->groundPlane = pml.groundPlane;
        return;
    }

    // slopes that are too steep will not be considered onground
    if (trace.plane.normal[2] < MIN_WALK_NORMAL) {
        vec3_t oldvel;
        float  d;

        if (pm->debugLevel) {
            Com_Printf("%i:steep\n", c_pmove);
        }

        VectorCopy(pm->ps->velocity, oldvel);
        VectorSet(pm->ps->velocity, 0, 0, -1.0f / pml.frametime);
        PM_SlideMove(qfalse);

        d = VectorLength(pm->ps->velocity);
        VectorCopy(oldvel, pm->ps->velocity);

        if (d > (0.1f / pml.frametime)) {
            pm->ps->groundEntityNum = ENTITYNUM_NONE;
            pml.groundPlane         = qtrue;
            pml.walking             = qfalse;

            pm->ps->walking     = pml.walking;
            pm->ps->groundPlane = pml.groundPlane;
            return;
        }
    }

    pml.groundPlane = qtrue;
    pml.walking     = qtrue;

    if (pm->ps->groundEntityNum == ENTITYNUM_NONE) {
        // just hit the ground
        if (pm->debugLevel) {
            Com_Printf("%i:Land\n", c_pmove);
        }

        PM_CrashLand();
    }

    pm->ps->groundEntityNum = trace.entityNum;

    PM_AddTouchEnt(trace.entityNum);

    pm->ps->walking     = pml.walking;
    pm->ps->groundPlane = pml.groundPlane;
}

/*
=============
PM_SetWaterLevel	FIXME: avoid this twice?  certainly if not moving
=============
*/
static void PM_SetWaterLevel(void)
{
    vec3_t point;
    int    cont;
    int    sample1;
    int    sample2;

    //
    // get waterlevel, accounting for ducking
    //
    pm->waterlevel = 0;
    pm->watertype  = 0;

    point[0] = pm->ps->origin[0];
    point[1] = pm->ps->origin[1];
    point[2] = pm->ps->origin[2] + MINS_Z + 1;
    cont     = pm->pointcontents(point, pm->ps->clientNum);

    if (cont & MASK_WATER) {
        sample2 = pm->ps->viewheight - MINS_Z;
        sample1 = sample2 / 2;

        pm->watertype  = cont;
        pm->waterlevel = 1;
        point[2]       = pm->ps->origin[2] + MINS_Z + sample1;
        cont           = pm->pointcontents(point, pm->ps->clientNum);
        if (cont & MASK_WATER) {
            pm->waterlevel = 2;
            point[2]       = pm->ps->origin[2] + MINS_Z + sample2;
            cont           = pm->pointcontents(point, pm->ps->clientNum);
            if (cont & MASK_WATER) {
                pm->waterlevel = 3;
            }
        }
    }
}

/*
==============
PM_CheckDuck

Sets mins, maxs, and pm->ps->viewheight
==============
*/
static void PM_CheckDuck(void)
{
    pm->mins[0] = -15.0f;
    pm->mins[1] = -15.0f;

    pm->maxs[0] = 15.0f;
    pm->maxs[1] = 15.0f;

    pm->mins[2] = MINS_Z;

    if (pm->ps->pm_type == PM_DEAD) {
        pm->maxs[2]        = DEAD_MINS_Z;
        pm->ps->viewheight = CROUCH_VIEWHEIGHT;
        return;
    }

    if (pm->protocol >= protocol_e::PROTOCOL_MOHTA_MIN) {
        //
        // Prone was removed in 2.0
        //
        // HZM coop [user 2026-08-24] PRONE RE-ADDED. The comment above is literally true - 2.0 removed
        // prone - and coop runs the 2.0+ protocol (com_target_game 2), so this branch had NO prone case
        // at all. The statemap would set maxs.z 20 / viewheight 16 on entry and PM_CheckDuck reset it to
        // 94 / 82 on the very next pmove frame: "my eyes and gun are standing up, not on ground level".
        // Ordered FIRST because a prone player also carries PMF_DUCKED in some transitions and the duck
        // case would otherwise win and pin him at crouch height.
        if (pm->ps->pm_flags & PMF_VIEW_PRONE) {
            pm->maxs[2]        = 20.0f;
            pm->ps->viewheight = PRONE_VIEWHEIGHT;
        } else if (pm->ps->pm_flags & PMF_DUCKED) {
            pm->maxs[2]        = 54.f;
            pm->ps->viewheight = CROUCH_VIEWHEIGHT;
        } else if (pm->ps->pm_flags & PMF_VIEW_JUMP_START) {
            pm->maxs[2]        = 94.0f;
            pm->ps->viewheight = JUMP_START_VIEWHEIGHT;
        } else {
            pm->maxs[2]        = 94.0f;
            pm->ps->viewheight = DEFAULT_VIEWHEIGHT;
        }
    } else {
        if ((pm->ps->pm_flags & (PMF_DUCKED | PMF_VIEW_PRONE)) == (PMF_DUCKED | PMF_VIEW_PRONE)) {
            pm->maxs[2]        = 54.0f;
            pm->ps->viewheight = CROUCH_VIEWHEIGHT;
        } else if (pm->ps->pm_flags & PMF_DUCKED) {
            pm->maxs[2]        = 60.0f;
            pm->ps->viewheight = CROUCH_VIEWHEIGHT;
        } else if (pm->ps->pm_flags & PMF_VIEW_PRONE) {
            pm->maxs[2]        = 20.0f;
            pm->ps->viewheight = PRONE_VIEWHEIGHT;
        } else if (pm->ps->pm_flags & PMF_VIEW_DUCK_RUN) {
            pm->maxs[2]        = 94.0f;
            pm->mins[2]        = 54.0f;
            pm->ps->viewheight = DEFAULT_VIEWHEIGHT;
        } else if (pm->ps->pm_flags & PMF_VIEW_JUMP_START) {
            pm->maxs[2]        = 94.0f;
            pm->ps->viewheight = JUMP_START_VIEWHEIGHT;
        } else {
            pm->maxs[2]        = 94.0f;
            pm->ps->viewheight = DEFAULT_VIEWHEIGHT;
        }
    }
}

//===================================================================

/*
===============
PM_Footsteps
===============
*/
static void PM_Footsteps(void)
{
    float    bobmove;
    int      old;
    qboolean footstep;

    //
    // calculate speed and cycle to be used for
    // all cyclic walking effects
    //
    pm->xyspeed = sqrt(pm->ps->velocity[0] * pm->ps->velocity[0] + pm->ps->velocity[1] * pm->ps->velocity[1]);

    if (pm->ps->groundEntityNum == ENTITYNUM_NONE) {
        //		if ( pm->ps->powerups[PW_INVULNERABILITY] ) {
        //			PM_ContinueLegsAnim( LEGS_IDLECR );
        //		}
        // airborne leaves position in cycle intact, but doesn't advance
        if (pm->waterlevel > 1) {
            //			PM_ContinueLegsAnim( LEGS_SWIM );
        }
        return;
    }

    // if not trying to move
    if (!pm->cmd.forwardmove && !pm->cmd.rightmove) {
        if (pm->xyspeed < 5) {
            pm->ps->bobCycle = 0; // start at beginning of cycle again
            if (pm->ps->pm_flags & PMF_DUCKED) {
                //				PM_ContinueLegsAnim( LEGS_IDLECR );
            } else {
                //				PM_ContinueLegsAnim( LEGS_IDLE );
            }
        }
        return;
    }

    footstep = qfalse;

    if (!(pm->cmd.buttons & BUTTON_RUN)) {
        bobmove = 0.4f; // faster speeds bob faster

        footstep = qtrue;
    } else {
        bobmove = 0.3f; // walking bobs slow
    }

    // check for footstep / splash sounds
    old              = pm->ps->bobCycle;
    pm->ps->bobCycle = (int)(old + bobmove * pml.msec) & 255;

    // if we just crossed a cycle boundary, play an apropriate footstep event
    if (((old + 64) ^ (pm->ps->bobCycle + 64)) & 128) {
        if (pm->waterlevel == 0) {
            // on ground will only play sounds if running
            if (footstep && !pm->noFootsteps) {
                //				PM_AddEvent( PM_FootstepForSurface() );
            }
        } else if (pm->waterlevel == 1) {
            // splashing
            //			PM_AddEvent( EV_FOOTSPLASH );
        } else if (pm->waterlevel == 2) {
            // wading / swimming at surface
            //			PM_AddEvent( EV_SWIM );
        } else if (pm->waterlevel == 3) {
            // no sound when completely underwater
        }
    }
}

/*
==============
PM_WaterEvents

Generate sound events for entering and leaving water
==============
*/
static void PM_WaterEvents(void)
{
    // FIXME?
    //
    // if just entered a water volume, play a sound
    //
    if (!pml.previous_waterlevel && pm->waterlevel) {
        pm->pmoveEvent = EV_WATER_TOUCH;
    }

    //
    // if just completely exited a water volume, play a sound
    //
    if (pml.previous_waterlevel && !pm->waterlevel) {
        pm->pmoveEvent = EV_WATER_LEAVE;
    }

    //
    // check for head just going under water
    //
    if ((pml.previous_waterlevel != 3) && (pm->waterlevel == 3)) {
        pm->pmoveEvent = EV_WATER_UNDER;
    }

    //
    // check for head just coming out of water
    //
    if ((pml.previous_waterlevel == 3) && (pm->waterlevel != 3)) {
        pm->pmoveEvent = EV_WATER_CLEAR;
    }
}

/*
===============
PM_BeginWeaponChange
===============
*/
static void PM_BeginWeaponChange(int weapon) {}

/*
===============
PM_FinishWeaponChange
===============
*/
static void PM_FinishWeaponChange(void) {}

/*
==============
PM_TorsoAnimation

==============
*/
static void PM_TorsoAnimation(void)
{
    //if ( pm->ps->weaponstate == WEAPON_READY ) {
    //	if ( pm->ps->weapon == WP_GAUNTLET ) {
    //		PM_ContinueTorsoAnim( TORSO_STAND2 );
    //	} else {
    //		PM_ContinueTorsoAnim( TORSO_STAND );
    //	}
    //	return;
    //}
}

/*
==============
PM_Weapon

Generates weapon events and modifes the weapon counter
==============
*/
static void PM_Weapon(void) {}

/*
================
PM_Animate
================
*/

static void PM_Animate(void) {}

/*
================
PM_DropTimers
================
*/
static void PM_DropTimers(void)
{
    pm->ps->pm_flags &= ~PMF_RESPAWNED;
}

/*
================
PM_UpdateViewAngles

This can be used as another entry point when only the viewangles
are being updated isntead of a full move
================
*/
void PM_UpdateViewAngles(playerState_t *ps, const usercmd_t *cmd)
{
    short temp;
    int   i;

    if (ps->pm_flags & PMF_FROZEN) {
        // no view changes at all
        return;
    }

    if (ps->stats[STAT_HEALTH] <= 0) {
        // no view changes at all
        return;
    }

    // circularly clamp the angles with deltas
    for (i = 0; i < 3; i++) {
        temp = cmd->angles[i] + ps->delta_angles[i];
        if (i == PITCH) {
            // don't let the player look up or down more than 90 degrees
            if (temp > 16000) {
                ps->delta_angles[i] = 16000 - cmd->angles[i];
                temp                = 16000;
            } else if (temp < -16000) {
                ps->delta_angles[i] = -16000 - cmd->angles[i];
                temp                = -16000;
            }
        }

        ps->viewangles[i] = SHORT2ANGLE(temp);
    }
}

/*
================
PmoveSingle

================
*/

/*
==================================================================================================
HZM coop [user 2026-11-01] COVER v3 - THE COVER MOVE.

"Seamless moving left and right when against the wall or in crouched cover ... It needs to be able to
detect doorways." Before this, cover was a POSE: any WASD input cancelled it (Player::TickCoopCover's
hard-cancel list), so there was no moving along a wall at all, and the only "pop out" ever built was a
server setOrigin() that fought the client predictor and shoved players into geometry (bug-463).

The move lives HERE, in shared pmove, for one reason: it then runs identically on the server and in the
client predictor. A server-only glide would either mispredict every lateral step for a remote client
(rubber-banding) or need PMF_NO_PREDICTION (a ping of input lag on every step). Everything the move
needs is in the playerstate - PMF_COOP_COVER plus the cover pack in camera_posofs - and every value it
writes back is quantised, so both sides evolve the same numbers. No cvars are read in here on purpose:
a client/server pair of cvars with different defaults is exactly how the cover lean shipped mispredicted
(bug-2171), so the tunables are constants.

One command:
  1. probe the cover behind the body (wall: chest AND head height must find a face; low: crouched chest)
  2. find both edges along the wall (8u steps out to 48u, bisected), pick the open side
  3. tangent velocity: input projected on the wall; stops at the cover's end (a gap only counts as an
     end when TWO probes 6u apart both miss, so a crack between brushes never stops you); ADS at an
     edge (wall cover) drives the body out past the corner, releasing ADS drives it back
  4. a magnet holds the body at hug distance; the stored normal eases toward the face under the body,
     so the glide follows gentle bends instead of drifting off them
Input pointing away from the cover (or a jump) is NOT handled here: the caller falls back to the normal
walk move and the server drops cover on the same test, so the exit itself is predicted.
==================================================================================================
*/
#define COOPCOVER_PROBE_LEN 40.0f // probe reach from the body centre, along -N
#define COOPCOVER_HUG       17.0f // body centre to wall face while hugging (bbox half-width 15 + 2)
#define COOPCOVER_STEP      8.0f  // edge scan step
#define COOPCOVER_RANGE     48.0f // edge scan reach
#define COOPCOVER_LEAD      12.0f // the body stops this far short of the cover's end
#define COOPCOVER_POP_OUT   16.0f // ADS at an edge: body centre this far PAST the edge
#define COOPCOVER_POP_REACH 44.0f // ...only when the edge is at most this far away
#define COOPCOVER_POP_BACK  -12.0f // released: back to this far inside the cover
#define COOPCOVER_POP_SPEED 150.0f
#define COOPCOVER_SPEED_WALL 0.92f // [v3.2] ~148 u/s = the stand walk_left/right cycle speed (150): feet track the glide
#define COOPCOVER_SPEED_LOW  0.75f
#define COOPCOVER_EXIT_DOT  0.6f  // input this far OUT of the cover = leaving it

static float BG_CoopQ(float v)
{
    return (float)floor(v * 4.0f + 0.5f) * 0.25f;
}

qboolean BG_CoopCoverUnpack(const playerState_t *ps, coopCoverState_t *cs)
{
    int   code;
    float len;

    memset(cs, 0, sizeof(*cs));
    cs->edge = COOPCOVER_EDGE_NONE;
    if (!(ps->pm_flags & PMF_COOP_COVER) || (ps->pm_flags & PMF_CAMERA_VIEW)) {
        return qfalse;
    }
    code     = (int)floor(ps->camera_posofs[2] + 0.5f);
    cs->type = code & 3;
    if (cs->type != COOPCOVER_TYPE_WALL && cs->type != COOPCOVER_TYPE_LOW) {
        cs->type = 0;
        return qfalse;
    }
    switch ((code >> 2) & 3) {
    case 1:
        cs->side = 1;
        break;
    case 2:
        cs->side = -1;
        break;
    default:
        cs->side = 0;
        break;
    }
    cs->lost      = (code >> 4) & 1;
    cs->edge      = (code >> 5) & 63;
    cs->normal[0] = ps->camera_posofs[0] / 64.0f;
    cs->normal[1] = ps->camera_posofs[1] / 64.0f;
    cs->normal[2] = 0.0f;
    len           = VectorNormalize(cs->normal);
    if (len < 0.5f) {
        cs->type = 0;
        return qfalse;
    }
    return qtrue;
}

void BG_CoopCoverPack(playerState_t *ps, const coopCoverState_t *cs)
{
    int sc = (cs->side > 0) ? 1 : ((cs->side < 0) ? 2 : 0);
    int e  = cs->edge;

    if (e < 0) {
        e = 0;
    } else if (e > 63) {
        e = 63;
    }
    ps->camera_posofs[0] = BG_CoopQ(cs->normal[0] * 64.0f);
    ps->camera_posofs[1] = BG_CoopQ(cs->normal[1] * 64.0f);
    ps->camera_posofs[2] = (float)((cs->type & 3) | (sc << 2) | ((cs->lost ? 1 : 0) << 4) | (e << 5));
}

void BG_CoopCoverTangent(const coopCoverState_t *cs, vec3_t t)
{
    t[0] = -cs->normal[1];
    t[1] = cs->normal[0];
    t[2] = 0.0f;
}

// keep a direction's pitch inside [zMin, zMax] (sine of pitch) without changing its heading
static void BG_CoopClampPitch(vec3_t f, float zMin, float zMax, const vec3_t fallbackFlat)
{
    float z = f[2], h, s;

    if (z >= zMin && z <= zMax) {
        return;
    }
    z = (z < zMin) ? zMin : zMax;
    h = sqrt(f[0] * f[0] + f[1] * f[1]);
    if (h < 0.01f) {
        f[0] = fallbackFlat[0];
        f[1] = fallbackFlat[1];
        h    = sqrt(f[0] * f[0] + f[1] * f[1]);
        if (h < 0.01f) {
            return;
        }
    }
    s    = sqrt(1.0f - z * z) / h;
    f[0] *= s;
    f[1] *= s;
    f[2] = z;
}

void BG_CoopBlindfireAim(
    const coopCoverState_t *cs, const vec3_t bodyOrigin, const vec3_t fwdIn, vec3_t fwdOut, vec3_t muzzleIo
)
{
    BG_CoopBlindfireAimEx(cs, bodyOrigin, fwdIn, fwdOut, muzzleIo, NULL, NULL);
}

// [coverlook] a direction with heading 'deg' in the frame (a = 0 deg, b = +90 deg), keeping f's pitch
static void BG_CoopHeadingDir(const vec3_t a, const vec3_t b, float deg, float z, vec3_t out)
{
    float h = sqrt(1.0f - z * z), r = DEG2RAD(deg);

    out[0] = (a[0] * cos(r) + b[0] * sin(r)) * h;
    out[1] = (a[1] * cos(r) + b[1] * sin(r)) * h;
    out[2] = z;
}

// [coverlook] does a round along dir from the muzzle clear the cover for its first 128 units?
static qboolean BG_CoopDirClears(const vec3_t muzzle, const vec3_t dir, coopCoverClearFn_t clear, void *ctx)
{
    vec3_t e;

    VectorMA(muzzle, 128.0f, dir, e);
    return clear(muzzle, e, ctx);
}

// [coverlook, user v1.10.62] "I don't seem to be able to move my mouse any closer to the left when I am behind wall
// cover ... I should be able to aim pretty far to the left too ... the same if I was on the other side of the wall".
// v3.2 only let a corner round go into a 40-degree-wide wedge round the edge (dot(f, s) >= 0.35): the cue pinned the
// moment the view turned back toward the wall side, and straight out into the room was not allowed at all. The open
// sector is now everything that is not the cover: the HEADING is measured in the plane (a, b) of the cover, and only the
// wedge that actually points into the cover is closed, clamped to its nearer edge; a probe (clear) opens more of it
// wherever the round demonstrably clears (thin walls, doorway jambs). Pitch is untouched by the heading clamp.
void BG_CoopBlindfireAimEx(
    const coopCoverState_t *cs,
    const vec3_t            bodyOrigin,
    const vec3_t            fwdIn,
    vec3_t                  fwdOut,
    vec3_t                  muzzleIo,
    coopCoverClearFn_t      clear,
    void                   *ctx
)
{
    vec3_t f, t, o, a, b;
    float  hd, lo, hi, z, h;

    VectorCopy(fwdIn, f);
    VectorNormalize(f);
    if (!cs->type) {
        VectorCopy(f, fwdOut);
        return;
    }
    BG_CoopCoverTangent(cs, t);

    if (cs->type == COOPCOVER_TYPE_LOW) {
        // over the top: forward over the obstacle (heading measured from -N), +-75 degrees geometrically, up to
        // +-90 (straight along the top) where the probe shows the raised muzzle clears it; never down into it.
        // Muzzle height is Weapon::GetMuzzlePosition's raise; nothing to move sideways.
        if (f[2] < -0.12f) {
            f[2] = -0.12f;
            VectorNormalize(f);
        }
        z = f[2];
        VectorScale(cs->normal, -1.0f, a);
        VectorCopy(t, b);
        h = sqrt(f[0] * f[0] + f[1] * f[1]);
        hd = (h > 0.001f) ? RAD2DEG(atan2(DotProduct(f, b), DotProduct(f, a))) : 0.0f;
        lo = 75.0f;
        if (fabs(hd) > lo) {
            float want = (hd > 90.0f) ? 90.0f : ((hd < -90.0f) ? -90.0f : hd), sg = (hd > 0.0f) ? 1.0f : -1.0f, g;
            vec3_t c;

            hd = sg * lo;
            if (clear && muzzleIo) {
                // walk OUT from the safe edge while the round still clears: the open range is the contiguous one
                // next to the edge, so the view arc (probed at the far end) and the aim agree exactly
                for (g = lo + 3.0f;; g += 3.0f) {
                    float gg = (g > fabs(want)) ? fabs(want) : g;

                    BG_CoopHeadingDir(a, b, sg * gg, z, c);
                    if (!BG_CoopDirClears(muzzleIo, c, clear, ctx)) {
                        break;
                    }
                    hd = sg * gg;
                    if (gg >= fabs(want)) {
                        break;
                    }
                }
            }
        }
        BG_CoopHeadingDir(a, b, hd, z, f);
        VectorNormalize(f);
        VectorCopy(f, fwdOut);
        return;
    }

    if (cs->side != 0 && cs->edge < COOPCOVER_EDGE_NONE) {
        // AROUND THE CORNER. The muzzle goes to the corner itself (centre + T*side*(edge+6), a little off the wall), so
        // a round leaves PAST the edge and cannot hit the wall the body leans on. Heading from -N (behind the wall
        // plane, round the corner) toward s (the open side): 3..180 is past the edge and +-180..-135 is out into the room
        // (stopping 45 degrees short of back along his own wall). (-135, 3) - into the cover, or back past his own body
        // along it - clamps to the nearer edge, and toward the corner side the probe may open it further (down to -60)
        // where the round clears (a thin wall, a doorway) - short of the wedge's midpoint (-66) so a view
        // there still resolves to this edge. cg_view.c's view arc (coop_coverArc*) mirrors these numbers.
        vec3_t s;

        VectorScale(t, (float)cs->side, s);
        BG_CoopClampPitch(f, -0.3f, 0.5f, s);
        if (muzzleIo) {
            VectorCopy(bodyOrigin, o);
            o[2] = muzzleIo[2];
            VectorMA(o, (float)cs->edge + 6.0f, s, o);
            VectorMA(o, 6.0f - COOPCOVER_HUG, cs->normal, o); // on the wall-face side of the centre
            VectorCopy(o, muzzleIo);
        }
        z = f[2];
        VectorScale(cs->normal, -1.0f, a);
        VectorCopy(s, b);
        h  = sqrt(f[0] * f[0] + f[1] * f[1]);
        hd = (h > 0.001f) ? RAD2DEG(atan2(DotProduct(f, b), DotProduct(f, a))) : 90.0f;
        lo = 3.0f;
        hi = -135.0f;
        if (hd < lo && hd > hi) {
            if (hd - hi < lo - hd) {
                hd = hi;
            } else {
                float  want = (hd < -60.0f) ? -60.0f : hd, g;
                vec3_t c;

                hd = lo;
                if (clear && muzzleIo) {
                    // walk OUT from the safe edge while the round still clears (contiguous, as the low cover above)
                    for (g = lo - 3.0f;; g -= 3.0f) {
                        float gg = (g < want) ? want : g;

                        BG_CoopHeadingDir(a, b, gg, z, c);
                        if (!BG_CoopDirClears(muzzleIo, c, clear, ctx)) {
                            break;
                        }
                        hd = gg;
                        if (gg <= want) {
                            break;
                        }
                    }
                }
            }
        }
        BG_CoopHeadingDir(a, b, hd, z, f);
        VectorNormalize(f);
        VectorCopy(f, fwdOut);
        return;
    }

    // [v3.2] wall blind fire stays roughly level: an un-aimed gun held round a corner or out from a wall does
    // not point at your own feet (harness: a resting view pitched 40 down put mid-wall rounds into the ground
    // 126u away)
    BG_CoopClampPitch(f, -0.3f, 0.5f, cs->normal);

    // middle of a wall, no edge in reach: everything out of the wall is open - heading from N, +-84 degrees
    // (symmetric: along the wall both ways, never into it)
    z = f[2];
    VectorCopy(cs->normal, a);
    VectorCopy(t, b);
    h  = sqrt(f[0] * f[0] + f[1] * f[1]);
    hd = (h > 0.001f) ? RAD2DEG(atan2(DotProduct(f, b), DotProduct(f, a))) : 0.0f;
    if (hd > 84.0f) {
        hd = 84.0f;
    } else if (hd < -84.0f) {
        hd = -84.0f;
    }
    BG_CoopHeadingDir(a, b, hd, z, f);
    VectorNormalize(f);
    VectorCopy(f, fwdOut);
}

// One cover probe from a body position: is there a cover face behind it?
static qboolean PM_CoopCoverProbe(const vec3_t base, const coopCoverState_t *cs, float *pDist, vec3_t pNormal)
{
    trace_t tr;
    vec3_t  start, end;
    int     i, n;
    float   z[2];
    // world + props only. Players are CONTENTS_BODY and ACTORS are CONTENTS_NOBOTCLIP (Actor::setContentsSolid):
    // an ally standing past a corner read as more cover and the open side came back "none" in some runs at
    // the m3l2 house corner (OPEN.md cover v3 item 2). Neither is cover.
    int     mask = pm->tracemask & ~(CONTENTS_BODY | CONTENTS_PLAYERCLIP | CONTENTS_NOBOTCLIP);

    if (cs->type == COOPCOVER_TYPE_WALL) {
        z[0] = 40.0f; // chest
        z[1] = 70.0f; // head - a waist-high section of a tall wall is the END of tall cover
        n    = 2;
    } else {
        z[0] = 26.0f; // crouched chest
        n    = 1;
    }
    for (i = 0; i < n; i++) {
        VectorCopy(base, start);
        start[2] += z[i];
        VectorMA(start, -COOPCOVER_PROBE_LEN, cs->normal, end);
        pm->trace(&tr, start, vec3_origin, vec3_origin, end, pm->ps->clientNum, mask, qfalse, qfalse);
        if (tr.startsolid || tr.allsolid || tr.fraction >= 1.0f) {
            return qfalse;
        }
        if (tr.plane.normal[2] >= 0.7f || tr.plane.normal[2] <= -0.7f || DotProduct(tr.plane.normal, cs->normal) < 0.5f) {
            return qfalse;
        }
        if (i == 0) {
            if (pDist) {
                *pDist = tr.fraction * COOPCOVER_PROBE_LEN;
            }
            if (pNormal) {
                VectorCopy(tr.plane.normal, pNormal);
            }
        }
    }
    return qtrue;
}

// Is there cover behind (origin + dir * k)? A miss only counts when the probes 8u and 16u further on miss
// as well - brush seams, cracks and the gaps between banister posts or fence boards (measured: ~6-10u on m3l2)
// are narrower than that, a doorway or a real end is not. With one extra probe (6u) the open side flickered
// between the two ends of a railing every few frames, because a post gap read as an edge.
static qboolean PM_CoopCoverAt(const coopCoverState_t *cs, const vec3_t dir, float k)
{
    vec3_t p;
    int    i;
    float  s = (k >= 0.0f) ? 8.0f : -8.0f;

    for (i = 0; i < 3; i++) {
        VectorMA(pm->ps->origin, k + s * (float)i, dir, p);
        if (PM_CoopCoverProbe(p, cs, NULL, NULL)) {
            return qtrue;
        }
    }
    return qfalse;
}

// Signed position of the body centre relative to the cover's end along dir: < 0 = that far inside the
// cover, > 0 = that far past its end. Returns -(RANGE + STEP) when no end is within RANGE.
static float PM_CoopCoverEdgeCoord(const coopCoverState_t *cs, const vec3_t dir, qboolean bCentreHit)
{
    float k, lo, hi, mid;
    int   it;

    if (bCentreHit) {
        for (k = COOPCOVER_STEP; k <= COOPCOVER_RANGE; k += COOPCOVER_STEP) {
            if (!PM_CoopCoverAt(cs, dir, k)) {
                lo = k - COOPCOVER_STEP; // still cover
                hi = k;                  // no cover
                for (it = 0; it < 2; it++) {
                    mid = (lo + hi) * 0.5f;
                    if (PM_CoopCoverAt(cs, dir, mid)) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                return -(lo + hi) * 0.5f;
            }
        }
        return -(COOPCOVER_RANGE + COOPCOVER_STEP);
    }

    // centre has no cover behind it (popped out past the corner): look BACK for where the cover starts
    for (k = COOPCOVER_STEP; k <= COOPCOVER_RANGE; k += COOPCOVER_STEP) {
        if (PM_CoopCoverAt(cs, dir, -k)) {
            lo = k - COOPCOVER_STEP; // no cover
            hi = k;                  // cover
            for (it = 0; it < 2; it++) {
                mid = (lo + hi) * 0.5f;
                if (PM_CoopCoverAt(cs, dir, -mid)) {
                    hi = mid;
                } else {
                    lo = mid;
                }
            }
            return (lo + hi) * 0.5f;
        }
    }
    return 999.0f; // nothing behind or beside the body at all
}

// HZM coop [cover v3.2, user 2026-11-02] COVER INPUT IS IN THE COVER'S FRAME. With the wall-hug camera in front
// of the soldier the view no longer says anything about the screen, so view-relative WASD sent A/D into the
// wall (harness "polish": +moveleft at a wall moved nothing). Now, like every wall-hug game:
//   strafe (A/D, stick X) = along the cover, screen-relative to the front camera:
//       wall: D (right on screen) = +T (the soldier's left - he faces the camera)
//       low : D = -T (the camera looks at him from beyond the obstacle, he faces it)
//   back (S, stick down)  = step away from the cover = leave it (both types)
//   forward (W)           = into the cover = nothing
// Returns the signed lateral input -1..1 along +T. The same function decides the exit, so the server
// (TickCoopCover) and the predictor agree on it.
float BG_CoopCoverLateral(const coopCoverState_t *cs, const usercmd_t *cmd)
{
    float f = (float)cmd->rightmove / 127.0f;

    if (f > 1.0f) {
        f = 1.0f;
    } else if (f < -1.0f) {
        f = -1.0f;
    }
    return f; // [v3.2] low cover faces out too: D = +T for both types
}

qboolean BG_CoopCoverExitInput(const usercmd_t *cmd)
{
    return (cmd->forwardmove < -40) ? qtrue : qfalse;
}

// [v3.2] THE STEP AWAY. In wall cover the aim faces OUT of the wall and the camera sits in front, so S (screen
// down, toward the camera) means "away from the wall" - but the walk code reads S as view-relative backward,
// which is INTO the wall: measured, the S exit walked him back into the wall and auto cover re-took it.
// While the server holds the exit pack (type EXIT, the wall normal kept, cleared when S is released) the walk
// move gets S as +N and A/D as along the wall in the same cover frame. Shared code, so it is predicted.
static void PM_CoopCoverExitPush(void)
{
    vec3_t n, t, wish, f, r;
    float  yaw, fm, rm;
    int    code;

    if ((pm->ps->pm_flags & (PMF_COOP_COVER | PMF_CAMERA_VIEW)) || !pm->coopCoverGlide) {
        return;
    }
    code = (int)floor(pm->ps->camera_posofs[2] + 0.5f);
    if (code != COOPCOVER_TYPE_EXIT || pm->cmd.forwardmove >= -40) {
        return;
    }
    n[0] = pm->ps->camera_posofs[0] / 64.0f;
    n[1] = pm->ps->camera_posofs[1] / 64.0f;
    n[2] = 0.0f;
    if (VectorNormalize(n) < 0.5f) {
        return;
    }
    t[0] = -n[1];
    t[1] = n[0];
    t[2] = 0.0f;
    VectorScale(n, -(float)pm->cmd.forwardmove, wish);
    VectorMA(wish, (float)pm->cmd.rightmove, t, wish);
    yaw  = DEG2RAD(pm->ps->viewangles[YAW]);
    f[0] = cos(yaw);
    f[1] = sin(yaw);
    r[0] = sin(yaw);
    r[1] = -cos(yaw);
    fm   = wish[0] * f[0] + wish[1] * f[1];
    rm   = wish[0] * r[0] + wish[1] * r[1];
    if (fm > 127.0f) { fm = 127.0f; } else if (fm < -127.0f) { fm = -127.0f; }
    if (rm > 127.0f) { rm = 127.0f; } else if (rm < -127.0f) { rm = -127.0f; }
    pm->cmd.forwardmove = (signed char)fm;
    pm->cmd.rightmove   = (signed char)rm;
}

// Should this command use the cover move? (false = the normal walk move, which is also the predicted exit)
static qboolean PM_CoopCoverWanted(coopCoverState_t *cs)
{

    if (!pm->coopCoverGlide || !pml.walking || pm->ps->pm_type != PM_NORMAL) {
        pm->coopCoverDbg = !pm->coopCoverGlide ? 1 : (!pml.walking ? 2 : 3);
        return qfalse;
    }
    if (!BG_CoopCoverUnpack(pm->ps, cs)) {
        pm->coopCoverDbg = 4;
        return qfalse;
    }
    if (pm->cmd.upmove > 0) {
        pm->coopCoverDbg = 5;
        return qfalse; // jump = leave
    }
    if (BG_CoopCoverExitInput(&pm->cmd)) {
        pm->coopCoverDbg = 6;
        return qfalse; // pushing away from the cover = leave it (the server drops it on the same test)
    }
    pm->coopCoverDbg = 9;
    return qtrue;
}

// [v3.2] DOORWAY POP. A doorway is an edge with a far jamb close past it. Measured at m3l2 door3: popping to the
// corner rule (+16 past the near jamb) left the over-the-shoulder camera beside the FAR jamb, which filled half
// the frame. Probe at the wall's depth across the opening from just past the edge: a hit inside 96u is a
// doorway of that width, and the pop goes to its middle so he and the camera look straight through it.
// Returns the pop target (body centre past the edge). Shared, so the client predicts the same step.
static float PM_CoopCoverPopTarget(const coopCoverState_t *cs, const vec3_t t, float x)
{
    trace_t tr;
    vec3_t  start, end, sd;
    float   g;
    int     mask = pm->tracemask & ~(CONTENTS_BODY | CONTENTS_PLAYERCLIP | CONTENTS_NOBOTCLIP);

    VectorScale(t, (float)cs->side, sd);
    VectorMA(pm->ps->origin, 2.0f - x, sd, start);
    VectorMA(start, -(COOPCOVER_HUG + 10.0f), cs->normal, start);
    start[2] += 40.0f;
    VectorMA(start, 96.0f, sd, end);
    pm->trace(&tr, start, vec3_origin, vec3_origin, end, pm->ps->clientNum, mask, qfalse, qfalse);
    if (tr.startsolid || tr.allsolid || tr.fraction >= 1.0f) {
        return COOPCOVER_POP_OUT;
    }
    g = 2.0f + tr.fraction * 96.0f; // the opening's width
    if (g < 44.0f) {
        // too narrow for a person: a bent / rounded corner, not a doorway (m2l1: a wall that turned 45 degrees
        // read as a 38u "doorway", the pop went to 19u and lost the cover)
        return COOPCOVER_POP_OUT;
    }
    g *= 0.5f;
    if (g < COOPCOVER_POP_OUT) {
        g = COOPCOVER_POP_OUT;
    } else if (g > 28.0f) {
        g = 28.0f;
    }
    return g;
}

static void PM_CoopCoverMove(coopCoverState_t *cs)
{
    float     fmove, smove, scale, wishspeed, dist, cur, vt, vn, k, eP, eN, x;
    vec3_t    wishvel, wishdir, t, tn, nrm, vel;
    usercmd_t cmd;
    qboolean  bCentre;
    int       i;

    BG_CoopCoverTangent(cs, t);
    VectorScale(t, -1.0f, tn);
    (void)fmove; (void)smove; (void)cmd; (void)scale; (void)wishvel;
    {
        float lat = BG_CoopCoverLateral(cs, &pm->cmd);

        // aiming owns the body (pop-out / step-out): no lateral glide under the aim
        if (pm->cmd.buttons & BUTTON_COOPADS) {
            lat = 0.0f;
        }
        VectorScale(t, (lat >= 0.0f) ? 1.0f : -1.0f, wishdir);
        wishspeed = fabs(lat) * (float)pm->ps->speed * pm_strafespeed;
    }

    // 1. cover behind the body (with the same crack tolerance as the edge scan: +/-4u)
    dist    = COOPCOVER_HUG;
    bCentre = PM_CoopCoverProbe(pm->ps->origin, cs, &dist, nrm);
    if (!bCentre) {
        vec3_t p;

        VectorMA(pm->ps->origin, 4.0f, t, p);
        bCentre = PM_CoopCoverProbe(p, cs, &dist, nrm);
        if (!bCentre) {
            VectorMA(pm->ps->origin, -4.0f, t, p);
            bCentre = PM_CoopCoverProbe(p, cs, &dist, nrm);
        }
    }

    // 2. edges and the open side
    if (bCentre) {
        eP = -PM_CoopCoverEdgeCoord(cs, t, qtrue);  // distance to the +T end
        eN = -PM_CoopCoverEdgeCoord(cs, tn, qtrue); // distance to the -T end
        if (eP <= COOPCOVER_RANGE && eN <= COOPCOVER_RANGE) {
            // a pillar / short crate: both ends in reach. Keep the side already chosen unless the other
            // end is clearly nearer - no flip-flop at the midpoint.
            if (cs->side == 0 || fabs(eP - eN) > 10.0f) {
                cs->side = (eP <= eN) ? 1 : -1;
            }
        } else if (eP <= COOPCOVER_RANGE) {
            cs->side = 1;
        } else if (eN <= COOPCOVER_RANGE) {
            cs->side = -1;
        } else {
            cs->side = 0;
        }
        x        = (cs->side > 0) ? -eP : ((cs->side < 0) ? -eN : -(COOPCOVER_RANGE + COOPCOVER_STEP));
        cs->edge = (cs->side != 0) ? (int)floor(-x + 0.5f) : COOPCOVER_EDGE_NONE;
        cs->lost = 0;
    } else if (cs->side != 0) {
        x        = PM_CoopCoverEdgeCoord(cs, (cs->side > 0) ? t : tn, qfalse);
        cs->edge = 0;
        cs->lost = (x > COOPCOVER_RANGE) ? 1 : 0;
    } else {
        x        = 999.0f;
        cs->lost = 1;
    }
    if (cs->edge > 62) {
        cs->edge = (cs->side != 0) ? 62 : COOPCOVER_EDGE_NONE;
    }
    pm->coopCoverX = x;

    // 3. tangent velocity
    vt = 0.0f;
    if (cs->type == COOPCOVER_TYPE_WALL && cs->side != 0 && (pm->cmd.buttons & BUTTON_COOPADS)
        && x > -COOPCOVER_POP_REACH && !cs->lost) {
        // aim from cover at an edge: out past the corner (x is measured along the open side)
        vt = (PM_CoopCoverPopTarget(cs, t, x) - x) * 8.0f * (float)cs->side;
    } else if (!bCentre && cs->side != 0 && !cs->lost) {
        // released (or never aimed) while out past the corner: back behind it
        vt = (COOPCOVER_POP_BACK - x) * 8.0f * (float)cs->side;
    } else if (wishspeed > 0.0f && bCentre) {
        float a = DotProduct(wishdir, t);

        if (a > 0.3f || a < -0.3f) {
            float   fDir = (a > 0.0f) ? 1.0f : -1.0f;
            float   spd  = wishspeed * ((cs->type == COOPCOVER_TYPE_WALL) ? COOPCOVER_SPEED_WALL : COOPCOVER_SPEED_LOW);
            vec3_t *pd   = (a > 0.0f) ? &t : &tn;

            if (a < 0.0f) {
                a = -a;
            }
            if (a < 0.7f) {
                spd *= a / 0.7f;
            }
            // stop at the END of the cover - a doorway, a corner, the end of a crate
            if (!PM_CoopCoverAt(cs, *pd, COOPCOVER_LEAD + spd * pml.frametime)) {
                spd = 0.0f;
                // brake NOW, not on the momentum ease: easing out from 80 u/s overran the stop by ~10u and
                // the settle then walked it back - a visible bounce at every end of cover (harness p_slide)
                if (DotProduct(pm->ps->velocity, *pd) > 0.0f) {
                    vec3_t vKeep;

                    VectorMA(pm->ps->velocity, -DotProduct(pm->ps->velocity, *pd), *pd, vKeep);
                    VectorCopy(vKeep, pm->ps->velocity);
                }
            }
            vt = fDir * spd;
        }
    } else if (bCentre && cs->type == COOPCOVER_TYPE_WALL && cs->side != 0 && x > COOPCOVER_POP_BACK + 1.0f
               && wishspeed <= 0.0f) {
        // settled with the shoulder hanging past the corner (just back from a pop): finish tucking in
        vt = (COOPCOVER_POP_BACK - x) * 8.0f * (float)cs->side;
    }
    if (vt > COOPCOVER_POP_SPEED * 1.5f) {
        vt = COOPCOVER_POP_SPEED * 1.5f;
    } else if (vt < -COOPCOVER_POP_SPEED * 1.5f) {
        vt = -COOPCOVER_POP_SPEED * 1.5f;
    }

    // 4. magnet. Mid-wall AIM (no edge in reach) = a short step forward off the wall into the aim, the
    // MGS/GTA "step out" that has no corner to lean round; release = back to the wall.
    vn = 0.0f;
    if (bCentre) {
        float fHug = COOPCOVER_HUG;

        if (cs->type == COOPCOVER_TYPE_WALL && (pm->cmd.buttons & BUTTON_COOPADS)
            && !(cs->side != 0 && x > -COOPCOVER_POP_REACH)) {
            fHug += 14.0f;
        }
        vn = (fHug - dist) * 10.0f;
        if (vn > 120.0f) {
            vn = 120.0f;
        } else if (vn < -120.0f) {
            vn = -120.0f;
        }
    }

    cur = DotProduct(pm->ps->velocity, t);
    k   = pml.frametime * 14.0f;
    if (k > 1.0f) {
        k = 1.0f;
    }
    cur += (vt - cur) * k;
    if (cur > -4.0f && cur < 4.0f && vt == 0.0f) {
        cur = 0.0f;
    }
    VectorScale(t, cur, vel);
    VectorMA(vel, vn, cs->normal, vel);
    vel[2] = 0.0f;
    VectorCopy(vel, pm->ps->velocity);
    PM_ClipVelocity(pm->ps->velocity, pml.groundTrace.plane.normal, pm->ps->velocity, OVERCLIP);
    // NO gravity inside the slide: with it, standing still in cover on a slope crept ~12 u/s downhill along the
    // wall (harness bend6, m6l2b). PmoveSingle's step-down snap right after keeps the feet on the ground.
    if (pm->ps->velocity[0] || pm->ps->velocity[1]) {
        PM_StepSlideMove(qfalse);
    }

    // follow the face under the body round gentle bends; the ease rides out seams and prop steps
    if (bCentre && PM_CoopCoverProbe(pm->ps->origin, cs, NULL, nrm)) {
        nrm[2] = 0.0f;
        if (VectorNormalize(nrm) > 0.5f && DotProduct(nrm, cs->normal) > 0.7f) {
            float kf = 1.0f - (float)exp(-(float)pml.msec / 90.0f);

            for (i = 0; i < 2; i++) {
                cs->normal[i] += (nrm[i] - cs->normal[i]) * kf;
            }
            cs->normal[2] = 0.0f;
            VectorNormalize(cs->normal);
        }
    }

    BG_CoopCoverPack(pm->ps, cs);
}

float pm_hzmStepSize = STEPSIZE; // HZM [flpolish] bg_public.h
int   pm_hzmCapsuleStep = 0;      // HZM [flpolish] bg_public.h

void PmoveSingle(pmove_t *pmove)
{
    vec3_t   tempVec;
    qboolean walking;

    pm = pmove;

    // this counter lets us debug movement problems with a journal
    // by setting a conditional breakpoint fot the previous frame
    c_pmove++;

    // clear results
    pm->numtouch   = 0;
    pm->watertype  = 0;
    pm->waterlevel = 0;

    if (pm->ps->stats[STAT_HEALTH] <= 0) {
        pm->tracemask &= ~(CONTENTS_BODY | CONTENTS_NOBOTCLIP); // corpses can fly through bodies
    }

    if (pmove->cmd.buttons & BUTTON_TALK) {
        pmove->cmd.forwardmove = 0;
        pmove->cmd.rightmove   = 0;
        pmove->cmd.upmove      = 0;
        pmove->cmd.buttons     = BUTTON_TALK;
        pm->ps->fLeanAngle     = 0.0f;
    }

    if (pm->ps->pm_type == PM_CLIMBWALL) {
        pm->ps->fLeanAngle = 0.0f;
        pm->cmd.buttons &= ~(BUTTON_LEAN_LEFT | BUTTON_LEAN_RIGHT);
    }

    // [pass3, bug-2126] a lying body must not corkscrew: lean had no stance gate, so
    // HOLDING a lean key (the very key the prone evasive roll binds) ramped fLeanAngle
    // toward 45 - a networked ~36-degree PELVIS roll on the prone/supine body plus a
    // ~20u lateral 1P eye pivot at a 16u viewheight. Same recipe as the climbwall guard
    // above; living in the shared bg file keeps server and cgame predictor in lockstep.
    // TickCoopProne's roll edge-detect reads last_ucmd, not this copy - unaffected.
    if (pm->ps->pm_flags & PMF_VIEW_PRONE) {
        pm->ps->fLeanAngle = 0.0f;
        pm->cmd.buttons &= ~(BUTTON_LEAN_LEFT | BUTTON_LEAN_RIGHT);
    }

    // clear all pmove local vars
    memset(&pml, 0, sizeof(pml));

    // determine the time
    pml.msec = pmove->cmd.serverTime - pm->ps->commandTime;
    if (pml.msec < 1) {
        pml.msec = 1;
    } else if (pml.msec > 200) {
        pml.msec = 200;
    }

    pm->ps->commandTime = pmove->cmd.serverTime;

    // save old org in case we get stuck
    VectorCopy(pm->ps->origin, pml.previous_origin);

    // save old velocity for crashlanding
    VectorCopy(pm->ps->velocity, pml.previous_velocity);

    pml.frametime = pml.msec * 0.001;

    // HZM coop [user 2026-08-22] WALL-COVER LEAN. Synthesise the lean BUTTONS from the cover
    // side instead of inventing a parallel lean path: everything below - the ease in, the clamp
    // to leanMax, the recover, the replication of ps->fLeanAngle and its client prediction - then
    // works unchanged and stays in lockstep by construction. Runs identically on the server and
    // in the client predictor because both fill coopCoverLeanSide the same way.
    if (pm->coopCoverLeanSide != 0) {
        pm->cmd.buttons &= ~(BUTTON_LEAN_LEFT | BUTTON_LEAN_RIGHT);
        pm->cmd.buttons |= (pm->coopCoverLeanSide > 0) ? BUTTON_LEAN_LEFT : BUTTON_LEAN_RIGHT;
        pm->alwaysAllowLean = qtrue;   // peeking while shuffling must not cancel the pose
        if (pm->coopCoverLeanMax > 0.0f) {
            pm->leanMax = pm->coopCoverLeanMax;
        }
    }

    if ((pm->cmd.buttons & (BUTTON_LEAN_LEFT | BUTTON_LEAN_RIGHT)
         && (pm->cmd.buttons & (BUTTON_LEAN_LEFT | BUTTON_LEAN_RIGHT)) != (BUTTON_LEAN_LEFT | BUTTON_LEAN_RIGHT))
        && (!pm->cmd.forwardmove || pm->alwaysAllowLean) && (!pm->cmd.rightmove || pm->alwaysAllowLean)
        && (!pm->cmd.upmove || pm->alwaysAllowLean)) {
        if (pm->cmd.buttons & BUTTON_LEAN_LEFT) {
            if (pm->ps->fLeanAngle <= -pm->leanMax) {
                pm->ps->fLeanAngle = -pm->leanMax;
            } else {
                float fAngle     = pml.frametime * (-pm->leanMax - pm->ps->fLeanAngle) * pm->leanAdd;
                float fLeanAngle = pml.frametime * -pm->leanSpeed;

                if (fAngle <= fLeanAngle) {
                    fLeanAngle = fAngle;
                }

                pm->ps->fLeanAngle += fLeanAngle;
            }
        } else {
            if (pm->ps->fLeanAngle >= pm->leanMax) {
                pm->ps->fLeanAngle = pm->leanMax;
            } else {
                float fAngle     = pm->leanMax - pm->ps->fLeanAngle;
                float fLeanAngle = pml.frametime * pm->leanSpeed;
                float fMult      = pml.frametime * fAngle * pm->leanAdd;

                if (fLeanAngle <= fMult) {
                    fLeanAngle = fMult;
                } else {
                    fLeanAngle = fMult;
                }

                pm->ps->fLeanAngle += fLeanAngle;
            }
        }
    } else if (pm->ps->fLeanAngle) {
        float fAngle = pm->ps->fLeanAngle * pml.frametime * pm->leanRecoverSpeed;

        if (pm->ps->fLeanAngle <= 0.0f) {
            float fLeanAngle = pml.frametime * -pm->leanSpeed;

            if (fLeanAngle >= fAngle) {
                fLeanAngle = fAngle;
            }

            pm->ps->fLeanAngle -= fLeanAngle;
            if (pm->ps->fLeanAngle > 0) {
                pm->ps->fLeanAngle = 0;
            }
        } else {
            float fLeanAngle = pml.frametime * pm->leanSpeed;

            if (fLeanAngle <= fAngle) {
                fLeanAngle = fAngle;
            }

            pm->ps->fLeanAngle -= fLeanAngle;
            if (pm->ps->fLeanAngle < 0) {
                pm->ps->fLeanAngle = 0;
            }
        }
    }

    if (pm->ps->pm_flags & PMF_NO_HUD) {
        pm->ps->fLeanAngle = 0;
    }

    // update the viewangles
    PM_UpdateViewAngles(pm->ps, &pm->cmd);

    AngleVectorsLeft(pm->ps->viewangles, pml.forward, pml.left, pml.up);
    VectorClear(tempVec);
    tempVec[YAW] = pm->ps->viewangles[YAW];
    AngleVectorsLeft(tempVec, pml.flat_forward, pml.flat_left, pml.flat_up);

    if (pm->ps->pm_type >= PM_DEAD) {
        pm->cmd.forwardmove = 0;
        pm->cmd.rightmove   = 0;
        pm->cmd.upmove      = 0;
        pm->ps->fLeanAngle  = 0.0f;
    }

    if (pm->ps->pm_type == PM_NOCLIP) {
        PM_NoclipMove();
        PM_DropTimers();
        return;
    }

    if ((pm->ps->pm_flags & PMF_NO_MOVE) || (pm->ps->pm_flags & PMF_FROZEN)) {
        PM_CheckDuck();
        return;
    }

    // set watertype, and waterlevel
    PM_SetWaterLevel();
    pml.previous_waterlevel = pmove->waterlevel;

    // set mins, maxs, and viewheight
    PM_CheckDuck();

    // set groundentity
    PM_GroundTrace();

    if (pm->ps->pm_type == PM_DEAD) {
        PM_DeadMove();
    }

    PM_DropTimers();

    if (pml.walking) {
        coopCoverState_t coopCover;

        // walking on ground
        if (PM_CoopCoverWanted(&coopCover)) {
            PM_CoopCoverMove(&coopCover); // HZM coop [user 2026-11-01] cover v3 glide
        } else {
            PM_CoopCoverExitPush();
            PM_WalkMove();
        }
    } else {
        // airborne
        PM_AirMove();
    }

    walking = pml.walking;

    // set groundentity, watertype, and waterlevel
    PM_GroundTrace();
    PM_SetWaterLevel();

    // don't fall down stairs or do really short falls
    if (!pml.walking && (walking || ((pml.previous_velocity[2] >= 0) && (pm->ps->velocity[2] <= 0)))) {
        vec3_t  point;
        trace_t trace;

        point[0] = pm->ps->origin[0];
        point[1] = pm->ps->origin[1];
        point[2] = pm->ps->origin[2] - pm_hzmStepSize;

        pm->trace(&trace, pm->ps->origin, pm->mins, pm->maxs, point, pm->ps->clientNum, pm->tracemask, qtrue, qfalse);
        if ((trace.fraction < 1.0f) && (!trace.allsolid)) {
            VectorCopy(trace.endpos, pm->ps->origin);

            // allow client to smooth out the step
            pm->stepped = qtrue;

            // requantify the player's position
            PM_GroundTrace();
            PM_SetWaterLevel();
        }
    }

    // entering / leaving water splashes
    PM_WaterEvents();
}

void Pmove_GroundTrace(pmove_t *pmove)
{
    memset(&pml, 0, sizeof(pml));
    pml.msec      = 1;
    pml.frametime = 0.001f;
    pm            = pmove;
    PM_CheckDuck();
    PM_GroundTrace();
}

/*
================
Pmove

Can be called by either the server or the client
================
*/
void Pmove(pmove_t *pmove)
{
    int finalTime;

    finalTime = pmove->cmd.serverTime;

    if (finalTime < pmove->ps->commandTime) {
        return; // should not happen
    }

    if (finalTime > pmove->ps->commandTime + 1000) {
        pmove->ps->commandTime = finalTime - 1000;
    }

    // chop the move up if it is too long, to prevent framerate
    // dependent behavior
    while (pmove->ps->commandTime != finalTime) {
        int msec;

        msec = finalTime - pmove->ps->commandTime;

        if (pmove->pmove_fixed) {
            if (msec > pmove->pmove_msec) {
                msec = pmove->pmove_msec;
            }
        } else if (msec > 66) {
            msec = 66;
        }

        pmove->cmd.serverTime = pmove->ps->commandTime + msec;
        PmoveSingle(pmove);
    }
}

static void PmoveAdjustViewAngleSettings_OnLadder(
    vec_t *vViewAngles, vec_t *vAngles, playerState_t *pPlayerState, entityState_t *pEntState
)
{
    float fDelta;
    float deltayaw;
    float yawAngle;
    float temp;

    vAngles[0] = 0.0f;
    vAngles[2] = 0.0f;

    if (vViewAngles[0] > 73.0f) {
        vViewAngles[0] = 73.0f;
    }

    deltayaw = AngleSubtract(vViewAngles[1], vAngles[1]);

    yawAngle = 70.0f;
    if (deltayaw <= 70.0f) {
        yawAngle = deltayaw;
        if (deltayaw < -70.0f) {
            yawAngle = -70.0f;
        }
    }

    vViewAngles[1] = vAngles[1] + yawAngle;

    fDelta = sqrt(yawAngle * yawAngle + vViewAngles[0] * vViewAngles[0]);

    if (vViewAngles[0] <= 0.0f) {
        temp = 80.0f;
    } else {
        temp = 73.0f;
    }

    if (fDelta > temp) {
        float deltalimit = temp * 1.0f / fDelta;
        vViewAngles[0] *= deltalimit;
        vViewAngles[1] = yawAngle * deltalimit + vAngles[1];
    }
}

void PmoveAdjustAngleSettings(vec_t *vViewAngles, vec_t *vAngles, playerState_t *pPlayerState, entityState_t *pEntState)
{
    vec3_t temp, temp2;
    vec3_t armsAngles, torsoAngles, headAngles;
    float  fTmp;

    if (pPlayerState->pm_type == PM_DEAD) {
        // set the default angles
        VectorSet(pEntState->bone_angles[HEAD_TAG], 0, 0, 0);
        VectorSet(pEntState->bone_angles[TORSO_TAG], 0, 0, 0);
        VectorSet(pEntState->bone_angles[ARMS_TAG], 0, 0, 0);
        VectorSet(pEntState->bone_angles[PELVIS_TAG], 0, 0, 0);
        QuatSet(pEntState->bone_quat[HEAD_TAG], 0, 0, 0, 1);
        QuatSet(pEntState->bone_quat[TORSO_TAG], 0, 0, 0, 1);
        QuatSet(pEntState->bone_quat[ARMS_TAG], 0, 0, 0, 1);
        QuatSet(pEntState->bone_quat[PELVIS_TAG], 0, 0, 0, 1);
    } else if (pPlayerState->pm_type == PM_CLIMBWALL) {
        PmoveAdjustViewAngleSettings_OnLadder(vViewAngles, vAngles, pPlayerState, pEntState);
        VectorSet(pEntState->bone_angles[TORSO_TAG], 0, 0, 0);
        VectorSet(pEntState->bone_angles[ARMS_TAG], 0, 0, 0);
        VectorSet(pEntState->bone_angles[PELVIS_TAG], 0, 0, 0);
        QuatSet(pEntState->bone_quat[TORSO_TAG], 0, 0, 0, 1);
        QuatSet(pEntState->bone_quat[ARMS_TAG], 0, 0, 0, 1);
        QuatSet(pEntState->bone_quat[PELVIS_TAG], 0, 0, 0, 1);

        AnglesSubtract(vViewAngles, vAngles, headAngles);
        VectorScale(headAngles, 0.5f, pEntState->bone_angles[HEAD_TAG]);

        EulerToQuat(headAngles, pEntState->bone_quat[HEAD_TAG]);
    } else {
        if (pPlayerState->pm_flags & PMF_TURRET) {
            vAngles[2] = 0;
            // Added in 2.0
            //  Clients checking this flag will draw an icon
            //  above the head of teammates
            pEntState->eFlags |= EF_PLAYER_ARTILLERY;
        } else {
            fTmp = AngleMod(vViewAngles[1]);
            VectorSet(vAngles, 0, fTmp, 0);
            pEntState->eFlags &= ~EF_PLAYER_ARTILLERY;
        }

        if (pPlayerState->pm_flags & PMF_TURRET) {
            // set the default angles
            VectorSet(pEntState->bone_angles[TORSO_TAG], 0, 0, 0);
            VectorSet(pEntState->bone_angles[ARMS_TAG], 0, 0, 0);
            VectorSet(pEntState->bone_angles[PELVIS_TAG], 0, 0, 0);
            QuatSet(pEntState->bone_quat[TORSO_TAG], 0, 0, 0, 1);
            QuatSet(pEntState->bone_quat[ARMS_TAG], 0, 0, 0, 1);
            QuatSet(pEntState->bone_quat[PELVIS_TAG], 0, 0, 0, 1);

            AnglesSubtract(vViewAngles, vAngles, headAngles);
            // Added in 2.0
            //  Prevent rotating the player head like a monster
            if (headAngles[1] > 90) {
                headAngles[1] = 90;
            }
            if (headAngles[1] < -90) {
                headAngles[1] = -90;
            }

            VectorCopy(headAngles, pEntState->bone_angles[HEAD_TAG]);
            EulerToQuat(pEntState->bone_angles[HEAD_TAG], pEntState->bone_quat[HEAD_TAG]);
            return;
        }

        fTmp = AngleMod(vViewAngles[0]);

        VectorSet(temp, fTmp, 0, pPlayerState->fLeanAngle * 0.60f);
        VectorSet(temp2, fTmp, 0, pPlayerState->fLeanAngle);

        if (fTmp > 180.0f) {
            temp2[0] = fTmp - 360.0f;
        }

        temp2[0] = 0.90f * temp2[0] * 0.70f;

        AnglesSubtract(temp, temp2, headAngles);
        VectorCopy(headAngles, pEntState->bone_angles[HEAD_TAG]);
        EulerToQuat(pEntState->bone_angles[HEAD_TAG], pEntState->bone_quat[HEAD_TAG]);

        if (temp2[0] <= 0.0f) {
            fTmp = -0.1f;
        } else {
            fTmp = 0.3f;
        }

        VectorSet(temp, fTmp * temp2[0], 0, pPlayerState->fLeanAngle * 0.8f);
        VectorCopy(temp, pEntState->bone_angles[PELVIS_TAG]);
        EulerToQuat(pEntState->bone_angles[PELVIS_TAG], pEntState->bone_quat[PELVIS_TAG]);

        float fDelta = (1.0f - fTmp) * temp2[0];

        if (vViewAngles[0] <= 0.0f) {
            VectorSet(torsoAngles, fDelta * 0.60f, 0, pPlayerState->fLeanAngle * 0.2f * -0.1f);
            VectorSet(armsAngles, fDelta * 0.40f, 0, pPlayerState->fLeanAngle * 0.2f * 1.1f);
        } else {
            VectorSet(torsoAngles, fDelta * 0.70f, 0, pPlayerState->fLeanAngle * 0.2f * -0.1f);
            VectorSet(armsAngles, fDelta * 0.30f, 0, pPlayerState->fLeanAngle * 0.2f * 1.1f);
        }

        VectorCopy(torsoAngles, pEntState->bone_angles[TORSO_TAG]);
        EulerToQuat(pEntState->bone_angles[TORSO_TAG], pEntState->bone_quat[TORSO_TAG]);

        VectorCopy(armsAngles, pEntState->bone_angles[ARMS_TAG]);
        EulerToQuat(pEntState->bone_angles[ARMS_TAG], pEntState->bone_quat[ARMS_TAG]);
    }
}

// Used to set arms angles accordingly, calculated client-side
// Without it, the arms will look like it has latency
void PmoveAdjustAngleSettings_Client(
    vec_t *vViewAngles, vec_t *vAngles, playerState_t *pPlayerState, entityState_t *pEntState
)
{
    vec3_t torsoAngles;
    int    i;

    if (pPlayerState->pm_type == PM_DEAD) {
        for (i = 0; i < NUM_BONE_CONTROLLERS; i++) {
            VectorClear(pEntState->bone_angles[i]);
            QuatClear(pEntState->bone_quat[i]);
        }
    } else if (pPlayerState->pm_type == PM_CLIMBWALL) {
        vec3_t headAngles;

        PmoveAdjustViewAngleSettings_OnLadder(vViewAngles, vAngles, pPlayerState, pEntState);
        VectorSet(torsoAngles, AngleMod(vViewAngles[0]), 0.0, pPlayerState->fLeanAngle * 0.7);

        if (torsoAngles[0] > 180.0) {
            torsoAngles[0] -= 180.0;
        }

        torsoAngles[0] += 8.0;

        VectorClear(pEntState->bone_angles[TORSO_TAG]);
        QuatClear(pEntState->bone_quat[TORSO_TAG]);
        VectorClear(pEntState->bone_angles[PELVIS_TAG]);
        QuatClear(pEntState->bone_quat[PELVIS_TAG]);

        VectorCopy(torsoAngles, pEntState->bone_angles[ARMS_TAG]);
        EulerToQuat(pEntState->bone_angles[ARMS_TAG], pEntState->bone_quat[ARMS_TAG]);

        // head angles
        AnglesSubtract(vViewAngles, vAngles, headAngles);
        headAngles[0] *= 0.5;
        AnglesSubtract(headAngles, torsoAngles, headAngles);
        VectorCopy(headAngles, pEntState->bone_angles[HEAD_TAG]);
        EulerToQuat(pEntState->bone_angles[HEAD_TAG], pEntState->bone_quat[HEAD_TAG]);
    } else {
        // Clear the head, torso and pelvis
        VectorClear(pEntState->bone_angles[HEAD_TAG]);
        QuatClear(pEntState->bone_quat[HEAD_TAG]);
        VectorClear(pEntState->bone_angles[TORSO_TAG]);
        QuatClear(pEntState->bone_quat[TORSO_TAG]);
        VectorClear(pEntState->bone_angles[PELVIS_TAG]);
        QuatClear(pEntState->bone_quat[PELVIS_TAG]);

        VectorSet(vAngles, 0, AngleMod(vViewAngles[1]), 0);
        VectorSet(torsoAngles, AngleMod(vViewAngles[0]), 0, pPlayerState->fLeanAngle * 0.7);

        if (torsoAngles[0] > 180.0) {
            torsoAngles[0] -= 360.0;
        }

        torsoAngles[0] += 8.0;
        VectorCopy(torsoAngles, pEntState->bone_angles[ARMS_TAG]);
        EulerToQuat(pEntState->bone_angles[ARMS_TAG], pEntState->bone_quat[ARMS_TAG]);
    }
}
