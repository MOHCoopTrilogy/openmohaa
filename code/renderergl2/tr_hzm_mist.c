/*
===========================================================================
HZM low mist (2026-11-13, user-approved for v1.10.80): a height mist in one world box, from the level's worldspawn key

	"hzm_mist" "x0 y0 x1 y1 zcore ztop density edge r g b"

(world units; density per unit at and below zcore, thinning to nothing at ztop; edge = the soft horizontal fade outside
the box; r g b = the mist colour). The converted European Assault maps write it from the original's own low mist
placement (Dying Breath: the creek, RUS1_Fog_02). A map without the key costs nothing.

One screen pass blended onto the HDR scene before the fog / tone stages (tr_backend.c), reading the scene-depth snapshot
(hdrDepthImage, never the target's own depth attachment): per pixel, the ray from the eye to the opaque surface is
clipped to the box and marched (glsl/hzmmist_fp.glsl). Sheltered samples (the top-down height map has something solid above
them) take no mist, so interiors and the space under a bridge stay clear. r_hzmMist 0 = off, 2 = show the mist
fraction.
===========================================================================
*/
#include "tr_local.h"
#include "tr_fbo.h"

qboolean RB_HZM_SceneDepthSnapshot( void );   // tr_backend.c
void     RB_HZM_RestoreViewport( void );      // tr_backend.c

static cvar_t	*r_hzmMist;
static world_t	*s_mistWorld;
// [2026-11-16, Dying Breath: low mist at the far field edge] up to HZM_MIST_MAX boxes: hzm_mist, hzm_mist2 .. hzm_mist4,
// each its own pass (same shader, blended in turn). A map with only hzm_mist draws exactly as before.
#define HZM_MIST_MAX 4
static int		s_mistN;
static qboolean	s_mistOn;
static vec4_t	s_mistBoxes[HZM_MIST_MAX];     // x0 y0 x1 y1
static vec4_t	s_mistZs[HZM_MIST_MAX];        // zcore ztop density edge
static vec4_t	s_mistCols[HZM_MIST_MAX];      // r g b, debug
// HZM coop [dawn 2026-11-22] optional worldspawn "hzm_mist_dawn" "r g b densityMul": every box's colour and density move
// toward these by the dawn progress p = 1 - the world's sky alpha ($world skyalpha, CS_SKYINFO; coop_mod/eadawn.scr).
// Without the key (every map but a converted one that asks for it) nothing changes, whatever the sky alpha.
static qboolean	s_mistDawnOn;
// HZM coop [dawn 2026-11-22] optional worldspawn "hzm_skystorm" "<far>": a nofog sky (the converted EA skies) is fogged by
// the share the fog has closed in from the map's own distance toward <far> (a blizzard / dust storm writes $world farplane
// down to 1250): at the map's distance the sky stays fog-free exactly as before, at <far> it takes the full sky fog. Without
// the key nothing changes. R_HZM_SkyStormFrac (tr_shade.c RB_SetGlobalFogUniforms) reads it.
static float	s_skyStormFar;
static float	s_skyStormBase;
static vec4_t	s_mistDawn;

static void R_HZMMistParse( void )
{
	const char	*p;
	char		*token;
	char		key[MAX_TOKEN_CHARS];
	float		v[11];

	s_mistWorld = tr.world;
	s_mistOn = qfalse;
	s_mistN = 0;
	s_mistDawnOn = qfalse;
	s_skyStormFar = 0.0f;
	s_skyStormBase = 0.0f;
	if ( !tr.world || !tr.world->entityString ) {
		return;
	}
	p = tr.world->entityString;
	token = COM_ParseExt( (char **)&p, qtrue );
	if ( !*token || *token != '{' ) {
		return;
	}
	while ( 1 ) {
		token = COM_ParseExt( (char **)&p, qtrue );
		if ( !*token || *token == '}' ) {
			break;
		}
		Q_strncpyz( key, token, sizeof( key ) );
		token = COM_ParseExt( (char **)&p, qtrue );
		if ( !*token || *token == '}' ) {
			break;
		}
		if ( !Q_stricmp( key, "hzm_skystorm" ) ) {
			s_skyStormFar = (float)atof( token );
			ri.Printf( PRINT_ALL, "^~^~^ HZMSKYSTORM sky fogged as the fog closes toward %.0f\n", s_skyStormFar );
			continue;
		}
		if ( !Q_stricmp( key, "hzm_mist_dawn" ) ) {
			if ( sscanf( token, "%f %f %f %f", &v[0], &v[1], &v[2], &v[3] ) == 4 && v[3] >= 0.0f ) {
				VectorSet4( s_mistDawn, v[0], v[1], v[2], v[3] );
				s_mistDawnOn = qtrue;
				ri.Printf( PRINT_ALL, "^~^~^ HZMMIST dawn %.3f %.3f %.3f density x%.2f\n", v[0], v[1], v[2], v[3] );
			}
			continue;
		}
		if ( !Q_stricmp( key, "hzm_mist" ) || ( !Q_stricmpn( key, "hzm_mist", 8 ) && key[8] >= '2' && key[8] <= '0' + HZM_MIST_MAX && !key[9] ) ) {
			if ( s_mistN < HZM_MIST_MAX
			     && sscanf( token, "%f %f %f %f %f %f %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6],
			             &v[7], &v[8], &v[9], &v[10] ) == 11 && v[2] > v[0] && v[3] > v[1] && v[5] > v[4] && v[6] > 0.0f ) {
				VectorSet4( s_mistBoxes[s_mistN], v[0], v[1], v[2], v[3] );
				VectorSet4( s_mistZs[s_mistN], v[4], v[5], v[6], MAX( 1.0f, v[7] ) );
				VectorSet4( s_mistCols[s_mistN], v[8], v[9], v[10], 0.0f );
				s_mistN++;
				s_mistOn = qtrue;
				ri.Printf( PRINT_ALL, "^~^~^ HZMMIST box %.0f %.0f .. %.0f %.0f z %.0f..%.0f density %.5f edge %.0f\n",
				           v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7] );
			} else {
				ri.Printf( PRINT_WARNING, "^~^~^ HZMMIST bad hzm_mist value: %s\n", token );
			}
		}
	}
}

