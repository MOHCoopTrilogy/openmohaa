uniform sampler2D u_DiffuseMap;

// HZM gl2 re-port (bug-gl2-nextbundle2): second texture bundle (MOHAA
// 'nextbundle' single-pass multitexture). u_LightMap is the fixed TMU 1
// sampler the C side already binds bundle[1] to; u_Texture1Env selects the
// gl1 texEnv combine (0 = off, 1 = GL_MODULATE, 2 = GL_ADD).
uniform sampler2D u_LightMap;
uniform int       u_Texture1Env;

uniform int       u_AlphaTest;

varying vec2      var_DiffuseTex;
varying vec2      var_Tex2;

varying vec4      var_Color;

// HZM smoke&fire fire mask (tr_postprocess.c, r_hzmFireMask): while the sprite list draws, the scene FBO also writes an R8
// COLOR1 from out_Mask. u_HzmParams.x = 1 on a qer_hzmFireMask stage, 0 on any other sprite (the CPU sets it only then;
// out_Mask is not a draw buffer at any other time). Bound to location 1 in tr_glsl.c.
uniform vec4      u_HzmParams;
#if __VERSION__ >= 130 && !defined(GL_ES)
out vec4 out_Mask;
#endif

#if defined(USE_HZM_REFLECT)
// HZM real reflections (tr_hzm_reflect.c). The stage's fixed `tcGen environment` picture is replaced by what is really
// there: the surface's cubemap probe along the mirror direction (parallax-corrected, the lightall_fp recipe), and on
// the pane the planar view was rendered for, that view at this fragment's own screen position.
//   u_HzmRefl0 = (strength head-on, extra strength at a grazing angle, cube lod, planar mix 0..1)
//   u_HzmRefl1 = the planar view's plane (normal, dist)
//   u_HzmRefl2 = (1/viewport w, 1/viewport h, distance the planar picture starts to fade, 1/fade length)
//   u_HzmRefl3 = (probe brightness, 1 = debug: the opposite cube lookup, 0, 0)
uniform samplerCube u_CubeMap;
uniform vec4      u_CubeMapInfo;
uniform sampler2D u_HzmPlanarMap;
uniform vec4      u_HzmRefl0;
uniform vec4      u_HzmRefl1;
uniform vec4      u_HzmRefl2;
uniform vec4      u_HzmRefl3;
varying vec3      var_HzmViewDir;
varying vec3      var_HzmNormal;
varying vec3      var_HzmPos;

// ROOMS BEHIND THE GLASS (r_hzmReflectRooms). A pane with nothing real behind it gets a room that exists only in this
// shader: the view ray is run from the glass into a box (side walls, floor, ceiling, back wall) and the surface it hits is
// shaded here - no texture, no geometry. The pane is found from the window texture's own coordinates (one repeat of the
// texture = one pane; screen-space derivatives give its size and its up axis in the world), so the box is centred on
// each pane, and a hash of the pane's world position picks the wallpaper, the room size, the furniture, the curtains and
// whether the lamp is on. u_HzmRefl4 = (1 = on, share of lit rooms, lamp gain, daylight gain).
uniform vec4      u_HzmRefl4;
varying vec2      var_HzmSt;

