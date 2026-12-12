//========= Copyright (c) 1996-2002, Valve LLC, All rights reserved. ============
//
// Purpose: Mouse and joystick input (Win32). Xash3D FWGS friendly.
//
// $NoKeywords:$
//=============================================================================

#include "hud.h"
#include "cl_util.h"
#include "camera.h"
#include "kbutton.h"
#include "cvardef.h"
#include "usercmd.h"
#include "const.h"
#include "in_defs.h"
#include "../engine/keydefs.h"
#include "view.h"
#include <windows.h>
#include <mmsystem.h>
#include <stdlib.h>
#include <math.h>

#define MOUSE_BUTTON_COUNT 5

int g_iVisibleMouse = 1;
int g_iMouseInGame = 0;

extern "C"
{
	void DLLEXPORT IN_ActivateMouse( void );
	void DLLEXPORT IN_DeactivateMouse( void );
	void DLLEXPORT IN_MouseEvent( int mstate );
	void DLLEXPORT IN_Accumulate( void );
	void DLLEXPORT IN_ClearStates( void );
}

extern cl_enginefunc_t gEngfuncs;
extern int iMouseInUse;

extern kbutton_t in_strafe;
extern kbutton_t in_mlook;
extern kbutton_t in_speed;
extern kbutton_t in_jlook;

extern cvar_t *m_pitch;
extern cvar_t *m_yaw;
extern cvar_t *m_forward;
extern cvar_t *m_side;

extern cvar_t *lookstrafe;
extern cvar_t *lookspring;
extern cvar_t *cl_pitchdown;
extern cvar_t *cl_pitchup;
extern cvar_t *cl_yawspeed;
extern cvar_t *cl_sidespeed;
extern cvar_t *cl_forwardspeed;
extern cvar_t *cl_pitchspeed;
extern cvar_t *cl_movespeedkey;

cvar_t *m_input;
static cvar_t *m_mode;   // 0: cursor sample delta, 1: delta from window center, 2: Raw Input (default)
static cvar_t *m_debug;  // 1: print raw cursor/center values to the console
cvar_t *m_filter;
cvar_t *sensitivity;

static cvar_t *m_customaccel;
static cvar_t *m_customaccel_scale;
static cvar_t *m_customaccel_max;
static cvar_t *m_customaccel_exponent;

cvar_t *cl_autojump = NULL;
static bool g_ducktap_active = false;
static bool g_ducktap_pending_down = false;

int mouse_buttons;
int mouse_oldbuttonstate;

// Mouse state. Everything here is a per-frame delta except the "prev" sample.
float mouse_x, mouse_y;                  // delta for this frame (after filter/scale)
float diffYaw, diffPitch;                // referenced by input.cpp (extern)
static float old_mouse_x, old_mouse_y;   // previous raw delta (for m_filter)
static int   prev_pos_x, prev_pos_y;     // last cursor sample from the engine
static bool  have_prev_pos = false;      // false => next sample only seeds prev_pos

static int mouseactive;
static int mouseinitialized = 0;

// ---------------------------------------------------------------------------
// Joystick
// ---------------------------------------------------------------------------

#define JOY_ABSOLUTE_AXIS 0x00000000
#define JOY_RELATIVE_AXIS 0x00000010
#define JOY_MAX_AXES      6
#define JOY_AXIS_X        0
#define JOY_AXIS_Y        1
#define JOY_AXIS_Z        2
#define JOY_AXIS_R        3
#define JOY_AXIS_U        4
#define JOY_AXIS_V        5

enum _ControlList
{
	AxisNada = 0,
	AxisForward,
	AxisLook,
	AxisSide,
	AxisTurn
};

static DWORD dwAxisFlags[JOY_MAX_AXES] =
{
	JOY_RETURNX,
	JOY_RETURNY,
	JOY_RETURNZ,
	JOY_RETURNR,
	JOY_RETURNU,
	JOY_RETURNV
};

static DWORD dwAxisMap[JOY_MAX_AXES];
static DWORD dwControlMap[JOY_MAX_AXES];
static PDWORD pdwRawValue[JOY_MAX_AXES];

