/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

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
// cl.input.c  -- builds an intended movement command to send to the server

#include "client.h"
#include "cl_ui.h"

unsigned	frame_msec;
int			old_com_frameTime;

/*
===============================================================================

KEY BUTTONS

Continuous button event tracking is complicated by the fact that two different
input sources (say, mouse button 1 and the control key) can both press the
same button, but the button should only be released when both of the
pressing key have been released.

When a key event issues a button command (+forward, +attackprimary, etc), it appends
its key number as argv(1) so it can be matched up with the release.

argv(2) will be set to the time the event happened, which allows exact
control even at low framerates when the down and up events may both get qued
at the same time.

===============================================================================
*/


kbutton_t	in_left, in_right, in_forward, in_back;
kbutton_t	in_lookup, in_lookdown, in_moveleft, in_moveright;
kbutton_t	in_strafe, in_speed;

qboolean	in_guimouse;

kbutton_t	in_up, in_down;
kbutton_t	in_peek;      // [HZM padlean] +peek: the left stick leans / rises / ducks while it is held

#ifdef USE_VOIP
kbutton_t	in_voiprecord;
#endif

kbutton_t	in_buttons[16];

qboolean	in_mlooking;

void IN_ToggleMouse( void ) {
	if( in_guimouse )
	{
		IN_MouseOff();
	}
	else
	{
		IN_MouseOn();
	}
}

void IN_MouseOn( void ) {
	if( !in_guimouse )
	{
		for( int k = 0; k <= K_MWHEELUP; k++ )
		{
			if( keys[ k ].down )
			{
				CL_KeyEvent( k, qfalse, 0 );
			}
		}
	}

	in_guimouse = qtrue;
}

/*
HZM coop [bug-14774] the menus look at the mouse buttons once per frame. A press and its release inside one long frame (a page
of gun models loading, a music change) cancelled out before the menu looked, and the click was lost. Every change of a button is
kept here with the place where it was made; UI_Update takes one per frame until none is left, then reads the live state again.
*/
#define UI_BUTTON_QUEUE 32
static struct {
	int				x, y;
	unsigned int	buttons;
} s_uiButtons[UI_BUTTON_QUEUE];
static int s_uiButtonsNum;

void CL_UIQueueMouseButtons( void ) {
	if ( !in_guimouse || s_uiButtonsNum >= UI_BUTTON_QUEUE ) {
		return;
	}
	s_uiButtons[s_uiButtonsNum].x = cl.mousex;
	s_uiButtons[s_uiButtonsNum].y = cl.mousey;
	s_uiButtons[s_uiButtonsNum].buttons = cl.mouseButtons;
	s_uiButtonsNum++;
}

qboolean CL_UINextMouseButtons( int *x, int *y, unsigned int *buttons ) {
	if ( !in_guimouse || !s_uiButtonsNum ) {
		return qfalse;
	}
	*x = s_uiButtons[0].x;
	*y = s_uiButtons[0].y;
	*buttons = s_uiButtons[0].buttons;
	s_uiButtonsNum--;
	memmove( s_uiButtons, s_uiButtons + 1, s_uiButtonsNum * sizeof( s_uiButtons[0] ) );
	return qtrue;
}

void IN_MouseOff( void ) {
	in_guimouse = qfalse;
	s_uiButtonsNum = 0;	// a click left over from the closed menu must not reach the next one
}

void IN_MLookDown( void ) {
	in_mlooking = qtrue;
}

void IN_MLookUp( void ) {
	in_mlooking = qfalse;
	if ( !cl_freelook->integer ) {
		IN_CenterView ();
	}
}

void IN_KeyDown( kbutton_t *b ) {
	int		k;
	char	*c;

	c = Cmd_Argv(1);
	if ( c[0] ) {
		k = atoi(c);
	} else {
		k = -1;		// typed manually at the console for continuous down
	}

	if ( k == b->down[0] || k == b->down[1] ) {
		return;		// repeating key
	}

	if ( !b->down[0] ) {
		b->down[0] = k;
	} else if ( !b->down[1] ) {
		b->down[1] = k;
	} else {
		Com_Printf ("Three keys down for a button!\n");
		return;
	}

	if ( b->active ) {
		return;		// still down
	}

	// save timestamp for partial frame summing
	c = Cmd_Argv(2);
	b->downtime = atoi(c);

	b->active = qtrue;
	b->wasPressed = qtrue;
}

void IN_KeyUp( kbutton_t *b ) {
	int		k;
	char	*c;
	unsigned	uptime;

	c = Cmd_Argv(1);
	if ( c[0] ) {
		k = atoi(c);
	} else {
		// typed manually at the console, assume for unsticking, so clear all
		b->down[0] = b->down[1] = 0;
		b->active = qfalse;
		return;
	}

	if ( b->down[0] == k ) {
		b->down[0] = 0;
	} else if ( b->down[1] == k ) {
		b->down[1] = 0;
	} else {
		return;		// key up without coresponding down (menu pass through)
	}
	if ( b->down[0] || b->down[1] ) {
		return;		// some other key is still holding it down
	}

	b->active = qfalse;

	// save timestamp for partial frame summing
	c = Cmd_Argv(2);
	uptime = atoi(c);
	if ( uptime ) {
		b->msec += uptime - b->downtime;
	} else {
		b->msec += frame_msec / 2;
	}

	b->active = qfalse;
}



/*
===============
CL_KeyState

Returns the fraction of the frame that the key was down
===============
*/
float CL_KeyState( kbutton_t *key ) {
	float		val;
	int			msec;

	msec = key->msec;
	key->msec = 0;

	if ( key->active ) {
		// still down
		if ( !key->downtime ) {
			msec = com_frameTime;
		} else {
			msec += com_frameTime - key->downtime;
		}
		key->downtime = com_frameTime;
	}

#if 0
	if (msec) {
		Com_Printf ("%i ", msec);
	}
#endif

	val = (float)msec / frame_msec;
	if ( val < 0 ) {
		val = 0;
	}
	if ( val > 1 ) {
		val = 1;
	}

	return val;
}



void IN_PeekDown(void) {IN_KeyDown(&in_peek);}
void IN_PeekUp(void) {IN_KeyUp(&in_peek);}
void IN_UpDown(void) {IN_KeyDown(&in_up);}
void IN_UpUp(void) {IN_KeyUp(&in_up);}
void IN_DownDown(void) {IN_KeyDown(&in_down);}
void IN_DownUp(void) {IN_KeyUp(&in_down);}
void IN_LeftDown(void) {IN_KeyDown(&in_left);}
void IN_LeftUp(void) {IN_KeyUp(&in_left);}
void IN_RightDown(void) {IN_KeyDown(&in_right);}
void IN_RightUp(void) {IN_KeyUp(&in_right);}
void IN_ForwardDown(void) {IN_KeyDown(&in_forward);}
void IN_ForwardUp(void) {IN_KeyUp(&in_forward);}
void IN_BackDown(void) {IN_KeyDown(&in_back);}
void IN_BackUp(void) {IN_KeyUp(&in_back);}
void IN_LookupDown(void) {IN_KeyDown(&in_lookup);}
void IN_LookupUp(void) {IN_KeyUp(&in_lookup);}
void IN_LookdownDown(void) {IN_KeyDown(&in_lookdown);}
void IN_LookdownUp(void) {IN_KeyUp(&in_lookdown);}
void IN_MoveleftDown(void) {IN_KeyDown(&in_moveleft);}
void IN_MoveleftUp(void) {IN_KeyUp(&in_moveleft);}
void IN_MoverightDown(void) {IN_KeyDown(&in_moveright);}
void IN_MoverightUp(void) {IN_KeyUp(&in_moveright);}
void IN_AttackPrimaryDown(void) { IN_KeyDown(&in_buttons[0]);}
void IN_AttackPrimaryUp(void) { IN_KeyUp(&in_buttons[0]); }
void IN_AttackSecondaryDown(void) { IN_KeyDown(&in_buttons[1]); }
void IN_AttackSecondaryUp(void) { IN_KeyUp(&in_buttons[1]); }
void IN_UseDown(void) { IN_KeyDown(&in_buttons[3]); }
void IN_UseUp(void) { IN_KeyUp(&in_buttons[3]); }
void IN_LeanLeftDown(void) { IN_KeyDown(&in_buttons[4]); }
void IN_LeanLeftUp(void) { IN_KeyUp(&in_buttons[4]); }
void IN_LeanRightDown(void) { IN_KeyDown(&in_buttons[5]); }
void IN_LeanRightUp(void) { IN_KeyUp(&in_buttons[5]); }

void IN_SpeedDown(void) {IN_KeyDown(&in_speed);}
void IN_SpeedUp(void) {IN_KeyUp(&in_speed);}
void IN_StrafeDown(void) {IN_KeyDown(&in_strafe);}
void IN_StrafeUp(void) {IN_KeyUp(&in_strafe);}

#ifdef USE_VOIP
void IN_VoipRecordDown(void)
{
	IN_KeyDown(&in_voiprecord);
	Cvar_Set("cl_voipSend", "1");
}

void IN_VoipRecordUp(void)
{
	IN_KeyUp(&in_voiprecord);
	Cvar_Set("cl_voipSend", "0");
}
#endif

void IN_Button0Down(void) {IN_KeyDown(&in_buttons[0]);}
void IN_Button0Up(void) {IN_KeyUp(&in_buttons[0]);}
void IN_Button1Down(void) {IN_KeyDown(&in_buttons[1]);}
void IN_Button1Up(void) {IN_KeyUp(&in_buttons[1]);}
void IN_Button2Down(void) {IN_KeyDown(&in_buttons[2]);}
void IN_Button2Up(void) {IN_KeyUp(&in_buttons[2]);}
void IN_Button3Down(void) {IN_KeyDown(&in_buttons[3]);}
void IN_Button3Up(void) {IN_KeyUp(&in_buttons[3]);}
void IN_Button4Down(void) {IN_KeyDown(&in_buttons[4]);}
void IN_Button4Up(void) {IN_KeyUp(&in_buttons[4]);}
void IN_Button5Down(void) {IN_KeyDown(&in_buttons[5]);}
void IN_Button5Up(void) {IN_KeyUp(&in_buttons[5]);}
void IN_Button6Down(void) {IN_KeyDown(&in_buttons[6]);}
void IN_Button6Up(void) {IN_KeyUp(&in_buttons[6]);}
void IN_Button7Down(void) {IN_KeyDown(&in_buttons[7]);}
void IN_Button7Up(void) {IN_KeyUp(&in_buttons[7]);}
void IN_Button8Down(void) {IN_KeyDown(&in_buttons[8]);}
void IN_Button8Up(void) {IN_KeyUp(&in_buttons[8]);}
void IN_Button9Down(void) {IN_KeyDown(&in_buttons[9]);}
void IN_Button9Up(void) {IN_KeyUp(&in_buttons[9]);}
void IN_Button10Down(void) {IN_KeyDown(&in_buttons[10]);}
void IN_Button10Up(void) {IN_KeyUp(&in_buttons[10]);}
void IN_Button11Down(void) {IN_KeyDown(&in_buttons[11]);}
void IN_Button11Up(void) {IN_KeyUp(&in_buttons[11]);}
void IN_Button12Down(void) {IN_KeyDown(&in_buttons[12]);}
void IN_Button12Up(void) {IN_KeyUp(&in_buttons[12]);}
void IN_Button13Down(void) {IN_KeyDown(&in_buttons[13]);}
void IN_Button13Up(void) {IN_KeyUp(&in_buttons[13]);}
void IN_Button14Down(void) {IN_KeyDown(&in_buttons[14]);}
void IN_Button14Up(void) {IN_KeyUp(&in_buttons[14]);}
void IN_Button15Down(void) {IN_KeyDown(&in_buttons[15]);}
void IN_Button15Up(void) {IN_KeyUp(&in_buttons[15]);}

