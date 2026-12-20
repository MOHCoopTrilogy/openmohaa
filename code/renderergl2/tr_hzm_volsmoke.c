/*
===========================================================================
HZM gl2 VOLUMETRIC SMOKE (2026-11-23, PROTOTYPE - off by default; docs/proposals/smokefire_2026-11-24/VOLUMETRIC.md)

True 3D smoke for the few biggest sources (burning-wreck columns, barrage banks, big fire plumes). A source is a SPRITE
whose shader carries

	qer_hzmVolSmoke <kind 0 column | 1 bank> <radius> <height> <density> <rise>

(shader_t.hzmVolSmokeKind / hzmVolSmoke[]), emitted by any tik emitter (life, fade and scale come from the tempmodel
system; overlapping particles of one shader at one origin are merged, so a respawned long-life particle cross-fades).
While the pass runs in a view the marker is not drawn, and neither is any sprite whose shader says qer_hzmVolSmokeAlt
(the sprite column the volume replaces). With the pass off, in gl1, and in every view it does not run in (scope lens,
reflections, portals) both draw as plain sprites - the marker's only stage is invisible, the Alt sprites are the old
look - so the sprite fallback is automatic and live.

Per main world view, from RB_SpriteSurfs, between the opaque scene and the sprite list:
  1. the sources of this view's sprite list (backend - the view's own drawSurfs, no frontend global)
  2. trace  glsl/hzmvolsmoke_fp   1/2 (r_hzmVolSmoke 2) or 1/4 (1) res, RGBA16F (premultiplied scattered light, T),
                                  scissored to the screen rectangle of the sources' boxes (and their sun shadows)
  3. composite glsl/hzmvolsmokec_fp  full res onto the HDR scene, blend ONE, SRC_ALPHA, depth-aware 4-tap upsample
Sprites then draw over it as before; post (haze, bloom, tone) sees the smoke.

Contracts copied from tr_hzm_clouds.c: no function statics; every GL object made in R_HZM_VolSmoke_InitGL (R_Init,
after the MSAA decision) and freed in R_HZM_VolSmoke_Shutdown; a missing capability or a failed try-compile turns the
feature off for the session with one ^~^~^ VOLSMOKE reason line, never ri.Error. All cvars flags 0 (never archived).
===========================================================================
*/
#include "tr_local.h"
#include "tr_dsa.h"
#include "tr_fbo.h"

int      GLSL_HZM_BuildVolSmoke( shaderProgram_t *trace, shaderProgram_t *comp, qboolean forceFail );	// tr_glsl.c
void     GLSL_DeleteGPUShader( shaderProgram_t *program );												// tr_glsl.c
FBO_t   *FBO_Create( const char *name, int width, int height );
qboolean R_CheckFBO( const FBO_t *fbo );
qboolean RB_HZM_SceneDepthSnapshot( void );	// tr_backend.c
void     RB_HZM_RestoreViewport( void );		// tr_backend.c
qboolean R_UseForwardGlobalFog( void );			// tr_shade.c

#ifndef GL_RG
#define GL_RG                  0x8227
#endif
#ifndef GL_RG8
#define GL_RG8                 0x822B
#endif
#ifndef GL_RGBA32F_ARB
#define GL_RGBA32F_ARB         0x8814
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL   0x813D
#endif
#ifndef GL_TEXTURE_BASE_LEVEL
#define GL_TEXTURE_BASE_LEVEL  0x813C
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE       0x812F
#endif
#ifndef GL_TIMESTAMP
#define GL_TIMESTAMP           0x8E28
#endif
#ifndef GL_QUERY_RESULT
#define GL_QUERY_RESULT        0x8866
#endif

#define HZM_VOLSMOKE_MAX   8	// sources per view; sizes the table texture's height (1 + MAX rows) - see the check below
#define HZM_VOLSMOKE_TW    16	// table width in RGBA32F texels
#define HZM_VOLSMOKE_NL    4	// dynamic lights handed to the trace
// kinds (shader_t.hzmVolSmokeKind): 1 column, 2 bank, 3 rising bank, 4 fire smoke (a drifting plume). Budgets: banks
// (2, 3: grenades, barrages) and plumes (1, 4: wrecks, fires)
#define HZM_VS_ISBANK( k ) ( ( k ) == 2 || ( k ) == 3 )
#define HZM_VOLSMOKE_KINDMAX 4	// per kind (columns / banks), so smoke grenades never evict a wreck column and back
#define HZM_VOLSMOKE_NOISE 64	// noise edge (voxels), tiling
#define HZM_VOLSMOKE_ROWS  ( 1 + HZM_VOLSMOKE_MAX + 1 )	// globals, sources, the previous camera
typedef char hzm_volsmoke_table_rows[ HZM_VOLSMOKE_ROWS == 10 ? 1 : -1 ];	// glsl/hzmvolsmoke_fp.glsl reads row 9 as the camera

cvar_t *r_hzmVolSmoke;			// 0 off (default), 1 low (1/4 res, 20 steps), 2 high (1/2 res, 40 steps, cast shadow)
cvar_t *r_hzmVolSmokeDebug;		// 1 volume over black, 2 transmittance, 3 + source boxes tinted
cvar_t *r_hzmVolSmokeProbe;		// 1 = ^~^~^ VOLSMOKEGPU p50/p99/max every 5 s (GL timestamps, read 3 frames late)
cvar_t *r_hzmVolSmokeTune;		// look-dev: "sun=1 amb=1 ext=1 fire=1 shadow=1 steps=0 lsteps=0 res=0 jit=0 wind=1 alb=1"
cvar_t *r_hzmVolSmokeForceFail;	// dev: prove the try-compile path (read at R_Init)

typedef struct {
	qboolean		supported;
	char			reason[64];
	int				texW, texH;			// trace target size (scene / 2, the finest preset)
	GLuint			noiseTex;			// 64^3 RG8: r Perlin-Worley billow, g Worley fBm erosion
	GLuint			tableTex;			// HZM_VOLSMOKE_TW x (1 + MAX) RGBA32F, rewritten per view
	image_t			*traceImage[2];
	FBO_t			*traceFbo[2];
	shaderProgram_t	traceShader;
	shaderProgram_t	compShader;
	float			noiseMs;
	int				vramBytes;
	qboolean		ranView;			// the pass ran in the view whose sprite list is being drawn
	int				lastMode;			// for the one-line state log
	int				autoMode;			// what -1 (the default) means on this machine, decided once at R_Init
	int				lastN;
	// GPU timer ring (r_hzmVolSmokeProbe 1), the clouds' recipe
	GLuint			gpuQ[4][2];
	int				gpuQUsed[4];
	int				gpuFrame;
	float			gpuMs[512];
	int				gpuN;
	int				gpuLastReport;
	int				lastFrameMarked;
	int				lastDbgPrint;
	qboolean		capWarned;			// the over-cap warning, once per R_Init
	float			table[HZM_VOLSMOKE_ROWS * HZM_VOLSMOKE_TW * 4];
	// temporal blend: two trace targets, ping-ponged; the previous frame's camera and trace layout
	int				cur;
	int				histFrame;			// tr.frameCount of the last traced main view (-1 = none)
	int				histRes, histTw, histTh;
	vec3_t			histOrg, histAx[3];
	float			histTanX, histTanY;
} hzmVolSmoke_t;

static hzmVolSmoke_t vs;

typedef struct {
	float sun, amb, ext, fire, shadow, wind, alb, wid, cov;
	int steps, lsteps, res, jit, taa, zw;
	float taaW;
} hzmVsTune_t;

/*
==================
cvars
==================
*/
void R_HZM_VolSmoke_Register( void ) {
	// -1 = auto (the default since the user approved the look, 2026-11-24): high on a GPU with >= 8 GB, low below or
	// when the VRAM is unknown, off where unsupported (Intel iGPU, no float FBO / GLSL 1.30 / depth snapshot).
	// 0 off, 1 low, 2 high force it. Flags 0, never archived (TRAPS T7): the code default is what players get.
	r_hzmVolSmoke          = ri.Cvar_Get( "r_hzmVolSmoke",          "-1", 0 );
	r_hzmVolSmokeDebug     = ri.Cvar_Get( "r_hzmVolSmokeDebug",     "0", 0 );
	r_hzmVolSmokeProbe     = ri.Cvar_Get( "r_hzmVolSmokeProbe",     "0", 0 );
	r_hzmVolSmokeTune      = ri.Cvar_Get( "r_hzmVolSmokeTune",      "",  0 );
	r_hzmVolSmokeForceFail = ri.Cvar_Get( "r_hzmVolSmokeForceFail", "0", 0 );
}

