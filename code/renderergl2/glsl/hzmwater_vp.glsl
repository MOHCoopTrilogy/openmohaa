// HZM water pass (r_hzmWater, tr_hzm_water.c; docs/proposals/water_wetness_2026-09-27 plan W3).
// Draws over an allowlisted water surface AFTER its retail stages, from the same tess and with the same deform - the
// fogpass_vp.glsl recipe: DeformPosition below is fogpass_vp's, fed by the same ComputeDeformValues(), so a GPU-deformed
// wave lands where the retail stages put it (a CPU deform arrives already applied, with u_DeformGen 0). The pass
// depth-tests LEQUAL against the surface it sits on, exactly as the fog pass does.
attribute vec3  attr_Position;
attribute vec3  attr_Normal;
attribute vec4  attr_TexCoord0;
attribute vec4  attr_TexCoord1;

#if defined(USE_DEFORM_VERTEXES)
uniform int     u_DeformGen;
uniform float   u_DeformParams[5];
uniform float   u_Time;
#endif

uniform mat4    u_ModelViewProjectionMatrix;
uniform mat4    u_ModelMatrix;
uniform vec4    u_HzmWater;      // y: the pass clock (seconds, wrapped at 1000)
uniform vec4    u_HzmFx1;        // w: [omahawater] the swell: > 0 = displace this batch by it (the height scale), < 0 = on but not this batch
uniform vec4    u_HzmFx2;        // x: 1 = the beach, y: the still-water edge, z: the bed slope
uniform vec4    u_HzmFar0;       // x: 1 = this draw is the far plane

varying vec3    var_Position;
varying vec2    var_LightTex;
varying vec2    var_St;          // the RAW texcoord (before any tcMod), for the shoreline alpha ramp
varying float   var_NormalUp;    // [omahawater] the same normal's direction alone (the Omaha sea mesh keeps its wave amplitude in the normal's length)
varying float   var_NormalZ;     // the BSP face's own (wound) normal: a cull-none underside reads < 0

#if defined(USE_DEFORM_VERTEXES)
vec3 DeformPosition(const vec3 pos, const vec3 normal, const vec2 st)
{
	if (u_DeformGen == 0)
	{
		return pos;
	}

	float base =      u_DeformParams[0];
	float amplitude = u_DeformParams[1];
	float phase =     u_DeformParams[2];
	float frequency = u_DeformParams[3];
	float spread =    u_DeformParams[4];

	if (u_DeformGen == DGEN_BULGE)
	{
		phase *= st.x;
	}
	else // if (u_DeformGen <= DGEN_WAVE_INVERSE_SAWTOOTH)
	{
		phase += dot(pos.xyz, vec3(spread));
	}

	float value = phase + (u_Time * frequency);
	float func;

	if (u_DeformGen == DGEN_WAVE_SIN)
	{
		func = sin(value * 2.0 * M_PI);
	}
	else if (u_DeformGen == DGEN_WAVE_SQUARE)
	{
		func = sign(0.5 - fract(value));
	}
	else if (u_DeformGen == DGEN_WAVE_TRIANGLE)
	{
		func = abs(fract(value + 0.75) - 0.5) * 4.0 - 1.0;
	}
	else if (u_DeformGen == DGEN_WAVE_SAWTOOTH)
	{
		func = fract(value);
	}
	else if (u_DeformGen == DGEN_WAVE_INVERSE_SAWTOOTH)
	{
		func = (1.0 - fract(value));
	}
	else // if (u_DeformGen == DGEN_BULGE)
	{
		func = sin(value);
	}

	return pos + normal * (base + func * amplitude);
}
#endif

