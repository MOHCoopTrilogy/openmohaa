/*
===========================================================================
HZM coop - WATER PASS for allowlisted world water (r_hzmWater). docs/proposals/water_wetness_2026-09-27 (plan.md W3).

WHAT. One extra draw over a real water surface, after its retail stages and before the fog pass: a Fresnel sky
reflection with two world-space ripple layers, a soft sun/moon glint, and no sky where the reflected ray runs into a
roof, a hull or a quay wall. glsl/hzmwater_fp.glsl is the look; the offline twin that fixed every constant is tools/ww_look.py
hzm_water (lookdev/RUBRIC.md: no added sparkle, seams <= 1.07, far field stable, motion checked).

WHERE (the vet's rules, all enforced here or in the shader):
  * ONLY the shaders in hzm_waterwet.h HZM_WaterAllowIndex, tagged at BSP load (R_HZMWetTagShader). No Omaha shader
    is on that list, and the pass ALSO refuses the five Omaha BSPs by name (tr.hzmOmahaWorld).
  * only the world entity's main view: no bmodel, no portal / mirror / sky portal, no shadow or cube view, no depth
    prepass, no 2D.
  * only horizontal faces (the BSP face normal's z >= 0.7) seen from above (the shader discards the rest).

HOW IT DRAWS (the RB_FogPass recipe, tr_shade.c): the same tess, the same deform (ComputeDeformValues -> the
USE_DEFORM_VERTEXES variant), LEQUAL, no depth write. Output is premultiplied (ONE, ONE_MINUS_SRC_ALPHA) and fogged
by the pass itself with generic_fp's global-fog fraction, so over the already-fogged retail colour the result equals
fogging the combined colour once.

OFF. r_hzmWater is flags 0, "-1" = HZM_WATER_AUTO (1, ON, since v1.10.3). With the master off (and after its 1.5 s fade) the pass
returns before touching any GL state: the frame is byte-identical to a build without it. A flip eases over 1.5 s.

BUILT ONCE PER MAP LOAD (R_HZMWaterBuild, from R_HZMWetBuild), only on a non-Omaha map that has allowlisted water:
  * a 256^2 tileable ripple normal map, RGBA8, uncompressed, mipmapped - the Toksvig term reads the shortening of the
    mip-averaged normal, so it must never be block-compressed or renormalised (tools/ww_look.py make_ripple_normal:
    a filtered-noise spectrum, k^-2.2 * exp(-(k / 0.18 N)^2), no wavelengths above half the tile, normals from
    wrapped central differences, slope scaled so the 99th percentile is 0.55).
  * per allowlisted shader NAME, the 90th percentile of its own lightmap's luminance over its surfaces (read back
    from the lightmap texture the shader samples, so overbright, r_mergeLightmaps and HDR lightmaps are all already
    applied): the glint is gated relative to that, so no glint in the water's own baked shadow (vet #13).
  * the occlusion is tr_hzm_wet.c's rain-occlusion map itself (the sigma-48 soft copy is gone, waterfix 2026-10-05).
===========================================================================
*/

#include "tr_local.h"
#include "tr_dsa.h"
#include "tr_fbo.h"
#include "../renderercommon/hzm_waterwet.h"
#include "../renderercommon/hzm_storm.h" // HZM coop [2026-09-28] storm darkness
#include "../qcommon/hzm_swell.h"        // HZM [omahawater] the Omaha swell as one function (renderer, client game, shaders)
void R_HZM_StormWetUniforms( shaderProgram_t *sp );   // tr_hzm_wet.c
qboolean RB_HZM_SceneDepthSnapshot( void );           // tr_backend.c
void RB_HZM_BindSceneDepth( void );
void RB_HZM_RestoreViewport( void );                  // tr_backend.c
static float HZM_WaterFade( void );

#define HZM_V4(v, a, b, c, d) ( (v)[0] = (a), (v)[1] = (b), (v)[2] = (c), (v)[3] = (d) )
#define HZM_RIPPLE_SIZE     256         // power of two: the FFT below
#define HZM_RIPPLE_SLOPE    0.55f
#define HZM_WATER_TIMEWRAP  1000.0      // every scroll speed x 1000 s is a whole number of tiles: the wrap is seamless

static cvar_t *r_hzmWater;
static cvar_t *r_hzmWaterDbg;
static cvar_t *r_hzmWaterPlanar;     // 1 = render the planar reflection of COLD preset water; 0 (default, until proven) = sky probe only
static cvar_t *r_hzmWaterPlanarMaxEye;   // HZM [sh_drop round 3] max eye height above the plane for the planar pass
static cvar_t *r_hzmWaterPlanarEyeMaps;  // ... on these maps (default t1l1 t1l1_sml: the drop's 20 k farplane)
static cvar_t *r_hzmWaterPlanarDbg;  // debug bits: 1 NO oblique clip (it is on by default since 2026-11-11), 4 isMirror off, 8 no axis reflection, 16 render without VPF_NOVIEWMODEL
qboolean hzmWaterColorSnapValid;     // the scene colour snapshot of THIS view (water extras: shore edge), same lifetime
qboolean hzmWaterSnapValid;          // the scene-depth snapshot of THIS view was taken at its first preset water batch (reset in RB_DrawSurfs)
int hzmPlanarNoOblique;              // read by R_SetupProjection (tr_main.c)
static cvar_t *r_hzmWaterPlanarRange;
static int s_waterSeenFrame = -100000; // [2026-11-12] tr.frameCount when a main view last drew cold-preset water (the AUTO planar gate)
static float s_waterSeenZ;            // ... the height of that water nearest below the eye (the plane to mirror next frame)
static float s_waterSeenD;
static float s_planarZ;               // the plane the mirrored view of THIS frame was rendered for
// [2026-11-12] SEEN, not drawn: each candidate water batch is drawn inside an occlusion query (ANY/SAMPLES_PASSED); the
// results are read three frames later (no stall) and only water with visible pixels keeps the mirrored view alive.
#define HZM_WQ_SLOTS 3
#define HZM_WQ_MAX   64
static GLuint	s_wq[HZM_WQ_SLOTS][HZM_WQ_MAX];
static float	s_wqZ[HZM_WQ_SLOTS][HZM_WQ_MAX];
static int		s_wqN[HZM_WQ_SLOTS], s_wqFrame[HZM_WQ_SLOTS] = { -1, -1, -1 };
static qboolean	s_wqInit;
static int		s_wqPending;          // the batch being drawn is a candidate (its height in s_wqPendZ)
static float	s_wqPendZ;

static void HZM_WaterSeen( float bz, float d )
{
	if ( s_waterSeenFrame != tr.frameCount ) {
		s_waterSeenD = 1.0e30f;
	}
	if ( d > 8.0f && d < s_waterSeenD ) {
		s_waterSeenD = d;
		s_waterSeenZ = bz;
	}
	s_waterSeenFrame = tr.frameCount;
}

// read the slot this frame reuses (three frames old): any sample passed -> that water was seen
static void HZM_WaterQueryHarvest( int slot )
{
	int i;
	for ( i = 0; i < s_wqN[slot]; i++ ) {
		GLuint avail = 0, n = 0;
		qglGetQueryObjectuiv( s_wq[slot][i], GL_QUERY_RESULT_AVAILABLE, &avail );
		if ( !avail ) {
			continue;
		}
		qglGetQueryObjectuiv( s_wq[slot][i], GL_QUERY_RESULT, &n );
		if ( n ) {
			HZM_WaterSeen( s_wqZ[slot][i], backEnd.viewParms.or.origin[2] - s_wqZ[slot][i] );
		}
	}
	s_wqN[slot] = 0;
}
static cvar_t *r_hzmWaterBody;       // tuning: multiplies the preset body colours (default 2.0)
static cvar_t *r_hzmWaterIce;        // tuning: ICE preset lightmap gain multiplier (default 0.7)
static cvar_t *r_hzmWaterFloe;       // tuning: multiplies the floe amount (default 1.0)
static cvar_t *r_hzmWaterContact;    // contact foam / darkening around geometry that meets the water (needs the scene-depth snapshot); default 1
static cvar_t *r_hzmWaterPreset;     // 1 (default) = the map's water preset, 0 = the plain reflection layer (A/B captures)

/*
================
the ripple normal map
================
*/
// in-place iterative radix-2 complex FFT (inverse sign), n a power of two
static void HZM_FFT1( float *re, float *im, int n, int stride )
{
	int		i, j, k, len;

	for ( i = 1, j = 0; i < n; i++ ) {
		int bit = n >> 1;
		for ( ; j & bit; bit >>= 1 ) {
			j ^= bit;
		}
		j ^= bit;
		if ( i < j ) {
			float t;
			t = re[i * stride]; re[i * stride] = re[j * stride]; re[j * stride] = t;
			t = im[i * stride]; im[i * stride] = im[j * stride]; im[j * stride] = t;
		}
	}
	for ( len = 2; len <= n; len <<= 1 ) {
		double	ang = 2.0 * M_PI / len;
		float	wr = (float)cos( ang ), wi = (float)sin( ang );
		for ( i = 0; i < n; i += len ) {
			float cr = 1.0f, ci = 0.0f;
			for ( k = 0; k < len / 2; k++ ) {
				int		a = ( i + k ) * stride, b = ( i + k + len / 2 ) * stride;
				float	xr = re[b] * cr - im[b] * ci;
				float	xi = re[b] * ci + im[b] * cr;
				float	nr;
				re[b] = re[a] - xr; im[b] = im[a] - xi;
				re[a] += xr;        im[a] += xi;
				nr = cr * wr - ci * wi;
				ci = cr * wi + ci * wr;
				cr = nr;
			}
		}
	}
}

static void R_HZMWaterBuildRipple( void )
{
	enum { N = HZM_RIPPLE_SIZE, NBINS = 4096 };
	float			*re, *im, *gx, *gy;
	float			mean = 0.0f, var = 0.0f, sd, hlo = 1e9f, hhi = -1e9f, gmax = 0.0f, g99, s;
	unsigned int	seed = 927u, *hist;
	byte			*pic;
	int				x, y, i, acc;

	re = ri.Malloc( N * N * sizeof( float ) );
	im = ri.Malloc( N * N * sizeof( float ) );
	for ( y = 0; y < N; y++ ) {
		for ( x = 0; x < N; x++ ) {
			// signed integer frequencies (numpy fftfreq * N): periodic over the tile by construction
			float	kx = (float)( x < N / 2 ? x : x - N ), ky = (float)( y < N / 2 ? y : y - N );
			float	k = sqrtf( kx * kx + ky * ky ), amp, ph;

			seed = seed * 1664525u + 1013904223u;
			ph = ( ( seed >> 8 ) & 0xffff ) / 65536.0f * (float)( 2.0 * M_PI );
			amp = ( k < 2.0f ) ? 0.0f : powf( k, -2.2f ) * expf( -( k / ( N * 0.18f ) ) * ( k / ( N * 0.18f ) ) );
			re[y * N + x] = amp * cosf( ph );
			im[y * N + x] = amp * sinf( ph );
		}
	}
	for ( y = 0; y < N; y++ ) {
		HZM_FFT1( re + y * N, im + y * N, N, 1 );
	}
	for ( x = 0; x < N; x++ ) {
		HZM_FFT1( re + x, im + x, N, N );
	}
	ri.Free( im );

	// height = the real part, standardised
	for ( i = 0; i < N * N; i++ ) {
		mean += re[i];
	}
	mean /= N * N;
	for ( i = 0; i < N * N; i++ ) {
		var += ( re[i] - mean ) * ( re[i] - mean );
	}
	sd = sqrtf( var / ( N * N ) ) + 1e-12f;
	for ( i = 0; i < N * N; i++ ) {
		re[i] = ( re[i] - mean ) / sd;
		hlo = MIN( hlo, re[i] );
		hhi = MAX( hhi, re[i] );
	}

	// wrapped central differences, then the slope scale from the 99th percentile of |grad|
	gx = ri.Malloc( N * N * sizeof( float ) );
	gy = ri.Malloc( N * N * sizeof( float ) );
	for ( y = 0; y < N; y++ ) {
		for ( x = 0; x < N; x++ ) {
			float g;
			gx[y * N + x] = ( re[y * N + ( ( x + 1 ) & ( N - 1 ) )] - re[y * N + ( ( x - 1 ) & ( N - 1 ) )] ) * 0.5f;
			gy[y * N + x] = ( re[( ( y + 1 ) & ( N - 1 ) ) * N + x] - re[( ( y - 1 ) & ( N - 1 ) ) * N + x] ) * 0.5f;
			g = sqrtf( gx[y * N + x] * gx[y * N + x] + gy[y * N + x] * gy[y * N + x] );
			gmax = MAX( gmax, g );
		}
	}
	hist = ri.Malloc( NBINS * sizeof( unsigned int ) );
	Com_Memset( hist, 0, NBINS * sizeof( unsigned int ) );
	for ( i = 0; i < N * N; i++ ) {
		float g = sqrtf( gx[i] * gx[i] + gy[i] * gy[i] );
		hist[MIN( NBINS - 1, (int)( g / MAX( gmax, 1e-9f ) * NBINS ) )]++;
	}
	for ( i = 0, acc = 0; i < NBINS; i++ ) {
		acc += hist[i];
		if ( acc >= (int)( 0.99f * N * N ) ) {
			break;
		}
	}
	ri.Free( hist );
	g99 = ( i + 0.5f ) / NBINS * gmax;
	s = HZM_RIPPLE_SLOPE / ( g99 + 1e-9f );

	pic = ri.Malloc( N * N * 4 );
	for ( i = 0; i < N * N; i++ ) {
		vec3_t n;
		VectorSet( n, -gx[i] * s, -gy[i] * s, 1.0f );
		VectorNormalize( n );
		pic[i * 4 + 0] = (byte)( ( n[0] * 0.5f + 0.5f ) * 255.0f + 0.5f );
		pic[i * 4 + 1] = (byte)( ( n[1] * 0.5f + 0.5f ) * 255.0f + 0.5f );
		pic[i * 4 + 2] = (byte)( ( n[2] * 0.5f + 0.5f ) * 255.0f + 0.5f );
		pic[i * 4 + 3] = (byte)( ( re[i] - hlo ) / MAX( hhi - hlo, 1e-6f ) * 255.0f + 0.5f );
	}
	ri.Free( gx );
	ri.Free( gy );
	ri.Free( re );

	// COLORALPHA, not NORMAL: the mips must stay plain averages (a renormalised mip would erase the Toksvig signal)
	tr.hzmRippleImage = R_CreateImage( "*hzmRipple", pic, N, N, IMGTYPE_COLORALPHA,
	                                   IMGFLAG_MIPMAP | IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE, GL_RGBA8 );
	ri.Free( pic );
}

/*
================
the per-shader lightmap reference
================
*/
// the lightmap texture a shader's stages sample, or NULL (generic: bundle[0].isLightmap; lightall: bundle[TB_LIGHTMAP])
static image_t *HZM_WaterLightmapImage( const shader_t *sh )
{
	int s, b;

	for ( s = 0; s < MAX_SHADER_STAGES && sh->stages[s] && sh->stages[s]->active; s++ ) {
		for ( b = 0; b < NUM_TEXTURE_BUNDLES; b++ ) {
			const textureBundle_t *bundle = &sh->stages[s]->bundle[b];
			if ( bundle->isLightmap && bundle->image[0] && bundle->image[0] != tr.whiteImage ) {
				return bundle->image[0];
			}
		}
	}
	return NULL;
}

static void R_HZMWaterBuildLightmapRefs( void )
{
	enum { BINS = 256, MAXREAD = 8 };
	static const float bary[7][3] = {
		{ 0.3333f, 0.3333f, 0.3334f }, { 0.6667f, 0.1667f, 0.1666f }, { 0.1667f, 0.6667f, 0.1666f },
		{ 0.1667f, 0.1667f, 0.6666f }, { 0.5f, 0.5f, 0.0f }, { 0.0f, 0.5f, 0.5f }, { 0.5f, 0.0f, 0.5f },
	};
	unsigned int	*hist;
	float			ref[HZM_WATER_NUM_ALLOW];
	image_t			*readImg[MAXREAD];
	byte			*readPix[MAXREAD];
	int				numRead = 0, i, k, t, slot;

	hist = ri.Malloc( HZM_WATER_NUM_ALLOW * BINS * sizeof( unsigned int ) );
	Com_Memset( hist, 0, HZM_WATER_NUM_ALLOW * BINS * sizeof( unsigned int ) );

	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		msurface_t			*surf = &tr.world->surfaces[i];
		srfBspSurface_t		*srf;
		image_t				*lm;
		byte				*pix = NULL;
		int					w, h;

		if ( !surf->shader || !surf->shader->hzmWater || !surf->data ) {
			continue;
		}
		if ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) {
			continue;
		}
		lm = HZM_WaterLightmapImage( surf->shader );
		if ( !lm || !lm->texnum || !qglGetTexImage ) {
			continue;
		}
		w = lm->uploadWidth;
		h = lm->uploadHeight;
		if ( w < 1 || h < 1 || w > glConfig.maxTextureSize || h > glConfig.maxTextureSize ) {
			continue;
		}
		for ( k = 0; k < numRead; k++ ) {
			if ( readImg[k] == lm ) {
				pix = readPix[k];
				break;
			}
		}
		if ( !pix ) {
			if ( numRead == MAXREAD ) {
				continue;     // more lightmap pages under water than any stock map has: those surfaces keep no gate
			}
			pix = ri.Malloc( w * h * 4 );
			// the tr_gore.c R_GoreReadTexImage pattern: raw bind on unit 0, read, then re-sync the DSA bind cache
			qglActiveTexture( GL_TEXTURE0 );
			qglBindTexture( GL_TEXTURE_2D, lm->texnum );
			qglGetTexImage( GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pix );
			GL_BindNullTextures();
			readImg[numRead] = lm;
			readPix[numRead] = pix;
			numRead++;
		}

		slot = surf->shader->hzmWater - 1;
		srf = (srfBspSurface_t *)surf->data;
		for ( t = 0; t + 2 < srf->numIndexes; t += 3 ) {
			const srfVert_t *a = &srf->verts[srf->indexes[t]];
			const srfVert_t *b = &srf->verts[srf->indexes[t + 1]];
			const srfVert_t *c = &srf->verts[srf->indexes[t + 2]];
			if ( srf->indexes[t] >= (glIndex_t)srf->numVerts || srf->indexes[t + 1] >= (glIndex_t)srf->numVerts
			     || srf->indexes[t + 2] >= (glIndex_t)srf->numVerts ) {
				continue;
			}
			for ( k = 0; k < 7; k++ ) {
				float	u = bary[k][0] * a->lightmap[0] + bary[k][1] * b->lightmap[0] + bary[k][2] * c->lightmap[0];
				float	v = bary[k][0] * a->lightmap[1] + bary[k][1] * b->lightmap[1] + bary[k][2] * c->lightmap[1];
				int		px = MAX( 0, MIN( w - 1, (int)floor( u * w ) ) );
				int		py = MAX( 0, MIN( h - 1, (int)floor( v * h ) ) );
				const byte *p = &pix[( py * w + px ) * 4];
				float	lum = ( 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2] ) / 255.0f;
				hist[slot * BINS + MIN( BINS - 1, (int)( lum * BINS ) )]++;
			}
		}
	}
	for ( k = 0; k < numRead; k++ ) {
		ri.Free( readPix[k] );
	}

	// p90 per shader name; below 0.02 there is no light variation worth gating (the twin's rule)
	for ( slot = 0; slot < HZM_WATER_NUM_ALLOW; slot++ ) {
		unsigned int total = 0, acc = 0;
		ref[slot] = 0.0f;
		for ( k = 0; k < BINS; k++ ) {
			total += hist[slot * BINS + k];
		}
		if ( !total ) {
			continue;
		}
		for ( k = 0; k < BINS; k++ ) {
			acc += hist[slot * BINS + k];
			if ( acc >= (unsigned int)( 0.9f * total ) ) {
				break;
			}
		}
		ref[slot] = ( k + 0.5f ) / BINS;
		if ( ref[slot] < 0.02f ) {
			ref[slot] = 0.0f;
		}
	}
	ri.Free( hist );

	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		shader_t *sh = tr.world->surfaces[i].shader;
		if ( sh && sh->hzmWater ) {
			sh->hzmWaterLmRef = HZM_WaterLightmapImage( sh ) ? ref[sh->hzmWater - 1] : 0.0f;
		}
	}
}


/*
================
WATER PRESETS: the load-time pieces (hzm_waterwet.h HZM_WPRESET_*). Built only when this map has preset water.
  * hzmFloeImage: 256^2 tileable fbm noise, one independent field per channel, standardised to mean 0.5 sd 0.11 (the
    prototype's thresholds - tools/water_look.py - are written against that distribution).
  * hzmIceImage: textures/hzm/ice_pack (ambientCG Ice001, CC0: R,G normal xy, B roughness, A colour luminance) when the pak carries it, else a generated flat tile.
  * hzmQuayImage: R8, distance to the nearest QUAY WALL (near-vertical drawn faces that reach the waterline), 16 u cells.
    A roofed pen is a roof over every cell, so the rain-occlusion height map cannot say where the walls are.
================
*/
static unsigned int HZM_Hash2( int x, int y, unsigned int seed )
{
	unsigned int h = (unsigned int)x * 374761393u + (unsigned int)y * 668265263u + seed * 2246822519u;
	h = ( h ^ ( h >> 13 ) ) * 1274126177u;
	return h ^ ( h >> 16 );
}

// periodic value noise: lattice of `period` cells over the tile, smoothstep interpolation
static float HZM_PerNoise( float u, float v, int period, unsigned int seed )
{
	float	fx = u * period, fy = v * period, tx, ty;
	int		x0 = (int)floorf( fx ), y0 = (int)floorf( fy );
	float	a, b, c, d;

	tx = fx - x0;
	ty = fy - y0;
	tx = tx * tx * ( 3.0f - 2.0f * tx );
	ty = ty * ty * ( 3.0f - 2.0f * ty );
	a = ( HZM_Hash2( ( x0 % period + period ) % period, ( y0 % period + period ) % period, seed ) & 0xffff ) / 65535.0f;
	b = ( HZM_Hash2( ( ( x0 + 1 ) % period + period ) % period, ( y0 % period + period ) % period, seed ) & 0xffff ) / 65535.0f;
	c = ( HZM_Hash2( ( x0 % period + period ) % period, ( ( y0 + 1 ) % period + period ) % period, seed ) & 0xffff ) / 65535.0f;
	d = ( HZM_Hash2( ( ( x0 + 1 ) % period + period ) % period, ( ( y0 + 1 ) % period + period ) % period, seed ) & 0xffff ) / 65535.0f;
	return ( a * ( 1.0f - tx ) + b * tx ) * ( 1.0f - ty ) + ( c * ( 1.0f - tx ) + d * tx ) * ty;
}

static void R_HZMWaterBuildFloeNoise( void )
{
	enum { N = 256 };
	float	*f;
	byte	*pic;
	int		ch, x, y, o;

	f = ri.Malloc( N * N * 3 * sizeof( float ) );
	pic = ri.Malloc( N * N * 4 );
	for ( ch = 0; ch < 3; ch++ ) {
		double sum = 0.0, sum2 = 0.0, mean, sd;
		for ( y = 0; y < N; y++ ) {
			for ( x = 0; x < N; x++ ) {
				float	u = ( x + 0.5f ) / N, v = ( y + 0.5f ) / N, a = 1.0f, t = 0.0f, val = 0.0f;
				int		per = 4;
				for ( o = 0; o < 5; o++, per *= 2, a *= 0.55f ) {
					val += a * HZM_PerNoise( u, v, per, 17u + ch * 31u + o );
					t += a;
				}
				val /= t;
				f[( y * N + x ) * 3 + ch] = val;
				sum += val;
				sum2 += (double)val * val;
			}
		}
		mean = sum / ( N * N );
		sd = sqrt( MAX( sum2 / ( N * N ) - mean * mean, 1e-12 ) );
		for ( y = 0; y < N; y++ ) {
			for ( x = 0; x < N; x++ ) {
				float z = (float)( ( f[( y * N + x ) * 3 + ch] - mean ) / sd * 0.11 + 0.5 );
				pic[( y * N + x ) * 4 + ch] = (byte)( MAX( 0.0f, MIN( 1.0f, z ) ) * 255.0f + 0.5f );
			}
		}
	}
	for ( y = 0; y < N * N; y++ ) {
		pic[y * 4 + 3] = 255;
	}
	ri.Free( f );
	tr.hzmFloeImage = R_CreateImage( "*hzmFloeNoise", pic, N, N, IMGTYPE_COLORALPHA,
	                                 IMGFLAG_MIPMAP | IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE, GL_RGBA8 );
	ri.Free( pic );
}

static void R_HZMWaterBuildIce( void )
{
	enum { N = 64 };
	byte	pic[N * N * 4];
	int		i;

	tr.hzmIceImage = R_FindImageFile( "textures/hzm/ice_pack", IMGTYPE_COLORALPHA, IMGFLAG_MIPMAP | IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE );
	if ( tr.hzmIceImage && tr.hzmIceImage != tr.defaultImage ) {
		return;
	}
	// no pak art: a flat mid-bright tile; the shader maps its luminance to ice colours, so this reads as plain plates
	for ( i = 0; i < N * N; i++ ) {
		pic[i * 4 + 0] = 128; pic[i * 4 + 1] = 128; pic[i * 4 + 2] = 128; pic[i * 4 + 3] = 150;     // pack: normal xy, roughness, luminance
	}
	tr.hzmIceImage = R_CreateImage( "*hzmIceFlat", pic, N, N, IMGTYPE_COLORALPHA, IMGFLAG_MIPMAP | IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE, GL_RGBA8 );
}

static void HZM_QuayMark( byte *grid, int gw, int gh, float x0, float y0, float cell, const float *p )
{
	int ix = (int)( ( p[0] - x0 ) / cell ), iy = (int)( ( p[1] - y0 ) / cell );
	if ( ix >= 0 && ix < gw && iy >= 0 && iy < gh ) {
		grid[iy * gw + ix] = 1;
	}
}