float R_HZM_SkyStormFrac( float fogEnd )
{
	float f;

	if ( tr.world != s_mistWorld ) {
		R_HZMMistParse();
	}
	if ( s_skyStormFar <= 0.0f || fogEnd <= 0.0f ) {
		return 0.0f;
	}
	if ( s_skyStormBase <= 0.0f ) {
		s_skyStormBase = fogEnd;	// the first fog distance this world draws with = the map's own
	}
	if ( s_skyStormBase <= s_skyStormFar + 1.0f ) {
		return 0.0f;
	}
	f = ( s_skyStormBase - fogEnd ) / ( s_skyStormBase - s_skyStormFar );
	if ( f < 0.0f ) { f = 0.0f; } else if ( f > 1.0f ) { f = 1.0f; }
	return f;
}

/*
RB_HZMMist - the HDR scene in srcFbo, srcBox = the view. Main world views only.
*/
void RB_HZMMist( FBO_t *srcFbo, ivec4_t srcBox )
{
	shaderProgram_t	*sp = &tr.hzmMistShader;
	const float		*pm = backEnd.viewParms.projectionMatrix;
	const vec3_t	*ax = (const vec3_t *)backEnd.viewParms.or.axis;
	vec4_t			k0, k1, k2, k3, col, occz;
	int				b;

	if ( !r_hzmMist ) {
		r_hzmMist = ri.Cvar_Get( "r_hzmMist", "1", CVAR_ARCHIVE );
	}
	if ( tr.world != s_mistWorld ) {
		R_HZMMistParse();
	}
	if ( !s_mistOn || !r_hzmMist->integer || !sp->program || !srcFbo
	     || ( backEnd.refdef.rdflags & RDF_NOWORLDMODEL ) || backEnd.viewParms.isPortal
	     || ( backEnd.viewParms.flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW ) ) ) {
		return;
	}
	// the opaque scene's depth as a texture of its own (the soft-particle snapshot, taken now if no sprite took it)
	if ( !backEnd.softDepthValid ) {
		RB_HZM_SceneDepthSnapshot();
	}
	if ( !backEnd.softDepthValid || !tr.hdrDepthImage ) {
		return;
	}
	VectorSet4( k0, ax[0][0], ax[0][1], ax[0][2], 1.0f / pm[0] );
	VectorSet4( k1, -ax[1][0], -ax[1][1], -ax[1][2], 1.0f / pm[5] );
	VectorSet4( k2, ax[2][0], ax[2][1], ax[2][2], MIN( backEnd.viewParms.zFar, 8000.0f ) );
	VectorSet4( k3, pm[10], pm[14], 0.0f, 0.0f );
	for ( b = 0; b < s_mistN; b++ ) {
		vec4_t zs;

		Vector4Copy( s_mistCols[b], col );
		Vector4Copy( s_mistZs[b], zs );
		if ( s_mistDawnOn ) {
			float dp = 1.0f - backEnd.refdef.sky_alpha;

			if ( dp < 0.0f ) { dp = 0.0f; } else if ( dp > 1.0f ) { dp = 1.0f; }
			col[0] += ( s_mistDawn[0] - col[0] ) * dp;
			col[1] += ( s_mistDawn[1] - col[1] ) * dp;
			col[2] += ( s_mistDawn[2] - col[2] ) * dp;
			zs[2] *= 1.0f + ( s_mistDawn[3] - 1.0f ) * dp;
		}
		col[3] = ( r_hzmMist->integer == 2 ) ? 1.0f : 0.0f;

		GLSL_BindProgram( sp );
		GLSL_SetUniformVec3( sp, UNIFORM_VIEWORIGIN, backEnd.viewParms.or.origin );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT0, k0 );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT1, k1 );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT2, k2 );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMCONT3, k3 );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMFX0, s_mistBoxes[b] );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMFX1, zs );
		GLSL_SetUniformVec4( sp, UNIFORM_HZMFX2, col );
		if ( tr.hzmRainOccImage ) {
			VectorSet4( occz, tr.hzmRainOccZ[0], tr.hzmRainOccZ[1], 0.0f, 0.0f );
			GLSL_SetUniformVec4( sp, UNIFORM_HZMWETOCC, tr.hzmRainOccXform );
		} else {
			VectorSet4( occz, 0.0f, 0.0f, 0.0f, 0.0f );
		}
		GLSL_SetUniformVec4( sp, UNIFORM_HZMWETOCCZ, occz );
		GL_BindToTMU( tr.hzmRainOccImage ? tr.hzmRainOccImage : tr.whiteImage, TB_HZMRAINOCC );
		// blended straight onto the HDR scene: what the mist does not cover keeps its value (no 8-bit round trip)
		FBO_BlitFromTexture( R_MsaaDepthMinMaxOr( tr.hdrDepthImage ), NULL, NULL, srcFbo, srcBox, sp, NULL,
		                     GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA | GLS_DEPTHTEST_DISABLE );
	}
	RB_HZM_RestoreViewport();
}
