// HZM volumetric smoke - the trace (tr_hzm_volsmoke.c, docs/proposals/smokefire_2026-11-24/VOLUMETRIC.md).
// One ray per trace texel (1/2 or 1/4 of the scene), from the eye to the opaque surface behind it (the scene-depth
// snapshot), through up to 8 analytic smoke primitives (column, bank) eroded by a tiling 3D noise. Beer-Lambert
// extinction with energy-conserving steps; per step a short march toward the sun (self-shadow), sky ambient by
// height and openness, up to four dynamic lights with a half-way occlusion term, and the forward global fog at the
// sample's own distance. Out: rgb = scattered light (premultiplied), a = transmittance x ground-shadow factor.
// Built only on GLSL >= 1.30 (texelFetch, textureLod in loops), TRY-compiled: a failure turns the feature off.
// NOTE: no double quotes anywhere in this file - stringify embeds it as a C string literal.

uniform sampler2D u_TextureMap;   // scene depth snapshot, R32F window depth, scene size
uniform sampler3D u_VclNoise;     // 64^3 RG8, rank-normalised: r billow (Perlin-Worley), g erosion (Worley fBm)
uniform sampler2D u_VclVerts;     // the source table, 16 x 10 RGBA32F (row 0 globals + lights, rows 1..8 sources,
                                  // row 9 the previous frame's camera)
uniform sampler2D u_VclCov;       // last frame's trace (same packing as this one's output), the temporal history

uniform vec3 u_ViewOrigin;
uniform vec4 u_HzmCont0;          // forward xyz, tan half fov x
uniform vec4 u_HzmCont1;          // right xyz, tan half fov y
uniform vec4 u_HzmCont2;          // up xyz, far cap for a sky pixel
uniform vec4 u_HzmCont3;          // proj[10], proj[14], trace divisor, debug
uniform vec4 u_HzmFx0;            // view viewport x, y, w, h (scene px)
uniform vec4 u_HzmFx1;            // trace w, h, time (s), frame

#define MAXS 8

vec4 G(int x) { return texelFetch(u_VclVerts, ivec2(x, 0), 0); }
vec4 S(int s, int x) { return texelFetch(u_VclVerts, ivec2(x, s + 1), 0); }

struct Src
{
	vec4 a;   // origin xyz, base radius R
	vec4 b;   // height H, extinction per unit, kind (1 column, 2 bank), seed
	vec4 c;   // column: wind offset at the top xy; bank: drift u/s xy; z rise u/s, w swirl
};

Src LoadSrc(int i)
{
	Src s;
	s.a = S(i, 0);
	s.b = S(i, 1);
	s.c = S(i, 2);
	return s;
}

float Remap(float v, float lo, float hi)
{
	return clamp((v - lo) / max(hi - lo, 0.0001), 0.0, 1.0);
}

