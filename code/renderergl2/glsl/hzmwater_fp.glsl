// HZM water pass (r_hzmWater, tr_hzm_water.c; docs/proposals/water_wetness_2026-09-27 plan W3). The offline twin that
// fixed every constant is tools/ww_look.py hzm_water (lookdev/RUBRIC.md: no added sparkle, seams <= 1.07, far field
// stable). Premultiplied output for GL_ONE, GL_ONE_MINUS_SRC_ALPHA over the retail stages, fogged by the pass itself.
uniform vec3      u_ViewOrigin;
uniform vec4      u_HzmWater;       // master fade, time mod 3600, lightmap reference (0 = no lightmap gate), glint on
uniform vec4      u_HzmWetOcc;      // occlusion map world->uv (x0, y0, 1/width, 1/height)
uniform vec4      u_HzmWetOccZ;     // its zmin, zrange
uniform vec4      u_HzmWetSkyZ;     // sky zenith rgb
uniform vec4      u_HzmWetSkyH;     // sky horizon rgb
uniform vec4      u_HzmWetSun;      // toward-sun xyz, sun present
uniform vec4      u_HzmWetSunCol;   // sun rgb
uniform vec4      u_GlobalFogColor;
uniform vec4      u_GlobalFogParams;
uniform vec4      u_HzmSkyFog;      // [2026-10-05] sky fog model: w = fog-layer height H (0 = off), see generic_fp HzmFogDist
uniform sampler2D u_HzmOccMap;      // the rain-occlusion map (8 u top-down max height: r sharp, g blurred; tr_hzm_wet.c)
uniform sampler2D u_HzmRippleMap;   // 256^2 tileable ripple normals, RGBA8 UNCOMPRESSED with mips (Toksvig reads |n|)
uniform sampler2D u_LightMap;       // the water shader's own lightmap, when it has one
// water presets (hzm_waterwet.h HZM_WPRESET_*, tr_hzm_water.c). u_HzmCold0.x = 0 keeps the plain reflection layer.
uniform vec4      u_HzmCold0;       // mode, cover, swell gain, chop gain
uniform vec4      u_HzmCold1;       // deep rgb, floe amount
uniform vec4      u_HzmCold2;       // shallow rgb, planar mix
uniform vec4      u_HzmCold3;       // quay map world->uv (x0, y0, 1/w, 1/h)
uniform vec4      u_HzmCold4;       // quay map max distance, drift
uniform vec4      u_HzmCold5;       // whitecap amount, shoreline alpha ramp (min, max, axis 0/1 S/2 T)
uniform vec4      u_HzmCold6;       // swell yaw (rad), shore foam amount, flow 0/1
uniform vec4      u_HzmCold7;       // flow direction xy
uniform vec4      u_HzmFar0;        // far water plane: (1 = this draw is the plane, view zFar, 0, 0)
uniform sampler2D u_HzmFarMap;      // R: 1 where the sea reaches (same grid as u_HzmOccMap)
// contact foam (scene-depth snapshot): view basis, projection terms, foam size; u_HzmCont2.w = 0 switches it off
uniform vec4      u_HzmCont0;       // forward xyz, tan half fov x
uniform vec4      u_HzmCont1;       // right xyz, tan half fov y
uniform vec4      u_HzmCont2;       // up xyz, on
uniform vec4      u_HzmCont3;       // proj[10], proj[14], 1/viewport w, 1/viewport h
uniform vec4      u_HzmCont4;       // focal px, foam width (world units)
uniform sampler2D u_HzmDepthMap;
uniform sampler2D u_HzmQuayMap;     // R: distance to the nearest quay wall / max distance
uniform sampler2D u_HzmFloeMap;     // 256^2 tileable fbm, one field per channel, mean 0.5 sd 0.11
uniform sampler2D u_HzmIceMap;      // ice colour tile
uniform sampler2D u_HzmPlanarMap;   // planar reflection of the scene (white = none)
// [2026-11-13] water extras (tr_hzm_water.c, user-approved items 3 and 5), COLD preset only, never Omaha
uniform vec4      u_HzmFx0;         // shore on, ripples on, 0, rain 0..1
uniform vec4      u_HzmHit0;        // impacts: (x, y, z, age + 16 * kind), w < 0 = empty; kind 0 bullet, 1 explosion
uniform vec4      u_HzmHit1;
uniform vec4      u_HzmHit2;
uniform vec4      u_HzmHit3;
uniform vec4      u_HzmHit4;
uniform vec4      u_HzmHit5;
uniform vec4      u_HzmHit6;
uniform vec4      u_HzmHit7;
uniform vec4      u_HzmBoat0;       // boat A (x, y, z, speed); speed 0 = none
uniform vec4      u_HzmBoat1;       // boat A (heading x, y, half beam, 0)
uniform vec4      u_HzmBoat2;       // boat B
uniform vec4      u_HzmBoat3;
uniform sampler2D u_HzmSceneColor;  // the opaque scene under the water (copied with the depth snapshot)
uniform vec4      u_HzmFx1;         // [omahawater] beach: (screen-space reflection steps, 0 = off; the surface from below; r_hzmWaterSurfDbg; the swell as real height: 0 off, > 0 this batch is displaced, < 0 on but not this batch)
uniform vec4      u_HzmBlood0;      // [omahawater] blood clouds in the beach water: (x, y, age, amount), amount 0 = none
uniform vec4      u_HzmBlood1;
uniform vec4      u_HzmBlood2;
uniform vec4      u_HzmBlood3;
uniform vec4      u_HzmBlood4;
uniform vec4      u_HzmBlood5;
uniform vec4      u_HzmFx2;         // [2026-11-13] Omaha surf zone: (on, still-water edge y, beach slope, 0)

varying vec3      var_Position;
varying vec2      var_LightTex;
varying vec2      var_St;
varying float     var_NormalZ;
varying float   var_NormalUp;    // [omahawater] its direction alone (vp)

// [2026-11-13] one impact's ring packet: xy = surface tilt, z = foam. fpx = world units per pixel here (a ring finer than the
// pixels is faded out rather than left to sparkle). Bullets ring at the entry point; explosions up to 240 u over the water.
vec3 HzmHit(vec4 h, vec3 P, float fpx)
{
	if (h.w < 0.0)
	{
		return vec3(0.0);
	}
	float kind = floor(h.w / 16.0);
	float age  = h.w - kind * 16.0;
	float big  = step(0.5, kind);
	float dz   = h.z - P.z;
	float zok  = (big > 0.5) ? (1.0 - smoothstep(80.0, 240.0, dz)) * (1.0 - smoothstep(20.0, 60.0, -dz)) : 1.0 - smoothstep(10.0, 30.0, abs(dz));
	vec2  d    = P.xy - h.xy;
	float r    = length(d);
	float c    = mix(60.0, 190.0, big);
	float lam  = mix(8.0, 24.0, big);
	float life = mix(2.4, 5.0, big);
	float x    = r - c * age;
	float w    = lam * (0.8 + 1.2 * age);
	float env  = exp(-(x * x) / (w * w)) * (1.0 - smoothstep(0.45 * life, life, age)) * zok;
	env *= 1.0 - smoothstep(lam * 0.2, lam * 0.45, fpx);
	float amp  = mix(0.22, 0.30, big) * env / (1.0 + r / mix(60.0, 260.0, big));
	vec2  n    = d / max(r, 0.5) * (amp * cos(6.2831853 * x / lam));
	// [2026-11-13 v2, user: 'blotchy hard-edged white patches'] the explosion churn is a soft RING spreading behind the
	// wave front (radius 20 + 55 u/s, widening), fading over ~3.5 s, with only a faint early stir in the middle - never a
	// solid disc. The caller breaks it up with noise and colours it from the water itself (churn, not white foam).
	float cR   = 20.0 + 55.0 * age;
	float cW   = 14.0 + 22.0 * age;
	float cx   = (r - cR) / cW;
	float foam = big * zok * (exp(-cx * cx) * 0.75 + 0.25 * (1.0 - smoothstep(0.0, cR, r)) * (1.0 - smoothstep(0.0, 1.2, age)))
	           * (1.0 - smoothstep(0.6, 3.5, age))
	           + (1.0 - big) * zok * (1.0 - smoothstep(0.1, 0.5, age)) * (1.0 - smoothstep(2.0, 5.0, r)) * 0.6;
	return vec3(n, foam);
}

// [2026-11-13] a moving boat: the two Kelvin arms (19.5 deg) with their crests, and a churned, flattened centre line with
// foam behind the hull. xy = tilt, z = foam, w = how much the chop is calmed (the centre line)
vec2 HzmSm(vec2 uv);
vec4 HzmWake(vec4 b0, vec4 b1, vec3 P, float fpx, bool bch)
{
	if (b0.w < 12.0 || abs(P.z - b0.z) > 96.0)
	{
		return vec4(0.0);
	}
	vec2  dir  = b1.xy;
	vec2  prp  = vec2(-dir.y, dir.x);
	vec2  rel  = P.xy - b0.xy;
	float s    = -dot(rel, dir);
	if (s < -3.0 * b1.z || s > 1600.0)
	{
		return vec4(0.0);
	}
	float l    = dot(rel, prp);
	float al   = abs(l);
	float beam = b1.z;
	float sp   = clamp(b0.w / 140.0, 0.1, 1.4);
	float sb   = max(s + beam, 0.0);
	float arm  = 0.354 * sb + 0.5 * beam;
	float aw   = 5.0 + 0.12 * sb;
	float xa   = al - arm;
	float bK   = 1.0;
	float bS   = 1.0;
	if (bch)
	{
		// [omahawater] the beach: a landing craft backing off at walking pace drew two ruled pale bands 1600 u long over
		// the inshore water (straight white rays through the dead-man clip). In the surf the arms wander, break up
		// and are gone within a few boat lengths, and a craft that barely moves throws none.
		// (u_HzmFloeMap channels: mean 0.5, sd 0.11)
		float nW = texture2D(u_HzmFloeMap, HzmSm(rel / 330.0 + vec2(0.31, 0.17))).r - 0.5;
		float nG = texture2D(u_HzmFloeMap, HzmSm(vec2(s / 190.0, l / 520.0) + vec2(0.63, 0.41))).g;
		xa += nW * 5.0 * aw;
		bS  = smoothstep(25.0, 90.0, b0.w);
		bK  = bS * exp(-sb / 240.0) * smoothstep(0.44, 0.58, nG);
	}
	float lam  = 14.0 + 10.0 * sp;
	float spA  = max(sp, 0.55);     // [v2] a rowboat at 75 u/s still throws a readable V
	float envA = exp(-(xa * xa) / (aw * aw)) * exp(-sb / (520.0 * spA + 120.0)) * spA * bK;
	float aaA  = 1.0 - smoothstep(lam * 0.2, lam * 0.45, fpx);
	vec2  g    = -dir * 0.94 + prp * (l < 0.0 ? -0.34 : 0.34);
	vec2  n    = g * (0.95 * envA * aaA * cos(6.2831853 * dot(rel, g) / lam));
	// the disturbed water between the arms: strongest on the arms and down the middle, gone toward the open V
	float inV  = 1.0 - smoothstep(arm * 0.55, arm * 1.05, al);
	float cw   = beam * 0.75 + 0.06 * max(s, 0.0);
	float cen  = (1.0 - smoothstep(cw * 0.6, cw, al)) * step(0.0, s) * exp(-s / (320.0 * spA + 60.0));
	float vee  = inV * step(0.0, s) * exp(-s / (220.0 * spA + 60.0)) * 0.45;
	// bow wave: a short arc pushed ahead of the stem and peeling off along both sides
	vec2  bq   = rel - dir * beam * 1.15;
	float bd   = length(bq);
	float bx   = (bd - beam * 0.75) / (6.0 + 4.0 * spA);
	float bow  = exp(-bx * bx) * smoothstep(-0.3, 0.4, dot(bq, dir) / max(bd, 0.001) + 0.2) * spA;
	n += bq / max(bd, 0.5) * (0.45 * bow * aaA * cos(6.2831853 * (bd - beam * 0.75) / 9.0));
	float foam = (cen * min(1.1 * spA, 1.0) * 0.85 + envA * (1.0 - smoothstep(0.0, 420.0, sb)) * 0.75 + vee + bow * 0.8) * 1.6;     // [v3] reads on the t1l3 night ride
	return vec4(n * bS, clamp(foam, 0.0, 1.0) * bS, cen * bS);
}

// [2026-11-13, user: 'take another stab at the shore waves'] ONE SWELL TRAIN ARRIVING AT OMAHA BEACH, analytic and
// per pixel (the sheets have 64 vertices: nothing can be displaced, so the relief is shading + foam, which this pass
// can do and the old shader-stage attempts could not - they had no normals and a zenith sun, bug-2524/2525).
// [omahawater] smooth (quintic) texel interpolation for a noise lookup that is MAGNIFIED and then thresholded: plain
// bilinear gives the threshold line a corner at every texel (foam and blood with diamond-shaped edges)
vec2 HzmSm(vec2 uv)
{
	uv = uv * 256.0 + 0.5;
	vec2 i = floor(uv);
	vec2 f = uv - i;
	f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
	return (i + f - 0.5) / 256.0;
}

// [omahawater] one blood cloud at q: it spreads with the root of its age, is drawn out along the shore and carried
// down it (1.4 u/s, the same drift tr_hzm_water.c merges new wounds by), and thins as it grows
// [2026-12-21, coordinator: 'too much and too bright'] the default cloud is small: dense within a body length of the man
// it comes from (72 u), a thin tint round that, nothing beyond three body lengths, thinner with every second and gone in
// under a minute. strong (r_hzmWaterBlood 2) = the wide cloud of the 2026-12-21 stills, kept for comparison.
float HzmBlood(vec4 b, vec2 q, vec2 wsp, bool strong)
{
	if (b.w <= 0.0)
		return 0.0;
	q += wsp * min(0.35 + b.z / 12.0, 1.0);     // the wash draws a cloud out over its first seconds (wsp: main)
	if (strong)
	{
		float rs = 20.0 + 30.0 * sqrt(b.z);
		vec2  ds = (q - b.xy - vec2(1.4 * b.z, 0.0)) * vec2(0.62, 1.0) / rs;
		return min(b.w, 1.5) * exp(-dot(ds, ds) * 1.7) * min(b.z * 1.5, 1.0) * (1.0 - smoothstep(50.0, 80.0, b.z)) * pow(20.0 / rs, 0.42);
	}
	return 0.0;     // the default cloud: HzmBloodB
}

// [2026-12-22, coordinator: 'far too much'] THE DEFAULT CLOUD, ON A BUDGET. Nothing of it lies further than R from its
// centre, wisps included: R = 36 u at 3 s, 52 at 10 s, 72 from 25 s on (1 / 1.5 / 2 body lengths across at most), and it
// does not grow when the body is hit again (b.z is the cloud's true age; b.w = 0.7 one wound .. 1 a body bled out,
// times the fade, tr_hzm_water.c). Inside R the wash tears it (wA: sideways, wS: strips drawn out along the wash, sw:
// the swell carries it to and fro), all in proportion to R, so a young cloud is torn no further than it is wide. A
// dense middle beside the wound (to about 0.35 R) and a thinner tint round it that the water shows through. Filmed
// 2026-12-22 (session s18) with a narrower profile (0.19 / 0.72, cut from 0.7 R, ramp to 1.15): the red seen from above
// was 0.5 / 0.75 / 0.85 body lengths across at 4 / 8 / 29 s, half the budget; widened to this.
float HzmBloodB(vec4 b, vec2 p, vec2 wA, float wS, float sw)
{
	if (b.w <= 0.0)
		return 0.0;
	float R  = min(17.0 + 11.0 * sqrt(b.z), 72.0);
	vec2  o  = p - b.xy - vec2(1.4 * b.z, 0.0);
	float tr = dot(o, o) / (R * R);
	if (tr >= 1.0)
		return 0.0;
	vec2  q  = o + wA * (1.8 * R) + vec2(0.0, (wS * 3.6 * min(0.35 + b.z / 12.0, 1.0) + sw * 0.125) * R);
	float d2 = dot(q, q) / (R * R);
	return b.w * (exp(-d2 / 0.37) + 0.30 * exp(-d2 / 1.4)) * min(b.z * 1.5, 1.0) * (1.0 - smoothstep(0.64, 1.0, tr));
}

// is q within reach of this cloud at all (its spread, the 85 u the wash tears it by)? No exp, no texture: the test that
// keeps the blood maths off every other pixel of the sea
bool HzmBloodNear(vec4 b, vec2 q, bool strong)
{
	if (b.w <= 0.0)
		return false;
	float r = strong ? 2.7 * (20.0 + 30.0 * sqrt(b.z)) + 90.0 : 73.0;     // the default cloud ends at R <= 72 (HzmBloodB)
	vec2  d = q - b.xy - vec2(1.4 * b.z, 0.0);
	return dot(d, d) < r * r;
}

