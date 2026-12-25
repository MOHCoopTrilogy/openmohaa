// HZM water extras (2026-11-13, user-approved item 6): CAUSTICS - the light a moving water surface throws onto what lies
// just below it (bed, hull, quay foot) and up onto the walls and hulls standing in it. A screen pass over the opaque scene
// (tr_hzm_water.c RB_HZMWaterCaustics), run between the contact-foam depth snapshot and the colour snapshot, so the soft
// shore edge shows the lit bed. Blend dst * (1 + c): it only scales light already there, so shadow stays shadow.
// Where: the water-proximity mask (R: on / near COLD water, G: that water's height), a band from 110 u under the
// waterline to 80 u over it; above it only on surfaces that face the water. Never Omaha (the pass is not run there).
//
// NOTE: no double quotes anywhere in this file - stringify emits it as a C string literal.

uniform sampler2D u_TextureMap;     // the scene-depth snapshot
uniform sampler2D u_HzmWaterMask;   // water-proximity mask
uniform sampler2D u_HzmOccMap;      // rain-occlusion map (r: sharp top-down max height)
uniform vec3      u_ViewOrigin;
uniform vec4      u_HzmCont0;       // forward xyz, tan half fov x
uniform vec4      u_HzmCont1;       // right xyz, tan half fov y
uniform vec4      u_HzmCont2;       // up xyz
uniform vec4      u_HzmCont3;       // proj[10], proj[14], 1/viewport w, 1/viewport h
uniform vec4      u_HzmFx0;         // debug view, 1 = Omaha beach under water, strength (x the master fade), time
uniform vec4      u_HzmFx1;         // mask world->uv (x0, y0, 1/w, 1/h)
uniform vec4      u_HzmFx2;         // mask zmin, zrange, sun share 0..1, share left under a roof / without sun
uniform vec4      u_HzmWetOcc;      // occlusion map world->uv
uniform vec4      u_HzmWetOccZ;     // its zmin, zrange (0 = no map)

varying vec2      var_TexCoords;

// F2 - F1 of an animated jittered grid: 0 along the cell borders, which is where a caustic network is bright
float HzmCell(vec2 p, float t, float seed)
{
	vec2  id = floor(p);
	vec2  f  = p - id;
	float d1 = 8.0;
	float d2 = 8.0;
	for (int j = -1; j <= 1; j++)
	{
		for (int i = -1; i <= 1; i++)
		{
			vec2  o  = vec2(float(i), float(j));
			vec2  q  = id + o;
			float h1 = fract(sin(dot(q, vec2(127.1, 311.7)) + seed) * 43758.5453);
			float h2 = fract(sin(dot(q, vec2(269.5, 183.3)) + seed) * 43758.5453);
			vec2  pt = o + vec2(0.5) + 0.36 * vec2(sin(t * (0.55 + 0.5 * h1) + 6.2831853 * h1), cos(t * (0.45 + 0.6 * h2) + 6.2831853 * h2)) - f;
			float d  = dot(pt, pt);
			if (d < d1)
			{
				d2 = d1;
				d1 = d;
			}
			else if (d < d2)
			{
				d2 = d;
			}
		}
	}
	return sqrt(d2) - sqrt(d1);
}

float HzmCaustic(vec2 p, float t)
{
	float a  = HzmCell(p / 31.0, t, 0.0);
	float b  = HzmCell(p / 19.0 + vec2(0.37, 0.71), t * 1.3, 17.0);
	float ca = 1.0 - smoothstep(0.0, 0.10, a);
	float cb = 1.0 - smoothstep(0.0, 0.12, b);
	return ca * 0.55 + cb * 0.35 + ca * cb * 0.9;
}

// [omahawater 2026-12-21, coordinator: 'a net of thin straight cracks (cracked glass)'] THE BEACH has its own pattern. The
// cell borders above are straight segments; here the plane is bent first (two slow sine swells each way, so every line
// is a curve and keeps changing its bend), the lines are soft-shouldered glows instead of thin strokes, their width and
// their brightness wander from place to place, and the whole net drifts shoreward with the water. Other maps keep
// HzmCaustic as it shipped.
float HzmCausticBeach(vec2 p, float t)
{
	vec2  w  = p + vec2(2.2, 3.4) * t;     // drift, u/s
	vec2  q  = w + 11.0 * vec2(sin(w.y / 37.0 + 0.31 * t) + 0.6 * sin(w.y / 17.0 - 0.23 * t + 1.3) + 0.5 * sin((w.x + w.y) / 53.0 + 0.17 * t),
	                           sin(w.x / 41.0 - 0.27 * t + 0.7) + 0.6 * sin(w.x / 19.0 + 0.21 * t + 2.1) + 0.5 * sin((w.x - w.y) / 47.0 - 0.19 * t));
	float a  = HzmCell(q / 40.0, t * 0.55, 0.0);
	float b  = HzmCell((q + 9.0 * vec2(a, -a)) / 25.0 + vec2(0.37, 0.71), t * 0.70, 17.0);     // the fine net is pulled about by the coarse one
	// width and brightness wander (slow, large): nowhere two neighbouring lines alike
	float wd = 0.5 + 0.5 * sin(w.x / 71.0 + 0.13 * t) * sin(w.y / 59.0 - 0.11 * t + 1.9);
	float br = 0.5 + 0.5 * sin(w.x / 113.0 - 0.09 * t + 0.8) * sin(w.y / 89.0 + 0.07 * t);
	float wa = mix(0.10, 0.26, wd);
	float wb = mix(0.12, 0.30, 1.0 - wd);
	float ca = exp(-a * a / (wa * wa));
	float cb = exp(-b * b / (wb * wb));
	return (ca * 0.50 + cb * 0.30 + ca * cb * 0.85) * mix(0.45, 1.25, br);
}