static void R_HZM_VsReason( const char *why ) {
	if ( !vs.reason[0] ) {
		Q_strncpyz( vs.reason, why, sizeof( vs.reason ) );
	}
	vs.supported = qfalse;
}

/*
==================
noise: tiling gradient noise and Worley F1 on a 64^3 lattice, both rank-normalised (uniform 0..1), so a coverage
threshold c keeps 1 - c of the volume - the shader's shape remap relies on that
==================
*/
static unsigned int R_HZM_VsHash( unsigned int x ) {
	x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
	return x;
}

static float R_HZM_VsHashF( int x, int y, int z, int salt ) {
	return ( R_HZM_VsHash( (unsigned)x * 73856093U ^ (unsigned)y * 19349663U ^ (unsigned)z * 83492791U ^ (unsigned)salt * 2654435761U ) & 0xffffff ) / 16777216.0f;
}

static float R_HZM_VsFade( float t ) { return t * t * t * ( t * ( t * 6.0f - 15.0f ) + 10.0f ); }

static float R_HZM_VsGrad( int ix, int iy, int iz, int period, float fx, float fy, float fz ) {
	int x = ( ( ix % period ) + period ) % period, y = ( ( iy % period ) + period ) % period, z = ( ( iz % period ) + period ) % period;
	float a = R_HZM_VsHashF( x, y, z, period ) * 6.2831853f;
	float b = R_HZM_VsHashF( x, y, z, period + 101 ) * 2.0f - 1.0f;
	float r = (float)sqrt( 1.0f - b * b );
	return fx * r * (float)cos( a ) + fy * r * (float)sin( a ) + fz * b;
}

// gradient noise, period cells over the unit cube, p in [0,1)
static float R_HZM_VsPerlin( float px, float py, float pz, int period ) {
	float x = px * period, y = py * period, z = pz * period;
	int ix = (int)floor( x ), iy = (int)floor( y ), iz = (int)floor( z );
	float fx = x - ix, fy = y - iy, fz = z - iz;
	float u = R_HZM_VsFade( fx ), v = R_HZM_VsFade( fy ), w = R_HZM_VsFade( fz );
	float c[8];
	int i;

	for ( i = 0; i < 8; i++ ) {
		int dx = i & 1, dy = ( i >> 1 ) & 1, dz = ( i >> 2 ) & 1;
		c[i] = R_HZM_VsGrad( ix + dx, iy + dy, iz + dz, period, fx - dx, fy - dy, fz - dz );
	}
	{
		float x00 = c[0] + ( c[1] - c[0] ) * u, x10 = c[2] + ( c[3] - c[2] ) * u;
		float x01 = c[4] + ( c[5] - c[4] ) * u, x11 = c[6] + ( c[7] - c[6] ) * u;
		float y0 = x00 + ( x10 - x00 ) * v, y1 = x01 + ( x11 - x01 ) * v;
		return y0 + ( y1 - y0 ) * w;
	}
}

// Worley F1 (one feature point per cell), period cells over the unit cube, 0 at a point .. ~1 between points
static float R_HZM_VsWorley( float px, float py, float pz, int period ) {
	float x = px * period, y = py * period, z = pz * period;
	int ix = (int)floor( x ), iy = (int)floor( y ), iz = (int)floor( z );
	float best = 9.0f;
	int dx, dy, dz;

	for ( dz = -1; dz <= 1; dz++ ) {
		for ( dy = -1; dy <= 1; dy++ ) {
			for ( dx = -1; dx <= 1; dx++ ) {
				int cx = ix + dx, cy = iy + dy, cz = iz + dz;
				int wx = ( ( cx % period ) + period ) % period, wy = ( ( cy % period ) + period ) % period, wz = ( ( cz % period ) + period ) % period;
				float fx = cx + R_HZM_VsHashF( wx, wy, wz, 7 + period ) - x;
				float fy = cy + R_HZM_VsHashF( wx, wy, wz, 13 + period ) - y;
				float fz = cz + R_HZM_VsHashF( wx, wy, wz, 29 + period ) - z;
				float d = fx * fx + fy * fy + fz * fz;
				if ( d < best ) {
					best = d;
				}
			}
		}
	}
	best = (float)sqrt( best );
	return best > 1.0f ? 1.0f : best;
}

typedef struct { float v; int i; } hzmVsRank_t;

static int R_HZM_VsCmpRank( const void *a, const void *b ) {
	float x = ( (const hzmVsRank_t *)a )->v, y = ( (const hzmVsRank_t *)b )->v;
	return x < y ? -1 : ( x > y ? 1 : 0 );
}

static void R_HZM_VsRankNormalise( float *f, int n, hzmVsRank_t *tmp ) {
	int i;

	for ( i = 0; i < n; i++ ) {
		tmp[i].v = f[i];
		tmp[i].i = i;
	}
	qsort( tmp, n, sizeof( hzmVsRank_t ), R_HZM_VsCmpRank );
	for ( i = 0; i < n; i++ ) {
		f[tmp[i].i] = ( i + 0.5f ) / n;
	}
}

// The generated field (rank-normalised r, g) survives R_Shutdown / R_Init for as long as this DLL stays loaded: R_Init
// runs at every map load, and regenerating it cost ~270 ms of load time each time. File scope, plain malloc (the
// renderer zone / hunk are cleared between maps); a vid_restart reloads the DLL and generates it once more.
static float *s_vsNoiseCache;