cvar_t *in_joystick;
static cvar_t *joy_name;
static cvar_t *joy_advanced;
static cvar_t *joy_advaxisx;
static cvar_t *joy_advaxisy;
static cvar_t *joy_advaxisz;
static cvar_t *joy_advaxisr;
static cvar_t *joy_advaxisu;
static cvar_t *joy_advaxisv;
static cvar_t *joy_forwardthreshold;
static cvar_t *joy_sidethreshold;
static cvar_t *joy_pitchthreshold;
static cvar_t *joy_yawthreshold;
static cvar_t *joy_forwardsensitivity;
static cvar_t *joy_sidesensitivity;
static cvar_t *joy_pitchsensitivity;
static cvar_t *joy_yawsensitivity;
static cvar_t *joy_wwhack1;
static cvar_t *joy_wwhack2;

static int   joy_avail, joy_advancedinit, joy_haspov;
static DWORD joy_oldbuttonstate, joy_oldpovstate;
static int   joy_id;
static DWORD joy_flags;
static DWORD joy_numbuttons;

static JOYINFOEX ji;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static float NormalizeYaw( float yaw )
{
	// Keep yaw in [-180, 180) without relying on anglemod (C/C++ linkage mismatch).
	yaw = (float)fmod( yaw, 360.0 );
	if ( yaw >= 180.0f )
		yaw -= 360.0f;
	else if ( yaw < -180.0f )
		yaw += 360.0f;
	return yaw;
}

static void IN_DuckTapDown( void )
{
	g_ducktap_active = true;
	g_ducktap_pending_down = true;
}

static void IN_DuckTapUp( void )
{
	g_ducktap_active = false;
	g_ducktap_pending_down = false;
	gEngfuncs.pfnClientCmd( "-duck" );
}

void IN_ProcessAutoJumpAndDuckTap( bool onGround, bool jumpHeld, usercmd_t *cmd )
{
	if ( cl_autojump && cl_autojump->value != 0.0f && onGround && jumpHeld && cmd )
	{
		cmd->buttons |= IN_JUMP;
	}

	if ( g_ducktap_active )
	{
		if ( onGround && g_ducktap_pending_down )
		{
			if ( cmd )
				cmd->buttons |= IN_DUCK;
			gEngfuncs.pfnClientCmd( "+duck" );
			g_ducktap_pending_down = false;
		}
		else if ( !g_ducktap_pending_down )
		{
			if ( cmd )
				cmd->buttons &= ~IN_DUCK;
			gEngfuncs.pfnClientCmd( "-duck" );
			if ( !onGround )
				g_ducktap_pending_down = true;
		}
	}
}

// ---------------------------------------------------------------------------
// Raw Input (m_mode 2). Xash3D keeps the cursor pinned in the window, so cursor
// positions never change. Raw Input gives real relative motion. A hidden
// message-only window receives WM_INPUT; its window procedure accumulates the
// motion no matter which message pump dispatches it.
// ---------------------------------------------------------------------------

static HWND  g_hRawWnd = NULL;
static bool  g_rawReady = false;
static bool  g_rawClassRegistered = false;
static LONG  g_rawDX = 0, g_rawDY = 0;

static LRESULT CALLBACK RawInputWndProc( HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam )
{
	if ( uMsg == WM_INPUT )
	{
		RAWINPUT ri;
		UINT size = sizeof( ri );

		if ( GetRawInputData( (HRAWINPUT)lParam, RID_INPUT, &ri, &size, sizeof( RAWINPUTHEADER ) ) != (UINT)-1 &&
			ri.header.dwType == RIM_TYPEMOUSE &&
			!( ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE ) )
		{
			g_rawDX += ri.data.mouse.lLastX;
			g_rawDY += ri.data.mouse.lLastY;
		}
	}

	return DefWindowProc( hWnd, uMsg, wParam, lParam );
}