void IN_ButtonDown (void) {
	IN_KeyDown(&in_buttons[1]);}
void IN_ButtonUp (void) {
	IN_KeyUp(&in_buttons[1]);}

void IN_CenterView (void) {
	cl.viewangles[PITCH] = -SHORT2ANGLE(cl.snap.ps.delta_angles[PITCH]);
}


//==========================================================================

cvar_t	*cl_upspeed;
cvar_t	*cl_forwardspeed;
cvar_t	*cl_sidespeed;

cvar_t	*cl_yawspeed;
cvar_t	*cl_pitchspeed;

cvar_t	*cl_run;

cvar_t	*cl_anglespeedkey;


/*
================
CL_AdjustAngles

Moves the local angle positions
================
*/
void CL_AdjustAngles( void ) {
	float	speed;

	if ( in_speed.active ) {
		speed = 0.001 * cls.frametime * cl_anglespeedkey->value;
	} else {
		speed = 0.001 * cls.frametime;
	}

	if ( !in_strafe.active ) {
		cl.viewangles[YAW] -= speed*cl_yawspeed->value*CL_KeyState (&in_right);
		cl.viewangles[YAW] += speed*cl_yawspeed->value*CL_KeyState (&in_left);
	}

	cl.viewangles[PITCH] -= speed*cl_pitchspeed->value * CL_KeyState (&in_lookup);
	cl.viewangles[PITCH] += speed*cl_pitchspeed->value * CL_KeyState (&in_lookdown);
}

/*
================
CL_KeyMove

Sets the usercmd_t based on key states
================
*/
void CL_KeyMove( usercmd_t *cmd ) {
	int		movespeed;
	int		forward, side, up;

	forward = 0;
	side = 0;
	up = 0;
	movespeed = 127;
	if ( in_strafe.active ) {
		side += movespeed * CL_KeyState (&in_right);
		side -= movespeed * CL_KeyState (&in_left);
	}

	side += movespeed * CL_KeyState (&in_moveright);
	side -= movespeed * CL_KeyState (&in_moveleft);


	up += movespeed * CL_KeyState (&in_up);
	up -= movespeed * CL_KeyState (&in_down);

	forward += movespeed * CL_KeyState (&in_forward);
	forward -= movespeed * CL_KeyState (&in_back);

	cmd->forwardmove = ClampChar( forward );
	cmd->rightmove = ClampChar( side );
	cmd->upmove = ClampChar( up );
}

/*
=================
CL_GetMouseState
=================
*/
void CL_GetMouseState( int *x, int *y, unsigned int *buttons )
{
	if( x )
		*x = cl.mousex;

	if( y )
		*y = cl.mousey;

	if( buttons )
	{
		if( in_guimouse ) {
			*buttons = cl.mouseButtons;
		} else {
			*buttons = 0;
		}
	}
}

/*
=================
CL_SetMousePos
=================
*/
void CL_SetMousePos( int x, int y )
{
	cl.mousex = x;
	cl.mousey = y;
	IN_SetMousePosition( x, y );
}

/*
=================
CL_PadMoveCursor

[gamepad-next] the gamepad's menu cursor: move the UI cursor by (dx, dy) pixels, clamped to the screen.
=================
*/
void CL_PadMoveCursor( int dx, int dy )
{
	int x = cl.mousex + dx, y = cl.mousey + dy;

	if ( x < 0 ) x = 0;
	if ( y < 0 ) y = 0;
	if ( x > cls.glconfig.vidWidth ) x = cls.glconfig.vidWidth;
	if ( y > cls.glconfig.vidHeight ) y = cls.glconfig.vidHeight;
	CL_SetMousePos( x, y );
}

/*
=================
CL_MouseEvent
=================
*/
/*
[v1.10.46] WEAPON / ABILITY WHEEL (cgame cg_wheel.c draws it; user: "a weapon wheel out of tab ... for both controller and mouse/keyboard").
While cgame holds cg_wheelOpen 1, mouse motion and the right stick aim a pointer instead of turning the view: the pointer lives
here (s_wheelX / s_wheelY, a vector of at most WHEEL_R) and is published as cl_wheelX / cl_wheelY for cgame to pick a slice.
*/
#define WHEEL_R 120.0f
static float s_wheelX, s_wheelY;
static int   s_wheelWasOpen;

static qboolean CL_WheelOpen( void ) {
	static cvar_t *open = NULL;
	if ( !open ) {
		open = Cvar_Get( "cg_wheelOpen", "0", 0 );
	}
	if ( !open->integer ) {
		s_wheelWasOpen = 0;
		return qfalse;
	}
	// a menu, the console or a disconnect took over: close it so the view can never stay frozen
	if ( clc.state != CA_ACTIVE || ( Key_GetCatcher() & ( KEYCATCH_UI | KEYCATCH_CONSOLE ) ) ) {
		Cvar_Set( "cg_wheelOpen", "0" );
		s_wheelWasOpen = 0;
		return qfalse;
	}
	if ( !s_wheelWasOpen ) {
		s_wheelWasOpen = 1;
		s_wheelX = s_wheelY = 0.0f;
		Cvar_Set( "cl_wheelX", "0" );
		Cvar_Set( "cl_wheelY", "0" );
	}
	return qtrue;
}

static void CL_WheelPublish( void ) {
	float l = sqrtf( s_wheelX * s_wheelX + s_wheelY * s_wheelY );
	if ( l > WHEEL_R ) {
		s_wheelX *= WHEEL_R / l;
		s_wheelY *= WHEEL_R / l;
	}
	Cvar_Set( "cl_wheelX", va( "%.1f", s_wheelX ) );
	Cvar_Set( "cl_wheelY", va( "%.1f", s_wheelY ) );
}

void CL_MouseEvent( int dx, int dy, int time ) {
	// HZM coop - demo editor timeline: its cursor takes the mouse while it is up
	if ( !in_guimouse && CL_DemoEd_CursorMouse( dx, dy ) ) {
		return;
	}
	if ( !in_guimouse && CL_WheelOpen() ) {
		s_wheelX += dx * 0.6f;
		s_wheelY += dy * 0.6f;
		CL_WheelPublish();
		return;
	}
	if( in_guimouse )
	{
		cl.mousex += dx;
		cl.mousey += dy;

		if( cl.mousex < 0 )
			cl.mousex = 0;

		if( cl.mousex > cls.glconfig.vidWidth )
			cl.mousex = cls.glconfig.vidWidth;

		if( cl.mousey < 0 )
			cl.mousey = 0;

		if( cl.mousey > cls.glconfig.vidHeight )
			cl.mousey = cls.glconfig.vidHeight;
	}
	else if ( !paused->integer )
	{
		cl.mouseDx[cl.mouseIndex] += dx;
		cl.mouseDy[cl.mouseIndex] += dy;
	}
}

/*
=================
CL_JoystickEvent

Joystick values stay set until changed
=================
*/
void CL_JoystickEvent( int axis, int value, int time ) {
	if ( axis < 0 || axis >= MAX_JOYSTICK_AXIS ) {
		Com_Error( ERR_DROP, "CL_JoystickEvent: bad axis %i", axis );
	}
	cl.joystickAxis[axis] = value;
}

/*
=================
CL_UpdateMouse

Added in OPM
Update mouse position with absolute position (relative to the window)
when the UI catcher is active.
=================
*/
void CL_UpdateMouse() {
    if (!(Key_GetCatcher() & KEYCATCH_UI)) {
        return;
    }

    if (IN_IsCursorActive()) {
        // If it's grabbed, don't use absolute position
        return;
    }

    if (com_unfocused->integer) {
        // Ignore updates when unfocused
        return;
    }

    IN_GetMousePosition(&cl.mousex, &cl.mousey);
}

/*
=================
CL_MousePosEvent

HZM coop [bug-14774]: where the mouse was when the button event after this one was made. The pointer can be somewhere else by
the time a long frame ends; the click belongs to this place. Same rules as CL_UpdateMouse, which reads the live place, but also for the click that gives the window its focus.
=================
*/
void CL_MousePosEvent( int x, int y ) {
    if (!in_guimouse || !(Key_GetCatcher() & KEYCATCH_UI) || IN_IsCursorActive()) {
        return;
    }

    cl.mousex = x;
    cl.mousey = y;
}

/*
=================
CL_JoystickMove
=================
*/
// [controller feel] shape a raw analog LOOK axis. cl.joystickAxis is the dead-zone-ramped value in
// [-32767,32767]. Apply an outer dead-zone (saturate near max) then a response-curve exponent, keeping the
// sign. joy_response 1.0 + joy_outerThreshold 0.0 = the old linear passthrough, so nothing changes unless
// the player tunes it. A curve (>1) gives finer control near centre and full speed at the edge.
static float CL_PadLookCurve( float v ) {
	float mag = ( v < 0 ? -v : v ) / 32767.0f;   // 0..1
	if ( mag <= 0.0f ) {
		return 0.0f;
	}
	if ( mag > 1.0f ) {
		mag = 1.0f;
	}
	if ( joy_outerThreshold ) {
		float o = joy_outerThreshold->value;
		if ( o > 0.0f && o < 0.9f && mag > ( 1.0f - o ) ) {
			mag = 1.0f;
		}
	}
	{
		int curve = joy_curve ? joy_curve->integer : 1;

		if ( curve == 2 ) {
			mag = mag * mag * ( 3.0f - 2.0f * mag );          // dynamic: gentle start, quick finish (smoothstep)
		} else if ( curve == 1 && joy_response && joy_response->value > 1.0f ) {
			mag = powf( mag, joy_response->value );           // exponential
		}                                                     // 0 = linear
	}
	return ( v < 0 ? -mag : mag ) * 32767.0f;
}