// the primitive without noise: 0..1 coverage, cn = position across the section (radius units), hn = 0..1 height,
// open = how near the outside of the smoke this point is (lit by the sky)
float Shape(Src s, vec3 p, out vec2 cn, out float hn, out float open)
{
	cn = vec2(0.0);
	open = 1.0;
	if (s.b.z > 3.5)
	{
		// kind 4, FIRE SMOKE: a plume that rises from the fire and leans downwind from the ground up (c.xy = the lean at
		// the top), widening as it climbs, thin over the flames, dissipating at the top; very soft sides
		float h4 = p.z - s.a.z;
		hn = h4 / s.b.x;
		if (hn <= 0.0 || hn >= 1.0)
		{
			return 0.0;
		}
		vec2 ax4 = s.a.xy + s.c.xy * hn;
		float r4 = s.a.w * (0.35 + 1.45 * hn);
		cn = (p.xy - ax4) / r4;
		float q4 = length(cn);
		if (q4 >= 1.0)
		{
			return 0.0;
		}
		open = q4;
		float prof4 = 1.0 - smoothstep(0.0, 1.0, q4);
		float vert4 = smoothstep(0.0, 0.25, hn) * (1.0 - smoothstep(0.45, 1.0, hn));
		return prof4 * vert4 * mix(1.0, 0.3, hn);
	}
	if (s.b.z > 2.5)
	{
		// kind 3, a RISING bank (a smoke grenade's plume): a bank on the ground over the lowest 30 % of the height, and
		// out of it a column of 35 % of the bank's radius that climbs the full height, leaning with the drift (c.xy u/s)
		// over the time it takes to rise (c.z u/s). The larger of the two wins.
		vec3 d = p - s.a.xyz;
		hn = d.z / s.b.x;
		if (hn <= -0.05 || hn >= 1.0)
		{
			return 0.0;
		}
		float hb = d.z / (s.b.x * 0.3);
		vec2 cb = d.xy / s.a.w;
		float eb = length(vec3(cb, max(hb, 0.0) * 1.1));
		float bank = (hb < 1.0) ? (1.0 - smoothstep(0.35, 1.0, eb)) * smoothstep(-0.05, 0.12, hn) : 0.0;
		vec2 ax = s.c.xy * (max(d.z, 0.0) / max(s.c.z, 1.0));
		float r = s.a.w * 0.35 * (0.8 + 1.6 * hn);
		vec2 cc = (d.xy - ax) / r;
		float q = length(cc);
		float col = (q < 1.0) ? (1.0 - smoothstep(0.3, 1.0, q)) * smoothstep(0.0, 0.1, hn) * (1.0 - smoothstep(0.6, 1.0, hn)) * mix(1.0, 0.5, hn) : 0.0;
		if (col > bank)
		{
			cn = cc; open = clamp(q, 0.0, 1.0);
			return col;
		}
		cn = cb; open = clamp(eb, 0.0, 1.0);
		return bank;
	}
	if (s.b.z > 1.5)
	{
		vec3 d = p - s.a.xyz;
		hn = d.z / s.b.x;
		if (hn <= -0.05 || hn >= 1.0)
		{
			return 0.0;
		}
		cn = d.xy / s.a.w;
		float e = length(vec3(cn, max(hn, 0.0) * 1.1));
		open = clamp(e, 0.0, 1.0);
		return (1.0 - smoothstep(0.35, 1.0, e)) * smoothstep(-0.05, 0.12, hn);
	}
	float h = p.z - s.a.z;
	hn = h / s.b.x;
	if (hn <= 0.0 || hn >= 1.0)
	{
		return 0.0;
	}
	vec2 ax = s.a.xy + s.c.xy * pow(hn, 1.5);
	float r = s.a.w * (0.6 + 1.9 * hn);
	cn = (p.xy - ax) / r;
	float q = length(cn);
	if (q >= 1.0)
	{
		return 0.0;
	}
	open = q;
	float prof = 1.0 - smoothstep(0.3, 1.0, q);
	// a thin base (the first ~18 % of the height): the fire at the foot of its own column reads through it, and the
	// depth the composite writes for sprites starts above the flames, not in them
	float vert = smoothstep(0.0, 0.18, hn) * (1.0 - smoothstep(0.55, 1.0, hn));
	return prof * vert * mix(1.0, 0.45, hn);
}

vec3 NoisePos(Src s, vec3 p, vec2 cn, float t)
{
	if (s.b.z > 2.5 && s.b.z < 3.5)
	{
		// a rising bank: the smoke drifts and climbs at its full rise speed, features ~ the column's width
		vec3 q = p - vec3(s.c.xy * t, s.c.z * t);
		return q * (1.0 / max(s.a.w * 0.9, 48.0)) + vec3(s.b.w);
	}
	if (s.b.z > 1.5 && s.b.z < 3.5)
	{
		// a bank drifts with the wind and creeps up slowly; features ~ 1/3 of the bank radius
		vec3 q = p - vec3(s.c.xy * t, s.c.z * 0.15 * t);
		return q * (1.0 / max(s.a.w * 1.4, 64.0)) + vec3(s.b.w);
	}
	// a column: the material coordinate rises with the smoke and the section scales with the plume, so a billow
	// keeps its place in the smoke, grows as it climbs, and rolls slowly round the axis
	float ph = (p.z - s.a.z) - s.c.z * t;
	float ang = s.c.w * (0.7 * sin(ph * 0.0035 + s.b.w * 6.0) + 0.05 * t);
	float ca = cos(ang), sa = sin(ang);
	vec2 rc = vec2(ca * cn.x - sa * cn.y, sa * cn.x + ca * cn.y);
	return vec3(rc * (s.a.w * 1.5), ph) * (1.0 / 380.0) + vec3(s.b.w);
}

