//========= Copyright © 1996-2002, Valve LLC, All rights reserved. ============
//
// Purpose: 
//
// $NoKeywords: $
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

	mouseactive = 1;
	g_iMouseInGame = 1;
}

void DLLEXPORT IN_DeactivateMouse (void)
{
	if (!mouseinitialized)
		return;

	mouseactive = 0;
	g_iMouseInGame = 0;
	mx_accum = 0;
	my_accum = 0;
}

void IN_StartupMouse (void)
{
	if ( gEngfuncs.CheckParm ("-nomouse", NULL ) )
		return;

	if (mouseinitialized)
		return;

	mouseinitialized = 1;
	mouse_buttons = MOUSE_BUTTON_COUNT;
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
	mx_accum = 0;
	my_accum = 0;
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
	int dx = 0, dy = 0;
	float mx, my;
	vec3_t viewangles;

	gEngfuncs.GetViewAngles( (float *)viewangles );

	if ( in_mlook.state & 1)
		V_StopPitchDrift ();

	if ( !iMouseInUse && !g_iVisibleMouse && !gHUD.m_iIntermission && CheckIsMouseInGame() )
	{
		gEngfuncs.GetMousePosition( &dx, &dy );

		mx = (float)dx + mx_accum;
		my = (float)dy + my_accum;
		mx_accum = 0;
		my_accum = 0;

		if (m_filter->value)
		{
			mouse_x = (mx + old_mouse_x) * 0.5f;
			mouse_y = (my + old_mouse_y) * 0.5f;
		}
		else
		{
			mouse_x = mx;
			mouse_y = my;
		}

		old_mouse_x = mx;
		old_mouse_y = my;

		IN_ScaleMouse( &mouse_x, &mouse_y );

		if ( (in_strafe.state & 1) || (lookstrafe->value && (in_mlook.state & 1) ))
			cmd->sidemove += m_side->value * mouse_x;
		else
			viewangles[YAW] -= m_yaw->value * mouse_x;

		if ( (in_mlook.state & 1) && !(in_strafe.state & 1))
		{
			viewangles[PITCH] += m_pitch->value * mouse_y;
			if (viewangles[PITCH] > cl_pitchdown->value)
			{
				viewangles[PITCH] = cl_pitchdown->value;
				diffPitch = 0;
			}
			if (viewangles[PITCH] < -cl_pitchup->value)
			{
				viewangles[PITCH] = -cl_pitchup->value;
				diffPitch = 0;
			}
		}
		else
		{
			if ((in_strafe.state & 1) && gEngfuncs.IsNoClipping() )
				cmd->upmove -= m_forward->value * mouse_y;
			else
				cmd->forwardmove -= m_forward->value * mouse_y;
		}

		float yaw = anglemod(viewangles[YAW] + diffYaw);
		diffYaw = viewangles[YAW] + diffYaw - yaw;
		viewangles[YAW] = yaw;
		float pitch = anglemod(viewangles[PITCH] + diffPitch);
		if (pitch > 180.0f) pitch -= 360.0f;
		diffPitch = viewangles[PITCH] + diffPitch - pitch;
		viewangles[PITCH] = pitch;
	}

	gEngfuncs.SetViewAngles( (float *)viewangles );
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
	if ( !mouseactive )
		return;

	mx_accum = 0;
	my_accum = 0;
	diffYaw = 0;
	diffPitch = 0;
	mouse_oldbuttonstate = 0;
}

void IN_StartupJoystick (void)
{
	int			numdevs;
	JOYCAPS		jc;
	MMRESULT	mmr;

	joy_avail = 0;

	if ( gEngfuncs.CheckParm ("-nojoy", NULL ) )
		return;

	if ((numdevs = joyGetNumDevs ()) == 0)
	{
		gEngfuncs.Con_DPrintf ("joystick not found -- driver not present\n\n");
		return;
	}

	for (joy_id=0 ; joy_id<numdevs ; joy_id++)
	{
		memset (&ji, 0, sizeof(ji));
		ji.dwSize = sizeof(ji);
		ji.dwFlags = JOY_RETURNCENTERED;

		if ((mmr = joyGetPosEx (joy_id, &ji)) == JOYERR_NOERROR)
			break;
	}

	if (mmr != JOYERR_NOERROR)
	{
		gEngfuncs.Con_DPrintf ("joystick not found -- no valid joysticks (%x)\n\n", mmr);
		return;
	}

	memset (&jc, 0, sizeof(jc));
	if ((mmr = joyGetDevCaps (joy_id, &jc, sizeof(jc))) != JOYERR_NOERROR)
	{
		gEngfuncs.Con_DPrintf ("joystick not found -- invalid joystick capabilities (%x)\n\n", mmr);
		return;
	}

	joy_numbuttons = jc.wNumButtons;
	joy_haspov = jc.wCaps & JOYCAPS_HASPOV;
	joy_oldbuttonstate = joy_oldpovstate = 0;

	gEngfuncs.Con_Printf ("joystick found\n\n");
	joy_avail = 1;
	joy_advancedinit = 0;
}