static void R_HZMWaterBuildQuay( void )
{
	enum { MAXDIM = 1024 };
	float		lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f }, zsum = 0.0f, zw, cell = 16.0f, maxDist = 512.0f;
	int			zn = 0, i, t, k, gw, gh, x, y;
	byte		*grid, *img;
	float		*dist;

	// the waterline and the extent of the preset water
	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		msurface_t *surf = &tr.world->surfaces[i];
		srfBspSurface_t *srf;
		if ( !surf->shader || !surf->shader->hzmWaterPreset || !surf->data ) {
			continue;
		}
		if ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) {
			continue;
		}
		srf = (srfBspSurface_t *)surf->data;
		for ( k = 0; k < srf->numVerts; k++ ) {
			const float *p = srf->verts[k].xyz;
			lo[0] = MIN( lo[0], p[0] ); lo[1] = MIN( lo[1], p[1] );
			hi[0] = MAX( hi[0], p[0] ); hi[1] = MAX( hi[1], p[1] );
			zsum += p[2];
			zn++;
		}
	}
	if ( !zn ) {
		return;
	}
	zw = zsum / zn;
	while ( ( hi[0] - lo[0] ) / cell > MAXDIM || ( hi[1] - lo[1] ) / cell > MAXDIM ) {
		cell *= 2.0f;
	}
	gw = (int)( ( hi[0] - lo[0] ) / cell ) + 1;
	gh = (int)( ( hi[1] - lo[1] ) / cell ) + 1;
	grid = ri.Malloc( gw * gh );
	Com_Memset( grid, 0, gw * gh );

	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		msurface_t *surf = &tr.world->surfaces[i];
		srfBspSurface_t *srf;
		if ( !surf->shader || surf->shader->hzmWater || surf->shader->isSky || !surf->data ) {
			continue;
		}
		if ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) {
			continue;
		}
		srf = (srfBspSurface_t *)surf->data;
		for ( t = 0; t + 2 < srf->numIndexes; t += 3 ) {
			const float *a, *b, *c;
			vec3_t	e1, e2, n;
			float	zmin, zmax, len, maxEdge;
			int		ns, u, v;

			if ( srf->indexes[t] >= (glIndex_t)srf->numVerts || srf->indexes[t + 1] >= (glIndex_t)srf->numVerts
			     || srf->indexes[t + 2] >= (glIndex_t)srf->numVerts ) {
				continue;
			}
			a = srf->verts[srf->indexes[t]].xyz;
			b = srf->verts[srf->indexes[t + 1]].xyz;
			c = srf->verts[srf->indexes[t + 2]].xyz;
			zmin = MIN( a[2], MIN( b[2], c[2] ) );
			zmax = MAX( a[2], MAX( b[2], c[2] ) );
			if ( zmin >= zw + 160.0f || zmax <= zw - 40.0f ) {
				continue;
			}
			VectorSubtract( b, a, e1 );
			VectorSubtract( c, a, e2 );
			CrossProduct( e1, e2, n );
			len = VectorLength( n );
			if ( len < 1e-3f || fabsf( n[2] ) / len >= 0.5f ) {
				continue;       // not a wall
			}
			maxEdge = MAX( VectorLength( e1 ), VectorLength( e2 ) );
			ns = MIN( 64, MAX( 1, (int)ceilf( maxEdge / ( cell * 0.5f ) ) ) );
			for ( u = 0; u <= ns; u++ ) {
				for ( v = 0; v <= ns - u; v++ ) {
					float p[3], fu = (float)u / ns, fv = (float)v / ns;
					p[0] = a[0] + e1[0] * fu + e2[0] * fv;
					p[1] = a[1] + e1[1] * fu + e2[1] * fv;
					p[2] = a[2] + e1[2] * fu + e2[2] * fv;
					if ( p[2] > zw - 40.0f && p[2] < zw + 160.0f ) {
						HZM_QuayMark( grid, gw, gh, lo[0], lo[1], cell, p );
					}
				}
			}
		}
	}

	// 3-4 chamfer distance transform (two passes), in cells
	dist = ri.Malloc( gw * gh * sizeof( float ) );
	for ( i = 0; i < gw * gh; i++ ) {
		dist[i] = grid[i] ? 0.0f : 1e6f;
	}
	for ( y = 0; y < gh; y++ ) {
		for ( x = 0; x < gw; x++ ) {
			float d = dist[y * gw + x];
			if ( x > 0 )               d = MIN( d, dist[y * gw + x - 1] + 1.0f );
			if ( y > 0 )               d = MIN( d, dist[( y - 1 ) * gw + x] + 1.0f );
			if ( x > 0 && y > 0 )      d = MIN( d, dist[( y - 1 ) * gw + x - 1] + 1.4142f );
			if ( x < gw - 1 && y > 0 ) d = MIN( d, dist[( y - 1 ) * gw + x + 1] + 1.4142f );
			dist[y * gw + x] = d;
		}
	}
	for ( y = gh - 1; y >= 0; y-- ) {
		for ( x = gw - 1; x >= 0; x-- ) {
			float d = dist[y * gw + x];
			if ( x < gw - 1 )                d = MIN( d, dist[y * gw + x + 1] + 1.0f );
			if ( y < gh - 1 )                d = MIN( d, dist[( y + 1 ) * gw + x] + 1.0f );
			if ( x < gw - 1 && y < gh - 1 )  d = MIN( d, dist[( y + 1 ) * gw + x + 1] + 1.4142f );
			if ( x > 0 && y < gh - 1 )       d = MIN( d, dist[( y + 1 ) * gw + x - 1] + 1.4142f );
			dist[y * gw + x] = d;
		}
	}
	img = ri.Malloc( gw * gh * 4 );
	for ( i = 0; i < gw * gh; i++ ) {
		float d = MIN( dist[i] * cell, maxDist ) / maxDist;
		img[i * 4 + 0] = (byte)( d * 255.0f + 0.5f );
		img[i * 4 + 1] = img[i * 4 + 2] = 0;
		img[i * 4 + 3] = 255;
	}
	// the image is gw x gh; GL needs nothing special (non power of two is fine on gl2); linear filter, clamp
	tr.hzmQuayImage = R_CreateImage( "*hzmQuay", img, gw, gh, IMGTYPE_COLORALPHA,
	                                 IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE | IMGFLAG_CLAMPTOEDGE, GL_RGBA8 );
	tr.hzmQuayXform[0] = lo[0];
	tr.hzmQuayXform[1] = lo[1];
	tr.hzmQuayXform[2] = 1.0f / ( gw * cell );
	tr.hzmQuayXform[3] = 1.0f / ( gh * cell );
	tr.hzmQuayMax = maxDist;
	ri.Free( img );
	ri.Free( dist );
	ri.Free( grid );
	ri.Printf( PRINT_DEVELOPER, "^~^~^ HZMWATER quay map %dx%d cell %.0f waterline %.1f\n", gw, gh, cell, zw );
}

FBO_t	*FBO_Create( const char *name, int width, int height );
void	FBO_CreateBuffer( FBO_t *fbo, int format, int index, int multisample );
void	FBO_AttachImage( FBO_t *fbo, image_t *image, GLenum attachment, GLuint cubemapside );
qboolean R_CheckFBO( const FBO_t *fbo );

// the planar reflection target: half the scene size, the scene's colour format, own depth renderbuffer
#define HZM_WATER_MAXLEVELS 48
static qboolean	s_farOn;        // this map's dominant water body runs off the map: draw the far plane
static qboolean	s_farDraw;      // RB_HZMWaterPass is drawing the far plane, not a tess
static float	s_farZ;
static shader_t	*s_farShader;
static cvar_t	*r_hzmWaterFar;
static cvar_t	*r_hzmWaterFarDropMaps;   // [sh_drop] maps whose far plane is a ground-level effect only (see RB_HZMWaterFar)
static cvar_t	*r_hzmWaterFarDropZ;
static cvar_t	*r_hzmWaterLookDbg;
qboolean		hzmWaterFarDone;   // reset per view in RB_DrawSurfs (tr_backend.c)

/*
================
R_HZMWaterBuildFarMask - where may the far water plane be drawn INSIDE the map? The rain-occlusion grid (top-down max
height, 8 u cells) is read back and flood-filled from the real water at the waterline through every cell that is
empty or whose top lies under the waterline. What the fill reaches is sea; a pit below sea level that the water cannot
reach (a dry dock, a cellar street behind a quay wall) is not. One R8 texture on the grid's own transform.
================
*/
static int s_farTouch;     // the sides of the map the far body runs off (R_HZMWaterBuildPlanar's touch bits, 1|16 = -x ...)
static void R_HZMWaterBuildFarMask( float zw, int dominantLevel, const float *levelZ )
{
	image_t			*occ = tr.hzmRainOccImage;
	unsigned short	*raw;
	byte			*mask;
	int				*stack;
	int				w, h, i, k, sp = 0, n = 0, floorRaw = 0;
	int				sbx0 = 1 << 30, sby0 = 1 << 30, sbx1 = -1, sby1 = -1;     // the seed water's box, in cells
	float			x0 = tr.hzmRainOccXform[0], y0 = tr.hzmRainOccXform[1], sx, sy;

	tr.hzmFarMaskImage = NULL;
	(void)dominantLevel;
	if ( !occ || !occ->texnum || !qglGetTexImage || tr.hzmRainOccXform[2] <= 0.0f || tr.hzmRainOccXform[3] <= 0.0f ) {
		return;
	}
	w = occ->width;
	h = occ->height;
	sx = w * tr.hzmRainOccXform[2];     // cells per world unit
	sy = h * tr.hzmRainOccXform[3];
	raw = malloc( (size_t)w * h * 2 * sizeof( unsigned short ) );      /* CRT, not the zone: up to 16 MB each */
	mask = malloc( (size_t)w * h );
	stack = malloc( (size_t)w * h * sizeof( int ) );
	if ( !raw || !mask || !stack ) {
		free( raw ); free( mask ); free( stack );
		return;
	}
	qglActiveTexture( GL_TEXTURE0 );
	qglBindTexture( GL_TEXTURE_2D, occ->texnum );
	qglGetTexImage( GL_TEXTURE_2D, 0, GL_RG, GL_UNSIGNED_SHORT, raw );
	GL_BindNullTextures();
	Com_Memset( mask, 0, w * h );
	{
		// the map's bottom floor: the lowest height present, counted as open when it covers a quarter of the grid or more
		int lo = 65535, cnt = 0;
		for ( i = 0; i < w * h; i++ ) {
			if ( raw[i * 2] && raw[i * 2] < lo ) {
				lo = raw[i * 2];
			}
		}
		for ( i = 0; i < w * h; i++ ) {
			if ( raw[i * 2] && raw[i * 2] <= lo + 2 ) {
				cnt++;
			}
		}
		floorRaw = ( lo < 65535 && cnt >= w * h / 4 && lo * ( 1.0f / 65535.0f ) * tr.hzmRainOccZ[1] + tr.hzmRainOccZ[0] < zw - 256.0f ) ? lo + 2 : 0;     // a sheet far under the water, not a seabed
		ri.Printf( PRINT_ALL, "^~^~^ HZMWATERFAR floor %s (%d cells at the lowest height)\n", floorRaw ? "open" : "none", cnt );
	}
	// seeds: the cells under the flat water surfaces of the waterline level
	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		msurface_t *surf = &tr.world->surfaces[i];
		srfBspSurface_t *srf;
		vec3_t mins, maxs;
		int cx0, cy0, cx1, cy1, cx, cy;
		if ( !surf->shader || surf->shader->hzmWaterPreset != HZM_WPRESET_COLD || !surf->data
		     || ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) ) {
			continue;
		}
		srf = (srfBspSurface_t *)surf->data;
		ClearBounds( mins, maxs );
		for ( k = 0; k < srf->numVerts; k++ ) {
			AddPointToBounds( srf->verts[k].xyz, mins, maxs );
		}
		if ( maxs[2] - mins[2] > 8.0f || fabs( 0.5f * ( mins[2] + maxs[2] ) - levelZ[0] ) > 6.0f ) {
			continue;
		}
		cx0 = (int)( ( mins[0] - x0 ) * sx ); cx1 = (int)( ( maxs[0] - x0 ) * sx );
		cy0 = (int)( ( mins[1] - y0 ) * sy ); cy1 = (int)( ( maxs[1] - y0 ) * sy );
		for ( cy = MAX( cy0, 0 ); cy <= cy1 && cy < h; cy++ ) {
			for ( cx = MAX( cx0, 0 ); cx <= cx1 && cx < w; cx++ ) {
				if ( !mask[cy * w + cx] ) {
					mask[cy * w + cx] = 255;
					stack[sp++] = cy * w + cx;
					sbx0 = MIN( sbx0, cx ); sbx1 = MAX( sbx1, cx ); sby0 = MIN( sby0, cy ); sby1 = MAX( sby1, cy );
				}
			}
		}
	}
	// the border of the grid is open sea too when the body runs off the map there (every border cell that is open)
	// [2026-11-16, Sealed Orders: "I can see the ocean through some textures ... or whatever this body of water is"] OPEN
	// cells (nothing drawn, or only the map's bottom floor - the converted disc maps lay one sheet far under everything)
	// carry the sea out to the horizon, but they never flood INTO ground: a forest floor that dips under the waterline at
	// the map's edge was reached across the open floor and drew the far sea over it (a pale band through the trunks, a
	// 'pond'). Ground below the waterline still floods when it touches the real water or other flooded ground (a seabed
	// running on past the end of its brush). On such a map the open floor is sea only toward the sides the body runs off
	// (the slab beyond its box on those sides, the whole length of the map) and HFAR_REACH units in from that, thinning
	// out over HFAR_FADE (the mask's G channel; the shader scales the plane by it, so the sea has no end line): the disc
	// maps are islands of play in an open floor, and the far sea filled every gap between them - from the forest hill a
	// lake stood between the woods and the town, and the woods' far edge stood in it.
#define HFAR_REACH 4096.0f
#define HFAR_FADE  2048.0f
	{
		float	reach2 = ( HFAR_REACH + HFAR_FADE ) * ( HFAR_REACH + HFAR_FADE );
		if ( s_farTouch & ( 1 | 16 ) )  sbx0 = -( 1 << 30 );
		if ( s_farTouch & ( 2 | 32 ) )  sbx1 = 1 << 30;
		if ( s_farTouch & ( 4 | 64 ) )  sby0 = -( 1 << 30 );
		if ( s_farTouch & ( 8 | 128 ) ) sby1 = 1 << 30;
		if ( s_farTouch & ( 1 | 2 | 16 | 32 ) ) {     // a body off a side of x is sea along that whole side
			sby0 = -( 1 << 30 ); sby1 = 1 << 30;
		}
		if ( s_farTouch & ( 4 | 8 | 64 | 128 ) ) {
			sbx0 = -( 1 << 30 ); sbx1 = 1 << 30;
		}
	while ( sp > 0 ) {
		static const int dxy[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
		int c = stack[--sp], cx = c % w, cy = c / w;
		qboolean cOpen = ( floorRaw && raw[c * 2] <= floorRaw ) ? qtrue : qfalse;     // maps without a bottom floor flood as before
		n++;
		if ( floorRaw ) {
			float ex = (float)MAX( 0, MAX( sbx0 - cx, cx - sbx1 ) ) / sx, ey = (float)MAX( 0, MAX( sby0 - cy, cy - sby1 ) ) / sy;
			if ( ex * ex + ey * ey > reach2 ) {
				continue;
			}
		}
		for ( k = 0; k < 4; k++ ) {
			int nx = cx + dxy[k][0], ny = cy + dxy[k][1], q;
			float top;
			if ( nx < 0 || ny < 0 || nx >= w || ny >= h ) {
				continue;
			}
			q = ny * w + nx;
			if ( mask[q] ) {
				continue;
			}
			top = raw[q * 2] * ( 1.0f / 65535.0f ) * tr.hzmRainOccZ[1] + tr.hzmRainOccZ[0];
			if ( raw[q * 2] <= floorRaw || ( top < zw - 8.0f && !cOpen ) ) {
				mask[q] = 255;
				if ( floorRaw ) {
					float ex = (float)MAX( 0, MAX( sbx0 - nx, nx - sbx1 ) ) / sx, ey = (float)MAX( 0, MAX( sby0 - ny, ny - sby1 ) ) / sy;
					float e = sqrtf( ex * ex + ey * ey ) - HFAR_REACH;
					if ( e > 0.0f ) {
						mask[q] = (byte)MAX( 1.0f, 255.0f * ( 1.0f - e / HFAR_FADE ) );
					}
				}
				stack[sp++] = q;
			}
		}
	}
	}
	if ( r_hzmWaterDbg && ( r_hzmWaterDbg->integer & 64 ) ) {
		// debug bit 64: hzm_farmask.tga, R = far sea, G = land at/above the waterline, B = geometry below it (bottom-up rows)
		int		sz = w * h * 3 + 18;
		byte	*t = malloc( sz );
		if ( t ) {
			Com_Memset( t, 0, 18 );
			t[2] = 2;
			t[12] = w & 255; t[13] = w >> 8; t[14] = h & 255; t[15] = h >> 8; t[16] = 24;
			for ( i = 0; i < w * h; i++ ) {
				float tz = raw[i * 2] * ( 1.0f / 65535.0f ) * tr.hzmRainOccZ[1] + tr.hzmRainOccZ[0];
				t[18 + i * 3 + 2] = mask[i];
				t[18 + i * 3 + 1] = ( raw[i * 2] && tz >= zw - 8.0f ) ? 255 : 0;
				t[18 + i * 3 + 0] = ( raw[i * 2] && tz < zw - 8.0f ) ? 255 : 0;
			}
			ri.FS_WriteFile( "hzm_farmask.tga", t, sz );
			free( t );
			ri.Printf( PRINT_ALL, "^~^~^ HZMWATERFAR dump hzm_farmask.tga origin %.0f %.0f cell %.2f %.2f zw %.1f\n", x0, y0, 1.0f / sx, 1.0f / sy, zw );
		}
	}
	{
		// R_CreateImage reads RGBA bytes whatever the internal format (a 1-byte buffer here crashed the map load)
		byte *rgba = malloc( (size_t)w * h * 4 );
		if ( rgba ) {
			for ( i = 0; i < w * h; i++ ) {
				rgba[i * 4 + 0] = rgba[i * 4 + 2] = mask[i] ? 255 : 0;     // R: sea or not
				rgba[i * 4 + 1] = mask[i] ? mask[i] : ( floorRaw ? 0 : 255 );     // G: how much (255 but at a disc map's reach)
				rgba[i * 4 + 3] = 255;
			}
			tr.hzmFarMaskImage = R_CreateImage( "*hzmFarMask", rgba, w, h, IMGTYPE_COLORALPHA,
			                                    IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE | IMGFLAG_NOLIGHTSCALE, GL_RGBA8 );
			free( rgba );
		}
	}
	{
		int nz = 0, land = 0;
		for ( i = 0; i < w * h; i++ ) {
			if ( raw[i * 2] ) {
				nz++;
				if ( raw[i * 2] * ( 1.0f / 65535.0f ) * tr.hzmRainOccZ[1] + tr.hzmRainOccZ[0] >= zw - 8.0f ) {
					land++;
				}
			}
		}
		ri.Printf( PRINT_ALL, "^~^~^ HZMWATERFAR mask %dx%d sea cells %d of %d (grid: %d with geometry, %d at or above the waterline)\n",
		           w, h, n, w * h, nz, land );
	}
	free( stack );
	free( mask );
	free( raw );
}

static void R_HZMWaterBuildPlanar( void )
{
	float	zsum = 0.0f;
	int		zn = 0, i, k, w, h, fmt;
	struct { float z, area, bestArea; vec2_t mins, maxs; shader_t *shader; } levels[HZM_WATER_MAXLEVELS];
	struct { shader_t *shader; float area, zsum; } shStat[HZM_WATER_MAXLEVELS];
	int		numLevels = 0, numSh = 0;

	tr.hzmColdWorld = qfalse;
	tr.hzmPlanarLive = qfalse;
	s_farOn = qfalse;
	s_farShader = NULL;
	tr.hzmFarMaskImage = NULL;
	(void)zsum;
	// [2026-11-11] COLD is every map's water now, so one map can hold water at several heights. Flat water surfaces are
	// grouped by height; the level with the most area is THE waterline (mirrored view, far plane). Per shader: its mean
	// height (the mirrored view is only right for water on the waterline) and the area it covers (small bodies get a
	// smaller swell: a canal or a pond must not carry ocean waves).
	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		msurface_t *surf = &tr.world->surfaces[i];
		srfBspSurface_t *srf;
		vec3_t mins, maxs;
		float a, zc;
		int L, s;
		// [2026-11-13, user-approved Omaha water] on the Omaha maps the sea keeps its own presets (CHANNEL: swell at the
		// beach, whitecaps, surf bands) but takes the waterline / far sea like every other sea
		if ( !surf->shader || !surf->data || ( surf->shader->hzmWaterPreset != HZM_WPRESET_COLD
		     && !( tr.hzmOmahaWorld && surf->shader->hzmWaterPreset && surf->shader->hzmWaterPreset != HZM_WPRESET_ICE ) ) ) {
			continue;
		}
		if ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) {
			continue;
		}
		srf = (srfBspSurface_t *)surf->data;
		if ( srf->numVerts < 3 ) {
			continue;
		}
		ClearBounds( mins, maxs );
		for ( k = 0; k < srf->numVerts; k++ ) {
			AddPointToBounds( srf->verts[k].xyz, mins, maxs );
		}
		if ( maxs[2] - mins[2] > 8.0f ) {
			continue;       // not a flat sheet (a waterfall, a sloped ramp)
		}
		a = ( maxs[0] - mins[0] ) * ( maxs[1] - mins[1] );
		zc = 0.5f * ( mins[2] + maxs[2] );
		zn++;
		for ( L = 0; L < numLevels; L++ ) {
			if ( fabs( levels[L].z - zc ) < 6.0f ) {
				break;
			}
		}
		if ( L == numLevels ) {
			if ( numLevels == HZM_WATER_MAXLEVELS ) {
				continue;
			}
			numLevels++;
			Com_Memset( &levels[L], 0, sizeof( levels[L] ) );
			levels[L].z = zc;
			levels[L].mins[0] = levels[L].mins[1] = 1.0e30f;
			levels[L].maxs[0] = levels[L].maxs[1] = -1.0e30f;
		}
		levels[L].area += a;
		levels[L].mins[0] = MIN( levels[L].mins[0], mins[0] );
		levels[L].mins[1] = MIN( levels[L].mins[1], mins[1] );
		levels[L].maxs[0] = MAX( levels[L].maxs[0], maxs[0] );
		levels[L].maxs[1] = MAX( levels[L].maxs[1], maxs[1] );
		if ( a > levels[L].bestArea ) {
			levels[L].bestArea = a;
			levels[L].shader = surf->shader;
		}
		for ( s = 0; s < numSh; s++ ) {
			if ( shStat[s].shader == surf->shader ) {
				break;
			}
		}
		if ( s == numSh && numSh < HZM_WATER_MAXLEVELS ) {
			numSh++;
			shStat[s].shader = surf->shader;
			shStat[s].area = shStat[s].zsum = 0.0f;
		}
		if ( s < numSh ) {
			shStat[s].area += a;
			shStat[s].zsum += zc * a;
		}
	}
	if ( !zn || !numLevels ) {
		return;
	}
	for ( i = 1, k = 0; i < numLevels; i++ ) {
		if ( levels[i].area > levels[k].area ) {
			k = i;
		}
	}
	tr.hzmColdWorld = qtrue;
	tr.hzmColdZ = levels[k].z;
	for ( i = 0; i < numSh; i++ ) {
		float sc = (float)sqrt( shStat[i].area ) / 3000.0f;
		shStat[i].shader->hzmWaterZ = shStat[i].area > 0.0f ? shStat[i].zsum / shStat[i].area : tr.hzmColdZ;
		shStat[i].shader->hzmWaterScale = HZM_WaterColdNativeMap( tr.world->baseName ) ? 1.0f : ( sc < 0.12f ? 0.12f : ( sc > 1.0f ? 1.0f : sc ) );
	}
	// FAR PLANE: only for a body that runs off the map - its extent reaches the edge of everything the map has (the
	// top-down height map's bounds) on at least one side. A canal inside a town never qualifies. Never Omaha.
	{
		float x0 = tr.hzmRainOccXform[0], y0 = tr.hzmRainOccXform[1];
		float x1 = x0 + ( tr.hzmRainOccXform[2] > 0.0f ? 1.0f / tr.hzmRainOccXform[2] : 0.0f );
		float y1 = y0 + ( tr.hzmRainOccXform[3] > 0.0f ? 1.0f / tr.hzmRainOccXform[3] : 0.0f );
		float dx = levels[k].maxs[0] - levels[k].mins[0], dy = levels[k].maxs[1] - levels[k].mins[1];
		int   touch = 0;
		if ( tr.hzmRainOccImage ) {
			touch |= ( levels[k].mins[0] <= x0 + 512.0f ) ? 1 : 0;
			touch |= ( levels[k].maxs[0] >= x1 - 512.0f ) ? 2 : 0;
			touch |= ( levels[k].mins[1] <= y0 + 512.0f ) ? 4 : 0;
			touch |= ( levels[k].maxs[1] >= y1 - 512.0f ) ? 8 : 0;
		}
		// [2026-11-12, flfix2 look] a sea bed or an outer ground sheet lying UNDER the waterline widens the map's bounds
		// past the water's edge (converted Sealed Orders: a seabed at -999 runs to x -15400, the sea stops at -12155), so the
		// test above never saw the sea reach the edge and the open sea ended in the view. Land is what stands ABOVE the
		// waterline: a side the water reaches within 512 u of everything visible above it counts as running off the map
		// too. A canal or a pond inside a town is still ringed by land above its waterline and never qualifies.
		{
			vec3_t	lmins, lmaxs;
			int		si, vi, nAbove = 0;
			ClearBounds( lmins, lmaxs );
			for ( si = 0; si < tr.world->numsurfaces; si++ ) {
				const msurface_t *ls = &tr.world->surfaces[si];
				const srfBspSurface_t *lsrf;
				if ( !ls->shader || ls->shader->isSky || ls->shader->hzmWater || ( ls->shader->surfaceFlags & SURF_NODRAW ) || !ls->data ) {
					continue;
				}
				if ( *ls->data != SF_FACE && *ls->data != SF_GRID && *ls->data != SF_TRIANGLES ) {
					continue;
				}
				lsrf = (const srfBspSurface_t *)ls->data;
				for ( vi = 0; vi < lsrf->numVerts; vi++ ) {
					if ( lsrf->verts[vi].xyz[2] > levels[k].z + 16.0f ) {
						AddPointToBounds( lsrf->verts[vi].xyz, lmins, lmaxs );
						nAbove++;
					}
				}
			}
			for ( si = 0; si < tr.world->numTerraPatches; si++ ) {     // terrain is land too (MOHAA keeps it out of the surfaces)
				const cTerraPatchUnpacked_t *tp = &tr.world->terraPatches[si];
				for ( vi = 0; vi < 81; vi++ ) {
					vec3_t q;
					q[0] = tp->x0 + 64.0f * ( vi % 9 );
					q[1] = tp->y0 + 64.0f * ( vi / 9 );
					q[2] = tp->z0 + 2.0f * tp->heightmap[vi];
					if ( q[2] > levels[k].z + 16.0f ) {
						AddPointToBounds( q, lmins, lmaxs );
						nAbove++;
					}
				}
			}
			if ( nAbove ) {
				touch |= ( levels[k].mins[0] <= lmins[0] + 512.0f ) ? 16 : 0;
				touch |= ( levels[k].maxs[0] >= lmaxs[0] - 512.0f ) ? 32 : 0;
				touch |= ( levels[k].mins[1] <= lmins[1] + 512.0f ) ? 64 : 0;
				touch |= ( levels[k].maxs[1] >= lmaxs[1] - 512.0f ) ? 128 : 0;
			}
		}
		s_farZ = levels[k].z;
		s_farShader = levels[k].shader;
		s_farOn = ( touch && s_farShader && dx * dx + dy * dy >= 1500.0f * 1500.0f ) ? qtrue : qfalse;     // [2026-11-13] Omaha too
		if ( s_farOn ) {
			s_farTouch = touch;
			R_HZMWaterBuildFarMask( levels[k].z, k, &levels[k].z );
			if ( !tr.hzmFarMaskImage ) {
				s_farOn = qfalse;
			}
		}
		ri.Printf( PRINT_ALL, "^~^~^ HZMWATERFAR map %s levels %d waterline %.0f area %.0f box %.0f %.0f %.0f %.0f map %.0f %.0f %.0f %.0f touch %d far %d shader %s\n",
		           tr.world->baseName, numLevels, levels[k].z, levels[k].area, levels[k].mins[0], levels[k].mins[1], levels[k].maxs[0],
		           levels[k].maxs[1], x0, y0, x1, y1, touch, s_farOn, s_farShader ? s_farShader->name : "-" );
	}
	if ( !glRefConfig.framebufferObject || !tr.renderImage || tr.hzmOmahaWorld ) {
		return;     // Omaha never draws the mirrored view (R_HZM_RenderWaterPlanar): no target for it
	}
	w = MAX( 256, tr.renderImage->width / 2 );
	h = MAX( 144, tr.renderImage->height / 2 );
	fmt = ( r_hdr->integer && glRefConfig.textureFloat ) ? GL_RGBA16F_ARB : GL_RGBA8;
	if ( tr.hzmPlanarFbo && tr.hzmPlanarImage ) {
		return;       // created on an earlier map of this renderer instance: reused (FBOs live until vid_restart)
	}
	tr.hzmPlanarImage = R_CreateImage( "*hzmPlanar", NULL, w, h, IMGTYPE_COLORALPHA,
	                                   IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, fmt );
	tr.hzmPlanarFbo = FBO_Create( "_hzmPlanar", w, h );
	FBO_AttachImage( tr.hzmPlanarFbo, tr.hzmPlanarImage, GL_COLOR_ATTACHMENT0, 0 );
	FBO_CreateBuffer( tr.hzmPlanarFbo, GL_DEPTH_COMPONENT24, 0, 0 );
	if ( !R_CheckFBO( tr.hzmPlanarFbo ) ) {
		ri.Printf( PRINT_WARNING, "WARNING: hzm water planar FBO incomplete; sky reflection only\n" );
		tr.hzmPlanarFbo = NULL;
		tr.hzmPlanarImage = NULL;
	}
	ri.Printf( PRINT_DEVELOPER, "^~^~^ HZMWATER planar %dx%d waterline %.1f fbo %d\n", w, h, tr.hzmColdZ, tr.hzmPlanarFbo ? 1 : 0 );
}