static void Raw_Init( void )
{
	if ( g_rawReady )
		return;

	HINSTANCE hInst = GetModuleHandle( NULL );

	if ( !g_rawClassRegistered )
	{
		WNDCLASSA wc;
		memset( &wc, 0, sizeof( wc ) );
		wc.lpfnWndProc = RawInputWndProc;
		wc.hInstance = hInst;
		wc.lpszClassName = "BugfixedHLRawInput";

		if ( !RegisterClassA( &wc ) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS )
			return;

		g_rawClassRegistered = true;
	}

	g_hRawWnd = CreateWindowExA( 0, "BugfixedHLRawInput", "", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, hInst, NULL );
	if ( !g_hRawWnd )
		return;

	RAWINPUTDEVICE rid;
	rid.usUsagePage = 0x01; // generic desktop
	rid.usUsage = 0x02;     // mouse
	rid.dwFlags = RIDEV_INPUTSINK;
	rid.hwndTarget = g_hRawWnd;

	if ( !RegisterRawInputDevices( &rid, 1, sizeof( rid ) ) )
	{
		DestroyWindow( g_hRawWnd );
		g_hRawWnd = NULL;
		return;
	}

	g_rawDX = g_rawDY = 0;
	g_rawReady = true;
}

static void Raw_Shutdown( void )
{
	if ( !g_rawReady )
		return;

	RAWINPUTDEVICE rid;
	rid.usUsagePage = 0x01;
	rid.usUsage = 0x02;
	rid.dwFlags = RIDEV_REMOVE;
	rid.hwndTarget = NULL;
	RegisterRawInputDevices( &rid, 1, sizeof( rid ) );

	if ( g_hRawWnd )
		DestroyWindow( g_hRawWnd );

	g_hRawWnd = NULL;
	g_rawReady = false;
}

// Deliver any pending WM_INPUT messages of our window to its window procedure.
static void Raw_Pump( void )
{
	MSG msg;

	if ( !g_rawReady )
		return;

	while ( PeekMessage( &msg, g_hRawWnd, WM_INPUT, WM_INPUT, PM_REMOVE ) )
		DispatchMessage( &msg );
}

// Throw away whatever motion piled up while the mouse was not in use.
static void Raw_Flush( void )
{
	Raw_Pump();
	g_rawDX = 0;
	g_rawDY = 0;
}

// Drop every residual value so nothing carries over into the next frame.
static void ResetMouseDeltas( void )
{
	mouse_x = 0.0f;
	mouse_y = 0.0f;
	diffYaw = 0.0f;
	diffPitch = 0.0f;
	old_mouse_x = 0.0f;
	old_mouse_y = 0.0f;
	have_prev_pos = false;
	Raw_Flush();
}

void Force_CenterView_f( void )
{
	vec3_t viewangles;

	if ( !iMouseInUse )
	{
		gEngfuncs.GetViewAngles( (float *)viewangles );
		viewangles[PITCH] = 0;
		gEngfuncs.SetViewAngles( (float *)viewangles );
	}
}

static bool CheckIsMouseInGame( void )
{
	if ( !mouseactive )
	{
		g_iMouseInGame = 0;
		return false;
	}

	g_iMouseInGame = 1;
	return true;
}

// ---------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------

void DLLEXPORT IN_ActivateMouse( void )
{
	if ( !mouseinitialized )
		return;

	ResetMouseDeltas();
	mouseactive = 1;
	g_iMouseInGame = 1;
}

void DLLEXPORT IN_DeactivateMouse( void )
{
	if ( !mouseinitialized )
		return;

	mouseactive = 0;
	g_iMouseInGame = 0;
	ResetMouseDeltas();
}

void IN_StartupMouse( void )
{
	if ( gEngfuncs.CheckParm( "-nomouse", NULL ) )
		return;

	if ( mouseinitialized )
		return;

	mouseinitialized = 1;
	mouse_buttons = MOUSE_BUTTON_COUNT;
	ResetMouseDeltas();
}

void IN_GetMousePos( int *mx, int *my )
{
	gEngfuncs.GetMousePosition( mx, my );
}

void IN_ResetMouse( void )
{
	ResetMouseDeltas();
}

void DLLEXPORT IN_MouseEvent( int mstate )
{
	int i;

	if ( iMouseInUse || g_iVisibleMouse )
	{
		// Only deliver releases so no button stays stuck while the cursor is free.
		for ( i = 0; i < mouse_buttons; i++ )
		{
			if ( !( mstate & ( 1 << i ) ) && ( mouse_oldbuttonstate & ( 1 << i ) ) )
			{
				gEngfuncs.Key_Event( K_MOUSE1 + i, 0 );
				mouse_oldbuttonstate &= ~( 1 << i );
			}
		}
		return;
	}

	for ( i = 0; i < mouse_buttons; i++ )
	{
		if ( ( mstate & ( 1 << i ) ) && !( mouse_oldbuttonstate & ( 1 << i ) ) )
			gEngfuncs.Key_Event( K_MOUSE1 + i, 1 );

		if ( !( mstate & ( 1 << i ) ) && ( mouse_oldbuttonstate & ( 1 << i ) ) )
			gEngfuncs.Key_Event( K_MOUSE1 + i, 0 );
	}

	mouse_oldbuttonstate = mstate;
}