// extinction per unit at p (with erosion when full), and the sky openness there
float Density(Src s, vec3 p, float t, bool full, out float open, out float hn)
{
	vec2 cn;
	float sh = Shape(s, p, cn, hn, open);
	if (sh <= 0.002)
	{
		return 0.0;
	}
	if (u_HzmCont3.w > 3.5)
	{
		return sh * s.b.y;                // debug 4: the primitive alone, no noise
	}
	vec3 np = NoisePos(s, p, cn, t);
	float n = textureLod(u_VclNoise, np, full ? 0.0 : 1.5).r;
	// coverage remap: the shape decides how much of the noise survives (rank-normalised noise: sh of it at the core)
	float d = Remap(n, 1.0 - min(sh * G(5).x, 1.0), 1.0);
	if (s.b.z > 1.5)
	{
		// banks and fire smoke: the coverage remap alone leaves a crisp rim (it keeps only the noise peaks there, at
		// full strength) - fade the density out with the shape so the edge goes wispy
		d *= smoothstep(0.0, 0.55, sh);
	}
	if (d <= 0.0)
	{
		return 0.0;
	}
	if (full)
	{
		float e = textureLod(u_VclNoise, np * 3.3 + vec3(0.0, 0.0, 0.017 * t), 0.0).g;
		float k = (s.b.z > 1.5 ? mix(0.8, 0.45, clamp(sh * 1.5, 0.0, 1.0)) : 0.45) * (1.0 - d);
		d = Remap(d, e * k, 1.0);
	}
	return d * s.b.y;
}

float ShapeOnly(Src s, vec3 p)
{
	vec2 cn;
	float hn, open;
	return Shape(s, p, cn, hn, open) * s.b.y * 0.45;
}

float Hg(float c, float g)
{
	float g2 = g * g;
	return (1.0 - g2) / pow(max(1.0 + g2 - 2.0 * g * c, 0.0001), 1.5);
}

// ray against a box: [t0, t1] (t1 < t0 = miss)
vec2 Slab(vec3 o, vec3 d, vec3 lo, vec3 hi)
{
	vec3 inv = 1.0 / mix(d, vec3(0.000001), lessThan(abs(d), vec3(0.000001)));
	vec3 ta = (lo - o) * inv, tb = (hi - o) * inv;
	vec3 tn = min(ta, tb), tf = max(ta, tb);
	return vec2(max(max(tn.x, tn.y), tn.z), min(min(tf.x, tf.y), tf.z));
}

float Lin(float z)
{
	if (z > 0.9999999)
	{
		return u_HzmCont2.w;
	}
	return min(u_HzmCont3.y / min(u_HzmCont3.x + (2.0 * z - 1.0), -0.000001), u_HzmCont2.w);
}