void CL_JoystickMove( usercmd_t *cmd ) {
	float	anglespeed;

	// [controller feel] LOOK axes (yaw/pitch) get the response curve + a look-sensitivity scale, including the
	// cgame ADS/zoom slowdown (mirrors CL_MouseMove so aiming down sights slows the stick too). MOVE axes
	// (side/forward/up) stay linear so movement is unaffected.
	float lookScale = ( coop_padLookScale && coop_padLookScale->value > 0.0f ) ? coop_padLookScale->value : 1.0f;
	if ( cge && !UI_MenuActive() && cge->CG_SensitivityScale() >= 0.0 ) {
		lookScale *= cge->CG_SensitivityScale();
	}

	// [gamepad-next] per-axis speed, ADS multiplier, acceleration while the stick is held fully over, invert Y
	float accelMul = 1.0f;
	{
		static float accelHold;
		float        lmag = fabsf( (float)cl.joystickAxis[j_yaw_axis->integer] );
		float        pmag = fabsf( (float)cl.joystickAxis[j_pitch_axis->integer] );

		if ( pmag > lmag ) lmag = pmag;
		lmag /= 32767.0f;
		if ( joy_accel && joy_accel->integer && lmag > 0.85f ) {
			accelHold += cls.frametime * 0.001f;
		} else {
			accelHold = 0.0f;
		}
		if ( joy_accel && joy_accel->integer ) {
			float t = joy_accelTime ? joy_accelTime->value : 0.6f;
			float ramp = ( t > 0.01f ) ? ( accelHold / t ) : 1.0f;
			float mx = joy_accelMax ? joy_accelMax->value : 1.5f;

			if ( ramp > 1.0f ) ramp = 1.0f;
			if ( mx < 1.0f ) mx = 1.0f;
			accelMul = 1.0f + ( mx - 1.0f ) * ramp;
		}
	}
	if ( in_buttons[13].active && joy_adsScale && joy_adsScale->value > 0.0f ) {
		lookScale *= joy_adsScale->value;
	}
	// [v1.10.47] aim friction: cgame (CG_PadAimAssist) says how near the reticle is to a live enemy; the stick turns slower over him.
	// Eased in and out (~12/s) so crossing a target never jerks. joy_aimAssist 0 = off; strength 0.40 from the hip, 0.55 aiming down sights.
	{
		static cvar_t *assist = NULL, *tgt = NULL, *strH = NULL, *strA = NULL;
		static float   ease;
		float          want = 0.0f, k;
		if ( !assist ) {
			assist = Cvar_Get( "joy_aimAssist", "1", CVAR_ARCHIVE );
			tgt    = Cvar_Get( "cl_padAimTarget", "0", 0 );
			strH   = Cvar_Get( "joy_aimFriction", "0.40", CVAR_ARCHIVE );
			strA   = Cvar_Get( "joy_aimFrictionAds", "0.55", CVAR_ARCHIVE );
		}
		if ( assist->integer ) {
			want = tgt->value;
		}
		k = cls.frametime * 0.012f;
		if ( k > 1.0f ) k = 1.0f;
		ease += ( want - ease ) * k;
		{
			float st = in_buttons[13].active ? strA->value : strH->value;
			if ( st < 0.0f ) st = 0.0f;
			if ( st > 0.8f ) st = 0.8f;
			lookScale *= 1.0f - st * ease;
		}
	}
	lookScale *= accelMul;
	// no turn boost while the reticle is on someone - the boost is for swinging round, not for settling on a target
	if ( accelMul > 1.0f ) {
		static cvar_t *tgt2 = NULL;
		if ( !tgt2 ) tgt2 = Cvar_Get( "cl_padAimTarget", "0", 0 );
		if ( tgt2->value > 0.3f ) lookScale /= accelMul;
	}
	float yaw     = j_yaw->value     * CL_PadLookCurve( cl.joystickAxis[j_yaw_axis->integer] )   * lookScale * ( joy_lookX ? joy_lookX->value : 1.0f );
	float right   = j_side->value    * cl.joystickAxis[j_side_axis->integer];
	float forward = j_forward->value * cl.joystickAxis[j_forward_axis->integer];
	float pitch   = j_pitch->value   * CL_PadLookCurve( cl.joystickAxis[j_pitch_axis->integer] ) * lookScale * ( joy_lookY ? joy_lookY->value : 1.0f ) * ( ( joy_invertY && joy_invertY->integer ) ? -1.0f : 1.0f );
	float up      = j_up->value      * cl.joystickAxis[j_up_axis->integer];

	// [v1.10.46] wheel open: the right stick points at a slice (its deflection IS the pointer) and the view holds still
	if ( CL_WheelOpen() ) {
		float sx = (float)cl.joystickAxis[j_yaw_axis->integer] / 32767.0f, sy = (float)cl.joystickAxis[j_pitch_axis->integer] / 32767.0f;
		if ( sx * sx + sy * sy > 0.16f ) {
			s_wheelX = sx * WHEEL_R;
			s_wheelY = sy * WHEEL_R;
			CL_WheelPublish();
		}
		yaw   = 0.0f;
		pitch = 0.0f;
	}

	if ( in_speed.active ^ cl_run->integer ) {
		cmd->buttons |= BUTTON_RUN;
	}

	if ( in_speed.active ) {
		anglespeed = 0.001 * cls.frametime * cl_anglespeedkey->value;
	} else {
		anglespeed = 0.001 * cls.frametime;
	}

	if ( !in_strafe.active ) {
		cl.viewangles[YAW] += anglespeed * yaw;
		cmd->rightmove = ClampChar( cmd->rightmove + (int)right );
	} else {
		cl.viewangles[YAW] += anglespeed * right;
		cmd->rightmove = ClampChar( cmd->rightmove + (int)yaw );
	}

	if ( in_mlooking ) {
		cl.viewangles[PITCH] += anglespeed * forward;
		cmd->forwardmove = ClampChar( cmd->forwardmove + (int)pitch );
	} else {
		cl.viewangles[PITCH] += anglespeed * pitch;
		cmd->forwardmove = ClampChar( cmd->forwardmove + (int)forward );
	}

	cmd->upmove = ClampChar( cmd->upmove + (int)up );
}

/*
=================
CL_PadPeekWanted / CL_PadPeek

[HZM padlean] MOH Airborne style aiming: while the peek modifier is held (joy_stickPeek 1: +peek, default; 2: ADS +button13 = Airborne style) with the pad as the last-used device, the LEFT
stick peeks instead of walking. Left / right = lean, proportional to the deflection (the existing BUTTON_LEAN_*
commands, pulsed against the replicated ps.fLeanAngle so the angle follows the stick); up = rise (stand from a crouch);
down = duck. Everything is sent as ordinary lean buttons / upmove, so it is predicted and networked exactly like the keys.
Off for: keyboard / mouse (in_padActive 0), joy_stickPeek 0, mounted guns and vehicles (PMF_TURRET), cover (PMF_COOP_COVER:
the cover code owns lean and the stick shuffles along the wall), prone, dead, menus.
=================
*/
qboolean CL_PadPeekWanted( void ) {
	if ( !joy_stickPeek || joy_stickPeek->integer < 1 || !cge ) {
		return qfalse;
	}
	if ( !Cvar_VariableIntegerValue( "in_padActive" ) ) {
		return qfalse;
	}
	if ( joy_stickPeek->integer == 1 ? !in_peek.active : !in_buttons[13].active ) {   // 1 = +peek held, 2 = ADS held
		return qfalse;
	}
	if ( clc.state != CA_ACTIVE || UI_MenuActive() || UI_ConsoleIsOpen() ) {
		return qfalse;
	}
	if ( cl.snap.ps.pm_flags & ( PMF_TURRET | PMF_COOP_COVER | PMF_VIEW_PRONE | PMF_SPECTATING | PMF_INTERMISSION ) ) {
		return qfalse;
	}
	if ( Cvar_VariableIntegerValue( "coop_coverType" ) != 0 ) {   // server-pushed cover state (0 none / 1 wall / 2 low)
		return qfalse;
	}
	if ( cl.snap.ps.stats[STAT_HEALTH] <= 0 ) {
		return qfalse;
	}
	return qtrue;
}

static float pk_sy;                // smoothed left-stick Y, shared with CL_PadStance

static void CL_PadPeek( usercmd_t *cmd ) {
	static float sx;              // smoothed stick X
	static float est;             // local model of ps.fLeanAngle (what pmove makes of the buttons WE send)
	static int   estOff;          // ms the model has disagreed with the snapshot by more than a few degrees
	float        dt = cls.frametime * 0.001f, k, x, y, want, cur, err;
	const float  leanMax = 45.0f, db = 1.5f;

	if ( !in_padPeek ) {
		sx = pk_sy = 0.0f;
		est = cl.snap.ps.fLeanAngle;
		estOff = 0;
		return;
	}
	if ( dt > 0.1f ) dt = 0.1f;
	k = 1.0f - expf( -dt / 0.06f );              // ~60 ms smoothing
	sx += ( in_padStick[0] - sx ) * k;
	pk_sy += ( in_padStick[1] - pk_sy ) * k;
	x = sx;
	y = pk_sy;

	// vertical: down = duck, up = rise / stand. Wins when it is the dominant, clearly pushed axis.
	if ( fabsf( y ) > 0.45f && fabsf( y ) >= fabsf( x ) ) {
		// the stance itself (duck / rise / restore) is CL_PadStance's job: crouch is a TOGGLE on the press edge in the statemap
		cmd->buttons &= ~( BUTTON_LEAN_LEFT | BUTTON_LEAN_RIGHT );
		est -= est * dt * 8.5f;   // no lean button: the model recovers like pmove
		if ( Cvar_VariableIntegerValue( "joy_peekDebug" ) ) {
			Com_Printf( "^~^~^ PADPEEK x %.2f y %.2f want 0.0 cur %.1f snap %.1f btn 0 up %d pmf 0x%x ct %d cs %d cv %d\n", x, y, est, cl.snap.ps.fLeanAngle, cmd->upmove, (unsigned)cl.snap.ps.pm_flags, Cvar_VariableIntegerValue( "coop_coverType" ), Cvar_VariableIntegerValue( "coop_coverSide" ), Cvar_VariableIntegerValue( "coop_coverView" ) );
		}
		return;
	}
	// horizontal: lean toward x * leanMax. pmove ramps toward the max while a lean button is held and recovers to 0 when
	// none is, so pulse the button against the snapshot's lean angle (dead band + hysteresis = no chatter).
	want = ( fabsf( x ) < 0.12f ) ? 0.0f : x * leanMax;
	// The snapshot angle is a round trip old: bang-bang control against it swings +-25 deg at 100 ms of lag. So steer on a
	// local model that integrates the exact pmove lean ramp (bg_pmove.cpp: toward +-leanMax at leanAdd 6 /s with a button
	// held, back to 0 at 8.5 /s without) for the commands we send, and only resync it when the snapshot disagrees for 400 ms.
	cur = est;
	if ( dt < 0.001f ) dt = 0.001f;
	err = want - cur;
	cmd->buttons &= ~( BUTTON_LEAN_LEFT | BUTTON_LEAN_RIGHT );
	if ( want != 0.0f ) {
		if ( err < -db ) {
			cmd->buttons |= BUTTON_LEAN_LEFT;
		} else if ( err > db ) {
			cmd->buttons |= BUTTON_LEAN_RIGHT;
		}
	}
	// advance the model with the button just chosen (the same step pmove will take for this command)
	if ( cmd->buttons & BUTTON_LEAN_LEFT ) {
		est += dt * ( -leanMax - est ) * 6.0f;
	} else if ( cmd->buttons & BUTTON_LEAN_RIGHT ) {
		est += dt * ( leanMax - est ) * 6.0f;
	} else {
		est -= est * dt * 8.5f;
	}
	if ( fabsf( est - cl.snap.ps.fLeanAngle ) > 8.0f ) {
		estOff += (int)( dt * 1000.0f );
		if ( estOff > 400 ) {
			est    = cl.snap.ps.fLeanAngle;
			estOff = 0;
		}
	} else {
		estOff = 0;
	}
	if ( Cvar_VariableIntegerValue( "joy_peekDebug" ) ) {
		Com_Printf( "^~^~^ PADPEEK x %.2f y %.2f want %.1f cur %.1f snap %.1f btn %d up %d pmf 0x%x ct %d cs %d cv %d\n", x, y, want, est, cl.snap.ps.fLeanAngle, ( cmd->buttons >> 4 ) & 3, cmd->upmove, (unsigned)cl.snap.ps.pm_flags, Cvar_VariableIntegerValue( "coop_coverType" ), Cvar_VariableIntegerValue( "coop_coverSide" ), Cvar_VariableIntegerValue( "coop_coverView" ) );
	}
}