static void IN_ScaleMouse( float *x, float *y )
{
	float mx = *x;
	float my = *y;

	float mouse_sensitivity = gHUD.GetSensitivity();
	if ( mouse_sensitivity == 0 )
		mouse_sensitivity = sensitivity->value;

	if ( m_customaccel->value != 0 )
	{
		float raw_distance = sqrtf( mx * mx + my * my );
		float accel_scale = m_customaccel_scale->value;
		float accel_max = m_customaccel_max->value;
		float accel_exp = m_customaccel_exponent->value;
		float accelerated = (float)pow( raw_distance, accel_exp ) * accel_scale + mouse_sensitivity;

		if ( accel_max > 0.0001f && accelerated > accel_max )
			accelerated = accel_max;

		*x *= accelerated;
		*y *= accelerated;

		if ( m_customaccel->value == 2 )
		{
			*x *= m_yaw->value;
			*y *= m_pitch->value;
		}
	}
	else
	{
		*x *= mouse_sensitivity;
		*y *= mouse_sensitivity;
	}
}

// Relative mouse movement.
//
// The engine gives us the cursor position (absolute). The delta is the difference
// between two consecutive samples. Nothing is accumulated across frames, and the
// first sample after any state change (activation, menu, intermission, camera)
// only seeds the reference so it can never turn into a bogus delta.
void IN_MouseMove( float frametime, usercmd_t *cmd )
{
	vec3_t viewangles;
	int cur_x = 0, cur_y = 0;

	gEngfuncs.GetViewAngles( (float *)viewangles );
	V_StopPitchDrift();

	if ( m_debug->value )
	{
		// Once per second: which gate (if any) is blocking mouse look.
		static float next_report = 0.0f;
		float now = gEngfuncs.GetClientTime();
		if ( now >= next_report )
		{
			next_report = now + 1.0f;
			gEngfuncs.Con_Printf( "mouse gates: mouseactive=%d initialized=%d visible=%d inuse=%d intermission=%d m_mode=%d\n",
				mouseactive, mouseinitialized, g_iVisibleMouse, iMouseInUse, gHUD.m_iIntermission, (int)m_mode->value );
		}
	}

	if ( iMouseInUse || g_iVisibleMouse || gHUD.m_iIntermission || !CheckIsMouseInGame() )
	{
		ResetMouseDeltas();
		return;
	}

	int diff_x, diff_y;
	int mode = (int)m_mode->value;

	if ( mode == 2 && !g_rawReady )
		mode = 0; // Raw Input unavailable: fall back to cursor samples

	if ( mode == 2 )
	{
		// Mode 2: relative motion from Raw Input. Not affected by where the engine
		// keeps the cursor, and nothing is left over once it has been consumed.
		Raw_Pump();

		diff_x = (int)g_rawDX;
		diff_y = (int)g_rawDY;
		g_rawDX = 0;
		g_rawDY = 0;

		if ( m_debug->value && ( diff_x != 0 || diff_y != 0 ) )
			gEngfuncs.Con_Printf( "m_mode 2: raw %d %d\n", diff_x, diff_y );
	}
	else if ( mode == 1 )
	{
		// Mode 1: classic Valve behaviour. Delta = cursor - window center, then
		// the cursor is put back in the center.
		POINT pt;
		int cx = gEngfuncs.GetWindowCenterX();
		int cy = gEngfuncs.GetWindowCenterY();

		if ( !GetCursorPos( &pt ) )
			return;

		if ( m_debug->value && ( pt.x != cx || pt.y != cy ) )
			gEngfuncs.Con_Printf( "m_mode 1: cursor %d %d center %d %d\n", (int)pt.x, (int)pt.y, cx, cy );

		SetCursorPos( cx, cy );

		if ( !have_prev_pos )
		{
			have_prev_pos = true;
			return;
		}

		diff_x = pt.x - cx;
		diff_y = pt.y - cy;
	}
	else
	{
		// Mode 0: difference between two consecutive engine cursor samples.
		gEngfuncs.GetMousePosition( &cur_x, &cur_y );

		if ( m_debug->value && ( cur_x != prev_pos_x || cur_y != prev_pos_y ) )
			gEngfuncs.Con_Printf( "m_mode 0: pos %d %d\n", cur_x, cur_y );

		if ( !have_prev_pos )
		{
			prev_pos_x = cur_x;
			prev_pos_y = cur_y;
			have_prev_pos = true;
			return;
		}

		diff_x = cur_x - prev_pos_x;
		diff_y = cur_y - prev_pos_y;
		prev_pos_x = cur_x;
		prev_pos_y = cur_y;
	}

	// A huge jump is a cursor warp (window focus, resolution change), not real movement.
	if ( abs( diff_x ) > 2000 || abs( diff_y ) > 2000 )
		return;

	mouse_x = (float)diff_x;
	mouse_y = (float)diff_y;

	if ( m_filter->value )
	{
		float fx = ( mouse_x + old_mouse_x ) * 0.5f;
		float fy = ( mouse_y + old_mouse_y ) * 0.5f;
		old_mouse_x = mouse_x;
		old_mouse_y = mouse_y;
		mouse_x = fx;
		mouse_y = fy;
	}
	else
	{
		old_mouse_x = mouse_x;
		old_mouse_y = mouse_y;
	}

	if ( mouse_x != 0.0f || mouse_y != 0.0f )
	{
		IN_ScaleMouse( &mouse_x, &mouse_y );

		if ( ( in_strafe.state & 1 ) || ( lookstrafe->value && ( in_mlook.state & 1 ) ) )
			cmd->sidemove += m_side->value * mouse_x;
		else
			viewangles[YAW] -= m_yaw->value * mouse_x;

		if ( !( in_strafe.state & 1 ) )
		{
			viewangles[PITCH] += m_pitch->value * mouse_y;
			if ( viewangles[PITCH] > cl_pitchdown->value )
				viewangles[PITCH] = cl_pitchdown->value;
			if ( viewangles[PITCH] < -cl_pitchup->value )
				viewangles[PITCH] = -cl_pitchup->value;
		}

		viewangles[YAW] = NormalizeYaw( viewangles[YAW] );
		gEngfuncs.SetViewAngles( (float *)viewangles );
	}

	// Nothing left over for the next frame.
	mouse_x = 0.0f;
	mouse_y = 0.0f;
}