float HzmHash(vec3 p)
{
	p  = fract(p * vec3(0.1031, 0.1030, 0.0973));
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

// rgb = what is seen through the glass; a < 0.5 = no room here (the pane is too small, too large or degenerate)
vec4 HzmRoom(vec3 N, vec3 E, vec3 day)
{
	vec3  dPx = dFdx(var_HzmPos), dPy = dFdy(var_HzmPos);
	vec2  dSx = dFdx(var_HzmSt),  dSy = dFdy(var_HzmSt);
	float det = dSx.x * dSy.y - dSx.y * dSy.x;
	if (abs(det) < 1e-12)
	{
		return vec4(0.0);
	}
	vec3  A = (dPx * dSy.y - dPy * dSx.y) / det;      // world units along one repeat of s
	vec3  B = (dPy * dSx.x - dPx * dSy.x) / det;      // ... of t
	vec2  p = fract(var_HzmSt);
	if (abs(A.z) > abs(B.z))
	{
		vec3 sw = A; A = B; B = sw;
		p = p.yx;
	}
	if (B.z < 0.0)
	{
		B = -B;
		p.y = 1.0 - p.y;
	}
	float w = length(A), h = length(B);
	if (w < 20.0 || h < 20.0 || w > 320.0 || h > 320.0)
	{
		return vec4(0.0);
	}
	vec3  Ah = A / w, Bh = B / h;
	vec3  centre = var_HzmPos - A * (p.x - 0.5) - B * (p.y - 0.5);
	vec3  cell = floor(centre / 24.0 + 0.5);
	float h1 = HzmHash(cell), h2 = HzmHash(cell + 17.0), h3 = HzmHash(cell + 41.0), h4 = HzmHash(cell + 73.0);

	float dayL = dot(day, vec3(0.299, 0.587, 0.114));
	bool  lit  = h4 < u_HzmRefl4.y * smoothstep(0.30, 0.06, dayL);

	// curtains hang in the plane of the glass: a drawn pair at the sides, sometimes closed
	vec2  q = vec2((p.x - 0.5) * w, (p.y - 0.5) * h);
	float open = (h2 < 0.10) ? 0.0 : ((h2 < 0.55) ? 0.5 * w - (9.0 + 12.0 * h3) : 1e6);
	if (abs(q.x) > open)
	{
		// soft, uneven folds: two incommensurate waves, a little wider toward the hem
		float fx   = q.x * (0.42 + 0.0009 * (q.y + 0.5 * h)) + 1.7 * sin(q.y * 0.017 + h1 * 6.0);
		float fold = 0.80 + 0.13 * sin(fx) + 0.07 * sin(fx * 2.3 + h3 * 4.0);
		vec3  cloth = mix(vec3(0.46, 0.40, 0.31), vec3(0.34, 0.20, 0.17), h3) * fold;
		vec3  back  = lit ? vec3(1.0, 0.74, 0.44) * 0.30 * u_HzmRefl4.z : vec3(0.0);
		return vec4(cloth * (day * 0.55 * u_HzmRefl4.w + 0.012) + cloth * back, 1.0);
	}

	// the box, in world units, origin at the pane centre: x along the wall, y up, z into the building
	float hx = 0.5 * w + 34.0 + 70.0 * h1;
	float y0 = -0.5 * h - 34.0, y1 = 0.5 * h + 22.0 + 20.0 * h3;
	float dz = 130.0 + 110.0 * h2;
	vec3  o  = vec3(q, 0.0);
	vec3  d  = vec3(dot(-E, Ah), dot(-E, Bh), max(dot(E, N), 0.02));
	float tx = ((d.x > 0.0 ? hx : -hx) - o.x) / (abs(d.x) > 1e-5 ? d.x : 1e-5);
	float ty = ((d.y > 0.0 ? y1 : y0) - o.y) / (abs(d.y) > 1e-5 ? d.y : 1e-5);
	float tz = dz / d.z;
	float t  = min(tz, min(tx, ty));
	vec3  hit = o + d * t;

	vec3  paper = mix(mix(vec3(0.50, 0.46, 0.36), vec3(0.40, 0.45, 0.42), h1), vec3(0.52, 0.40, 0.33), h3 * h3);
	vec3  alb;
	vec3  nrm;
	if (t == ty)
	{
		if (d.y > 0.0)
		{
			alb = vec3(0.58, 0.56, 0.50);                        // ceiling
			nrm = vec3(0.0, -1.0, 0.0);
		}
		else
		{
			float plank = smoothstep(0.0, 0.08, abs(fract(hit.x / 7.0) - 0.5) * 2.0 - 0.02);
			alb = vec3(0.26, 0.18, 0.11) * (0.72 + 0.28 * plank) * (0.9 + 0.2 * HzmHash(vec3(floor(hit.x / 7.0), cell.xy)));
			nrm = vec3(0.0, 1.0, 0.0);
		}
	}
	else
	{
		// a wall: skirting board, dado rail, paper with a faint stripe; the back wall also carries a door or a cupboard
		float u   = (t == tz) ? hit.x : hit.z;
		float yf  = hit.y - y0;                                   // height above the floor
		alb = paper * (0.93 + 0.07 * step(0.5, fract(u / 9.0)));
		if (yf < 30.0)
		{
			alb = paper * 0.55;
		}
		if (yf < 5.0 || abs(yf - 31.0) < 1.2)
		{
			alb = vec3(0.20, 0.14, 0.09);
		}
		nrm = (t == tz) ? vec3(0.0, 0.0, -1.0) : vec3(-sign(d.x), 0.0, 0.0);
		if (t == tz)
		{
			float dxc = (h1 - 0.5) * 1.1 * hx;                   // where the door / cupboard stands
			float ax  = abs(hit.x - dxc);
			if (h3 < 0.55)
			{
				if (ax < 17.0 && yf < 80.0)                      // a panelled door in its frame
				{
					alb = vec3(0.23, 0.15, 0.09);
					if (ax < 14.5 && yf < 77.5)
					{
						float px = abs(ax - 7.0), py = min(abs(yf - 22.0), abs(yf - 56.0));
						alb = vec3(0.30, 0.20, 0.12) * ((px < 4.5 && py < 13.0) ? 0.82 : 1.0);
					}
				}
			}
			else if (ax < 24.0 && yf < 62.0)                     // a cupboard: two doors, a dark top
			{
				alb = vec3(0.21, 0.13, 0.08) * ((abs(ax - 0.6) < 0.6 || yf > 59.0) ? 0.6 : 1.0);
			}
			float fx = abs(hit.x + dxc * 0.8), fy = abs(yf - 58.0);   // a framed picture on the other side
			if (fx < 11.0 && fy < 8.0)
			{
				alb = (fx < 9.5 && fy < 6.5) ? mix(vec3(0.30, 0.33, 0.30), vec3(0.42, 0.36, 0.26), h2) : vec3(0.16, 0.11, 0.07);
			}
		}
	}

	// light: daylight falls in through the pane itself (brightest on what faces the glass and lies near it); a lit room
	// adds one warm ceiling lamp. Corners darken a little.
	vec3  toWin = normalize(vec3(-hit.x * 0.35, -hit.y * 0.35, -hit.z - 4.0));
	float ld    = max(dot(nrm, toWin), 0.0) * 0.75 + 0.25;
	float fall  = 1.0 / (1.0 + dot(hit, hit) / (170.0 * 170.0));
	vec3  light = day * u_HzmRefl4.w * ld * fall;
	if (lit)
	{
		vec3  lp = vec3((h2 - 0.5) * hx * 0.6, y1 - 14.0, dz * 0.55);
		vec3  lv = lp - hit;
		float l2 = dot(lv, lv);
		light += vec3(1.0, 0.74, 0.44) * u_HzmRefl4.z * (max(dot(nrm, lv * inversesqrt(l2)), 0.0) * 0.8 + 0.2) / (1.0 + l2 / (70.0 * 70.0));
	}
	float ex = min(hx - abs(hit.x), min(hit.y - y0, y1 - hit.y));
	float ao = 0.55 + 0.45 * smoothstep(0.0, 22.0, min(ex, dz - hit.z + 6.0));
	return vec4(alb * light * ao + alb * 0.006, 1.0);
}

vec4 HzmReflect()
{
	vec3  N = normalize(var_HzmNormal);
	vec3  E = normalize(var_HzmViewDir);
	if (dot(N, E) < 0.0)
	{
		N = -N;     // a two-sided pane seen from behind
	}
	vec3  R        = reflect(E, N);
	// parallax: the mirror ray (-R) from this fragment is run out to the probe's proxy sphere and the cube is read toward
	// the point it hits. q = (probe - fragment) / radius. gl2's cubes are stored point-mirrored, so the lookup is the
	// negated hit direction: q + t * R (lightall_fp's cheap form is this with t = 1, which only holds beside the probe).
	vec3  q    = u_CubeMapInfo.xyz + u_CubeMapInfo.w * var_HzmViewDir;
	float qd   = -dot(q, R);
	float disc = qd * qd - dot(q, q) + 1.0;
	float t    = (dot(q, q) < 1.0 && disc > 0.0) ? qd + sqrt(disc) : 1.0;
	vec3  look = q + t * R;
	if (u_HzmRefl3.y > 0.5)
	{
		look = -look;     // debug (r_hzmReflectDbg 128): the opposite lookup, to prove the convention on screen
	}
	vec3  refl = textureCubeLod(u_CubeMap, look, u_HzmRefl0.z).rgb * u_HzmRefl3.x;

	if (u_HzmRefl0.w > 0.0 && abs(dot(var_HzmPos, u_HzmRefl1.xyz) - u_HzmRefl1.w) < 2.0 && dot(N, u_HzmRefl1.xyz) > 0.99)
	{
		float k = u_HzmRefl0.w * clamp(1.0 - (length(var_HzmViewDir) - u_HzmRefl2.z) * u_HzmRefl2.w, 0.0, 1.0);
		vec2  uv = clamp(gl_FragCoord.xy * u_HzmRefl2.xy, vec2(0.002), vec2(0.998));
		refl = mix(refl, texture2D(u_HzmPlanarMap, uv).rgb, k);
	}

	float f = 1.0 - clamp(dot(N, E), 0.0, 1.0);
	float F = u_HzmRefl0.x + u_HzmRefl0.y * f * f * f;
	if (u_HzmRefl4.x > 0.5)
	{
		// the room is seen THROUGH the glass and the reflection lies over it: a dark room leaves the reflection, a lit one
		// shows through it. The daylight entering the room is the probe's most blurred level, facing out of the pane.
		vec3 day  = textureCubeLod(u_CubeMap, q - N, 6.0).rgb * u_HzmRefl3.x;
		vec4 room = HzmRoom(N, E, day);
		if (u_HzmRefl3.z > 0.5)
		{
			// debug (r_hzmReflectDbg 64): the room alone, bright; green = a room pane the shader could not size
			return (room.a > 0.5) ? vec4(room.rgb * 12.0, 1.0) : vec4(0.0, 0.6, 0.0, 1.0);
		}
		if (room.a > 0.5)
		{
			return vec4(room.rgb * (1.0 - 0.35 * F) + refl * F * 0.75, 1.0);
		}
	}
	if (u_HzmRefl3.z > 0.5)
	{
		return vec4(0.5, 0.0, 0.0, 1.0);     // debug: glass or metal without a room
	}
	return vec4(refl * F, 1.0);
}
#endif

// HZM gl2 FORWARD GLOBAL FOG (r_globalFogForward, bug-1306) - see the long note in
// lightall_fp.glsl. Duplicated rather than factored out because these two fragment shaders
// are stringified independently and there is no include mechanism. Keep the bodies identical.
uniform vec4      u_GlobalFogColor;
uniform vec4      u_GlobalFogParams;

// HZM coop [2026-09-27] realistic lightning: fog IN-SCATTER toward the strike (tr_hzm_lightning.c). The lit cloud
// region lights the haze between it and the eye, so fogged distance in the strike's direction brightens in a 35-degree
// lobe - never a flat band. u_HzmLtFog = (strike direction in EYE space, energy); w 0 = inert (the default: every
// uniform starts at 0), so with lightning off the fog colour below is exactly u_GlobalFogColor.rgb.
uniform vec4      u_HzmLtFog;
uniform vec4      u_HzmLtView;
uniform vec4      u_HzmLtProj;

vec3 HzmLtFogColor()
{
	vec3 fogCol = u_GlobalFogColor.rgb;

	if (u_HzmLtFog.w > 0.0)
	{
		vec2  ndc = (gl_FragCoord.xy - u_HzmLtView.xy) * u_HzmLtView.zw * 2.0 - 1.0;
		vec3  ray = normalize(vec3(ndc.x * u_HzmLtProj.x, ndc.y * u_HzmLtProj.y, -1.0));
		float ang = acos(clamp(dot(ray, u_HzmLtFog.xyz), -1.0, 1.0));
		float lob = exp(-0.5 * ang * ang / (0.611 * 0.611));

		fogCol += vec3(0.86, 0.90, 1.0) * (u_HzmLtFog.w * (lob + 0.10));
	}

	return fogCol;
}

// HZM coop [2026-10-05] SKY FOG MODEL (tr_shade.c RB_HZM_SkyFogUniforms, docs/proposals/volumetric_clouds_2026-09-26/v11.md).
// The sky is drawn at depth 1, so the depth fraction fogged it as if it hung at zFar - the farthest VISIBLE corner of
// the world, which shrinks in a street or a room: a thickly fogged map then showed a clear sky through every gap
// above the fog wall. A sky draw (u_HzmSkyTan.z 1: the box, its cloud stages, the sun, a portal-sky view) instead
// takes the path through a fog LAYER of height H toward its own elevation: the zenith is fogged as at H, the
// horizon fully - camera position no longer matters. Every other draw keeps its depth (the z 0 default).
uniform vec4      u_HzmSkyFog;
uniform vec4      u_HzmSkyVp;
uniform vec4      u_HzmSkyTan;

float HzmFogDist()
{
	if (u_HzmSkyTan.z > 0.5)
	{
		vec2 ndc = (gl_FragCoord.xy - u_HzmSkyVp.xy) * u_HzmSkyVp.zw * 2.0 - 1.0;
		vec3 ray = normalize(vec3(ndc.x * u_HzmSkyTan.x, ndc.y * u_HzmSkyTan.y, -1.0));
		return u_HzmSkyFog.w / max(dot(ray, u_HzmSkyFog.xyz), 0.0001);
	}
	float denom = u_GlobalFogParams.x + (2.0 * gl_FragCoord.z - 1.0);
	return u_GlobalFogParams.y / min(denom, -1e-6);
}

vec3 ApplyGlobalFog(vec3 color)
{
	if (u_GlobalFogColor.a <= 0.0)
	{
		return color;
	}

	float dist  = HzmFogDist();
	float frac  = clamp((dist - u_GlobalFogParams.z) * u_GlobalFogParams.w, 0.0, 1.0);

	frac = clamp(frac * u_GlobalFogColor.a, 0.0, 1.0);

	vec3 operand = (frac > 0.0) ? clamp(color, 0.0, 1.0) : color;

	return mix(operand, HzmLtFogColor(), frac);
}

// HZM gl2 soft particles (r_softParticles). u_ScreenDepthMap is the scene-depth snapshot bound on
// TB_SCREENDEPTH (TMU 7); u_InvTexRes is 1/scene-FBO size so uv = gl_FragCoord.xy * u_InvTexRes.
// u_SoftParticle = (1/fadeDistance, projMat[10], projMat[14], mode). mode 0 leaves this inert, so
// with r_softParticles off the fragment output is byte-identical. Body kept identical to the copy
// in lightall_fp.glsl (these two fragment shaders are stringified independently - no includes).
uniform sampler2D u_ScreenDepthMap;
uniform vec2      u_InvTexRes;
uniform vec4      u_SoftParticle;

void ApplySoftParticle(inout vec3 rgb, inout float a)
{
	if (u_SoftParticle.w < 0.5)
	{
		return;
	}

#if defined(MSAA_DEPTH_MINMAX)
	// HZM gl2 MSAA (plan P2b, MH-B1) two-surface fade: under MSAA the bound snapshot holds the edge pixel's nearest (r)
	// and farthest (g) depth. A particle behind the nearest surface is hidden on those samples by the multisample
	// depth test anyway, so it fades against the far one. g is 0 on a single-sample snapshot (the HOME bypass),
	// which keeps today's r exactly.
	vec2  zmm = texture2D(u_ScreenDepthMap, gl_FragCoord.xy * u_InvTexRes).rg;
	float zs  = (zmm.g > 0.0 && gl_FragCoord.z > zmm.r) ? zmm.g : zmm.r;
#else
	float zs = texture2D(u_ScreenDepthMap, gl_FragCoord.xy * u_InvTexRes).r;
#endif
	float ds = u_SoftParticle.z / min(u_SoftParticle.y + (2.0 * zs - 1.0), -1e-6);
	float df = u_SoftParticle.z / min(u_SoftParticle.y + (2.0 * gl_FragCoord.z - 1.0), -1e-6);
	float k  = clamp((ds - df) * u_SoftParticle.x, 0.0, 1.0);

	if (u_SoftParticle.w > 3.5)
	{
		rgb = vec3(k);                // debug: the fade factor as greyscale
		a   = 1.0;
	}
	else if (u_SoftParticle.w > 2.5)
	{
		rgb = mix(vec3(1.0), rgb, k); // mode 3: modulate, fade toward white
	}
	else if (u_SoftParticle.w > 1.5)
	{
		rgb *= k;                     // mode 2: additive, fade toward black
	}
	else
	{
		a *= k;                       // mode 1: alpha blend
	}
}

void main()
{
#if defined(USE_HZM_REFLECT)
	vec4 color  = HzmReflect();
#else
	vec4 color  = texture2D(u_DiffuseMap, var_DiffuseTex);
#endif

	float alpha = color.a * var_Color.a;
	vec3  rgb   = color.rgb * var_Color.rgb;

	// HZM gl2 re-port (bug-gl2-nextbundle2): apply the second bundle exactly
	// like gl1's fixed-function unit 1 (after the unit 0 modulate-by-color):
	// MODULATE multiplies rgb+alpha, ADD adds rgb and multiplies alpha.
	if (u_Texture1Env >= 3)
	{
		// HZM [smoke&fire fire-smooth] sprite flipbook cross-fade (tr_shade.c RB_HzmFlipPair): u_LightMap holds the
		// NEXT frame at the same coordinates, the mix is (u_Texture1Env - 3) / 1000
		vec4 hzmNext = mix(color, texture2D(u_LightMap, var_DiffuseTex), float(u_Texture1Env - 3) * 0.001);

		alpha = hzmNext.a * var_Color.a;
		rgb   = hzmNext.rgb * var_Color.rgb;
	}
	else if (u_Texture1Env != 0)
	{
		vec4 color2 = texture2D(u_LightMap, var_Tex2);

		if (u_Texture1Env == 2)
		{
			rgb += color2.rgb;
		}
		else
		{
			rgb *= color2.rgb;
		}
		alpha *= color2.a;
	}

	if (u_AlphaTest == 1)
	{
		if (alpha == 0.0)
			discard;
	}
	else if (u_AlphaTest == 2)
	{
		if (alpha >= 0.5)
			discard;
	}
	else if (u_AlphaTest == 3)
	{
		if (alpha < 0.5)
			discard;
	}
#if defined(MSAA_DEPTH_MINMAX)
	else if (u_AlphaTest >= 4)
	{
		// HZM gl2 MSAA P4a (MH-B2): alpha-to-coverage. The coverage ramp is a pixel wide in alpha (fwidth), capped
		// so a nomip cutout cannot smear; 4 centres it on the old 0.5 threshold, 5 (light / unknown matte) keeps
		// it on the opaque side so no texel more contaminated than today's test ever shows
		float hzmA2c = (alpha - 0.5) / max(min(fwidth(alpha), 0.5), 0.0001);
		if (u_AlphaTest == 4)
			hzmA2c += 0.5;
		hzmA2c = clamp(hzmA2c, 0.0, 1.0);
		if (hzmA2c <= 0.0)
			discard;
		alpha = hzmA2c;
	}
#endif

	ApplySoftParticle(rgb, alpha);

	gl_FragColor.rgb = ApplyGlobalFog(rgb);
	gl_FragColor.a = alpha;
#if __VERSION__ >= 130 && !defined(GL_ES)
	out_Mask = vec4(gl_FragColor.rgb * u_HzmParams.x, gl_FragColor.a);
#endif
}