/*
=================
CL_PadStance

[HZM padlean] The stance half of the peek. Crouch is a TOGGLE on the press edge in the legs statemap (player.cpp
CoopCrouchSignal): a press from standing crouches at once; a press from a crouch is held back until it is known
whether it is a tap (stands on release) or a hold of coop_proneHold (0.5 s: prone). So the stick never HOLDS the
crouch input: every stance change is a ~120 ms tap, which can never become prone.
  - the stance the stick started from is recorded when it first leaves the vertical neutral zone;
  - stick down wants ducked, stick up wants standing, back in neutral (or the peek modifier released) wants the
    recorded stance again; a tap is sent whenever the snapshot stance differs (with a guard of one round trip);
  - while engaged the crouch KEY is ignored (stick up overrides a held crouch key).
Cover / prone / turret / dead: disengaged, nothing is sent.
=================
*/
static void CL_PadStance( usercmd_t *cmd ) {
	static int engaged, s0, zone, nextTap, pulseEnd, tries;
	const int  now = Sys_Milliseconds();
	const int  pmf = cl.snap.ps.pm_flags;
	const int  ducked = ( pmf & PMF_DUCKED ) ? 1 : 0;
	int        nz = zone, target, guard;
	float      y = pk_sy;

	if ( clc.state != CA_ACTIVE || cl.snap.ps.stats[STAT_HEALTH] <= 0
	     || ( pmf & ( PMF_VIEW_PRONE | PMF_TURRET | PMF_COOP_COVER | PMF_SPECTATING | PMF_INTERMISSION ) )
	     || Cvar_VariableIntegerValue( "coop_coverType" ) != 0 ) {
		engaged = 0;
		zone    = 0;
		pulseEnd = 0;
		return;
	}
	if ( in_padPeek ) {
		if ( y > 0.45f ) {
			nz = 1;
		} else if ( y < -0.45f ) {
			nz = -1;
		} else if ( fabsf( y ) < 0.3f ) {
			nz = 0;
		}
	} else {
		nz = 0;
	}
	if ( !engaged && in_padPeek && nz != 0 ) {
		engaged = 1;
		s0      = ducked;
		tries   = 0;
		nextTap = now + 80;                   // a few commands of upmove 0 first, so the first tap is a fresh press edge (a held key was -127)
		if ( Cvar_VariableIntegerValue( "joy_peekDebug" ) ) {
			Com_Printf( "^~^~^ PADSTANCE engage start=%s\n", s0 ? "ducked" : "standing" );
		}
	}
	zone = nz;
	if ( !engaged ) {
		return;
	}
	target = ( zone == 1 ) ? 1 : ( zone == -1 ) ? 0 : s0;
	guard  = cl.snap.ping * 2 + 300;
	if ( guard < 450 ) {
		guard = 450;
	}
	cmd->upmove = 0;                      // keys ignored while engaged
	if ( pulseEnd > now ) {
		cmd->upmove = -127;
	} else if ( ducked != target ) {
		if ( now >= nextTap ) {
			if ( tries >= 4 ) {
				engaged = 0;              // the stance will not change (no headroom, in the air): give up
				return;
			}
			cmd->upmove = -127;
			pulseEnd    = now + 120;
			nextTap     = now + guard;
			tries++;
			if ( Cvar_VariableIntegerValue( "joy_peekDebug" ) ) {
				Com_Printf( "^~^~^ PADSTANCE tap have=%s want=%s try %d zone %d\n", ducked ? "ducked" : "standing", target ? "ducked" : "standing", tries, zone );
			}
		}
	} else {
		tries = 0;
		if ( zone == 0 ) {
			engaged = 0;
			if ( Cvar_VariableIntegerValue( "joy_peekDebug" ) ) {
				Com_Printf( "^~^~^ PADSTANCE restored %s\n", ducked ? "ducked" : "standing" );
			}
		}
	}
}

// HZM coop - THIRD-PERSON FREE CAM mouse routing. These are the (previously vestigial - nothing in the
// engine ever wrote them) client camera-look globals from cl_main.cpp that the cgame already reads every
// frame through cgi.get_camera_offset() in CG_OffsetThirdPersonView. While the cgame flags the free cam
// as owning the mouse (cg_freecamCapture, written once per frame by CG_UpdateFreecam in cg_view.c), mouse
// deltas accumulate HERE instead of turning cl.viewangles - so the character keeps its facing (usercmd
// angles freeze) while the chase camera orbits. DEPLOY NOTE: this exe change ships as a PAIR with the
// matching cgame.dll (the cgame applies/eases the orbit and owns the capture cvar).
extern qboolean camera_active;
extern vec3_t   camera_offset;