PDWORD RawValuePointer (int axis)
{
	switch (axis)
	{
	case JOY_AXIS_X: return &ji.dwXpos;
	case JOY_AXIS_Y: return &ji.dwYpos;
	case JOY_AXIS_Z: return &ji.dwZpos;
	case JOY_AXIS_R: return &ji.dwRpos;
	case JOY_AXIS_U: return &ji.dwUpos;
	case JOY_AXIS_V: return &ji.dwVpos;
	}
	return &ji.dwXpos;
}

void Joy_AdvancedUpdate_f (void)
{
	int	i;
	DWORD dwTemp;

	for (i = 0; i < JOY_MAX_AXES; i++)
	{
		dwAxisMap[i] = AxisNada;
		dwControlMap[i] = JOY_ABSOLUTE_AXIS;
		pdwRawValue[i] = RawValuePointer(i);
	}

	if( joy_advanced->value == 0.0)
	{
		dwAxisMap[JOY_AXIS_X] = AxisTurn;
		dwAxisMap[JOY_AXIS_Y] = AxisForward;
	}
	else
	{
		if ( strcmp ( joy_name->string, "joystick") != 0 )
			gEngfuncs.Con_Printf ("\n%s configured\n\n", joy_name->string);

		dwTemp = (DWORD) joy_advaxisx->value;
		dwAxisMap[JOY_AXIS_X] = dwTemp & 0x0000000f;
		dwControlMap[JOY_AXIS_X] = dwTemp & JOY_RELATIVE_AXIS;
		dwTemp = (DWORD) joy_advaxisy->value;
		dwAxisMap[JOY_AXIS_Y] = dwTemp & 0x0000000f;
		dwControlMap[JOY_AXIS_Y] = dwTemp & JOY_RELATIVE_AXIS;
		dwTemp = (DWORD) joy_advaxisz->value;
		dwAxisMap[JOY_AXIS_Z] = dwTemp & 0x0000000f;
		dwControlMap[JOY_AXIS_Z] = dwTemp & JOY_RELATIVE_AXIS;
		dwTemp = (DWORD) joy_advaxisr->value;
		dwAxisMap[JOY_AXIS_R] = dwTemp & 0x0000000f;
		dwControlMap[JOY_AXIS_R] = dwTemp & JOY_RELATIVE_AXIS;
		dwTemp = (DWORD) joy_advaxisu->value;
		dwAxisMap[JOY_AXIS_U] = dwTemp & 0x0000000f;
		dwControlMap[JOY_AXIS_U] = dwTemp & JOY_RELATIVE_AXIS;
		dwTemp = (DWORD) joy_advaxisv->value;
		dwAxisMap[JOY_AXIS_V] = dwTemp & 0x0000000f;
		dwControlMap[JOY_AXIS_V] = dwTemp & JOY_RELATIVE_AXIS;
	}

	joy_flags = JOY_RETURNCENTERED | JOY_RETURNBUTTONS | JOY_RETURNPOV;
	for (i = 0; i < JOY_MAX_AXES; i++)
	{
		if (dwAxisMap[i] != AxisNada)
			joy_flags |= dwAxisFlags[i];
	}
}

void IN_Commands (void)
{
	int		i, key_index;
	DWORD	buttonstate, povstate;

	if (!joy_avail)
		return;

	buttonstate = ji.dwButtons;
	for (i=0 ; i < (int)joy_numbuttons ; i++)
	{
		if ( (buttonstate & (1<<i)) && !(joy_oldbuttonstate & (1<<i)) )
		{
			key_index = (i < 4) ? K_JOY1 : K_AUX1;
			gEngfuncs.Key_Event (key_index + i, 1);
		}

		if ( !(buttonstate & (1<<i)) && (joy_oldbuttonstate & (1<<i)) )
		{
			key_index = (i < 4) ? K_JOY1 : K_AUX1;
			gEngfuncs.Key_Event (key_index + i, 0);
		}
	}
	joy_oldbuttonstate = buttonstate;

	if (joy_haspov)
	{
		povstate = 0;
		if(ji.dwPOV != JOY_POVCENTERED)
		{
			if (ji.dwPOV == JOY_POVFORWARD) povstate |= 0x01;
			if (ji.dwPOV == JOY_POVRIGHT)  povstate |= 0x02;
			if (ji.dwPOV == JOY_POVBACKWARD) povstate |= 0x04;
			if (ji.dwPOV == JOY_POVLEFT)   povstate |= 0x08;
		}
		for (i=0 ; i < 4 ; i++)
		{
			if ( (povstate & (1<<i)) && !(joy_oldpovstate & (1<<i)) )
				gEngfuncs.Key_Event (K_AUX29 + i, 1);

			if ( !(povstate & (1<<i)) && (joy_oldpovstate & (1<<i)) )
				gEngfuncs.Key_Event (K_AUX29 + i, 0);
		}
		joy_oldpovstate = povstate;
	}
}

