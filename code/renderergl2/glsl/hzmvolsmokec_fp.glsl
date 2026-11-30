// HZM volumetric smoke - the composite (tr_hzm_volsmoke.c). Full resolution onto the HDR scene, blend ONE, SRC_ALPHA:
// dst * T + L. The trace is 1/2 or 1/4 res; each of the 4 nearest trace texels is weighted bilinearly AND by how close
// the depth it was traced against (re-read at the exact scene pixel the trace used) is to this pixel's depth, so smoke
// traced against a far wall never bleeds onto a near post (the halo at a silhouette), and the reverse.
// NOTE: no double quotes anywhere in this file - stringify embeds it as a C string literal.

uniform sampler2D u_TextureMap;   // scene depth snapshot (R32F window depth)
uniform sampler2D u_VclCloud;     // the trace target (premultiplied L, T)
uniform vec4 u_HzmCont3;          // proj[10], proj[14], trace divisor, debug
uniform vec4 u_HzmFx0;            // view viewport x, y, w, h (scene px)
uniform vec4 u_HzmFx1;            // traced w, h, 1 / target w, 1 / target h

float Lin(float z)
{
	if (z > 0.9999999)
	{
		return 1.0e6;
	}
	return u_HzmCont3.y / min(u_HzmCont3.x + (2.0 * z - 1.0), -0.000001);
}

void main()
{
	float res = u_HzmCont3.z;
	ivec2 fp = ivec2(gl_FragCoord.xy);
	float zc = Lin(texelFetch(u_TextureMap, fp, 0).r);
	vec2 lp = (gl_FragCoord.xy - u_HzmFx0.xy) / res - 0.5;
	ivec2 c0 = ivec2(floor(lp + 0.5));
	ivec2 tmax = ivec2(u_HzmFx1.xy) - 1;
	ivec2 vmax = ivec2(u_HzmFx0.zw) - 1;
	float tol = max(zc * 0.04, 6.0);

	// 3x3 trace texels round the nearest one, a 1.5-texel tent (it also smooths the march's jitter pattern)
	// times the depth similarity
	vec4 sum = vec4(0.0);
	float wsum = 0.0;
	float dsum = 0.0;
	float dw = 0.0;
	vec4 best = vec4(0.0, 0.0, 0.0, 1.0);
	float bestD = 1.0e9;
	for (int k = 0; k < 9; k++)
	{
		ivec2 off = ivec2(k - (k / 3) * 3 - 1, k / 3 - 1);
		ivec2 tk = clamp(c0 + off, ivec2(0), tmax);
		ivec2 dp = ivec2(u_HzmFx0.xy) + min(ivec2(floor((vec2(tk) + 0.5) * res)), vmax);
		float zk = Lin(texelFetch(u_TextureMap, dp, 0).r);
		vec4 c = texelFetch(u_VclCloud, tk, 0);
		float q = floor(c.a);
		c.a -= q;                            // a = opaque-depth bucket + transmittance (the trace's packing)
		vec2 dd = abs(vec2(tk) - lp);
		float wb = max(1.5 - dd.x, 0.0) * max(1.5 - dd.y, 0.0);
		float dz = abs(zk - zc);
		float w = wb * exp(-dz / tol);
		sum += c * w;
		wsum += w;
		if (q < 4094.5)
		{
			dsum += (q * 4.0 + 2.0) * w;
			dw += w;
		}
		if (dz < bestD)
		{
			bestD = dz;
			best = c;
		}
	}
	vec4 r = (wsum > 0.0001) ? sum / wsum : best;

	// depth: where the smoke is more than half opaque, the depth it got so (not behind the scene), else unchanged
	float zs = texelFetch(u_TextureMap, fp, 0).r;
	gl_FragDepth = zs;
	if (r.a < 0.5 && dw > 0.0001)
	{
		float d = min(dsum / dw, zc);
		gl_FragDepth = clamp((u_HzmCont3.y / max(d, 1.0) - u_HzmCont3.x) * 0.5 + 0.5, 0.0, zs);
	}

	if (u_HzmCont3.w > 0.5 && u_HzmCont3.w < 1.5)
	{
		gl_FragColor = vec4(r.rgb, 0.0);          // debug 1: the smoke alone, over black
		return;
	}
	if ((u_HzmCont3.w > 1.5 && u_HzmCont3.w < 2.5) || u_HzmCont3.w > 4.5)
	{
		gl_FragColor = vec4(vec3(r.a), 0.0);      // debug 2: transmittance (x ground shadow)
		return;
	}
	gl_FragColor = r;
}