void main()
{
	// this trace texel, and the scene pixel whose depth it uses (the composite re-reads that exact pixel)
	vec2 lp = floor(gl_FragCoord.xy);
	float res = u_HzmCont3.z;
	ivec2 fp = ivec2(u_HzmFx0.xy) + min(ivec2(floor((lp + 0.5) * res)), ivec2(u_HzmFx0.zw) - 1);
	vec2 ndc = ((vec2(fp) + 0.5 - u_HzmFx0.xy) / u_HzmFx0.zw) * 2.0 - 1.0;
	vec3 dir = u_HzmCont0.xyz + u_HzmCont1.xyz * (ndc.x * u_HzmCont0.w) + u_HzmCont2.xyz * (ndc.y * u_HzmCont1.w);
	float dlen = length(dir);
	vec3 rd = dir / dlen;
	vec3 o = u_ViewOrigin;
	float zs = texelFetch(u_TextureMap, fp, 0).r;
	bool sky = zs > 0.9999999;
	float tEnd = Lin(zs);

	vec4 g0 = G(0);       // sun dir (toward), time
	vec4 g1 = G(1);       // fog rgb, fog scale (0 = off)
	vec4 g2 = G(2);       // fog start, 1 / fog range, steps, light steps
	vec4 g3 = G(3);       // sources, lights, cast shadow, animated jitter
	vec4 g4 = G(4);       // ext mul (applied on the CPU), fire mul, sun share of the ground light, debug
	vec3 L = g0.xyz;
	float t = g0.w;
	int ns = int(g3.x + 0.5);
	int nl = int(g3.y + 0.5);
	int steps = int(g2.z + 0.5);
	int lsteps = int(g2.w + 0.5);
	float dbg = u_HzmCont3.w;

	// spans: each source box clipped to [0, tEnd], sorted near to far, overlapping ones merged
	float sa[MAXS];
	float sb[MAXS];
	int smask[MAXS];
	int nsp = 0;
	for (int i = 0; i < MAXS; i++)
	{
		if (i >= ns)
		{
			break;
		}
		vec2 h = Slab(o, dir, S(i, 4).xyz, S(i, 5).xyz);
		h.x = max(h.x, 0.0);
		h.y = min(h.y, tEnd);
		if (h.y <= h.x)
		{
			continue;
		}
		// insertion by start
		int k = nsp;
		while (k > 0 && sa[k - 1] > h.x)
		{
			sa[k] = sa[k - 1]; sb[k] = sb[k - 1]; smask[k] = smask[k - 1];
			k--;
		}
		sa[k] = h.x; sb[k] = h.y; smask[k] = 1 << i;
		nsp++;
	}
	// merge overlaps (a span keeps the mask of every source it crosses: the march evaluates them all)
	int m = 0;
	for (int i = 0; i < MAXS; i++)
	{
		if (i >= nsp)
		{
			break;
		}
		if (m > 0 && sa[i] <= sb[m - 1])
		{
			sb[m - 1] = max(sb[m - 1], sb[i]);
			smask[m - 1] |= smask[i];
		}
		else
		{
			sa[m] = sa[i]; sb[m] = sb[i]; smask[m] = smask[i];
			m++;
		}
	}
	nsp = m;

	float total = 0.0;
	for (int i = 0; i < MAXS; i++)
	{
		if (i >= nsp)
		{
			break;
		}
		total += sb[i] - sa[i];
	}

	// white per-pixel jitter (an interleaved-gradient pattern survived the upsample as a visible diagonal hatch)
	float jit = fract(sin(dot(vec2(fp), vec2(12.9898, 78.233))) * 43758.5453);
	if (g3.w > 0.5)
	{
		jit = fract(jit + float(int(u_HzmFx1.w) & 63) * 0.61803399);
	}

	vec3 acc = vec3(0.0);
	float T = 1.0;
	float tCross = -1.0;               // where the smoke along this ray first got more than half opaque
	float cosSun = dot(rd, L);
	float phase = mix(Hg(cosSun, 0.55), Hg(cosSun, -0.2), 0.35);

	if (total > 0.0)
	{
		float dtNom = total / float(max(steps, 4));
		for (int k = 0; k < MAXS; k++)
		{
			if (k >= nsp || T < 0.01)
			{
				break;
			}
			int msk = smask[k];
			float len = sb[k] - sa[k];
			// the step budget shared by the spans, but never a world step longer than the preset's cap (a ray up the
			// column's length would otherwise take 25u+ steps)
			int n = int(clamp(max(ceil(len / dtNom), ceil(len * dlen / max(G(5).y, 4.0))), 3.0, 96.0));
			float dt = len / float(n);
			float dw = dt * dlen;           // world length of one step
			for (int j = 0; j < 96; j++)
			{
				if (j >= n || T < 0.01)
				{
					break;
				}
				float tt = sa[k] + (float(j) + jit) * dt;
				vec3 p = o + dir * tt;
				// every source of the span; the densest one here owns the light (colours, self-shadow, fire occlusion)
				float sig = 0.0, best = 0.0, open = 1.0, hn = 0.0;
				int si = -1;
				for (int i = 0; i < MAXS; i++)
				{
					if (i >= ns)
					{
						break;
					}
					if ((msk & (1 << i)) == 0)
					{
						continue;
					}
					float o1, h1;
					float d = Density(LoadSrc(i), p, t, true, o1, h1);
					if (d > best)
					{
						best = d; open = o1; hn = h1; si = i;
					}
					sig += d;
				}
				if (sig <= 0.00001 || si < 0)
				{
					continue;
				}
				Src A = LoadSrc(si);
				vec3 albedo = S(si, 3).rgb;
				vec3 sunCol = S(si, 6).rgb;
				vec3 ambTop = S(si, 7).rgb;
				vec3 ambBot = S(si, 8).rgb;
				// sun: a short march toward it through the owning source (self-shadow, the dark core)
				float tau = 0.0;
				float sl = A.a.w * 0.12;
				vec3 q = p;
				for (int l = 0; l < 8; l++)
				{
					if (l >= lsteps)
					{
						break;
					}
					q += L * sl;
					float o1, h1;
					tau += Density(A, q, t, false, o1, h1) * sl;
					sl *= 2.0;
				}
				float Tl = mix(exp(-tau), exp(-tau * 0.25), 0.3);
				vec3 Ls = sunCol * (Tl * phase);
				// sky: brighter toward the top and the outside of the smoke
				// banks: a gentler outside boost (the full one drew bright outlines round every lobe of a thin bank's rim)
				float ob = A.b.z > 1.5 && A.b.z < 3.5 ? 0.2 : 0.55;
				vec3 La = mix(ambBot, ambTop, clamp(hn * 0.8 + open * 0.35, 0.0, 1.0)) * (1.0 - ob + ob * open);
				// fire: the scene's dynamic lights near the source, occluded by the shape half-way
				vec3 Lf = vec3(0.0);
				for (int f = 0; f < 4; f++)
				{
					if (f >= nl)
					{
						break;
					}
					vec4 lp4 = G(8 + f * 2);
					vec3 lc = G(9 + f * 2).rgb;
					vec3 v = lp4.xyz - p;
					float dd = length(v);
					float att = 1.0 - clamp(dd / lp4.w, 0.0, 1.0);
					if (att <= 0.0)
					{
						continue;
					}
					att *= att;
					float oc = ShapeOnly(A, p + v * 0.5) * dd * 0.5;
					Lf += lc * (att * exp(-oc) * 1.4 * (1.0 - hn) * (1.0 - hn));
				}
				vec3 Sc = albedo * (Ls + La) + albedo * Lf * g4.y;
				if (g1.w > 0.0)
				{
					float ff = clamp((tt - g2.x) * g2.y, 0.0, 1.0) * g1.w;
					ff = clamp(ff, 0.0, 1.0);
					Sc = mix(Sc, g1.rgb, ff);
				}
				float e = exp(-sig * dw);
				acc += T * (1.0 - e) * Sc;
				T *= e;
				if (tCross < 0.0 && T < 0.5)
				{
					tCross = tt;
				}
			}
		}
		if (T < 0.01)
		{
			T = 0.0;
		}
	}

	// cast shadow: the sun light the opaque surface behind this pixel loses to the smoke between it and the sun
	float shadow = 1.0;
	if (g3.z > 0.5 && !sky)
	{
		vec3 P = o + dir * tEnd;
		float tau = 0.0;
		for (int i = 0; i < MAXS; i++)
		{
			if (i >= ns)
			{
				break;
			}
			vec2 h = Slab(P, L, S(i, 4).xyz, S(i, 5).xyz);
			h.x = max(h.x, 0.0);
			if (h.y <= h.x)
			{
				continue;
			}
			Src A = LoadSrc(i);
			// a fixed world step (~48 u, 4..24 steps): six steps over the whole span made the estimate jump where the
			// ground point crossed into the source's box (a straight seam in the shadow) and speckled outside it
			float len = h.y - h.x;
			int nsh = int(clamp(ceil(len / 48.0), 4.0, 24.0));
			float dl = len / float(nsh);
			for (int j = 0; j < 24; j++)
			{
				if (j >= nsh)
				{
					break;
				}
				float o1, h1;
				vec3 q = P + L * (h.x + (float(j) + jit) * dl);
				tau += Density(A, q, t, false, o1, h1) * dl;
			}
		}
		shadow = mix(1.0, exp(-tau), g4.z);
	}

	if (dbg > 2.5)
	{
		acc += vec3(0.04, 0.0, 0.0) * float(nsp);
	}
	float Tc = T * shadow;
	if (dbg > 4.5 && dbg < 5.5)
	{
		acc = vec3(0.0); Tc = shadow;      // debug 5: the cast-shadow factor alone (shown by the composite as grey)
	}
	else if (dbg > 5.5 && dbg < 6.5)
	{
		acc = vec3(0.0); Tc = T;           // debug 6: the view transmittance alone
	}

	// temporal blend: the same point of the smoke in last frame's trace (reprojected through last frame's camera at
	// the depth where this ray's smoke turns opaque, else the middle of its first span), bilinear, unpacked; a large
	// change in transmittance (smoke moved, disocclusion) falls back to this frame alone
	vec4 g5 = G(5);
	if (g5.z > 0.5)
	{
		float tr = tCross > 0.0 ? tCross : (nsp > 0 ? 0.5 * (sa[0] + sb[0]) : tEnd);
		vec3 P = o + dir * tr;
		vec4 c0 = texelFetch(u_VclVerts, ivec2(0, 9), 0);
		vec4 c1 = texelFetch(u_VclVerts, ivec2(1, 9), 0);
		vec4 c2 = texelFetch(u_VclVerts, ivec2(2, 9), 0);
		vec4 c3 = texelFetch(u_VclVerts, ivec2(3, 9), 0);
		vec3 v = P - c0.xyz;
		float z = dot(v, c1.xyz);
		if (z > 1.0)
		{
			vec2 pn = vec2(dot(v, c2.xyz) / (z * c1.w), dot(v, c3.xyz) / (z * c2.w));
			vec2 pt = (pn * 0.5 + 0.5) * u_HzmFx0.zw / res - 0.5;
			vec2 tmax = u_HzmFx1.xy - 1.0;
			if (all(greaterThanEqual(pt, vec2(0.0))) && all(lessThanEqual(pt, tmax)))
			{
				ivec2 b = ivec2(floor(pt));
				vec2 f = pt - floor(pt);
				vec4 h = vec4(0.0);
				for (int k = 0; k < 4; k++)
				{
					ivec2 off = ivec2(k & 1, k >> 1);
					vec4 c = texelFetch(u_VclCov, min(b + off, ivec2(tmax)), 0);
					c.a = c.a - floor(c.a);
					h += c * ((off.x == 0 ? 1.0 - f.x : f.x) * (off.y == 0 ? 1.0 - f.y : f.y));
				}
				float w = mix(g5.w, 1.0, smoothstep(0.12, 0.35, abs(h.a - Tc)));
				acc = mix(h.rgb, acc, w);
				Tc = mix(h.a, Tc, w);
			}
		}
	}

	// a = depth bucket (4 u, 4095 = never opaque) + transmittance: the composite writes that depth so sprites behind a
	// dense column are hidden by the depth test
	float q = tCross > 0.0 ? clamp(floor(tCross * 0.25), 0.0, 4094.0) : 4095.0;
	gl_FragColor = vec4(acc, q + min(Tc, 0.9995));
}