/*
=================
CL_MouseMove
=================
*/
void CL_MouseMove( usercmd_t *cmd ) {
	float	mx, my;
	float	cgameSensitivity;

	// allow mouse smoothing
	if (m_filter->integer)
	{
		mx = (cl.mouseDx[0] + cl.mouseDx[1]) * 0.5f;
		my = (cl.mouseDy[0] + cl.mouseDy[1]) * 0.5f;
	}
	else
	{
		mx = cl.mouseDx[cl.mouseIndex];
		my = cl.mouseDy[cl.mouseIndex];
	}

	cl.mouseIndex ^= 1;
	cl.mouseDx[cl.mouseIndex] = 0;
	cl.mouseDy[cl.mouseIndex] = 0;

    if (mx == 0.0f && my == 0.0f)
        return;

	if (cl_mouseAccel->value != 0.0f)
	{
		if(cl_mouseAccelStyle->integer == 0)
		{
			float accelSensitivity;
			float rate;
			
			rate = sqrt(mx * mx + my * my) / (float) frame_msec;

			accelSensitivity = cl_sensitivity->value + rate * cl_mouseAccel->value;
			mx *= accelSensitivity;
			my *= accelSensitivity;
			
			if(cl_showMouseRate->integer)
				Com_Printf("rate: %f, accelSensitivity: %f\n", rate, accelSensitivity);
		}
		else
		{
			float rate[2];
			float power[2];

			// sensitivity remains pretty much unchanged at low speeds
			// cl_mouseAccel is a power value to how the acceleration is shaped
			// cl_mouseAccelOffset is the rate for which the acceleration will have doubled the non accelerated amplification
			// NOTE: decouple the config cvars for independent acceleration setup along X and Y?

			rate[0] = fabs(mx) / (float) frame_msec;
			rate[1] = fabs(my) / (float) frame_msec;
			power[0] = powf(rate[0] / cl_mouseAccelOffset->value, cl_mouseAccel->value);
			power[1] = powf(rate[1] / cl_mouseAccelOffset->value, cl_mouseAccel->value);

			mx = cl_sensitivity->value * (mx + ((mx < 0) ? -power[0] : power[0]) * cl_mouseAccelOffset->value);
			my = cl_sensitivity->value * (my + ((my < 0) ? -power[1] : power[1]) * cl_mouseAccelOffset->value);

			if(cl_showMouseRate->integer)
				Com_Printf("ratex: %f, ratey: %f, powx: %f, powy: %f\n", rate[0], rate[1], power[0], power[1]);
		}
	}
	else
	{
		mx *= cl_sensitivity->value;
		my *= cl_sensitivity->value;
	}

	// HZM coop - demo editor free camera: the recorded player's zoom must never change how it turns
	if ( CL_DemoEd_MouseLook( mx, my ) ) {
		return;
	}

	cgameSensitivity = 1.0f;
	if( cge && !UI_MenuActive() )
	{
		if( cge->CG_SensitivityScale() >= 0.0 ) {
			cgameSensitivity = cge->CG_SensitivityScale();
		}
	}

	mx *= cgameSensitivity;
	my *= cgameSensitivity;

	cmd->buttons |= BUTTON_ANY;

	// HZM coop - THIRD-PERSON FREE CAM: when the cgame owns the mouse (free orbit around the character),
	// route the deltas into the camera_offset orbit accumulator and leave cl.viewangles untouched. The
	// full sensitivity chain (accel / cl_sensitivity / cgame scale) is already folded into mx/my above,
	// and m_yaw/m_pitch below match the normal look feel exactly (including pitch invert). The total
	// orbit pitch (frozen aim pitch + orbit offset) is clamped to +/-85 so the camera never flips over
	// the poles; yaw is free 360 (kept normalized so the cgame ease-out always takes the short way home).
	{
		static cvar_t  *cl_freecamCapture  = NULL;
		static cvar_t  *cl_freecamFold    = NULL;
		static qboolean bWasFreecamCapture = qfalse;
		if ( !cl_freecamCapture ) {
			cl_freecamCapture = Cvar_Get( "cg_freecamCapture", "0", 0 );
			cl_freecamFold    = Cvar_Get( "cg_freecamFold", "0", 0 ); // published by the cgame while IN COVER
		}
		if ( cge && cl_freecamCapture->integer ) {
			float aimPitch;

			// HZM coop [226] - capture RE-ENGAGED while covered (peek just released): zero the
			// orbit so the camera resumes exactly AT the aim held while peeked ("camera should
			// always go back to where you were aiming when you let go" - user).
			if ( !bWasFreecamCapture && cl_freecamFold->integer ) {
				camera_offset[YAW]   = 0;
				camera_offset[PITCH] = 0;
			}
			bWasFreecamCapture = qtrue;

			// HZM coop [237] - EFFECTIVE aim pitch including the server's delta_angles: reload /
			// respawn / script view nudges land in delta_angles while cl.viewangles stays frozen
			// under capture, so a clamp computed from cl.viewangles alone drifted its +/-85 window
			// off the real pitch and could wedge with zero mouse headroom ("after you reload in
			// free cam your camera gets stuck at an upwards angle" - user).
			aimPitch = cl.viewangles[PITCH];
			if ( cl.snap.valid ) {
				aimPitch += SHORT2ANGLE( cl.snap.ps.delta_angles[PITCH] );
			}
			aimPitch = AngleNormalize180( aimPitch );

			camera_offset[YAW]   -= m_yaw->value * mx;
			camera_offset[YAW]    = AngleNormalize180( camera_offset[YAW] );
			camera_offset[PITCH] += m_pitch->value * my;
			if ( aimPitch + camera_offset[PITCH] > 85.0f ) {
				camera_offset[PITCH] = 85.0f - aimPitch;
			} else if ( aimPitch + camera_offset[PITCH] < -85.0f ) {
				camera_offset[PITCH] = -85.0f - aimPitch;
			}

			// HZM coop [user 07-12] - FREE-AIM PITCH TRACKING: the orbit used to hold ALL of the pitch,
			// so the character never aimed up/down in free cam ("the gun should still move as well
			// unless im looking behind me"). While the camera is within 100 deg of the body facing,
			// MIGRATE the orbit pitch into the real viewangles each frame: the camera's TOTAL pitch
			// (aimPitch + offset) is unchanged - no visual jump - but the server now sees it, so the
			// character raises/lowers the gun with the camera. Orbited BEHIND, pitch stays in the
			// orbit and the aim simply holds; swinging back forward folds it in smoothly. The total
			// was already clamped to +/-85 above, so the migrated aim stays inside the server clamp.
			{
				static cvar_t *cl_freecamAimPitch = NULL;
				if ( !cl_freecamAimPitch ) {
					cl_freecamAimPitch = Cvar_Get( "cl_freecamAimPitch", "1", CVAR_ARCHIVE );
				}
				if ( cl_freecamAimPitch->integer && !cl_freecamFold->integer
					&& fabs( camera_offset[YAW] ) < 100.0f && camera_offset[PITCH] != 0.0f ) {
					cl.viewangles[PITCH] += camera_offset[PITCH];
					camera_offset[PITCH]  = 0;
				}
			}

			camera_active = qtrue;
			return; // the player's viewangles stay frozen while the free cam owns the mouse
		}
		// HZM coop [226] - capture DROPPED while covered (peek just started): FOLD the orbit into
		// the real viewangles so the shoulder aim opens exactly where the camera was looking
		// ("default to where you were just aiming before you went to shoulder view" - user).
		// [228] fold-GRACE: when cover ENDS, the fold flag and the capture can clear in the SAME
		// frame - the un-folded orbit was discarded and the view snapped to the stale pre-cover
		// angles. Remember the fold flag for a short grace window so that drop still folds.
		{
			static int iLastFoldMs = -10000;
			if ( cl_freecamFold->integer ) {
				iLastFoldMs = cls.realtime;
			}
			if ( bWasFreecamCapture && !cl_freecamFold->integer
				&& ( cls.realtime - iLastFoldMs ) < 600 ) {
				bWasFreecamCapture = qfalse;
				cl.viewangles[YAW]    = AngleNormalize180( cl.viewangles[YAW] + camera_offset[YAW] );
				cl.viewangles[PITCH] += camera_offset[PITCH];
				if ( cl.viewangles[PITCH] > 85.0f ) {
					cl.viewangles[PITCH] = 85.0f;
				} else if ( cl.viewangles[PITCH] < -85.0f ) {
					cl.viewangles[PITCH] = -85.0f;
				}
				camera_offset[YAW]   = 0;
				camera_offset[PITCH] = 0;
			}
		}
		// HZM coop [user 2026-08-27] THE ORBIT MUST SURVIVE THE ADS HANDOFF. cg_freecamFold has
		// NO publisher anywhere in the tree (grep: this file is its only reader), so the fold
		// below was dead code and every capture drop silently THREW THE ORBIT AWAY, restoring
		// the frozen pre-orbit aim: "when I move the camera behind me and then hold right mouse
		// to go over shoulder it just forces my crosshair back in front of my player where he was
		// aiming before". Folding on EVERY drop is the [226] intent stated in the comments above
		// ("the shoulder aim opens exactly where the camera was looking") and is what makes the
		// prone roll-onto-your-back reachable from free cam at all: orbit behind, hold ADS, and
		// the aim - now really pointing behind you - trips the supine latch.
		if ( bWasFreecamCapture ) {
			static cvar_t *cl_freecamFoldAds = NULL;
			if ( !cl_freecamFoldAds ) {
				cl_freecamFoldAds = Cvar_Get( "cl_freecamFoldAds", "1", CVAR_ARCHIVE );
			}
			bWasFreecamCapture = qfalse;
			if ( cl_freecamFold->integer || cl_freecamFoldAds->integer ) {
				cl.viewangles[YAW]    = AngleNormalize180( cl.viewangles[YAW] + camera_offset[YAW] );
				cl.viewangles[PITCH] += camera_offset[PITCH];
				if ( cl.viewangles[PITCH] > 85.0f ) {
					cl.viewangles[PITCH] = 85.0f;
				} else if ( cl.viewangles[PITCH] < -85.0f ) {
					cl.viewangles[PITCH] = -85.0f;
				}
				camera_offset[YAW]   = 0;
				camera_offset[PITCH] = 0;
			}
		}
		camera_active = qfalse;
	}

	// add mouse X/Y movement to cmd
	if(in_strafe.active)
		cmd->rightmove = ClampChar(cmd->rightmove + m_side->value * mx);
	else
		cl.viewangles[YAW] -= m_yaw->value * mx;

	if ((in_mlooking || cl_freelook->integer) && !in_strafe.active)
		cl.viewangles[PITCH] += m_pitch->value * my;
	else
		cmd->forwardmove = ClampChar(cmd->forwardmove - m_forward->value * my);

	// HZM coop [user 2026-08-27] MOUNTED AIM ARC - you pivot ON the rest.
	//
	// [bug-2133] PLACED AFTER the mouse deltas, and comparing in the EFFECTIVE aim frame.
	// Two bugs lived in the first cut. It ran BEFORE this frame's delta was added, so the angle
	// actually packed into the usercmd was the clamped angle plus a whole frame of mouse movement -
	// a fast sweep parked the aim well outside the cone and the view snapped back the moment the
	// mouse stopped. And it compared cl.viewangles against a centre published from ps.viewangles;
	// those frames differ by delta_angles (spawn facing, script nudges, and recoil, which rewrites
	// pitch on every shot), so mounting yanked the aim by that offset. The server now publishes the
	// command-frame yaw, and pitch is compared with delta_angles folded in the way the free-cam
	// clamp above already does.
	//
	// This is the trade that makes mounting a MODE rather than a free buff: the gun is steadier, but
	// your field of fire is a cone and someone coming round your flank is a real problem.
	{
		static cvar_t *cl_braceView = NULL;
		static cvar_t *cl_braceYaw  = NULL;
		static cvar_t *cl_braceArc  = NULL;
		static cvar_t *cl_braceUp   = NULL;
		static cvar_t *cl_braceDn   = NULL;
		if ( !cl_braceView ) {
			cl_braceView = Cvar_Get( "coop_braceView", "0", 0 );
			cl_braceYaw  = Cvar_Get( "coop_braceYaw", "0", 0 );
			cl_braceArc  = Cvar_Get( "coop_braceArc", "40", CVAR_ARCHIVE );
			cl_braceUp   = Cvar_Get( "coop_braceArcUp", "25", CVAR_ARCHIVE );
			cl_braceDn   = Cvar_Get( "coop_braceArcDown", "20", CVAR_ARCHIVE );
		}
		if ( cl_braceView->integer > 50 && cl_braceArc->value > 1.0f && cl.snap.valid ) {
			float off = AngleNormalize180( cl.viewangles[YAW] - (float)cl_braceYaw->integer );
			float arc = cl_braceArc->value;
			float pit = cl.viewangles[PITCH] + SHORT2ANGLE( cl.snap.ps.delta_angles[PITCH] );
			pit = AngleNormalize180( pit );
			if ( off > arc ) {
				cl.viewangles[YAW] -= ( off - arc );
			} else if ( off < -arc ) {
				cl.viewangles[YAW] -= ( off + arc );
			}
			if ( pit < -cl_braceUp->value ) {
				cl.viewangles[PITCH] -= ( pit + cl_braceUp->value );
			} else if ( pit > cl_braceDn->value ) {
				cl.viewangles[PITCH] -= ( pit - cl_braceDn->value );
			}
		}
	}

	if (!isfinite(cl.viewangles[PITCH]) || !isfinite(cl.viewangles[YAW])) {
		Com_DPrintf("Invalid client viewangles encountered (view pitch: %f, view yaw: %f)!\n", cl.viewangles[PITCH], cl.viewangles[YAW]);
		Com_DPrintf("cgameSensitivity: %f | mx: %f | my: %f | m_pitch: %f | m_yaw: %f\n", cgameSensitivity, mx, my, m_pitch->value, m_yaw->value);
		Com_DPrintf("Resetting client viewangles\n");
		cl.viewangles[PITCH] = 0;
		cl.viewangles[YAW] = 0;
	}
}

/*
==============
CL_ClearButtons
==============
*/
void CL_ClearButtons( void ) {
	memset( in_buttons, 0, sizeof( in_buttons ) );
}

/*
==============
CL_CmdButtons
==============
*/
void CL_CmdButtons( usercmd_t *cmd ) {
	int		i;
	
	//
	// figure button bits
	// send a button bit even if the key was pressed and released in
	// less than a frame
	//
	for (i = 0 ; i < 15 ; i++) {
		if ( in_buttons[i].active || in_buttons[i].wasPressed ) {
			cmd->buttons |= 1 << i;
		}
		in_buttons[i].wasPressed = qfalse;
	}

	if (UI_MenuActive() || UI_ConsoleIsOpen()) {
		cmd->buttons |= BUTTON_TALK;
	}
	
	if ( in_speed.active ^ cl_run->integer ) {
		cmd->buttons |= BUTTON_RUN;
	}

	if (cge) {
		// send weapon commands from cg
		cmd->buttons |= cge->CG_WeaponCommandButtonBits();
	}

	// allow the game to know if any key at all is
	// currently pressed, even if it isn't bound to anything
	if ( anykeydown && Key_GetCatcher() == 0) {
		cmd->buttons |= BUTTON_MOUSE;
	}

	if (anykeydown) {
		cmd->buttons |= BUTTON_ANY;
	}
}