// RIVER preset: the principal axis (PCA of the vertex xy) of the surfaces that carry it - the way the water runs
static void R_HZMWaterBuildFlow( void )
{
	double	n = 0, mx = 0, my = 0, sxx = 0, syy = 0, sxy = 0;
	int		i, k;

	tr.hzmFlowDir[0] = 1.0f;
	tr.hzmFlowDir[1] = 0.0f;
	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		msurface_t *surf = &tr.world->surfaces[i];
		srfBspSurface_t *srf;
		if ( !surf->shader || surf->shader->hzmWaterPreset != HZM_WPRESET_RIVER || !surf->data ) {
			continue;
		}
		if ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) {
			continue;
		}
		srf = (srfBspSurface_t *)surf->data;
		for ( k = 0; k < srf->numVerts; k++ ) {
			double x = srf->verts[k].xyz[0], y = srf->verts[k].xyz[1];
			n += 1; mx += x; my += y; sxx += x * x; syy += y * y; sxy += x * y;
		}
	}
	if ( n > 3 ) {
		double vx, vy, cxy, th;
		mx /= n; my /= n;
		vx = sxx / n - mx * mx; vy = syy / n - my * my; cxy = sxy / n - mx * my;
		th = 0.5 * atan2( 2.0 * cxy, vx - vy );
		tr.hzmFlowDir[0] = (float)cos( th );
		tr.hzmFlowDir[1] = (float)sin( th );
	}
}

/*
=====================================================================================================================
WATER EXTRAS (user-approved 2026-11-12 after the reworked water: items 3, 5 and 6). COLD-preset water only - which is all
non-Omaha water - and never on the Omaha maps or m3l3 (HZM_WaterExtrasBlocked). Each has its own cvar, flags 0, "-1" =
AUTO = HZM_WATERFX_AUTO (on), live:
  r_hzmWaterShore     (3) soft shore edge + shore foam: where the bed comes up to the surface the water thins over what
                      lies under it (the scene colour copied with the contact-foam depth snapshot), and a broken foam
                      line runs where they meet. Path length through the water, not vertical depth, so a grazing view
                      does not open a wide clear strip along a quay wall.
  r_hzmWaterRipples   (5) rings from bullets entering the water and explosions over it (cgame publishes them in
                      r_hzmWaterHits), rain rings while it rains on open water (cgame r_hzmRainNow, the rain-occlusion
                      map keeps them out from under roofs), and a Kelvin wake + churned centre line behind moving boats
                      (refentities whose model name says boat / higgins, by their own frame-to-frame motion).
  r_hzmWaterCaustics  (6) a screen pass between the depth snapshot and the colour snapshot: dancing light on what lies
                      just below the waterline (seen through the shore edge) and reflected light on walls and hulls just
                      above it. Multiplies the lit scene (dst * (1 + c)), so shadow stays shadow.
r_hzmWaterFxDbg (debug, live): 1 = rain rings as if raining, 2 = a test impact every 0.8 s 400 u ahead on the water,
4 = an explosion-size one, 8 = a test boat circling 500 u ahead, 32 = caustics x4, 64 = caustic pass debug colours + a gating
line every 2 s.
=====================================================================================================================
*/
static cvar_t	*r_hzmWaterShore;
static cvar_t	*r_hzmWaterRipples;
static cvar_t	*r_hzmWaterCaustics;
static cvar_t	*r_hzmWaterFxDbg;
static cvar_t	*r_hzmWaterHits;          // cgame: "id x y z kind;..." the latest impacts (cg_view.c CG_HZMWaterHit)
static cvar_t	*r_hzmRainNow;            // cgame: 0..1 rain on this map now (cg_view.c CG_HZMWorldWetness)
static qboolean	s_fxBlocked;              // this map never gets the extras

#define HZM_FX_HITS  8
#define HZM_FX_BOATS 2
typedef struct { vec3_t p; double t0; int kind; } hzmFxHit_t;
static hzmFxHit_t	s_fxHit[HZM_FX_HITS];
static int			s_fxHitNext;
static int			s_fxHitLastId = -1;   // -1 = prime on the next read (map load): never replay old hits
static int			s_fxHitsMod = -1;
static int			s_fxFrame = -1;
static vec4_t		s_fxHitU[HZM_FX_HITS];
static vec4_t		s_fxBoatU[HZM_FX_BOATS * 2];
static float		s_fxRain;
typedef struct { int ent; const void *tiki; vec3_t p; vec2_t v; double t; int frame; float beam; } hzmFxBoat_t;
static hzmFxBoat_t	s_fxBoat[8];
static struct { const void *tiki; int boat; } s_fxTikiCache[64];
static int			s_fxTikiN;
static double		s_fxDbgHitT;
#define HZM_FX_BLOOD 6
typedef struct { float x, y, amt; double t0; int ent; float tx, ty; double holdT; double tf; } hzmFxBlood_t;     // ent: the floating body it belongs to (-1 none); tx ty: where it is being held, until holdT + 6 s
static hzmFxBlood_t	s_fxBlood[HZM_FX_BLOOD];
static vec4_t		s_fxBloodU[HZM_FX_BLOOD];
static double		s_fxDbgBloodT;
#define HZM_BLOOD_LIFE 80.0f
// [2026-12-22, coordinator: 'far too much'] t0 = when the cloud began (its size and drift run from there and are capped in
// hzmwater_fp HzmBloodB: 1 body length across at 3 s, 1.5 at 10 s, 2 from 25 s, wisps included), tf = when it was last fed.
// A feed refreshes the core; it no longer makes the cloud young again (that popped its size back every 4 s). The cloud
// thins from 6 s after its last feed and is gone at 36 s: for a body that bleeds for 20 s, as its 56 s hold ends.
#define HZM_BLOOD_FADE0 6.0f
#define HZM_BLOOD_FADE1 36.0f
static qboolean HZM_BloodLive( const hzmFxBlood_t *b, double now )
{
	return ( b->amt > 0.0f && now >= b->t0 && now >= b->tf && now - b->tf < HZM_BLOOD_FADE1 ) ? qtrue : qfalse;
}
static float HZM_BloodFade( const hzmFxBlood_t *b, double now )
{
	float t = Com_Clamp( 0.0f, 1.0f, ( (float)( now - b->tf ) - HZM_BLOOD_FADE0 ) / ( HZM_BLOOD_FADE1 - HZM_BLOOD_FADE0 ) );
	return 1.0f - t * t * ( 3.0f - 2.0f * t );
}

