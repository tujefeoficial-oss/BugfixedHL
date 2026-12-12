//========= Copyright © 1996-2002, Valve LLC, All rights reserved. ============
//
// Purpose: 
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
#include "windows.h"
#include <stdlib.h>
#include <math.h>

#define MOUSE_BUTTON_COUNT 5

int g_iVisibleMouse = 1;
int g_iMouseInGame = 0;

extern "C"
{
	void DLLEXPORT IN_ActivateMouse( void );
	void DLLEXPORT IN_DeactivateMouse( void );
	void DLLEXPORT IN_MouseEvent (int mstate);
	void DLLEXPORT IN_Accumulate (void);
	void DLLEXPORT IN_ClearStates (void);
}

extern "C" float anglemod( float a );

extern cl_enginefunc_t gEngfuncs;
extern int iMouseInUse;

extern kbutton_t	in_strafe;
extern kbutton_t	in_mlook;
extern kbutton_t	in_speed;
extern kbutton_t	in_jlook;

extern cvar_t	*m_pitch;
extern cvar_t	*m_yaw;
extern cvar_t	*m_forward;
extern cvar_t	*m_side;

extern cvar_t *lookstrafe;
extern cvar_t *lookspring;
extern cvar_t *cl_pitchdown;
extern cvar_t *cl_pitchup;
extern cvar_t *cl_yawspeed;
extern cvar_t *cl_sidespeed;
extern cvar_t *cl_forwardspeed;
extern cvar_t *cl_pitchspeed;
extern cvar_t *cl_movespeedkey;

cvar_t		*m_input;
cvar_t		*m_filter;
cvar_t		*sensitivity;

static cvar_t *m_customaccel;
static cvar_t *m_customaccel_scale;
static cvar_t *m_customaccel_max;
static cvar_t *m_customaccel_exponent;

int			mouse_buttons;
int			mouse_oldbuttonstate;
POINT		current_pos;
float		mouse_x, mouse_y, old_mouse_x, old_mouse_y, mx_accum, my_accum;
float		diffYaw, diffPitch;

static int	mouseactive;
static int	mouseinitialized = 0;

#define JOY_ABSOLUTE_AXIS	0x00000000
#define JOY_RELATIVE_AXIS	0x00000010
#define	JOY_MAX_AXES		6
#define JOY_AXIS_X			0
#define JOY_AXIS_Y			1
#define JOY_AXIS_Z			2
#define JOY_AXIS_R			3
#define JOY_AXIS_U			4
#define JOY_AXIS_V			5

enum _ControlList
{
	AxisNada = 0,
	AxisForward,
	AxisLook,
	AxisSide,
	AxisTurn
};

DWORD dwAxisFlags[JOY_MAX_AXES] =
{
	JOY_RETURNX,
	JOY_RETURNY,
	JOY_RETURNZ,
	JOY_RETURNR,
	JOY_RETURNU,
	JOY_RETURNV
};

DWORD	dwAxisMap[ JOY_MAX_AXES ];
DWORD	dwControlMap[ JOY_MAX_AXES ];
PDWORD	pdwRawValue[ JOY_MAX_AXES ];

cvar_t	*in_joystick;
cvar_t	*joy_name;
cvar_t	*joy_advanced;
cvar_t	*joy_advaxisx;
cvar_t	*joy_advaxisy;
cvar_t	*joy_advaxisz;
cvar_t	*joy_advaxisr;
cvar_t	*joy_advaxisu;
cvar_t	*joy_advaxisv;
cvar_t	*joy_forwardthreshold;
cvar_t	*joy_sidethreshold;
cvar_t	*joy_pitchthreshold;
cvar_t	*joy_yawthreshold;
cvar_t	*joy_forwardsensitivity;
cvar_t	*joy_sidesensitivity;
cvar_t	*joy_pitchsensitivity;
cvar_t	*joy_yawsensitivity;
cvar_t	*joy_wwhack1;
cvar_t	*joy_wwhack2;

int			joy_avail, joy_advancedinit, joy_haspov;
DWORD		joy_oldbuttonstate, joy_oldpovstate;

int			joy_id;
DWORD		joy_flags;
DWORD		joy_numbuttons;

static JOYINFOEX	ji;

static void ResetMouseDeltas( void )
{
	mouse_x = 0.0f;
	mouse_y = 0.0f;
	old_mouse_x = 0.0f;
	old_mouse_y = 0.0f;
	mx_accum = 0.0f;
	my_accum = 0.0f;
	diffYaw = 0.0f;
	diffPitch = 0.0f;
}

void Force_CenterView_f (void)
{
	vec3_t viewangles;

	if (!iMouseInUse)
	{
		gEngfuncs.GetViewAngles( (float *)viewangles );
		viewangles[PITCH] = 0;
		gEngfuncs.SetViewAngles( (float *)viewangles );
	}
}

bool CheckIsMouseInGame()
{
	if (!mouseactive)
	{
		g_iMouseInGame = 0;
		return false;
	}

	g_iMouseInGame = 1;
	return true;
}

void DLLEXPORT IN_ActivateMouse (void)
{
	if (!mouseinitialized)
		return;

	ResetMouseDeltas();
	mouseactive = 1;
	g_iMouseInGame = 1;
}

void DLLEXPORT IN_DeactivateMouse (void)
{
	if (!mouseinitialized)
		return;

	mouseactive = 0;
	g_iMouseInGame = 0;
	ResetMouseDeltas();
}

void IN_StartupMouse (void)
{
	if ( gEngfuncs.CheckParm ("-nomouse", NULL ) )
		return;

	if (mouseinitialized)
		return;

	mouseinitialized = 1;
	mouse_buttons = MOUSE_BUTTON_COUNT;
	ResetMouseDeltas();
}