void main()
{
	float zs  = texelFetch(u_TextureMap, ivec2(gl_FragCoord.xy), 0).r;
	float dn  = u_HzmCont3.y / (u_HzmCont3.x + (2.0 * zs - 1.0));
	vec2  ndc = gl_FragCoord.xy * u_HzmCont3.zw * 2.0 - vec2(1.0);
	vec3  W   = u_ViewOrigin + (u_HzmCont0.xyz + u_HzmCont1.xyz * ndc.x * u_HzmCont0.w + u_HzmCont2.xyz * ndc.y * u_HzmCont1.w) * dn;
	// the surface orientation from the depth itself; taken before any branch (derivatives need the whole quad)
	vec3  dx  = dFdx(W);
	vec3  dy  = dFdy(W);
	vec3  N   = cross(dx, dy);
	float nl  = length(N);
	float edge = max(length(dx), length(dy));

	if (zs > 0.9999 || dn < 40.0 || dn > 2600.0)
	{
		discard;
	}
	// [omahawater] Omaha's beach has no water mask (its sheet is not a world surface): the water height there is the sloped
	// sheet itself, u_HzmFx1 = (seam y, seam z, slope, land-edge z)
	bool  bch = u_HzmFx0.y > 0.5;
	vec4  m  = bch ? vec4(1.0) : texture2D(u_HzmWaterMask, (W.xy - u_HzmFx1.xy) * u_HzmFx1.zw);
	if (m.r < 0.02)
	{
		discard;
	}
	float wz = bch ? clamp(u_HzmFx1.y + (W.y - u_HzmFx1.x) * u_HzmFx1.z, u_HzmFx1.y, u_HzmFx1.w) : u_HzmFx2.x + m.g * u_HzmFx2.y;
	float dz = W.z - wz;
	if (dz < -110.0 || dz > 80.0)
	{
		discard;
	}
	vec3  Nn = N / max(nl, 0.000001);
	if (dot(Nn, u_ViewOrigin - W) < 0.0)
	{
		Nn = -Nn;
	}
	// a wall / hull side (not a floor, not a depth discontinuity) that faces the water: the mask rises in front of it
	float wall = (nl > 0.000001 && edge < 40.0) ? 1.0 - smoothstep(0.35, 0.75, abs(Nn.z)) : 0.0;
	vec2  nh = Nn.xy / max(length(Nn.xy), 0.0001);
	float mf = bch ? 0.0 : texture2D(u_HzmWaterMask, (W.xy + nh * 32.0 - u_HzmFx1.xy) * u_HzmFx1.zw).r;
	float mb = bch ? 1.0 : texture2D(u_HzmWaterMask, (W.xy - nh * 32.0 - u_HzmFx1.xy) * u_HzmFx1.zw).r;
	float facing = smoothstep(-0.10, 0.02, mf - mb);     // the beach: nothing above the waterline is lit

	// light: the sun's share under an open sky over the water in front, a little lamp / sky light under a roof
	float shel = 0.0;
	if (u_HzmWetOccZ.y > 0.0)
	{
		float hs = texture2D(u_HzmOccMap, (W.xy + nh * 40.0 * wall - u_HzmWetOcc.xy) * u_HzmWetOcc.zw).r * u_HzmWetOccZ.y + u_HzmWetOccZ.x;
		shel = smoothstep(wz + 24.0, wz + 72.0, hs);
	}
	float light = mix(1.0, u_HzmFx2.w, shel) * mix(u_HzmFx2.w, 1.0, u_HzmFx2.z);
	float t = u_HzmFx0.w;
	float c = 0.0;
	if (dz < 0.0)
	{
		// below the waterline: strongest just under the surface, gone by 110 u; nothing on faces turned down
		float kb = exp(dz / 50.0) * smoothstep(-110.0, -80.0, dz) * smoothstep(0.5, 4.0, -dz) * smoothstep(-0.6, -0.2, Nn.z);
		vec2  p  = W.xy + vec2(0.6, -0.4) * W.z * wall;
		c = (bch ? HzmCausticBeach(p, t) : HzmCaustic(p, t)) * kb;
	}
	else
	{
		// above it: light thrown up off the moving surface, stretched along the wall, fading over ~45 u
		float ka = exp(-dz / 45.0) * wall * facing * smoothstep(0.0, 3.0, dz);
		vec2  p  = vec2(dot(W.xy, vec2(-nh.y, nh.x)), W.z * 2.2);
		c = HzmCaustic(p, t * 1.2) * ka;
	}
	c *= m.r * light * (1.0 - smoothstep(1200.0, 2400.0, dn));
	if (u_HzmFx0.x > 0.5)
	{
		// r_hzmWaterFxDbg 64: the factors - red the raw pattern, green the height falloff, blue light x mask
		vec2  pd = vec2(dot(W.xy, vec2(-nh.y, nh.x)), W.z * 2.2);
		gl_FragColor = vec4(HzmCaustic(pd, t * 1.2) * 0.5, exp(-dz / 45.0) * smoothstep(0.0, 3.0, dz) * 0.5, light * m.r * 0.5, 0.0);
		return;
	}
	// [omahawater] u_HzmFx0.y: the beach seen from under its water - an overcast sky and thick murk, so the pattern is
	// drawn stronger there or it is not seen at all
	gl_FragColor = vec4(vec3(c * u_HzmFx0.z * ((u_HzmFx0.y > 0.5) ? 1.5 : 1.0)), 0.0);
}