int IN_ReadJoystick (void)
{
	memset (&ji, 0, sizeof(ji));
	ji.dwSize = sizeof(ji);
	ji.dwFlags = joy_flags;

	if (joyGetPosEx (joy_id, &ji) == JOYERR_NOERROR)
	{
		if (joy_wwhack1->value != 0.0)
			ji.dwUpos += 100;
		return 1;
	}
	return 0;
}

void IN_JoyMove ( float frametime, usercmd_t *cmd )
{
	float	speed, aspeed;
	float	fAxisValue, fTemp;
	int		i;
	vec3_t viewangles;

	gEngfuncs.GetViewAngles( (float *)viewangles );

	if( joy_advancedinit != 1 )
	{
		Joy_AdvancedUpdate_f();
		joy_advancedinit = 1;
	}

	if (!joy_avail || !in_joystick->value)
		return;

	if (IN_ReadJoystick () != 1)
		return;

	speed = (in_speed.state & 1) ? cl_movespeedkey->value : 1.0f;
	aspeed = speed * frametime;

	for (i = 0; i < JOY_MAX_AXES; i++)
	{
		fAxisValue = (float) *pdwRawValue[i] - 32768.0f;

		if (joy_wwhack2->value != 0.0)
		{
			if (dwAxisMap[i] == AxisTurn)
			{
				fTemp = 300.0f * pow(fabs(fAxisValue) / 800.0f, 1.3f);
				if (fTemp > 14000.0f)
					fTemp = 14000.0f;
				fAxisValue = (fAxisValue > 0.0f) ? fTemp : -fTemp;
			}
		}

		fAxisValue /= 32768.0f;

		switch (dwAxisMap[i])
		{
		case AxisForward:
			if ((joy_advanced->value == 0.0) && (in_jlook.state & 1))
			{
				if (fabs(fAxisValue) > joy_pitchthreshold->value)
				{
					if (m_pitch->value < 0.0)
						viewangles[PITCH] -= (fAxisValue * joy_pitchsensitivity->value) * aspeed * cl_pitchspeed->value;
					else
						viewangles[PITCH] += (fAxisValue * joy_pitchsensitivity->value) * aspeed * cl_pitchspeed->value;
					V_StopPitchDrift();
				}
				else if(lookspring->value == 0.0)
					V_StopPitchDrift();
			}
			else if (fabs(fAxisValue) > joy_forwardthreshold->value)
				cmd->forwardmove += (fAxisValue * joy_forwardsensitivity->value) * speed * cl_forwardspeed->value;
			break;

		case AxisSide:
			if (fabs(fAxisValue) > joy_sidethreshold->value)
				cmd->sidemove += (fAxisValue * joy_sidesensitivity->value) * speed * cl_sidespeed->value;
			break;

		case AxisTurn:
			if ((in_strafe.state & 1) || (lookstrafe->value && (in_jlook.state & 1)))
			{
				if (fabs(fAxisValue) > joy_sidethreshold->value)
					cmd->sidemove -= (fAxisValue * joy_sidesensitivity->value) * speed * cl_sidespeed->value;
			}
			else if (fabs(fAxisValue) > joy_yawthreshold->value)
			{
				if(dwControlMap[i] == JOY_ABSOLUTE_AXIS)
					viewangles[YAW] += (fAxisValue * joy_yawsensitivity->value) * aspeed * cl_yawspeed->value;
				else
					viewangles[YAW] += (fAxisValue * joy_yawsensitivity->value) * speed * 180.0f;
			}
			break;

		case AxisLook:
			if (in_jlook.state & 1)
			{
				if (fabs(fAxisValue) > joy_pitchthreshold->value)
				{
					if(dwControlMap[i] == JOY_ABSOLUTE_AXIS)
						viewangles[PITCH] += (fAxisValue * joy_pitchsensitivity->value) * aspeed * cl_pitchspeed->value;
					else
						viewangles[PITCH] += (fAxisValue * joy_pitchsensitivity->value) * speed * 180.0f;
					V_StopPitchDrift();
				}
				else if( lookspring->value == 0.0 )
					V_StopPitchDrift();
			}
			break;

		default:
			break;
		}
	}

	if (viewangles[PITCH] > cl_pitchdown->value)
		viewangles[PITCH] = cl_pitchdown->value;
	if (viewangles[PITCH] < -cl_pitchup->value)
		viewangles[PITCH] = -cl_pitchup->value;

	gEngfuncs.SetViewAngles( (float *)viewangles );
}