/*
a water shader whose retail stages write depth (t1l3's canal_water) is already in the depth buffer - and so in the depth
snapshot - when its pass runs: every pixel of it reads 'bed right under the surface', which turned the whole canal into
shore foam in the first t1l3 stills. The shore edge cannot see under such water; it is off for it.
*/
static qboolean HZM_WaterWritesDepth( const shader_t *sh )
{
	int i;

	if ( sh->sort <= SS_OPAQUE ) {
		return qtrue;
	}
	for ( i = 0; i < MAX_SHADER_STAGES; i++ ) {
		if ( sh->stages[i] && sh->stages[i]->active && ( sh->stages[i]->stateBits & GLS_DEPTHMASK_TRUE ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

/*
[2026-11-13, user] OMAHA SURF ZONE (r_hzmWaterSurf, -1 = AUTO = OFF until the user approves the look, 1 = on; m3l1a only - it is fitted to that beach). The still-
water edge is y = -800 and the sand rises ~0.03 toward it (surface -520, sand -576 where the boats ground at y -2655,
bug-2537): with a ~1 m Channel swell the waves crest from about y -2900, a little seaward of where the boats stop,
break, and run up as white water. hzmwater_fp HzmSurfTrain draws it; the old painted surf bands of this pass are
switched off and the coop_surf_bore foam layer is not drawn (it would double the break line), gl2 only.
*/
static cvar_t	*r_hzmWaterSurf;
/*
[2026-11-13, coordinator: 'ship Omaha's water OFF until the user approves proper views'] r_hzmWaterOmaha, flags 0, -1 =
AUTO = OFF: on the Omaha maps the pass draws exactly as v1.10.79 did (its presets only - no reworked body, no far sea,
no extras, no surf, the occlusion map not bound). 1 = the new Omaha water. Live: everything it gates is read per draw.
*/
/*
[omahawater 2026-12-20, user: the Omaha ocean, waves, shoreline 'way better and more realistic', phase 1 approved] AUTO
(-1) is now ON for m3l1a and m3l1b (s_omahaAuto) - the beach the surf zone below is fitted to - and stays OFF for the
other maps of the Omaha list (e3l1, e3l2, obj_team3: nobody has looked at them with it). 0 = the v1.10.79 water exactly
as it shipped until v1.10.109, 1 = on (any Omaha-list map). r_hzmWaterSurf: -1 = AUTO = on (m3l1a, m3l1b), 0 = the
November body + far sea without the surf zone.
THE BEACH (HZM_WaterSurfOn): the pass alone draws Omaha's water. hzmwater_fp: one 6.25 s swell train breaking with a
white crest, the swash running up the sand and draining back on the same clock, wet sand and the foam line it leaves,
water you see the sand through where it is thin, foam collars and lee streaks round what stands in it, depth colour by
the distance offshore. The painted layers it replaces are not drawn while it is up (shader->hzmBeachHide, set here by
image name, read in tr_shade.c): the sheet's tint, wash, break foam and crest (its blood stays), the sea's froth, sheen
and painted crest, the sand strip's painted wet line and foam; and the sheet's flap hinge is not applied (it cut the
water against the sand in one ruled line). With the pass off (r_hzmWater 0, gl1) all of them draw as before.
*/
static cvar_t	*r_hzmWaterOmaha;
static cvar_t	*r_hzmWaterBlood;         // the beach: blood in the water. 1 = on (dark, small clouds), 2 = the strong bright blood of the 2026-12-21 stills (kept for comparison), 0 = none
static cvar_t	*r_hzmWaterSurfDbg;       // debug: bits switch parts of the surf zone off (hzmwater_fp HzmDbgOff), 0 = all on
/*
[omahawater 2026-12-22, user: "Shouldn't waves also have more depth?"] ONE SWITCH, the server's: sv_omahaSwell (default 1 since v1.10.116;
CVAR_SYSTEMINFO, so every client of that server gets it - the landing craft are moved by the server and must ride the same
sea everybody sees; the client game reads it from the server's system info and hands it over in r_hzmSwellSrv). r_hzmWaterSwell -1 (default) follows it, 0 = never on this machine, 1 = always (test). Off: the
beach water is a flat sheet with the waves in its lighting and foam, as before; on: the swell has real height. The
surface is displaced in hzmwater_vp by qcommon/hzm_swell.h's function, times r_hzmWaterSwellK (1.45: a mean breaker of
36 u = 3 ft). The waterline sheet has three rows of vertices, so the pass draws its own grid over it (built at map load
from the sheet's faces: s_swellVao); the open-sea mesh is displaced as it comes (its rows are 122 u apart). Both write
depth - a height field without it shows its far troughs through its near crests - and the sea mesh's own lid stage is
not drawn. gl2 only; the client game's ride (cg_hzmSwellRide) reads the same cvars and r_hzmBeachSheet.
*/
static cvar_t	*r_hzmWaterSwell;
static cvar_t	*r_hzmSwellSrv;
static cvar_t	*r_hzmWaterSwellK;
#define HZM_SWELL_CX      64            // cells of the grid along the shore per sheet face (41 u on m3l1a: the hummocks along a crest are 210 u and up)
#define HZM_SWELL_CY      27            // ... and across it (25.8 u)
#define HZM_SWELL_FACES   32
typedef struct {
	const shader_t	*shader;
	int				firstIndex, numIndexes, view;
} hzmSwellGroup_t;
static vao_t			*s_swellVao;
static hzmSwellGroup_t	s_swellGrp[HZM_SWELL_FACES];
static int				s_swellGrpN;
int						hzmSwellView;       // counts the views of the back end (tr_backend.c): each group is drawn once a view
#define HZM_BEACH_SEAMESH 0x20000000      // shader->hzmBeachHide: the open-sea mesh (its lid stage gives way to the displaced surface)
static cvar_t	*r_hzmWaterBelow;         // the beach: the pass draws the surface from below too (bright window overhead, dark mirror beyond it) and light patterns play on the bed while the eye is under water; 0 = the painted underside, as shipped
static cvar_t	*r_hzmWaterReflect;       // the beach: screen-space reflections of what stands in the water: 0 off, 1 (5 steps), 2 (8 steps) - and off with the menu's Real Reflections row (r_hzmReflect 0)
static qboolean	s_omahaAuto;              // m3l1a / m3l1b: r_hzmWaterOmaha -1 means on
static qboolean HZM_WaterOmahaOn( void )
{
	int v = r_hzmWaterOmaha ? r_hzmWaterOmaha->integer : 0;
	return ( !tr.hzmOmahaWorld || v > 0 || ( v < 0 && s_omahaAuto ) ) ? qtrue : qfalse;
}
static qboolean	s_surfMap;                // this map has the fitted surf zone
static float	s_surfEdgeY = -768.0f;    // the land edge of its waterline sheet (m3l1a -768, m3l1b -6736), read from the BSP
static vec4_t	s_seaRect;                // xy bounds of the map's own sea surfaces: the far plane draws outside them only
static float	s_surfSeamY = -2160.0f, s_surfSeamZ = -520.0f, s_surfEdgeZ = -479.0f;     // the sheet's seam with the sea, and its top
#define HZM_BEACH_NODEFORM 0x40000000     // shader->hzmBeachHide: do not apply the CPU deform (the sheet's flap)
shader_t		*hzmSurfHideShader;         // R_AddDrawSurf (tr_main.c) skips it while the surf zone draws
qboolean		hzmSurfHideOn;
int				hzmSurfHideDbg[3];          // r_hzmWaterFxDbg 16: [0] counting on, [1] draws skipped, [2] draws of the same name NOT skipped

static qboolean HZM_WaterSurfOn( void )
{
	return ( s_surfMap && HZM_WaterOmahaOn() && r_hzmWaterSurf && ( r_hzmWaterSurf->integer < 0 ? 1 : r_hzmWaterSurf->integer ) && HZM_WaterFade() > 0.0f ) ? qtrue : qfalse;
}

// the swell is drawn with real height: the switch, the surf zone it belongs to, and the grid it needs
static qboolean HZM_WaterSwellOn( void )
{
	return ( s_swellVao && r_hzmWaterSwell && ( r_hzmWaterSwell->integer < 0 ? r_hzmSwellSrv->integer : r_hzmWaterSwell->integer ) > 0 && r_hzmWaterSwellK && r_hzmWaterSwellK->value > 0.0f && HZM_WaterSurfOn() ) ? qtrue : qfalse;
}

/*
RB_HZMSwellHideStage - tr_shade.c, with RB_HZMBeachActive: the open-sea mesh's lid (stage 0: it writes the depth of the
undisplaced mesh, and the displaced surface would fail against it in every trough) is not drawn while the swell is
*/
qboolean RB_HZMSwellHideStage( const shader_t *sh, int stage )
{
	return ( stage == 0 && ( sh->hzmBeachHide & HZM_BEACH_SEAMESH ) && HZM_WaterSwellOn() ) ? qtrue : qfalse;
}

/*
THE APRON. The open-sea mesh (docs/tools/gen_coop_sea.py: 124 u columns, 123.9 u rows, from the seam out) is far too coarse
for the breakers that stand on the bar where the landing craft stop: a crest cut across by its long triangles met the sheet's
fine grid in a step of 15 to 25 u along the whole seam line (y -2160). So the first HZM_APRON_ROWS rows of it are drawn from
this grid instead: the sheet grid's own columns (three to one of the mesh's), four rows to one. Its shore edge has the sheet's
vertices, its sea edge the mesh's own (the last strip is stitched three cells to one), so neither edge can open; the mesh's
rows under it are sunk below the bed in hzmwater_vp (u_HzmFar0.y). Drawn with the mesh's first batch of a view, and only if
that batch really lies on this lattice (HZM_ApronFits): a regenerated mesh of another pitch falls back to the plain draw.
*/
#define HZM_APRON_ROWS    8             // rows of the open-sea mesh it stands for (to y -3151: beyond, a wave is 11 rows long)
#define HZM_APRON_SUBY    4
#define HZM_APRON_COLS    128           // the mesh's columns ...
#define HZM_APRON_SUBX    3             // ... and the sheet grid's per column
#define HZM_APRON_X0      ( -7872.0f )
#define HZM_APRON_DX      124.0f
#define HZM_APRON_DY      ( 11152.0f / 90.0f )
static vao_t	*s_apronVao;
static int		s_apronIdx;
static int		s_apronView = -1;

static void HZM_ApronBuild( void )
{
	const int	cx = HZM_APRON_COLS * HZM_APRON_SUBX, cy = HZM_APRON_ROWS * HZM_APRON_SUBY;
	const int	maxV = ( cx + 1 ) * ( cy + 1 ) + 2 * ( HZM_APRON_COLS + 1 );
	const int	maxI = cx * ( cy - 1 ) * 6 + HZM_APRON_COLS * ( HZM_APRON_SUBX + 1 ) * 3 + HZM_APRON_COLS * 6;
	srfVert_t	*verts = ri.Hunk_AllocateTempMemory( maxV * sizeof( *verts ) );
	glIndex_t	*idx = ri.Hunk_AllocateTempMemory( maxI * sizeof( *idx ) );
	vec3_t		up = { 0.0f, 0.0f, 1.0f };
	int			nv = 0, ni = 0, i, j, k;

	Com_Memset( verts, 0, maxV * sizeof( *verts ) );
	for ( j = 0; j <= cy + 1; j++ ) {     // the last one is a skirt under the mesh's edge: 60 u on, 3 u down
		int step = ( j >= cy ) ? HZM_APRON_SUBX : 1;
		for ( i = 0; i <= cx; i += step ) {
			srfVert_t *o = &verts[nv++];
			o->xyz[0] = HZM_APRON_X0 + i * ( HZM_APRON_DX / HZM_APRON_SUBX );
			o->xyz[1] = s_surfSeamY - MIN( j, cy ) * ( HZM_APRON_DY / HZM_APRON_SUBY ) - ( j > cy ? 60.0f : 0.0f );
			o->xyz[2] = s_surfSeamZ - ( j > cy ? 3.0f : 0.0f );
			R_VaoPackNormal( o->normal, up );
		}
	}
	for ( j = 0; j < cy - 1; j++ ) {
		for ( i = 0; i < cx; i++ ) {
			int a = j * ( cx + 1 ) + i, b = a + 1, e = a + cx + 1, g = e + 1;
			idx[ni++] = a; idx[ni++] = b; idx[ni++] = g;
			idx[ni++] = a; idx[ni++] = g; idx[ni++] = e;
		}
	}
	for ( i = 0; i < HZM_APRON_COLS; i++ ) {
		int a = ( cy - 1 ) * ( cx + 1 ) + i * HZM_APRON_SUBX, e = cy * ( cx + 1 ) + i, s = e + HZM_APRON_COLS + 1;
		for ( k = 0; k < HZM_APRON_SUBX; k++ ) {     // a fan: the fine cells of a column share the mesh's vertex nearer them
			idx[ni++] = a + k; idx[ni++] = a + k + 1; idx[ni++] = ( k < 2 ) ? e : e + 1;
		}
		idx[ni++] = a + 2; idx[ni++] = e + 1; idx[ni++] = e;
		idx[ni++] = e; idx[ni++] = e + 1; idx[ni++] = s + 1;
		idx[ni++] = e; idx[ni++] = s + 1; idx[ni++] = s;
	}
	s_apronVao = R_CreateVao2( "hzmSwellApron", nv, verts, ni, idx );
	s_apronIdx = ni;
	s_apronView = -1;
	ri.Hunk_FreeTempMemory( idx );
	ri.Hunk_FreeTempMemory( verts );
	ri.Printf( PRINT_ALL, "^~^~^ HZMSWELL apron: %d of %d verts, %d of %d indexes, y %.0f to %.0f\n", nv, maxV, ni, maxI, s_surfSeamY, s_surfSeamY - HZM_APRON_ROWS * HZM_APRON_DY );
}

// does the batch in tess (the open-sea mesh, in its entity's space) lie on the apron's lattice
static qboolean HZM_ApronFits( void )
{
	int		n, k;

	if ( !s_apronVao || tess.numVertexes < 2 || fabs( backEnd.or.origin[2] - s_surfSeamZ ) > 0.25f ) {
		return qfalse;
	}
	for ( n = 0; n < 2; n++ ) {
		const float	*v = tess.xyz[n ? tess.numVertexes - 1 : 0];
		float		w[2], c, r;
		for ( k = 0; k < 2; k++ ) {
			w[k] = backEnd.or.origin[k] + v[0] * backEnd.or.axis[0][k] + v[1] * backEnd.or.axis[1][k];
		}
		c = ( w[0] - HZM_APRON_X0 ) / HZM_APRON_DX;
		r = ( s_surfSeamY - w[1] ) / HZM_APRON_DY;
		if ( fabs( c - floor( c + 0.5f ) ) > 0.01f || fabs( r - floor( r + 0.5f ) ) > 0.01f ) {
			static qboolean said = qfalse;
			if ( !said ) {
				ri.Printf( PRINT_ALL, "^~^~^ HZMSWELL apron off: the sea mesh is not on its lattice (%.1f %.1f)\n", w[0], w[1] );
				said = qtrue;
			}
			return qfalse;
		}
	}
	return qtrue;
}

/*
HZM_SwellGridBuild - map load: the waterline sheet's faces, each cut into HZM_SWELL_CX x HZM_SWELL_CY cells with every
attribute interpolated (so the lightmap and the texture ramp stay the sheet's own), grouped by shader, plus a skirt that
runs 48 u out under the open-sea mesh along the seam (the two grids do not share their vertices there). One static VAO.
Any sheet surface that is not a four-cornered face: no grid, and the swell stays off on this map.
*/
static void HZM_SwellGridBuild( void )
{
	const srfBspSurface_t	*face[HZM_SWELL_FACES];
	const shader_t			*fsh[HZM_SWELL_FACES];
	srfVert_t				*verts;
	glIndex_t				*idx;
	int						nf = 0, i, j, k, f, nv = 0, ni = 0;
	const int				perV = ( HZM_SWELL_CX + 1 ) * ( HZM_SWELL_CY + 2 ), perI = HZM_SWELL_CX * ( HZM_SWELL_CY + 1 ) * 6;
	vec3_t					up = { 0.0f, 0.0f, 1.0f };

	s_swellVao = NULL;
	s_apronVao = NULL;
	s_swellGrpN = 0;
	if ( !s_surfMap || !tr.world ) {
		return;
	}
	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		const msurface_t *surf = &tr.world->surfaces[i];
		const srfBspSurface_t *srf;
		if ( !surf->shader || !surf->data || Q_stricmp( surf->shader->name, "textures/misc_outside/deepbluesea_shoreline" ) ) {
			continue;
		}
		srf = (const srfBspSurface_t *)surf->data;
		if ( *surf->data != SF_FACE || srf->numVerts != 4 || srf->numIndexes != 6 || nf >= HZM_SWELL_FACES ) {
			ri.Printf( PRINT_ALL, "^~^~^ HZMSWELL no grid: a sheet surface is not a four-cornered face (type %d, %d verts, %d indexes)\n", (int)*surf->data, srf->numVerts, srf->numIndexes );
			return;
		}
		face[nf] = srf;
		fsh[nf] = surf->shader;
		nf++;
	}
	if ( !nf || nf * perV > 65000 ) {
		return;
	}
	// one group per shader: its faces in a row
	for ( i = 0; i < nf; i++ ) {
		for ( j = i + 1; j < nf; j++ ) {
			if ( fsh[j] < fsh[i] ) {
				const srfBspSurface_t *tf = face[i]; const shader_t *ts = fsh[i];
				face[i] = face[j]; fsh[i] = fsh[j]; face[j] = tf; fsh[j] = ts;
			}
		}
	}
	verts = ri.Hunk_AllocateTempMemory( nf * perV * sizeof( *verts ) );
	idx = ri.Hunk_AllocateTempMemory( nf * perI * sizeof( *idx ) );
	for ( f = 0; f < nf; f++ ) {
		const srfBspSurface_t *srf = face[f];
		const srfVert_t *c[4];
		int		t0[3], t1[3], d[2], o[2], nd = 0, no = 0, base = nv, cu, cv, seamRow = -1, faceFirst = ni;
		qboolean uAlong;

		// the two triangles share the diagonal; the corners in order round the face: a, d0, b, d1
		for ( k = 0; k < 3; k++ ) {
			t0[k] = srf->indexes[k];
			t1[k] = srf->indexes[3 + k];
		}
		for ( k = 0; k < 3; k++ ) {
			if ( t0[k] == t1[0] || t0[k] == t1[1] || t0[k] == t1[2] ) {
				if ( nd < 2 ) { d[nd] = t0[k]; }
				nd++;
			} else {
				if ( no < 2 ) { o[no] = t0[k]; }
				no++;
			}
		}
		for ( k = 0; k < 3; k++ ) {
			if ( t1[k] != t0[0] && t1[k] != t0[1] && t1[k] != t0[2] ) {
				if ( no < 2 ) { o[no] = t1[k]; }
				no++;
			}
		}
		if ( nd != 2 || no != 2 ) {
			ri.Printf( PRINT_ALL, "^~^~^ HZMSWELL no grid: a sheet face is not two triangles on one diagonal\n" );
			ri.Hunk_FreeTempMemory( idx );
			ri.Hunk_FreeTempMemory( verts );
			return;
		}
		c[0] = &srf->verts[o[0]]; c[1] = &srf->verts[d[0]]; c[2] = &srf->verts[o[1]]; c[3] = &srf->verts[d[1]];
		// u runs c0 -> c1 (and c3 -> c2), v runs c0 -> c3: which of them is along the shore (x)
		uAlong = ( fabs( c[1]->xyz[0] - c[0]->xyz[0] ) > fabs( c[1]->xyz[1] - c[0]->xyz[1] ) ) ? qtrue : qfalse;
		cu = uAlong ? HZM_SWELL_CX : HZM_SWELL_CY;
		cv = uAlong ? HZM_SWELL_CY : HZM_SWELL_CX;
		for ( j = 0; j <= cv; j++ ) {
			for ( i = 0; i <= cu; i++ ) {
				float u = (float)i / cu, v = (float)j / cv;
				float w0 = ( 1.0f - u ) * ( 1.0f - v ), w1 = u * ( 1.0f - v ), w2 = u * v, w3 = ( 1.0f - u ) * v;
				srfVert_t *o2 = &verts[nv++];

				*o2 = *c[0];
				for ( k = 0; k < 3; k++ ) {
					o2->xyz[k] = w0 * c[0]->xyz[k] + w1 * c[1]->xyz[k] + w2 * c[2]->xyz[k] + w3 * c[3]->xyz[k];
				}
				for ( k = 0; k < 2; k++ ) {
					o2->st[k] = w0 * c[0]->st[k] + w1 * c[1]->st[k] + w2 * c[2]->st[k] + w3 * c[3]->st[k];
					o2->lightmap[k] = w0 * c[0]->lightmap[k] + w1 * c[1]->lightmap[k] + w2 * c[2]->lightmap[k] + w3 * c[3]->lightmap[k];
				}
				R_VaoPackNormal( o2->normal, up );
			}
		}
		for ( j = 0; j < cv; j++ ) {
			for ( i = 0; i < cu; i++ ) {
				int a = base + j * ( cu + 1 ) + i, b = a + 1, e = a + cu + 1, g = e + 1;
				idx[ni++] = a; idx[ni++] = b; idx[ni++] = g;
				idx[ni++] = a; idx[ni++] = g; idx[ni++] = e;
			}
		}
		// the skirt: where an edge of this face lies on the seam, a strip from that edge 48 u out to sea and 4 u down
		if ( uAlong ) {
			if ( fabs( c[0]->xyz[1] - s_surfSeamY ) < 1.0f && fabs( c[1]->xyz[1] - s_surfSeamY ) < 1.0f ) {
				seamRow = 0;
			} else if ( fabs( c[3]->xyz[1] - s_surfSeamY ) < 1.0f && fabs( c[2]->xyz[1] - s_surfSeamY ) < 1.0f ) {
				seamRow = cv;
			}
			if ( seamRow >= 0 ) {
				int sk = nv;
				for ( i = 0; i <= cu; i++ ) {
					srfVert_t *o2 = &verts[nv++];
					*o2 = verts[base + seamRow * ( cu + 1 ) + i];
					o2->xyz[1] -= 48.0f;
					o2->xyz[2] -= 4.0f;
				}
				for ( i = 0; i < cu; i++ ) {
					int a = base + seamRow * ( cu + 1 ) + i, b = a + 1, e = sk + i, g = e + 1;
					idx[ni++] = a; idx[ni++] = b; idx[ni++] = g;
					idx[ni++] = a; idx[ni++] = g; idx[ni++] = e;
				}
			}
		}
		if ( !s_swellGrpN || s_swellGrp[s_swellGrpN - 1].shader != fsh[f] ) {
			s_swellGrp[s_swellGrpN].shader = fsh[f];
			s_swellGrp[s_swellGrpN].firstIndex = faceFirst;
			s_swellGrp[s_swellGrpN].numIndexes = 0;
			s_swellGrp[s_swellGrpN].view = -1;
			s_swellGrpN++;
		}
		s_swellGrp[s_swellGrpN - 1].numIndexes = ni - s_swellGrp[s_swellGrpN - 1].firstIndex;
	}
	s_swellVao = R_CreateVao2( "hzmSwellGrid", nv, verts, ni, idx );
	HZM_ApronBuild();
	ri.Hunk_FreeTempMemory( idx );
	ri.Hunk_FreeTempMemory( verts );
	ri.Printf( PRINT_ALL, "^~^~^ HZMSWELL grid: %d faces, %d shaders, %d verts, %d tris\n", nf, s_swellGrpN, nv, ni / 3 );
}

// the pass's own grid in place of the sheet batch of this shader (once a view); qfalse = not ours, draw the batch
static qboolean HZM_SwellDrawGrid( const shader_t *sh )
{
	int		g;
	vao_t	*old = glState.currentVao;

	for ( g = 0; g < s_swellGrpN; g++ ) {
		if ( s_swellGrp[g].shader == sh ) {
			break;
		}
	}
	if ( g == s_swellGrpN ) {
		return qfalse;
	}
	if ( s_swellGrp[g].view == hzmSwellView ) {
		return qtrue;     // a second batch of the same shader in this view: the whole group is already drawn
	}
	s_swellGrp[g].view = hzmSwellView;
	R_BindVao( s_swellVao );
	GL_Cull( CT_TWO_SIDED );
	hzmPerf.glDraws++;
	qglDrawElements( GL_TRIANGLES, s_swellGrp[g].numIndexes, GL_INDEX_TYPE, BUFFER_OFFSET( s_swellGrp[g].firstIndex * sizeof( glIndex_t ) ) );
	if ( old ) {
		R_BindVao( old );
	}
	return qtrue;
}

/*
HZM_WaterBeachTag - which stages of an Omaha shader the beach replaces (see r_hzmWaterOmaha). By the image each stage
maps, not by its index, so a reordered or regenerated .shader keeps working; a stage whose image is not named here draws.
*/
static void HZM_WaterBeachTag( shader_t *sh )
{
	static const char *const sheet[] = { "oceandday1", "breakfoam", "wash2", "ocean2a_shore", "bloodwash" };     // its blood lay on the new water as dark blotches: the pass draws its own (r_hzmWaterBlood)
	static const char *const sea[]   = { "froth2", "sky_sheen", "ocean2a_shore" };
	static const char *const sand[]  = { "wetsand_swash", "wetsand_foam", "swashblood" };     // the blood rode the painted wet line: without it, it slid over dry sand
	const char *const *list = NULL;
	int		n = 0, i, k, first = 0;

	sh->hzmBeachHide = 0;
	if ( !s_surfMap ) {
		return;
	}
	if ( !Q_stricmp( sh->name, "textures/misc_outside/deepbluesea_shoreline" ) ) {
		list = sheet; n = 5;
		sh->hzmBeachHide |= HZM_BEACH_NODEFORM;
	} else if ( !Q_stricmp( sh->name, "textures/misc_outside/deepbluesea" ) || !Q_stricmp( sh->name, "coop_sea_deep" ) ) {
		list = sea; n = 3; first = 1;     // stage 0 is the lid: it writes the depth and is what shows from below
		if ( !Q_stricmp( sh->name, "coop_sea_deep" ) ) {
			sh->hzmBeachHide |= HZM_BEACH_SEAMESH;     // ... and gives way to the displaced surface (RB_HZMSwellHideStage)
		}
	} else if ( !Q_stricmp( sh->name, "textures/mohtest/omaha_set4_shoreline" ) ) {
		list = sand; n = 3; first = 1;
	} else {
		return;
	}
	for ( i = first; i < MAX_SHADER_STAGES; i++ ) {
		const shaderStage_t *st = sh->stages[i];
		if ( !st || !st->active ) {
			break;
		}
		if ( i > 0 && ( list == sea ) && ( st->stateBits & GLS_DSTBLEND_BITS ) == GLS_DSTBLEND_ONE ) {
			sh->hzmBeachHide |= 1 << i;     // every additive layer of the sea (the pass covers them)
			continue;
		}
		for ( k = 0; k < n; k++ ) {
			if ( st->bundle[0].image[0] && strstr( st->bundle[0].image[0]->imgName, list[k] ) ) {
				sh->hzmBeachHide |= 1 << i;
				break;
			}
		}
	}
	ri.Printf( PRINT_DEVELOPER, "^~^~^ HZMBEACH %s hides stages 0x%x deform %d\n", sh->name, sh->hzmBeachHide & 0xff,
	           ( sh->hzmBeachHide & HZM_BEACH_NODEFORM ) ? 0 : 1 );
}

/*
RB_HZMBeachActive - the beach draws in THIS view: exactly the views RB_HZMWaterPass draws in (its early returns, kept in
step by hand). Where the pass does not draw - the retail bypass, a portal, a cube face, the mirrored view - the painted
layers must, or the sea there is bare. Asked only for the few shaders with hzmBeachHide set.
*/
qboolean RB_HZMBeachActive( void )
{
	float wz;

	if ( !HZM_WaterSurfOn() || ( r_hzmWaterDbg && ( r_hzmWaterDbg->integer & 4 ) ) ) {
		return qfalse;
	}
	// an eye under the surface: with r_hzmWaterBelow the pass draws the surface from below itself (hzmwater_fp, u_HzmFx1.y);
	// without it the pass discards there and the painted layers draw, as shipped
	wz = s_surfSeamZ + ( backEnd.viewParms.or.origin[1] - s_surfSeamY ) * ( s_surfEdgeZ - s_surfSeamZ ) / MAX( s_surfEdgeY - s_surfSeamY, 1.0f );
	if ( backEnd.viewParms.or.origin[2] < Com_Clamp( s_surfSeamZ, s_surfEdgeZ, wz ) && !( r_hzmWaterBelow && r_hzmWaterBelow->integer ) ) {
		return qfalse;
	}
	if ( backEnd.depthFill || backEnd.projection2D || ( backEnd.viewParms.flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW | VPF_HZMPLANAR ) )
	     || backEnd.viewParms.isPortal || backEnd.viewParms.isPortalSky
	     || ( tr.renderCubeFbo && glState.currentFBO == tr.renderCubeFbo ) || r_lightmap->integer
	     || !tr.hzmWaterShader[0].program || !tr.hzmWaterShader[1].program ) {
		return qfalse;
	}
	return qtrue;
}

/*
[omahawater 2026-12-22, user: "how would these waves impact the higgins boats that are near the shore and lightweight
objects?" ... "implement that too"] WHAT STANDS IN THE SURF. A map of the beach water (9 u x 8 u texels) with, for every
pixel of water, how near a post, a hedgehog leg, a ramp's log, a crate or a grounded hull stands (r), the streak of broken
water that trails shoreward of it (g), the calm in a hull's lee (b) and the signed distance to the inside of a hull's well
(a, 0.5 = its edge): hzmwater_fp throws foam round them as a crest passes and draws no water inside a boat. The fixed
things are the map's own static models, drawn in once at load; the hulls come from the client game (r_hzmHulls, written by
cg_hzmfloat.c when one comes to rest or leaves) and are drawn in again only when that list changes. Only read with the
swell on. The list of the fixed things goes back to the client game (r_hzmSurfPosts) for the spray they throw.
*/
#define HZM_OBS_W	1024
#define HZM_OBS_H	256
#define HZM_OBS_X0	-4608.0f
#define HZM_OBS_Y0	-2776.0f
#define HZM_OBS_CX	9.0f
#define HZM_OBS_CY	8.0f
static image_t	*s_obsImage;
static byte		s_obsBase[HZM_OBS_W * HZM_OBS_H * 4], s_obsNow[HZM_OBS_W * HZM_OBS_H * 4];
static cvar_t	*r_hzmHulls;
static int		s_obsMod;
static int		s_obsRow0, s_obsRow1;           // rows the hulls of the last list touched

static void HZM_ObsMax( byte *b, float v )
{
	int i = (int)( v * 255.0f + 0.5f );
	if ( i > *b ) {
		*b = (byte)MIN( i, 255 );
	}
}

// a round thing of radius r at (x, y): the ring at it, the streak behind it
static void HZM_ObsPost( byte *img, float x, float y, float r )
{
	int		i, j;
	int		i0 = (int)floor( ( x - r - 60.0f - HZM_OBS_X0 ) / HZM_OBS_CX ), i1 = (int)ceil( ( x + r + 60.0f - HZM_OBS_X0 ) / HZM_OBS_CX );
	int		j0 = (int)floor( ( y - r - 40.0f - HZM_OBS_Y0 ) / HZM_OBS_CY ), j1 = (int)ceil( ( y + r + 170.0f - HZM_OBS_Y0 ) / HZM_OBS_CY );

	for ( j = MAX( j0, 1 ); j <= MIN( j1, HZM_OBS_H - 2 ); j++ ) {
		for ( i = MAX( i0, 1 ); i <= MIN( i1, HZM_OBS_W - 2 ); i++ ) {
			byte	*p = img + ( j * HZM_OBS_W + i ) * 4;
			float	dx = HZM_OBS_X0 + ( i + 0.5f ) * HZM_OBS_CX - x, dy = HZM_OBS_Y0 + ( j + 0.5f ) * HZM_OBS_CY - y;
			float	d = sqrtf( dx * dx + dy * dy ) - r;
			HZM_ObsMax( p, d <= 0.0f ? 1.0f : expf( -d / 11.0f ) );
			if ( dy > 0.0f && dy < 160.0f ) {
				float w = r * 0.8f + 6.0f + 0.16f * dy, q = 1.0f - fabsf( dx ) / w;
				if ( q > 0.0f ) {
					HZM_ObsMax( p + 1, q * ( 2.0f - q ) * ( 1.0f - dy / 160.0f ) * MIN( 1.0f, dy / 14.0f + 0.4f ) );
				}
			}
		}
	}
}

// a hull: well 1 = an intact boat with a dry deck (no water is drawn in it)
static void HZM_ObsHull( byte *img, float x, float y, float yaw, int well )
{
	const float	hx = 300.0f, hy = 104.0f;       // the outside at the waterline (higginslite.skd * 0.52)
	float		c = cosf( DEG2RAD( yaw ) ), s = sinf( DEG2RAD( yaw ) );
	int			i, j;
	int			i0 = (int)floor( ( x - 520.0f - HZM_OBS_X0 ) / HZM_OBS_CX ), i1 = (int)ceil( ( x + 520.0f - HZM_OBS_X0 ) / HZM_OBS_CX );
	int			j0 = (int)floor( ( y - 400.0f - HZM_OBS_Y0 ) / HZM_OBS_CY ), j1 = (int)ceil( ( y + 640.0f - HZM_OBS_Y0 ) / HZM_OBS_CY );

	j0 = MAX( j0, 1 );
	j1 = MIN( j1, HZM_OBS_H - 2 );
	if ( j0 > j1 ) {
		return;
	}
	s_obsRow0 = MIN( s_obsRow0, j0 );
	s_obsRow1 = MAX( s_obsRow1, j1 );
	for ( j = j0; j <= j1; j++ ) {
		for ( i = MAX( i0, 1 ); i <= MIN( i1, HZM_OBS_W - 2 ); i++ ) {
			byte	*p = img + ( j * HZM_OBS_W + i ) * 4;
			float	dx = HZM_OBS_X0 + ( i + 0.5f ) * HZM_OBS_CX - x, dy = HZM_OBS_Y0 + ( j + 0.5f ) * HZM_OBS_CY - y;
			float	l = dx * c + dy * s, w = -dx * s + dy * c;
			float	ax = fabsf( l ) - hx, ay = fabsf( w ) - hy, d;
			d = ( ax > 0.0f && ay > 0.0f ) ? sqrtf( ax * ax + ay * ay ) : MAX( ax, ay );
			HZM_ObsMax( p, d <= 0.0f ? 1.0f : expf( -d / 17.0f ) );
			// foam streams along both sides and off the bow's corners
			if ( ay > -20.0f && l > -hx ) {
				float	al = l + hx, w0 = 26.0f + 0.05f * al, q = 1.0f - fabsf( ay - 4.0f ) / w0;
				if ( q > 0.0f && al < 2.0f * hx + 160.0f ) {
					HZM_ObsMax( p + 1, 0.9f * q * ( 2.0f - q ) * ( al < 420.0f ? 1.0f : 1.0f - ( al - 420.0f ) / ( 2.0f * hx - 260.0f ) ) );
				}
			}
			// the lee: shoreward of her, narrowing
			if ( l > -60.0f ) {
				float	q = 1.0f - fabsf( w ) / ( hy + 30.0f - 0.10f * MAX( l, 0.0f ) ), e = 1.0f - MAX( l - 200.0f, 0.0f ) / 420.0f;
				if ( q > 0.0f && e > 0.0f ) {
					HZM_ObsMax( p + 2, MIN( 1.0f, q * 2.2f ) * e * MIN( 1.0f, ( l + 60.0f ) / 160.0f ) );
				}
			}
			if ( well ) {
				float	wx = fabsf( l + 9.0f ) - 271.0f, wy = fabsf( w ) - 82.0f, wd = MAX( wx, wy );      // local x -280 .. 262, the ramp's hinge
				int		a = (int)( 128.0f + wd * 2.0f );
				a = MAX( 0, MIN( 255, a ) );
				if ( a < p[3] ) {
					p[3] = (byte)a;
				}
			}
		}
	}
}

static void HZM_ObsBuild( void )
{
	static char	list[4096];
	int			i, n = 0, len = 0;

	s_obsImage = NULL;
	s_obsMod = -1;
	for ( i = 0; i < HZM_OBS_W * HZM_OBS_H; i++ ) {
		s_obsBase[i * 4] = s_obsBase[i * 4 + 1] = s_obsBase[i * 4 + 2] = 0;
		s_obsBase[i * 4 + 3] = 255;
	}
	list[0] = 0;
	for ( i = 0; i < tr.world->numStaticModels; i++ ) {
		const cStaticModelUnpacked_t *sm = &tr.world->staticModels[i];
		float	x = sm->origin[0], y = sm->origin[1], z = sm->origin[2], sc = sm->scale > 0.0f ? sm->scale : 1.0f;
		float	c = cosf( DEG2RAD( sm->angles[1] ) ), s = sinf( DEG2RAD( sm->angles[1] ) ), wz, h, r;
		float	cx = x, cy = y, cr = 10.0f;
		int		k;

		if ( y < HZM_OBS_Y0 || y > s_surfEdgeY || fabsf( x ) > 4500.0f ) {
			continue;
		}
		wz = y <= s_surfSeamY ? s_surfSeamZ : s_surfSeamZ + ( s_surfEdgeZ - s_surfSeamZ ) * ( y - s_surfSeamY ) / ( s_surfEdgeY - s_surfSeamY );
		h = ( wz - z ) / sc;          // where the still water cuts it, over its foot
		if ( h < -4.0f ) {
			continue;
		}
		if ( Q_stristr( sm->model, "hedgehog" ) ) {
			if ( h > 108.0f ) {
				continue;             // wholly under
			}
			r = 57.0f * fabsf( 1.0f - 2.0f * MAX( h, 0.0f ) / 97.0f );
			for ( k = 0; k < 3; k++ ) {
				float a = DEG2RAD( sm->angles[1] + 30.0f + 120.0f * k + ( h > 48.0f ? 60.0f : 0.0f ) );
				HZM_ObsPost( s_obsBase, x + cosf( a ) * r * sc, y + sinf( a ) * r * sc, 9.0f );
			}
			cr = 14.0f + 0.5f * r;
		} else if ( Q_stristr( sm->model, "minepole" ) ) {
			if ( h > 108.0f ) {
				continue;
			}
			r = ( -38.0f + 93.0f * MAX( h, 0.0f ) / 102.0f ) * sc;
			cx = x + c * r;
			cy = y + s * r;
			HZM_ObsPost( s_obsBase, cx, cy, 8.0f );
		} else if ( Q_stristr( sm->model, "ramp_" ) ) {
			r = ( -239.0f + 393.0f * MIN( 1.0f, MAX( h, 0.0f ) / 140.0f ) ) * sc;
			HZM_ObsPost( s_obsBase, x + c * r, y + s * r, 10.0f );
			cx = x + c * 105.0f * sc;
			cy = y + s * 105.0f * sc;
			HZM_ObsPost( s_obsBase, cx - s * 36.0f * sc, cy + c * 36.0f * sc, 8.0f );
			HZM_ObsPost( s_obsBase, cx + s * 36.0f * sc, cy - c * 36.0f * sc, 8.0f );
			cr = 34.0f;
		} else if ( Q_stristr( sm->model, "crate" ) ) {
			if ( h > 26.0f ) {
				continue;
			}
			HZM_ObsPost( s_obsBase, x, y, 13.0f );
			cr = 14.0f;
		} else {
			continue;
		}
		if ( n < 96 && len < (int)sizeof( list ) - 32 ) {
			len += Com_sprintf( list + len, sizeof( list ) - len, "%.0f %.0f %.0f;", cx, cy, cr );
			n++;
		}
	}
	ri.Cvar_Get( "r_hzmSurfPosts", "", 0 );
	ri.Cvar_Set( "r_hzmSurfPosts", list );
	Com_Memcpy( s_obsNow, s_obsBase, sizeof( s_obsNow ) );
	s_obsRow0 = HZM_OBS_H;
	s_obsRow1 = -1;
	s_obsImage = R_CreateImage( "*hzmSurfObs", s_obsNow, HZM_OBS_W, HZM_OBS_H, IMGTYPE_COLORALPHA,
	                            IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE | IMGFLAG_CLAMPTOEDGE, GL_RGBA8 );
	ri.Printf( PRINT_ALL, "^~^~^ HZMBEACH things standing in the surf: %d\n", n );
}

// once a frame with the swell on: has the list of grounded hulls changed
static void HZM_ObsFrame( void )
{
	const char	*s;
	int			a0 = s_obsRow0, a1 = s_obsRow1;

	if ( !s_obsImage || !r_hzmHulls || r_hzmHulls->modificationCount == s_obsMod ) {
		return;
	}
	s_obsMod = r_hzmHulls->modificationCount;
	if ( a1 >= a0 ) {
		Com_Memcpy( s_obsNow + a0 * HZM_OBS_W * 4, s_obsBase + a0 * HZM_OBS_W * 4, ( a1 - a0 + 1 ) * HZM_OBS_W * 4 );
	}
	s_obsRow0 = HZM_OBS_H;
	s_obsRow1 = -1;
	for ( s = r_hzmHulls->string; s && *s; ) {
		float	x, y, yaw;
		int		well;
		if ( sscanf( s, "%f %f %f %d", &x, &y, &yaw, &well ) == 4 ) {
			HZM_ObsHull( s_obsNow, x, y, yaw, well );
		}
		s = strchr( s, ';' );
		if ( s ) {
			s++;
		}
	}
	a0 = MIN( a0, s_obsRow0 );
	a1 = MAX( a1, s_obsRow1 );
	if ( a1 >= a0 ) {
		R_UpdateSubImage( s_obsImage, s_obsNow + a0 * HZM_OBS_W * 4, 0, a0, HZM_OBS_W, a1 - a0 + 1, GL_RGBA8 );
	}
}

/*
R_HZMWaterBeachBuild - map load: is this one of the two beach maps, where its waterline sheet ends on the sand, and the
stages the beach replaces
*/
static void R_HZMWaterBeachBuild( void )
{
	static const char *const maps[] = { "m3l1a", "m3l1b" };
	int		i, k, nv = 0;
	float	ymax = -1.0e9f, ymin = 1.0e9f, zmin = 1.0e9f, zmax = -1.0e9f;
	float	sx0 = 1.0e9f, sy0 = 1.0e9f, sx1 = -1.0e9f, sy1 = -1.0e9f;

	s_omahaAuto = ( tr.world && HZM_WaterMapIn( tr.world->baseName, maps, 2 ) ) ? qtrue : qfalse;
	s_surfMap = qfalse;
	s_swellVao = NULL;
	s_apronVao = NULL;
	s_swellGrpN = 0;
	s_obsImage = NULL;
	if ( !s_omahaAuto ) {
		return;
	}
	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		const msurface_t *surf = &tr.world->surfaces[i];
		const srfBspSurface_t *srf;
		if ( !surf->shader || !surf->data || ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) ) {
			continue;
		}
		srf = (const srfBspSurface_t *)surf->data;
		if ( !Q_stricmp( surf->shader->name, "textures/misc_outside/deepbluesea" )
		     || !Q_stricmpn( surf->shader->name, "textures/misc_outside/deepbluesea_runup", 39 ) ) {
			// the open sea's own sheets (brush models at the origin: their BSP coordinates are the world's)
			for ( k = 0; k < srf->numVerts; k++ ) {
				sx0 = MIN( sx0, srf->verts[k].xyz[0] );
				sx1 = MAX( sx1, srf->verts[k].xyz[0] );
				sy0 = MIN( sy0, srf->verts[k].xyz[1] );
				sy1 = MAX( sy1, srf->verts[k].xyz[1] );
			}
			continue;
		}
		if ( Q_stricmp( surf->shader->name, "textures/misc_outside/deepbluesea_shoreline" ) ) {
			continue;
		}
		for ( k = 0; k < srf->numVerts; k++ ) {
			ymax = MAX( ymax, srf->verts[k].xyz[1] );
			ymin = MIN( ymin, srf->verts[k].xyz[1] );
			zmax = MAX( zmax, srf->verts[k].xyz[2] );
			zmin = MIN( zmin, srf->verts[k].xyz[2] );
			nv++;
		}
	}
	if ( !nv ) {
		return;     // no waterline sheet: no beach
	}
	s_surfMap = qtrue;
	s_surfEdgeY = ymax;
	s_surfSeamY = ymin;
	s_surfSeamZ = zmin;
	s_surfEdgeZ = zmax;
	if ( sx1 > sx0 ) {
		VectorSet4( s_seaRect, sx0 + 48.0f, sy0 + 48.0f, sx1 - 48.0f, sy1 + 48.0f );     // the land side reaches under the waterline sheet
	} else {
		VectorSet4( s_seaRect, 0.0f, 0.0f, 0.0f, 0.0f );
	}
	ri.Printf( PRINT_ALL, "^~^~^ HZMBEACH sea rect %.0f %.0f .. %.0f %.0f\n", s_seaRect[0], s_seaRect[1], s_seaRect[2], s_seaRect[3] );
	for ( i = 0; i < tr.numShaders; i++ ) {
		if ( tr.shaders[i] ) {
			HZM_WaterBeachTag( tr.shaders[i] );
		}
	}
	ri.Printf( PRINT_ALL, "^~^~^ HZMBEACH map %s sheet y %.0f..%.0f z %.0f..%.0f (%d verts)\n", tr.world->baseName, s_surfSeamY, s_surfEdgeY, s_surfSeamZ, s_surfEdgeZ, nv );
	HZM_SwellGridBuild();
	HZM_ObsBuild();
}