// The old code accumulated the ABSOLUTE cursor position here every frame, which
// is what made the camera drift with the mouse at rest. Deltas are computed from
// consecutive samples in IN_MouseMove, so there is nothing to accumulate.
void DLLEXPORT IN_Accumulate( void )
{
}

void DLLEXPORT IN_ClearStates( void )
{
	ResetMouseDeltas();
	mouse_oldbuttonstate = 0;
}

// ---------------------------------------------------------------------------
// Joystick
// ---------------------------------------------------------------------------

static void Joy_AdvancedUpdate_f( void );

static void IN_StartupJoystick( void )
{
	int numdevs;
	JOYCAPS jc;
	MMRESULT mmr;

	joy_avail = 0;

	if ( gEngfuncs.CheckParm( "-nojoy", NULL ) )
		return;

	numdevs = joyGetNumDevs();
	if ( numdevs == 0 )
		return;

	for ( joy_id = 0; joy_id < numdevs; joy_id++ )
	{
		memset( &ji, 0, sizeof( ji ) );
		ji.dwSize = sizeof( ji );
		ji.dwFlags = JOY_RETURNCENTERED;

		if ( ( mmr = joyGetPosEx( joy_id, &ji ) ) == JOYERR_NOERROR )
			break;
	}

	if ( joy_id == numdevs )
		return;

	memset( &jc, 0, sizeof( jc ) );
	if ( ( mmr = joyGetDevCaps( joy_id, &jc, sizeof( jc ) ) ) != JOYERR_NOERROR )
		return;

	joy_numbuttons = jc.wNumButtons;
	joy_haspov = 0;
	joy_flags = jc.wCaps;
	if ( ( jc.wCaps & JOYCAPS_HASPOV ) && ( jc.wCaps & JOYCAPS_POVCTS ) )
		joy_haspov = 1;

	joy_avail = 1;
	joy_advancedinit = 0;
}