// d = seaward distance from the still-water edge, h = d * slope. Shallow-water travel time tau = 2 sqrt(d / (g s)), so
// crests slow and bunch up as they come in, and the phase stays continuous from the open sea to the edge. Height
// shoals by Green's law (h^-1/4) until it reaches 0.78 h, where it breaks and runs on as a bore of ~0.55 h. Before the
// break the crest steepens and leans shoreward; at the break a spilling lip, after it white water on the front face
// with a trail behind. Per-wave random height (hash of the wave index) and an along-shore swell envelope keep sets
// irregular. Returns (height, d height / d d, crest foam, trailing foam).
// [omahawater 2026-12-20] HzmSurfTau is the travel time on its own: the swash on the sand (main) is timed by the same
// clock, so the run-up starts when this train's bore reaches the waterline. All trains share one tau (shallow water is
// not dispersive): the 12.5 s train makes every other wave a bigger one, the half-phase one a small wave between.
float HzmSurfTau(float d, float sl)
{
	return 2.0 * sqrt((max(d, 0.0) + 30.0) / (386.0 * sl));
}
// debug (r_hzmWaterSurfDbg, u_HzmFx1.z): 1 = this part is drawn, 0 = its bit is set. 1 the lip of a crest about to break,
// 2 the white front of a broken one, 4 the white water trailing behind it, 8 the run-up foam (edge and lace), 16 the foam
// line left on the sand, 32 the wave slope in the lighting, 64 all surf foam, 128 the whole surf zone, 256 the cell pattern
// in the foam, 512 the stretches that run ahead or behind in the shallows, 1024 the breaking in staggered bands, 2048 the
// second wave train (12.5 s), 4096 the third (6.25 s, half a period on). Outside the surf zone's own drawing: 8192 the
// whitecaps on the swell crests, 16384 the light and dark of the swell on the water's body
float HzmDbgOff(float bit)
{
	return (mod(floor(u_HzmFx1.z / bit), 2.0) >= 1.0) ? 0.0 : 1.0;
}
// [omahawater, swell as real height] the last train looked at: x = distance from its crest in wave fractions (< 0 = in front),
// y = broken 0..1, z = how near to breaking, w = its random number; hzmSwDx = the slope of its height along the shore
vec4  hzmSwTr;
float hzmSwDx;
vec4  hzmSwBr;     // the phases of its height along the crest, and its nearness to breaking without that height (> 1 = broken)
float hzmSwBq;     // ... the fourth of the phases
// the three patterns the foam a wave leaves is torn with (1: bent, its cells have straight borders; 2: drawn out along the run
// of the water; 3: small and round)
vec3 HzmTear(vec2 P, float t)
{
	float nB1  = texture2D(u_HzmFloeMap, HzmSm(P / vec2(205.0, 162.0) + vec2(0.003, 0.006) * t + vec2(0.085 * sin(P.y / 19.0 + 0.7 * sin(P.x / 31.0)), 0.085 * sin(P.x / 23.0 + 1.9)))).b;
	float nB2  = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 58.0 + nB1 * 2.2, P.y / 210.0 + 0.006 * t))).r;
	float nB3  = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x * 0.8660 - P.y * 0.5, P.x * 0.5 + P.y * 0.8660) / 71.0 + vec2(nB1, -nB1) * 0.7 + vec2(-0.004, 0.006) * t)).g;
	return vec3(nB1, nB2, nB3);
}
vec4 HzmSurfTrain(float x, float d, float tau, float T, float amp, float seed, float t, float sl, float env)
{
	float dd    = max(d, 0.0) + 30.0;
	float h     = dd * sl;
	float c     = sqrt(386.0 * h);
	float ph    = (t + tau) / T + seed;
	// [omahawater 2026-12-22] THE SWELL AS REAL HEIGHT (u_HzmFx1.w != 0; hzmwater_vp displaces the surface by
	// qcommon/hzm_swell.h): the wave index changes in the trough, not at the crest (a wave's height stepped across its
	// own crest line - nothing to see in the lighting, a cliff in the geometry), and the per-wave height is a rational
	// sequence a CPU and a graphics card agree on, repeating with the 1000 s clock (160 or 80 waves)
	bool  swl   = u_HzmFx1.w != 0.0;
	float n     = swl ? floor(ph + 0.5) : floor(ph);
	float p     = ph - floor(ph);
	float per   = (T > 10.0) ? 80.0 : 160.0;
	float rnd   = swl ? fract((n - per * floor(n / per)) * (31.0 / 80.0) + seed * 0.377 + 0.25) : fract(sin(n * 12.9898 + seed * 78.233) * 43758.5453);
	float crv   = 1.0;
	float crd   = 0.0;
	hzmSwBr = vec4(0.0);
	hzmSwBq = 0.0;
	vec2  offS  = vec2(0.0);     // HzmSwell_Off: how far this wave's crest runs behind its own place here, and its slope along x
	if (swl)
	{
		// HzmSwell_Crv: each wave's height goes up and down along its crest
		float nn  = n - per * floor(n / per);
		vec3  cph = 6.2831853 * fract(vec3(nn * (13.0 / 80.0) + seed * 0.7, nn * (27.0 / 80.0) + 0.3, nn * (51.0 / 80.0) + 0.6)) + x * vec3(1.0 / 97.0, 1.0 / 57.0, 1.0 / 33.0);
		hzmSwBr.xyz = cph;
		vec3  oph = 6.2831853 * fract(vec3(nn * (33.0 / 80.0) + 0.1, nn * (19.0 / 80.0) + seed * 0.7 + 0.15, nn * (37.0 / 80.0) + 0.45)) + x * vec3(1.0 / 211.0, 1.0 / 83.0, 1.0 / 41.0);
		hzmSwBq = oph.x;
		crv = 1.0 + 0.22 * sin(cph.x) + 0.17 * sin(cph.y) + 0.10 * sin(cph.z) + 0.18 * sin(oph.x);
		crd = 0.22 / 97.0 * cos(cph.x) + 0.17 / 57.0 * cos(cph.y) + 0.10 / 33.0 * cos(cph.z) + 0.18 / 211.0 * cos(oph.x);
		offS = 6.25 / T * vec2(0.034 * sin(oph.y) + 0.018 * sin(oph.z), 0.034 / 83.0 * cos(oph.y) + 0.018 / 41.0 * cos(oph.z));
	}
	float Hs    = amp * (0.55 + 0.9 * rnd) * env * crv * pow(60.0 / max(h, 3.0), 0.25);
	float Hb    = 0.78 * h + 1.0;
	float r     = Hs / Hb;
	hzmSwBr.w = r / crv;
	float brk   = smoothstep(0.92, 1.12, r);
	float brkH  = swl ? smoothstep(0.86, 1.50, r) : brk;     // the height gives way over a longer run than the foam
	float H     = mix(Hs, (0.55 * h + 1.0) * (0.3 + 0.7 * crv), brkH);
	float stp   = clamp(r, 0.0, 1.1);
	// crest at p = 0 / 1; p rises seaward, so the shoreward FRONT is p -> 1. Lean the crest forward as it steepens.
	float q     = p + (0.10 + 0.10 * brk) * stp * sin(6.2831853 * p);
	float e     = 0.01;
	float sh    = 1.0 + 3.0 * stp;
	float f0    = pow(0.5 + 0.5 * cos(6.2831853 * q), sh);
	float fa    = pow(0.5 + 0.5 * cos(6.2831853 * (q + e)), sh);
	float fb    = pow(0.5 + 0.5 * cos(6.2831853 * (q - e)), sh);
	float dfdd  = (fa - fb) / (2.0 * e) / (c * T);
	float a     = (p > 0.5) ? p - 1.0 : p;     // signed distance from the crest in wave fractions; < 0 = in front of it
	float shX   = 0.0;
	if (swl)
	{
		// HzmSwell_Shape: a steep front and a long round back, and its slope
		float wO = 1.0 - 4.0 * a * a;
		float dO = 1.0 - 8.0 * a * offS.x;
		a += offS.x * wO;
		float A = (a < 0.0) ? 1.0 + 6.5 * stp : 1.0 + 2.0 * stp;
		float X = min(2.0 * abs(a), 1.0);
		float D = 1.0 + (A - 1.0) * X;
		float Y = X * A / D;
		f0   = 0.5 + 0.5 * cos(3.14159265 * Y);
		float dF = ((a < 0.0) ? 3.14159265 : -3.14159265) * sin(3.14159265 * Y) * A / (D * D);
		dfdd = dF * dO / (c * T);
		shX  = dF * wO * offS.y;
	}
	float lip   = smoothstep(0.80, 1.0, stp) * (1.0 - brk) * exp(-(a + 0.02) * (a + 0.02) / 0.0009);
	float front = brk * smoothstep(-0.060, -0.02, a) * (1.0 - smoothstep(0.02, 0.17, a));
	float white = brk * smoothstep(-0.07, -0.015, a) * exp(-max(a, 0.0) * (10.0 - 4.0 * rnd)) * (0.55 + 0.45 * rnd);     // dying away behind the crest
	float hgt   = H * (f0 - 0.35);
	if (swl)
	{
		// the trough level is the mean wave's, whatever this wave's own height: continuous where the index changes
		float Hsm = amp * env * pow(60.0 / max(h, 3.0), 0.25);
		hgt = H * f0 - 0.35 * mix(Hsm, 0.55 * h + 1.0, smoothstep(0.92, 1.12, Hsm / Hb));
	}
	hzmSwTr = vec4(a, brk, stp, rnd);
	hzmSwDx = H * (f0 * crd * mix(1.0 / crv, 0.7 / (0.3 + 0.7 * crv), brkH) + shX);
	return vec4(hgt, H * dfdd, max(lip * HzmDbgOff(1.0), front * HzmDbgOff(2.0)), white * HzmDbgOff(4.0));
}

// [2026-11-13] rain rings: one drop per cell of a jittered grid, each on its own clock; the ring never leaves its cell
vec2 HzmRainRing(vec2 p, float cell, float seed, float t)
{
	vec2  id  = floor(p / cell);
	vec2  f   = p - id * cell;
	float h1  = fract(sin(dot(id, vec2(12.9898, 78.233)) + seed) * 43758.5453);
	float h2  = fract(sin(dot(id, vec2(39.3468, 11.135)) + seed * 1.7) * 24634.6345);
	vec2  c   = (0.3 + 0.4 * vec2(h1, h2)) * cell;
	float a   = fract(t * (0.8 + 0.5 * h2) + h1 * 7.3);
	vec2  dd  = f - c;
	float r   = length(dd);
	float x   = r - a * 0.27 * cell;
	float env = exp(-(x * x) / (1.0 + 6.0 * a * a)) * (1.0 - a) * (1.0 - a);
	return dd / max(r, 0.05) * (env * cos(6.2831853 * x / 2.6));
}