/*
[omahawater, phase 2] LIVE BLOOD. A man hit at Omaha's water (cgame: every flesh impact, kind 2) starts a cloud in it, or
feeds the one already there: six clouds, each spreading, drifting along the shore and thinning out over 80 s
(hzmwater_fp HzmBlood). Only hits at the water of the beach maps count: between the sea's outer bound and the land edge
of the waterline sheet, and from wading depth below the surface to a standing man's chest above it.
*/
static void HZM_WaterBloodAdd( float x, float y, float z, double now, int ent )
{
	int		i, best = 0, own = -1;
	float	wz, bestS = 1e30f, bestW = 0.0f, nNew, dx, dy;
	const float	*eye = backEnd.viewParms.or.origin;

	if ( !s_surfMap || !HZM_WaterSurfOn() ) {
		return;
	}
	if ( x < s_seaRect[0] || x > s_seaRect[2] || y < s_seaRect[1] || y > s_surfEdgeY - 24.0f ) {
		return;
	}
	wz = ( y <= s_surfSeamY ) ? s_surfSeamZ
	     : s_surfSeamZ + ( s_surfEdgeZ - s_surfSeamZ ) * ( y - s_surfSeamY ) / MAX( s_surfEdgeY - s_surfSeamY, 1.0f );
	if ( z < wz - 70.0f || z > wz + 64.0f ) {
		return;
	}
	// [2026-12-22] a body that has a cloud of its own feeds that one. (It fed the first cloud within 90 u: two bodies that
	// came to rest 71 u apart both bled into the first one's cloud and the second one's own cloud starved, session s18.)
	for ( i = 0; ent >= 0 && i < HZM_FX_BLOOD; i++ ) {
		const hzmFxBlood_t	*b = &s_fxBlood[i];
		float				age = (float)( now - b->t0 );
		dx = b->x + 1.4f * age - x;
		dy = b->y - y;
		if ( HZM_BloodLive( b, now ) && b->ent == ent && dx * dx + dy * dy < 220.0f * 220.0f ) {
			own = i;
			break;
		}
	}
	for ( i = 0; i < HZM_FX_BLOOD; i++ ) {
		hzmFxBlood_t	*b = &s_fxBlood[i];
		float			age = (float)( now - b->t0 ), w, d2, n;
		qboolean		live = HZM_BloodLive( b, now );
		dx = b->x + 1.4f * age - x;
		dy = b->y - y;
		d2 = dx * dx + dy * dy;
		if ( live && ( own >= 0 ? i == own : d2 < 90.0f * 90.0f ) ) {
			// the same man, or the man next to him: one cloud, fed
			b->amt = MIN( b->amt + 0.35f, 2.0f );
			b->tf = now;     // the core is refreshed; the cloud keeps its age and its size
			// where it is held (HZM_WaterFxFrame eases it there, no jump): on its own body; a cloud no body owns is
			// adopted by the first body that bleeds into it, or drawn a third of the way to a living man's wound
			if ( ent >= 0 && ( b->ent < 0 || b->ent == ent ) ) {
				b->ent = ent;
				b->tx = x;
				b->ty = y;
				b->holdT = now;
			} else if ( ent < 0 && b->ent < 0 ) {
				float cx = b->x + 1.4f * age;
				b->tx = cx + ( x - cx ) * 0.3f;
				b->ty = b->y + ( y - b->y ) * 0.3f;
				b->holdT = now;
			}
			if ( r_hzmWaterFxDbg && ( r_hzmWaterFxDbg->integer & 16 ) ) {
				ri.Printf( PRINT_ALL, "^~^~^ HZMBLOOD feed cloud %d amt %.2f at %.0f %.0f (water %.0f) ent %d, wound at %.0f %.0f (%.0f u off)\n", i, b->amt, b->x + 1.4f * age, b->y, wz, ent,
				           x, y, sqrtf( ( b->x + 1.4f * age - x ) * ( b->x + 1.4f * age - x ) + ( b->y - y ) * ( b->y - y ) ) );
			}
			return;
		}
		// how much of this cloud is in the picture: its strength the way the shader fades it (out between 28 and 55 s),
		// and how near the eye it is
		w = live ? MIN( b->amt, 1.4f ) * HZM_BloodFade( b, now ) : -1.0f;
		dx = b->x + 1.4f * age - eye[0];
		dy = b->y - eye[1];
		n = 1.0f / ( 1.0f + ( dx * dx + dy * dy ) / ( 600.0f * 600.0f ) );
		if ( w * n < bestS ) {
			bestS = w * n;
			bestW = w;
			best = i;
		}
	}
	// [2026-12-21] which slot a new wound takes. A dead or nearly faded cloud (under 0.25) always; a cloud still in the
	// picture only when it counts for far less at the eye than the new wound will (a man hit in front of the player
	// bleeds, a cloud far down the beach goes). Otherwise the wound starts no cloud. Taking the weakest one whatever its
	// strength made men hit at the same time steal one slot from each other (session s14: 'new cloud 5' at five places
	// in one second, no blood at the place filmed); refusing every live cloud left the wading men without blood while
	// six clouds far out held the slots (s15: 'no slot' sixteen times in four seconds).
	dx = x - eye[0];
	dy = y - eye[1];
	nNew = 1.0f / ( 1.0f + ( dx * dx + dy * dy ) / ( 600.0f * 600.0f ) );
	// [2026-12-22] 0.35 -> 0.8 of the new wound's own weight (it starts at 0.7). At 0.35 a man hit 200 u in front of
	// the eye lost to every fed cloud nearer than 1400 u: on the landing that is all six, for the first half minute. At
	// 0.8 he takes the cloud that counts least unless all six count for more than he will; men hit together still
	// cannot steal one slot from each other (each would have to count a quarter more than the one before).
	if ( bestW > 0.25f && bestS > 0.8f * 0.7f * nNew ) {
		if ( r_hzmWaterFxDbg && ( r_hzmWaterFxDbg->integer & 16 ) ) {
			ri.Printf( PRINT_ALL, "^~^~^ HZMBLOOD no slot for %.0f %.0f (weakest %.2f, at the eye %.3f against %.3f)\n", x, y, bestW, bestS, 0.8f * 0.7f * nNew );
		}
		return;
	}
	if ( r_hzmWaterFxDbg && ( r_hzmWaterFxDbg->integer & 16 ) ) {
		ri.Printf( PRINT_ALL, "^~^~^ HZMBLOOD new cloud %d at %.0f %.0f (hit z %.0f, water %.0f) ent %d, took strength %.2f\n", best, x, y, z, wz, ent, bestW );
	}
	s_fxBlood[best].x = x;
	s_fxBlood[best].y = y;
	s_fxBlood[best].amt = 0.7f;
	s_fxBlood[best].t0 = now;
	s_fxBlood[best].tf = now;
	s_fxBlood[best].ent = ent;
	s_fxBlood[best].tx = x;
	s_fxBlood[best].ty = y;
	s_fxBlood[best].holdT = now;
}

/*
[omahawater] kind 3 (cgame, a floating body after its bleeding stopped): the cloud that came from this body stays on it.
No blood is added; the body's own cloud is held where the body lies (the drift would carry it 1.4 u/s down the shore
while the body stays). A body holds only its own cloud: with 'the nearest cloud' three bodies at one ramp pulled one
cloud to and fro between them (s15: 35 u, then 108 u, two seconds apart).
*/
static void HZM_WaterBloodAnchor( float x, float y, double now, int ent )
{
	int		i;

	if ( !s_surfMap || !HZM_WaterSurfOn() || ent < 0 ) {
		return;
	}
	for ( i = 0; i < HZM_FX_BLOOD; i++ ) {
		hzmFxBlood_t	*b = &s_fxBlood[i];
		float			age = (float)( now - b->t0 );
		if ( !HZM_BloodLive( b, now ) || b->ent != ent ) {
			continue;
		}
		if ( r_hzmWaterFxDbg && ( r_hzmWaterFxDbg->integer & 16 ) ) {
			float dx = b->x + 1.4f * age - x, dy = b->y - y;
			ri.Printf( PRINT_ALL, "^~^~^ HZMBLOOD hold cloud %d on body %d at %.0f %.0f (it is %.0f u off)\n", i, ent, x, y, sqrtf( dx * dx + dy * dy ) );
		}
		b->tx = x;
		b->ty = y;
		b->holdT = now;
		return;
	}
}

// once a frame: a held cloud glides to where it is held (time constant 1.5 s) and does not drift off it
static void HZM_WaterBloodHoldFrame( double now )
{
	static double	s_last;
	float			dt = (float)( now - s_last ), k;
	int				i;

	s_last = now;
	if ( dt <= 0.0f || dt > 0.25f ) {
		return;
	}
	k = 1.0f - expf( -dt / 1.5f );
	for ( i = 0; i < HZM_FX_BLOOD; i++ ) {
		hzmFxBlood_t	*b = &s_fxBlood[i];
		float			age = (float)( now - b->t0 ), cx;
		if ( !HZM_BloodLive( b, now ) || now - b->holdT > 6.0 ) {
			continue;
		}
		cx = b->x + 1.4f * age;
		cx += ( b->tx - cx ) * k;
		b->y += ( b->ty - b->y ) * k;
		b->x = cx - 1.4f * age;
	}
}

/*
[omahawater, phase 3] how much blood is in the water round a point, 0..1: the same spread, drift and budget as the cloud
hzmwater_fp HzmBloodB draws, red only inside its dense middle.
*/
static float	s_fxBloodEye;                  // at the eye of the frame's scene (HZM_WaterFxFrame)
static int		s_fxBloodEyeFrame = -1000;
static vec3_t	s_fxBloodEyeOrg;

static float HZM_BloodDensityAt( const float *o, double now )
{
	float	sum = 0.0f;
	int		i;

	for ( i = 0; i < HZM_FX_BLOOD; i++ ) {
		const hzmFxBlood_t	*b = &s_fxBlood[i];
		float				age = (float)( now - b->t0 ), r, dx, dy, k;
		if ( !HZM_BloodLive( b, now ) ) {
			continue;
		}
		r = MIN( 17.0f + 11.0f * sqrtf( age ), 72.0f );
		dx = ( o[0] - b->x - 1.4f * age ) / r;
		dy = ( o[1] - b->y ) / r;
		k = HZM_BloodFade( b, now ) * expf( -( dx * dx + dy * dy ) / 0.37f ) * MIN( age * 1.5f, 1.0f );
		sum = MAX( sum, k );
	}
	return Com_Clamp( 0.0f, 1.0f, sum * 1.2f );
}

/*
RB_HZMWaterBloodNear - the blood round the eye for the underwater post pass (tr_postprocess.c, underwater_fp step 6b: a
red-brown haze). The value is the one HZM_WaterFxFrame took at the scene's own eye this frame: read here from
backEnd.refdef, at post-process time, it came out 0 with the eye in the middle of a cloud (session dc21, stills with and
without blood identical to the pixel). 0 when the water pass did not run this frame or the last.
*/
float RB_HZMWaterBloodNear( void )
{
	static int	logMs;
	float		k;

	if ( !s_surfMap || !r_hzmWaterBlood || r_hzmWaterBlood->value <= 0.0f || !HZM_WaterSurfOn() ) {
		return 0.0f;
	}
	k = ( tr.frameCount - s_fxBloodEyeFrame <= 1 ) ? s_fxBloodEye : 0.0f;
	if ( r_hzmWaterFxDbg && ( r_hzmWaterFxDbg->integer & 16 ) ) {
		int ms = ri.Milliseconds();
		if ( ms - logMs > 1000 || ms < logMs ) {
			logMs = ms;
			ri.Printf( PRINT_ALL, "^~^~^ HZMBLOOD eye density %.2f (taken %d frames ago at %.0f %.0f %.0f); at post time refdef says %.2f at %.0f %.0f %.0f, clock %.2f\n",
			           k, tr.frameCount - s_fxBloodEyeFrame, s_fxBloodEyeOrg[0], s_fxBloodEyeOrg[1], s_fxBloodEyeOrg[2],
			           HZM_BloodDensityAt( backEnd.refdef.vieworg, backEnd.refdef.floatTime ),
			           backEnd.refdef.vieworg[0], backEnd.refdef.vieworg[1], backEnd.refdef.vieworg[2], (float)backEnd.refdef.floatTime );
		}
	}
	return k;
}

/*
RB_HZMWaterEyeUnderBeach - the eye is under Omaha's beach water and the pass draws that water from below (r_hzmWaterBelow).
Backend only.
*/
qboolean RB_HZMWaterEyeUnderBeach( void )
{
	float wz;

	if ( !HZM_WaterSurfOn() || !r_hzmWaterBelow || !r_hzmWaterBelow->integer ) {
		return qfalse;
	}
	wz = s_surfSeamZ + ( backEnd.viewParms.or.origin[1] - s_surfSeamY ) * ( s_surfEdgeZ - s_surfSeamZ ) / MAX( s_surfEdgeY - s_surfSeamY, 1.0f );
	return backEnd.viewParms.or.origin[2] < Com_Clamp( s_surfSeamZ, s_surfEdgeZ, wz ) ? qtrue : qfalse;
}

static int HZM_WaterFxCvar( const cvar_t *cv )
{
	if ( !cv || s_fxBlocked || !HZM_WaterOmahaOn() ) {
		return 0;
	}
	if ( tr.hzmOmahaWorld && cv == r_hzmWaterCaustics ) {
		// Omaha: no caustic pass (a full-target pass the tuned frame has no room for) - except while the eye is under the
		// beach water (r_hzmWaterBelow): light patterns on the sand and the obstacles' feet. Backend only.
		float wz = s_surfSeamZ + ( backEnd.viewParms.or.origin[1] - s_surfSeamY ) * ( s_surfEdgeZ - s_surfSeamZ ) / MAX( s_surfEdgeY - s_surfSeamY, 1.0f );
		if ( !HZM_WaterSurfOn() || !r_hzmWaterBelow || !r_hzmWaterBelow->integer
		     || backEnd.viewParms.or.origin[2] >= Com_Clamp( s_surfSeamZ, s_surfEdgeZ, wz ) ) {
			return 0;
		}
		return cv->integer ? 1 : 0;     // AUTO is OFF for caustics everywhere else (HZM_WATERFX_CAUSTICS_AUTO); here AUTO means on
	}
	return cv->integer < 0 ? ( cv == r_hzmWaterCaustics ? HZM_WATERFX_CAUSTICS_AUTO : HZM_WATERFX_AUTO ) : cv->integer;
}

/*
R_HZMWaterBuildMask - the water-proximity mask for the caustic pass: every COLD water triangle rasterised top-down into a
16 u grid (its height kept), then spread 96 u outward carrying the nearest water height, so a quay wall or hull beside
the water knows the waterline it stands in. R = 1 on the water falling to 0 at 96 u, G = height in [zmin, zmin + zrange].
*/
static void R_HZMWaterBuildMask( void )
{
	enum { MAXDIM = 1024, SPREAD = 6 };
	float		lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f }, zmin = 1e9f, zmax = -1e9f, cell = 16.0f;
	int			i, t, gw, gh, x, y, pass, n = 0;
	float		*h, *d;
	byte		*img;

	tr.hzmWaterMaskImage = NULL;
	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		msurface_t *surf = &tr.world->surfaces[i];
		srfBspSurface_t *srf;
		int k;
		if ( !surf->shader || surf->shader->hzmWaterPreset != HZM_WPRESET_COLD || !surf->data
		     || ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) ) {
			continue;
		}
		srf = (srfBspSurface_t *)surf->data;
		for ( k = 0; k < srf->numVerts; k++ ) {
			const float *p = srf->verts[k].xyz;
			lo[0] = MIN( lo[0], p[0] ); lo[1] = MIN( lo[1], p[1] );
			hi[0] = MAX( hi[0], p[0] ); hi[1] = MAX( hi[1], p[1] );
			zmin = MIN( zmin, p[2] ); zmax = MAX( zmax, p[2] );
			n++;
		}
	}
	if ( !n ) {
		return;
	}
	lo[0] -= 128.0f; lo[1] -= 128.0f; hi[0] += 128.0f; hi[1] += 128.0f;
	while ( ( hi[0] - lo[0] ) / cell > MAXDIM || ( hi[1] - lo[1] ) / cell > MAXDIM ) {
		cell *= 2.0f;
	}
	gw = (int)( ( hi[0] - lo[0] ) / cell ) + 1;
	gh = (int)( ( hi[1] - lo[1] ) / cell ) + 1;
	h = ri.Malloc( gw * gh * sizeof( float ) );
	d = ri.Malloc( gw * gh * sizeof( float ) );
	for ( i = 0; i < gw * gh; i++ ) {
		h[i] = -1e9f;
		d[i] = 1e6f;
	}
	for ( i = 0; i < tr.world->numsurfaces; i++ ) {
		msurface_t *surf = &tr.world->surfaces[i];
		srfBspSurface_t *srf;
		if ( !surf->shader || surf->shader->hzmWaterPreset != HZM_WPRESET_COLD || !surf->data
		     || ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) ) {
			continue;
		}
		srf = (srfBspSurface_t *)surf->data;
		for ( t = 0; t + 2 < srf->numIndexes; t += 3 ) {
			const float *a, *b, *c;
			float	x0, x1, y0, y1, den;
			int		ix0, ix1, iy0, iy1;
			if ( srf->indexes[t] >= (glIndex_t)srf->numVerts || srf->indexes[t + 1] >= (glIndex_t)srf->numVerts
			     || srf->indexes[t + 2] >= (glIndex_t)srf->numVerts ) {
				continue;
			}
			a = srf->verts[srf->indexes[t]].xyz;
			b = srf->verts[srf->indexes[t + 1]].xyz;
			c = srf->verts[srf->indexes[t + 2]].xyz;
			den = ( b[1] - c[1] ) * ( a[0] - c[0] ) + ( c[0] - b[0] ) * ( a[1] - c[1] );
			if ( fabsf( den ) < 1e-3f ) {
				continue;     // vertical or degenerate: not a water sheet seen from above
			}
			x0 = MIN( a[0], MIN( b[0], c[0] ) ); x1 = MAX( a[0], MAX( b[0], c[0] ) );
			y0 = MIN( a[1], MIN( b[1], c[1] ) ); y1 = MAX( a[1], MAX( b[1], c[1] ) );
			ix0 = MAX( 0, (int)( ( x0 - lo[0] ) / cell ) ); ix1 = MIN( gw - 1, (int)( ( x1 - lo[0] ) / cell ) );
			iy0 = MAX( 0, (int)( ( y0 - lo[1] ) / cell ) ); iy1 = MIN( gh - 1, (int)( ( y1 - lo[1] ) / cell ) );
			for ( y = iy0; y <= iy1; y++ ) {
				for ( x = ix0; x <= ix1; x++ ) {
					float px = lo[0] + ( x + 0.5f ) * cell, py = lo[1] + ( y + 0.5f ) * cell;
					float l1 = ( ( b[1] - c[1] ) * ( px - c[0] ) + ( c[0] - b[0] ) * ( py - c[1] ) ) / den;
					float l2 = ( ( c[1] - a[1] ) * ( px - c[0] ) + ( a[0] - c[0] ) * ( py - c[1] ) ) / den;
					float l3 = 1.0f - l1 - l2;
					// half a cell of slack: a narrow canal still marks the cells its centre line crosses
					float sl = -0.5f * cell / MAX( 1.0f, MAX( x1 - x0, y1 - y0 ) );
					if ( l1 >= sl && l2 >= sl && l3 >= sl ) {
						float z = l1 * a[2] + l2 * b[2] + l3 * c[2];
						h[y * gw + x] = MAX( h[y * gw + x], z );
						d[y * gw + x] = 0.0f;
					}
				}
			}
		}
	}
	// spread: chamfer passes carrying the nearest water's height with the distance
	for ( pass = 0; pass < 2; pass++ ) {
		int ys = pass ? gh - 1 : 0, ye = pass ? -1 : gh, st = pass ? -1 : 1;
		for ( y = ys; y != ye; y += st ) {
			int xs = pass ? gw - 1 : 0, xe = pass ? -1 : gw;
			for ( x = xs; x != xe; x += st ) {
				static const int off[4][2] = { { -1, 0 }, { 0, -1 }, { -1, -1 }, { 1, -1 } };
				static const float w[4] = { 1.0f, 1.0f, 1.4142f, 1.4142f };
				int o;
				for ( o = 0; o < 4; o++ ) {
					int nx = x + off[o][0] * st, ny = y + off[o][1] * st;
					if ( nx < 0 || ny < 0 || nx >= gw || ny >= gh ) {
						continue;
					}
					if ( d[ny * gw + nx] + w[o] < d[y * gw + x] ) {
						d[y * gw + x] = d[ny * gw + nx] + w[o];
						h[y * gw + x] = h[ny * gw + nx];
					}
				}
			}
		}
	}
	img = ri.Malloc( gw * gh * 4 );
	for ( i = 0; i < gw * gh; i++ ) {
		float r = 1.0f - d[i] * cell / ( SPREAD * 16.0f );
		float g = ( zmax - zmin > 0.5f && h[i] > -1e8f ) ? ( h[i] - zmin ) / ( zmax - zmin ) : 0.0f;
		r = r < 0.0f ? 0.0f : ( r > 1.0f ? 1.0f : r );
		g = g < 0.0f ? 0.0f : ( g > 1.0f ? 1.0f : g );
		img[i * 4 + 0] = (byte)( r * 255.0f + 0.5f );
		img[i * 4 + 1] = (byte)( g * 255.0f + 0.5f );
		img[i * 4 + 2] = 0;
		img[i * 4 + 3] = 255;
	}
	tr.hzmWaterMaskImage = R_CreateImage( "*hzmWaterMask", img, gw, gh, IMGTYPE_COLORALPHA,
	                                      IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE | IMGFLAG_CLAMPTOEDGE, GL_RGBA8 );
	tr.hzmWaterMaskXform[0] = lo[0];
	tr.hzmWaterMaskXform[1] = lo[1];
	tr.hzmWaterMaskXform[2] = 1.0f / ( gw * cell );
	tr.hzmWaterMaskXform[3] = 1.0f / ( gh * cell );
	tr.hzmWaterMaskZ[0] = zmin;
	tr.hzmWaterMaskZ[1] = zmax - zmin;
	ri.Free( img );
	ri.Free( d );
	ri.Free( h );
	ri.Printf( PRINT_DEVELOPER, "^~^~^ HZMWATER fx mask %dx%d cell %.0f z %.1f..%.1f\n", gw, gh, cell, zmin, zmax );
}

// is this refentity's model a boat (cached per model)
static qboolean HZM_FxIsBoat( const trRefEntity_t *ent )
{
	const dtiki_t	*tk = ent->e.tiki;
	int				i;
	qboolean		boat;

	if ( !tk || !tk->name ) {
		return qfalse;
	}
	for ( i = 0; i < s_fxTikiN; i++ ) {
		if ( s_fxTikiCache[i].tiki == tk ) {
			return s_fxTikiCache[i].boat ? qtrue : qfalse;
		}
	}
	{
		char lw[MAX_QPATH];
		Q_strncpyz( lw, tk->name, sizeof( lw ) );
		Q_strlwr( lw );
		boat = ( strstr( lw, "boat" ) || strstr( lw, "higgins" ) || strstr( lw, "lcvp" ) ) ? qtrue : qfalse;
		if ( strstr( lw, "weapon" ) || strstr( lw, "fx/" ) || strstr( lw, "emitter" ) ) {
			boat = qfalse;
		}
	}
	if ( s_fxTikiN < (int)ARRAY_LEN( s_fxTikiCache ) ) {
		s_fxTikiCache[s_fxTikiN].tiki = tk;
		s_fxTikiCache[s_fxTikiN].boat = boat;
		s_fxTikiN++;
	}
	return boat;
}