static qboolean R_HZM_VsMakeNoise( void ) {
	const int N = HZM_VOLSMOKE_NOISE, n3 = N * N * N;
	float *r = (float *)ri.Malloc( sizeof( float ) * n3 );
	float *g = (float *)ri.Malloc( sizeof( float ) * n3 );
	hzmVsRank_t *tmp = (hzmVsRank_t *)ri.Malloc( sizeof( hzmVsRank_t ) * n3 );
	byte *up = (byte *)ri.Malloc( n3 * 2 );
	GLint prev = 0;
	int x, y, z, i, n, level;

	if ( !r || !g || !tmp || !up ) {
		if ( r ) ri.Free( r );
		if ( g ) ri.Free( g );
		if ( tmp ) ri.Free( tmp );
		if ( up ) ri.Free( up );
		return qfalse;
	}
	if ( s_vsNoiseCache ) {
		memcpy( r, s_vsNoiseCache, sizeof( float ) * n3 );
		memcpy( g, s_vsNoiseCache + n3, sizeof( float ) * n3 );
	} else {
	for ( z = 0; z < N; z++ ) {
		for ( y = 0; y < N; y++ ) {
			for ( x = 0; x < N; x++ ) {
				float px = ( x + 0.5f ) / N, py = ( y + 0.5f ) / N, pz = ( z + 0.5f ) / N;
				float w4 = 1.0f - R_HZM_VsWorley( px, py, pz, 4 );
				float w8 = 1.0f - R_HZM_VsWorley( px, py, pz, 8 );
				float w16 = 1.0f - R_HZM_VsWorley( px, py, pz, 16 );
				float w32 = 1.0f - R_HZM_VsWorley( px, py, pz, 32 );
				float pn = R_HZM_VsPerlin( px, py, pz, 4 ) + 0.5f * R_HZM_VsPerlin( px, py, pz, 8 ) + 0.25f * R_HZM_VsPerlin( px, py, pz, 16 );
				float wb = 0.625f * w4 + 0.25f * w8 + 0.125f * w16;
				i = ( z * N + y ) * N + x;
				// billow: Perlin dilated by the inverted-Worley cells (round cauliflower lobes, not Perlin's ridges)
				r[i] = ( 0.5f + 0.5f * pn ) * 0.45f + wb * 0.75f;
				g[i] = 0.625f * w8 + 0.25f * w16 + 0.125f * w32;
			}
		}
	}
	R_HZM_VsRankNormalise( r, n3, tmp );
	R_HZM_VsRankNormalise( g, n3, tmp );
	s_vsNoiseCache = (float *)malloc( sizeof( float ) * n3 * 2 );
	if ( s_vsNoiseCache ) {
		memcpy( s_vsNoiseCache, r, sizeof( float ) * n3 );
		memcpy( s_vsNoiseCache + n3, g, sizeof( float ) * n3 );
	}
	}

	qglGenTextures( 1, &vs.noiseTex );
	qglGetIntegerv( GL_TEXTURE_BINDING_3D, &prev );
	qglBindTexture( GL_TEXTURE_3D, vs.noiseTex );
	qglHzmPixelStorei( GL_UNPACK_ALIGNMENT, 1 );
	for ( n = N, level = 0;; level++ ) {
		for ( i = 0; i < n * n * n; i++ ) {
			float a = r[i] * 255.0f + 0.5f, b = g[i] * 255.0f + 0.5f;
			up[i * 2 + 0] = (byte)( a < 0.0f ? 0 : ( a > 255.0f ? 255 : a ) );
			up[i * 2 + 1] = (byte)( b < 0.0f ? 0 : ( b > 255.0f ? 255 : b ) );
		}
		qglTexImage3D( GL_TEXTURE_3D, level, GL_RG8, n, n, n, 0, GL_RG, GL_UNSIGNED_BYTE, up );
		vs.vramBytes += n * n * n * 2;
		if ( n == 1 ) {
			break;
		}
		// box mip in place (the next level is packed at the front of the same arrays)
		{
			int h = n / 2;
			for ( z = 0; z < h; z++ ) {
				for ( y = 0; y < h; y++ ) {
					for ( x = 0; x < h; x++ ) {
						float sr = 0.0f, sg = 0.0f;
						int k;
						for ( k = 0; k < 8; k++ ) {
							int j = ( ( z * 2 + ( ( k >> 2 ) & 1 ) ) * n + ( y * 2 + ( ( k >> 1 ) & 1 ) ) ) * n + x * 2 + ( k & 1 );
							sr += r[j];
							sg += g[j];
						}
						r[( z * h + y ) * h + x] = sr * 0.125f;
						g[( z * h + y ) * h + x] = sg * 0.125f;
					}
				}
			}
			n = h;
		}
	}
	qglTexParameteri( GL_TEXTURE_3D, GL_TEXTURE_BASE_LEVEL, 0 );
	qglTexParameteri( GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, level );
	qglTexParameteri( GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR );
	qglTexParameteri( GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	qglTexParameteri( GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_REPEAT );
	qglTexParameteri( GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_REPEAT );
	qglTexParameteri( GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT );
	qglBindTexture( GL_TEXTURE_3D, (GLuint)prev );
	qglHzmPixelStorei( GL_UNPACK_ALIGNMENT, 4 );
	ri.Free( up );
	ri.Free( tmp );
	ri.Free( g );
	ri.Free( r );
	return qtrue;
}

static void R_HZM_VsMakeTable( void ) {
	GLint prev = 0;

	qglGenTextures( 1, &vs.tableTex );
	qglGetIntegerv( GL_TEXTURE_BINDING_2D, &prev );
	qglBindTexture( GL_TEXTURE_2D, vs.tableTex );
	qglHzmPixelStorei( GL_UNPACK_ALIGNMENT, 4 );
	qglTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA32F_ARB, HZM_VOLSMOKE_TW, HZM_VOLSMOKE_ROWS, 0, GL_RGBA, GL_FLOAT, vs.table );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0 );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0 );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	qglBindTexture( GL_TEXTURE_2D, (GLuint)prev );
	vs.vramBytes += (int)sizeof( vs.table );
}

/*
==================
R_HZM_VolSmoke_InitGL - R_Init, after R_Msaa_AfterGLSL (an MSAA re-init in place has already happened)
==================
*/
void R_HZM_VolSmoke_InitGL( void ) {
	int t0;

	memset( &vs, 0, sizeof( vs ) );
	vs.supported = qtrue;
	vs.lastMode = -1;

	if ( qglesMajorVersion >= 1 ) {
		R_HZM_VsReason( "gles" );
	} else if ( !( glRefConfig.glslMajorVersion > 1 || ( glRefConfig.glslMajorVersion == 1 && glRefConfig.glslMinorVersion >= 30 ) ) ) {
		R_HZM_VsReason( "glsl<130" );
	} else if ( !qglTexImage3D || !qglHzmPixelStorei ) {
		R_HZM_VsReason( "no-tex3d" );
	} else if ( !glRefConfig.framebufferObject || !glRefConfig.textureFloat ) {
		R_HZM_VsReason( "no-float-fbo" );
	} else if ( !tr.hdrDepthFbo || !tr.hdrDepthImage ) {
		R_HZM_VsReason( "no-depth-snapshot" );	// r_softParticles / SSAO / DoF all off at launch
	} else if ( glRefConfig.intelGraphics ) {
		R_HZM_VsReason( "intel-igpu" );
	}

	if ( vs.supported && !GLSL_HZM_BuildVolSmoke( &vs.traceShader, &vs.compShader,
			(qboolean)( r_hzmVolSmokeForceFail && r_hzmVolSmokeForceFail->integer ) ) ) {
		R_HZM_VsReason( "compile-failed" );
	}
	if ( vs.supported ) {
		t0 = ri.Milliseconds();
		if ( !R_HZM_VsMakeNoise() ) {
			R_HZM_VsReason( "no-memory" );
		}
		vs.noiseMs = (float)( ri.Milliseconds() - t0 );
	}
	if ( vs.supported ) {
		R_HZM_VsMakeTable();
		vs.texW = ( glConfig.vidWidth + 1 ) / 2;
		vs.texH = ( glConfig.vidHeight + 1 ) / 2;
		if ( tr.sceneWidth > 0 && tr.sceneHeight > 0 ) {
			vs.texW = ( tr.sceneWidth + 1 ) / 2;
			vs.texH = ( tr.sceneHeight + 1 ) / 2;
		}
		int k;
		for ( k = 0; k < 2; k++ ) {
			// RGBA32F: rgb the scattered light, a = (depth bucket where the smoke turns opaque) + T (see the trace)
			vs.traceImage[k] = R_CreateImage( k ? "*volsmokeTrace1" : "*volsmokeTrace0", NULL, vs.texW, vs.texH,
				IMGTYPE_COLORALPHA, IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, GL_RGBA32F_ARB );
			vs.vramBytes += vs.texW * vs.texH * 16;
			vs.traceFbo[k] = FBO_Create( k ? "_volsmokeTrace1" : "_volsmokeTrace0", vs.texW, vs.texH );
			FBO_AttachImage( vs.traceFbo[k], vs.traceImage[k], GL_COLOR_ATTACHMENT0_EXT, 0 );
			if ( !R_CheckFBO( vs.traceFbo[k] ) ) {
				R_HZM_VsReason( "fbo-incomplete" );
			}
		}
		vs.histFrame = -1;
		FBO_Bind( NULL );
	}
	if ( vs.supported && qglHzmQueryCounter && qglHzmGetQueryObjectui64v && qglGenQueries ) {
		qglGenQueries( 8, &vs.gpuQ[0][0] );
	}
	if ( qglGetError() != GL_NO_ERROR ) {
		R_HZM_VsReason( "gl-error-at-init" );
	}
	{
		int vram = ri.Cvar_VariableIntegerValue( "r_gpuVramMB" );
		vs.autoMode = !vs.supported ? 0 : ( vram >= 8192 ? 2 : 1 );
	}
	ri.Printf( PRINT_ALL, "^~^~^ VOLSMOKEBUILD supported=%d reason=%s target=%dx%d noise_ms=%.0f vram_kb=%d max=%d auto=%d\n",
		vs.supported ? 1 : 0, vs.supported ? "-" : vs.reason, vs.texW, vs.texH, vs.noiseMs, vs.vramBytes / 1024,
		HZM_VOLSMOKE_MAX, vs.autoMode );
}