void IN_Shutdown (void)
{
	IN_DeactivateMouse();
	mouseinitialized = 0;
}

void IN_GetMousePos( int *mx, int *my )
{
	gEngfuncs.GetMousePosition( mx, my );
}

void IN_ResetMouse( void )
{
	ResetMouseDeltas();
}

void DLLEXPORT IN_MouseEvent (int mstate)
{
	if ( iMouseInUse || g_iVisibleMouse )
	{
		for (int i = 0; i < mouse_buttons; i++)
		{
			if ( !(mstate & (1<<i)) && (mouse_oldbuttonstate & (1<<i)) )
			{
				gEngfuncs.Key_Event (K_MOUSE1 + i, 0);
				mouse_oldbuttonstate &= ~(1<<i);
			}
		}
		return;
	}

	for (int i = 0; i < mouse_buttons; i++)
	{
		if ( (mstate & (1<<i)) && !(mouse_oldbuttonstate & (1<<i)) )
			gEngfuncs.Key_Event (K_MOUSE1 + i, 1);

		if ( !(mstate & (1<<i)) && (mouse_oldbuttonstate & (1<<i)) )
			gEngfuncs.Key_Event (K_MOUSE1 + i, 0);
	}

	mouse_oldbuttonstate = mstate;
}

void IN_ScaleMouse( float *x, float *y )
{
	float mx = *x;
	float my = *y;

	float mouse_senstivity = gHUD.GetSensitivity();
	if (mouse_senstivity == 0)
		mouse_senstivity = sensitivity->value;

	if ( m_customaccel->value != 0 )
	{
		float raw_mouse_movement_distance = sqrt( mx * mx + my * my );
		float acceleration_scale = m_customaccel_scale->value;
		float accelerated_sensitivity_max = m_customaccel_max->value;
		float accelerated_sensitivity_exponent = m_customaccel_exponent->value;
		float accelerated_sensitivity = ( (float)pow( raw_mouse_movement_distance, accelerated_sensitivity_exponent ) * acceleration_scale + mouse_senstivity );

		if ( accelerated_sensitivity_max > 0.0001f && accelerated_sensitivity > accelerated_sensitivity_max )
			accelerated_sensitivity = accelerated_sensitivity_max;

		*x *= accelerated_sensitivity;
		*y *= accelerated_sensitivity;

		if ( m_customaccel->value == 2 )
		{
			*x *= m_yaw->value;
			*y *= m_pitch->value;
		}
	}
	else
	{
		*x *= mouse_senstivity;
		*y *= mouse_senstivity;
	}
}

void IN_MouseMove ( float frametime, usercmd_t *cmd)
{
	static int prev_dx = 0, prev_dy = 0;
	static bool has_prev = false;
	int dx = 0, dy = 0;
	vec3_t viewangles;

	gEngfuncs.GetViewAngles( (float *)viewangles );
	V_StopPitchDrift ();

	if ( !iMouseInUse && !g_iVisibleMouse && !gHUD.m_iIntermission && CheckIsMouseInGame() )
	{
		gEngfuncs.GetMousePosition( &dx, &dy );

		if (!has_prev)
		{
			prev_dx = dx;
			prev_dy = dy;
			has_prev = true;
			return;
		}

		int diff_x = dx - prev_dx;
		int diff_y = dy - prev_dy;
		prev_dx = dx;
		prev_dy = dy;

		if (abs(diff_x) > 4000 || abs(diff_y) > 4000)
			return;

		mouse_x = (float)diff_x + mx_accum;
		mouse_y = (float)diff_y + my_accum;
		mx_accum = 0.0f;
		my_accum = 0.0f;

		if (m_filter->value)
		{
			float fx = (mouse_x + old_mouse_x) * 0.5f;
			float fy = (mouse_y + old_mouse_y) * 0.5f;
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

		IN_ScaleMouse( &mouse_x, &mouse_y );

		if ( (in_strafe.state & 1) || (lookstrafe->value && (in_mlook.state & 1)) )
			cmd->sidemove += m_side->value * mouse_x;
		else
			viewangles[YAW] -= m_yaw->value * mouse_x;

		if ( !(in_strafe.state & 1) )
		{
			viewangles[PITCH] += m_pitch->value * mouse_y;
			if (viewangles[PITCH] > cl_pitchdown->value)
				viewangles[PITCH] = cl_pitchdown->value;
			if (viewangles[PITCH] < -cl_pitchup->value)
				viewangles[PITCH] = -cl_pitchup->value;
		}

		viewangles[YAW] = anglemod(viewangles[YAW]);
		gEngfuncs.SetViewAngles( (float *)viewangles );
	}
	else
	{
		has_prev = false;
	}

	mouse_x = 0.0f;
	mouse_y = 0.0f;
}

void DLLEXPORT IN_Accumulate (void)
{
	if ( iMouseInUse || g_iVisibleMouse || !mouseactive )
		return;

	int dx = 0, dy = 0;
	gEngfuncs.GetMousePosition( &dx, &dy );
	mx_accum += (float)dx;
	my_accum += (float)dy;
}

void DLLEXPORT IN_ClearStates (void)
{
	ResetMouseDeltas();
	mouse_oldbuttonstate = 0;

	if ( !mouseactive )
		return;
}

void IN_StartupJoystick (void)
{
	int			numdevs;
	JOYCAPS		jc;
	MMRESULT	mmr;

	joy_avail = 0;

	if ( gEngfuncs.CheckParm ("