void IN_Move ( float frametime, usercmd_t *cmd)
{
	if ( !iMouseInUse && mouseactive )
		IN_MouseMove ( frametime, cmd);

	IN_JoyMove ( frametime, cmd);
}

void IN_Init (void)
{
	m_input					= gEngfuncs.pfnRegisterVariable ( "m_input","1", FCVAR_ARCHIVE );
	m_filter				= gEngfuncs.pfnRegisterVariable ( "m_filter","0", FCVAR_ARCHIVE );
	sensitivity				= gEngfuncs.pfnRegisterVariable ( "sensitivity","3", FCVAR_ARCHIVE );

	in_joystick				= gEngfuncs.pfnRegisterVariable ( "joystick","0", FCVAR_ARCHIVE );
	joy_name				= gEngfuncs.pfnRegisterVariable ( "joyname", "joystick", 0 );
	joy_advanced			= gEngfuncs.pfnRegisterVariable ( "joyadvanced", "0", 0 );
	joy_advaxisx			= gEngfuncs.pfnRegisterVariable ( "joyadvaxisx", "0", 0 );
	joy_advaxisy			= gEngfuncs.pfnRegisterVariable ( "joyadvaxisy", "0", 0 );
	joy_advaxisz			= gEngfuncs.pfnRegisterVariable ( "joyadvaxisz", "0", 0 );
	joy_advaxisr			= gEngfuncs.pfnRegisterVariable ( "joyadvaxisr", "0", 0 );
	joy_advaxisu			= gEngfuncs.pfnRegisterVariable ( "joyadvaxisu", "0", 0 );
	joy_advaxisv			= gEngfuncs.pfnRegisterVariable ( "joyadvaxisv", "0", 0 );
	joy_forwardthreshold	= gEngfuncs.pfnRegisterVariable ( "joyforwardthreshold", "0.15", 0 );
	joy_sidethreshold		= gEngfuncs.pfnRegisterVariable ( "joysidethreshold", "0.15", 0 );
	joy_pitchthreshold		= gEngfuncs.pfnRegisterVariable ( "joypitchthreshold", "0.15", 0 );
	joy_yawthreshold		= gEngfuncs.pfnRegisterVariable ( "joyyawthreshold", "0.15", 0 );
	joy_forwardsensitivity	= gEngfuncs.pfnRegisterVariable ( "joyforwardsensitivity", "-1.0", 0 );
	joy_sidesensitivity		= gEngfuncs.pfnRegisterVariable ( "joysidesensitivity", "-1.0", 0 );
	joy_pitchsensitivity	= gEngfuncs.pfnRegisterVariable ( "joypitchsensitivity", "1.0", 0 );
	joy_yawsensitivity		= gEngfuncs.pfnRegisterVariable ( "joyyawsensitivity", "-1.0", 0 );
	joy_wwhack1				= gEngfuncs.pfnRegisterVariable ( "joywwhack1", "0.0", 0 );
	joy_wwhack2				= gEngfuncs.pfnRegisterVariable ( "joywwhack2", "0.0", 0 );

	m_customaccel			= gEngfuncs.pfnRegisterVariable ( "m_customaccel", "0", FCVAR_ARCHIVE );
	m_customaccel_scale		= gEngfuncs.pfnRegisterVariable ( "m_customaccel_scale", "0.04", FCVAR_ARCHIVE );
	m_customaccel_max		= gEngfuncs.pfnRegisterVariable ( "m_customaccel_max", "0", FCVAR_ARCHIVE );
	m_customaccel_exponent	= gEngfuncs.pfnRegisterVariable ( "m_customaccel_exponent", "1", FCVAR_ARCHIVE );

	gEngfuncs.pfnAddCommand ("force_centerview", Force_CenterView_f);
	gEngfuncs.pfnAddCommand ("joyadvancedupdate", Joy_AdvancedUpdate_f);

	IN_StartupMouse ();
	IN_StartupJoystick ();
}