static void Joy_AdvancedUpdate_f( void )
{
	int i;
	DWORD dwTemp;

	if ( joy_advanced->value == 0.0f )
	{
		dwAxisMap[JOY_AXIS_X] = AxisTurn;
		dwControlMap[JOY_AXIS_X] = JOY_ABSOLUTE_AXIS;
		dwAxisMap[JOY_AXIS_Y] = AxisForward;
		dwControlMap[JOY_AXIS_Y] = JOY_ABSOLUTE_AXIS;
		dwAxisMap[JOY_AXIS_Z] = AxisNada;
		dwAxisMap[JOY_AXIS_R] = AxisNada;
		dwAxisMap[JOY_AXIS_U] = AxisNada;
		dwAxisMap[JOY_AXIS_V] = AxisNada;
	}
	else
	{
		if ( strcmp( joy_name->string, "joystick" ) != 0 )
		{
			// Non-default name: nothing special to do, the user's mapping is used below.
		}

		dwAxisMap[JOY_AXIS_X] = (DWORD)joy_advaxisx->value;
		dwAxisMap[JOY_AXIS_Y] = (DWORD)joy_advaxisy->value;
		dwAxisMap[JOY_AXIS_Z] = (DWORD)joy_advaxisz->value;
		dwAxisMap[JOY_AXIS_R] = (DWORD)joy_advaxisr->value;
		dwAxisMap[JOY_AXIS_U] = (DWORD)joy_advaxisu->value;
		dwAxisMap[JOY_AXIS_V] = (DWORD)joy_advaxisv->value;

		for ( i = 0; i < JOY_MAX_AXES; i++ )
			dwControlMap[i] = JOY_ABSOLUTE_AXIS;
	}

	joy_flags = 0;
	for ( i = 0; i < JOY_MAX_AXES; i++ )
	{
		if ( dwAxisMap[i] != AxisNada )
			joy_flags |= dwAxisFlags[i];
	}
	joy_flags |= JOY_RETURNCENTERED | JOY_RETURNBUTTONS | JOY_RETURNPOV;
	(void)dwTemp;
	(void)pdwRawValue;
}

static int ReadJoystick( void )
{
	memset( &ji, 0, sizeof( ji ) );
	ji.dwSize = sizeof( ji );
	ji.dwFlags = joy_flags;

	if ( joyGetPosEx( joy_id, &ji ) == JOYERR_NOERROR )
		return 1;

	// Read failed: stop polling it.
	joy_avail = 0;
	return 0;
}

void IN_Commands( void )
{
	int i, key_index;
	DWORD buttonstate, povstate;

	if ( !joy_avail )
		return;

	if ( !ReadJoystick() )
		return;

	buttonstate = ji.dwButtons;

	for ( i = 0; i < (int)joy_numbuttons; i++ )
	{
		if ( ( buttonstate & ( 1 << i ) ) && !( joy_oldbuttonstate & ( 1 << i ) ) )
		{
			key_index = ( i < 4 ) ? K_JOY1 : K_AUX1;
			gEngfuncs.Key_Event( key_index + i, 1 );
		}

		if ( !( buttonstate & ( 1 << i ) ) && ( joy_oldbuttonstate & ( 1 << i ) ) )
		{
			key_index = ( i < 4 ) ? K_JOY1 : K_AUX1;
			gEngfuncs.Key_Event( key_index + i, 0 );
		}
	}
	joy_oldbuttonstate = buttonstate;

	if ( joy_haspov )
	{
		povstate = 0;

		if ( ji.dwPOV != JOY_POVCENTERED )
		{
			if ( ji.dwPOV == JOY_POVFORWARD )
				povstate |= 0x01;
			if ( ji.dwPOV == JOY_POVRIGHT )
				povstate |= 0x02;
			if ( ji.dwPOV == JOY_POVBACKWARD )
				povstate |= 0x04;
			if ( ji.dwPOV == JOY_POVLEFT )
				povstate |= 0x08;
		}

		for ( i = 0; i < 4; i++ )
		{
			if ( ( povstate & ( 1 << i ) ) && !( joy_oldpovstate & ( 1 << i ) ) )
				gEngfuncs.Key_Event( K_AUX29 + i, 1 );

			if ( !( povstate & ( 1 << i ) ) && ( joy_oldpovstate & ( 1 << i ) ) )
				gEngfuncs.Key_Event( K_AUX29 + i, 0 );
		}
		joy_oldpovstate = povstate;
	}
}