/*
==============
CL_FinishMove
==============
*/
void CL_FinishMove( usercmd_t *cmd ) {
	int		i;

	// send the current server time so the amount of movement
	// can be determined without allowing cheating
	cmd->serverTime = cl.serverTime;

	for (i=0 ; i<3 ; i++) {
		cmd->angles[i] = ANGLE2SHORT(cl.viewangles[i]);
	}

	// HZM coop [226] - IN-COVER free-look AIMS THE SERVER: while covered (cg_freecamFold,
	// published by the cgame) and the free orbit owns the mouse, send the COMPOSITED camera
	// direction (frozen viewangles + orbit offset) as the usercmd angles. cl.viewangles stay
	// frozen (they are the fold base for the peek handoff above); the server's viewangles now
	// track the camera, so LOW-cover blindfire fires where the camera points and the torso
	// aim-twist leans the upper body toward it. Wall-corner blindfire keeps its anchored steer.
	{
		static cvar_t *fm_freecamFold    = NULL;
		static cvar_t *fm_freecamCapture = NULL;
		if ( !fm_freecamFold ) {
			fm_freecamFold    = Cvar_Get( "cg_freecamFold", "0", 0 );
			fm_freecamCapture = Cvar_Get( "cg_freecamCapture", "0", 0 );
		}
		if ( cge && fm_freecamFold->integer && fm_freecamCapture->integer ) {
			float fAimPitch = cl.viewangles[PITCH] + camera_offset[PITCH];
			if ( fAimPitch > 85.0f ) {
				fAimPitch = 85.0f;
			} else if ( fAimPitch < -85.0f ) {
				fAimPitch = -85.0f;
			}
			cmd->angles[YAW]   = ANGLE2SHORT( AngleNormalize180( cl.viewangles[YAW] + camera_offset[YAW] ) );
			cmd->angles[PITCH] = ANGLE2SHORT( fAimPitch );
		}
	}
}


/*
=================
CL_CreateCmd
=================
*/
/*
==============
HZM coop [cover v3.1, user 2026-11-02] COVER VIEW STEER. "The camera sits BEHIND the player ... It must never
orbit round to face him." The cgame publishes (coop_coverSteerMode / Avoid / To, yaw * 10, world frame):
  mode 1 - the view may not point within coop_coverSteerArc degrees of Avoid (into the wall at a wall, back
           away from the obstacle at low cover): a view there puts the chase camera in front of the body.
           Applied as an EASE (coop_coverSteerRate deg/s), never a snap - releasing an aim that looked round
           the corner glides back instead of jumping.
  mode 2 - also ease toward To (the open side along the wall / over low cover): the first ~0.45 s of cover.
Works in the usercmd frame: world yaw = cl.viewangles + delta_angles (the brace arc's reasoning, bug-2133).
==============
*/
static void CL_CoopCoverSteer( void ) {
	// v3.2: mode 1 = ease to coop_coverSteerTo while the mouse rests (600 ms after the last look input),
	//       mode 2 = fast turn to it (the RMB pop-out). World frame -> usercmd frame via delta_angles.
	static cvar_t *pMode = NULL, *pTo = NULL, *pRate = NULL;
	static int     lastLookT = 0;
	static float   lastYaw = 0.0f;
	float          world, d, dt, k;

	if ( !pMode ) {
		pMode = Cvar_Get( "coop_coverSteerMode", "0", 0 );
		pTo   = Cvar_Get( "coop_coverSteerTo", "0", 0 );
		pRate = Cvar_Get( "coop_coverSteerRate", "4", CVAR_ARCHIVE );
	}
	// any look input this frame (mouse or pad) restarts the rest timer
	if ( fabs( AngleNormalize180( cl.viewangles[YAW] - lastYaw ) ) > 0.01f ) {
		lastLookT = cls.realtime;
	}
	if ( pMode->integer && cl.snap.valid ) {
		dt    = cls.frametime * 0.001f;
		world = cl.viewangles[YAW] + SHORT2ANGLE( cl.snap.ps.delta_angles[YAW] );
		d     = AngleNormalize180( pTo->integer * 0.1f - world );
		k     = 0.0f;
		if ( pMode->integer == 2 ) {
			k = dt * 14.0f;
		} else if ( cls.realtime - lastLookT > 600 ) {
			k = dt * pRate->value;
		}
		if ( k > 1.0f ) { k = 1.0f; }
		cl.viewangles[YAW] += d * k;
	}
	// [coverlook] the cover VIEW ARC (cgame publishes coop_coverArcC / coop_coverArcH = the blind-fire sector, world yaw
	// x10): hold the view inside it once it has been inside (entry and the auto-face may start outside - they are never
	// snapped), so the mouse/stick turns the cue right up to the cover and back again with no dead travel.
	{
		static cvar_t *pAc = NULL, *pAh = NULL;
		static int     latched = 0;
		float          h, off;

		if ( !pAc ) {
			pAc = Cvar_Get( "coop_coverArcC", "0", 0 );
			pAh = Cvar_Get( "coop_coverArcH", "0", 0 );
		}
		h = pAh->integer * 0.1f;
		if ( h <= 0.0f || !cl.snap.valid ) {
			latched = 0;
		} else {
			world = cl.viewangles[YAW] + SHORT2ANGLE( cl.snap.ps.delta_angles[YAW] );
			off   = AngleNormalize180( world - pAc->integer * 0.1f );
			if ( fabs( off ) <= h ) {
				latched = 1;
			} else if ( latched ) {
				// a mouse overshoot is cut at the edge; a JUMP of the arc itself (gliding off a corner onto the plain
				// wall) eases the view in at 300 deg/s instead of snapping it
				float ex = fabs( off ) - h, mv = ( ex <= 8.0f ) ? ex : 300.0f * cls.frametime * 0.001f;

				if ( mv > ex ) { mv = ex; }
				cl.viewangles[YAW] -= ( off > 0.0f ) ? mv : -mv;
			}
		}
	}
	lastYaw = cl.viewangles[YAW];
}

usercmd_t CL_CreateCmd( void ) {
	usercmd_t	cmd;
	vec3_t		oldAngles;

	VectorCopy( cl.viewangles, oldAngles );

	// keyboard angle adjustment
	CL_AdjustAngles ();

	Com_Memset( &cmd, 0, sizeof( cmd ) );

	in_padPeek = CL_PadPeekWanted() ? 1 : 0;   // [HZM padlean] decided before the commands are built (sdl_input reads it next frame)

	CL_CmdButtons( &cmd );

	// get basic movement from keyboard
	CL_KeyMove( &cmd );

	// get basic movement from mouse
	CL_MouseMove( &cmd );

	// get basic movement from joystick
	CL_JoystickMove( &cmd );

	// HZM coop [cover v3.1] cover view steer (after mouse + pad look, before the command is built)
	CL_CoopCoverSteer();

	// [HZM padlean] ADS + left stick = peek (after every other input so it owns lean / upmove)
	CL_PadPeek( &cmd );
	CL_PadStance( &cmd );

	// check to make sure the angles haven't wrapped
	if ( cl.viewangles[PITCH] - oldAngles[PITCH] > 90 ) {
		cl.viewangles[PITCH] = oldAngles[PITCH] + 90;
	} else if ( oldAngles[PITCH] - cl.viewangles[PITCH] > 90 ) {
		cl.viewangles[PITCH] = oldAngles[PITCH] - 90;
	}

	// HZM coop - FREE CAM v2 "modern third person" movement: while the free orbit owns the mouse
	// AND the player is giving movement input, steer the CHARACTER toward the camera-relative
	// movement direction (hold W = run where the camera looks, A/D = camera-relative strafes,
	// the classic GTA/Souls scheme) and counter-rotate the orbit by the same amount so the CAMERA
	// itself does not move. The facing eases at cl_freecamTurnRate deg/s (turn-to-face, not a snap)
	// and the move vector is re-expressed against the NEW facing each frame, so the world-space
	// run direction is exactly what was asked from frame one even while the body is still turning.
	// No movement input = no turning (pure orbit-and-inspect is untouched). ADS still drops the
	// capture and instantly restores precise aim. cl_freecamAutoFace 0 = old character-relative WASD.
	{
		static cvar_t *fcCap = NULL, *fcAuto = NULL, *fcRate = NULL;
		if ( !fcCap )  { fcCap  = Cvar_Get( "cg_freecamCapture", "0", 0 ); }
		if ( !fcAuto ) { fcAuto = Cvar_Get( "cl_freecamAutoFace", "1", CVAR_ARCHIVE ); } // [user 07-11] default ON - free cam IS the modern-TPS scheme: idle = free orbit, moving = body turns to face the camera and runs that way (steer the character with the camera). Set 0 for the old orbit-only (WASD relative to frozen facing).
		if ( !fcRate ) { fcRate = Cvar_Get( "cl_freecamTurnRate", "480", CVAR_ARCHIVE ); }
		if ( fcCap->integer && fcAuto->integer && ( cmd.forwardmove || cmd.rightmove ) ) {
			float fm      = (float)cmd.forwardmove;
			float rm      = (float)cmd.rightmove;
			float mag     = sqrtf( fm * fm + rm * rm );
			float moveAng = RAD2DEG( atan2f( -rm, fm ) );
			float heading = cl.viewangles[YAW] + camera_offset[YAW] + moveAng;
			float diff    = AngleNormalize180( heading - cl.viewangles[YAW] );
			float step    = fcRate->value * 0.001f * cls.frametime;
			float rel;
			if ( step < 0 ) { step = 0; }
			if ( fabsf( diff ) <= step ) { step = fabsf( diff ); }
			if ( diff < 0 ) { step = -step; }
			cl.viewangles[YAW] = AngleNormalize180( cl.viewangles[YAW] + step );
			camera_offset[YAW] = AngleNormalize180( camera_offset[YAW] - step );
			rel = (float)DEG2RAD( AngleNormalize180( heading - cl.viewangles[YAW] ) );
			if ( mag > 127.0f ) { mag = 127.0f; }
			cmd.forwardmove = ClampChar( (int)( cosf( rel ) * mag ) );
			cmd.rightmove   = ClampChar( (int)( -sinf( rel ) * mag ) );
		}
	}

	// store out the final values
	CL_FinishMove( &cmd );

	// [gamepad-next] in_padDebug 1: what the player actually sends this tick (move / look / buttons), 4 per second
	{
		static cvar_t *padDbg;
		static int     padNextMs;

		if ( !padDbg ) {
			padDbg = Cvar_Get( "in_padDebug", "0", 0 );
		}
		if ( padDbg->integer && cls.realtime >= padNextMs &&
		     ( cmd.forwardmove || cmd.rightmove || cmd.upmove || cmd.buttons ||
		       fabsf( cl.viewangles[YAW] - oldAngles[YAW] ) > 0.01f || fabsf( cl.viewangles[PITCH] - oldAngles[PITCH] ) > 0.01f ) ) {
			padNextMs = cls.realtime + 250;
			Com_Printf( "^~^~^ PADCMD fwd %d right %d up %d buttons 0x%x dyaw %.2f dpitch %.2f\n", cmd.forwardmove, cmd.rightmove,
			            cmd.upmove, cmd.buttons, cl.viewangles[YAW] - oldAngles[YAW], cl.viewangles[PITCH] - oldAngles[PITCH] );
		}
	}

	// draw debug graphs of turning for mouse testing
	if ( cl_debugMove->integer ) {
		if ( cl_debugMove->integer == 1 ) {
			SCR_DebugGraph( fabs(cl.viewangles[YAW] - oldAngles[YAW]) );
		}
		if ( cl_debugMove->integer == 2 ) {
			SCR_DebugGraph( fabs(cl.viewangles[PITCH] - oldAngles[PITCH]) );
		}
	}

	return cmd;
}