/*
HZM_WaterFxFrame - once a frame, at the first water batch: the impacts cgame published, the boats in this scene, rain
*/
static void HZM_WaterFxFrame( void )
{
	double	now = backEnd.refdef.floatTime;
	int		i, dbg = r_hzmWaterFxDbg ? r_hzmWaterFxDbg->integer : 0;

	if ( s_fxFrame == tr.frameCount ) {
		return;
	}
	s_fxFrame = tr.frameCount;
	// the coop surf mesh's foam layer gives way to the surf zone (looked up until its model has registered it)
	hzmSurfHideOn = HZM_WaterSurfOn();
	if ( hzmSurfHideOn && !hzmSurfHideShader && ( tr.frameCount & 63 ) == 0 ) {
		shader_t *sh = R_FindShaderByName( "coop_surf_bore" );
		if ( sh && sh != tr.defaultShader ) {
			hzmSurfHideShader = sh;
		}
	}
	hzmSurfHideDbg[0] = ( dbg & 16 ) ? 1 : 0;
	if ( dbg & 16 ) {
		static double s_hideLog;
		if ( now < s_hideLog || now - s_hideLog >= 1.0 ) {
			s_hideLog = now;
			ri.Printf( PRINT_ALL, "^~^~^ HZMWATER surf mesh foam layer: hide %d, shader %s, skipped %d, still drawn %d (last second)\n", hzmSurfHideOn ? 1 : 0,
			           hzmSurfHideShader ? "found" : "not found", hzmSurfHideDbg[1], hzmSurfHideDbg[2] );
			hzmSurfHideDbg[1] = hzmSurfHideDbg[2] = 0;
		}
	}

	// impacts: "id x y z kind;" newest last; a new id is a new hit, timed by this clock from the frame it arrived
	if ( r_hzmWaterHits && r_hzmWaterHits->modificationCount != s_fxHitsMod ) {
		const char	*s = r_hzmWaterHits->string;
		int			maxId = s_fxHitLastId;
		s_fxHitsMod = r_hzmWaterHits->modificationCount;
		while ( s && *s ) {
			int id, kind, hent = -1, nf;
			float x, y, z;
			nf = sscanf( s, "%d %f %f %f %d %d", &id, &x, &y, &z, &kind, &hent );
			if ( nf >= 5 ) {
				if ( nf < 6 ) {
					hent = -1;
				}
				if ( s_fxHitLastId >= 0 && id > s_fxHitLastId && kind == 2 ) {
					HZM_WaterBloodAdd( x, y, z, now, hent );
				} else if ( kind == 3 ) {
					if ( s_fxHitLastId >= 0 && id > s_fxHitLastId ) {
						HZM_WaterBloodAnchor( x, y, now, hent );
					}
				} else if ( s_fxHitLastId >= 0 && id > s_fxHitLastId ) {
					hzmFxHit_t *hh = &s_fxHit[s_fxHitNext++ % HZM_FX_HITS];
					VectorSet( hh->p, x, y, z );
					hh->t0 = now;
					hh->kind = kind ? 1 : 0;
				}
				maxId = MAX( maxId, id );
			}
			s = strchr( s, ';' );
			if ( s ) {
				s++;
			}
		}
		// a reconnect restarts cgame's counter: follow it down instead of ignoring every later hit
		s_fxHitLastId = ( maxId < s_fxHitLastId - 64 ) ? maxId : MAX( maxId, 0 );
	} else if ( s_fxHitLastId < 0 ) {
		s_fxHitLastId = 0;
	}
	if ( ( dbg & 6 ) && now - s_fxDbgHitT > 0.8 ) {
		hzmFxHit_t *hh = &s_fxHit[s_fxHitNext++ % HZM_FX_HITS];
		const float *o = backEnd.viewParms.or.origin, *f = backEnd.viewParms.or.axis[0];
		float fl = sqrtf( f[0] * f[0] + f[1] * f[1] ) + 1e-4f;
		s_fxDbgHitT = now;
		VectorSet( hh->p, o[0] + f[0] / fl * 400.0f, o[1] + f[1] / fl * 400.0f, s_planarZ != 0.0f ? s_planarZ : tr.hzmColdZ );
		hh->t0 = now;
		hh->kind = ( dbg & 4 ) ? 1 : 0;
		if ( hh->kind ) {
			hh->p[2] += 40.0f;
		}
	}
	for ( i = 0; i < HZM_FX_HITS; i++ ) {
		const hzmFxHit_t *hh = &s_fxHit[i];
		float age = (float)( now - hh->t0 ), life = hh->kind ? 5.0f : 2.4f;
		if ( hh->t0 > 0.0 && age >= 0.0f && age < life ) {
			HZM_V4( s_fxHitU[i], hh->p[0], hh->p[1], hh->p[2], age + 16.0f * hh->kind );
		} else {
			HZM_V4( s_fxHitU[i], 0.0f, 0.0f, 0.0f, -1.0f );
		}
	}

	// r_hzmWaterFxDbg 8: a wound in the water 260 u ahead of the eye every 9 s (captures without a firefight);
	// with 64 every 0.6 s (two clouds in one capture: set the bits for less than that); with 32 the cloud is born
	// 18.5 s old (a 25 s cloud in a recording 26 s long)
	if ( ( dbg & 8 ) && s_surfMap && now - s_fxDbgBloodT > ( ( dbg & 64 ) ? 0.6 : 9.0 ) ) {
		const float *o = backEnd.viewParms.or.origin, *f = backEnd.viewParms.or.axis[0];
		float fl = sqrtf( f[0] * f[0] + f[1] * f[1] ) + 1e-4f;
		float by = o[1] + f[1] / fl * 260.0f;
		s_fxDbgBloodT = now;
		HZM_WaterBloodAdd( o[0] + f[0] / fl * 260.0f, by,
		                   ( by <= s_surfSeamY ) ? s_surfSeamZ : s_surfSeamZ + ( s_surfEdgeZ - s_surfSeamZ ) * ( by - s_surfSeamY ) / MAX( s_surfEdgeY - s_surfSeamY, 1.0f ), now, -1 );
		if ( dbg & 32 ) {
			for ( i = 0; i < HZM_FX_BLOOD; i++ ) {
				if ( s_fxBlood[i].amt > 0.0f && s_fxBlood[i].t0 == now && s_fxBlood[i].ent == -1 ) {
					s_fxBlood[i].t0 = now - 18.5;     // its last feed (tf) stays now: a body's last feed is 5 to 9 s before 25 s
				}
			}
		}
	}
	HZM_WaterBloodHoldFrame( now );
	for ( i = 0; i < HZM_FX_BLOOD; i++ ) {
		const hzmFxBlood_t	*b = &s_fxBlood[i];
		float				age = (float)( now - b->t0 );
		if ( HZM_BloodLive( b, now ) ) {
			float fade = HZM_BloodFade( b, now );
			if ( r_hzmWaterBlood && r_hzmWaterBlood->value > 1.5f ) {
				// the strong comparison look keeps its own spread: the age it reads is young again at a feed, as before
				float oa = ( b->tf > b->t0 ) ? MIN( age, 8.0f + (float)( now - b->tf ) ) : age;
				HZM_V4( s_fxBloodU[i], b->x + 1.4f * ( age - oa ), b->y, oa, b->amt * fade );
			} else {
				// w: 0.7 for one wound, 1 for a body that has bled its fill, times the fade
				HZM_V4( s_fxBloodU[i], b->x, b->y, age, ( 0.7f + 0.3f * Com_Clamp( 0.0f, 1.0f, ( b->amt - 0.7f ) / 1.3f ) ) * fade );
			}
		} else {
			HZM_V4( s_fxBloodU[i], 0.0f, 0.0f, 0.0f, 0.0f );
		}
	}
	// the blood round this scene's eye, for the underwater post pass (RB_HZMWaterBloodNear)
	s_fxBloodEye = HZM_BloodDensityAt( backEnd.viewParms.or.origin, now );
	s_fxBloodEyeFrame = tr.frameCount;
	VectorCopy( backEnd.viewParms.or.origin, s_fxBloodEyeOrg );

	// rain on this map now (cgame); the debug bit rains everywhere
	s_fxRain = ( dbg & 1 ) ? 1.0f : ( r_hzmRainNow ? Com_Clamp( 0.0f, 1.0f, r_hzmRainNow->value ) : 0.0f );

	// boats: refentities of a boat model, their velocity from their own motion between frames (scripts move them with
	// flypath / moveto, which never reaches the renderer as a velocity)
	for ( i = 0; i < HZM_FX_BOATS * 2; i++ ) {
		HZM_V4( s_fxBoatU[i], 0.0f, 0.0f, 0.0f, 0.0f );
	}
	{
		int		e, best[HZM_FX_BOATS] = { -1, -1 }, nb = 0;
		float	bestD[HZM_FX_BOATS] = { 1e30f, 1e30f };
		for ( e = 0; e < backEnd.refdef.num_entities; e++ ) {
			const trRefEntity_t	*ent = &backEnd.refdef.entities[e];
			hzmFxBoat_t			*b = NULL;
			int					k, freeK = -1, oldK = 0;
			if ( ent->e.reType != RT_MODEL || ( ent->e.renderfx & ( RF_FIRST_PERSON | RF_DEPTHHACK ) ) || !HZM_FxIsBoat( ent ) ) {
				continue;
			}
			for ( k = 0; k < (int)ARRAY_LEN( s_fxBoat ); k++ ) {
				if ( s_fxBoat[k].tiki == ent->e.tiki && s_fxBoat[k].ent == ent->e.entityNumber ) {
					b = &s_fxBoat[k];
					break;
				}
				if ( freeK < 0 && s_fxBoat[k].frame < tr.frameCount - 30 ) {
					freeK = k;
				}
				if ( s_fxBoat[k].frame < s_fxBoat[oldK].frame ) {
					oldK = k;
				}
			}
			if ( !b ) {
				b = &s_fxBoat[freeK >= 0 ? freeK : oldK];
				Com_Memset( b, 0, sizeof( *b ) );
				b->ent = ent->e.entityNumber;
				b->tiki = ent->e.tiki;
				VectorCopy( ent->e.origin, b->p );
				b->t = now;
				b->beam = ( ent->e.tiki && ent->e.tiki->name && Q_stristr( ent->e.tiki->name, "rowboat" ) ) ? 26.0f : 44.0f;
			} else if ( now - b->t > 0.02 ) {
				float	dt = (float)( now - b->t ), vx, vy, kk;
				vx = ( ent->e.origin[0] - b->p[0] ) / dt;
				vy = ( ent->e.origin[1] - b->p[1] ) / dt;
				if ( dt > 0.5f || vx * vx + vy * vy > 1200.0f * 1200.0f ) {
					vx = vy = 0.0f;     // a teleport or a stale track: start over
				}
				kk = MIN( 1.0f, dt / 0.35f );
				b->v[0] += ( vx - b->v[0] ) * kk;
				b->v[1] += ( vy - b->v[1] ) * kk;
				VectorCopy( ent->e.origin, b->p );
				b->t = now;
			}
			b->frame = tr.frameCount;
			// the two nearest moving ones
			{
				float sp = sqrtf( b->v[0] * b->v[0] + b->v[1] * b->v[1] );
				float dd = Distance( b->p, backEnd.viewParms.or.origin );
				int s;
				if ( sp < 12.0f ) {
					continue;
				}
				for ( s = 0; s < HZM_FX_BOATS; s++ ) {
					if ( dd < bestD[s] ) {
						if ( s + 1 < HZM_FX_BOATS ) {
							bestD[s + 1] = bestD[s];
							best[s + 1] = best[s];
						}
						bestD[s] = dd;
						best[s] = (int)( b - s_fxBoat );
						break;
					}
				}
			}
		}
		for ( nb = 0; nb < HZM_FX_BOATS; nb++ ) {
			const hzmFxBoat_t *b;
			float sp;
			if ( best[nb] < 0 ) {
				continue;
			}
			b = &s_fxBoat[best[nb]];
			sp = sqrtf( b->v[0] * b->v[0] + b->v[1] * b->v[1] );
			{
				static int s_dbgT;
				if ( ri.Milliseconds() - s_dbgT > ( ( dbg & 16 ) ? 1000 : 3000 ) ) {     // which boat makes the wake (QA): developer, or r_hzmWaterFxDbg 16
					s_dbgT = ri.Milliseconds();
					ri.Printf( ( dbg & 16 ) ? PRINT_ALL : PRINT_DEVELOPER, "^~^~^ HZMWATER fx boat ent %d at %.0f %.0f %.0f speed %.0f heading %.2f %.2f\n", b->ent,
					           b->p[0], b->p[1], b->p[2], sp, b->v[0] / sp, b->v[1] / sp );
				}
			}
			HZM_V4( s_fxBoatU[nb * 2], b->p[0], b->p[1], b->p[2], sp );
			HZM_V4( s_fxBoatU[nb * 2 + 1], b->v[0] / sp, b->v[1] / sp, b->beam, 0.0f );
		}
		if ( ( dbg & 8 ) && best[0] < 0 ) {
			// a test boat circling 500 u ahead of the camera at the waterline, 140 u/s
			const float *o = backEnd.viewParms.or.origin, *f = backEnd.viewParms.or.axis[0];
			float fl = sqrtf( f[0] * f[0] + f[1] * f[1] ) + 1e-4f, a = (float)fmod( now * 0.25, 6.2831853 );
			float cx = o[0] + f[0] / fl * 500.0f, cy = o[1] + f[1] / fl * 500.0f;
			HZM_V4( s_fxBoatU[0], cx + cosf( a ) * 160.0f, cy + sinf( a ) * 160.0f, s_planarZ != 0.0f ? s_planarZ : tr.hzmColdZ, 140.0f );
			HZM_V4( s_fxBoatU[1], -sinf( a ), cosf( a ), 26.0f, 0.0f );
		}
	}
}

/*
RB_HZMWaterCaustics - from RB_HZMWaterDepthSnapshot, right after the depth snapshot of a view's first preset water batch and
before the colour snapshot: one full-target pass of hzmcaustic_fp over the opaque scene. Main views only.
*/
static void RB_HZMWaterCaustics( void )
{
	shaderProgram_t	*sp = &tr.hzmCausticShader;
	FBO_t			*fbo = glState.currentFBO;
	vec4_t			v, k0, k1, k2, k3;
	const float		*pm = backEnd.viewParms.projectionMatrix;
	const vec3_t	*ax = (const vec3_t *)backEnd.viewParms.or.axis;
	float			vw, vh, sun;

	if ( r_hzmWaterFxDbg && ( r_hzmWaterFxDbg->integer & 64 ) ) {
		static int s_t;
		if ( ri.Milliseconds() - s_t > 2000 ) {
			s_t = ri.Milliseconds();
			ri.Printf( PRINT_ALL, "^~^~^ HZMWATER fx caustic cvar %d prog %d mask %d depth %d fbo %d vp %d %d %d %d fbo %d %d fade %.2f\n",
			           HZM_WaterFxCvar( r_hzmWaterCaustics ), sp->program ? 1 : 0, tr.hzmWaterMaskImage ? 1 : 0, tr.hdrDepthImage ? 1 : 0,
			           fbo ? 1 : 0, backEnd.viewParms.viewportX, backEnd.viewParms.viewportY, backEnd.viewParms.viewportWidth,
			           backEnd.viewParms.viewportHeight, fbo ? fbo->width : 0, fbo ? fbo->height : 0, HZM_WaterFade() );
		}
	}
	if ( !HZM_WaterFxCvar( r_hzmWaterCaustics ) || !sp->program || ( !tr.hzmWaterMaskImage && !tr.hzmOmahaWorld ) || !tr.hdrDepthImage || !fbo
	     || backEnd.viewParms.viewportX != 0 || backEnd.viewParms.viewportY != 0
	     || backEnd.viewParms.viewportWidth != fbo->width || backEnd.viewParms.viewportHeight != fbo->height
	     || HZM_WaterFade() <= 0.0f ) {
		return;
	}
	vw = (float)MAX( 1, backEnd.viewParms.viewportWidth );
	vh = (float)MAX( 1, backEnd.viewParms.viewportHeight );
	GLSL_BindProgram( sp );
	GLSL_SetUniformVec3( sp, UNIFORM_VIEWORIGIN, backEnd.viewParms.or.origin );
	HZM_V4( k0, ax[0][0], ax[0][1], ax[0][2], 1.0f / pm[0] );
	HZM_V4( k1, -ax[1][0], -ax[1][1], -ax[1][2], 1.0f / pm[5] );
	HZM_V4( k2, ax[2][0], ax[2][1], ax[2][2], 1.0f );
	HZM_V4( k3, pm[10], pm[14], 1.0f / vw, 1.0f / vh );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT0, k0 );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT1, k1 );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT2, k2 );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT3, k3 );
	// strength x the master fade; the sun's share (storm and night take it away), the sheltered share
	GLSL_SetUniformVec4( sp, UNIFORM_HZMWETSUN, tr.hzmWetSun );
	R_HZM_StormWetUniforms( sp );
	sun = tr.hzmWetSun[3];
	{
		const hzmStormState_t *hs = R_HZM_Storm();
		if ( hs->active ) {
			sun *= 1.0f - hs->sunFade;
		}
	}
	HZM_V4( v, ( r_hzmWaterFxDbg && ( r_hzmWaterFxDbg->integer & 64 ) ) ? 1.0f : 0.0f, tr.hzmOmahaWorld ? 1.0f : 0.0f, 1.2f * HZM_WaterFade() * ( ( r_hzmWaterFxDbg && ( r_hzmWaterFxDbg->integer & 32 ) ) ? 4.0f : 1.0f ), (float)fmod( backEnd.refdef.floatTime, HZM_WATER_TIMEWRAP ) );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMFX0, v );
	if ( tr.hzmOmahaWorld ) {
		// the beach: no mask, the water height is the sloped sheet (seam y, seam z, slope, land-edge z)
		HZM_V4( v, s_surfSeamY, s_surfSeamZ, ( s_surfEdgeZ - s_surfSeamZ ) / MAX( s_surfEdgeY - s_surfSeamY, 1.0f ), s_surfEdgeZ );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMFX1, v );
	} else {
		GLSL_SetUniformVec4( sp, UNIFORM_HZMFX1, tr.hzmWaterMaskXform );
	}
	HZM_V4( v, tr.hzmWaterMaskZ[0], tr.hzmWaterMaskZ[1], Com_Clamp( 0.0f, 1.0f, sun ), 0.60f );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMFX2, v );
	if ( tr.hzmRainOccImage ) {
		vec4_t occz = { tr.hzmRainOccZ[0], tr.hzmRainOccZ[1], 0.0f, 0.0f };
		GLSL_SetUniformVec4( sp, UNIFORM_HZMWETOCC, tr.hzmRainOccXform );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMWETOCCZ, occz );
	} else {
		static const vec4_t zero = { 0.0f, 0.0f, 0.0f, 0.0f };
		GLSL_SetUniformVec4( sp, UNIFORM_HZMWETOCC, zero );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMWETOCCZ, zero );
	}
	GL_BindToTMU( tr.hzmWaterMaskImage ? tr.hzmWaterMaskImage : tr.whiteImage, TB_DELUXEMAP );
	GL_BindToTMU( tr.hzmRainOccImage ? tr.hzmRainOccImage : tr.whiteImage, TB_HZMRAINOCC );
	FBO_BlitFromTexture( R_MsaaDepthMinMaxOr( tr.hdrDepthImage ), NULL, NULL, fbo, NULL, sp, NULL,
	                     GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ONE | GLS_DEPTHTEST_DISABLE );
	RB_HZM_RestoreViewport();
}

static void R_HZMWaterBuildPresets( void )
{
	tr.hzmQuayImage = NULL;
	tr.hzmFloeImage = NULL;
	tr.hzmIceImage = NULL;
	tr.hzmWaterMaskImage = NULL;
	tr.hzmColdWorld = qfalse;
	tr.hzmPlanarLive = qfalse;
	if ( !tr.hzmWaterPresetWorld ) {
		return;
	}
	R_HZMWaterBuildFlow();
	R_HZMWaterBuildFloeNoise();
	R_HZMWaterBuildIce();
	R_HZMWaterBuildPlanar();      // finds the COLD waterline (tr.hzmColdWorld) and makes the planar target
	if ( tr.hzmColdWorld && HZM_WaterColdNativeMap( tr.world->baseName ) ) {     // [2026-11-11] the ice plates stay on the maps they were made for
		R_HZMWaterBuildQuay();    // the quay-distance map is only for the floes of the COLD preset
	}
	if ( !s_fxBlocked ) {
		R_HZMWaterBuildMask();    // water extras: where the caustic pass may light walls and beds
	}
}

/*
================
R_HZMWaterBuild - from R_HZMWetBuild (tr_hzm_wet.c), after the occlusion maps; never on an Omaha BSP.
================
*/
void R_HZMWaterBuild( void )
{
	r_hzmWater = ri.Cvar_Get( "r_hzmWater", "-1", 0 );
	r_hzmWaterDbg = ri.Cvar_Get( "r_hzmWaterDbg", "0", 0 );
	r_hzmWaterPreset = ri.Cvar_Get( "r_hzmWaterPreset", "1", 0 );
	r_hzmWaterPlanarRange = ri.Cvar_Get( "r_hzmWaterPlanarRange", "3000", 0 );   // AUTO: water farther than this (xy) does not keep the mirrored view alive
	r_hzmWaterPlanar = ri.Cvar_Get( "r_hzmWaterPlanar", "-1", 0 );    // -1 AUTO (2026-11-12): at Real while water is on screen; 0 Real + You only; 1 always
	r_hzmWaterBody = ri.Cvar_Get( "r_hzmWaterBody", "2.0", 0 );
	r_hzmWaterFloe = ri.Cvar_Get( "r_hzmWaterFloe", "1.0", 0 );
	r_hzmWaterContact = ri.Cvar_Get( "r_hzmWaterContact", "1", 0 );
	r_hzmWaterIce = ri.Cvar_Get( "r_hzmWaterIce", "0.7", 0 );
	r_hzmWaterPlanarDbg = ri.Cvar_Get( "r_hzmWaterPlanarDbg", "0", 0 );
	r_hzmWaterPlanarMaxEye = ri.Cvar_Get( "r_hzmWaterPlanarMaxEye", "1200", 0 );
	r_hzmWaterPlanarEyeMaps = ri.Cvar_Get( "r_hzmWaterPlanarEyeMaps", "t1l1 t1l1_sml", 0 );
	r_hzmWaterLookDbg = ri.Cvar_Get( "r_hzmWaterLookDbg", "0", 0 );
	r_hzmWaterFar = ri.Cvar_Get( "r_hzmWaterFar", "1", 0 );     // the far water plane (RB_HZMWaterFar); 0 = off, live
	r_hzmWaterFarDropMaps = ri.Cvar_Get( "r_hzmWaterFarDropMaps", "t1l1 t1l1_sml", 0 );   // not archived: the default ships
	r_hzmWaterFarDropZ = ri.Cvar_Get( "r_hzmWaterFarDropZ", "600", 0 );
	// water extras (2026-11-13): -1 = AUTO = HZM_WATERFX_AUTO, flags 0 like r_hzmWater (seeded -1 by coop_defaults.cfg)
	r_hzmWaterShore = ri.Cvar_Get( "r_hzmWaterShore", "-1", 0 );
	r_hzmWaterRipples = ri.Cvar_Get( "r_hzmWaterRipples", "-1", 0 );
	r_hzmWaterCaustics = ri.Cvar_Get( "r_hzmWaterCaustics", "-1", 0 );
	r_hzmWaterFxDbg = ri.Cvar_Get( "r_hzmWaterFxDbg", "0", 0 );
	r_hzmWaterHits = ri.Cvar_Get( "r_hzmWaterHits", "", 0 );
	r_hzmRainNow = ri.Cvar_Get( "r_hzmRainNow", "0", 0 );
	r_hzmWaterSurf = ri.Cvar_Get( "r_hzmWaterSurf", "-1", 0 );
	r_hzmWaterOmaha = ri.Cvar_Get( "r_hzmWaterOmaha", "-1", 0 );     // -1 = AUTO = on for m3l1a / m3l1b (omahawater 2026-12-20), 0 = the v1.10.79 water
	r_hzmWaterBlood = ri.Cvar_Get( "r_hzmWaterBlood", "1", 0 );
	r_hzmWaterReflect = ri.Cvar_Get( "r_hzmWaterReflect", "1", 0 );
	r_hzmWaterBelow = ri.Cvar_Get( "r_hzmWaterBelow", "1", 0 );
	r_hzmWaterSurfDbg = ri.Cvar_Get( "r_hzmWaterSurfDbg", "0", 0 );
	r_hzmSwellSrv = ri.Cvar_Get( "r_hzmSwellSrv", "0", 0 );     // not a setting: written by the client game (CG_HzmSwellOn)
	r_hzmWaterSwell = ri.Cvar_Get( "r_hzmWaterSwell", "-1", 0 );
	r_hzmWaterSwellK = ri.Cvar_Get( "r_hzmWaterSwellK", va( "%g", HZM_SWELL_K ), 0 );
	r_hzmHulls = ri.Cvar_Get( "r_hzmHulls", "", 0 );
	R_HZMWaterBeachBuild();
	// for the client game's ride (cg_view.c CG_HzmSwellOn): the sheet of this map, and whether the grid stands
	ri.Cvar_Get( "r_hzmBeachSheet", "", 0 );
	ri.Cvar_Get( "r_hzmSwellGrid", "0", 0 );
	ri.Cvar_Set( "r_hzmBeachSheet", s_surfMap ? va( "%g %g %g %g", s_surfSeamY, s_surfEdgeY, s_surfSeamZ, s_surfEdgeZ ) : "" );
	ri.Cvar_Set( "r_hzmSwellGrid", s_swellVao ? "1" : "0" );
	hzmSurfHideShader = NULL;
	hzmSurfHideOn = qfalse;
	s_fxBlocked = ( !tr.world || HZM_WaterExtrasBlocked( tr.world->baseName ) ) ? qtrue : qfalse;
	s_fxHitLastId = -1;
	s_fxHitsMod = -1;
	s_fxTikiN = 0;
	Com_Memset( s_fxHit, 0, sizeof( s_fxHit ) );
	Com_Memset( s_fxBoat, 0, sizeof( s_fxBoat ) );

	tr.hzmWaterReady = qfalse;
	tr.hzmRippleImage = NULL;
	if ( ( tr.hzmOmahaWorld && !tr.hzmWaterPresetWorld ) || !tr.hzmWaterWorld ) {     // Omaha: water presets only (user 2026-10-25)
		return;
	}
	R_HZMWaterBuildRipple();
	R_HZMWaterBuildLightmapRefs();
	R_HZMWaterBuildPresets();
	tr.hzmWaterReady = ( tr.hzmRippleImage && tr.hzmWaterShader[0].program ) ? qtrue : qfalse;
	ri.Printf( PRINT_DEVELOPER, "^~^~^ HZMWATER %d surfaces, ready %d\n", tr.hzmWaterWorld, tr.hzmWaterReady );
}

/*
================
the live master fade (the r_hzmWet one, its own clock)
================
*/
static float HZM_WaterFade( void )
{
	static float	s_fade, s_last;
	float			t = backEnd.refdef.floatTime, target, dt;
	int				master;

	if ( !r_hzmWater ) {
		return 0.0f;
	}
	master = r_hzmWater->integer < 0 ? HZM_WATER_AUTO : r_hzmWater->integer;
	target = ( master == 1 && tr.hzmWaterReady && ( !tr.hzmOmahaWorld || tr.hzmWaterPresetWorld ) ) ? 1.0f : 0.0f;
	if ( t != s_last ) {
		dt = t - s_last;
		s_last = t;
		if ( dt < 0.0f || dt > 0.25f ) {
			dt = ( dt < 0.0f ) ? 1.5f : 0.25f;     // a map change resets the clock: settle at once
		}
		if ( s_fade < target ) {
			s_fade = MIN( target, s_fade + dt / 1.5f );
		} else if ( s_fade > target ) {
			s_fade = MAX( target, s_fade - dt / 1.5f );
		}
	}
	return tr.hzmWaterReady ? s_fade : 0.0f;
}


