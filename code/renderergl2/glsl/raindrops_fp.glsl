// HZM gl2 POST-FX PORT (bug-1150): byte-port of renderergl1's RAINDROPS_FS
// (tr_postprocess_gl1.c) - refractive water beads and vertical trickles on the lens while the
// player is out in the rain. Driven by the same levers: master r_ppRainDrops, strength
// r_ppRainAmount, and the per-frame wetness r_ppRainWet that the CGAME publishes (0..1 = rain
// intensity AND under open sky, eased so beads build and dry). The cgame is renderer-agnostic,
// so that signal is already being published when gl2 is the active renderer.
//
// gl1 uses three of its own uniforms; gl2 packs them into u_Color, which FBO_Blit sets as
// UNIFORM_COLOR. The name u_Color is load-bearing - see bug-1148.
//
// NOTE: no double quotes anywhere in this file - the stringify build step emits it as a C
// string literal without escaping, so a quote even inside a comment breaks the build.

uniform sampler2D u_TextureMap;
uniform vec4      u_Color;      // (wet 0..1, time in seconds, aspect w/h, 1 = the old beads, 2 = spray thrown on the view, 3 = rain on it)

varying vec2      var_TexCoords;

float h21(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

// one grid layer of beads -> returns (refraction dir .xy, bead mask .z)
vec3 dropLayer(vec2 uv, float cells, float speed, float t, float aspect)
{
	vec2 suv = vec2(uv.x * aspect, uv.y);          // square cells so beads are not oval
	vec2 g   = suv * cells;
	g.y -= t * speed;                              // the layer drifts DOWN (v increases upward here)

	vec2 id = floor(g);
	vec2 f  = fract(g) - 0.5;

	float present = step(0.55, h21(id + 11.3));    // ~45% of cells carry a bead
	vec2  c   = vec2((h21(id + 1.7) - 0.5) * 0.5, (h21(id + 5.1) - 0.5) * 0.5);
	float rad = 0.16 + 0.18 * h21(id + 3.9);
	float dd  = length(f - c);
	float drop = present * smoothstep(rad, rad * 0.3, dd);

	return vec3((f - c) * drop, drop);
}

// vertical TRICKLES: a drop head slides DOWN a column and leaves a fading wet trail above it
vec3 trickleLayer(vec2 uv, float cols, float t, float aspect)
{
	float colf = uv.x * aspect * cols;
	float col  = floor(colf);
	float seed = h21(vec2(col, 7.3));
	float present = step(0.62, h21(vec2(col, 2.1)));   // ~38% of columns carry a trickle
	float spd = 0.10 + seed * 0.22;
	float hy  = 1.0 - fract(t * spd + seed * 11.0);
	float cx  = col + 0.35 + 0.30 * h21(vec2(col, 5.0));
	float dx  = colf - cx;
	float xmask = smoothstep(0.42, 0.0, abs(dx));
	float above = uv.y - hy;
	float trail = smoothstep(0.16 + seed * 0.20, 0.0, above) * step(0.0, above);
	float head  = smoothstep(0.03, 0.0, abs(uv.y - hy));
	float amt   = present * xmask * max(trail * 0.45, head);

	return vec3(-dx * 0.5 * amt, head * 0.6 * amt, amt);
}

// [omahawater] SPRAY ON THE VIEW (u_Color.w = 2). A drop lands at a place of its own, clings for a moment, then most of them
// let go and run down, faster and faster and a little crooked, losing water on the way: the head shrinks, the wet track
// behind it dries from the top. Each lives its own 1.6 to 3.4 s and never comes back at the same place. How wet the view is
// decides how many there are, not how faint they all look, so they go one by one.
// returns (refraction dir .xy, water .z)
vec3 sprayLayer(vec2 uv, float cells, float seed, float wet, float t, float aspect)
{
	vec2  g   = vec2(uv.x * aspect, uv.y) * cells;
	vec3  sum = vec3(0.0);
	float cx  = floor(g.x);
	// a drop may run up to two and a half cells down out of its own: this cell and the three above it
	for (int k = 0; k < 4; k++)
	{
		vec2  id  = vec2(cx, floor(g.y) + float(k));
		float h0  = h21(id + seed);
		float lf  = 1.6 + 1.8 * h0;
		float ph  = t / lf + h0 * 17.0;
		float n   = mod(floor(ph), 512.0);
		float a   = fract(ph);
		float h1  = h21(id + vec2(n * 0.37 + seed, n * 0.71));
		float h2  = h21(id + vec2(n * 0.53 + 3.1, seed + n * 0.19));
		float h3  = h21(id + vec2(seed + n * 0.29, n * 0.43 + 7.7));
		float amt = smoothstep(0.0, 0.10, 0.62 * wet - h1);     // it shrinks away as the view dries, it does not blink out
		if (amt <= 0.0)
			continue;
		float rad = 0.055 + 0.11 * h2 * h2;
		float go  = smoothstep(0.12 + 0.30 * h3, 1.0, a);
		float run = (h3 > 0.30) ? go * go * (0.7 + 1.7 * h2) : 0.0;
		vec2  c   = id + vec2(0.22 + 0.56 * h2, 0.25 + 0.5 * h3);
		c.x += 0.05 * sin(run * 9.0 + h1 * 40.0) * min(run * 2.0, 1.0);
		float dry = 1.0 - smoothstep(0.62, 1.0, a);
		float r   = rad * (1.0 - 0.45 * go) * sqrt(dry * amt);
		vec2  d   = g - vec2(c.x, c.y - run);
		d.y *= (d.y > 0.0) ? 1.0 / (1.0 + 1.2 * min(run, 1.0)) : 1.0;     // a running drop is drawn out upward
		d.x *= 1.0 + 0.16 * sin(d.y * 23.0 + h1 * 30.0);                   // and no true circle
		float m   = 1.0 - smoothstep(0.55 * r, r + 0.004, length(d));
		// the track: thinner than the drop, broken, dry at its top first
		float up  = g.y - (c.y - run);
		float tl  = run * (1.0 - 0.75 * smoothstep(0.35, 1.0, a));
		float tx  = g.x - c.x - 0.03 * sin(up * 7.0 + h2 * 20.0);
		float tk  = (1.0 - smoothstep(0.25 * r, 0.62 * r + 0.004, abs(tx))) * step(0.0, up) * (1.0 - smoothstep(0.6 * tl, tl + 0.01, up))
		            * smoothstep(0.25, 0.65, h21(floor(vec2(id.x, g.y * 7.0)) + n)) * 0.40 * dry;
		sum += vec3(d / max(r, 0.02) * m, m) + vec3(tx / max(r, 0.02) * tk, 0.0, tk);
	}
	return sum;
}

// RAIN ON THE VIEW (u_Color.w = 3), for every map where it rains. The old beads were lit up by a fixed amount and crept along
// together: on a dark map a dotted screen. These only bend what is behind them, and each lives its own short life. One drop
// to a cell and one cell to a pixel, or the pass costs more than the beads did: the big ones have a cell three times as tall
// as wide and run down inside it, the small ones cling where they land.
// returns (refraction dir .xy, water .z)
float hd1(vec2 p)
{
	vec3 q = fract(vec3(p.xyx) * 0.1031);
	q += dot(q, q.yzx + 33.33);
	return fract((q.x + q.y) * q.z);
}

vec3 rainLayer(vec2 g, float tall, float seed, float wet, float t)
{
	float cx  = floor(g.x);
	g.y += tall * hd1(vec2(cx, seed));                         // the columns do not share their rows
	vec2  id  = vec2(cx, floor(g.y / tall));
	float h0  = hd1(id + seed);
	float ph  = t / (0.8 + 0.4 * tall * (0.5 + h0)) + h0 * 17.0;
	float n   = mod(floor(ph), 512.0);
	float amt = 0.62 * wet - hd1(id + vec2(n * 0.37 + seed, n * 0.71));     // how wet the view is decides how many there are
	if (amt <= 0.0)
		return vec3(0.0);
	amt = min(amt * 12.0, 1.0);
	float a   = fract(ph);
	float h2  = hd1(id + vec2(n * 0.53 + 3.1, seed + n * 0.19));
	float h3  = hd1(id + vec2(seed + n * 0.29, n * 0.43 + 7.7));
	float go  = (tall > 1.5) ? smoothstep(0.05 + 0.25 * h3, 1.0, a) : 0.0;
	float run = go * go * tall * (0.30 + 0.30 * h2);
	float dry = 1.0 - smoothstep(0.60, 1.0, a);
	float r   = (0.07 + 0.11 * h2 * h2) * (1.0 - 0.45 * go) * sqrt(dry * amt);
	float x   = g.x - cx - (0.24 + 0.52 * h3) - 0.05 * sin(run * 9.0 + h2 * 40.0) * min(run * 2.0, 1.0);
	float y   = g.y - id.y * tall - ((tall > 1.5) ? tall * (0.70 + 0.20 * h2) : 0.25 + 0.50 * h2) + run;     // > 0 above the drop
	vec2  d   = vec2(x * (1.0 + 0.16 * sin(y * 23.0 + h3 * 30.0)), (y > 0.0) ? y / (1.0 + 1.2 * min(run, 1.0)) : y);
	float m   = 1.0 - smoothstep(0.78 * r, r + 0.004, length(d));
	// the wet track behind a drop that runs: thinner than it, dry at its top first
	float tl  = run * (1.0 - 0.75 * smoothstep(0.35, 1.0, a));
	float tk  = (y > 0.0 && y < tl) ? (1.0 - smoothstep(0.25 * r, 0.62 * r + 0.004, abs(x))) * (1.0 - y / tl) * 0.45 * dry : 0.0;
	return vec3((d * m + vec2(x * tk, 0.0)) / max(r, 0.02), m + tk);
}

void main()
{
	float wet    = clamp(u_Color.x, 0.0, 1.0);
	float t      = u_Color.y;
	float aspect = u_Color.z;

	if (u_Color.w > 2.5)
	{
		vec2  uv = vec2(var_TexCoords.x * aspect, var_TexCoords.y);
		vec3  s  = rainLayer(uv * 5.0, 3.0, 11.3, wet, t) + rainLayer(uv * 9.0 + vec2(0.37, 0.21), 1.0, 47.9, wet, t + 19.0);
		if (s.z <= 0.0)
		{
			gl_FragColor = vec4(texture2D(u_TextureMap, var_TexCoords).rgb, 1.0);     // nearly all of the picture
			return;
		}
		float m  = clamp(s.z, 0.0, 1.0);
		// a strong small lens: a drop before the dark ground holds a bit of the sky above it, upside down
		vec3  c1 = texture2D(u_TextureMap, var_TexCoords - s.xy * vec2(1.0 / aspect, 1.0) * 0.080 * m).rgb;
		// a drop on a lamp catches its light: what it bends in from the dark beside it must not punch a hole into the lamp
		c1 = max(c1, texture2D(u_TextureMap, var_TexCoords).rgb * (1.0 - 0.15 * m));
		// before an even sky a lens alone cannot be seen: its rim is dark, darkest above, its lower half gathers light and it
		// carries a small light spot. All in proportion to what is behind it, so that no drop glows on a dark map
		float q  = length(s.xy) / max(m, 0.10);
		float hl = 1.0 - smoothstep(0.10, 0.34, length(s.xy / max(m, 0.10) - vec2(-0.30, 0.38)));
		float k  = m * (0.10 - 0.42 * smoothstep(0.40, 0.95, q) * (0.75 + 0.25 * s.y) + 0.16 * clamp(-s.y, 0.0, 1.0) * (1.0 - q) + 0.55 * hl);
		gl_FragColor = vec4(c1 * max(1.0 + k, 0.0), 1.0);
		return;
	}

	if (u_Color.w > 1.5)
	{
		vec3  s  = sprayLayer(var_TexCoords, 5.0, 11.3, wet, t, aspect) + sprayLayer(var_TexCoords + vec2(0.37, 0.21), 9.0, 47.9, wet, t + 19.0, aspect);
		float m  = clamp(s.z, 0.0, 1.0);
		// a drop is a small lens: what is behind it shows upside down and close to its middle; its upper rim is dark, its
		// lower rim catches the sky. No veil over it
		vec3  c0 = texture2D(u_TextureMap, var_TexCoords - s.xy * vec2(1.0 / aspect, 1.0) * 0.040 * m).rgb;
		c0 *= 1.0 - (0.10 * clamp(s.y, 0.0, 1.0) - 0.07 * clamp(-s.y, 0.0, 1.0)) * m;
		gl_FragColor = vec4(c0, 1.0);
		return;
	}

	vec3 a = dropLayer(var_TexCoords,  8.0, 0.06, t,        aspect);
	vec3 b = dropLayer(var_TexCoords, 14.0, 0.10, t + 27.0, aspect);
	vec3 c = trickleLayer(var_TexCoords, 7.0, t, aspect);

	vec2  dir  = a.xy + b.xy * 0.8 + c.xy;
	float mask = clamp(a.z + b.z + c.z, 0.0, 1.0);
	vec2  off  = dir * vec2(1.0 / aspect, 1.0) * 0.05 * wet;   // refraction (undo aspect on x)

	vec3 col = texture2D(u_TextureMap, var_TexCoords + off).rgb;
	col += mask * 0.07 * wet;                                  // faint wet glint on beads + trickles

	gl_FragColor = vec4(col, 1.0);
}