/*
=================
CL_CreateNewCommands

Create a new usercmd_t structure for this frame
=================
*/
void CL_CreateNewCommands( void ) {
	usercmd_t	*cmd;
	int			cmdNum;

	// no need to create usercmds until we have a gamestate
	if ( clc.state < CA_PRIMED ) {
		return;
	}

	frame_msec = com_frameTime - old_com_frameTime;

	// if running over 1000fps, act as if each frame is 1ms
	// prevents divisions by zero
	if ( frame_msec < 1 ) {
		frame_msec = 1;
	}

	// if running less than 5fps, truncate the extra time to prevent
	// unexpected moves after a hitch
	if ( frame_msec > 200 ) {
		frame_msec = 200;
	}
	old_com_frameTime = com_frameTime;


	// generate a command for this frame
	cl.cmdNumber++;
	cmdNum = cl.cmdNumber & CMD_MASK;
	cl.cmds[cmdNum] = CL_CreateCmd ();
	cmd = &cl.cmds[cmdNum];
}

/*
=================
CL_EyeInfo

Gather eyes data from client game module
=================
*/
void CL_EyeInfo(usereyes_t* info) {
	int i;
	vec3_t vAngles, vOfs;

	if (cge) {
		// copy the eye offset
		cge->CG_EyeOffset(&vOfs);

		for (i = 0; i < 3; i++) {
			vOfs[i] += 0.5;
			if (vOfs[i] < -127.0) {
				vOfs[i] = -127.0;
			} else if (vOfs[i] > 128.0) {
				vOfs[i] = 128.0;
			}

			info->ofs[i] = vOfs[i];
		}

		cge->CG_EyeAngles(&vAngles);
		info->angles[0] = vAngles[0];
		info->angles[1] = vAngles[1];
	} else {
		// clear the eye offset
		for (i = 0; i < 3; i++) {
			info->ofs[i] = 0;
		}

		info->angles[0] = info->angles[1] = 0.0;
	}
}

/*
=================
CL_ReadyToSendPacket

Returns qfalse if we are over the maxpackets limit
and should choke back the bandwidth a bit by not sending
a packet this frame.  All the commands will still get
delivered in the next packet, but saving a header and
getting more delta compression will reduce total bandwidth.
=================
*/
qboolean CL_ReadyToSendPacket( void ) {
	int		oldPacketNum;
	int		delta;

	// don't send anything if playing back a demo
	if ( clc.demoplaying || clc.state == CA_CINEMATIC ) {
		return qfalse;
	}

	// If we are downloading, we send no less than 50ms between packets
	if ( *clc.downloadTempName &&
		cls.realtime - clc.lastPacketSentTime < 50 ) {
		return qfalse;
	}

	// if we don't have a valid gamestate yet, only send
	// one packet a second
	if ( clc.state != CA_ACTIVE &&
		clc.state != CA_PRIMED &&
		!*clc.downloadTempName &&
		cls.realtime - clc.lastPacketSentTime < 1000 ) {
		return qfalse;
	}

	// send every frame for loopbacks
	if ( clc.netchan.remoteAddress.type == NA_LOOPBACK ) {
		return qtrue;
	}

	// send every frame for LAN
	if ( cl_lanForcePackets->integer && Sys_IsLANAddress( clc.netchan.remoteAddress ) ) {
		return qtrue;
	}

	// check for exceeding cl_maxpackets
	if ( cl_maxpackets->integer < 30 ) {
		Cvar_Set( "cl_maxpackets", "30" );
	} else if ( cl_maxpackets->integer > 125 ) {
		Cvar_Set( "cl_maxpackets", "125" );
	}
	oldPacketNum = (clc.netchan.outgoingSequence - 1) & PACKET_MASK;
	delta = cls.realtime -  cl.outPackets[ oldPacketNum ].p_realtime;
	if ( delta < 1000 / cl_maxpackets->integer ) {
		// the accumulated commands will go out in the next packet
		return qfalse;
	}

	return qtrue;
}

/*
===================
CL_WritePacket

Create and send the command packet to the server
Including both the reliable commands and the usercmds

During normal gameplay, a client packet will contain something like:

4	sequence number
2	qport
4	serverid
4	acknowledged sequence number
4	clc.serverCommandSequence
<optional reliable commands>
1	clc_move or clc_moveNoDelta
1	command count
<count * usercmds>

===================
*/
void CL_WritePacket( void ) {
	msg_t		buf;
	byte		data[MAX_MSGLEN];
	int			i, j;
	usercmd_t	*cmd, *oldcmd;
	usercmd_t	nullcmd;
	int			packetNum;
	int			oldPacketNum;
	int			count, key;
	usereyes_t	eyeInfo;

	// don't send anything if playing back a demo
	if ( clc.demoplaying || clc.state == CA_CINEMATIC ) {
		return;
	}

	Com_Memset( &nullcmd, 0, sizeof(nullcmd) );
	oldcmd = &nullcmd;		
		
	MSG_Init( &buf, data, sizeof(data) );

	MSG_Bitstream( &buf );
	// write the current serverId so the server
	// can tell if this is from the current gameState
	MSG_WriteLong( &buf, cl.serverId );

	// write the last message we received, which can
	// be used for delta compression, and is also used
	// to tell if we dropped a gamestate
	MSG_WriteLong( &buf, clc.serverMessageSequence );

	// write the last reliable message we received
	MSG_WriteLong( &buf, clc.serverCommandSequence );

	// write any unacknowledged clientCommands
	for ( i = clc.reliableAcknowledge + 1 ; i <= clc.reliableSequence ; i++ ) {
		MSG_WriteByte( &buf, clc_clientCommand );
		MSG_WriteLong( &buf, i );
		MSG_WriteScrambledString( &buf, clc.reliableCommands[ i & (MAX_RELIABLE_COMMANDS-1) ] );
	}
	// HZM [joinflood 2026-10-14] cl_netProbe: who fills a client packet
	{
		static cvar_t *cl_netProbe;
		static int s_lastProbe;
		int bytes = 0;
		if ( !cl_netProbe ) {
			cl_netProbe = Cvar_Get( "cl_netProbe", "0", 0 );
		}
		if ( cl_netProbe->integer ) {
			for ( i = clc.reliableAcknowledge + 1 ; i <= clc.reliableSequence ; i++ ) {
				bytes += (int)strlen( clc.reliableCommands[ i & (MAX_RELIABLE_COMMANDS-1) ] ) + 6;
			}
			if ( bytes >= 1000 && cls.realtime - s_lastProbe >= 1000 ) {
				s_lastProbe = cls.realtime;
				Com_Printf( "^~^~^ CLNET unacked=%d bytes=%d state=%d srvcmd=%d\n", clc.reliableSequence - clc.reliableAcknowledge,
					bytes, (int)clc.state, clc.serverCommandSequence );
				for ( i = clc.reliableAcknowledge + 1 ; i <= clc.reliableSequence ; i++ ) {
					const char *c = clc.reliableCommands[ i & (MAX_RELIABLE_COMMANDS-1) ];
					Com_Printf( "^~^~^ CLNET   #%d len=%d %.70s\n", i, (int)strlen( c ), c );
				}
			}
		}
	}

	// we want to send all the usercmds that were generated in the last
	// few packet, so even if a couple packets are dropped in a row,
	// all the cmds will make it to the server
	if ( cl_packetdup->integer < 0 ) {
		Cvar_Set( "cl_packetdup", "0" );
	} else if ( cl_packetdup->integer > 5 ) {
		Cvar_Set( "cl_packetdup", "5" );
	}
	oldPacketNum = (clc.netchan.outgoingSequence - 1 - cl_packetdup->integer) & PACKET_MASK;
	count = cl.cmdNumber - cl.outPackets[ oldPacketNum ].p_cmdNumber;
	if ( count > MAX_PACKET_USERCMDS ) {
		count = MAX_PACKET_USERCMDS;
		Com_Printf("MAX_PACKET_USERCMDS\n");
	}

#ifdef USE_VOIP
	if (clc.voipOutgoingDataSize > 0)
	{
		if((clc.voipFlags & VOIP_SPATIAL) || Com_IsVoipTarget(clc.voipTargets, sizeof(clc.voipTargets), -1))
		{
			MSG_WriteByte (&buf, clc_voipOpus);
			MSG_WriteByte (&buf, clc.voipOutgoingGeneration);
			MSG_WriteLong (&buf, clc.voipOutgoingSequence);
			MSG_WriteByte (&buf, clc.voipOutgoingDataFrames);
			MSG_WriteData (&buf, clc.voipTargets, sizeof(clc.voipTargets));
			MSG_WriteByte(&buf, clc.voipFlags);
			MSG_WriteShort (&buf, clc.voipOutgoingDataSize);
			MSG_WriteData (&buf, clc.voipOutgoingData, clc.voipOutgoingDataSize);

			// If we're recording a demo, we have to fake a server packet with
			//  this VoIP data so it gets to disk; the server doesn't send it
			//  back to us, and we might as well eliminate concerns about dropped
			//  and misordered packets here.
			if(clc.demorecording && !clc.demowaiting)
			{
				const int voipSize = clc.voipOutgoingDataSize;
				msg_t fakemsg;
				byte fakedata[MAX_MSGLEN];
				MSG_Init (&fakemsg, fakedata, sizeof (fakedata));
				MSG_Bitstream (&fakemsg);
				MSG_WriteLong (&fakemsg, clc.reliableAcknowledge);
				MSG_WriteByte (&fakemsg, svc_voipOpus);
				MSG_WriteShort (&fakemsg, clc.clientNum);
				MSG_WriteByte (&fakemsg, clc.voipOutgoingGeneration);
				MSG_WriteLong (&fakemsg, clc.voipOutgoingSequence);
				MSG_WriteByte (&fakemsg, clc.voipOutgoingDataFrames);
				MSG_WriteShort (&fakemsg, clc.voipOutgoingDataSize );
				MSG_WriteBits (&fakemsg, clc.voipFlags, VOIP_FLAGCNT);
				MSG_WriteData (&fakemsg, clc.voipOutgoingData, voipSize);
				MSG_WriteByte (&fakemsg, svc_EOF);
				CL_WriteDemoMessage (&fakemsg, 0);
			}

			clc.voipOutgoingSequence += clc.voipOutgoingDataFrames;
			clc.voipOutgoingDataSize = 0;
			clc.voipOutgoingDataFrames = 0;
		}
		else
		{
			// We have data, but no targets. Silently discard all data
			clc.voipOutgoingDataSize = 0;
			clc.voipOutgoingDataFrames = 0;
		}
	}
#endif

	if ( count >= 1 ) {
		if ( cl_showSend->integer ) {
			Com_Printf( "(%i)", count );
		}

		// begin a client move command
		if ( cl_nodelta->integer || !cl.snap.valid || clc.demowaiting
			|| clc.serverMessageSequence != cl.snap.messageNum ) {
			MSG_WriteByte (&buf, clc_moveNoDelta);
		} else {
			MSG_WriteByte (&buf, clc_move);
		}

		// write the command count
		MSG_WriteByte( &buf, count );

		CL_EyeInfo( &eyeInfo );
		MSG_WriteDeltaEyeInfo( &buf, &cl.outPackets[ oldPacketNum ].p_eyeinfo, &eyeInfo );
		// use the checksum feed in the key
		key = clc.checksumFeed;
		// also use the message acknowledge
		key ^= clc.serverMessageSequence;
		// also use the last acknowledged server command in the key
		key ^= Com_HashKey(clc.serverCommands[ clc.serverCommandSequence & (MAX_RELIABLE_COMMANDS-1) ], 32);

		// write all the commands, including the predicted command
		for ( i = 0 ; i < count ; i++ ) {
			j = (cl.cmdNumber - count + i + 1) & CMD_MASK;
			cmd = &cl.cmds[j];
			MSG_WriteDeltaUsercmdKey (&buf, key, oldcmd, cmd);
			oldcmd = cmd;
		}
	}
	else {
        eyeInfo.ofs[0] = 0;
        eyeInfo.ofs[1] = 0;
        eyeInfo.ofs[2] = 0;
        eyeInfo.angles[0] = cl.viewangles[0];
        eyeInfo.angles[1] = cl.viewangles[1];
	}

	//
	// deliver the message
	//
	packetNum = clc.netchan.outgoingSequence & PACKET_MASK;
	cl.outPackets[ packetNum ].p_realtime = cls.realtime;
	cl.outPackets[ packetNum ].p_serverTime = oldcmd->serverTime;
	cl.outPackets[ packetNum ].p_cmdNumber = cl.cmdNumber;
	cl.outPackets[ packetNum ].p_eyeinfo = eyeInfo;
	clc.lastPacketSentTime = cls.realtime;

	if ( cl_showSend->integer ) {
		Com_Printf( "%zu ", buf.cursize );
	}

	CL_Netchan_Transmit (&clc.netchan, &buf);
}