/*
the Omaha sea is drawn by brush-model entities (script_object ocean sheets at origin 0 0 0, LANE-A in water_omaha_2026-09-05): the
pass must not skip them, but only when the entity transform is the identity (the vertex shader reads model-space positions as
world positions) and the shader carries a preset
*/
static qboolean HZM_WaterEntityAtOrigin( void )
{
	int i, j;

	if ( !tess.shader || !tess.shader->hzmWaterPreset ) {
		return qfalse;
	}
	for ( i = 0; i < 3; i++ ) {
		if ( fabsf( backEnd.or.origin[i] ) > 0.5f ) {
			return qfalse;
		}
		for ( j = 0; j < 3; j++ ) {
			if ( fabsf( backEnd.or.axis[i][j] - ( i == j ? 1.0f : 0.0f ) ) > 1e-3f ) {
				return qfalse;
			}
		}
	}
	return qtrue;
}


/*
================
R_HZMWaterLazyTag - shaders that never come from a BSP surface (a script_model's skin, e.g. coop_sea_deep) are tagged
at first draw: the same allowlist and preset rule R_HZMWetTagShader / R_HZMWetBuild apply to world surfaces
================
*/
void R_HZMWaterLazyTag( shader_t *sh )
{
	int idx;

	sh->hzmWaterLazy = 1;
	if ( !tr.world ) {
		return;
	}
	idx = HZM_WaterAllowIndex( sh->name );
	if ( idx >= 0 ) {
		sh->hzmWater = idx + 1;
		sh->hzmWaterPreset = HZM_WaterPresetFor( sh->name, tr.world->baseName );
		HZM_WaterBeachTag( sh );     // the coop sea mesh's painted layers give way to the beach too
		ri.Printf( PRINT_ALL, "^~^~^ HZMWATER lazy-tag %s preset %d\n", sh->name, sh->hzmWaterPreset );
	}
}

/*
================
RB_HZMWaterDbg - r_hzmWaterDbg 2: every distinct water-ish shader (and the entity drawing it) once per ~2 s, with the pass decision
================
*/
void RB_HZMWaterDbg( const char *why )
{
	static struct { char key[160]; int t; } seen[48];
	static int next;
	char key[160];
	int i, now = ri.Milliseconds();
	const char *n = tess.shader ? tess.shader->name : "?";

	if ( !r_hzmWaterDbg || !( r_hzmWaterDbg->integer & 2 ) ) {
		return;
	}
	if ( !( tess.shader->hzmWater || strstr( n, "sea" ) || strstr( n, "water" ) || strstr( n, "surf" ) || strstr( n, "wave" ) || strstr( n, "foam" )
	        || strstr( n, "wake" ) || strstr( n, "shore" ) || strstr( n, "ocean" ) || strstr( n, "splash" ) || strstr( n, "runup" ) || strstr( n, "blood" ) ) ) {
		return;
	}
	Com_sprintf( key, sizeof( key ), "%s ent=%d tag=%d pre=%d %s", n, (int)( backEnd.currentEntity == &tr.worldEntity ? -1 : backEnd.currentEntity - backEnd.refdef.entities ),
	             tess.shader->hzmWater, tess.shader->hzmWaterPreset, why );
	for ( i = 0; i < 48; i++ ) {
		if ( !strcmp( seen[i].key, key ) ) {
			if ( now - seen[i].t < 2000 ) {
				return;
			}
			break;
		}
	}
	if ( i == 48 ) {
		i = next++ % 48;
		Q_strncpyz( seen[i].key, key, sizeof( seen[i].key ) );
	}
	seen[i].t = now;
	ri.Printf( PRINT_ALL, "^~^~^ HZMWDBG %s org=%.0f,%.0f,%.0f n=%d\n", key, backEnd.or.origin[0], backEnd.or.origin[1], backEnd.or.origin[2], tess.numIndexes );
}

/*
================
HZM_WaterBatchHeight - bug-12035: the height of the tess's LEVEL water vertex nearest the eye (horizontally) below it,
and whether the level part of the batch reaches within <range> of the eye. Only level triangles count, by their own
geometry: the converted Anchor & Anvil Pen 1 basin also carries two vertical sheets of this water shader (its walls, -282
down to -794, vertex normals wrongly +z) whose bottom corners sit within 0.1u (xy) of surface corners. Returns qfalse
when the batch has no level triangle (no water to mirror).
================
*/
static qboolean	s_preValid, s_preLevel, s_preNear;
static int		s_preTess;
static float	s_preBz;
static const shader_t *s_preShader;

static qboolean HZM_WaterBatchHeight( float *bz, qboolean *nearEye, float range )
{
	float mn[2] = { 1.0e30f, 1.0e30f }, mx[2] = { -1.0e30f, -1.0e30f }, dx, dy, best = 1.0e30f;
	int t, k, v;
	qboolean level = qfalse;

	for ( t = 0; t + 2 < tess.numIndexes; t += 3 ) {
		const float *a = tess.xyz[tess.indexes[t]], *b = tess.xyz[tess.indexes[t + 1]], *c = tess.xyz[tess.indexes[t + 2]];
		vec3_t e1, e2, n;
		VectorSubtract( b, a, e1 );
		VectorSubtract( c, a, e2 );
		CrossProduct( e1, e2, n );
		if ( DotProduct( n, n ) <= 0.0f || n[2] * n[2] < 0.49f * DotProduct( n, n ) ) {
			continue;     // a wall or a degenerate triangle (the water pass's own 0.7 threshold)
		}
		level = qtrue;
		for ( k = 0; k < 3; k++ ) {
			v = tess.indexes[t + k];
			mn[0] = MIN( mn[0], tess.xyz[v][0] ); mx[0] = MAX( mx[0], tess.xyz[v][0] );
			mn[1] = MIN( mn[1], tess.xyz[v][1] ); mx[1] = MAX( mx[1], tess.xyz[v][1] );
			dx = tess.xyz[v][0] - backEnd.viewParms.or.origin[0];
			dy = tess.xyz[v][1] - backEnd.viewParms.or.origin[1];
			if ( dx * dx + dy * dy < best && tess.xyz[v][2] < backEnd.viewParms.or.origin[2] - 8.0f ) {
				best = dx * dx + dy * dy;
				*bz = tess.xyz[v][2];
			}
		}
	}
	if ( level && range > 0.0f ) {
		dx = MAX( 0.0f, MAX( mn[0] - backEnd.viewParms.or.origin[0], backEnd.viewParms.or.origin[0] - mx[0] ) );
		dy = MAX( 0.0f, MAX( mn[1] - backEnd.viewParms.or.origin[1], backEnd.viewParms.or.origin[1] - mx[1] ) );
		*nearEye = ( dx * dx + dy * dy <= range * range ) ? qtrue : qfalse;
	}
	return level;
}

// the mean lift of a shader's wave deforms (sum of their bases): a deformVertexes wave moves a vertex along its normal by
// base + amplitude * f(t), so a level sheet's surface rests, on average, that far above its geometry
static float HZM_WaterDeformLift( const shader_t *sh )
{
	float lift = 0.0f;
	int i;

	for ( i = 0; i < sh->numDeforms; i++ ) {
		if ( sh->deforms[i].deformation == DEFORM_WAVE ) {
			lift += sh->deforms[i].deformationWave.base;
		}
	}
	return lift;
}

/*
================
RB_HZMWaterPreDeform - RB_StageIteratorGeneric, right before RB_DeformTessGeometry: the world water batch's nearest level
height on its REST geometry (bug-12035), for RB_HZMWaterPass's mirrored-plane pick
================
*/
void RB_HZMWaterPreDeform( void )
{
	float bz;
	qboolean nearEye = qtrue;

	s_preValid = qfalse;
	if ( !tess.shader || tess.shader->hzmWaterPreset != HZM_WPRESET_COLD || backEnd.currentEntity != &tr.worldEntity
	     || backEnd.viewParms.targetFbo || !tess.numVertexes || !tess.numIndexes || backEnd.depthFill
	     || ( backEnd.viewParms.flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW | VPF_HZMPLANAR ) ) ) {
		return;
	}
	bz = tess.xyz[0][2];
	s_preLevel = HZM_WaterBatchHeight( &bz, &nearEye, r_hzmWaterPlanarRange ? r_hzmWaterPlanarRange->value : 3000.0f );
	s_preBz = bz;
	s_preNear = nearEye;
	s_preTess = tess.numVertexes + tess.numIndexes * 65536;
	s_preShader = tess.shader;
	s_preValid = qtrue;
}

/*
================
RB_HZMWaterPass - RB_StageIteratorGeneric, after the retail stages and dynamic lights, before the fog pass, for a
tess whose shader is tagged hzmWater. deformGen/deformParams are that iterator's own ComputeDeformValues().
================
*/
void RB_HZMWaterPass( int deformGen, const vec5_t deformParams )
{
	shaderProgram_t	*sp;
	vec4_t			water, occz;
	float			fade;
	image_t			*lm = NULL;
	qboolean		contactOn, coldFx, swellGrid, swellDisp, apron = qfalse;
	vec4_t			swellFx1;

	if ( r_hzmWaterDbg && ( r_hzmWaterDbg->integer & 4 ) ) {
		return;     // instant retail bypass for before/after captures (no 1.5 s fade)
	}
	fade = HZM_WaterFade();
	if ( fade > 0.0f && backEnd.currentEntity != &tr.worldEntity && !HZM_WaterEntityAtOrigin() ) {
		RB_HZMWaterDbg( "entity-transform(now handled by u_ModelMatrix)" );
	}
	if ( r_hzmWaterDbg && ( r_hzmWaterDbg->integer & 2 ) ) {
		// [2026-11-11] the pass decision, spelled out (the 'seen' line alone could not say why nothing drew)
		RB_HZMWaterDbg( va( "pass fade=%.2f master=%d ready=%d omaha=%d presetworld=%d depthFill=%d 2d=%d flags=0x%x portal=%d sky=%d cubefbo=%d anim=%d lm=%d prog=%d",
		                    fade, r_hzmWater ? r_hzmWater->integer : -9, tr.hzmWaterReady, tr.hzmOmahaWorld, tr.hzmWaterPresetWorld,
		                    backEnd.depthFill, backEnd.projection2D, (unsigned)backEnd.viewParms.flags, backEnd.viewParms.isPortal,
		                    backEnd.viewParms.isPortalSky, ( tr.renderCubeFbo && glState.currentFBO == tr.renderCubeFbo ) ? 1 : 0,
		                    ( glState.vertexAnimation || glState.boneAnimation ) ? 1 : 0, r_lightmap->integer,
		                    tr.hzmWaterShader[deformGen != DGEN_NONE ? 1 : 0].program ? 1 : 0 ) );
	}
	if ( fade <= 0.0f
	     || ( backEnd.currentEntity != &tr.worldEntity && !tess.shader->hzmWaterPreset )
	     || backEnd.depthFill
	     || backEnd.projection2D
	     || ( backEnd.viewParms.flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW ) )
	     || backEnd.viewParms.isPortal
	     || backEnd.viewParms.isPortalSky
	     || ( backEnd.viewParms.flags & VPF_HZMPLANAR )
	     || ( tr.hzmOmahaWorld && !tess.shader->hzmWaterPreset )     // Omaha: only the preset water, never the plain layer
	     || ( tr.renderCubeFbo && glState.currentFBO == tr.renderCubeFbo )
	     || glState.vertexAnimation
	     || glState.boneAnimation
	     || r_lightmap->integer
	     || !tess.numIndexes ) {
		return;
	}

	sp = &tr.hzmWaterShader[deformGen != DGEN_NONE ? 1 : 0];
	if ( !sp->program ) {
		return;
	}
	// [omahawater] the swell as real height: this batch is the waterline sheet (the pass draws its own grid for it) or
	// the open-sea mesh (displaced as it comes)
	swellGrid = qfalse;
	swellDisp = qfalse;
	if ( !s_farDraw && tess.shader->hzmBeachHide && HZM_WaterSwellOn() ) {
		if ( backEnd.currentEntity == &tr.worldEntity ) {
			int g;
			for ( g = 0; g < s_swellGrpN && ( tess.shader->hzmBeachHide & HZM_BEACH_NODEFORM ); g++ ) {
				if ( s_swellGrp[g].shader == tess.shader ) {
					swellGrid = swellDisp = qtrue;
					break;
				}
			}
		} else if ( tess.shader->hzmBeachHide & HZM_BEACH_SEAMESH ) {
			swellDisp = qtrue;
			apron = HZM_ApronFits();
		}
	}
	// real water only: the far plane (s_farDraw) is drawn behind everything once any water shows and must not keep the
	// mirrored view alive on its own. Counted in frames: backEnd.refdef.time and the frontend's fd->time are not one clock.
	// [2026-11-12] which water: the batch's own height, not the shader's mean - one water shader can lie at two heights (the
	// converted Sealed Orders sea at -253 and its canal at -284 are both tehao_indoorwater, so the mean matched neither and no
	// water got the mirrored view). The plane mirrored next frame is the seen water nearest below the eye.
	if ( tess.shader->hzmWaterPreset == HZM_WPRESET_COLD && !s_farDraw && !backEnd.viewParms.targetFbo && tess.numVertexes ) {
		float bz = ( backEnd.currentEntity == &tr.worldEntity ) ? tess.xyz[0][2] : tess.shader->hzmWaterZ;
		float d  = backEnd.viewParms.or.origin[2] - bz;
		float range = r_hzmWaterPlanarRange ? r_hzmWaterPlanarRange->value : 3000.0f;
		qboolean nearEye = qtrue;
		// [2026-11-12] DRAWN is not SEEN: a canal 5000u away behind a street of houses is still submitted (and depth-
		// rejected), and on Sealed Orders' square that bought a whole second scene for nothing (+11 ms). Only water whose
		// batch reaches within r_hzmWaterPlanarRange of the eye (horizontal) keeps the mirrored view alive.
		// [2026-11-16, SO bridge: "only the right side of bridge shows the new water ... left side only in ADS"] the batch's
		// height is the height of its vertex nearest the eye (horizontally), not of its first vertex. Surfaces of one shader
		// are merged into one batch, and the Sealed Orders sea (-253, x < -3398) and canal (-284) share tehao_indoorwater:
		// looking west from the bridge the sea's surfaces pass the frustum and lead the batch, so the whole batch - canal
		// included - reported -253, the sea's plane was mirrored and every canal fragment failed the shader's 6u on-plane
		// test (no reflection: the old look). Looking east, or zoomed in (ADS), the sea is culled and the canal leads.
		// Omaha is unaffected: R_HZM_RenderWaterPlanar returns early on tr.hzmOmahaWorld, so this height is never used there.
		// [2026-12-02, Anchor & Anvil "the WHOLE water surface flickers in the sub pen while moving", bug-12035] the height
		// is read from the batch BEFORE its CPU deform (RB_HZMWaterPreDeform) and the deform's mean lift is added. Every
		// deformVertexes wave water is deformed on the CPU (ShaderRequiresCPUDeforms: always for two deforms, and for one
		// whenever floatTime is not a whole float), so tess.xyz here held each vertex's own sine. tehao_indoorwater lifts
		// by two waves (base 10 amp 0.7, spread 5 = a fresh phase every few units): the "nearest vertex" height wobbled
		// -259.9..-262.8 frame to frame and jumped ~2u whenever another vertex became the nearest (every ~290u of walking),
		// and the mirrored camera (2 * plane - eye) jumped twice as far - the reflection of the whole pen shook.
		if ( backEnd.currentEntity == &tr.worldEntity ) {
			qboolean level;
			if ( s_preValid && s_preTess == tess.numVertexes + tess.numIndexes * 65536 && s_preShader == tess.shader ) {
				bz = s_preBz;
				level = s_preLevel;
				nearEye = s_preNear;
			} else {
				level = HZM_WaterBatchHeight( &bz, &nearEye, range );
			}
			if ( !level ) {
				nearEye = qfalse;
			}
		}
		s_preValid = qfalse;
		bz += HZM_WaterDeformLift( tess.shader );
		d = backEnd.viewParms.or.origin[2] - bz;
		if ( nearEye ) {
			if ( glRefConfig.occlusionQuery ) {
				s_wqPending = 1;              // decided by the query around this batch's draw (below)
				s_wqPendZ = bz;
			} else {
				HZM_WaterSeen( bz, d );       // no queries on this GL: drawn and near counts
			}
		}
	}
	// contact foam needs the scene-depth snapshot RB_HZMWaterDepthSnapshot took at the first preset water batch of this view
	// [2026-11-13] the snapshot also serves the water extras' shore edge, so it is the snapshot being valid that turns the depth
	// reads on; the contact foam itself keeps its own switch (u_HzmCold6.w)
	contactOn = ( tess.shader->hzmWaterPreset && tess.shader->hzmWaterPreset != HZM_WPRESET_ICE
	              && tr.hdrDepthImage && hzmWaterSnapValid && !s_farDraw ) ? qtrue : qfalse;
	// every water preset but ice: all non-Omaha water is COLD, Omaha's sea keeps its own presets (2026-11-13)
	coldFx = ( tess.shader->hzmWaterPreset && tess.shader->hzmWaterPreset != HZM_WPRESET_ICE && !s_fxBlocked && HZM_WaterOmahaOn() ) ? qtrue : qfalse;
	if ( coldFx ) {
		HZM_WaterFxFrame();
	}
	GLSL_BindProgram( sp );

	GLSL_SetUniformMat4( sp, UNIFORM_MODELVIEWPROJECTIONMATRIX, glState.modelviewProjection );
	// moving / rotated wave sheets: world position in the vp. [2026-11-11] The WORLD's orientation has no transformMatrix:
	// R_RotateForViewer clears tr.or and fills modelMatrix only (R_RotateForEntity is the one writer, tr_main.c:581), so a
	// world water surface got an all-zero u_ModelMatrix - position 0, normal z 0 - and the shader's first test
	// (var_NormalZ < 0.7) discarded every fragment. Since f8f8ff40 only water drawn by an entity ever showed the pass.
	if ( backEnd.currentEntity == &tr.worldEntity ) {
		static const float identity[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };
		GLSL_SetUniformMat4( sp, UNIFORM_MODELMATRIX, identity );
	} else {
		GLSL_SetUniformMat4( sp, UNIFORM_MODELMATRIX, backEnd.or.transformMatrix );
	}
	GLSL_SetUniformInt( sp, UNIFORM_DEFORMGEN, deformGen );
	if ( deformGen != DGEN_NONE ) {
		GLSL_SetUniformFloat5( sp, UNIFORM_DEFORMPARAMS, deformParams );
		GLSL_SetUniformFloat( sp, UNIFORM_TIME, tess.shaderTime );
	}
	GLSL_SetUniformVec3( sp, UNIFORM_VIEWORIGIN, backEnd.viewParms.or.origin );

	if ( tess.shader->hzmWaterLmRef > 0.0f && !s_farDraw ) {
		lm = HZM_WaterLightmapImage( tess.shader );
	}
	water[0] = fade;
	water[1] = (float)fmod( backEnd.refdef.floatTime, HZM_WATER_TIMEWRAP );
	water[2] = lm ? tess.shader->hzmWaterLmRef : 0.0f;
	water[3] = 1.0f;
	GLSL_SetUniformVec4( sp, UNIFORM_HZMWATER, water );

	// [waterfix 2026-10-05] the SHARP rain-occlusion map; the shader marches the reflected ray through it (the old
	// Gaussian-blurred height copy raised every bank over the water beside it and killed the reflection along canals)
	if ( tr.hzmRainOccImage && HZM_WaterOmahaOn() ) {     // Omaha off: no occlusion map, exactly as v1.10.79
		occz[0] = tr.hzmRainOccZ[0];
		occz[1] = tr.hzmRainOccZ[1];
		GLSL_SetUniformVec4( sp, UNIFORM_HZMWETOCC, tr.hzmRainOccXform );
	} else {
		static const vec4_t open = { 0.0f, 0.0f, 0.0f, 0.0f };
		occz[0] = -1e6f;     // nothing on this map shelters anything: zrange 0 makes the shader skip the march
		occz[1] = 0.0f;
		GLSL_SetUniformVec4( sp, UNIFORM_HZMWETOCC, open );
	}
	occz[2] = occz[3] = 0.0f;
	GLSL_SetUniformVec4( sp, UNIFORM_HZMWETOCCZ, occz );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMWETSKYZ, tr.hzmSkyZenith );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMWETSKYH, tr.hzmSkyHorizon );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMWETSUN, tr.hzmWetSun );
	// HZM coop [2026-09-28] storm darkness (vet F14): the water, like the wet film, loses the sun glint under a storm
	// deck and reflects the darker sky
	R_HZM_StormWetUniforms( sp );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMWETSUNCOL, tr.hzmWetSunCol );

	// the fog colour a SRC_ALPHA/ONE_MINUS_SRC_ALPHA draw would get; the shader applies it premultiplied itself
	RB_SetGlobalFogUniforms( sp, GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA, qfalse );

	// water presets (hzm_waterwet.h): the body / swell / chop / floe parameters of this shader's preset; mode 0 = legacy
	{
		// r_hzmWaterLookDbg N (debug, live): draw COLD water with preset N instead, for side-by-side look comparisons
		int						pi = ( tess.shader->hzmWaterPreset == HZM_WPRESET_COLD && r_hzmWaterLookDbg && r_hzmWaterLookDbg->integer > 0
								       && r_hzmWaterLookDbg->integer < HZM_WPRESET_COUNT ) ? r_hzmWaterLookDbg->integer : tess.shader->hzmWaterPreset;
		const hzmWaterPreset_t	*pr = &hzmWaterPresets[pi > 0 && pi < HZM_WPRESET_COUNT ? pi : 0];
		vec4_t					c0, c1, c2, c4;
		qboolean				on = ( pr->cover > 0.0f && tr.hzmFloeImage && tr.hzmIceImage && r_hzmWaterPreset && r_hzmWaterPreset->integer ) ? qtrue : qfalse;

		// the swell and chop of a small body are scaled down (hzmWaterScale, from the area its shader covers)
		float					sc = ( tess.shader->hzmWaterPreset == HZM_WPRESET_COLD && tess.shader->hzmWaterScale > 0.0f ) ? tess.shader->hzmWaterScale : 1.0f;
		qboolean				beach = ( coldFx && HZM_WaterSurfOn() ) ? qtrue : qfalse;     // [omahawater] the pass alone is the water: full cover, no painted ramp
		HZM_V4( c0, on ? (float)pi : 0.0f, beach ? 1.0f : pr->cover, pr->swell * sc, pr->chop * ( 0.5f + 0.5f * sc ) );
		float					bg = ( tess.shader->hzmWaterPreset != HZM_WPRESET_ICE && r_hzmWaterBody ) ? r_hzmWaterBody->value : 1.0f;
		float					fg = r_hzmWaterFloe ? r_hzmWaterFloe->value : 1.0f;
		HZM_V4( c1, pr->deep[0] * bg, pr->deep[1] * bg, pr->deep[2] * bg, pr->floe * fg * ( tr.hzmQuayImage ? 1.0f : 0.0f ) );
		HZM_V4( c2, pr->shallow[0] * bg, pr->shallow[1] * bg, pr->shallow[2] * bg, ( on && tr.hzmPlanarLive && tr.hzmPlanarImage && !s_farDraw ) ? pr->planar : 0.0f );     // per fragment: only water ON the mirrored plane takes it (u_HzmFar0.zw)     // the mirrored view is for water ON the waterline
		HZM_V4( c4, tr.hzmQuayMax, pr->drift, pr->lmgain * ( r_hzmWaterIce ? r_hzmWaterIce->value : 1.0f ), 0.0f );
		if ( tess.shader->hzmWaterPreset == HZM_WPRESET_COLD ) {
			c4[2] = 1.0f / MAX( 1, backEnd.viewParms.viewportWidth );     // COLD: 1 / main viewport, for the planar lookup
			c4[3] = 1.0f / MAX( 1, backEnd.viewParms.viewportHeight );
		}
		GLSL_SetUniformVec4( sp, UNIFORM_HZMCOLD0, c0 );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMCOLD1, c1 );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMCOLD2, c2 );
		// the beach has no quay map (no floes): the far plane gets the sea's own bounds here and draws outside them only
		GLSL_SetUniformVec4( sp, UNIFORM_HZMCOLD3, beach ? s_seaRect : tr.hzmQuayXform );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMCOLD4, c4 );
		{
			vec4_t c5;
			float rmin, rmax;
			int raxis = HZM_WaterRampFor( tess.shader->name, &rmin, &rmax );
			if ( beach ) {
				raxis = 0;     // the swash front ends the water, not the sheet's painted ramp
			}
			HZM_V4( c5, pr->whitecap, rmin, rmax, (float)raxis );
			GLSL_SetUniformVec4( sp, UNIFORM_HZMCOLD5, c5 );
			{
				vec4_t c6, c7;
				HZM_V4( c6, pr->yaw, HZM_WaterSurfOn() ? 0.0f : pr->shore, pr->flow, ( r_hzmWaterContact && r_hzmWaterContact->integer ) ? pr->contact : 0.0f );     // the surf zone replaces the painted surf bands
				HZM_V4( c7, tr.hzmFlowDir[0], tr.hzmFlowDir[1], 0.0f, 0.0f );
				GLSL_SetUniformVec4( sp, UNIFORM_HZMCOLD6, c6 );
				GLSL_SetUniformVec4( sp, UNIFORM_HZMCOLD7, c7 );
			}
			{
				const float	*pm = backEnd.viewParms.projectionMatrix;
				const vec3_t *ax = (const vec3_t *)backEnd.viewParms.or.axis;
				vec4_t		k0, k1, k2, k3, k4;
				float		vw = (float)MAX( 1, backEnd.viewParms.viewportWidth ), vh = (float)MAX( 1, backEnd.viewParms.viewportHeight );
				HZM_V4( k0, ax[0][0], ax[0][1], ax[0][2], 1.0f / pm[0] );
				HZM_V4( k1, ax[1][0] * -1.0f, ax[1][1] * -1.0f, ax[1][2] * -1.0f, 1.0f / pm[5] );     // axis[1] is LEFT in this engine
				HZM_V4( k2, ax[2][0], ax[2][1], ax[2][2], contactOn ? 1.0f : 0.0f );
				HZM_V4( k3, pm[10], pm[14], 1.0f / vw, 1.0f / vh );
				HZM_V4( k4, 0.5f * vh * pm[5], 34.0f, 0.0f, 0.0f );
				GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT0, k0 );
				GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT1, k1 );
				GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT2, k2 );
				GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT3, k3 );
				GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT4, k4 );
				if ( contactOn ) {
					RB_HZM_BindSceneDepth();
				}
				{
					// water extras: shore (needs this view's colour snapshot), ripples + rain + wakes; zeros switch them off
					vec4_t		fx0;
					int			h;
					float		rmn, rmx;
					// a shoreline sheet (its own alpha ramp onto the sand, the retail surf on it) never gets the shore edge;
					// on Omaha the open sea gets the soft edge but not the foam line - the surf there is the retail surf
					qboolean	shoreOn = ( coldFx && contactOn && hzmWaterColorSnapValid && tr.hzmWaterColorImage && HZM_WaterFxCvar( r_hzmWaterShore )
					                        && !HZM_WaterWritesDepth( tess.shader ) && !HZM_WaterRampFor( tess.shader->name, &rmn, &rmx ) ) ? qtrue : qfalse;
					qboolean	ripOn = ( coldFx && HZM_WaterFxCvar( r_hzmWaterRipples ) ) ? qtrue : qfalse;
					// [omahawater] the beach sees through its own thin water (x = 3), the sheet included; r_hzmWaterShore 0 = opaque
					qboolean	beachSee = ( beach && contactOn && hzmWaterColorSnapValid && tr.hzmWaterColorImage && HZM_WaterFxCvar( r_hzmWaterShore ) ) ? qtrue : qfalse;
					static const vec4_t none = { 0.0f, 0.0f, 0.0f, -1.0f };
					static const vec4_t zero = { 0.0f, 0.0f, 0.0f, 0.0f };
					// z: 1 = the reworked body colour for a non-COLD preset (Omaha's sea, user-approved 2026-11-13)
					if ( beach ) {
						shoreOn = beachSee;
					}
					HZM_V4( fx0, beach ? ( beachSee ? 3.0f : 0.0f ) : shoreOn ? ( tr.hzmOmahaWorld ? 2.0f : 1.0f ) : 0.0f, ripOn ? 1.0f : 0.0f,
					        ( coldFx && tr.hzmOmahaWorld ) ? 1.0f : 0.0f, ripOn ? s_fxRain : 0.0f );
					GLSL_SetUniformVec4( sp, UNIFORM_HZMFX0, fx0 );
					for ( h = 0; h < 8; h++ ) {
						GLSL_SetUniformVec4( sp, UNIFORM_HZMHIT0 + h, ripOn ? s_fxHitU[h] : none );
					}
					for ( h = 0; h < 4; h++ ) {
						GLSL_SetUniformVec4( sp, UNIFORM_HZMBOAT0 + h, ripOn ? s_fxBoatU[h] : zero );
					}
					{
						vec4_t	fx1;
						int		rq = r_hzmWaterReflect ? r_hzmWaterReflect->integer : 0;
						// the player's switch is the menu's Real Reflections row (r_hzmReflect): Off there takes the beach
						// mirror with it. r_hzmWaterReflect stays the mirror's own cvar (0 off, 1 five steps, 2 eight).
						if ( R_HZM_ReflectLevel() < 1 ) {
							rq = 0;
						}
						HZM_V4( fx1, ( beach && beachSee && rq > 0 ) ? ( rq > 1 ? 8.0f : 5.0f ) : 0.0f, ( beach && r_hzmWaterBelow && r_hzmWaterBelow->integer ) ? 1.0f : 0.0f,
						        ( beach && r_hzmWaterSurfDbg ) ? (float)r_hzmWaterSurfDbg->integer : 0.0f,
						        ( beach && HZM_WaterSwellOn() ) ? ( swellDisp ? r_hzmWaterSwellK->value + ( swellGrid ? 0.0f : 100.0f ) : -r_hzmWaterSwellK->value ) : 0.0f );
						GLSL_SetUniformVec4( sp, UNIFORM_HZMFX1, fx1 );
						VectorCopy4( fx1, swellFx1 );
					}
					for ( h = 0; h < HZM_FX_BLOOD; h++ ) {
						GLSL_SetUniformVec4( sp, UNIFORM_HZMBLOOD0 + h, ( beach && r_hzmWaterBlood && r_hzmWaterBlood->value > 0.0f ) ? s_fxBloodU[h] : zero );
					}
					GL_BindToTMU( shoreOn ? tr.hzmWaterColorImage : tr.whiteImage, TB_NORMALMAP );
					{
						vec4_t fx2;
						HZM_V4( fx2, beach ? 1.0f : 0.0f, s_surfEdgeY - 32.0f, 0.030f, r_hzmWaterBlood ? Com_Clamp( 0.0f, 2.0f, r_hzmWaterBlood->value ) : 1.0f );     // y: the still-water edge, 32 u seaward of the sheet's land edge
						GLSL_SetUniformVec4( sp, UNIFORM_HZMFX2, fx2 );
					}
				}
			}
		}
		if ( s_surfMap && s_obsImage && !tr.hzmQuayImage ) {
			HZM_ObsFrame();
			GL_BindToTMU( s_obsImage, TB_HZMQUAY );     // the beach has no quay map: what stands in the surf (read only with the swell on)
		} else {
			GL_BindToTMU( tr.hzmQuayImage ? tr.hzmQuayImage : tr.whiteImage, TB_HZMQUAY );
		}
		GL_BindToTMU( tr.hzmFloeImage ? tr.hzmFloeImage : tr.whiteImage, TB_HZMFLOE );
		GL_BindToTMU( tr.hzmIceImage ? tr.hzmIceImage : tr.whiteImage, TB_HZMICE );
		GL_BindToTMU( ( tr.hzmPlanarLive && tr.hzmPlanarImage ) ? tr.hzmPlanarImage : tr.whiteImage, TB_HZMPLANAR );
	}

	GL_BindToTMU( tr.hzmRainOccImage ? tr.hzmRainOccImage : tr.whiteImage, TB_HZMRAINOCC );
	GL_BindToTMU( tr.hzmRippleImage, TB_HZMWETNOISE );
	GL_BindToTMU( lm ? lm : tr.whiteImage, TB_LIGHTMAP );
	GL_BindToTMU( ( s_farDraw && tr.hzmFarMaskImage ) ? tr.hzmFarMaskImage : tr.whiteImage, TB_HZMFARMASK );

	{
		// [omahawater] the beach surface seen from below writes depth. The under-water fog is a depth pass; without this it
		// fogged each surface pixel by whatever stood BEHIND the surface, so the far murk covered the surface everywhere
		// except in front of a near obstacle - whose shape then showed in the surface's colour (pale shapes in the murk,
		// with the painted underside as shipped and with the pass's own alike).
		unsigned long	st = GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA;

		if ( !s_farDraw && HZM_WaterSurfOn() && r_hzmWaterBelow && r_hzmWaterBelow->integer ) {
			float wz = s_surfSeamZ + ( backEnd.viewParms.or.origin[1] - s_surfSeamY ) * ( s_surfEdgeZ - s_surfSeamZ ) / MAX( s_surfEdgeY - s_surfSeamY, 1.0f );

			if ( backEnd.viewParms.or.origin[2] < Com_Clamp( s_surfSeamZ, s_surfEdgeZ, wz ) ) {
				st |= GLS_DEPTHMASK_TRUE;
			}
		}
		if ( swellDisp ) {
			st |= GLS_DEPTHMASK_TRUE;     // a height field: the near crest hides the trough behind it whatever the draw order
		}
		GL_State( st );
	}
	{
		vec4_t far0;
		// z, w: the height the mirrored view was rendered for, and 1 = test it per fragment (one water shader can lie at two
		// heights in one batch, so the test cannot be made per draw)
		// y on the open-sea mesh: its rows shoreward of this are sunk, the apron is drawn there (1e9 = none)
		HZM_V4( far0, s_farDraw ? 1.0f : 0.0f, s_farDraw ? backEnd.viewParms.zFar : apron ? s_surfSeamY - HZM_APRON_ROWS * HZM_APRON_DY + 10.0f : 1.0e9f, s_planarZ, ( s_farDraw && tr.hzmOmahaWorld ) ? 2.0f : ( backEnd.currentEntity == &tr.worldEntity ) ? 1.0f : 0.0f );     // w 2: Omaha's far sea only beyond the map (never over the beach, the surf or the shoreline ramp)
		GLSL_SetUniformVec4( sp, UNIFORM_HZMFAR0, far0 );
	}
	if ( s_farDraw ) {
		// one quad at the waterline (half a unit under it, so the real water always wins), centred under the camera and as
		// wide as the far plane; world coordinates, normal up
		float	r = backEnd.viewParms.zFar > 1000.0f ? backEnd.viewParms.zFar : 1000.0f;
		float	cx = backEnd.viewParms.or.origin[0], cy = backEnd.viewParms.or.origin[1], z = s_farZ - 0.5f;
		vec3_t	up = { 0.0f, 0.0f, 1.0f };
		int		v;
		static const float corner[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };

		if ( r > 60000.0f ) {
			r = 60000.0f;
		}
		if ( tr.hzmOmahaWorld ) {
			r *= 2.2f;     // Omaha's plane ends at a view depth (a level horizon): toward the frame corners that is further than zFar from the eye
		}
		tess.numVertexes = 0;
		tess.numIndexes = 0;
		tess.firstIndex = 0;
		for ( v = 0; v < 4; v++ ) {
			VectorSet4( tess.xyz[v], cx + corner[v][0] * r, cy + corner[v][1] * r, z, 1.0f );
			R_VaoPackNormal( tess.normal[v], up );
			tess.texCoords[v][0] = tess.texCoords[v][1] = 0.0f;
			tess.lightCoords[v][0] = tess.lightCoords[v][1] = 0.0f;
		}
		tess.numVertexes = 4;
		tess.indexes[0] = 0; tess.indexes[1] = 1; tess.indexes[2] = 2;
		tess.indexes[3] = 0; tess.indexes[4] = 2; tess.indexes[5] = 3;
		tess.numIndexes = 6;
		GL_Cull( CT_TWO_SIDED );
		RB_UpdateTessVao( ATTR_POSITION | ATTR_NORMAL | ATTR_TEXCOORD | ATTR_LIGHTCOORD );
		R_DrawElements( tess.numIndexes, tess.firstIndex );
		return;
	}
	if ( swellGrid && HZM_SwellDrawGrid( tess.shader ) ) {
		s_wqPending = 0;
		return;
	}
	if ( apron && s_apronView != hzmSwellView ) {
		// world coordinates (the mesh hangs on an entity): the same batch with the world's matrices and the plain K
		static const float	identity[16] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1 };
		mat4_t				mvp;
		vec4_t				f;
		vao_t				*old = glState.currentVao;

		s_apronView = hzmSwellView;
		Mat4Multiply( glState.projection, backEnd.viewParms.world.modelMatrix, mvp );
		GLSL_SetUniformMat4( sp, UNIFORM_MODELVIEWPROJECTIONMATRIX, mvp );
		GLSL_SetUniformMat4( sp, UNIFORM_MODELMATRIX, identity );
		VectorCopy4( swellFx1, f );
		f[3] -= 100.0f;
		GLSL_SetUniformVec4( sp, UNIFORM_HZMFX1, f );
		R_BindVao( s_apronVao );
		GL_Cull( CT_TWO_SIDED );
		hzmPerf.glDraws++;
		qglDrawElements( GL_TRIANGLES, s_apronIdx, GL_INDEX_TYPE, BUFFER_OFFSET( 0 ) );
		if ( old ) {
			R_BindVao( old );
		}
		GLSL_SetUniformMat4( sp, UNIFORM_MODELVIEWPROJECTIONMATRIX, glState.modelviewProjection );
		GLSL_SetUniformMat4( sp, UNIFORM_MODELMATRIX, backEnd.or.transformMatrix );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMFX1, swellFx1 );
	}
	if ( s_wqPending && glRefConfig.occlusionQuery ) {
		int slot = tr.frameCount % HZM_WQ_SLOTS;
		s_wqPending = 0;
		if ( !s_wqInit ) {
			int k;
			for ( k = 0; k < HZM_WQ_SLOTS; k++ ) {
				qglGenQueries( HZM_WQ_MAX, s_wq[k] );
			}
			s_wqInit = qtrue;
		}
		if ( s_wqFrame[slot] != tr.frameCount ) {
			HZM_WaterQueryHarvest( slot );
			s_wqFrame[slot] = tr.frameCount;
		}
		if ( s_wqN[slot] < HZM_WQ_MAX ) {
			int q = s_wqN[slot]++;
			s_wqZ[slot][q] = s_wqPendZ;
			qglBeginQuery( glRefConfig.occlusionQueryTarget, s_wq[slot][q] );
			R_DrawElements( tess.numIndexes, tess.firstIndex );
			qglEndQuery( glRefConfig.occlusionQueryTarget );
			return;
		}
	}
	s_wqPending = 0;
	R_DrawElements( tess.numIndexes, tess.firstIndex );
}