static void IN_JoyMove( float frametime, usercmd_t *cmd )
{
	float speed, aspeed;
	float fAxisValue, fTemp;
	int i;
	vec3_t viewangles;

	if ( !joy_avail || !in_joystick->value )
		return;

	if ( !ReadJoystick() )
		return;

	if ( in_speed.state & 1 )
		speed = cl_movespeedkey->value;
	else
		speed = 1.0f;
	aspeed = speed * frametime;

	gEngfuncs.GetViewAngles( (float *)viewangles );

	for ( i = 0; i < JOY_MAX_AXES; i++ )
	{
		switch ( i )
		{
		case JOY_AXIS_X: fAxisValue = (float)ji.dwXpos; break;
		case JOY_AXIS_Y: fAxisValue = (float)ji.dwYpos; break;
		case JOY_AXIS_Z: fAxisValue = (float)ji.dwZpos; break;
		case JOY_AXIS_R: fAxisValue = (float)ji.dwRpos; break;
		case JOY_AXIS_U: fAxisValue = (float)ji.dwUpos; break;
		default:         fAxisValue = (float)ji.dwVpos; break;
		}

		// Map 0..65535 to -1..1
		fAxisValue = ( fAxisValue - 32768.0f ) / 32768.0f;

		switch ( dwAxisMap[i] )
		{
		case AxisForward:
			if ( fabsf( fAxisValue ) > joy_forwardthreshold->value )
				cmd->forwardmove += ( fAxisValue * joy_forwardsensitivity->value ) * speed * cl_forwardspeed->value;
			break;

		case AxisSide:
			if ( fabsf( fAxisValue ) > joy_sidethreshold->value )
				cmd->sidemove += ( fAxisValue * joy_sidesensitivity->value ) * speed * cl_sidespeed->value;
			break;

		case AxisTurn:
			if ( ( in_strafe.state & 1 ) || ( lookstrafe->value && ( in_jlook.state & 1 ) ) )
			{
				if ( fabsf( fAxisValue ) > joy_sidethreshold->value )
					cmd->sidemove -= ( fAxisValue * joy_sidesensitivity->value ) * speed * cl_sidespeed->value;
			}
			else
			{
				if ( fabsf( fAxisValue ) > joy_yawthreshold->value )
				{
					fTemp = fAxisValue * joy_yawsensitivity->value * aspeed * cl_yawspeed->value;
					viewangles[YAW] = NormalizeYaw( viewangles[YAW] - fTemp );
				}
			}
			break;

		case AxisLook:
			if ( in_jlook.state & 1 )
			{
				if ( fabsf( fAxisValue ) > joy_pitchthreshold->value )
				{
					viewangles[PITCH] += fAxisValue * joy_pitchsensitivity->value * aspeed * cl_pitchspeed->value;

					if ( viewangles[PITCH] > cl_pitchdown->value )
						viewangles[PITCH] = cl_pitchdown->value;
					if ( viewangles[PITCH] < -cl_pitchup->value )
						viewangles[PITCH] = -cl_pitchup->value;
				}
			}
			break;

		default:
			break;
		}
	}

	gEngfuncs.SetViewAngles( (float *)viewangles );
}

// ---------------------------------------------------------------------------
// Init / shutdown / per-frame entry points
// ---------------------------------------------------------------------------