/*
=================
CL_SendCmd

Called every frame to builds and sends a command packet to the server.
=================
*/
void CL_SendCmd( void ) {
	// don't send any message if not connected
	if ( clc.state < CA_CONNECTED ) {
		return;
	}

	// don't send commands if paused
	if ( com_sv_running->integer && paused->integer  ) {
		return;
	}

	// we create commands even if a demo is playing,
	CL_CreateNewCommands();

	// don't send a packet if the last packet was sent too recently
	if ( !CL_ReadyToSendPacket() ) {
		if ( cl_showSend->integer ) {
			Com_Printf( ". " );
		}
		return;
	}

	CL_WritePacket();
}

/*
============
CL_InitInput
============
*/
void CL_InitInput( void ) {
	Cmd_AddCommand("centerview", IN_CenterView);

	Cmd_AddCommand("+moveup", IN_UpDown);
	Cmd_AddCommand("-moveup", IN_UpUp);
	Cmd_AddCommand("+movedown", IN_DownDown);
	Cmd_AddCommand("-movedown", IN_DownUp);
	Cmd_AddCommand("+left", IN_LeftDown);
	Cmd_AddCommand("-left", IN_LeftUp);
	Cmd_AddCommand("+right", IN_RightDown);
	Cmd_AddCommand("-right", IN_RightUp);
	Cmd_AddCommand("+forward", IN_ForwardDown);
	Cmd_AddCommand("-forward", IN_ForwardUp);
	Cmd_AddCommand("+back", IN_BackDown);
	Cmd_AddCommand("-back", IN_BackUp);
	Cmd_AddCommand("+lookup", IN_LookupDown);
	Cmd_AddCommand("-lookup", IN_LookupUp);
	Cmd_AddCommand("+lookdown", IN_LookdownDown);
	Cmd_AddCommand("-lookdown", IN_LookdownUp);
	Cmd_AddCommand("+strafe", IN_StrafeDown);
	Cmd_AddCommand("-strafe", IN_StrafeUp);
	Cmd_AddCommand("+moveleft", IN_MoveleftDown);
	Cmd_AddCommand("-moveleft", IN_MoveleftUp);
	Cmd_AddCommand("+moveright", IN_MoverightDown);
	Cmd_AddCommand("-moveright", IN_MoverightUp);
	Cmd_AddCommand("+attack", IN_AttackPrimaryDown);
	Cmd_AddCommand("-attack", IN_AttackPrimaryUp);
	Cmd_AddCommand("+attackprimary", IN_AttackPrimaryDown);
	Cmd_AddCommand("-attackprimary", IN_AttackPrimaryUp);
	Cmd_AddCommand("+attacksecondary", IN_AttackSecondaryDown);
	Cmd_AddCommand("-attacksecondary", IN_AttackSecondaryUp);
	Cmd_AddCommand("+use", IN_Button3Down);
	Cmd_AddCommand("-use", IN_Button3Up);
	Cmd_AddCommand("+peek", IN_PeekDown);
	Cmd_AddCommand("-peek", IN_PeekUp);
	Cmd_AddCommand("+leanleft", IN_LeanLeftDown);
	Cmd_AddCommand("-leanleft", IN_LeanLeftUp);
	Cmd_AddCommand("+leanright", IN_LeanRightDown);
	Cmd_AddCommand("-leanright", IN_LeanRightUp);
	Cmd_AddCommand("+speed", IN_SpeedDown);
	Cmd_AddCommand("-speed", IN_SpeedUp);
	Cmd_AddCommand("+button0", IN_Button0Down);
	Cmd_AddCommand("-button0", IN_Button0Up);
	Cmd_AddCommand("+button1", IN_Button1Down);
	Cmd_AddCommand("-button1", IN_Button1Up);
	Cmd_AddCommand("+button2", IN_Button2Down);
	Cmd_AddCommand("-button2", IN_Button2Up);
	Cmd_AddCommand("+button3", IN_Button3Down);
	Cmd_AddCommand("-button3", IN_Button3Up);
	Cmd_AddCommand("+button4", IN_Button4Down);
	Cmd_AddCommand("-button4", IN_Button4Up);
	Cmd_AddCommand("+button5", IN_Button5Down);
	Cmd_AddCommand("-button5", IN_Button5Up);
	Cmd_AddCommand("+button6", IN_Button6Down);
	Cmd_AddCommand("-button6", IN_Button6Up);
	Cmd_AddCommand("+button7", IN_Button7Down);
	Cmd_AddCommand("-button7", IN_Button7Up);
	Cmd_AddCommand("+button8", IN_Button8Down);
	Cmd_AddCommand("-button8", IN_Button8Up);
	Cmd_AddCommand("+button9", IN_Button9Down);
	Cmd_AddCommand("-button9", IN_Button9Up);
	Cmd_AddCommand("+button10", IN_Button10Down);
	Cmd_AddCommand("-button10", IN_Button10Up);
	Cmd_AddCommand("+button11", IN_Button11Down);
	Cmd_AddCommand("-button11", IN_Button11Up);
	Cmd_AddCommand("+button12", IN_Button12Down);
	Cmd_AddCommand("-button12", IN_Button12Up);
	Cmd_AddCommand("+button13", IN_Button13Down);
	Cmd_AddCommand("-button13", IN_Button13Up);
	Cmd_AddCommand("+button14", IN_Button14Down);
	Cmd_AddCommand("-button14", IN_Button14Up);
	Cmd_AddCommand("+mlook", IN_MLookDown);
	Cmd_AddCommand("-mlook", IN_MLookUp);

#ifdef USE_VOIP
	Cmd_AddCommand ("+voiprecord", IN_VoipRecordDown);
	Cmd_AddCommand ("-voiprecord", IN_VoipRecordUp);
#endif

	cl_nodelta = Cvar_Get ("cl_nodelta", "0", 0);
	cl_debugMove = Cvar_Get ("cl_debugMove", "0", 0);
}

/*
============
CL_ShutdownInput
============
*/
void CL_ShutdownInput(void)
{
	Cmd_RemoveCommand("centerview");

	Cmd_RemoveCommand("+moveup");
	Cmd_RemoveCommand("-moveup");
	Cmd_RemoveCommand("+movedown");
	Cmd_RemoveCommand("-movedown");
	Cmd_RemoveCommand("+left");
	Cmd_RemoveCommand("-left");
	Cmd_RemoveCommand("+right");
	Cmd_RemoveCommand("-right");
	Cmd_RemoveCommand("+forward");
	Cmd_RemoveCommand("-forward");
	Cmd_RemoveCommand("+back");
	Cmd_RemoveCommand("-back");
	Cmd_RemoveCommand("+lookup");
	Cmd_RemoveCommand("-lookup");
	Cmd_RemoveCommand("+lookdown");
	Cmd_RemoveCommand("-lookdown");
	Cmd_RemoveCommand("+strafe");
	Cmd_RemoveCommand("-strafe");
	Cmd_RemoveCommand("+moveleft");
	Cmd_RemoveCommand("-moveleft");
	Cmd_RemoveCommand("+moveright");
	Cmd_RemoveCommand("-moveright");
	Cmd_RemoveCommand("+speed");
	Cmd_RemoveCommand("-speed");
	Cmd_RemoveCommand("+attack");
	Cmd_RemoveCommand("-attack");
	Cmd_RemoveCommand("+button0");
	Cmd_RemoveCommand("-button0");
	Cmd_RemoveCommand("+button1");
	Cmd_RemoveCommand("-button1");
	Cmd_RemoveCommand("+button2");
	Cmd_RemoveCommand("-button2");
	Cmd_RemoveCommand("+button3");
	Cmd_RemoveCommand("-button3");
	Cmd_RemoveCommand("+button4");
	Cmd_RemoveCommand("-button4");
	Cmd_RemoveCommand("+button5");
	Cmd_RemoveCommand("-button5");
	Cmd_RemoveCommand("+button6");
	Cmd_RemoveCommand("-button6");
	Cmd_RemoveCommand("+button7");
	Cmd_RemoveCommand("-button7");
	Cmd_RemoveCommand("+button8");
	Cmd_RemoveCommand("-button8");
	Cmd_RemoveCommand("+button9");
	Cmd_RemoveCommand("-button9");
	Cmd_RemoveCommand("+button10");
	Cmd_RemoveCommand("-button10");
	Cmd_RemoveCommand("+button11");
	Cmd_RemoveCommand("-button11");
	Cmd_RemoveCommand("+button12");
	Cmd_RemoveCommand("-button12");
	Cmd_RemoveCommand("+button13");
	Cmd_RemoveCommand("-button13");
	Cmd_RemoveCommand("+button14");
	Cmd_RemoveCommand("-button14");
	Cmd_RemoveCommand("+mlook");
	Cmd_RemoveCommand("-mlook");

#ifdef USE_VOIP
	Cmd_RemoveCommand("+voiprecord");
	Cmd_RemoveCommand("-voiprecord");
#endif
}
