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

// Added movement cvars/commands (cl_autojump, +ducktap)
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

// +ducktap / -ducktap command handlers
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

// Call from your per-frame movement/HUD hook when on ground (flags & FL_ONGROUND)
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
		float accel