void IN_Init( void )
{
	m_filter = gEngfuncs.pfnRegisterVariable( "m_filter", "0", FCVAR_ARCHIVE );
	sensitivity = gEngfuncs.pfnRegisterVariable( "sensitivity", "3", FCVAR_ARCHIVE );
	m_input = gEngfuncs.pfnRegisterVariable( "m_input", "1", FCVAR_ARCHIVE );
	m_mode = gEngfuncs.pfnRegisterVariable( "m_mode", "2", FCVAR_ARCHIVE );
	m_debug = gEngfuncs.pfnRegisterVariable( "m_debug", "0", 0 );

	m_customaccel = gEngfuncs.pfnRegisterVariable( "m_customaccel", "0", FCVAR_ARCHIVE );
	m_customaccel_scale = gEngfuncs.pfnRegisterVariable( "m_customaccel_scale", "0.04", FCVAR_ARCHIVE );
	m_customaccel_max = gEngfuncs.pfnRegisterVariable( "m_customaccel_max", "0", FCVAR_ARCHIVE );
	m_customaccel_exponent = gEngfuncs.pfnRegisterVariable( "m_customaccel_exponent", "1", FCVAR_ARCHIVE );

	cl_autojump = gEngfuncs.pfnRegisterVariable( "cl_autojump", "1", FCVAR_ARCHIVE );
	gEngfuncs.pfnAddCommand( "+ducktap", IN_DuckTapDown );
	gEngfuncs.pfnAddCommand( "-ducktap", IN_DuckTapUp );

	in_joystick = gEngfuncs.pfnRegisterVariable( "joystick", "0", FCVAR_ARCHIVE );
	joy_name = gEngfuncs.pfnRegisterVariable( "joyname", "joystick", 0 );
	joy_advanced = gEngfuncs.pfnRegisterVariable( "joyadvanced", "0", 0 );
	joy_advaxisx = gEngfuncs.pfnRegisterVariable( "joyadvaxisx", "0", 0 );
	joy_advaxisy = gEngfuncs.pfnRegisterVariable( "joyadvaxisy", "0", 0 );
	joy_advaxisz = gEngfuncs.pfnRegisterVariable( "joyadvaxisz", "0", 0 );
	joy_advaxisr = gEngfuncs.pfnRegisterVariable( "joyadvaxisr", "0", 0 );
	joy_advaxisu = gEngfuncs.pfnRegisterVariable( "joyadvaxisu", "0", 0 );
	joy_advaxisv = gEngfuncs.pfnRegisterVariable( "joyadvaxisv", "0", 0 );
	joy_forwardthreshold = gEngfuncs.pfnRegisterVariable( "joyforwardthreshold", "0.15", 0 );
	joy_sidethreshold = gEngfuncs.pfnRegisterVariable( "joysidethreshold", "0.15", 0 );
	joy_pitchthreshold = gEngfuncs.pfnRegisterVariable( "joypitchthreshold", "0.15", 0 );
	joy_yawthreshold = gEngfuncs.pfnRegisterVariable( "joyyawthreshold", "0.15", 0 );
	joy_forwardsensitivity = gEngfuncs.pfnRegisterVariable( "joyforwardsensitivity", "-1.0", 0 );
	joy_sidesensitivity = gEngfuncs.pfnRegisterVariable( "joysidesensitivity", "-1.0", 0 );
	joy_pitchsensitivity = gEngfuncs.pfnRegisterVariable( "joypitchsensitivity", "1.0", 0 );
	joy_yawsensitivity = gEngfuncs.pfnRegisterVariable( "joyyawsensitivity", "-1.0", 0 );
	joy_wwhack1 = gEngfuncs.pfnRegisterVariable( "joywwhack1", "0.0", 0 );
	joy_wwhack2 = gEngfuncs.pfnRegisterVariable( "joywwhack2", "0.0", 0 );

	gEngfuncs.pfnAddCommand( "force_centerview", Force_CenterView_f );
	gEngfuncs.pfnAddCommand( "joyadvancedupdate", Joy_AdvancedUpdate_f );

	IN_StartupMouse();
	Raw_Init();
	IN_StartupJoystick();

	if ( joy_avail )
		Joy_AdvancedUpdate_f();
}

void IN_Shutdown( void )
{
	IN_DeactivateMouse();
	Raw_Shutdown();
	mouseinitialized = 0;
}

void IN_Move( float frametime, usercmd_t *cmd )
{
	if ( !iMouseInUse && mouseactive )
		IN_MouseMove( frametime, cmd );

	IN_JoyMove( frametime, cmd );
}
