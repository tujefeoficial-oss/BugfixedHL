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

		float rel_x = (float)(dx - prev_dx);
		float rel_y = (float)(dy - prev_dy);
		prev_dx = dx;
		prev_dy = dy;

		if (abs(dx - prev_dx) > 4000 || abs(dy - prev_dy) > 4000)
			return;

		mouse_x = rel_x + mx_accum;
		mouse_y = rel_y + my_accum;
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