// [omahawater 2026-12-22] THE OMAHA SWELL AS REAL HEIGHT. qcommon/hzm_swell.h is the definition (C: the renderer and the
// client game's ride); this is the same function, and hzmwater_fp's HzmSurfTrain rides the same crests. Keep the three in
// step by hand - a change to one is a change to all three.
float HzmSwStep(float a, float b, float x)
{
	float t = clamp((x - a) / (b - a), 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}
float HzmSwTrain(float x, float sd, float tau, float T, float amp, float seed, float t, float env, float per)
{
	float dd  = max(sd, 0.0) + 30.0;
	float h   = dd * u_HzmFx2.z;
	float ph  = (t + tau) / T + seed;
	float n   = floor(ph + 0.5);
	float p   = ph - floor(ph);
	float nn  = n - per * floor(n / per);
	float rnd = fract(nn * (31.0 / 80.0) + seed * 0.377 + 0.25);
	vec3  cph = 6.2831853 * fract(vec3(nn * (13.0 / 80.0) + seed * 0.7, nn * (27.0 / 80.0) + 0.3, nn * (51.0 / 80.0) + 0.6));
	vec3  oph = 6.2831853 * fract(vec3(nn * (33.0 / 80.0) + 0.1, nn * (19.0 / 80.0) + seed * 0.7 + 0.15, nn * (37.0 / 80.0) + 0.45));
	float crv = 1.0 + 0.22 * sin(x / 97.0 + cph.x) + 0.17 * sin(x / 57.0 + cph.y) + 0.10 * sin(x / 33.0 + cph.z) + 0.18 * sin(x / 211.0 + oph.x);     // HzmSwell_Crv: the height along the crest
	float off = 6.25 / T * (0.034 * sin(x / 83.0 + oph.y) + 0.018 * sin(x / 41.0 + oph.z));     // HzmSwell_Off: the crest is no ruled line
	float g   = pow(60.0 / max(h, 3.0), 0.25);
	float Hs  = amp * (0.55 + 0.9 * rnd) * env * g * crv;
	float Hb  = 0.78 * h + 1.0;
	float r   = Hs / Hb;
	float brk = HzmSwStep(0.86, 1.50, r);
	float H   = mix(Hs, (0.55 * h + 1.0) * (0.3 + 0.7 * crv), brk);
	float stp = clamp(r, 0.0, 1.1);
	// HzmSwell_Shape: a steep front, a long round back
	float s   = (p > 0.5) ? p - 1.0 : p;
	s += off * (1.0 - 4.0 * s * s);
	float A   = (s < 0.0) ? 1.0 + 6.5 * stp : 1.0 + 2.0 * stp;
	float X   = min(2.0 * abs(s), 1.0);
	X = X * A / (1.0 + (A - 1.0) * X);
	float f0  = 0.5 + 0.5 * cos(3.14159265 * X);
	float Hsm = amp * env * g;
	float Hm  = mix(Hsm, 0.55 * h + 1.0, HzmSwStep(0.92, 1.12, Hsm / Hb));
	return H * f0 - 0.35 * Hm;
}
float HzmSwEta(vec2 w, float t)
{
	float sd  = u_HzmFx2.y - w.y;
	float far = HzmSwStep(2000.0, 3600.0, sd);
	float hh  = 0.0;
	if (sd <= -32.0)
	{
		return 0.0;
	}
	if (far > 0.0)
	{
		// the open sea's long swell (HzmSwell_Open)
		float u = w.x + w.y + 7672.0;
		float g = 0.72 + 0.28 * exp(-max(sd - 1810.0, 0.0) / 1200.0);
		hh = far * g * (12.293 * sin(6.2831853 * (0.16 * t - u / 3396.0)) + 5.131 * sin(6.2831853 * (0.25 * t - u / 1390.0)) + 4.928 * sin(6.2831853 * (0.24 * t - u / 1500.0)));
		if (far >= 1.0)
		{
			return hh;
		}
	}
	float tau = 2.0 * sqrt((max(sd, 0.0) + 30.0) / (386.0 * u_HzmFx2.z))
	          + w.x * 0.00025 + 0.9 * sin(w.x / 1300.0) + 0.5 * sin(w.x / 570.0) + 0.36 * sin(w.x / 431.0 + 1.3) + 0.24 * sin(w.x / 233.0 + 4.1) + 0.15 * sin(w.x / 127.0 + 2.2) + 0.07 * sin(w.x / 61.0 + 0.7);
	float e1  = 1.0 + 0.09 * sin(w.x / 489.7 + 0.0816814 * t);
	float e2  = 1.0 + 0.09 * sin(w.x / 367.0 - 0.0565487 * t + 2.0);
	float tr  = HzmSwTrain(w.x, sd, tau, 6.25, 21.0, 0.0, t, e1, 160.0) + HzmSwTrain(w.x, sd, tau, 12.5, 9.0, 0.0, t, e2, 80.0)
	          + HzmSwTrain(w.x, sd, tau, 6.25, 6.0, 0.5, t, 0.5 * (e1 + e2), 160.0);
	return hh + tr * (1.0 - far) * HzmSwStep(-32.0, 40.0, sd);
}

void main()
{
	vec3 position = attr_Position;

#if defined(USE_DEFORM_VERTEXES)
	position = DeformPosition(position, attr_Normal, attr_TexCoord0.st);
#endif

	if (u_HzmFx2.x > 0.5 && u_HzmFx1.w > 0.0 && u_HzmFar0.x < 0.5)
	{
		// straight up: the beach's water entities are turned about z only, so model z is world z
		// (the sheet keeps its own ramp; the sea mesh is flat at its model z 0, and its shader's deformVertexes - already in
		// attr_Position - are replaced by the same three waves in HzmSwEta: u_HzmFx1.w carries + 100 for it)
		vec3  wp = (u_ModelMatrix * vec4(position, 1.0)).xyz;
		float kS = u_HzmFx1.w;
		float z0 = position.z;
		if (kS > 50.0)
		{
			kS -= 100.0;
			z0  = (wp.y > u_HzmFar0.y) ? -400.0 : 0.0;     // these rows of the mesh are the apron's (tr_hzm_water.c)
		}
		position.z = z0 + kS * HzmSwEta(wp.xy, u_HzmWater.y);
	}

	gl_Position  = u_ModelViewProjectionMatrix * vec4(position, 1.0);
	var_Position = (u_ModelMatrix * vec4(position, 1.0)).xyz;
	var_LightTex = attr_TexCoord1.xy;
	var_St       = attr_TexCoord0.xy;
	// [omahawater] var_NormalUp: its direction only. The Omaha sea mesh carries its wave amplitude in the LENGTH of its
	// normals (0.001 .. 0.99, docs/tools/gen_coop_sea.py), so the raw z failed the fragment shader's 'horizontal face'
	// test on nearly the whole mesh and the pass never drew on Omaha's open sea. The reworked Omaha water tests the
	// direction; everything else (and r_hzmWaterOmaha 0) keeps the raw z, so nothing shipped changes
	vec3 nrmW = (u_ModelMatrix * vec4(attr_Normal, 0.0)).xyz;
	var_NormalZ  = nrmW.z;
	var_NormalUp = nrmW.z / max(length(nrmW), 0.00001);
}