void R_HZM_VolSmoke_Shutdown( void ) {
	if ( vs.noiseTex ) qglDeleteTextures( 1, &vs.noiseTex );
	if ( vs.tableTex ) qglDeleteTextures( 1, &vs.tableTex );
	if ( vs.gpuQ[0][0] && qglDeleteQueries ) qglDeleteQueries( 8, &vs.gpuQ[0][0] );
	if ( vs.traceShader.program ) GLSL_DeleteGPUShader( &vs.traceShader );
	if ( vs.compShader.program ) GLSL_DeleteGPUShader( &vs.compShader );
	// the target and its FBO belong to the image / FBO lists (R_DeleteTextures / FBO_Shutdown free them)
	memset( &vs, 0, sizeof( vs ) );
}

/*
==================
tune string (r_hzmVolSmokeTune, read per frame)
==================
*/
static void R_HZM_VsTune( hzmVsTune_t *t ) {
	char buf[256], *p, *eq;

	t->sun = t->amb = t->ext = t->fire = t->shadow = t->wind = t->alb = t->wid = 1.0f;
	t->cov = 2.2f;
	t->steps = t->lsteps = t->res = t->jit = 0;
	t->taa = 1;
	t->zw = 1;
	t->taaW = 0.25f;
	if ( !r_hzmVolSmokeTune || !r_hzmVolSmokeTune->string[0] ) {
		return;
	}
	Q_strncpyz( buf, r_hzmVolSmokeTune->string, sizeof( buf ) );
	for ( p = strtok( buf, " " ); p; p = strtok( NULL, " " ) ) {
		float v;
		if ( !( eq = strchr( p, '=' ) ) ) {
			continue;
		}
		*eq = 0;
		v = (float)atof( eq + 1 );
		if ( !Q_stricmp( p, "sun" ) ) t->sun = v;
		else if ( !Q_stricmp( p, "amb" ) ) t->amb = v;
		else if ( !Q_stricmp( p, "ext" ) ) t->ext = v;
		else if ( !Q_stricmp( p, "fire" ) ) t->fire = v;
		else if ( !Q_stricmp( p, "shadow" ) ) t->shadow = v;
		else if ( !Q_stricmp( p, "wind" ) ) t->wind = v;
		else if ( !Q_stricmp( p, "alb" ) ) t->alb = v;
		else if ( !Q_stricmp( p, "wid" ) ) t->wid = v;
		else if ( !Q_stricmp( p, "cov" ) ) t->cov = v;
		else if ( !Q_stricmp( p, "steps" ) ) t->steps = (int)v;
		else if ( !Q_stricmp( p, "lsteps" ) ) t->lsteps = (int)v;
		else if ( !Q_stricmp( p, "res" ) ) t->res = (int)v;
		else if ( !Q_stricmp( p, "jit" ) ) t->jit = (int)v;
		else if ( !Q_stricmp( p, "taa" ) ) t->taa = (int)v;
		else if ( !Q_stricmp( p, "zw" ) ) t->zw = (int)v;
		else if ( !Q_stricmp( p, "taaw" ) ) t->taaW = v;
	}
}

/*
==================
GPU timer (r_hzmVolSmokeProbe 1): marks 0/1 around trace + composite, a ring of 4 frames read back 3 frames late
==================
*/
static void RB_HZM_VsGpuMark( int k ) {
	int slot = vs.gpuFrame & 3;

	if ( !r_hzmVolSmokeProbe || !r_hzmVolSmokeProbe->integer || !vs.gpuQ[0][0] || !qglHzmQueryCounter ) {
		return;
	}
	qglHzmQueryCounter( vs.gpuQ[slot][k], GL_TIMESTAMP );
	vs.gpuQUsed[slot] |= 1 << k;
}

static int RB_HZM_VsCmpF( const void *a, const void *b ) {
	float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : ( x > y ? 1 : 0 );
}

static void RB_HZM_VsGpuFrame( int nSrc ) {
	unsigned long long t[2] = { 0, 0 };
	int slot, now;

	if ( !vs.gpuQ[0][0] || !qglHzmGetQueryObjectui64v || !r_hzmVolSmokeProbe || !r_hzmVolSmokeProbe->integer ) {
		return;
	}
	vs.gpuFrame++;
	slot = vs.gpuFrame & 3;
	if ( ( vs.gpuQUsed[slot] & 3 ) == 3 ) {
		qglHzmGetQueryObjectui64v( vs.gpuQ[slot][0], GL_QUERY_RESULT, &t[0] );
		qglHzmGetQueryObjectui64v( vs.gpuQ[slot][1], GL_QUERY_RESULT, &t[1] );
		if ( vs.gpuN < (int)ARRAY_LEN( vs.gpuMs ) ) {
			vs.gpuMs[vs.gpuN++] = (float)( (double)( t[1] - t[0] ) / 1.0e6 );
		}
	}
	vs.gpuQUsed[slot] = 0;
	now = ri.Milliseconds();
	if ( vs.gpuN > 0 && now - vs.gpuLastReport >= 5000 ) {
		float s[512];
		int n = vs.gpuN;
		memcpy( s, vs.gpuMs, sizeof( float ) * n );
		qsort( s, n, sizeof( float ), RB_HZM_VsCmpF );
		ri.Printf( PRINT_ALL, "^~^~^ VOLSMOKEGPU mode=%d n=%d p50=%.3f p99=%.3f max=%.3f src=%d scene=%dx%d\n",
			r_hzmVolSmoke->integer, n, s[n / 2], s[( n * 99 ) / 100], s[n - 1], nSrc, tr.sceneWidth, tr.sceneHeight );
		vs.gpuN = 0;
		vs.gpuLastReport = now;
	}
}

/*
==================
the sprite list asks per marker / Alt sprite
==================
*/
qboolean RB_HZM_VolSmokeSkipSprite( const shader_t *shader ) {
	(void)shader;
	return vs.ranView;
}

/*
==================
sources of this view
==================
*/
typedef struct {
	const shader_t	*shader;
	vec3_t			origin;
	float			scale;
	float			alpha;
	vec3_t			rgb;
	float			inEye;		// HZM coop [2026-12-15] 0..1: the eye inside this cloud (coop_smokeFix)
	float			prio;
	float			born;		// oldest merged marker's creation time (refSprite_t.shaderTime, s): the build-up clock
	float			roof;		// cgame site (axis[0], tag 77): distance to the first roof above (0 = open sky)
	float			drop;		// ... and how far the ground falls away within 160 u (where a bank pools)
} hzmVsSrc_t;

static qboolean RB_HZM_VsViewOk( void ) {
	return (qboolean)!( ( backEnd.refdef.rdflags & RDF_NOWORLDMODEL ) || backEnd.projection2D || backEnd.viewParms.targetFbo
		|| backEnd.viewParms.isPortal || backEnd.viewParms.isPortalSky
		|| ( backEnd.viewParms.flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW | VPF_PSHADOW | VPF_ONLYVIEWMODEL | VPF_HZMXRAY
			| VPF_HZMPIP | VPF_HZMPLANAR ) ) );
}