/*
================
RB_HZMWaterFar - back end, from RB_RenderDrawSurfList right before a view's first preset water batch (tess is empty).
Draws the far water plane: one sheet at the waterline, as wide as the view reaches, with the map's own water look
(the dominant water shader's pass). hzmwater_fp keeps it to where the map has no geometry at all and fades it before
the far plane. r_hzmWaterFar 0 switches it off.
================
*/
void RB_HZMWaterFar( qboolean depthHacked )
{
	static const vec5_t	noDeform = { 0, 0, 0, 0, 0 };
	trRefEntity_t	*oldEntity = backEnd.currentEntity;
	orientationr_t	oldOr = backEnd.or;
	shader_t		*oldShader = tess.shader;
	mat4_t			oldMv, oldProj;

	hzmWaterFarDone = qtrue;
	if ( !s_farOn || !HZM_WaterOmahaOn() || !s_farShader || !r_hzmWaterFar || !r_hzmWaterFar->integer || backEnd.projection2D
	     || backEnd.viewParms.isPortal || backEnd.viewParms.isPortalSky
	     || ( backEnd.viewParms.flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW | VPF_HZMPLANAR ) )
	     || ( tr.renderCubeFbo && backEnd.viewParms.targetFbo == tr.renderCubeFbo )
	     || backEnd.viewParms.or.origin[2] < s_farZ + 2.0f ) {
		return;
	}
	// [sh_drop 2026-12-07] t1l1: the creek runs off the map edge, so the far plane sheets a lake over the 3D countryside
	// round the island - a moat the parachute fall looks straight down on. On r_hzmWaterFarDropMaps the plane is drawn
	// only from ground height (eye below waterline + r_hzmWaterFarDropZ): everything a player on the ground sees is as before.
	if ( r_hzmWaterFarDropMaps && r_hzmWaterFarDropMaps->string[0] && tr.world
	     && backEnd.viewParms.or.origin[2] > s_farZ + r_hzmWaterFarDropZ->value ) {
		const char *p = r_hzmWaterFarDropMaps->string;
		char        tok[MAX_QPATH];
		int         n;

		while ( *p ) {
			while ( *p == ' ' || *p == ',' ) {
				p++;
			}
			for ( n = 0; *p && *p != ' ' && *p != ',' && n < MAX_QPATH - 1; ) {
				tok[n++] = *p++;
			}
			tok[n] = 0;
			if ( n && ( !strcmp( tok, "*" ) || !Q_stricmp( tok, tr.world->baseName ) ) ) {
				return;
			}
		}
	}
	Mat4Copy( glState.modelview, oldMv );
	// [bug-11468] Sealed Orders dock, user: "still have some visual water glitches towards the end": the far sea drew OVER
	// the crates, the wire and the fence at eye height. This runs from RB_RenderDrawSurfList at the shader change, BEFORE
	// that loop's entity-change block puts the world's depth range and projection back - so when the batch before the
	// first water batch was a RF_DEPTHHACK entity (the view weapon: qglDepthRange 0..0.3, its own projection) the sheet
	// took those, landed in front of every world surface and passed the depth test wherever its mask says sea. The plane
	// is world geometry: world depth range and the view's projection for its draw, the caller's put back after.
	Mat4Copy( glState.projection, oldProj );
	if ( depthHacked ) {
		qglDepthRange( 0, 1 );
	}
	GL_SetProjectionMatrix( backEnd.viewParms.projectionMatrix );
	backEnd.currentEntity = &tr.worldEntity;
	backEnd.or = backEnd.viewParms.world;
	GL_SetModelviewMatrix( backEnd.or.modelMatrix );
	tess.shader = s_farShader;
	tess.numVertexes = 0;
	tess.numIndexes = 6;        // the pass only asks that there is something to draw
	tess.firstIndex = 0;
	s_farDraw = qtrue;
	RB_HZMWaterPass( DGEN_NONE, noDeform );
	s_farDraw = qfalse;
	tess.numVertexes = 0;
	tess.numIndexes = 0;
	tess.firstIndex = 0;
	tess.shader = oldShader;
	backEnd.currentEntity = oldEntity;
	backEnd.or = oldOr;
	if ( depthHacked ) {
		qglDepthRange( 0, 0.3 );       // as tr_backend.c's entity-change block set it
	}
	GL_SetProjectionMatrix( oldProj );
	GL_SetModelviewMatrix( oldMv );
}


/*
================
R_HZM_RenderWaterPlanar - from RE_RenderScene, BEFORE the main R_RenderView, for the world view only. Renders the scene
from the camera mirrored through the COLD waterline into tr.hzmPlanarFbo (oblique clip at the waterline through the
portalPlane path of R_SetupProjection, the water-pass shaders not drawn: R_AddDrawSurf), so the water pass can show the
pen, the quay lamps and the opening in the water. Only when the preset is on, the camera is above the water and the
water pass itself is faded in. mainParms are the main view's fully built parms.
================
*/
void R_HZM_RenderWaterPlanar( viewParms_t *mainParms, const refdef_t *fd )
{
	viewParms_t	pp;
	float		zw;
	int			i, dbg, ds0;

	tr.hzmPlanarLive = qfalse;
	if ( !tr.hzmColdWorld || !tr.hzmPlanarFbo || !tr.hzmPlanarImage || tr.hzmOmahaWorld
	     || !r_hzmWaterPlanar || !r_hzmWaterPreset || !r_hzmWaterPreset->integer ) {
		return;
	}
	// [2026-11-12, flfix2 look: "the canal water has no real reflections"] r_hzmWaterPlanar -1 = AUTO: the water's
	// mirrored view also runs at Real (r_hzmReflect 1), but only while waterline water was drawn in the last 30 frames, so a
	// frame with no water on screen pays nothing. Without it, Real water reflected the two-colour sky only - on every map,
	// most visibly a town canal, where the walls and bridges a real canal mirrors were missing. 0 = only at Real + You
	// (the old default), 1 = always.
	// [2026-12-03] AUTO keeps the "water drawn in the last 30 frames" gate at Real + You too. Real + You is the default
	// now (HZM_REFLECT_AUTO 2), and without the gate every cold-preset map paid a whole second scene every frame with
	// no water on screen; the window panes' own view (tr_hzm_reflect.c) is not affected.
	if ( r_hzmWaterPlanar->integer == 0 ? R_HZM_ReflectLevel() < 2
	     : r_hzmWaterPlanar->integer < 0 ? ( R_HZM_ReflectLevel() < 1 || (unsigned)( tr.frameCount - s_waterSeenFrame ) > 30u )
	     : qfalse ) {
		return;
	}
	if ( R_HZM_ReflectPlanarTaken() ) {
		return;     // HZM real reflections: a window pane has this frame's one planar view (tr_hzm_reflect.c)
	}
	if ( ( fd->rdflags & RDF_NOWORLDMODEL ) || mainParms->isPortal || mainParms->isPortalSky || mainParms->targetFbo
	     || ( mainParms->flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW ) ) || HZM_WaterFade() <= 0.0f ) {
		return;
	}
	zw = tr.hzmColdZ;
	if ( (unsigned)( tr.frameCount - s_waterSeenFrame ) <= 30u && s_waterSeenD < 1.0e29f ) {
		zw = s_waterSeenZ;      // the water the player is looking at, which need not be the map's main waterline
	}
	s_planarZ = zw;
	if ( r_hzmWaterPlanarDbg && ( r_hzmWaterPlanarDbg->integer & 32 ) ) {
		static float s_dbgZ = 1.0e30f;      // debug bit 32: print the mirrored plane each time it changes
		if ( zw != s_dbgZ ) {
			s_dbgZ = zw;
			ri.Printf( PRINT_ALL, "^~^~^ HZMPLANAR plane %.1f eye %.0f %.0f %.0f\n", zw, fd->vieworg[0], fd->vieworg[1], fd->vieworg[2] );
		}
	}
	if ( fd->vieworg[2] < zw + 8.0f ) {
		return;
	}
	// HZM [sh_drop round 3] t1l1: from high in the parachute fall the reflection is a speck, but the pass re-renders
	// the island and the air war to the drop's 20 k farplane (a one-second 49 fps dip as a lake came into view)
	if ( r_hzmWaterPlanarMaxEye && r_hzmWaterPlanarMaxEye->value > 0.0f && fd->vieworg[2] > zw + r_hzmWaterPlanarMaxEye->value
		&& tr.world && r_hzmWaterPlanarEyeMaps && r_hzmWaterPlanarEyeMaps->string[0] ) {
		const char *m = r_hzmWaterPlanarEyeMaps->string;
		size_t      bl = strlen( tr.world->baseName );
		while ( *m ) {
			while ( *m == ' ' || *m == ',' ) { m++; }
			if ( !Q_stricmpn( m, tr.world->baseName, (int)bl ) && ( m[bl] == 0 || m[bl] == ' ' || m[bl] == ',' ) ) {
				return;
			}
			while ( *m && *m != ' ' && *m != ',' ) { m++; }
		}
	}
	dbg = r_hzmWaterPlanarDbg ? r_hzmWaterPlanarDbg->integer : 0;
	// in-engine finding (t5, 2026-10-25): mirrored camera + oblique near-plane clip renders black (the Lengyel clip matrix
	// drops everything for this plane); without it the reflection is correct (the staged boat is mirrored). So the oblique
	// clip is OPT-IN (bit 1); the water-pass shaders are still skipped in the view (R_AddDrawSurf).
	// [2026-11-11] the clip is ON again (bit 1 now switches it OFF): with the plane the right way round the picture is
	// correct and nothing below the waterline shows (m2l2a pens, stills r22 b_planar vs c_planar_clip).
	hzmPlanarNoOblique = ( dbg & 1 ) ? 1 : 0;
	pp = *mainParms;
	pp.viewportX = 0;
	pp.viewportY = 0;
	pp.viewportWidth = tr.hzmPlanarFbo->width;
	pp.viewportHeight = tr.hzmPlanarFbo->height;
	pp.isPortal = qfalse;
	pp.isMirror = ( dbg & 4 ) ? qfalse : qtrue;
	pp.flags = VPF_NOVIEWMODEL | VPF_NOCUBEMAPS | VPF_HZMPLANAR;     // no sun shadow mask: the reflection is a cheap view
	VectorCopy( fd->vieworg, pp.pvsOrigin );                          // visibility from where the player really is
	VectorCopy( fd->vieworg, pp.or.origin );
	pp.or.origin[2] = 2.0f * zw - fd->vieworg[2];
	for ( i = 0; i < 3; i++ ) {
		VectorCopy( fd->viewaxis[i], pp.or.axis[i] );
		if ( !( dbg & 8 ) ) {
			pp.or.axis[i][2] = -pp.or.axis[i][2];
		}
	}
	Com_Memset( &pp.portalPlane, 0, sizeof( pp.portalPlane ) );
	// Q3 portal-plane convention (R_MirrorViewBySurface, R_SetupProjectionZ): the normal points AWAY from the mirrored
	// camera, toward the side that is KEPT. The mirrored camera is below the waterline, so the normal points up: what is
	// above the water (the reflected world) is kept and everything below it is cut. [2026-11-11] It pointed down until
	// now, which cut the whole reflected world - the black picture the oblique clip was switched off for on 2026-10-25.
	// Proven on screen for window panes (tr_hzm_reflect.c) and for this water (m2l2a).
	pp.portalPlane.normal[2] = 1.0f;
	pp.portalPlane.dist = zw;
	pp.targetFbo = tr.hzmPlanarFbo;
	pp.targetFboLayer = 0;
	pp.targetFboCubemapIndex = 0;
	ds0 = tr.refdef.numDrawSurfs;
	R_RenderView( &pp );
	tr.hzmPlanarLive = qtrue;
	{
		static int s_dbgN;
		if ( s_dbgN < 6 && ( dbg || s_dbgN < 2 ) ) {
			s_dbgN++;
			ri.Printf( PRINT_ALL, "^~^~^ HZMPLANAR dbg %d drawsurfs +%d origin %.0f %.0f %.0f zFar %.0f proj %.3f %.3f %.3f %.3f\n", dbg,
			           tr.refdef.numDrawSurfs - ds0, pp.or.origin[0], pp.or.origin[1], pp.or.origin[2], tr.viewParms.zFar,
			           tr.viewParms.projectionMatrix[0], tr.viewParms.projectionMatrix[5], tr.viewParms.projectionMatrix[10], tr.viewParms.projectionMatrix[14] );
		}
	}
}


/*
================
RB_HZMWaterDepthSnapshot - called from RB_RenderDrawSurfList between batches, at the first preset water surface of a view
================
*/
void RB_HZMWaterDepthSnapshot( void )
{
	mat4_t	projection;

	qboolean	fx = ( !s_fxBlocked && tr.hzmColdWorld && HZM_WaterOmahaOn() ) ? qtrue : qfalse;
	qboolean	shore = ( fx && HZM_WaterFxCvar( r_hzmWaterShore ) ) ? qtrue : qfalse;
	qboolean	caus = ( fx && HZM_WaterFxCvar( r_hzmWaterCaustics ) ) ? qtrue : qfalse;
	FBO_t		*fbo;

	// [2026-11-13] the water extras need it too: the shore edge reads the depth and colour under the water, the caustic pass
	// the depth
	if ( !( ( r_hzmWaterContact && r_hzmWaterContact->integer ) || shore || caus ) || !tr.hdrDepthFbo || !tr.hdrDepthImage || backEnd.projection2D
	     || backEnd.viewParms.targetFbo || ( backEnd.viewParms.flags & ( VPF_DEPTHSHADOW | VPF_SHADOWMAP | VPF_PSHADOW ) )
	     || ( backEnd.refdef.rdflags & RDF_NOWORLDMODEL ) ) {
		return;
	}
	Mat4Copy( glState.projection, projection );
	hzmWaterSnapValid = RB_HZM_SceneDepthSnapshot();
	fbo = glState.currentFBO;
	if ( hzmWaterSnapValid && caus ) {
		RB_HZMWaterCaustics();     // onto the opaque scene, before the colour copy so the shore edge shows it too
	}
	if ( hzmWaterSnapValid && shore && tr.hzmWaterColorFbo && fbo && fbo->width == tr.hzmWaterColorFbo->width
	     && fbo->height == tr.hzmWaterColorFbo->height ) {
		FBO_FastBlit( fbo, NULL, tr.hzmWaterColorFbo, NULL, GL_COLOR_BUFFER_BIT, GL_NEAREST );
		FBO_Bind( fbo );
		RB_HZM_RestoreViewport();
		hzmWaterColorSnapValid = qtrue;
	}
	GL_SetProjectionMatrix( projection );
}
