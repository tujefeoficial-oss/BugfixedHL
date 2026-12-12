void IN_MouseMove ( float frametime, usercmd_t *cmd)
{
	int dx = 0, dy = 0;
	vec3_t viewangles;

	gEngfuncs.GetViewAngles( (float *)viewangles );
	V_StopPitchDrift ();

	if ( !iMouseInUse && !g_iVisibleMouse && !gHUD.m_iIntermission && CheckIsMouseInGame() )
	{
		gEngfuncs.GetMousePosition( &dx, &dy );

		mouse_x = (float)dx + mx_accum;
		mouse_y = (float)dy + my_accum;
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
	}

	gEngfuncs.SetViewAngles( (float *)viewangles );
	mouse_x = 0.0f;
	mouse_y = 0.0f;
}