static int RB_HZM_VsCollect( drawSurf_t *drawSurfs, int numDrawSurfs, hzmVsSrc_t *out ) {
	int i, k, n = 0;

	for ( i = 0; i < numDrawSurfs; i++ ) {
		const refSprite_t *spr = (const refSprite_t *)drawSurfs[i].surface;
		const shader_t *sh;
		vec3_t d;
		float a, dist;

		if ( *drawSurfs[i].surface != SF_SPRITE ) {
			continue;
		}
		sh = tr.sortedShaders[spr->shaderNum];
		if ( !sh || !sh->hzmVolSmokeKind ) {
			continue;
		}
		a = spr->shaderRGBA[3] / 255.0f;
		if ( a <= 0.004f ) {
			continue;
		}
		// one source per (shader, origin): a respawned long-life particle cross-fades into the same volume
		for ( k = 0; k < n; k++ ) {
			if ( out[k].shader == sh ) {
				VectorSubtract( out[k].origin, spr->origin, d );
				if ( VectorLengthSquared( d ) < 64.0f * 64.0f ) {
					break;
				}
			}
		}
		if ( k < n ) {
			out[k].alpha += a;
			out[k].scale = MAX( out[k].scale, spr->scale > 0.0f ? spr->scale : 1.0f );
			out[k].born = MIN( out[k].born, spr->shaderTime );
			continue;
		}
		VectorSubtract( spr->origin, backEnd.viewParms.or.origin, d );
		dist = VectorLength( d );
		{
			hzmVsSrc_t s;
			s.shader = sh;
			VectorCopy( spr->origin, s.origin );
			s.scale = spr->scale > 0.0f ? spr->scale : 1.0f;
			s.alpha = a;
			VectorSet( s.rgb, spr->shaderRGBA[0] / 255.0f, spr->shaderRGBA[1] / 255.0f, spr->shaderRGBA[2] / 255.0f );
			s.prio = sh->hzmVolSmoke[0] * s.scale / ( dist + 64.0f );
			s.born = spr->shaderTime;
			s.roof = s.drop = 0.0f;
			if ( spr->axis[0][2] > 76.5f && spr->axis[0][2] < 77.5f ) {	// a volsmoke-eng cgame wrote the site
				s.roof = spr->axis[0][0];
				s.drop = spr->axis[0][1];
			}
			// two budgets that never starve each other: columns (wrecks, fire plumes - fxwreck already caps the
			// wrecks at 3) and banks (barrages, smoke grenades), HZM_VOLSMOKE_KINDMAX each
			{
				int nk = 0;
				for ( k = 0; k < n; k++ ) {
					if ( HZM_VS_ISBANK( out[k].shader->hzmVolSmokeKind ) == HZM_VS_ISBANK( sh->hzmVolSmokeKind ) ) {
						nk++;
					}
				}
				if ( nk < HZM_VOLSMOKE_KINDMAX && n < HZM_VOLSMOKE_MAX ) {
					out[n++] = s;
					continue;
				}
			}
			{
				int w = -1;
				for ( k = 0; k < n; k++ ) {
					if ( HZM_VS_ISBANK( out[k].shader->hzmVolSmokeKind ) == HZM_VS_ISBANK( sh->hzmVolSmokeKind ) && ( w < 0 || out[k].prio < out[w].prio ) ) {
						w = k;
					}
				}
				if ( w < 0 ) {
					continue;
				}
				if ( !vs.capWarned ) {
					vs.capWarned = qtrue;
					ri.Printf( PRINT_WARNING, "^~^~^ VOLSMOKE more than %d sources in one view - the least prominent are dropped\n",
						HZM_VOLSMOKE_MAX );
				}
				if ( s.prio > out[w].prio ) {
					out[w] = s;
				}
			}
		}
	}
	return n;
}

