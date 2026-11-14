// HZM low mist (2026-11-13, user-approved for the converted Dying Breath creek): a height mist lying in one world box
// (a level's worldspawn key hzm_mist, written by the converter from the original's own mist placement), integrated along
// each view ray from the eye to the opaque surface behind the pixel (tr_hzm_mist.c RB_HZMMist), blended straight onto the HDR scene. Per pixel and
// continuous along the ray, so a wall, a bank, a pier or a trunk standing in it never shows a hard line, nothing pops
// or sorts, and no card is ever seen edge-on. Interiors stay clear: a sample with anything solid above it (the
// top-down height map, r = sharp max height) takes no mist, so the church, the cellars, the houses and the space
// under the bridge are left alone. Dense near the creek bed, thinning to nothing at the top: seen from the ridge a
// pale layer lies in the creek and the fires stand clear above it.
//
// NOTE: no double quotes anywhere in this file - stringify emits it as a C string literal.

uniform sampler2D u_TextureMap;     // the scene-depth snapshot (the blit source)
uniform sampler2D u_HzmOccMap;      // top-down height map (r: sharp max height)
uniform vec3      u_ViewOrigin;
uniform vec4      u_HzmCont0;       // forward xyz, tan half fov x
uniform vec4      u_HzmCont1;       // right xyz, tan half fov y
uniform vec4      u_HzmCont2;       // up xyz, far cap for a sky pixel
uniform vec4      u_HzmCont3;       // proj[10], proj[14], unused, unused
uniform vec4      u_HzmFx0;         // box x0, y0, x1, y1
uniform vec4      u_HzmFx1;         // z of the dense core, z of the top, density per unit at the core, soft edge width
uniform vec4      u_HzmFx2;         // mist rgb, debug (1 = show the mist fraction)
uniform vec4      u_HzmWetOcc;      // height map world->uv
uniform vec4      u_HzmWetOccZ;     // its zmin, zrange (0 = no map)

varying vec2      var_TexCoords;

float HzmDensity(vec3 p)
{
	// horizontal: full inside the box, falling off over the soft edge width outside it
	vec2  d  = max(max(u_HzmFx0.xy - p.xy, p.xy - u_HzmFx0.zw), vec2(0.0));
	float h  = 1.0 - smoothstep(0.0, u_HzmFx1.w, length(d));
	// vertical: full at and below the core, gone at the top, eased so the top of the layer has no edge
	float v  = clamp((u_HzmFx1.y - p.z) / max(1.0, u_HzmFx1.y - u_HzmFx1.x), 0.0, 1.0);
	v = v * v * (3.0 - 2.0 * v);
	float rho = u_HzmFx1.z * h * v;
	// sheltered: something solid stands above this point (a roof, a floor, the bridge deck)
	if (u_HzmWetOccZ.y > 0.0 && rho > 0.0)
	{
		float top = u_HzmWetOccZ.x + texture2D(u_HzmOccMap, (p.xy - u_HzmWetOcc.xy) * u_HzmWetOcc.zw).r * u_HzmWetOccZ.y;
		rho *= 1.0 - smoothstep(p.z + 8.0, p.z + 40.0, top);
	}
	return rho;
}

void main()
{
	float zs  = texture2D(u_TextureMap, var_TexCoords).r;
	vec2  ndc = var_TexCoords * 2.0 - vec2(1.0);
	vec3  dir = u_HzmCont0.xyz + u_HzmCont1.xyz * ndc.x * u_HzmCont0.w + u_HzmCont2.xyz * ndc.y * u_HzmCont1.w;
	// planar depth -> distance along this pixel's ray (dir has unit forward component)
	float dn  = (zs > 0.9999999) ? u_HzmCont2.w : u_HzmCont3.y / min(u_HzmCont3.x + (2.0 * zs - 1.0), -0.000001);
	dn = min(dn, u_HzmCont2.w);

	// clip the ray to the box grown by its soft edge, and to below the top of the layer
	vec3  o   = u_ViewOrigin;
	float t0  = 0.0;
	float t1  = dn;
	vec3  lo  = vec3(u_HzmFx0.xy - vec2(u_HzmFx1.w), -1.0e6);
	vec3  hi  = vec3(u_HzmFx0.zw + vec2(u_HzmFx1.w), u_HzmFx1.y);
	for (int a = 0; a < 3; a++)
	{
		float da = dir[a];
		if (abs(da) < 0.000001)
		{
			if (o[a] < lo[a] || o[a] > hi[a])
			{
				t1 = -1.0;
			}
		}
		else
		{
			float ta = (lo[a] - o[a]) / da;
			float tb = (hi[a] - o[a]) / da;
			t0 = max(t0, min(ta, tb));
			t1 = min(t1, max(ta, tb));
		}
	}
	if (t1 <= t0)
	{
		discard;
	}

	// march the clipped span; an interleaved-gradient offset per pixel hides the steps (no banding)
	const int N = 16;
	float jit = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
	float dt  = (t1 - t0) / float(N);
	float len = length(dir);
	float tau = 0.0;
	for (int i = 0; i < N; i++)
	{
		vec3 p = o + dir * (t0 + (float(i) + jit) * dt);
		tau += HzmDensity(p);
	}
	tau *= dt * len;
	float f = 1.0 - exp(-tau);
	if (u_HzmFx2.w > 0.5)
	{
		gl_FragColor = vec4(f, f, f, 1.0);
		return;
	}
	if (f < 0.002)
	{
		discard;
	}
	// blended over the HDR scene (src alpha, 1 - src alpha): what the mist does not cover keeps its value
	gl_FragColor = vec4(u_HzmFx2.rgb, f);
}