void main()
{
	vec3  P    = var_Position;
	float fwY  = fwidth(P.y);     // [omahawater] world units of beach depth per pixel (the swash edge widens with it)
	vec3  gN   = cross(dFdx(P), dFdy(P));     // [omahawater] the face's own normal (before any branch: derivatives need the whole quad)
	vec3  V    = u_ViewOrigin - P;
	float dist = max(length(V), 0.001);
	vec3  E    = V / dist;

	// two world-space ripple layers (continuous across faces: no seams by construction), faded out with range
	float fade = 1.0 - smoothstep(350.0, 1300.0, dist);
	float amp1 = 0.55 * fade;
	float amp2 = amp1 * 0.7;
	float t    = u_HzmWater.y;
	vec3  s1   = texture2D(u_HzmRippleMap, P.xy / 384.0 + vec2(0.012, 0.006) * t).xyz * 2.0 - vec3(1.0);
	vec3  s2   = texture2D(u_HzmRippleMap, (P.xy + vec2(37.0, -91.0)) / 144.0 + vec2(-0.018, 0.011) * t).xyz * 2.0 - vec3(1.0);
	float lmg  = 1.0;
	float lmb  = 1.0;
	if (u_HzmWater.z > 0.0)
	{
		// no glint in the water's own baked shadow; relative to this shader's brightest water on the map
		float lum = dot(texture2D(u_LightMap, var_LightTex).rgb, vec3(0.299, 0.587, 0.114));
		lmg = smoothstep(0.45 * u_HzmWater.z, 0.85 * u_HzmWater.z, lum);
		lmb = clamp(lum / u_HzmWater.z, 0.0, 1.0);     // [waterfix] how lit this water is: dims the blocked-ray stand-in
	}
	if (u_HzmFx2.x > 0.5 && P.y < u_HzmFx2.y - 1450.0)
	{
		// [omahawater] the open sea off the beach has no baked light to obey: the heaving sea mesh has no lightmap, the flat
		// sea brush under it has one, and where the mesh is cut out (over every landing craft's well - also the sunk
		// one's) the brush showed through a shade darker: a dark slick the shape of the wreck.
		lmg = 1.0;
		lmb = 1.0;
	}

	// [waterfix 2026-10-05] where the reflected sky is blocked. This used a Gaussian-blurred (sigma 48 u) copy of the
	// height map tested straight up: blurring HEIGHTS raised every bank and quay wall over the water beside it, so the
	// reflection died along canals and near banks and only open water kept it, and the fade traced each wall's outline.
	// Now the reflected ray itself is marched through the map's BLURRED channel (g, sigma 40 u: on the sharp raster
	// each tap drew a ruled line parallel to every wall it crossed) at 40, 140 and 380 u, wide soft compares: under a roof
	// or a bridge, toward a hull or the far quay wall the water shows its own colour (what it would mirror there is
	// scenery, not sky); open water beside a bank keeps its sky. The ray takes a quarter of the ripple tilt, so the edge
	// of a mirrored wall is gently broken up the way a real one is, never a ruled line. Fetched before the discard.
	vec3  Rg  = reflect(-E, normalize(vec3((s1.xy * amp1 + s2.xy * amp2) * 0.25, 1.0)));
	float sk  = 1.0;
	if (u_HzmWetOccZ.y > 0.0 && u_HzmFx2.x < 0.5)     // [omahawater] not on the beach: its open sea mirrors the sky
	{
		vec2  uv = u_HzmWetOcc.zw;
		// relative to the blurred height over the water point itself: a bank's blur lift beside the water does not
		// block a ray that runs away from the bank
		float h0 = max(texture2D(u_HzmOccMap, (P.xy - u_HzmWetOcc.xy) * uv).g * u_HzmWetOccZ.y + u_HzmWetOccZ.x, P.z);
		float ha = texture2D(u_HzmOccMap, (P.xy + Rg.xy * 40.0 - u_HzmWetOcc.xy) * uv).g * u_HzmWetOccZ.y + u_HzmWetOccZ.x;
		float hb = texture2D(u_HzmOccMap, (P.xy + Rg.xy * 140.0 - u_HzmWetOcc.xy) * uv).g * u_HzmWetOccZ.y + u_HzmWetOccZ.x;
		float hc = texture2D(u_HzmOccMap, (P.xy + Rg.xy * 380.0 - u_HzmWetOcc.xy) * uv).g * u_HzmWetOccZ.y + u_HzmWetOccZ.x;
		sk = (1.0 - 0.8 * smoothstep(8.0, 60.0, ha - h0 - Rg.z * 40.0))
		   * (1.0 - 0.8 * smoothstep(12.0, 100.0, hb - h0 - Rg.z * 140.0))
		   * (1.0 - 0.8 * smoothstep(20.0, 160.0, hc - h0 - Rg.z * 380.0));
	}
	float e   = sk;

	// horizontal, from above only: sloped or vertical 'water' faces and cull-none undersides get nothing
	// which side of the water the eye is on. The beach sheet slopes up the sand (41 u in 1392): a low eye in the swash is
	// ABOVE the sheet yet lower than its far up-slope pixels, so 'eye z < pixel z' called those seen from below (they
	// were discarded: the top of the wash vanished for a prone man). On the beach the face's own plane decides.
	bool hzmUnder = (u_HzmFx2.x > 0.5) ? (dot((gN.z < 0.0) ? -gN : gN, V) < 0.0) : (u_ViewOrigin.z < P.z);
	// [omahawater 2026-12-22] what stands in the surf (tr_hzm_water.c HZM_ObsBuild): r near it, g the streak behind it, b a hull's
	// lee, a the edge of a hull's well (< 0.5 inside). No water is drawn inside a grounded boat or one under way
	vec4 obS = vec4(0.0, 0.0, 0.0, 1.0);
	if (u_HzmFx2.x > 0.5 && u_HzmFx1.w != 0.0 && u_HzmFar0.x < 0.5)
	{
		vec2 obU = (P.xy + vec2(4608.0, 2776.0)) / vec2(9216.0, 2048.0);
		if (obU.x > 0.0 && obU.x < 1.0 && obU.y > 0.0 && obU.y < 1.0)
			obS = texture2D(u_HzmQuayMap, obU);
		vec2 bA = P.xy - u_HzmBoat0.xy, bB = P.xy - u_HzmBoat2.xy;
		if (obS.a < 0.5
		    || (u_HzmBoat0.w > 0.0 && u_HzmBoat1.z > 40.0 && abs(dot(bA, u_HzmBoat1.xy) + 9.0) < 271.0 && abs(bA.x * u_HzmBoat1.y - bA.y * u_HzmBoat1.x) < 82.0 && u_HzmBoat0.z > P.z - 110.0)
		    || (u_HzmBoat2.w > 0.0 && u_HzmBoat3.z > 40.0 && abs(dot(bB, u_HzmBoat3.xy) + 9.0) < 271.0 && abs(bB.x * u_HzmBoat3.y - bB.y * u_HzmBoat3.x) < 82.0 && u_HzmBoat2.z > P.z - 110.0))
			discard;
	}
	if (((u_HzmFx0.z > 0.5) ? var_NormalUp : var_NormalZ) < 0.7 || (hzmUnder && !(u_HzmFx2.x > 0.5 && u_HzmFx1.y > 0.5 && u_HzmFar0.x < 0.5)))     // [omahawater] the reworked Omaha sea: by direction (its mesh's normals are short)
	{
		discard;
	}
	if (hzmUnder)
	{
		// [omahawater, phase 3] THE SURFACE FROM BELOW (the beach, r_hzmWaterBelow). Looking up through water there is a
		// bright window overhead (Snell's: within ~48 degrees of straight up the world above shows, bent by the waves) and
		// beyond that angle the surface is a mirror of the water under it: dark, the swell and the chop moving across it.
		// So what stands above the water is NOT seen through the sheet at a shallow angle - the painted sheet showed it,
		// as pale shapes brighter than anything under water.
		vec2  rn   = s1.xy * 0.55 + s2.xy * 0.40 + 0.7 * (texture2D(u_HzmFloeMap, HzmSm(P.xy / 310.0 + vec2(0.004, 0.021) * t)).rg - vec2(0.5));
		float cu   = clamp(-E.z + dot(rn, E.xy) * 0.35, 0.0, 1.0);     // how steeply up the eye looks, tilted by the waves
		float win  = smoothstep(0.62, 0.72, cu);
		vec3  murk = vec3(0.17, 0.30, 0.28);
		float sw6  = sin(6.2831853 * (t / 6.25 - P.y / 440.0));
		vec3  sky  = mix(u_HzmWetSkyH.rgb, u_HzmWetSkyZ.rgb, 0.6);
		// the mirror is never flat: every wave face tilted toward the window throws a streak of sky light down
		float fac  = smoothstep(0.34, 0.66, clamp(-E.z + dot(rn, E.xy) * 1.25 + 0.30, 0.0, 1.0) + 0.5 * (rn.y + rn.x * 0.6));
		// (the ripple normals mip away at a low angle: half under the surface the mirror was one flat tone. Swell-sized light
		// and dark, slow, hold at any distance)
		float big  = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 2900.0 + 0.004 * t, P.y / 1300.0 - 0.011 * t))).g + 0.5 * texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 1100.0, P.y / 520.0 - 0.017 * t) + vec2(0.37, 0.11))).r - 0.75;
		fac = clamp(fac + 0.9 * big, 0.0, 1.0);
		// (and wave-sized streaks lying along the shore, running in with the swell: the surface reads as a surface)
		float mid  = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 760.0 + 0.002 * t, P.y / 150.0 - 0.035 * t))).b - 0.5;
		fac = clamp(fac + 0.5 * mid, 0.0, 1.0);
		vec3  mir  = murk * clamp(0.74 + 0.50 * clamp(rn.y * 1.5 + rn.x * 0.8, -0.6, 1.0) + 0.22 * sw6 + 0.85 * big + 0.55 * mid, 0.22, 1.75) + sky * 0.19 * fac;
		vec3  thr  = sky;
		if (u_HzmCont2.w > 0.5)
		{
			thr = texture2D(u_HzmSceneColor, clamp(gl_FragCoord.xy * u_HzmCont3.zw + rn * 0.035, vec2(0.002), vec2(0.998))).rgb;
		}
		vec3  ucol = mix(mir, thr * vec3(0.64, 0.92, 0.88), win) + sky * 0.10 * smoothstep(0.54, 0.64, cu) * (1.0 - win);     // a pale rim at the window's edge
		if (u_HzmCont2.w > 0.5)
		{
			// what stands in the water close behind the surface (an obstacle, a man, a hull) stays a dark shape in the mirror, out
			// to the range the painted underside showed it: the surface has its own depth now and would hide it altogether
			float zsU = texelFetch(u_HzmDepthMap, ivec2(gl_FragCoord.xy), 0).r;
			float dnU = u_HzmCont3.y / (u_HzmCont3.x + (2.0 * zsU - 1.0));
			float gpU = dnU - dot(P - u_ViewOrigin, u_HzmCont0.xyz);
			float sil = (zsU < 0.9999) ? (1.0 - smoothstep(160.0, 900.0, gpU)) * (1.0 - smoothstep(700.0, 1500.0, dnU)) * (1.0 - win) : 0.0;
			ucol = mix(ucol, texelFetch(u_HzmSceneColor, ivec2(gl_FragCoord.xy), 0).rgb * vec3(0.20, 0.30, 0.27) + murk * 0.10, 0.88 * sil);
		}
		if (u_HzmFx2.w > 1.5)
		{
			float ub = HzmBlood(u_HzmBlood0, P.xy, vec2(0.0), true) + HzmBlood(u_HzmBlood1, P.xy, vec2(0.0), true) + HzmBlood(u_HzmBlood2, P.xy, vec2(0.0), true)
			         + HzmBlood(u_HzmBlood3, P.xy, vec2(0.0), true) + HzmBlood(u_HzmBlood4, P.xy, vec2(0.0), true) + HzmBlood(u_HzmBlood5, P.xy, vec2(0.0), true);
			ucol = mix(ucol, vec3(0.150, 0.012, 0.010) * (0.6 + 0.8 * win), min(ub * 0.9, 0.85));     // a cloud of blood overhead (the strong comparison look)
		}
		else if (u_HzmFx2.w > 0.0
		         && (HzmBloodNear(u_HzmBlood0, P.xy, false) || HzmBloodNear(u_HzmBlood1, P.xy, false) || HzmBloodNear(u_HzmBlood2, P.xy, false)
		             || HzmBloodNear(u_HzmBlood3, P.xy, false) || HzmBloodNear(u_HzmBlood4, P.xy, false) || HzmBloodNear(u_HzmBlood5, P.xy, false)))
		{
			// [2026-12-22, coordinator] A CLOUD OF BLOOD OVERHEAD, THE DEFAULT LOOK. Since the cloud went on its budget
			// (HzmBloodB) this block still called HzmBlood, which returns 0 for the default cloud: from under water a cloud
			// on the surface did not show at all (dc21: stills with and without blood identical to the pixel). It is the
			// top side's own cloud - the same noise, the same budget (nothing beyond R, the stronger of two clouds, never
			// their sum, thin outside the core) - as a stain on what the underside shows: the light through it loses
			// its green and blue, a little dark red is added. Nothing in the water column.
			float bn = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 1100.0 + 0.003 * t, P.y / 420.0 + 0.19))).r + 0.5 * texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 330.0, P.y / 170.0 - 0.006 * t))).g - 0.25;
			vec3  nA = texture2D(u_HzmFloeMap, HzmSm(P.xy / 290.0 + vec2(0.002, 0.005) * t)).rgb;
			vec2  wA = clamp(nA.gb - vec2(0.5), -0.22, 0.22);
			vec3  nS = texture2D(u_HzmFloeMap, vec2((P.x + wA.x * 130.0) / 130.0 + 0.004 * t, (P.y + wA.y * 130.0) / 560.0 + 0.37 - 0.002 * t), 3.0).rgb;
			float wS = clamp(nS.r - 0.5, -0.14, 0.14);
			float swB = sin(6.2832 * t / 6.25 + P.y / 110.0);
			float bW = (0.50 + 0.80 * smoothstep(0.40, 0.60, nS.g)) / 0.95;
			float bE = 0.035 * (1.0 + clamp(nA.r - 0.5, -0.22, 0.22) * 7.3);
			float bm = max(max(max(HzmBloodB(u_HzmBlood0, P.xy, wA, wS, swB), HzmBloodB(u_HzmBlood1, P.xy, wA, wS, swB)),
			                   max(HzmBloodB(u_HzmBlood2, P.xy, wA, wS, swB), HzmBloodB(u_HzmBlood3, P.xy, wA, wS, swB))),
			               max(HzmBloodB(u_HzmBlood4, P.xy, wA, wS, swB), HzmBloodB(u_HzmBlood5, P.xy, wA, wS, swB)));
			float uk = min(smoothstep(0.03, 1.35, bm * bW * (0.45 + bn) - bE) * 0.80 * 1.2, 1.0) * min(u_HzmFx2.w, 1.0);
			ucol = mix(ucol, ucol * vec3(0.60, 0.13, 0.10) + vec3(0.060, 0.005, 0.004) * (0.6 + 0.8 * win), uk);
		}
		if (u_HzmCont2.w > 0.5)
		{
			// the shafts of light the under-water pass draws against far murk: the surface now has its own depth, so they are
			// drawn here where the surface fills the frame (slow vertical bands, strongest toward the top of the view)
			vec2  suv = gl_FragCoord.xy * u_HzmCont3.zw;
			float shf = smoothstep(0.50, 0.86, texture2D(u_HzmFloeMap, HzmSm(vec2(suv.x * 1.5 - t * 0.012, 0.37 + t * 0.003))).r) * smoothstep(0.05, 0.90, suv.y);
			ucol += shf * vec3(0.10, 0.14, 0.13) * (1.0 - 0.6 * win);
		}
		gl_FragColor = vec4(ucol, 1.0) * u_HzmWater.x;
		return;
	}
	// FAR WATER PLANE (tr_hzm_water.c RB_HZMWaterFar): a sheet at the waterline out to the far plane, so a sea or river
	// does not stop where its brush stops. Inside the map it is drawn only where the mask says the sea reaches: open
	// cells and cells whose ground lies under the waterline, CONNECTED to the real water (a flood fill at map load) - a
	// dry dock or a low street behind a wall stays dry. Outside the map it is drawn everywhere. It fades out before the
	// far plane so its end is never a line.
	float farK = 1.0;
	if (u_HzmFar0.x > 0.5)
	{
		// [omahawater] the beach: never where the map has its own sea (u_HzmCold3 = its bounds). The far plane is drawn before
		// everything else of the water, so inside a landing craft - where the hull's mask keeps the real sea out - it was
		// the far plane that showed: pale water in the shape of the well and the ramp, the 'ghost outline' round the boats.
		if (u_HzmFx2.x > 0.5 && P.x > u_HzmCold3.x && P.x < u_HzmCold3.z && P.y > u_HzmCold3.y && P.y < u_HzmCold3.w)
		{
			discard;
		}
		if (u_HzmWetOccZ.y > 0.0)
		{
			vec2 ouv = (P.xy - u_HzmWetOcc.xy) * u_HzmWetOcc.zw;
			if (ouv.x > 0.0 && ouv.x < 1.0 && ouv.y > 0.0 && ouv.y < 1.0 && (u_HzmFar0.w > 1.5 || texture2D(u_HzmFarMap, ouv).r < 0.5))     // w 2 = Omaha: never inside the map
			{
				discard;
			}
		}
		// [omahawater] Omaha: the plane ends by its depth along the view, not by its distance from the eye. A ring of equal
		// distance on a level sea is an arc on screen (lower at the sides): from the bluff the sea's far edge sagged at the
		// frame corners. Equal depth is a level line - a horizon. (tr_hzm_water.c draws the quad wide enough for the corners.)
		farK = clamp((u_HzmFar0.y * 0.97 - ((u_HzmFar0.w > 1.5) ? dot(P - u_ViewOrigin, u_HzmCont0.xyz) : dist)) / (u_HzmFar0.y * 0.12), 0.0, 1.0);
		// G: the sea thinning out at a disc map's reach (1 everywhere else)
		if (u_HzmWetOccZ.y > 0.0 && u_HzmFar0.w < 1.5)
		{
			vec2 guv = (P.xy - u_HzmWetOcc.xy) * u_HzmWetOcc.zw;
			if (guv.x > 0.0 && guv.x < 1.0 && guv.y > 0.0 && guv.y < 1.0)
			{
				farK *= texture2D(u_HzmFarMap, guv).g;
			}
		}
	}


	// ---------------------------------------------------------------------------------------------------------------
	// ICE PRESET (frozenriver). Cracked thin ice: clear parts are dark cold blue, bubbles and cracks scatter white; the
	// BSP lightmap still lights it; fresnel sky reflection + normal-mapped glint; frost patches and a drift band along
	// the snow banks are cut out of the layer (alpha 0), so the retail snow texture shows through there. Two samples of
	// the same packed tile at 640 u and 1090 u (rotated) kill the repetition; the pack is textures/hzm/ice_pack
	// (R,G normal xy, B roughness, A colour luminance).
	// ---------------------------------------------------------------------------------------------------------------
	if (u_HzmCold0.x > 1.5 && u_HzmCold0.x < 2.5)
	{
		vec2  q   = P.xy;
		vec2  q2  = vec2(q.x * 0.8196 - q.y * 0.5729, q.x * 0.5729 + q.y * 0.8196) / 1090.0 + vec2(0.37, 0.11);
		vec4  pk1 = texture2D(u_HzmIceMap, q / 640.0);
		vec4  pk2 = texture2D(u_HzmIceMap, q2);
		float mac = texture2D(u_HzmFloeMap, q / 900.0).r;
		float w2  = clamp(0.5 + (mac - 0.5) * 3.0, 0.1, 0.9);
		float dd  = clamp(1.0 - dist / 3500.0, 0.15, 1.0);

		// frost: noise patches + a band where the BLURRED height map says a bank is close (open-sky maps only)
		float fn = texture2D(u_HzmFloeMap, q / 380.0 + vec2(0.31, 0.17)).g;
		float fm = clamp((fn - 0.60) * 5.0, 0.0, 1.0) * 0.6;
		if (u_HzmWetOccZ.y > 0.0)
		{
			float hb = texture2D(u_HzmOccMap, (P.xy - u_HzmWetOcc.xy) * u_HzmWetOcc.zw).g * u_HzmWetOccZ.y + u_HzmWetOccZ.x;
			fm = max(fm, smoothstep(8.0, 70.0, hb - P.z));
		}
		if (fm >= 0.995)
		{
			discard;
		}

		vec2  nm   = mix(pk1.xy, pk2.xy, w2) * 2.0 - vec2(1.0);
		float rgh  = clamp(mix(pk1.z, pk2.z, w2) * 0.55 + 0.10, 0.05, 1.0);
		float lum  = mix(pk1.w, pk2.w, w2);
		float kk   = pow(clamp((lum - 0.18) / 0.55, 0.0, 1.0), 1.1);
		vec3  alb  = mix(u_HzmCold1.rgb, u_HzmCold2.rgb, kk);
		vec3  Ni   = normalize(vec3(nm * 1.8 * dd, 1.0));
		float ndvI = max(dot(Ni, E), 0.02);
		float Fi   = (0.04 + 0.96 * pow(1.0 - ndvI, 5.0)) * (1.0 - fm);

		vec3 Ri = reflect(-E, Ni);
		Ri.z = max(Ri.z, 0.03);
		Ri = normalize(Ri);
		vec3  envi  = mix(u_HzmWetSkyH.rgb, u_HzmWetSkyZ.rgb, smoothstep(0.0, 0.6, Ri.z));
		float hazeI = 0.0;
		float fI    = 0.0;
		if (u_GlobalFogColor.a > 0.0)
		{
			float zfi = (u_HzmSkyFog.w > 0.0) ? u_HzmSkyFog.w / max(Ri.z, 0.03)
			                                  : u_GlobalFogParams.y / min(u_GlobalFogParams.x + 1.0, -0.000001);
			hazeI = clamp(clamp((zfi - u_GlobalFogParams.z) * u_GlobalFogParams.w, 0.0, 1.0) * u_GlobalFogColor.a, 0.0, 1.0);
			float dpi = u_GlobalFogParams.y / min(u_GlobalFogParams.x + (2.0 * gl_FragCoord.z - 1.0), -0.000001);
			fI = clamp(clamp((dpi - u_GlobalFogParams.z) * u_GlobalFogParams.w, 0.0, 1.0) * u_GlobalFogColor.a, 0.0, 1.0);
		}
		envi = mix(envi, u_GlobalFogColor.rgb, hazeI);

		vec3  lmc  = (u_HzmWater.z > 0.0) ? texture2D(u_LightMap, var_LightTex).rgb * u_HzmCold4.z : vec3(0.5);
		vec3  diff = alb * lmc;

		vec3  Lsi  = u_HzmWetSun.xyz;
		vec3  Hsi  = normalize(Lsi + E);
		float ai   = max(0.0676, rgh * rgh * rgh * rgh) + (1.0 - dd) * 0.03 + 0.30 * hazeI;
		float nhi  = max(dot(Ni, Hsi), 0.0);
		float nli  = max(dot(Ni, Lsi), 0.0);
		float d2i  = nhi * nhi * (ai - 1.0) + 1.0;
		float gi   = ai / (3.14159265 * d2i * d2i) * Fi * nli / (4.0 * ndvI + 0.001) * 0.6;
		gi *= lmg * (1.0 - 0.4 * hazeI) * u_HzmWetSun.w * u_HzmWater.w;
		gi  = min(gi, 1.5);

		vec3  icol = diff * (1.0 - Fi) + envi * Fi + u_HzmWetSunCol.rgb * gi * 0.6;
		icol = mix(icol, u_GlobalFogColor.rgb, fI);
		float aI = (1.0 - fm) * u_HzmWater.x;
		gl_FragColor = vec4(icol * aI, aI);
		return;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// WATER PRESET (COLD HARBOUR). The GLSL twin of docs/proposals/kickoff_2026-10-18/ice_1025/tools/water_look.py:
	// body colour instead of the retail milk, three world-space swells + ripple-map chop, fresnel sky reflection with
	// the blocked-ray stand-in, the legacy anti-sparkle glint, and ice plates thickening toward the quay walls.
	// Premultiplied like the legacy path: rgb = colour * a, a = cover * master fade.
	// ---------------------------------------------------------------------------------------------------------------
	if (u_HzmCold0.x > 0.5 && (u_HzmCold0.x < 1.5 || u_HzmCold0.x > 2.5))     // every water preset; 2 = ICE has its own block above
	{
		const float TAU = 6.28318531;
		const float TW  = TAU / 1000.0;      // every phase speed below is a whole number of cycles per 1000 s: seamless wrap
		// five crossing wave trains: directions spread +-60 deg around the main one, wavelengths 230..900 u that are not
		// multiples of each other, amplitude modulated by a slow noise so no train runs unbroken to the horizon (that read as
		// radial light rays toward the camera). Every phase speed is a whole number of cycles per 1000 s.
		float cyw = cos(u_HzmCold6.x);
		float syw = sin(u_HzmCold6.x);
		vec2  d1 = vec2(0.93 * cyw - 0.37 * syw, 0.93 * syw + 0.37 * cyw);
		vec2  d2 = vec2(0.70 * cyw + 0.71 * syw, 0.70 * syw - 0.71 * cyw);
		vec2  d3 = vec2(0.75 * cyw - 0.66 * syw, 0.75 * syw + 0.66 * cyw);
		vec2  d4 = vec2(0.30 * cyw + 0.95 * syw, 0.30 * syw - 0.95 * cyw);
		vec2  d5 = vec2(0.43 * cyw - 0.90 * syw, 0.43 * syw + 0.90 * cyw);
		float am = 0.55 + 0.9 * texture2D(u_HzmFloeMap, P.xy / 3100.0 + vec2(0.44, 0.09)).r;      // 0.65 .. 1.15 around the mean
		float c1s = cos(TAU / 900.0 * dot(d1, P.xy) + 43.0 * TW * t);
		float c2s = cos(TAU / 610.0 * dot(d2, P.xy) + 67.0 * TW * t + 1.3);
		float c3s = cos(TAU / 430.0 * dot(d3, P.xy) + 95.0 * TW * t + 2.1);
		float c4s = cos(TAU / 300.0 * dot(d4, P.xy) + 131.0 * TW * t + 0.7);
		float c5s = cos(TAU / 230.0 * dot(d5, P.xy) + 173.0 * TW * t + 4.0);
		vec2  sw = d1 * (0.027 * c1s) + d2 * (0.019 * c2s * am) + d3 * (0.013 * c3s) + d4 * (0.009 * c4s * am) + d5 * (0.006 * c5s);
		sw *= -u_HzmCold0.z;
		float crest = 0.5 + 0.5 * (0.40 * c1s + 0.28 * c2s * am + 0.17 * c3s + 0.10 * c4s + 0.05 * c5s);
		// what lies BELOW this water pixel (the scene-depth snapshot holds the opaque scene; the water itself is not in it):
		// shallow water over a hull, a hedgehog, the seabed becomes see-through instead of a milky sheet over it
		vec2  suv    = gl_FragCoord.xy * u_HzmCont3.zw;
		float myD    = dot(P - u_ViewOrigin, u_HzmCont0.xyz);
		// the gun in the player's hands is in the depth picture too, squeezed into its first 30 % (nothing of the world is that
		// near). On a crest the water is under 30 u from the eye: the barrel read as a post and white blocks stood beside it
		float zGun   = (u_HzmFx1.w != 0.0) ? 0.301 : -1.0;
		float gapOwn = 1.0e4;
		float shallowK = 1.0;
		if (u_HzmCont2.w > 0.5)
		{
			float zs = texelFetch(u_HzmDepthMap, ivec2(gl_FragCoord.xy), 0).r;
			if (zs < 0.9999)
			{
				gapOwn = u_HzmCont3.y / (u_HzmCont3.x + (2.0 * zs - 1.0)) - myD;
				shallowK = mix(0.35, 1.0, smoothstep(10.0, 60.0, gapOwn));     // only things right at the surface show through; the seabed 100 u down must not make the sea transparent
			}
		}
		float calm  = smoothstep(0.45, 0.62, 0.5 + 0.28 * sin(P.x / 430.0 + 1.3) * sin(P.y / 390.0) + 0.22 * sin((P.x + P.y) / 610.0 + 0.4));
		float fadeC = clamp(1.0 - dist / 2600.0, 0.12, 1.0);
		// chop: the two legacy ripple layers + a third, larger and rotated one (no visible tile on calm water) and a
		// large-scale amplitude variation; rivers stretch the ripples along the water's own axis and drift them downstream
		vec2  chopv = s1.xy * 0.55 + s2.xy * 0.40;
		vec2  s3v   = texture2D(u_HzmRippleMap, vec2(P.x * 0.8660 - P.y * 0.5, P.x * 0.5 + P.y * 0.8660) / 1150.0 + vec2(0.031, -0.017) * t).xy * 2.0 - vec2(1.0);
		chopv += s3v * 0.45;
		float macro = texture2D(u_HzmFloeMap, P.xy / 2300.0 + vec2(0.13, 0.71)).r;
		float mm    = clamp(1.0 + (macro - 0.5) * 4.0, 0.5, 1.5);
		if (u_HzmCold6.z > 0.5)
		{
			vec2 fd  = u_HzmCold7.xy;
			vec2 fpp = vec2(-fd.y, fd.x);
			vec2 f1  = texture2D(u_HzmRippleMap, vec2(dot(P.xy, fd) / 1300.0 - 0.009 * t, dot(P.xy, fpp) / 240.0)).xy * 2.0 - vec2(1.0);
			vec2 f2  = texture2D(u_HzmRippleMap, vec2(dot(P.xy, fd) / 520.0 - 0.023 * t, dot(P.xy, fpp) / 130.0)).xy * 2.0 - vec2(1.0);
			chopv = f1 * 0.6 + f2 * 0.4;
		}
		vec2  ch    = chopv * 0.10 * u_HzmCold0.w * fadeC * mm * (1.0 - ((u_HzmCold0.x < 1.5) ? 0.6 : 0.0) * calm);     // oily slicks only in the cold harbour
		// [2026-11-13] water extras, item 5: impact rings, boat wakes, rain rings (u_HzmFx0.y = 0 leaves the water as it was)
		vec2  fxN    = vec2(0.0);
		vec2  chN    = vec2(0.0);     // the part of the chop that is only there close to the eye
		float fxFoam = 0.0;
		if (u_HzmFx2.x > 0.5)
		{
			// [omahawater] the beach draws no painted ripple layers any more: the chop itself has to read from the deck of
			// a landing craft - steeper, with two finer layers near the eye (faded out before they could shimmer)
			float nearB = 1.0 - smoothstep(350.0, 1300.0, dist);
			vec2  s4 = texture2D(u_HzmRippleMap, P.xy / 230.0 + vec2(0.021, 0.047) * t).xy * 2.0 - vec2(1.0);
			vec2  s5 = texture2D(u_HzmRippleMap, vec2(P.x * 0.8660 - P.y * 0.5, P.x * 0.5 + P.y * 0.8660) / 97.0 - vec2(0.050, 0.031) * t).xy * 2.0 - vec2(1.0);
			ch = ch * 2.3 + (s4 * 0.12 + s5 * 0.08) * nearB * mm;
			if (u_HzmFx1.w != 0.0 && dist < 320.0)
			{
				// the swell lifts the water to within a yard of the eye: two finer layers there, or the face of a wave is a blur
				vec2 s6 = texture2D(u_HzmRippleMap, vec2(P.x * 0.9396 + P.y * 0.3420, P.y * 0.9396 - P.x * 0.3420) / 41.0 + vec2(0.060, 0.110) * t).xy * 2.0 - vec2(1.0);
				vec2 s7 = texture2D(u_HzmRippleMap, vec2(P.x * 0.7660 - P.y * 0.6428, P.x * 0.6428 + P.y * 0.7660) / 17.0 - vec2(0.130, 0.090) * t).xy * 2.0 - vec2(1.0);
				chN = (s6 * 0.12 * (1.0 - smoothstep(120.0, 320.0, dist)) + s7 * 0.08 * (1.0 - smoothstep(50.0, 160.0, dist))) * mm;
				ch += chN;
			}
		}
		float calmW  = 0.0;
		if (u_HzmFx0.y > 0.5)
		{
			float fpx = max(myD, 1.0) / max(u_HzmCont4.x, 1.0);
			vec3  hr  = HzmHit(u_HzmHit0, P, fpx) + HzmHit(u_HzmHit1, P, fpx) + HzmHit(u_HzmHit2, P, fpx) + HzmHit(u_HzmHit3, P, fpx)
			          + HzmHit(u_HzmHit4, P, fpx) + HzmHit(u_HzmHit5, P, fpx) + HzmHit(u_HzmHit6, P, fpx) + HzmHit(u_HzmHit7, P, fpx);
			vec4  wa  = HzmWake(u_HzmBoat0, u_HzmBoat1, P, fpx, u_HzmFx2.x > 0.5);
			vec4  wb  = HzmWake(u_HzmBoat2, u_HzmBoat3, P, fpx, u_HzmFx2.x > 0.5);
			fxN    = hr.xy + (wa.xy + wb.xy) * ((u_HzmFx2.x > 0.5) ? 0.2 : 1.0);     // the beach: in the open swell the ruled wake stripes read as hatching
			calmW  = max(wa.w, wb.w);
			// foam broken up by two drifting noise layers, never a solid disc or band
			// two non-commensurate scales, one rotated: a small tile scale repeats visibly as a grid (seen in the first stills)
			vec2  qF  = vec2(P.x * 0.8660 - P.y * 0.5, P.x * 0.5 + P.y * 0.8660);
			float nFx = texture2D(u_HzmFloeMap, P.xy / 230.0 + vec2(0.013, -0.009) * t).g + texture2D(u_HzmFloeMap, qF / 97.0 + vec2(-0.011, 0.007) * t).b - 0.5;
			// [v2] wide, soft breakup: churn comes and goes in patches with soft edges, never a hard-edged blob
			fxFoam = clamp(max(hr.z, max(wa.z, wb.z)), 0.0, 1.0) * smoothstep(0.25, 0.75, nFx) * clamp(1.0 - dist / 3000.0, 0.0, 1.0);
			if (u_HzmFx0.w > 0.0)
			{
				// rain: only where the sky is open over this water (the rain-occlusion map's sharp heights)
				float shel = 0.0;
				if (u_HzmWetOccZ.y > 0.0)
				{
					float hs = texture2D(u_HzmOccMap, (P.xy - u_HzmWetOcc.xy) * u_HzmWetOcc.zw).r * u_HzmWetOccZ.y + u_HzmWetOccZ.x;
					shel = smoothstep(24.0, 64.0, hs - P.z);
				}
				float rk = u_HzmFx0.w * (1.0 - shel) * (1.0 - smoothstep(250.0, 650.0, dist)) * (1.0 - smoothstep(0.6, 1.3, fpx));
				if (rk > 0.0)
				{
					fxN += (HzmRainRing(P.xy, 23.0, 0.0, t) + HzmRainRing(P.xy + vec2(11.0, 5.0), 37.0, 3.1, t * 0.83)
					      + HzmRainRing(P.xy + vec2(-7.0, 17.0), 29.0, 7.7, t * 1.13)) * (0.75 * rk);
				}
			}
		}
		// [2026-11-13] Omaha surf zone (u_HzmFx2.x): swell trains shoaling and breaking on the beach.
		// [omahawater 2026-12-20] ONE period (6.25 s, the sea mesh's swell): a 12.5 s train on the same clock makes every
		// other wave the bigger one, a small one runs between. THE SWASH: where the bore reaches the waterline (Fb, seaward of
		// the sheet's land edge) the water runs up the sand and drains back - a ballistic front (fast up, slow down), as far
		// as that wave's height carries it, fingered by noise and never a ruled line. Landward of the front the pass draws
		// no water: only the sand it wetted (darker, glossy while fresh) and the foam line the run-up left.
		float surfF = 0.0;
		float surfK = 0.0;
		float swEta   = 0.0;      // the swell as real height: how high this water stands over its still level
		float swShade = 1.0;      // ... light and dark in its foam
		vec2  surfN = vec2(0.0);
		bool  beach  = u_HzmFx2.x > 0.5;
		float sd     = 1.0e5;     // seaward distance from the still-water edge
		float swCov  = 1.0;       // 0 landward of the swash front
		float swThin = 1.0;       // 0 at the front, 1 where the water has its depth
		float swWet  = 0.0;       // wet sand landward of the front
		float swShn  = 0.0;       // its sheen
		float swLeft = 0.0;       // the foam line left at the top of the run-up
		float surge  = 0.0;       // 1 as a crest passes (the foam collars pulse with it)
		float bldK   = 0.0;       // blood in this water (the froth over it turns pink)
		float swBack = 0.0;       // 1 = backwash on the sand (the lee side of a post is seaward)
		if (beach)
		{
			sd = (u_HzmFar0.x > 0.5) ? 1.0e5 : u_HzmFx2.y - P.y;     // the far plane is deep water
			// [omahawater] with the swell as real height the breakers' trains reach out to 3600 u (hzm_swell.h HZM_SWELL_FAR1)
			float farA = (u_HzmFx1.w != 0.0) ? 2000.0 : 1300.0;
			float farB = (u_HzmFx1.w != 0.0) ? 3600.0 : 2600.0;
			if (sd > -60.0 && sd < farB + 100.0 && HzmDbgOff(128.0) > 0.5)
			{
				float sl  = u_HzmFx2.z;
				// along the shore the crests arrive a little early or late: oblique, bowed, and never a ruled line
				// [omahawater 2026-12-22] with the swell as real height the delay is the analytic one of qcommon/hzm_swell.h
				// (three more sines in place of the noise row): the foam sits on the crest the geometry raises
				bool  swlM = u_HzmFx1.w != 0.0;
				float tauX = P.x * 0.00025 + 0.9 * sin(P.x / 1300.0) + 0.5 * sin(P.x / 570.0)
				           + (swlM ? 0.36 * sin(P.x / 431.0 + 1.3) + 0.24 * sin(P.x / 233.0 + 4.1) + 0.15 * sin(P.x / 127.0 + 2.2) + 0.07 * sin(P.x / 61.0 + 0.7)
				                   : 2.4 * (texture2D(u_HzmFloeMap, vec2(P.x / 2600.0, 0.47)).g - 0.5));
				// (tauX bends the crest line over hundreds of units; over the 300 u a wading man sees, the white water of a
				// bore had two dead-straight edges. In the shallows each stretch of some 100-250 u runs a little ahead or behind)
				float tauS = (texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 230.0, 0.19 + P.y / 2100.0))).r + 0.6 * texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 97.0 + 0.4, 0.71 + P.y / 1300.0))).g - 0.8) * 3.2 * (1.0 - smoothstep(250.0, 900.0, sd)) * HzmDbgOff(512.0) * (swlM ? 0.0 : 1.0);     // the noise is mean 0.5 sd 0.11: x 3.2 = about 0.4 s either way, 16 u of travel in the shallows (x 0.55 moved the edge 3 u: seen, still ruled)
				float tau = HzmSurfTau(sd, sl) + tauX + tauS;
				float en1 = swlM ? 1.0 + 0.09 * sin(P.x / 489.7 + 0.0816814 * t) : 0.70 + 0.60 * texture2D(u_HzmFloeMap, vec2(P.x / 3100.0 + 0.013 * t, 0.31)).r;
				float en2 = swlM ? 1.0 + 0.09 * sin(P.x / 367.0 - 0.0565487 * t + 2.0) : 0.70 + 0.60 * texture2D(u_HzmFloeMap, vec2(P.x / 2300.0 - 0.009 * t, 0.67)).g;
				vec4  w1  = HzmSurfTrain(P.x, sd, tau, 6.25, 21.0, 0.0, t, sl, en1);
				vec4  tr1 = hzmSwTr;
				vec4  br1 = hzmSwBr;
				float bq1 = hzmSwBq;
				float dxS = hzmSwDx;
				vec4  w2  = HzmSurfTrain(P.x, sd, tau, 12.5, 9.0, 0.0, t, sl, en2) * HzmDbgOff(2048.0);
				dxS += hzmSwDx;
				vec4  w3  = HzmSurfTrain(P.x, sd, tau, 6.25, 6.0, 0.5, t, sl, 0.5 * (en1 + en2)) * HzmDbgOff(4096.0);
				float aaS = 1.0 - smoothstep(2.5, 6.0, max(myD, 1.0) / max(u_HzmCont4.x, 1.0));
				surfK = 1.0 - smoothstep(farA, farB, sd);
				float qh  = fract((t + tau) / 6.25);
				qh = (qh > 0.5) ? qh - 1.0 : qh;
				surge = exp(-qh * qh / 0.012) * surfK;
				// white water: the crest and its front face stay whole, the trail behind is what the noise breaks up
				vec2  qS  = vec2(P.x * 0.8660 - P.y * 0.5, P.x * 0.5 + P.y * 0.8660);
				float nW0 = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 190.0, P.y / 470.0) + vec2(0.004, 0.011) * t)).b;
				float nW  = nW0 + texture2D(u_HzmFloeMap, HzmSm(vec2(qS.x / 70.0, qS.y / 150.0) + vec2(nW0, -nW0) * 0.8 + vec2(-0.006, 0.009) * t)).g - 0.5;     // streaked along the run of the water
				float edgeK = smoothstep(-30.0, 40.0, sd);     // landward of the still-water edge the trains have no travel time left
				// each wave breaks in stretches, at other places than the one before it: staggered bands, not one line along the whole beach
				// the ends of a stretch taper: the line thins, breaks up and fades over a long run, it does not stop like a brush stroke
				float bandM = mix(smoothstep(0.29, 0.53, texture2D(u_HzmFloeMap, vec2(P.x / 1500.0 + 0.37 * floor((t + tau) / 6.25 + 0.5), 0.61)).r + 0.05 * (nW - 0.5)), 1.0, 1.0 - smoothstep(120.0, 420.0, sd));
				bandM = mix(1.0, bandM, HzmDbgOff(1024.0));
				edgeK *= bandM;
				float core  = pow(clamp(w1.z + 0.5 * w2.z + 0.4 * w3.z, 0.0, 1.0), 1.0 + 2.5 * (1.0 - bandM)) * edgeK;
				core *= smoothstep(0.0, 0.30, core + 1.60 * (nW - 0.5));     // the thin edges of it ragged, the body of it whole
				float trail = clamp(w1.w + 0.30 * w2.w + 0.25 * w3.w, 0.0, 0.80) * edgeK;
				float swFoam = 0.0;
				float f   = sd + 32.0;     // from the sheet's land edge
				if (f < 460.0)
				{
					float cusp = 0.45 + 1.1 * texture2D(u_HzmFloeMap, vec2(P.x / 1900.0, 0.83)).b;
					float Fb   = 150.0 + 18.0 * sin(P.x / 410.0 + 1.7) + 10.0 * sin(P.x / 173.0);
					float phB  = (t + HzmSurfTau(Fb - 32.0, sl) + tauX) / 6.25;
					float nB   = floor(phB);
					float q    = phB - nB;
					float rnd  = fract(sin(nB * 12.9898) * 43758.5453);
					// the highest line any water reaches: well short of the sheet's own edge (the front was cut straight there) and
					// wandering along the beach; each wave reaches up in its own tongues, at other places than the one before
					float flN  = 20.0 + 30.0 * texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 330.0, 0.19))).g + 12.0 * texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 83.0, 0.71))).r;
					float tng  = 0.40 + 1.25 * texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 640.0 + 0.37 * nB, 0.29 + 0.11 * nB))).g;
					float Rm   = Fb - flN - 6.0;
					float R    = Rm * (1.0 - exp(-(55.0 + 100.0 * rnd) * ((mod(nB, 2.0) < 0.5) ? 1.0 : 0.66) * cusp * en1 * tng / Rm));
					float qu   = 0.24;
					float qb   = (q - qu) / (1.0 - qu);
					float up   = (q < qu) ? 1.0 - (1.0 - q / qu) * (1.0 - q / qu) : 1.0 - qb * qb;
					float nE   = (texture2D(u_HzmFloeMap, HzmSm(P.xy / 240.0 + vec2(0.0, 0.002) * t)).r - 0.5) * 105.0 + (texture2D(u_HzmFloeMap, HzmSm(qS / 75.0)).g - 0.5) * 18.0;     // lobes of 60 u, a little fine tooth
					float df   = f - max(Fb - R * up + nE, flN);     // > 0 = seaward of the front = water
					float fw   = fwY * 0.7;
					swCov  = smoothstep(-2.0 - fw, 4.0 + fw, df);
					swThin = clamp(df / 110.0, 0.0, 1.0);
					swBack = (q > qu) ? 1.0 - smoothstep(150.0, 260.0, f) : 0.0;
					float upK  = (q < qu) ? 1.0 : max(0.0, 1.0 - (q - qu) / 0.40);     // foam: full on the uprush, dying in the backwash
					float lw   = max(3.2, fw);
					float lip  = exp(-(df - 4.0) * (df - 4.0) / (2.0 * lw * lw)) * pow(3.2 / lw, 0.25) * (0.45 + 0.55 * upK);
					float nL0  = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 85.0, P.y / 140.0 + 0.010 * t))).g;
					float nL   = nL0 + texture2D(u_HzmFloeMap, HzmSm(qS / 43.0 + vec2(nL0, -nL0) * 0.9 - vec2(0.004, 0.006) * t)).b - 0.5;     // warped by the first: the ridges of a lattice noise alone drew a regular weave
					// lace: a fine net just behind the edge that opens into a coarse, thinner net further back, and tears into patches as the water runs out
					float nA   = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 330.0, P.y / 270.0) + vec2(0.003, 0.006) * t)).r;
					nA += texture2D(u_HzmFloeMap, HzmSm(qS / 128.0 + vec2(nA, -nA) * 0.7)).b - 0.5;
					float back = smoothstep(5.0, 16.0 + 26.0 * rnd, df);
					float net  = max(smoothstep(0.45, 1.0, 1.0 - abs(nL - 0.5) * 8.0) * (1.0 - 0.85 * back), smoothstep(0.55, 1.0, 1.0 - abs(nA - 0.5) * 6.0) * (0.30 + 0.70 * back));
					float lace = (1.0 - smoothstep(8.0, 40.0 + 50.0 * rnd, df)) * smoothstep(0.0, 6.0, df) * net
					             * (0.14 + 0.40 * upK) * mix(smoothstep(0.34, 0.60, nW0), 1.0, upK);
					swFoam = max(lip, lace) * (1.0 - smoothstep(1800.0, 3200.0, dist)) * mix(1.0, 0.55, smoothstep(250.0, 900.0, dist)) * HzmDbgOff(8.0);
					float dm   = f - max(Fb - R + nE, flN);          // from this wave's highest reach
					float dry  = smoothstep(qu, 1.0, q);
					float bw   = step(qu, q);
					float lwL  = lw * (0.55 + 1.7 * nA);     // the line left behind: thick here, a thread there, gone in places
					swLeft = bw * exp(-dm * dm / (2.0 * lwL * lwL)) * pow(3.2 / lw, 0.25) * smoothstep(0.42, 0.60, nL + 0.08) * (1.0 - dry) * 0.6 * (1.0 - swCov);
					float wetN = smoothstep(-6.0, 14.0, f - max(Fb - 190.0 * cusp + nE * 0.7, flN - 2.0));     // below the line the big ones reach
					float wetR = bw * smoothstep(-4.0, 6.0, dm);
					float endK = smoothstep(3.0, 14.0, f);     // the sheet ends on the sand: nothing of it may show there
					swWet = (1.0 - swCov) * max(0.80 * wetN, wetR * (1.0 - 0.20 * dry)) * endK;
					swShn = (1.0 - swCov) * wetR * (1.0 - dry) * endK;
					swLeft *= endK * HzmDbgOff(16.0);
					swCov *= endK;
				}
				surfN = vec2(0.0, (w1.y + w2.y + w3.y) * 0.9 * aaS * smoothstep(0.06, 0.40, E.z) * swThin * (1.0 - smoothstep(farB - 500.0, farB + 100.0, sd)) * HzmDbgOff(32.0));
				surfF = max(core * (0.72 - 0.50 * (1.0 - bandM) + (0.28 + 0.50 * (1.0 - bandM)) * smoothstep(0.30, 0.60, nW)), trail * mix(max(smoothstep(0.45, 1.0, 1.0 - abs(nW - 0.5) * 7.0), 0.7 * smoothstep(0.55, 0.95, nW)), 1.0, 0.62 * smoothstep(0.40, 0.78, trail))) * clamp(1.0 - dist / 5000.0, 0.0, 1.0) * smoothstep(0.0, 0.25, swThin) * (0.15 + 0.85 * swThin);
				surfF = max(surfF, swFoam) * mix(1.0, 0.36, smoothstep(350.0, 2400.0, dist));     // far off the foam patches average out: no solid white band
				// foam is bubbles, not cloud: a fine cell pattern eats it from its thin parts inward (near the eye only: far off it is one white)
				float fdK = (1.0 - smoothstep(500.0, 1100.0, dist)) * HzmDbgOff(256.0);
				// [bug-13617] the two lookups repeated every 29 u and 11 u and were thresholded straight: thin foam came out as rows of
				// scales. Larger, warped, smoothed; and thin foam is a net of filaments (the ridge), only thick foam is solid with holes
				float fd  = clamp((texture2D(u_HzmFloeMap, HzmSm(P.xy / 67.0 + vec2(nW0, -nW0) * 0.6 + vec2(0.003, 0.006) * t)).r + texture2D(u_HzmFloeMap, HzmSm(qS / 26.0 - vec2(0.004, 0.002) * t)).b - 0.5 - 0.22) / 0.56, 0.0, 1.0);
				// [omahawater] thick foam was solid white with hard-rimmed holes (flaking paint from straight above): it is mottled now,
				// thinner where the cells open, and only the thickest of it leaves the lace behind
				surfF = mix(surfF, surfF * mix(smoothstep(0.35, 1.0, 1.0 - abs(fd - 0.5) * 4.5) * 1.5, mix(0.42, 1.12, smoothstep(0.10, 0.90, fd + (surfF - 0.5) * 0.6)), smoothstep(0.38, 0.88, surfF)), fdK);
				if (swlM)
				{
					// THE SWELL AS REAL HEIGHT. The slope in the lighting is the slope of the surface that is drawn: full height
					// scale, along the shore too, and not faded out for a low eye (it was: the back of a crest was lit as flat
					// water, a mirror at that angle - smooth pale sheets behind every wave)
					float Ks  = (abs(u_HzmFx1.w) > 50.0) ? abs(u_HzmFx1.w) - 100.0 : abs(u_HzmFx1.w);
					float cS  = sqrt(386.0 * (max(sd, 0.0) + 30.0) * sl);
					float dTx = 0.00025 + 0.9 / 1300.0 * cos(P.x / 1300.0) + 0.5 / 570.0 * cos(P.x / 570.0) + 0.36 / 431.0 * cos(P.x / 431.0 + 1.3)
					          + 0.24 / 233.0 * cos(P.x / 233.0 + 4.1) + 0.15 / 127.0 * cos(P.x / 127.0 + 2.2) + 0.07 / 61.0 * cos(P.x / 61.0 + 0.7);
					float sD  = w1.y + w2.y + w3.y;
					surfN = vec2(-(sD * cS * dTx + dxS + hzmSwDx), sD) * Ks * surfK * swThin * (1.0 - smoothstep(6.0, 16.0, max(myD, 1.0) / max(u_HzmCont4.x, 1.0))) * HzmDbgOff(32.0);
					surfN *= 1.0 - 0.45 * obS.b;
					swEta = (w1.x + w2.x + w3.x) * Ks * surfK;
					// FOAM BY COVERAGE. How much of the water is white is one smooth number: nearly all of it at the lip of a broken
					// crest, falling away down the face, a long thinning trail behind, old patches in the wash. A torn noise
					// is cut at that level, so dense foam is solid with holes and thin foam is scattered rags - no lines
					float uS   = tr1.x * cS * 6.25;     // units behind the crest (< 0 = down the front)
					float nT   = 0.55 * texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 74.0, 0.37 + 0.05 * t))).r + 0.45 * texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 187.0 + 0.31, 0.71 - 0.03 * t))).g;     // how far each tongue of it has slid
					float Lf   = (24.0 + 50.0 * tr1.y) * clamp(1.0 + (nT - 0.5) * 6.5, 0.35, 1.9);
					float dnS  = -uS / Lf;
					float lipS = smoothstep(0.76, 0.98, tr1.z) * (1.0 - tr1.y) * exp(-(uS + 3.0) * (uS + 3.0) / 170.0) * HzmDbgOff(1.0);
					float facS = tr1.y * smoothstep(-0.55, -0.10, dnS) * (1.0 - smoothstep(0.25, 1.20, dnS)) * HzmDbgOff(2.0);
					// where the foam a wave leaves is torn and ends is this wave's own affair: its pattern is taken from another place for each
					// wave (with one standing pattern every wave left its foam on the same spots and ended at the same line, a seam). The
					// number of the wave changes in the trough: there, and ahead of the crest, the standing pattern is back, nothing jumps.
					float nwS  = floor((t + tau) / 6.25 + 0.5);
					nwS -= 160.0 * floor(nwS / 160.0);
					float kwS  = smoothstep(-0.10, -0.03, tr1.x) * (1.0 - smoothstep(0.26, 0.44, tr1.x));
					vec3  nBv  = vec3(0.0);
					if (kwS < 1.0) nBv = HzmTear(P.xy, t) * (1.0 - kwS);
					vec2  pwS  = P.xy + vec2(3000.0 * fract(nwS * 0.38197), 1700.0 * fract(nwS * 0.61803 + 0.37));
					if (kwS > 0.0) nBv += HzmTear(pwS, t) * kwS;
					float nB1  = nBv.x, nB2 = nBv.y, nB3 = nBv.z;
					// THE ENDS OF THE WHITE WATER A WAVE LEAVES. A wave breaks where its crest is high, the same stretch of beach all the
					// way in, so its trail was cut off along a straight line running out to sea (and along the depth where it first
					// broke). Left behind, foam wanders: the older it is, the further sideways the place is that it came from
					// (by the two round patterns alone: nB2 is drawn out along the run of the water and made straight edges itself)
					float shS  = clamp((nB3 - nB1) * 3.2, -1.0, 1.0) * (26.0 + 0.55 * clamp(uS, 0.0, 200.0));
					vec3  phB  = br1.xyz + shS * vec3(1.0 / 97.0, 1.0 / 57.0, 1.0 / 33.0);
					// (only the long ups and downs of the crest, and slowly: it ends over some 200 units)
					float rB   = br1.w * (1.0 + 0.22 * sin(phB.x + 2.4 * (fract(nwS * 0.38197) - 0.5) * kwS) + 0.06 * sin(phB.y) + 0.18 * sin(bq1 + shS / 211.0)) * (1.0 + 0.8 * (nB3 - 0.5));
					float bckS = smoothstep(0.60, 1.60, rB) * smoothstep(-8.0, 6.0, uS) * exp(-max(uS, 0.0) / (90.0 + 130.0 * tr1.w)) * 0.88 * HzmDbgOff(4.0);
					float cov  = max(max(lipS * 0.84, facS * 1.06), max(bckS, 0.45 * (w2.w + w3.w))) * edgeK;
					cov = max(cov, 0.21 * (1.0 - smoothstep(250.0, 1300.0, sd)) * smoothstep(20.0, 160.0, sd) * HzmDbgOff(4.0));
					// round what stands in the water: a collar of foam that is always there and jumps up as the crest strikes, and
					// the broken water it trails shoreward; in a hull's lee the surf is torn down
					float hitS = smoothstep(-34.0, -4.0, uS) * exp(-max(uS, 0.0) / 70.0);
					float strS = smoothstep(-6.0, 30.0, uS) * exp(-max(uS, 0.0) / 330.0);
					float obA  = smoothstep(-20.0, 60.0, sd) * (0.55 + 0.45 * smoothstep(0.35, 0.95, tr1.z));
					cov *= 1.0 - 0.65 * obS.b;
					cov = max(cov, obS.r * (0.62 + 0.40 * hitS) * obA);
					cov = max(cov, obS.g * (0.36 + 0.44 * strS) * obA);
					vec2  qA   = vec2(P.x / 88.0 + 0.37 * floor((t + tau) / 6.25 + 0.5), uS / 61.0 + 0.5 * t);     // on the face it slides down with the breaker, each wave its own
					float nA1  = texture2D(u_HzmFloeMap, HzmSm(qA)).g;
					float nFr  = 0.62 * nA1 + 0.38 * texture2D(u_HzmFloeMap, HzmSm(vec2(qA.y * 1.9 + nA1 * 0.5, qA.x * 2.3 - nA1 * 0.5))).r;
					float nBk  = 0.20 * nB1 + 0.38 * nB2 + 0.42 * nB3;
					// the fast pattern belongs to the broken face alone: foam round a post in front of the wave flickered with it
					float fcK  = (1.0 - smoothstep(-10.0, 24.0, uS)) * smoothstep(0.02, 0.30, facS + lipS);
					float nzS  = clamp(0.5 + (mix(nBk, nFr, fcK) - 0.5) * 4.0, 0.0, 1.0);
					float nN   = 0.0, kN = 0.0, nU = 0.0, rlf = 0.0;
					// how fresh this foam is: 1 on the lip and the face of the breaker, dying to 0 along its trail
					float frsh = clamp(max(max(lipS, facS) * 1.2, exp(-max(uS, 0.0) / 60.0) * smoothstep(0.80, 1.25, rB)), 0.0, 1.0);
					if (dist < 700.0)
					{
						// its surface: heaps and hollows a hand to a yard across, lit from the sky side (one more lookup of the same
						// cells a step to the side gives the slope)
						vec2  qL = qS / 47.0 + vec2(nB1, -nB2) * 0.7 - vec2(0.006, 0.009) * t;
						float hL = texture2D(u_HzmFloeMap, HzmSm(qL)).g;
						rlf = (hL - texture2D(u_HzmFloeMap, HzmSm(qL + vec2(0.085, 0.050))).g) * (1.0 - smoothstep(350.0, 700.0, dist));
					}
					if (dist < 420.0)
					{
						// close to the eye: small holes and clots, or a patch of foam is a ball of cotton
						kN = 1.0 - smoothstep(140.0, 420.0, dist);
						vec2 qN = qS / 23.0 + vec2(nB1, -nB2) * 0.6 - vec2(0.010, 0.013) * t;
						nN = (0.55 * texture2D(u_HzmFloeMap, HzmSm(qN)).g + 0.45 * texture2D(u_HzmFloeMap, HzmSm(qN.yx * 2.63 + vec2(0.17, 0.59))).r - 0.5) * kN;
						if (dist < 260.0)     // the bubbles themselves
							nU = (texture2D(u_HzmFloeMap, HzmSm(qN * 6.1 + vec2(nN, -nN) * 0.5)).b + texture2D(u_HzmFloeMap, HzmSm(qN.yx * 13.7 + vec2(0.43, 0.29))).g - 1.0) * (1.0 - smoothstep(90.0, 260.0, dist));
					}
					nzS = clamp(mix(nzS, fd, 0.40 * fdK) + nN * 1.5, 0.0, 1.0);
					// FOAM HAS BODY. in = how far inside its edge this point lies: a film the water shows through at the edge, closing
					// over a good way in - no paper cut-out. The edge itself is eaten by the bubbles.
					float inS  = nzS - (1.0 - cov);
					inS += (nU * 0.34 + nN * 0.45) * (1.0 - smoothstep(0.0, 0.40, abs(inS)));
					float wS   = max(0.07 + 0.22 * smoothstep(300.0, 1600.0, dist), min(0.055 * fwY, 0.40));     // never thinner than a pixel is long: seen flat, the edges were rows of dots
					float fmS  = smoothstep(-wS, wS, inS) * smoothstep(0.0, 0.12, cov);
					float bdy  = smoothstep(0.0, mix(0.62, 0.34, frsh), inS);
					// the trail is lace: foam that has stood a while is full of holes, small ones in the thick of it, wide ones where it thins
					float hol  = 0.62 * fd + 0.38 * (0.5 + nN * 1.6) + 0.10 * nU;
					float lcS  = mix(smoothstep(0.30, 0.62, hol + 0.34 * bdy), 1.0, frsh);
					lcS = mix(0.72, lcS, fdK);
					lcS *= mix(0.35 + 0.65 * smoothstep(0.12, 0.62, cov), 1.0, frsh);     // and where there is less of it, it is thinner too
					surfF = fmS * mix(mix(0.30, 0.74, bdy), mix(0.55, 1.0, bdy), frsh) * lcS * clamp(1.0 - dist / 5000.0, 0.0, 1.0) * smoothstep(0.0, 0.25, swThin) * (0.15 + 0.85 * swThin);
					surfF = max(surfF, swFoam) * mix(1.0, 0.42, smoothstep(500.0, 2600.0, dist));
					// brighter where it is thick and new, greyer in the old thin trail; hollows and heaps, bubbles close by
					swShade = mix(mix(0.72, 0.86, bdy), mix(0.86, 1.10, bdy), frsh);
					swShade += (2.3 * rlf + 0.42 * (fd - 0.5) * fdK + 0.80 * nN + 0.80 * nU) * mix(0.75, 1.0, bdy);
					swShade = mix(1.0, clamp(swShade, 0.42, 1.36), smoothstep(0.05, 0.4, surfF));
				}
				surfF *= HzmDbgOff(64.0);
			}
		}
		// [omahawater] THE WATER STREAMING PAST what stands in it (a post, a hedgehog leg, a wreck, a wader): foam and stirred
		// water on the lee side - shoreward as the waves run in, seaward in the backwash on the sand. Four points up-stream
		// of this pixel are looked up in the scene depth: something solid there, at the waterline, throws a streak this far.
		float wkF = 0.0;
		if (false && beach && u_HzmCont2.w > 0.5 && u_HzmCold6.w > 0.0 && dist < 1200.0 && sd < 1700.0 && swCov > 0.01)     // [omahawater] lee streaks OFF: beside a slanted post or beam they drew a pale double of it
		{
			float dirW = 1.0 - 2.0 * swBack;     // +1 = the flow runs shoreward (+y)
			float nJ   = texture2D(u_HzmFloeMap, P.xy / 90.0 + vec2(0.0, -0.02 * dirW) * t).r - 0.5;
			float jit  = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));     // per pixel: the taps' own banding on a slanted beam becomes grain
			for (int k2 = 0; k2 < 3; k2++)
			{
				float kk  = (14.0 + 26.0 * float(k2) + 7.0 * float(k2 * k2)) * (0.78 + 0.44 * jit);
				vec3  vq  = vec3(P.x + nJ * 2.2 * kk, P.y - dirW * kk, P.z) - u_ViewOrigin;
				float dq  = dot(vq, u_HzmCont0.xyz);
				vec2  nq  = vec2(dot(vq, u_HzmCont1.xyz) / (max(dq, 1.0) * u_HzmCont0.w), dot(vq, u_HzmCont2.xyz) / (max(dq, 1.0) * u_HzmCont1.w));
				if (dq > 8.0 && abs(nq.x) < 1.0 && abs(nq.y) < 1.0)
				{
					float zq  = texelFetch(u_HzmDepthMap, ivec2((nq * 0.5 + vec2(0.5)) / u_HzmCont3.zw), 0).r;
					float dnq = u_HzmCont3.y / (u_HzmCont3.x + (2.0 * zq - 1.0));
					if (zq < 0.9999 && zq > zGun && dnq < dq - 3.0)
					{
						vec3 Wq = u_ViewOrigin + (u_HzmCont0.xyz + u_HzmCont1.xyz * nq.x * u_HzmCont0.w + u_HzmCont2.xyz * nq.y * u_HzmCont1.w) * dnq;
						wkF += (1.0 - smoothstep(18.0, 30.0, abs(Wq.z - P.z - 24.0))) * (1.0 - smoothstep(0.5, 1.0, length(Wq.xy - (vq.xy + u_ViewOrigin.xy)) / (10.0 + 0.22 * kk))) * (1.0 - kk / 130.0) * 1.3;
					}
				}
			}
			wkF = clamp(wkF, 0.0, 1.0) * (1.0 - smoothstep(800.0, 1200.0, dist)) * (0.45 + 0.55 * max(surge, swBack));
			surfN += wkF * 0.45 * (texture2D(u_HzmRippleMap, vec2(P.x / 70.0, P.y / 110.0 - dirW * 0.35 * t)).xy * 2.0 - vec2(1.0));     // stirred water in the lee
		}
		vec3  Nn    = normalize(vec3(sw + ch * (1.0 - 0.6 * calmW) + fxN + surfN, 1.0));
		float ndvC  = max(dot(Nn, E), 0.02);
		bool  coldP = u_HzmCold0.x < 1.5;
		float faceK = 0.0;     // the beach: + = this face of the chop is turned up to the sky, - = turned to the eye
		float Fc    = min(0.02 + 0.98 * pow(1.0 - ndvC, 5.0), beach ? 0.42 : 0.80);     // the beach: a rough sea is never the mirror a flat sheet is at a low eye (it went white from the waterline out)

		if (beach && u_HzmFx1.w != 0.0)
		{
			// rough water at a low angle: the mirror share levels off softly, so every ripple and slope still shows in it (cut off
			// at a cap, the whole sheet lay at the cap: one flat pale tone)
			float m5 = pow(1.0 - max(dot(Nn, E) * 0.92 + 0.08, 0.02), 4.0);
			Fc = 0.03 + 0.50 * m5 / (0.50 + 0.50 * m5);
			Fc *= mix(0.62, 1.0, smoothstep(0.0, 0.30, E.z + 0.12));
		}
		// [2026-11-13, user decision 'rework water'] looking straight down shows the deep body colour, lifting only 35 % toward the lighter
		// scattering one at grazing, so the middle distance does not turn grey (it was shallow straight down, deep at grazing). COLD preset only: Omaha keeps its presets exactly. The first
		// pass also made steep views see-through and grazing a near-mirror (cap 0.92); both read lighter, not darker, and are gone.
		// [2026-11-13] u_HzmFx0.z: Omaha's sea takes the same reworked body (user-approved), its swell / surf stay its own
		vec3 body = ((coldP || u_HzmFx0.z > 0.5) ? mix(u_HzmCold1.rgb, u_HzmCold2.rgb, 0.35 * pow(1.0 - ndvC, 1.5)) : mix(u_HzmCold1.rgb, u_HzmCold2.rgb, pow(ndvC, 2.2))) + u_HzmWetSkyZ.rgb * ((u_HzmCold0.x < 1.5) ? 0.010 : 0.025);     // less sky-grey in the pens
		body *= 0.55 + 0.45 * lmb;           // the baked light: lamp pools lift it, baked shadow keeps it dark
		body *= mix(1.0, 0.62 + 0.76 * crest, clamp(u_HzmCold0.z, 0.0, 1.0) * ((u_HzmCold0.x < 1.5) ? 0.0 : 1.0));     // the swell shading is for open water; the pens keep their flat dark body     // crests a little lighter than the troughs: the swell reads as rolling
		body *= 0.92 + 0.16 * (macro - 0.5) * 4.0 * 0.5 + 0.0;
		// [2026-11-13] Omaha surf zone: the stirred-up shallows carry sand - greener, browner, a little lighter
		body = mix(body, vec3(0.062, 0.070, 0.056) * (0.80 + 0.20 * lmb), surfK * 0.45);
		if (beach)
		{
			// [omahawater] DEPTH COLOUR: light teal over the sand of the shallows, darkening to deep grey-green offshore.
			// By the seaward distance (the bed falls away with it), not by the view angle: from the bluff and from a boat
			// the same water has the same colour. Stirred sand greys the breaker zone a little.
			float kd = smoothstep(700.0, 2900.0, sd);
			vec3  bb = mix(u_HzmCold2.rgb * vec3(0.90, 0.90, 0.75), u_HzmCold1.rgb * vec3(1.50, 1.72, 1.50), kd);     // offshore: deep grey-green, not black
			bb *= 1.0 + 0.30 * pow(1.0 - ndvC, 1.5);
			float farK = 1.0 - smoothstep(1500.0, 4200.0, dist);     // toward the horizon the rows of crests even out (they read as a ruled pattern from the bluff) and the haze takes them
			bb *= mix(1.0, 0.62 + 0.76 * crest, (0.25 + 0.75 * farK) * (beach ? HzmDbgOff(16384.0) : 1.0));
			if (u_HzmFx1.w != 0.0)
			{
				// light through the water: a crest is thin and glows green, a trough is deep and dark
				bb *= 0.98 + 0.40 * smoothstep(-8.0, 30.0, swEta);
				bb += vec3(0.008, 0.036, 0.030) * smoothstep(10.0, 34.0, swEta);
			}
			// (with the swell on: close to the eye the light and dark of the chop is taken back to what the smooth sea behind it
			// shows, and the finest ripples have no part in it - the shallows in front of a wading man were dark noise)
			float ncK = (u_HzmFx1.w != 0.0) ? mix(0.34, 1.0, smoothstep(90.0, 900.0, dist)) : 1.0;
			float fce = dot((ch - chN) * ncK + sw + surfN * ((u_HzmFx1.w != 0.0) ? 0.35 : 0.0), vec2(0.45, 0.80)) * 3.2;
			faceK = clamp(fce, -0.38, 0.65) * (0.35 + 0.65 * farK);
			bb *= 1.0 + faceK;     // the faces of the chop: lit toward the sky, dark toward the eye
			bb += u_HzmWetSkyH.rgb * 0.085 * smoothstep(0.25, 0.75, fce) * farK;     // sky light on the faces turned up to it: a sea under cloud glints, it is not oil
			bb *= 0.90 + 0.20 * (macro - 0.5) * 2.0;
			body = mix(bb, vec3(0.105, 0.118, 0.094), 0.30 * (1.0 - smoothstep(200.0, 1000.0, sd))) + u_HzmWetSkyZ.rgb * 0.02;
			// blood in the wash, and round the men who bleed into the water. The live clouds reach as far out as men die
			// (2400 u), but only the pixels within reach of one pay for them (with the lookups run over all of that water the
			// frame at the obstacles measured 1.6 ms over shipped, session s10; it was 0.1 before the reach was widened)
			float bz = smoothstep(-30.0, 40.0, sd) * (1.0 - smoothstep(180.0, 700.0, sd));     // the wash and the first of the wading water, thinning seaward
			bool  bStr  = u_HzmFx2.w > 1.5;     // r_hzmWaterBlood 2: the strong blood of the 2026-12-21 stills
			float bAmt  = bStr ? 1.0 : u_HzmFx2.w;
			bool  bLive = u_HzmFx2.w > 0.0 && sd < 2400.0
			              && (HzmBloodNear(u_HzmBlood0, P.xy, bStr) || HzmBloodNear(u_HzmBlood1, P.xy, bStr) || HzmBloodNear(u_HzmBlood2, P.xy, bStr)
			                  || HzmBloodNear(u_HzmBlood3, P.xy, bStr) || HzmBloodNear(u_HzmBlood4, P.xy, bStr) || HzmBloodNear(u_HzmBlood5, P.xy, bStr));
			vec4  bSt   = vec4(0.0);     // the wash's own patch at this pixel, in the form of a live cloud (x, y, age, strength)
			if (u_HzmFx2.w > 0.0 && (bz > 0.0 || bLive))
			{
				// thin red streaks drawn out along the shore, drifting (the painted blood layer of the waterline sheet lay on
				// the new water as broad dark blotches and is not drawn with it)
				float bn = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 1100.0 + 0.003 * t, P.y / 420.0 + 0.19))).r + 0.5 * texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 330.0, P.y / 170.0 - 0.006 * t))).g - 0.25;
				if (bz > 0.0)
				{
					// streaks inside slow clouds of it (the shallows where the men fall): not a field of it across the sea
					if (bStr)
					{
						float bcl = texture2D(u_HzmFloeMap, HzmSm(P.xy / 760.0 + vec2(0.31, 0.57) + vec2(0.0012, 0.0) * t)).b;
						bldK = smoothstep(0.46, 0.80, bcl) * (0.34 + 0.56 * smoothstep(0.36, 0.74, bn)) * bz;
					}
					else if (HzmDbgOff(65536.0) < 0.5)
					{
						// debug bit 65536: the form of session dc19 (the densest tops of two noise fields, any width), kept for
						// a before/after pair inside one session - the water's time differs from session to session
						float bcl = texture2D(u_HzmFloeMap, HzmSm(P.xy / 760.0 + vec2(0.31, 0.57) + vec2(0.0012, 0.0) * t)).b;
						float bc2 = texture2D(u_HzmFloeMap, HzmSm(P.xy / 1900.0 + vec2(0.73, 0.18) + vec2(0.0005, 0.0002) * t)).g;
						float bgr = texture2D(u_HzmFloeMap, HzmSm(vec2(P.x / 2600.0 + 0.61, P.y / 5200.0 + 0.27))).r;
						bldK = smoothstep(0.55, 0.67, 0.62 * bcl + 0.38 * bc2 + 0.10 * (bn - 0.5)) * (0.55 + 0.40 * smoothstep(0.36, 0.74, bn))
						       * mix(0.25, 1.0, smoothstep(0.42, 0.58, bgr)) * bz * bAmt;
					}
					else
					{
						// [2026-12-22, coordinator] THE BLOOD OF THE WASH UNDER THE LIVE CLOUDS' RULES. It was the densest tops of
						// two noise fields: patches of any width (to 6 body lengths) and near solid (0.95); in the knee-deep view
						// looking out to sea one of them was the biggest and darkest red in the frame. Now the same field says
						// WHERE there is blood, and what shows there is the live cloud's own drawing (HzmBloodB): one whole cloud
						// per 150 u cell whose CENTRE lies in the old field's blood, radius 40..60 u (1.1 to 1.67 body lengths
						// across at the very most, 15 u or more between two budgets, 39 u or more between two reds), dense only in
						// a small core, a thin tint round it. The strength comes from the field at the cell's centre: taken per
						// pixel (the first try, filmed in session dc20) the cloud was cut down to specks and the final ramp ate
						// them - no blood in view at all. The cells drift with the old field (0.91 u/s along the shore), so a
						// cloud keeps its strength as it goes. No lookup outside the discs (a quarter of the wash zone).
						vec2  pd  = P.xy + vec2(0.912 * t, 0.0);
						vec2  ci  = floor(pd / 150.0);
						float hA  = fract(sin(dot(ci, vec2(12.9898, 78.233))) * 43758.5453);
						float hB  = fract(sin(dot(ci, vec2(39.3468, 11.1351))) * 24634.6345);
						vec2  cc  = (ci + vec2(0.5) + (vec2(hA, hB) - vec2(0.5)) * 0.1) * 150.0 - vec2(0.912 * t, 0.0);
						float Rs  = 40.0 + 20.0 * fract(hA * 7.31 + hB * 3.17);
						vec2  od  = P.xy - cc;
						if (dot(od, od) < Rs * Rs)
						{
							float fcl = texture2D(u_HzmFloeMap, HzmSm(cc / 760.0 + vec2(0.31, 0.57) + vec2(0.0012, 0.0) * t)).b;
							float fc2 = texture2D(u_HzmFloeMap, HzmSm(cc / 1900.0 + vec2(0.73, 0.18) + vec2(0.0005, 0.0002) * t)).g;
							float bgr = texture2D(u_HzmFloeMap, HzmSm(vec2(cc.x / 2600.0 + 0.61, cc.y / 5200.0 + 0.27))).r;
							float ag  = (Rs - 17.0) / 11.0;     // the age at which a live cloud has this radius (HzmBloodB)
							ag *= ag;
							bSt = vec4(cc.x - 1.4 * ag, cc.y, ag, 0.9 * smoothstep(0.50, 0.58, 0.62 * fcl + 0.38 * fc2)
							                                        * mix(0.25, 1.0, smoothstep(0.42, 0.58, bgr)) * bz * bAmt);
						}
					}
				}
				if (bLive || bSt.w > 0.0)
				{
					// live clouds: each wound spreads, drifts and thins; the swell carries the cloud to and fro, the same
					// noise that streaks the wash tears it into tendrils
					vec3  nA = texture2D(u_HzmFloeMap, HzmSm(P.xy / 290.0 + vec2(0.002, 0.005) * t)).rgb;
					vec2  qb = P.xy;
					vec2  wsp = vec2(0.0);
					float bW = 1.0, bE = 0.0;
					if (bStr)
					{
						qb += (nA.gb - vec2(0.5)) * 150.0;
					}
					else
					{
						// the default cloud has structure (2026-12-21: 'an airbrushed round patch'): a lumpy outline, a few soft bent
						// wisps drawn out along the wash (from a low mip of the noise at the warped place: every octave of it
						// sheared the cloud into a barcode), an edge eaten away unevenly. All of it inside the cloud's budget
						// (HzmBloodB). Where clouds overlap the stronger one counts, they do not add up (2026-12-22: two bodies
						// 200 u apart lay in one red sheet), and the density stops short of solid: the water's own colour and
						// its ripples show through everywhere but in the middle beside the wound.
						vec2  wA = clamp(nA.gb - vec2(0.5), -0.22, 0.22);
						vec3  nS = texture2D(u_HzmFloeMap, vec2((P.x + wA.x * 130.0) / 130.0 + 0.004 * t, (P.y + wA.y * 130.0) / 560.0 + 0.37 - 0.002 * t), 3.0).rgb;
						float wS = clamp(nS.r - 0.5, -0.14, 0.14);
						float sw = sin(6.2832 * t / 6.25 + P.y / 110.0);
						bW    = (0.50 + 0.80 * smoothstep(0.40, 0.60, nS.g)) / 0.95;
						bE    = 0.035 * (1.0 + clamp(nA.r - 0.5, -0.22, 0.22) * 7.3);
						float bm = max(max(max(HzmBloodB(u_HzmBlood0, P.xy, wA, wS, sw), HzmBloodB(u_HzmBlood1, P.xy, wA, wS, sw)),
						                   max(HzmBloodB(u_HzmBlood2, P.xy, wA, wS, sw), HzmBloodB(u_HzmBlood3, P.xy, wA, wS, sw))),
						               max(HzmBloodB(u_HzmBlood4, P.xy, wA, wS, sw), HzmBloodB(u_HzmBlood5, P.xy, wA, wS, sw)));
						bm = max(bm, HzmBloodB(bSt, P.xy, wA, wS, sw));
						bldK = max(bldK, smoothstep(0.03, 1.35, bm * bW * (0.45 + bn) - bE) * 0.80);
					}
					if (bStr && bLive)
					{
						qb.y += 9.0 * sin(6.2832 * t / 6.25 + P.y / 110.0);
						float bs = HzmBlood(u_HzmBlood0, qb, wsp, bStr) + HzmBlood(u_HzmBlood1, qb, wsp, bStr) + HzmBlood(u_HzmBlood2, qb, wsp, bStr)
						         + HzmBlood(u_HzmBlood3, qb, wsp, bStr) + HzmBlood(u_HzmBlood4, qb, wsp, bStr) + HzmBlood(u_HzmBlood5, qb, wsp, bStr);
						bldK = max(bldK, smoothstep(0.08, 1.00, bs * (0.25 + 1.5 * bn)) * 0.80);
					}
				}
				// (its colour goes on after the see-through shallows, below: over the sand the bed showed through it and it was gone)
			}
		}
		// [2026-11-13] water extras, item 3: SOFT SHORE EDGE. Where the bed (or a step, a hull, a quay foot) comes up to the
		// surface, the water thins over it - by the eye ray's path through the water, so a grazing view does not open a wide
		// clear strip along a wall - and a broken foam line runs where they meet. shoreA 1 = the water as it was.
		float shoreA = 1.0;
		float shoreF = 0.0;
		float trnB   = 0.0;       // the beach: how much of the bed shows through this water
		// path length through the water, and how fast it changes per pixel: taken outside the branch (derivatives). A bed
		// that comes up gently changes it slowly; a wall foot changes it by many units a pixel, and there the edge is one or
		// two pixels of resolved wall / cap colour - a bright sliver along every quay in the first stills - so it stays water.
		float pathL  = max(min(gapOwn, 1000.0), 0.0) / max(dot(-E, u_HzmCont0.xyz), 0.05);
		float pathW  = fwidth(pathL);
		if (u_HzmFx0.x > 2.5)
		{
			// [omahawater] THE BEACH: water you can see through where it is thin. What lies under this pixel (the sand, a
			// hedgehog foot, a sunk hull) shows by how far the eye ray runs through the water - Channel surf, about 1.5 m of
			// sight - losing its red on the way, so it sinks into the water's own colour instead of standing in it as a pale
			// shape (the November soft edge put a 35 % floor under everything within 8 u: a grounded craft's hull drew as a
			// ghost outline). A sea that writes depth is in the snapshot itself (gap 0): nothing is known of its bed.
			if (gapOwn > 1.5 && gapOwn < 1000.0)
			{
				vec3  bed = texelFetch(u_HzmSceneColor, ivec2(gl_FragCoord.xy), 0).rgb;
				float trn = exp(-pathL * (0.10 + 0.90 * swThin) / 60.0) * (1.0 - smoothstep(1400.0, 2400.0, dist)) * (1.0 - smoothstep(110.0, 205.0, sd));     // over the sand strip only: its seaward edge (a ruled change of texture 224 u out) showed through as a straight line
				trn *= 0.25 + 0.75 * smoothstep(0.05, 0.42, E.z);     // from the sand, at a low angle, water is its surface: the waterline must read     // none left at the seam with the sea (its bed is unknown)
				body = mix(body, bed * mix(vec3(0.78, 0.86, 0.82), vec3(0.34, 0.56, 0.52), smoothstep(0.05, 0.75, swThin)) * (0.45 + 0.55 * trn), trn * mix(0.94, 0.85, swThin));
				trnB = trn * mix(0.94, 0.85, swThin);
			}
		}
		else if (u_HzmFx0.x > 0.5 && gapOwn < 1000.0)
		{
			float depthV = pathL * max(E.z, 0.0);
			float fadeS  = (1.0 - smoothstep(1400.0, 2400.0, dist)) * (1.0 - smoothstep(1.5, 4.0, pathW));
			// only the contact line itself: a pen floor 15-20 u down must stay hidden (the user rejected see-through water)
			shoreA = mix(1.0, 0.35 + 0.65 * smoothstep(0.0, 8.0, pathL), fadeS);
			vec3  bed = texelFetch(u_HzmSceneColor, ivec2(gl_FragCoord.xy), 0).rgb;
			body = mix(bed * vec3(0.60, 0.68, 0.66), body, shoreA);
			vec2  qS  = vec2(P.x * 0.8660 - P.y * 0.5, P.x * 0.5 + P.y * 0.8660);
			float nSh = texture2D(u_HzmFloeMap, P.xy / 260.0 + vec2(0.012, -0.008) * t).g + texture2D(u_HzmFloeMap, qS / 113.0 + vec2(-0.009, 0.006) * t).b - 0.5;
			shoreF = (1.0 - smoothstep(0.5, 3.0, depthV)) * (1.0 - smoothstep(6.0, 16.0, pathL)) * smoothstep(0.42, 0.68, nSh) * fadeS
			       * ((u_HzmFx0.x > 1.5) ? 0.0 : 1.0);     // 2 = soft edge only (Omaha: the retail surf is the foam)
		}

		if (bldK > 0.0)
		{
			// [omahawater] BLOOD IS RED. It read as grey-brown stains: the colour was near black, the bed showed through it in
			// the thin water (so it was missing just where men fall), and the grey sky sheen lay over it. One red, saturated
			// in the shallows and darkening only as the water deepens; where the sand shows through, the sand is stained.
			// [2026-12-21] default: the dark red of the mod's other blood (pools and wall runs, splat colour 27 3 0), a little
			// lifted because light comes through water. u_HzmFx2.w > 1.5 (r_hzmWaterBlood 2): the bright red of the stills.
			bool bStrC = u_HzmFx2.w > 1.5;
			float bk   = min(bldK, 0.88);
			if (bStrC)
			{
				vec3 bcol = mix(vec3(0.42, 0.035, 0.030), vec3(0.20, 0.016, 0.014), smoothstep(120.0, 700.0, sd)) * (0.80 + 0.40 * crest);
				body = mix(body, mix(bcol, body * vec3(1.15, 0.20, 0.18), trnB), bk);
			}
			else
			{
				vec3 bcol = mix(vec3(0.185, 0.020, 0.010), vec3(0.120, 0.012, 0.008), smoothstep(120.0, 700.0, sd)) * (0.85 + 0.30 * crest);
				body = mix(body, mix(bcol, body * vec3(0.80, 0.14, 0.12), trnB), bk);
				// half-strength blood over teal water mixes to grey (red and teal are opposites): the thin edge of a cloud
				// is lifted in red and cut in green and blue so that it thins out as a red tint, not as an oily grey rim
				float bmid = 4.0 * bk * (1.0 - bk);
				body = max(body * vec3(1.0, 1.0 - 0.26 * bmid, 1.0 - 0.26 * bmid) + vec3(0.030, 0.0, 0.0) * bmid, vec3(0.0));
			}
		}

		vec3 Rc = reflect(-E, Nn);
		Rc.z = max(Rc.z, 0.03);
		Rc = normalize(Rc);
		vec3  envc  = mix(u_HzmWetSkyH.rgb, u_HzmWetSkyZ.rgb, smoothstep(0.0, 0.6, Rc.z));
		float hazeC = 0.0;
		float fC    = 0.0;
		if (u_GlobalFogColor.a > 0.0)
		{
			float zfc = (u_HzmSkyFog.w > 0.0) ? u_HzmSkyFog.w / max(Rc.z, 0.03)
			                                  : u_GlobalFogParams.y / min(u_GlobalFogParams.x + 1.0, -0.000001);
			hazeC = clamp(clamp((zfc - u_GlobalFogParams.z) * u_GlobalFogParams.w, 0.0, 1.0) * u_GlobalFogColor.a, 0.0, 1.0);
			float dpc = u_GlobalFogParams.y / min(u_GlobalFogParams.x + (2.0 * gl_FragCoord.z - 1.0), -0.000001);
			fC = clamp(clamp((dpc - u_GlobalFogParams.z) * u_GlobalFogParams.w, 0.0, 1.0) * u_GlobalFogColor.a, 0.0, 1.0);
		}
		envc = mix(envc, u_GlobalFogColor.rgb, hazeC);
		vec3 reflc = mix(envc * (0.14 + 0.41 * lmb), envc, (u_HzmCold0.x < 1.5) ? e : 1.0);     // the blocked-ray stand-in is for roofed pens only; open water mirrors the sky     // blocked ray: a dim stand-in for the pen, never black
		if (u_HzmCold2.w > 0.0)
		{
			// planar reflection: the scene from the mirrored camera, same screen position as this fragment
			float pk = clamp(1.0 - dist / 3000.0, 0.2, 1.0);
			vec2  puv = gl_FragCoord.xy * u_HzmCold4.zw + (sw + ch) * vec2(0.20, 0.45) * pk;
			// [2026-11-12] only water on the plane the view was mirrored through (another level would show a shifted picture)
			float onPlane = (u_HzmFar0.w > 0.5) ? 1.0 - smoothstep(3.0, 6.0, abs(P.z - u_HzmFar0.z)) : 1.0;
			reflc = mix(reflc, texture2D(u_HzmPlanarMap, clamp(puv, vec2(0.002), vec2(0.998))).rgb, u_HzmCold2.w * onPlane);
		}

		if (beach && u_HzmFx1.x > 0.5 && u_HzmFx0.x > 2.5 && u_HzmCont2.w > 0.5 && dist < 900.0 && Fc > 0.105 && swCov > 0.02 && surfF < 0.80)     // looking down into the water there is no mirror to pay for
		{
			// [omahawater, phase 3] REFLECTIONS on the beach, from the scene snapshot the see-through shallows already
			// take: the craft, the obstacles and the men in the water, mirrored where the mirrored ray finds them on
			// screen (a few growing steps, jittered per pixel; what is off screen falls back to the sky). No second
			// scene render. Smoke and spray are drawn after the water and cannot be mirrored this way.
			vec3  Rr  = normalize(vec3(Rc.xy * 0.75 + reflect(-E, vec3(0.0, 0.0, 1.0)).xy * 0.25, max(Rc.z, 0.07)));
			float jit = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
			float stp = 10.0 + 0.030 * dist;
			float sr  = stp * (0.35 + ((u_HzmFx1.w != 0.0) ? 0.30 + 0.40 * jit : jit));
			for (int k = 0; k < 8; k++)
			{
				if (float(k) >= u_HzmFx1.x)
					break;
				vec3  vq = P + Rr * sr - u_ViewOrigin;
				float dq = dot(vq, u_HzmCont0.xyz);
				vec2  nq = vec2(dot(vq, u_HzmCont1.xyz) / (max(dq, 1.0) * u_HzmCont0.w), dot(vq, u_HzmCont2.xyz) / (max(dq, 1.0) * u_HzmCont1.w));
				if (max(abs(nq.x), abs(nq.y)) > 1.0)
					break;
				ivec2 iq  = ivec2((nq * 0.5 + vec2(0.5)) / u_HzmCont3.zw);
				float zqR = texelFetch(u_HzmDepthMap, iq, 0).r;
				float dnq = u_HzmCont3.y / (u_HzmCont3.x + (2.0 * zqR - 1.0));
				if (zqR > zGun && dnq < dq && dq - dnq < 26.0 + 0.7 * sr)
				{
					// [bug: far reflections were a stipple] past ~500 u a step is longer than a post or a low wreck is tall, so the jittered ray
					// found it in one pixel and missed it in the next: dots under every far object. Mirrors are for the water near the eye.
					float ek = (1.0 - smoothstep(0.78, 1.0, max(abs(nq.x), abs(nq.y)))) * (1.0 - smoothstep(450.0, 900.0, dist));
					if (u_HzmFx1.w != 0.0)
					{
						// with the swell on: what lies under the water (it is in the depth picture, the water is not) has no mirror
						// image, and a hit that only just counts, found in one pixel and missed in the next, fades instead of stippling
						float zh = u_ViewOrigin.z + dnq * (u_HzmCont0.z + u_HzmCont1.z * nq.x * u_HzmCont0.w + u_HzmCont2.z * nq.y * u_HzmCont1.w);
						if (zh < P.z + 2.0)
							break;
						ek *= smoothstep(2.0, 12.0, zh - P.z) * (1.0 - smoothstep(0.45, 1.0, (dq - dnq) / (26.0 + 0.7 * sr)));
					}
					reflc = mix(reflc, texelFetch(u_HzmSceneColor, iq, 0).rgb, 0.85 * ek * smoothstep(0.10, 0.28, Fc) * (1.0 - smoothstep(0.55, 0.80, surfF)) * smoothstep(0.02, 0.10, swCov));     // (fades out where the trace is skipped: thick foam, the dry edge of the sheet)     // at a low angle only: looked down on, a mirrored post is a pale double beside the post
					break;
				}
				sr  += stp;
				stp *= 1.5;
			}
		}

		// glint: the legacy lobe (roughness floor 0.26 + Toksvig + range + haze): a narrower one is sparkle in motion
		float l1c  = clamp(length(s1), 0.2, 1.0);
		float l2c  = clamp(length(s2), 0.2, 1.0);
		float varc = 0.01 * ((1.0 - l1c) / l1c + (1.0 - l2c) / l2c);
		vec3  Lsc  = u_HzmWetSun.xyz;
		vec3  Hsc  = normalize(Lsc + E);
		float ac   = 0.0676 + min(2.0 * varc, 0.18) + (1.0 - fadeC) * 0.03 + 0.30 * hazeC;
		float nhc  = max(dot(Nn, Hsc), 0.0);
		float nlc  = max(dot(Nn, Lsc), 0.0);
		float d2c  = nhc * nhc * (ac - 1.0) + 1.0;
		float gc   = ac / (3.14159265 * d2c * d2c) * Fc * nlc / (4.0 * ndvC + 0.001) * 0.6;
		gc *= e * lmg * (1.0 - 0.4 * hazeC) * u_HzmWetSun.w * u_HzmWater.w;
		gc  = min(gc, 1.5);

		// ice crust / slush / floes: plates thicken toward the quay walls
		float iceA   = 0.0;
		vec3  iceCol = vec3(0.0);
		if (u_HzmCold1.w > 0.0)
		{
			vec2  quv  = (P.xy - u_HzmCold3.xy) * u_HzmCold3.zw;
			float bd   = texture2D(u_HzmQuayMap, quv).r * u_HzmCold4.x;
			float edge = pow(clamp(1.0 - bd / max(u_HzmCold4.y, 1.0), 0.0, 1.0), 1.2);
			if (edge > 0.02)
			{
				vec2  fp = P.xy + 18.0 * vec2(sin(33.0 * TW * t + P.y / 260.0), cos(27.0 * TW * t + P.x / 240.0));
				// two layers at non-commensurate scales, one rotated 30 deg, so the 256 px noise tile never shows as a grid;
				// the slush uses a third lookup at its own scale and rotation
				vec2  fr = vec2(fp.x * 0.8660 - fp.y * 0.5, fp.x * 0.5 + fp.y * 0.8660);
				vec3  nzA = texture2D(u_HzmFloeMap, fp / 700.0).rgb;
				vec3  nzB = texture2D(u_HzmFloeMap, fr / 1130.0 + vec2(0.37, 0.11)).rgb;
				vec3  nz  = clamp((nzA + nzB - vec3(1.0)) * 0.7071 + vec3(0.5), 0.0, 1.0);
				float nzS = clamp((texture2D(u_HzmFloeMap, fr / 290.0 + vec2(0.61, 0.23)).g + texture2D(u_HzmFloeMap, fp / 470.0).b - 1.0) * 0.7071 + 0.5, 0.0, 1.0);
				float cr = clamp((nz.r - (0.58 - 0.36 * edge)) * 4.5, 0.0, 1.0);
				cr = max(cr, clamp(edge - 0.85, 0.0, 1.0) * 4.0);
				float slush = clamp((nzS - 0.46) * 4.0, 0.0, 1.0) * edge * 0.95;
				iceA = clamp(cr + slush, 0.0, 1.0) * u_HzmCold1.w;
				vec4  ic = texture2D(u_HzmIceMap, fp / 330.0);
				float kk = clamp((ic.a - 0.15) / 0.5, 0.0, 1.0);
				iceCol = mix(vec3(0.07, 0.14, 0.20), vec3(0.78, 0.88, 0.96), kk) * (0.45 + 0.55 * min(lmb * 1.3, 1.4));
				float rim = step(0.02, iceA) * (1.0 - step(0.85, iceA));
				iceCol *= 1.0 - 0.45 * rim;
				iceCol = iceCol * 0.55 + envc * 0.04;
			}
		}

		// [omahawater] under one grey sky the mirror share carried no relief: from a low eye over the pale mid-depth water (the
		// view off the ramp) the sea was one flat tone. A face turned up mirrors more sky, a face turned to the eye shows the water.
		if (beach)
		{
			Fc = clamp(Fc * (1.0 + 1.1 * faceK), 0.0, 0.60) * mix(0.66, 1.0, smoothstep(50.0, 420.0, dist));     // the nearest water keeps its own colour
		}
		if (beach)
		{
			Fc *= 1.0 - 0.40 * bldK;     // less of the grey sky on it: blood in water is seen as its colour
		}
		vec3  wcol = body * (1.0 - Fc) + reflc * (beach ? 0.78 : 1.0) * mix(vec3(1.0), vec3(0.72, 0.26, 0.24), bldK) * Fc;     // blood: the sheen over it is red too, not a pink veil
		// whitecaps: foam on the steep crests of the swell, broken up by noise; more with a bigger swell, fading with range
		float wcap = 0.0;
		if (u_HzmCold5.x > 0.0)
		{
			// crest lines: foam only on the swell crests, in streaks along the wave front (noise stretched along it)
			vec2  dpw = vec2(-d1.y, d1.x);
			// [2026-12-22, dc20] THE PALE STRIPS WERE THESE WHITECAPS (r_hzmWaterSurfDbg 8192 took every one of them away and
			// nothing else did; r_hzmSurfProbe named only the water's own surfaces under them). Their noise was drawn out 28:1
			// along the crest: ruler-straight pale stripes 10..17 u wide and up to 400 u long, beside the wading men and from
			// above. On the beach now (wcNew): the noise is drawn out 5:1 and 4:1 only, a second gate and a ragged cut every
			// 130 u break a crest into caps (offline, wcap_sim.py: median half a body length, 99% under 2, longest 2.3; the
			// old form median 1.4, a third of them over 2, longest 5.9), and none lies within 350 u of the eye (all from
			// 900 u). Debug bit 32768 = the old form. Other maps keep the old form.
			bool  wcNew = beach && HzmDbgOff(32768.0) > 0.5;
			float aC  = dot(P.xy, dpw);
			float nW  = texture2D(u_HzmFloeMap, vec2(aC / (wcNew ? 700.0 : 4200.0), dot(P.xy, d1) / 150.0) + vec2(0.19, 0.43)).b;
			vec3  nHv = texture2D(u_HzmFloeMap, vec2(aC / (wcNew ? 260.0 : 900.0), dot(P.xy, d1) / 70.0) + vec2(0.71, 0.29)).rgb;     // fine breakup: thin broken lines, not blobs
			float nH  = nHv.g;
			wcap = 0.8 * smoothstep(0.86, 0.99, crest + (nW - 0.5) * 1.3) * smoothstep(0.42, 0.62, nH) * u_HzmCold5.x * clamp(u_HzmCold0.z / 1.8, 0.2, 1.0) * fadeC;
			if (wcNew)
			{
				wcap *= 1.5 * smoothstep(0.40, 0.56, nHv.r) * smoothstep(0.10, 0.35, abs(sin(3.14159265 * (aC + (nHv.b - 0.5) * 150.0) / 130.0)))
				        * smoothstep(350.0, 900.0, dist);
			}
			wcap *= beach ? 0.45 * smoothstep(500.0, 1400.0, sd) * (1.0 - 0.9 * smoothstep(1300.0, 3800.0, dist)) * HzmDbgOff(8192.0) : 1.0;     // the beach has its own white water inshore; fewer white horses outside
		}
		if (u_HzmCold6.y > 0.0 && u_HzmCold5.w > 0.5)
		{
			// surf lines parallel to the shore: where the shoreline sheet fades toward the sand, bands of foam run along it
			float rcoord = (u_HzmCold5.w < 1.5) ? var_St.x : var_St.y;
			float rampv  = clamp((u_HzmCold5.z - u_HzmCold5.y) * rcoord + u_HzmCold5.y, 0.0, 1.0);
			float band   = smoothstep(0.97, 0.62, rampv) * smoothstep(0.02, 0.28, rampv);
			float nS     = texture2D(u_HzmFloeMap, P.xy / 640.0 + vec2(0.52, 0.07)).r;
			float nS2    = texture2D(u_HzmFloeMap, P.xy / 210.0 + vec2(0.33, 0.58)).g;
			float nL     = texture2D(u_HzmFloeMap, P.xy / 1900.0 + vec2(0.81, 0.27)).b;
			// bands of uneven spacing; every band has its own thickness and a slow fade-out / re-form of its own
			float ph     = rcoord * (70.0 + 130.0 * (nL - 0.5) + 55.0) + (nS - 0.5) * 22.0 - 95.0 * TW * t;
			float bid    = floor((ph + 3.14159265) / TAU);
			float h1     = fract(sin(bid * 12.9898) * 43758.5453);
			float h2     = fract(sin(bid * 78.233 + 1.7) * 24634.6345);
			float life   = smoothstep(0.15, 0.60, 0.5 + 0.5 * sin(TW * (30.0 + floor(h2 * 40.0)) * t + bid * 2.3));
			float lines  = 0.5 + 0.5 * cos(ph);
			float fthr   = 0.50 + 0.40 * h1;
			wcap = max(wcap, band * smoothstep(fthr, fthr + 0.16, lines) * life * smoothstep(0.38, 0.62, nS2 + (nS - 0.5)) * u_HzmCold6.y * clamp(1.0 - dist / 7000.0, 0.0, 1.0));
		}
		if (u_HzmCont2.w > 0.5 && u_HzmCold6.w > 0.0)
		{
			// contact foam: a thin ring on the WATER next to something solid that stands at the waterline (a hedgehog, a post, a
			// hull, a quay wall). Eight exact-texel taps on a ring whose radius is the foam width in pixels; a tap counts only if the
			// occluder is clearly nearer than this water pixel AND its world position is within 50 u of the waterline and within
			// 100 u of this pixel on the ground - tall objects above the waterline never reach out sideways. No foam where this very
			// pixel has something just below the surface (that is the object itself showing through).
			float rpx = clamp(u_HzmCont4.y * ((u_HzmCold0.x < 1.5) ? 0.45 : 1.0) * (beach ? 0.55 + 0.75 * surge : 1.0) * u_HzmCont4.x / max(myD, 1.0), 2.0, 40.0);     // pens: a thin rim only; beach: the collar swells as a crest passes
			float acc = 0.0;
			// [omahawater, bug-14196] close to the eye the ring is wide and its eight taps are eight copies of the object's outline: where two
			// of them overlapped (a leg at the surface) a hard-edged pale tile lay on the water beside it. Near the eye the ring is
			// now bent and stretched by a fine pattern lying on the water, so its edge is ragged like foam, and it takes more than two
			// copies on one spot to make foam, which comes on softly. Bit 262144 = the old ring.
			float rgN = beach ? smoothstep(7.0, 14.0, rpx) * HzmDbgOff(262144.0) : 0.0;
			vec2  rgT = vec2(0.5);
			if (rgN > 0.0)
			{
				rgT = vec2(texture2D(u_HzmFloeMap, P.xy / 23.0).g, texture2D(u_HzmFloeMap, P.yx / 17.0 + vec2(0.41, 0.13)).g);
			}
			float rgA = (rgT.x - 0.5) * 2.4 * rgN;
			rpx *= 1.0 + (rgT.y - 0.65) * 1.1 * rgN;
			for (int k = 0; k < 8; k++)
			{
				float ang = 0.7853982 * float(k) + 0.3 + rgA;
				vec2  nuv = suv + vec2(cos(ang), sin(ang)) * rpx * u_HzmCont3.zw;
				// [omahawater] a tap off the screen fetched nothing (depth 0 = at the camera) and counted as an occluder: with
				// the eye low over the water a pale frame ran along the bottom and side edges of the screen
				// (every map. Shipped through v1.10.109 without it: bug-13701. With r_hzmWaterOmaha 0 that frame is the ONE
				// difference from the v1.10.109 picture; the commit before this one has the guard beach-only and is what the
				// off-switch proof was built from)
				if (nuv.x <= 0.0 || nuv.x >= 1.0 || nuv.y <= 0.0 || nuv.y >= 1.0)
				{
					continue;
				}
				float zn  = texelFetch(u_HzmDepthMap, ivec2(nuv / u_HzmCont3.zw), 0).r;
				float dn  = u_HzmCont3.y / (u_HzmCont3.x + (2.0 * zn - 1.0));
				if (zn < 0.9999 && zn > zGun && dn < myD - 24.0)
				{
					vec2 ndc = nuv * 2.0 - vec2(1.0);
					vec3 Wp  = u_ViewOrigin + (u_HzmCont0.xyz + u_HzmCont1.xyz * ndc.x * u_HzmCont0.w + u_HzmCont2.xyz * ndc.y * u_HzmCont1.w) * dn;
					acc += beach ? step(P.z - 1.0, Wp.z) * step(Wp.z, P.z + 10.0) * step(length(Wp.xy - P.xy), 30.0) * 1.6     // beach: only where the thing ENTERS the water (a leaning post overhead drew a pale double of itself on the water), and the sand under the sheet is no post
				             : step(abs(Wp.z - P.z), 50.0) * step(length(Wp.xy - P.xy), 100.0);
				}
			}
			float nC = texture2D(u_HzmFloeMap, P.xy / 150.0 + vec2(0.27, 0.64)).g;
			float cf = smoothstep(0.15 + 0.30 * rgN, 0.65 + 0.55 * rgN, acc / 8.0) * (1.0 - 0.45 * rgN) * smoothstep(0.25, 0.60, nC + 0.35) * (beach ? max(smoothstep(4.0, 30.0, gapOwn), step(gapOwn, 1.5)) : smoothstep(10.0, 60.0, gapOwn)) * u_HzmCold6.w;
			wcap = max(wcap, cf * clamp(1.0 - dist / 3500.0, 0.0, 1.0) * (beach ? (0.60 + 0.40 * surge) * swCov : 1.0));
		}
		if (wkF > 0.0)
		{
			// the lee streak: foam drawn out along the flow, coming and going
			float nK = texture2D(u_HzmFloeMap, vec2(P.x / 26.0, P.y / 95.0 + 0.045 * t)).g + texture2D(u_HzmFloeMap, P.xy / 150.0 + vec2(0.27, 0.64)).r - 0.5;
			wcap = max(wcap, wkF * smoothstep(0.42, 0.70, nK) * 0.55 * swCov);
		}
		wcap = max(wcap, shoreF * 0.75);     // [2026-11-13] water extras: the shore line is foam
		// [2026-11-13] Omaha surf: white water in the overcast dday2 light - grey-white from the sky it sits under, never
		// brilliant (bug-2519's bloom budget), lighter where it is fresh
		// [2026-12-22, coordinator] BLOOD OVER FOAM NEVER READS BRIGHTER THAN BLOOD ON OPEN WATER. The froth over blood was
		// tinted pink (1.0, 0.74, 0.72): foam is the brightest thing on the water, so a cloud lying half on the wash foam
		// read as a brighter red than the same cloud on open water (dc21, the wash from above: red 101 against 65). Now
		// the froth over blood is a dusky red (0.62, 0.36, 0.34) and its colour is scaled down until its red is no more
		// than the red of the blooded water under it. Debug bit 131072 = the old pink.
		vec3  wPre = wcol;
		bool  bfOld = beach && HzmDbgOff(131072.0) < 0.5;
		float bfK  = min(bldK * 1.2, 1.0);
		wcol = beach ? mix(wcol, mix(envc, vec3(0.84, 0.86, 0.85), 0.62) * 0.70 * mix(vec3(1.0), bfOld ? vec3(1.0, 0.74, 0.72) : vec3(0.62, 0.36, 0.34), bfK) * (vec3(swShade) + max(1.0 - swShade, 0.0) * vec3(-0.14, 0.12, 0.09)), clamp(surfF, 0.0, (u_HzmFx1.w != 0.0) ? 0.95 : 0.86))     // the hollows in the foam take the water's colour, not soot
		             : mix(wcol, mix(envc, vec3(0.80, 0.81, 0.80), 0.45) * 0.68, surfF * 0.65);
		if (beach && !bfOld && bldK > 0.0 && wcol.r > wPre.r)
		{
			wcol *= mix(1.0, wPre.r / wcol.r, bfK);
		}
		// [v2] impacts and wakes churn the water rather than paint it white: aerated water is the water's own colour lifted
		// toward what it reflects, lit by the same baked light, so it stays dim at night and grey under an overcast sky
		vec3 churn = max(wcol * 1.8 + envc * 0.35, envc * 0.75) * (0.55 + 0.45 * min(lmb * 1.2, 1.0));     // never below a share of the sky it mirrors: still reads at night
		wcol = mix(wcol, churn, fxFoam * 0.75);
		wcol = mix(wcol, vec3(0.74, 0.80, 0.82) * (0.40 + 0.60 * min(lmb * 1.3, 1.2)), wcap * 0.9);
		// [2026-12-22, coordinator, after dc22] the churn of impacts, the whitecaps and the shore foam are white layers too
		// and they go on after the clamp above: over blood the foam was still the brighter of the two (red 67 on the foam
		// against 44 on open water). The clamp again, after the last white layer, and at full weight from a thin cloud on.
		if (beach && !bfOld && bldK > 0.0 && wcol.r > wPre.r)
		{
			wcol *= mix(1.0, wPre.r / wcol.r, min(bldK * 2.5, 1.0));
		}
		vec3  col  = mix(wcol + u_HzmWetSunCol.rgb * gc * 0.6 * (1.0 - wcap), iceCol, iceA);
		col = mix(col, u_GlobalFogColor.rgb * (beach ? 0.80 : 1.0), fC * (beach ? 0.55 : 1.0));     // the beach: the far sea a shade under the sky, no white band on the horizon
		float ramp = 1.0;
		if (u_HzmCold5.w > 0.5)
		{
			float rc = (u_HzmCold5.w < 1.5) ? var_St.x : var_St.y;
			ramp = clamp((u_HzmCold5.z - u_HzmCold5.y) * rc + u_HzmCold5.y, 0.0, 1.0);
		}
		if (beach)
		{
			// [omahawater] the water covers what it covers completely (its see-through is in its colour); landward of the
			// swash front only the sand it left wet: a third darker, the sky on it while it is fresh, and the foam line
			float Fs  = min(0.03 + 1.5 * pow(1.0 - max(E.z, 0.0), 5.0), 0.50) * max(swShn, 0.35 * swWet);
			float stn = texture2D(u_HzmFloeMap, HzmSm(P.xy / 410.0 + vec2(0.17, 0.83))).r + 0.6 * texture2D(u_HzmFloeMap, HzmSm(P.xy / 97.0)).g - 0.3;
			float stK = smoothstep(0.56, 0.74, stn) * (0.35 + 0.65 * swWet) * 0.62 * min(u_HzmFx2.w, 1.0) * smoothstep(3.0, 26.0, sd + 32.0) * (1.0 - smoothstep(150.0, 230.0, sd));
			float aS  = 1.0 - (1.0 - 0.46 * swWet) * (1.0 - Fs) * (1.0 - swLeft) * (1.0 - stK);
			vec3  cS  = envc * Fs * (1.0 - swLeft) + mix(envc, vec3(0.84, 0.86, 0.85), 0.62) * 0.66 * swLeft * mix(vec3(1.0), vec3(1.0, 0.62, 0.60), stK) + vec3(0.13, 0.010, 0.008) * stK * (1.0 - swLeft);
			cS = mix(cS, u_GlobalFogColor.rgb * aS, fC);
			float aB  = farK * u_HzmCold0.y * u_HzmWater.x * ramp;
			gl_FragColor = vec4(col * swCov + cS * (1.0 - swCov), swCov + aS * (1.0 - swCov)) * aB;
			return;
		}
		float ac2 = farK * u_HzmCold0.y * u_HzmWater.x * ramp * ((u_HzmCold0.x < 1.5) ? 1.0 : shallowK);     // the pens' water is opaque by design; only open water lets things at the surface show through
		ac2 = mix(farK * u_HzmWater.x, ac2, shoreA);     // [2026-11-13] the shore edge carries the bed itself: cover the retail layer there
		gl_FragColor = vec4(col * ac2, ac2);
		return;
	}

	// Toksvig: each layer's mip-averaged normal is shorter where it is rough; that is slope variance
	float l1  = clamp(length(s1), 0.2, 1.0);
	float l2  = clamp(length(s2), 0.2, 1.0);
	float var = amp1 * amp1 * (1.0 - l1) / l1 + amp2 * amp2 * (1.0 - l2) / l2;
	vec3  N   = normalize(vec3(s1.xy * amp1 + s2.xy * amp2, 1.0));

	// Schlick, water F0 0.02, capped. [waterfix] no longer x e: where the ray is blocked the water still reflects -
	// the scenery's dim stand-in below - instead of nothing
	float ndv = max(dot(N, E), 0.001);
	float F   = min(0.02 + 0.98 * pow(1.0 - ndv, 5.0), 0.60);

	// the sky it reflects, fogged exactly as gl2 fogs the visible sky at zFar (r_globalFogSky)
	vec3 R = reflect(-E, N);
	R.z = max(R.z, 0.03);
	R = normalize(R);
	vec3  env  = mix(u_HzmWetSkyH.rgb, u_HzmWetSkyZ.rgb, smoothstep(0.0, 0.6, R.z));
	float haze = 0.0;
	float f    = 0.0;
	if (u_GlobalFogColor.a > 0.0)
	{
		// [2026-10-05] the sky fog model (u_HzmSkyFog.w = H > 0): the reflected sky is fogged as the visible sky now is,
		// by the reflected ray's elevation - no longer at zFar (tr_shade.c RB_HZM_SkyFogUniforms)
		float zf = (u_HzmSkyFog.w > 0.0) ? u_HzmSkyFog.w / max(R.z, 0.03)
		                                 : u_GlobalFogParams.y / min(u_GlobalFogParams.x + 1.0, -0.000001);
		haze = clamp(clamp((zf - u_GlobalFogParams.z) * u_GlobalFogParams.w, 0.0, 1.0) * u_GlobalFogColor.a, 0.0, 1.0);
		// generic_fp ApplyGlobalFog's fraction, term for term
		float dp = u_GlobalFogParams.y / min(u_GlobalFogParams.x + (2.0 * gl_FragCoord.z - 1.0), -0.000001);
		f = clamp(clamp((dp - u_GlobalFogParams.z) * u_GlobalFogParams.w, 0.0, 1.0) * u_GlobalFogColor.a, 0.0, 1.0);
	}
	env = mix(env, u_GlobalFogColor.rgb, haze);
	env = mix(env * (0.55 * lmb), env, e);     // [waterfix] blocked ray: a dim stand-in for the mirrored bank / wall / hull

	// sun / moon glint: roughness floor 0.26 widened by Toksvig variance, range and haze (a fogged sky has no crisp
	// disc to reflect) - a narrower lobe is single-pixel sparkle in motion
	vec3  Ls = u_HzmWetSun.xyz;
	vec3  Hs = normalize(Ls + E);
	float a  = 0.0676 + min(2.0 * var, 0.18) + (1.0 - fade) * 0.03 + 0.30 * haze;
	float nh = max(dot(N, Hs), 0.0);
	float nl = max(dot(N, Ls), 0.0);
	float d2 = nh * nh * (a - 1.0) + 1.0;
	float g  = a / (3.14159265 * d2 * d2) * F * nl / (4.0 * ndv + 0.001) * 0.6;
	g *= e * lmg * (1.0 - 0.4 * haze) * u_HzmWetSun.w * u_HzmWater.w;     // e again: the twin's F already carries it
	g  = min(g, 1.5);

	// premultiplied and self-fogged: over an already-fogged base, rgb = add * (1 - f) + fogColor * f * F, alpha = F
	vec3 add = env * F + u_HzmWetSunCol.rgb * (g * 0.6);
	F   *= u_HzmWater.x;
	add *= u_HzmWater.x;
	gl_FragColor = vec4(add * (1.0 - f) + u_GlobalFogColor.rgb * (F * f), F);
}