static float RB_HZM_VsLuma( const vec3_t c ) {
	return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

// screen rectangle (scene pixels, inclusive-exclusive) of a world box; qfalse = off screen. Full view if the box
// reaches behind the near plane.
static qboolean RB_HZM_VsProject( const vec3_t mins, const vec3_t maxs, float tanX, float tanY, float *r ) {
	const vec3_t *ax = (const vec3_t *)backEnd.viewParms.or.axis;
	float x0 = 1.0f, y0 = 1.0f, x1 = -1.0f, y1 = -1.0f;
	int c;

	for ( c = 0; c < 8; c++ ) {
		vec3_t p, v;
		float z, sx, sy;
		p[0] = ( c & 1 ) ? maxs[0] : mins[0];
		p[1] = ( c & 2 ) ? maxs[1] : mins[1];
		p[2] = ( c & 4 ) ? maxs[2] : mins[2];
		VectorSubtract( p, backEnd.viewParms.or.origin, v );
		z = DotProduct( v, ax[0] );
		if ( z < 8.0f ) {
			r[0] = -1.0f; r[1] = -1.0f; r[2] = 1.0f; r[3] = 1.0f;
			return qtrue;
		}
		sx = -DotProduct( v, ax[1] ) / ( z * tanX );	// axis[1] is LEFT
		sy = DotProduct( v, ax[2] ) / ( z * tanY );
		x0 = MIN( x0, sx ); x1 = MAX( x1, sx );
		y0 = MIN( y0, sy ); y1 = MAX( y1, sy );
	}
	if ( x1 < -1.0f || x0 > 1.0f || y1 < -1.0f || y0 > 1.0f ) {
		return qfalse;
	}
	r[0] = MAX( x0, -1.0f ); r[1] = MAX( y0, -1.0f ); r[2] = MIN( x1, 1.0f ); r[3] = MIN( y1, 1.0f );
	return qtrue;
}

static void RB_HZM_VsQuad( void ) {
	vec4_t quadVerts[4];
	vec2_t texCoords[4];

	VectorSet4( quadVerts[0], -1.0f,  1.0f, 0.0f, 1.0f );
	VectorSet4( quadVerts[1],  1.0f,  1.0f, 0.0f, 1.0f );
	VectorSet4( quadVerts[2],  1.0f, -1.0f, 0.0f, 1.0f );
	VectorSet4( quadVerts[3], -1.0f, -1.0f, 0.0f, 1.0f );
	VectorSet2( texCoords[0], 0.0f, 1.0f );
	VectorSet2( texCoords[1], 1.0f, 1.0f );
	VectorSet2( texCoords[2], 1.0f, 0.0f );
	VectorSet2( texCoords[3], 0.0f, 0.0f );
	RB_InstantQuad2( quadVerts, texCoords );
}

/*
==================
RB_HZM_VolSmoke - RB_SpriteSurfs, every view; does anything only in the main world view with a source in its list
==================
*/
void RB_HZM_VolSmoke( drawSurf_t *drawSurfs, int numDrawSurfs ) {
	hzmVsSrc_t src[HZM_VOLSMOKE_MAX];
	hzmVsTune_t tune;
	const vec3_t *ax = (const vec3_t *)backEnd.viewParms.or.axis;
	const float *pm = backEnd.viewParms.projectionMatrix;
	float *T = vs.table;
	float rect[4] = { 1.0f, 1.0f, -1.0f, -1.0f };
	float tanX, tanY, windX, windY, sunMax, t;
	vec3_t sunChroma;
	qboolean anyOnScreen = qfalse, hasSun;
	int mode, n, i, res, steps, lsteps, nl = 0, vpX, vpY, vpW, vpH, tw, th, sx0, sy0, sx1, sy1;
	FBO_t *oldFbo;
	mat4_t ident;
	vec4_t v;

	vs.ranView = qfalse;
	mode = ( vs.supported && r_hzmVolSmoke ) ? r_hzmVolSmoke->integer : 0;
	if ( vs.supported && r_hzmVolSmoke && r_hzmVolSmoke->integer < 0 ) {
		mode = vs.autoMode;
	}
	if ( mode != vs.lastMode && RB_HZM_VsViewOk() ) {
		ri.Printf( PRINT_ALL, "^~^~^ VOLSMOKE mode=%d supported=%d reason=%s\n", mode, vs.supported ? 1 : 0,
			vs.supported ? "-" : ( vs.reason[0] ? vs.reason : "not-initialised" ) );
		vs.lastMode = mode;
	}
	if ( mode <= 0 || numDrawSurfs <= 0 || !RB_HZM_VsViewOk() || tr.hzmOmahaWorld ) {
		return;
	}
	n = RB_HZM_VsCollect( drawSurfs, numDrawSurfs, src );
	if ( n != vs.lastN ) {
		if ( r_hzmVolSmokeDebug && r_hzmVolSmokeDebug->integer ) {
			ri.Printf( PRINT_ALL, "^~^~^ VOLSMOKE sources=%d\n", n );
		}
		vs.lastN = n;
	}
	if ( n <= 0 ) {
		return;
	}
	if ( r_hzmVolSmokeDebug && r_hzmVolSmokeDebug->integer >= 3 && ri.Milliseconds() - vs.lastDbgPrint > 2000 ) {
		vs.lastDbgPrint = ri.Milliseconds();
		for ( i = 0; i < n; i++ ) {
			ri.Printf( PRINT_ALL, "^~^~^ VOLSMOKE src%d %s kind %d org %.0f %.0f %.0f alpha %.3f scale %.3f rgb %.2f %.2f %.2f roof %.0f drop %.0f age %.1f\n",
				i, src[i].shader->name, src[i].shader->hzmVolSmokeKind, src[i].origin[0], src[i].origin[1], src[i].origin[2],
				src[i].alpha, src[i].scale, src[i].rgb[0], src[i].rgb[1], src[i].rgb[2], src[i].roof, src[i].drop,
				(float)backEnd.refdef.floatTime - src[i].born );
		}
	}
	if ( !backEnd.softDepthValid ) {
		RB_HZM_SceneDepthSnapshot();
	}
	if ( !backEnd.softDepthValid || !tr.hdrDepthImage ) {
		return;
	}
	vs.ranView = qtrue;	// from here on the volume owns this view's markers and Alt sprites

	R_HZM_VsTune( &tune );
	// the trace's ray count, not the screen, sets the cost: high = the smallest divisor >= 2 that keeps the trace at or
	// under ~1.0 M rays (1440p and below: half res, the measured 0.96-1.30 ms; 3440x1440 and 4K: a third / a quarter),
	// low = a quarter of that ray budget
	{
		int budget = mode >= 2 ? 1000000 : 250000, vw = backEnd.viewParms.viewportWidth, vh = backEnd.viewParms.viewportHeight;
		for ( res = 2; res < 8; res++ ) {
			if ( ( vw / res ) * ( vh / res ) <= budget ) {
				break;
			}
		}
	}
	steps = mode >= 2 ? 36 : 24;	// high 48 -> 36 with the temporal blend (solo 1440p: back 1.58 ms p50 at 48)
	lsteps = mode >= 2 ? 4 : 2;
	if ( tune.res >= 1 && tune.res <= 8 ) res = MAX( 2, tune.res );
	if ( tune.steps > 0 ) steps = MIN( tune.steps, 128 );
	if ( tune.lsteps > 0 ) lsteps = MIN( tune.lsteps, 8 );

	tanX = 1.0f / pm[0];
	tanY = 1.0f / pm[5];
	t = (float)backEnd.refdef.floatTime;
	windX = (float)ri.Cvar_VariableIntegerValue( "vss_wind_x" );
	windY = (float)ri.Cvar_VariableIntegerValue( "vss_wind_y" );
	if ( windX == 0.0f && windY == 0.0f ) {
		windX = 8.0f; windY = 4.0f;	// the cgame defaults (PLAN section 2: nothing sets it per map)
	}
	sunMax = MAX( tr.sunLight[0], MAX( tr.sunLight[1], tr.sunLight[2] ) );
	hasSun = (qboolean)( sunMax > 0.01f );
	if ( hasSun ) {
		VectorScale( tr.sunLight, 1.0f / sunMax, sunChroma );
	} else {
		VectorSet( sunChroma, 1.0f, 1.0f, 1.0f );
	}

	memset( vs.table, 0, sizeof( vs.table ) );
	// row 0: globals (see glsl/hzmvolsmoke_fp.glsl)
	{
		vec3_t L;
		VectorCopy( tr.sunDirection, L );
		if ( VectorNormalize( L ) < 0.5f || !hasSun ) {
			VectorSet( L, 0.3f, 0.2f, 0.93f );
			VectorNormalize( L );
		}
		VectorSet4( T + 0, L[0], L[1], L[2], t );
		if ( R_UseForwardGlobalFog() && rb_globalFog.active && rb_globalFog.end > rb_globalFog.start ) {
			VectorSet4( T + 4, rb_globalFog.color[0], rb_globalFog.color[1], rb_globalFog.color[2], r_globalFogScale ? r_globalFogScale->value : 1.0f );
			VectorSet4( T + 8, rb_globalFog.start, 1.0f / ( rb_globalFog.end - rb_globalFog.start ), (float)steps, (float)lsteps );
		} else {
			VectorSet4( T + 4, 0.0f, 0.0f, 0.0f, 0.0f );
			VectorSet4( T + 8, 0.0f, 0.0f, (float)steps, (float)lsteps );
		}
		VectorSet4( T + 16, tune.ext, tune.fire, 0.6f * tune.shadow, (float)( r_hzmVolSmokeDebug ? r_hzmVolSmokeDebug->integer : 0 ) );
		VectorSet4( T + 20, tune.cov, mode >= 2 ? 26.0f : 40.0f, 0.0f, tune.taaW );	// g5: coverage gain, the longest world step
	}
	// rows 1..n: sources
	for ( i = 0; i < n; i++ ) {
		const shader_t *sh = src[i].shader;
		float *S = T + ( i + 1 ) * HZM_VOLSMOKE_TW * 4;
		// build-up (qer_hzmVolSmoke 5th value, seconds): a bank grows from its canister - 12 % of its size at once,
		// 95 % after the build-up time (1 - e^-3x); none = full size at once (columns)
		float bu = sh->hzmVolSmoke[4] * ( src[i].roof > 0.0f ? 2.0f : 1.0f );	// indoors: fills the room slowly
		float age = (float)backEnd.refdef.floatTime - src[i].born;
		float grow = bu > 0.0f ? 0.12f + 0.88f * ( 1.0f - (float)exp( -3.0f * MAX( age, 0.0f ) / bu ) ) : 1.0f;
		float R = sh->hzmVolSmoke[0] * src[i].scale * tune.wid * grow, H = sh->hzmVolSmoke[1] * src[i].scale * grow;
		float dens = sh->hzmVolSmoke[2] * MIN( src[i].alpha, 1.0f ) * tune.ext;
		float rise = sh->hzmVolSmoke[3] > 1.0f ? sh->hzmVolSmoke[3] : 60.0f;
		float seed = (float)( ( (int)( src[i].origin[0] * 0.37f + src[i].origin[1] * 0.71f ) & 255 ) ) / 64.0f;
		qboolean bank = (qboolean)HZM_VS_ISBANK( sh->hzmVolSmokeKind );	// 3 = a rising bank: bank box + its column, below
		qboolean indoor = (qboolean)( src[i].roof > 0.0f );
		vec3_t mins, maxs, G, mid, sunCol, ambTop, ambBot, smins, smaxs;
		float lum, wx, wy, rTop;

		// indoors (a roof within 320 u): no drift, and nothing climbs through the roof
		if ( indoor ) {
			H = MIN( H, MAX( src[i].roof - 8.0f, 48.0f ) );
		}
		// pooling: a bank outdoors settles into the low ground beside it (the deepest drop within 160 u)
		if ( bank && !indoor && src[i].drop > 16.0f ) {
			// the base extends DOWN into the hollow, the top stays where it was (sinking the whole bank buried it
			// under a creek bank: the Nebel vanished, bug-11612)
			// [2026-12-20, user: "starts by smoking downwards and then turns upwards"] a canister's smoke goes UP first: the
			// settling starts once the cloud has built up (bu) and takes twice as long again, eased
			float set = bu > 0.0f ? ( age - bu ) / ( 2.0f * bu ) : 1.0f;
			float sink;
			set = set < 0.0f ? 0.0f : ( set > 1.0f ? 1.0f : set );
			sink = MIN( src[i].drop, H * 0.6f ) * 0.7f * set * set * ( 3.0f - 2.0f * set );
			src[i].origin[2] -= sink;
			H += sink;
		}
		if ( bank ) {
			wx = windX * 0.6f * tune.wind;	// a bank drifts with the wind (u/s), it does not lean
			wy = windY * 0.6f * tune.wind;
			VectorSet( mins, src[i].origin[0] - R * 1.05f, src[i].origin[1] - R * 1.05f, src[i].origin[2] - H * 0.05f );
			VectorSet( maxs, src[i].origin[0] + R * 1.05f, src[i].origin[1] + R * 1.05f, src[i].origin[2] + H );
			if ( sh->hzmVolSmokeKind == 3 ) {
				// the rising column leans by the drift over its rise time (glsl Shape kind 3)
				float lx = wx * H / rise, ly = wy * H / rise;
				mins[0] += MIN( 0.0f, lx ); maxs[0] += MAX( 0.0f, lx );
				mins[1] += MIN( 0.0f, ly ); maxs[1] += MAX( 0.0f, ly );
			}
		} else {
			// a column leans downwind by the drift over its rise time, (h/H)^1.5 along its height; fire smoke (4)
			// leans linearly from the ground (a low, wind-blown plume)
			wx = windX * H / rise * tune.wind;
			wy = windY * H / rise * tune.wind;
			rTop = R * 2.5f * 1.1f;
			VectorSet( mins, src[i].origin[0] + MIN( 0.0f, wx ) - rTop, src[i].origin[1] + MIN( 0.0f, wy ) - rTop, src[i].origin[2] );
			VectorSet( maxs, src[i].origin[0] + MAX( 0.0f, wx ) + rTop, src[i].origin[1] + MAX( 0.0f, wy ) + rTop, src[i].origin[2] + H );
		}
		VectorSet4( S + 0, src[i].origin[0], src[i].origin[1], src[i].origin[2], R );
		if ( indoor ) {
			wx = wy = 0.0f;
		}
		// HZM coop [2026-12-15] coop_smokeFix (map-scoped): the eye INSIDE this cloud (within its radius, below its top):
		// it thins to 30 % and its light drops to 55 %, so standing in it reads dark, layered and see-through (t1l1 barn
		// nebel: one flat green sheet over the whole lens). From outside it stays a solid screen.
		{
			static cvar_t *s_inFix;
			float ex, ey, ez;
			if ( !s_inFix ) {
				s_inFix = ri.Cvar_Get( "coop_smokeFix", "0", 0 );
			}
			ex = backEnd.viewParms.or.origin[0] - src[i].origin[0];
			ey = backEnd.viewParms.or.origin[1] - src[i].origin[1];
			ez = backEnd.viewParms.or.origin[2] - src[i].origin[2];
			src[i].inEye = 0.0f;
			if ( s_inFix->integer && ez > -64.0f && ez < H + 64.0f ) {
				float dh = (float)sqrt( ex * ex + ey * ey ), k;
				k = 1.0f - ( dh - R ) / 160.0f;	// 1 inside R, 0 at R + 160 (no pop at the edge)
				if ( k > 1.0f ) k = 1.0f;
				if ( k > 0.0f ) {
					dens *= 1.0f - 0.7f * k;
					src[i].inEye = k;
				}
			}
		}
		VectorSet4( S + 4, H, dens, (float)sh->hzmVolSmokeKind, seed );
		VectorSet4( S + 8, wx, wy, rise, 1.0f );
		VectorSet4( S + 12, src[i].rgb[0] * tune.alb, src[i].rgb[1] * tune.alb, src[i].rgb[2] * tune.alb, 0.0f );
		VectorSet4( S + 16, mins[0], mins[1], mins[2], 0.0f );
		VectorSet4( S + 20, maxs[0], maxs[1], maxs[2], 0.0f );
		// light: the map's light grid at the source sets the level (a night map stays dark, a source under a roof is
		// dim); the sun and the sky give it direction and hue (tr.sunLight chroma, the box zenith)
		VectorSet( mid, src[i].origin[0], src[i].origin[1], src[i].origin[2] + MIN( H * 0.25f, 250.0f ) );
		R_GetLightingGridValueSingle( tr.world, mid, G );
		VectorScale( G, 1.0f / 255.0f, G );
		if ( src[i].inEye > 0.0f ) {
			VectorScale( G, 1.0f - 0.45f * src[i].inEye, G );	// see the coop_smokeFix note above
		}
		lum = MAX( RB_HZM_VsLuma( G ), 0.02f );
		if ( hasSun ) {
			VectorScale( sunChroma, lum * 2.4f * tune.sun, sunCol );
		} else {
			VectorClear( sunCol );
		}
		{
			float zl = RB_HZM_VsLuma( tr.hzmSkyZenith );
			if ( zl > 0.01f ) {
				VectorScale( tr.hzmSkyZenith, lum * 0.9f * tune.amb / zl, ambTop );
				// pull the box zenith halfway to neutral (a saturated blue box would tint the smoke blue)
				ambTop[0] = 0.5f * ambTop[0] + 0.5f * lum * 0.9f * tune.amb;
				ambTop[1] = 0.5f * ambTop[1] + 0.5f * lum * 0.9f * tune.amb;
				ambTop[2] = 0.5f * ambTop[2] + 0.5f * lum * 0.9f * tune.amb;
			} else {
				VectorScale( G, 0.9f * tune.amb, ambTop );
			}
		}
		VectorScale( G, 0.45f * tune.amb, ambBot );
		VectorSet4( S + 24, sunCol[0], sunCol[1], sunCol[2], 0.0f );
		VectorSet4( S + 28, ambTop[0], ambTop[1], ambTop[2], 0.0f );
		VectorSet4( S + 32, ambBot[0], ambBot[1], ambBot[2], 0.0f );

		// screen rectangle: the box and its sun shadow on the ground (high preset casts it)
		VectorCopy( mins, smins );
		VectorCopy( maxs, smaxs );
		if ( mode >= 2 && hasSun && tune.shadow > 0.0f ) {
			// the shadow lands on whatever ground there is - allow it 512 u below the source (a trench, a lower field)
			float lz = MAX( T[2], 0.3f ), s = ( H + 512.0f ) / lz;
			smins[0] = MIN( smins[0], mins[0] - T[0] * s ); smaxs[0] = MAX( smaxs[0], maxs[0] - T[0] * s );
			smins[1] = MIN( smins[1], mins[1] - T[1] * s ); smaxs[1] = MAX( smaxs[1], maxs[1] - T[1] * s );
			smins[2] = src[i].origin[2] - 512.0f;
		}
		{
			float rr[4];
			if ( RB_HZM_VsProject( smins, smaxs, tanX, tanY, rr ) ) {
				anyOnScreen = qtrue;
				rect[0] = MIN( rect[0], rr[0] ); rect[1] = MIN( rect[1], rr[1] );
				rect[2] = MAX( rect[2], rr[2] ); rect[3] = MAX( rect[3], rr[3] );
			}
		}
	}
	// up to four dynamic lights that can reach a source (the wreck's own firelight first: nearest first)
	{
		int used[HZM_VOLSMOKE_NL] = { -1, -1, -1, -1 };
		int pass;
		for ( pass = 0; pass < HZM_VOLSMOKE_NL && tune.fire > 0.0f; pass++ ) {
			int best = -1, j, k;
			float bestD = 1e30f;
			for ( j = 0; j < backEnd.refdef.num_dlights; j++ ) {
				const dlight_t *dl = &backEnd.refdef.dlights[j];
				qboolean taken = qfalse;
				for ( k = 0; k < pass; k++ ) {
					if ( used[k] == j ) taken = qtrue;
				}
				if ( taken || dl->radius < 32.0f ) {
					continue;
				}
				for ( i = 0; i < n; i++ ) {
					const float *S = T + ( i + 1 ) * HZM_VOLSMOKE_TW * 4;
					float dx = MAX( MAX( S[16] - dl->origin[0], dl->origin[0] - S[20] ), 0.0f );
					float dy = MAX( MAX( S[17] - dl->origin[1], dl->origin[1] - S[21] ), 0.0f );
					float dz = MAX( MAX( S[18] - dl->origin[2], dl->origin[2] - S[22] ), 0.0f );
					float d = dx * dx + dy * dy + dz * dz;
					if ( d < dl->radius * dl->radius && d < bestD ) {
						bestD = d;
						best = j;
					}
				}
			}
			if ( best < 0 ) {
				break;
			}
			used[pass] = best;
			{
				const dlight_t *dl = &backEnd.refdef.dlights[best];
				VectorSet4( T + ( 8 + pass * 2 ) * 4, dl->origin[0], dl->origin[1], dl->origin[2], dl->radius );
				VectorSet4( T + ( 9 + pass * 2 ) * 4, dl->color[0] * tune.fire, dl->color[1] * tune.fire, dl->color[2] * tune.fire, 0.0f );
			}
			nl++;
		}
	}
	VectorSet4( T + 12, (float)n, (float)nl, ( mode >= 2 && hasSun && tune.shadow > 0.0f ) ? 1.0f : 0.0f,
		( tune.jit || tune.taa ) ? 1.0f : 0.0f );	// the temporal blend wants the jitter to move each frame

	if ( !anyOnScreen ) {
		return;
	}

	RB_HZM_VsGpuMark( 0 );
	vpX = backEnd.viewParms.viewportX;
	vpY = backEnd.viewParms.viewportY;
	vpW = backEnd.viewParms.viewportWidth;
	vpH = backEnd.viewParms.viewportHeight;
	tw = ( vpW + res - 1 ) / res;
	th = ( vpH + res - 1 ) / res;
	tw = MIN( MAX( tw, 1 ), vs.texW );
	th = MIN( MAX( th, 1 ), vs.texH );
	// temporal history: last frame's trace of the main view, same layout, camera not cut. Row 9 = its camera
	// (origin + 1 = valid, forward + tanX, right + tanY, up); g5.z = 1 when the trace may blend it.
	{
		qboolean hist = (qboolean)( tune.taa && vs.histFrame == tr.frameCount - 1 && vs.histRes == res && vs.histTw == tw
			&& vs.histTh == th && Distance( vs.histOrg, backEnd.viewParms.or.origin ) < 96.0f
			&& DotProduct( vs.histAx[0], ax[0] ) > 0.9f );
		float *P = T + ( 1 + HZM_VOLSMOKE_MAX ) * HZM_VOLSMOKE_TW * 4;
		VectorSet4( P + 0, vs.histOrg[0], vs.histOrg[1], vs.histOrg[2], 0.0f );
		VectorSet4( P + 4, vs.histAx[0][0], vs.histAx[0][1], vs.histAx[0][2], vs.histTanX );
		VectorSet4( P + 8, -vs.histAx[1][0], -vs.histAx[1][1], -vs.histAx[1][2], vs.histTanY );
		VectorSet4( P + 12, vs.histAx[2][0], vs.histAx[2][1], vs.histAx[2][2], 0.0f );
		T[22] = hist ? 1.0f : 0.0f;
		vs.cur ^= 1;
		vs.histFrame = tr.frameCount;
		vs.histRes = res; vs.histTw = tw; vs.histTh = th;
		VectorCopy( backEnd.viewParms.or.origin, vs.histOrg );
		VectorCopy( ax[0], vs.histAx[0] ); VectorCopy( ax[1], vs.histAx[1] ); VectorCopy( ax[2], vs.histAx[2] );
		vs.histTanX = tanX; vs.histTanY = tanY;
	}
	qglTextureSubImage2DEXT( vs.tableTex, GL_TEXTURE_2D, 0, 0, 0, HZM_VOLSMOKE_TW, HZM_VOLSMOKE_ROWS, GL_RGBA, GL_FLOAT, vs.table );

	// the rectangle in trace texels, one texel of margin for the upsample's 2x2 footprint
	sx0 = MAX( 0, (int)floor( ( rect[0] * 0.5f + 0.5f ) * tw ) - 2 );
	sy0 = MAX( 0, (int)floor( ( rect[1] * 0.5f + 0.5f ) * th ) - 2 );
	sx1 = MIN( tw, (int)ceil( ( rect[2] * 0.5f + 0.5f ) * tw ) + 2 );
	sy1 = MIN( th, (int)ceil( ( rect[3] * 0.5f + 0.5f ) * th ) + 2 );
	if ( sx1 <= sx0 || sy1 <= sy0 ) {
		vs.histFrame = -1;	// nothing traced: no history next frame
		RB_HZM_VsGpuMark( 1 );
		return;
	}

	oldFbo = glState.currentFBO;
	Mat4Identity( ident );
	GL_Cull( CT_TWO_SIDED );

	// trace: clear the whole used sub-rectangle to "no smoke" (L 0, T 1) so the upsample never reads last frame
	FBO_Bind( vs.traceFbo[vs.cur] );
	qglViewport( 0, 0, tw, th );
	qglScissor( 0, 0, MIN( tw + 1, vs.texW ), MIN( th + 1, vs.texH ) );
	qglClearColor( 0.0f, 0.0f, 0.0f, 4095.9995f );	// no smoke: T 1 (stored 0.9995), no opaque depth (bucket 4095)
	qglClear( GL_COLOR_BUFFER_BIT );
	qglScissor( sx0, sy0, sx1 - sx0, sy1 - sy0 );
	GL_State( GLS_DEPTHTEST_DISABLE );
	GLSL_BindProgram( &vs.traceShader );
	GLSL_SetUniformMat4( &vs.traceShader, UNIFORM_MODELVIEWPROJECTIONMATRIX, ident );
	GLSL_SetUniformVec3( &vs.traceShader, UNIFORM_VIEWORIGIN, backEnd.viewParms.or.origin );
	VectorSet4( v, ax[0][0], ax[0][1], ax[0][2], tanX );
	GLSL_SetUniformVec4( &vs.traceShader, UNIFORM_HZMCONT0, v );
	VectorSet4( v, -ax[1][0], -ax[1][1], -ax[1][2], tanY );
	GLSL_SetUniformVec4( &vs.traceShader, UNIFORM_HZMCONT1, v );
	VectorSet4( v, ax[2][0], ax[2][1], ax[2][2], MIN( backEnd.viewParms.zFar, 16000.0f ) );
	GLSL_SetUniformVec4( &vs.traceShader, UNIFORM_HZMCONT2, v );
	VectorSet4( v, pm[10], pm[14], (float)res, (float)( r_hzmVolSmokeDebug ? r_hzmVolSmokeDebug->integer : 0 ) );
	GLSL_SetUniformVec4( &vs.traceShader, UNIFORM_HZMCONT3, v );
	VectorSet4( v, (float)vpX, (float)vpY, (float)vpW, (float)vpH );
	GLSL_SetUniformVec4( &vs.traceShader, UNIFORM_HZMFX0, v );
	VectorSet4( v, (float)tw, (float)th, t, (float)( tr.frameCount & 1023 ) );
	GLSL_SetUniformVec4( &vs.traceShader, UNIFORM_HZMFX1, v );
	GL_BindToTMU( R_MsaaDepthMinMaxOr( tr.hdrDepthImage ), 0 );
	GL_BindMultiTexture( GL_TEXTURE3, GL_TEXTURE_3D, vs.noiseTex );
	GL_BindMultiTexture( GL_TEXTURE4, GL_TEXTURE_2D, vs.tableTex );
	GL_BindToTMU( vs.traceImage[vs.cur ^ 1], 5 );	// last frame's trace (the temporal history)
	RB_HZM_VsQuad();

	// composite onto the scene: dst * T + L, over the same rectangle in scene pixels
	FBO_Bind( oldFbo );
	RB_HZM_RestoreViewport();
	{
		int fx0 = vpX + sx0 * res, fy0 = vpY + sy0 * res;
		int fx1 = MIN( vpX + vpW, vpX + sx1 * res ), fy1 = MIN( vpY + vpH, vpY + sy1 * res );
		qglScissor( fx0, fy0, MAX( 1, fx1 - fx0 ), MAX( 1, fy1 - fy0 ) );
	}
	// the composite also WRITES DEPTH: where the smoke is more than half opaque, the depth at which it got so (from
	// the trace), else the scene's own depth unchanged - so a sprite BEHIND a dense column is hidden by the depth
	// test instead of drawing over the smoke (section 5), and one in front still draws over it
	GL_State( ( tune.zw ? GLS_DEPTHMASK_TRUE : 0 ) | GLS_DEPTHFUNC_ALWAYS | GLS_SRCBLEND_ONE | GLS_DSTBLEND_SRC_ALPHA );
	GLSL_BindProgram( &vs.compShader );
	GLSL_SetUniformMat4( &vs.compShader, UNIFORM_MODELVIEWPROJECTIONMATRIX, ident );
	VectorSet4( v, pm[10], pm[14], (float)res, (float)( r_hzmVolSmokeDebug ? r_hzmVolSmokeDebug->integer : 0 ) );
	GLSL_SetUniformVec4( &vs.compShader, UNIFORM_HZMCONT3, v );
	VectorSet4( v, (float)vpX, (float)vpY, (float)vpW, (float)vpH );
	GLSL_SetUniformVec4( &vs.compShader, UNIFORM_HZMFX0, v );
	VectorSet4( v, (float)tw, (float)th, 1.0f / vs.texW, 1.0f / vs.texH );
	GLSL_SetUniformVec4( &vs.compShader, UNIFORM_HZMFX1, v );
	GL_BindToTMU( R_MsaaDepthMinMaxOr( tr.hdrDepthImage ), 0 );
	GL_BindToTMU( vs.traceImage[vs.cur], 1 );
	RB_HZM_VsQuad();

	RB_HZM_RestoreViewport();	// projection, viewport, scissor of the view for the sprite list
	RB_HZM_VsGpuMark( 1 );
	if ( vs.lastFrameMarked != tr.frameCount ) {
		vs.lastFrameMarked = tr.frameCount;
		RB_HZM_VsGpuFrame( n );
	}
}
