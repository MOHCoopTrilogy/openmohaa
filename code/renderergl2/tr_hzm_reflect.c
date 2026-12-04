/*
===========================================================================
HZM coop [2026-11-11] REAL REFLECTIONS (r_hzmReflect). docs/proposals/reflections_2026-11-11/STUDY.md.

WHAT. Retail glass and bright metal are a fixed picture slid around by `tcGen environment` (windows: environ_puddle,
rails: silverenv): it never shows the street or the room. Two layers replace the SOURCE of that first stage, in gl2 only,
at draw time - no shader, texture or map file changes, so gl1 and a gl2 with the option off draw exactly what they did:

  1  PROBES. The cubemap probes gl2 can already bake at map load (bug-1237: auto-placed on info_pathnode) are baked
     even with r_cubeMapping 0, placed where the reflective surfaces are (the nearest pathnode in front of each one,
     thinned by farthest-point sampling), and every reflective world surface gets the nearest probe on ITS OWN side of
     the wall. The stage then samples that cubemap along the mirror direction, parallax-corrected (generic_fp.glsl
     USE_HZM_REFLECT, the tr.hzmReflectShader program). Nothing is rendered per frame.
  2  PLANAR. One mirrored view of the scene per frame, into the water pass's half-size planar target, for the nearest
     flat pane the camera stands in front of (inside r_hzmReflectDist). It carries what a probe cannot: the player's own
     body (RF_THIRD_PERSON is drawn in this view), the other players, the AI. A pane on that plane shows it, faded into
     its probe with distance. No pane in range: the COLD preset water gets the view instead (tr_hzm_water.c).
  +  ROOMS (level 1 and 2, r_hzmReflectRooms). Every flat upright glass pane also gets a room behind it that exists only
     in the shader (generic_fp.glsl HzmRoom): the view ray is run into a box centred on the pane and the wall, floor,
     ceiling, door, cupboard, picture or curtain it meets is shaded there - no texture, no geometry, nothing from the
     game's assets. A hash of the pane's world position varies it; when it is dark outside a share of rooms has a lamp
     on. The room is lit by the outside light (the probe's most blurred level) and the reflection lies over it.

WHERE. World BSP surfaces only whose shader's FIRST stage is an opaque `tcGen environment` stage with no deform. Never
on the five Omaha BSPs (HZM_WaterWetOmahaMap). Never in the cube bake, the planar view itself, a shadow or depth view.

CVARS (all flags 0, defaults ship - TRAPS T7):
  r_hzmReflect        -1 = auto (HZM_REFLECT_AUTO, 2 since 2026-12-03). 0 off, 1 probes, 2 probes + the planar view.
                      Level 0 <-> 1/2 needs the next map load (the probes are baked there); 1 <-> 2 is live.
  r_hzmReflectProbes  48   probe budget on a map (<= MAX_AUTO_CUBEMAPS); each is six small scene renders at load
                           (measured: 48 probes 182 ms on m5l1b, 24 probes 82 ms on m2l2a)
  r_hzmReflectRooms   -1   auto (on): rooms behind the glass; 0 off. Live.
  r_hzmReflectRoomsLit 0.3 share of rooms with the lamp on when it is dark outside, r_hzmReflectRoomsLamp 0.6 its brightness
  r_hzmReflectRoomsDay 4.5 how much of the outside light reaches into a room
  r_hzmReflectGlass   0.6  reflection strength of glass seen head-on, r_hzmReflectGrazing 0.4 added at a grazing angle
  r_hzmReflectMetal   0.85 strength on everything that is not glass
  r_hzmReflectProbe   1.2  brightness of a probe picture against the live scene (by eye against the planar view of the
                           same pane on m5l1b: head-on the baked cube reads darker, at a grazing angle 1.7 washed out)
  r_hzmReflectRadius  600  the proxy sphere the probe picture is assumed to lie on (parallax); live
  r_hzmReflectLod     0    cubemap mip (blur) the probes are read at
  r_hzmReflectDist    320  the planar view's cut-off: nearest pane farther than this = no view
  r_hzmReflectDbg     bits: 1 log panes / probes / the pane choice, 2 one ^~^~^ HZMREFLECT perf line a second (mean frame
                      interval), 4 planar view without the oblique clip, 8 without the mirror cull flip, 16 without the
                      player's body, 32 multiply by the pane's lightmap, 64 rooms alone and bright (red = glass or metal
                      with no room, green = a pane the shader could not size), 128 opposite cube lookup
===========================================================================
*/

#include "tr_local.h"
#include "tr_fbo.h"
#include "../renderercommon/hzm_waterwet.h"

qboolean R_CheckFBO( const FBO_t *fbo );                                          // tr_fbo.c (no header declares these)
FBO_t   *FBO_Create( const char *name, int width, int height );
void     FBO_CreateBuffer( FBO_t *fbo, int format, int index, int multisample );
extern int hzmPlanarNoOblique;                                                     // tr_hzm_water.c, read by R_SetupProjectionZ

#define HZM_REFL_MAX_PANES  2048
#define HZM_REFL_GLASS      1
#define HZM_REFL_METAL      2
#define HZM_REFL_PROBEMASK  1023        // msurface_t.cubemapIndex: the probe + 1 ...
#define HZM_REFL_ROOM       1024        // ... and this bit: a pane with nothing real behind it (rooms behind the glass)

typedef struct {
	vec3_t	normal;
	float	dist;
	vec3_t	mins, maxs;
} hzmPane_t;

static cvar_t *r_hzmReflect;
static cvar_t *r_hzmReflectProbes;
static cvar_t *r_hzmReflectGlass;
static cvar_t *r_hzmReflectGrazing;
static cvar_t *r_hzmReflectMetal;
static cvar_t *r_hzmReflectLod;
static cvar_t *r_hzmReflectDist;
static cvar_t *r_hzmReflectDbg;
static cvar_t *r_hzmReflectRadius;
static cvar_t *r_hzmReflectProbe;
static cvar_t *r_hzmReflectRooms;      // -1 auto (1): rooms behind glass that has nothing real behind it; 0 off. Live.
static cvar_t *r_hzmReflectRoomsLit;   // share of rooms with the lamp on when it is dark outside
static cvar_t *r_hzmReflectRoomsLamp;  // lamp brightness
static cvar_t *r_hzmReflectRoomsDay;   // how much of the outside light reaches into a room

static qboolean		s_mapOn;            // this map has probes baked for reflective surfaces
static hzmPane_t	s_panes[HZM_REFL_MAX_PANES];
static int			s_numPanes;
static int			s_curPane = -1;     // the pane the planar view is on
static int			s_switchTime;       // when it was chosen (the ease-in)
static qboolean		s_planarLive;       // the pane view was rendered THIS frame
static vec4_t		s_planarPlane;
static float		s_planarMix;
static float		s_planarCut;
static int			s_draws;            // reflect-stage batches drawn since the last perf line
qboolean			hzmReflNoBody;      // debug (r_hzmReflectDbg 16): the planar view without the player's own body

void R_HZM_ReflectRegister( void )
{
	r_hzmReflect        = ri.Cvar_Get( "r_hzmReflect", "-1", 0 );
	r_hzmReflectProbes  = ri.Cvar_Get( "r_hzmReflectProbes", "48", 0 );
	r_hzmReflectGlass   = ri.Cvar_Get( "r_hzmReflectGlass", "0.6", 0 );
	r_hzmReflectGrazing = ri.Cvar_Get( "r_hzmReflectGrazing", "0.4", 0 );
	r_hzmReflectMetal   = ri.Cvar_Get( "r_hzmReflectMetal", "0.85", 0 );
	r_hzmReflectLod     = ri.Cvar_Get( "r_hzmReflectLod", "0", 0 );
	r_hzmReflectDist    = ri.Cvar_Get( "r_hzmReflectDist", "320", 0 );
	r_hzmReflectDbg     = ri.Cvar_Get( "r_hzmReflectDbg", "0", 0 );
	r_hzmReflectRadius  = ri.Cvar_Get( "r_hzmReflectRadius", "600", 0 );
	r_hzmReflectProbe   = ri.Cvar_Get( "r_hzmReflectProbe", "1.2", 0 );
	r_hzmReflectRooms   = ri.Cvar_Get( "r_hzmReflectRooms", "-1", 0 );
	r_hzmReflectRoomsLit  = ri.Cvar_Get( "r_hzmReflectRoomsLit", "0.3", 0 );
	r_hzmReflectRoomsLamp = ri.Cvar_Get( "r_hzmReflectRoomsLamp", "0.6", 0 );
	r_hzmReflectRoomsDay  = ri.Cvar_Get( "r_hzmReflectRoomsDay", "4.5", 0 );
}

// [2026-12-03, user: "It should be on real plus you by default"] what -1 (AUTO, the seeded default) means: 2 = Real + You,
// so every profile still on -1 gets the mirrored pane view. cgame's mirror-only body (cg_modelanim.c) reads the same rule.
#define HZM_REFLECT_AUTO 2

int R_HZM_ReflectLevel( void )
{
	int v;

	if ( !r_hzmReflect || !glRefConfig.framebufferObject || !QGL_VERSION_ATLEAST( 3, 0 ) ) {
		return 0;
	}
	v = r_hzmReflect->integer;
	if ( v < 0 ) {
		v = HZM_REFLECT_AUTO;
	}
	return v > 2 ? 2 : v;
}

qboolean R_HZM_ReflectMapOn( void )
{
	return s_mapOn;
}

int R_HZM_ReflectProbeBudget( void )
{
	int n = r_hzmReflectProbes ? r_hzmReflectProbes->integer : 48;

	if ( n < 1 ) {
		n = 1;
	}
	return n > MAX_AUTO_CUBEMAPS ? MAX_AUTO_CUBEMAPS : n;
}

// 0 = not reflective; else HZM_REFL_GLASS / HZM_REFL_METAL
static int HZM_ReflectShaderKind( const shader_t *sh )
{
	const shaderStage_t	*st;
	char				low[MAX_QPATH];
	int					i;

	if ( !sh || sh->isSky || sh->numDeforms ) {
		return 0;
	}
	st = sh->stages[0];
	// a second bundle is fine: gl2 folds the retail window's next stage (its texture or the lightmap) into this one as
	// a `nextbundle` pair, and generic_fp applies it on top of whatever bundle 0 produced
	if ( !st || !st->active || st->bundle[0].tcGen != TCGEN_ENVIRONMENT_MAPPED ) {
		return 0;
	}
	if ( st->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS ) ) {
		return 0;       // a sheen laid OVER something: the real scene added on top would wash it out
	}
	for ( i = 0; i < MAX_QPATH - 1 && sh->name[i]; i++ ) {
		low[i] = (char)tolower( (unsigned char)sh->name[i] );
	}
	low[i] = 0;
	if ( strstr( low, "window" ) || strstr( low, "glass" ) || strstr( low, "win" ) || strstr( low, "pane" ) ) {
		return HZM_REFL_GLASS;
	}
	return HZM_REFL_METAL;
}

// centre, outward normal and bounds of a world surface; qfalse when it has no usable geometry
static qboolean HZM_ReflSurfGeom( const msurface_t *surf, vec3_t centre, vec3_t normal, vec3_t mins, vec3_t maxs,
                                  qboolean *planar )
{
	const srfBspSurface_t	*srf;
	vec3_t					vn, a, b, n;
	float					d, len;
	int						i;

	if ( !surf->data || ( *surf->data != SF_FACE && *surf->data != SF_GRID && *surf->data != SF_TRIANGLES ) ) {
		return qfalse;
	}
	srf = (const srfBspSurface_t *)surf->data;
	if ( srf->numVerts < 3 || srf->numIndexes < 3 || !srf->verts || !srf->indexes ) {
		return qfalse;
	}
	ClearBounds( mins, maxs );
	VectorClear( vn );
	for ( i = 0; i < srf->numVerts; i++ ) {
		vec3_t un;
		AddPointToBounds( srf->verts[i].xyz, mins, maxs );
		R_VaoUnpackNormal( un, srf->verts[i].normal );
		VectorAdd( vn, un, vn );
	}
	for ( i = 0; i < 3; i++ ) {
		centre[i] = 0.5f * ( mins[i] + maxs[i] );
	}
	VectorClear( n );
	for ( i = 0; i + 2 < srf->numIndexes; i += 3 ) {
		VectorSubtract( srf->verts[srf->indexes[i + 1]].xyz, srf->verts[srf->indexes[i]].xyz, a );
		VectorSubtract( srf->verts[srf->indexes[i + 2]].xyz, srf->verts[srf->indexes[i]].xyz, b );
		CrossProduct( a, b, n );
		len = VectorLength( n );
		if ( len > 0.01f ) {
			VectorScale( n, 1.0f / len, n );
			break;
		}
		VectorClear( n );
	}
	if ( VectorLength( n ) < 0.5f ) {
		return qfalse;
	}
	if ( DotProduct( n, vn ) < 0.0f ) {
		VectorNegate( n, n );       // the triangle winding says nothing reliable: the vertex normals name the lit side
	}
	VectorCopy( n, normal );
	d = DotProduct( n, srf->verts[srf->indexes[0]].xyz );
	*planar = qtrue;
	for ( i = 0; i < srf->numVerts; i++ ) {
		if ( fabs( DotProduct( n, srf->verts[i].xyz ) - d ) > 0.5f ) {
			*planar = qfalse;
			break;
		}
	}
	return qtrue;
}

/*
================
R_HZM_ReflectMapBegin - from RE_LoadWorldMap, before the probes are placed. qtrue: this map gets probes for its
reflective surfaces (the level is on, it is not Omaha, the cube target exists and at least one surface qualifies).
================
*/
qboolean R_HZM_ReflectMapBegin( world_t *w )
{
	int i, n = 0;

	s_mapOn = qfalse;
	s_numPanes = 0;
	s_curPane = -1;
	s_planarLive = qfalse;
	if ( !w || R_HZM_ReflectLevel() < 1 || !tr.renderCubeFbo || HZM_WaterWetOmahaMap( w->baseName ) ) {
		return qfalse;
	}
	for ( i = 0; i < w->numsurfaces; i++ ) {
		if ( HZM_ReflectShaderKind( w->surfaces[i].shader ) ) {
			n++;
		}
	}
	if ( r_hzmReflectDbg->integer & 1 ) {
		// why a shader with an env stage somewhere does not qualify (the first twelve)
		int shown = 0, s;
		for ( i = 0; i < w->numsurfaces && shown < 12; i++ ) {
			const shader_t *sh = w->surfaces[i].shader;
			if ( !sh || HZM_ReflectShaderKind( sh ) ) {
				continue;
			}
			for ( s = 0; s < MAX_SHADER_STAGES && sh->stages[s]; s++ ) {
				if ( sh->stages[s]->bundle[0].tcGen == TCGEN_ENVIRONMENT_MAPPED || sh->stages[s]->bundle[1].tcGen == TCGEN_ENVIRONMENT_MAPPED ) {
					ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT skip %s: env in stage %d, stage0 tcGen %d active %d bits 0x%x b1 %d deforms %d\n",
					           sh->name, s, sh->stages[0]->bundle[0].tcGen, sh->stages[0]->active,
					           (unsigned)( sh->stages[0]->stateBits & ( GLS_SRCBLEND_BITS | GLS_DSTBLEND_BITS ) ),
					           sh->stages[0]->bundle[1].image[0] ? 1 : 0, sh->numDeforms );
					shown++;
					break;
				}
			}
		}
	}
	if ( !n ) {
		ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT map %s surfaces 0: no probes\n", w->baseName );
		return qfalse;
	}
	s_mapOn = qtrue;
	return qtrue;
}

/*
================
R_HZM_ReflectFilterNodes - from R_PlaceCubemapsAuto after the pathnodes are read, only when the probes exist for this
feature alone (r_cubeMapping 0). Keeps the pathnodes that are the nearest one in front of some reflective surface, so
the budget goes where a reflection is seen. Fewer than two such nodes: the list is left whole.
================
*/
int R_HZM_ReflectFilterNodes( world_t *w, vec3_t *nodes, int numNodes )
{
	byte	*mark;
	int		i, j, kept = 0;

	if ( !s_mapOn || !w || numNodes < 2 ) {
		return numNodes;
	}
	mark = ri.Hunk_AllocateTempMemory( numNodes );
	if ( !mark ) {
		return numNodes;
	}
	Com_Memset( mark, 0, numNodes );
	for ( i = 0; i < w->numsurfaces; i++ ) {
		vec3_t		centre, normal, mins, maxs, d;
		qboolean	planar;
		float		best = 900.0f * 900.0f, bestAny = 1.0e30f, dd;
		int			bi = -1, ba = -1;

		if ( !HZM_ReflectShaderKind( w->surfaces[i].shader )
		     || !HZM_ReflSurfGeom( &w->surfaces[i], centre, normal, mins, maxs, &planar ) ) {
			continue;
		}
		for ( j = 0; j < numNodes; j++ ) {
			VectorSubtract( nodes[j], centre, d );
			d[2] += 48.0f;                              // the probe sits 48 above its node
			dd = DotProduct( d, d );
			if ( dd < bestAny ) {
				bestAny = dd;
				ba = j;
			}
			if ( dd < best && DotProduct( d, normal ) > 8.0f ) {
				best = dd;
				bi = j;
			}
		}
		if ( bi < 0 ) {
			bi = ba;
		}
		if ( bi >= 0 ) {
			mark[bi] = 1;
		}
	}
	for ( j = 0; j < numNodes; j++ ) {
		if ( mark[j] ) {
			kept++;
		}
	}
	if ( kept >= 2 ) {
		kept = 0;
		for ( j = 0; j < numNodes; j++ ) {
			if ( mark[j] ) {
				VectorCopy( nodes[j], nodes[kept] );
				kept++;
			}
		}
		numNodes = kept;
	}
	ri.Hunk_FreeTempMemory( mark );
	return numNodes;
}

static void HZM_ReflectEnsurePlanarFbo( void )
{
	int w, h, fmt;

	if ( ( tr.hzmPlanarFbo && tr.hzmPlanarImage ) || !glRefConfig.framebufferObject || !tr.renderImage ) {
		return;     // the water pass made it (a COLD map earlier in this renderer instance), or it cannot exist
	}
	w = MAX( 256, tr.renderImage->width / 2 );
	h = MAX( 144, tr.renderImage->height / 2 );
	fmt = ( r_hdr->integer && glRefConfig.textureFloat ) ? GL_RGBA16F_ARB : GL_RGBA8;
	tr.hzmPlanarImage = R_CreateImage( "*hzmPlanar", NULL, w, h, IMGTYPE_COLORALPHA,
	                                   IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, fmt );
	tr.hzmPlanarFbo = FBO_Create( "_hzmPlanar", w, h );
	FBO_AttachImage( tr.hzmPlanarFbo, tr.hzmPlanarImage, GL_COLOR_ATTACHMENT0, 0 );
	FBO_CreateBuffer( tr.hzmPlanarFbo, GL_DEPTH_COMPONENT24, 0, 0 );
	if ( !R_CheckFBO( tr.hzmPlanarFbo ) ) {
		ri.Printf( PRINT_WARNING, "WARNING: hzm reflect planar FBO incomplete; probes only\n" );
		tr.hzmPlanarFbo = NULL;
		tr.hzmPlanarImage = NULL;
	}
}

/*
================
R_HZM_ReflectAssign - from RE_LoadWorldMap once the probes are placed: every reflective world surface gets the nearest
probe on its own side of its plane (a window pane inside a room must not show the street behind its wall), its shader
is tagged, and the flat glass ones are listed as planar-view candidates.
================
*/
void R_HZM_ReflectAssign( world_t *w )
{
	int i, j, nSurf = 0, nShader = 0, nRoom = 0;

	if ( !s_mapOn || !w || !tr.numCubemaps ) {
		s_mapOn = qfalse;
		return;
	}
	for ( i = 0; i < w->numsurfaces; i++ ) {
		msurface_t	*surf = &w->surfaces[i];
		vec3_t		centre, normal, mins, maxs, d;
		qboolean	planar;
		float		best = 1.0e30f, bestAny = 1.0e30f, dd, ext;
		int			bi = -1, ba = -1, kind;

		kind = HZM_ReflectShaderKind( surf->shader );
		if ( !kind || !HZM_ReflSurfGeom( surf, centre, normal, mins, maxs, &planar ) ) {
			continue;
		}
		for ( j = 0; j < tr.numCubemaps; j++ ) {
			VectorSubtract( tr.cubemaps[j].origin, centre, d );
			dd = DotProduct( d, d );
			if ( dd < bestAny ) {
				bestAny = dd;
				ba = j;
			}
			if ( dd < best && DotProduct( d, normal ) > 8.0f ) {
				best = dd;
				bi = j;
			}
		}
		if ( bi < 0 ) {
			bi = ba;
		}
		if ( bi < 0 ) {
			continue;
		}
		surf->cubemapIndex = bi + 1;
		// rooms: every flat, upright glass pane. Its first stage is opaque, so nothing real is ever seen through it, whatever
		// lies behind (two tests of "is there a real room behind" were tried and dropped, 2026-11-11: the BSP leaf behind the
		// pane is the street leaf where walls are detail brushes, and a collision trace finds the hollow inside of a house
		// nobody can enter). Never with r_cubeMapping on (lightall indexes tr.cubemaps with the raw value there).
		if ( kind == HZM_REFL_GLASS && planar && !r_cubeMapping->integer && fabs( normal[2] ) < 0.3f ) {
			surf->cubemapIndex |= HZM_REFL_ROOM;
			nRoom++;
		}
		if ( !surf->shader->hzmReflect ) {
			nShader++;
		}
		surf->shader->hzmReflect = kind;
		nSurf++;
		ext = MAX( maxs[0] - mins[0], MAX( maxs[1] - mins[1], maxs[2] - mins[2] ) );
		if ( ( r_hzmReflectDbg->integer & 1 ) && kind == HZM_REFL_METAL && ext >= 96.0f ) {
			ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT metalinfo c %.0f %.0f %.0f n %.2f %.2f %.2f ext %.0f probe %d %s\n", centre[0],
			           centre[1], centre[2], normal[0], normal[1], normal[2], ext, bi, surf->shader->name );
		}
		if ( kind == HZM_REFL_GLASS && planar && ext >= 24.0f && s_numPanes < HZM_REFL_MAX_PANES ) {
			hzmPane_t *p = &s_panes[s_numPanes++];
			VectorCopy( normal, p->normal );
			p->dist = DotProduct( normal, centre );
			VectorCopy( mins, p->mins );
			VectorCopy( maxs, p->maxs );
			if ( ( r_hzmReflectDbg->integer & 1 ) && ext >= 64.0f ) {
				ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT paneinfo %d c %.0f %.0f %.0f n %.2f %.2f %.2f ext %.0f probe %d %s\n", s_numPanes - 1,
				           centre[0], centre[1], centre[2], normal[0], normal[1], normal[2], ext, bi, surf->shader->name );
			}
		}
	}
	if ( !nSurf ) {
		s_mapOn = qfalse;
	}
	if ( ( r_hzmReflectDbg->integer & 1 ) ) {
		for ( j = 0; j < tr.numCubemaps; j++ ) {
			ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT probe %d at %.0f %.0f %.0f\n", j, tr.cubemaps[j].origin[0],
			           tr.cubemaps[j].origin[1], tr.cubemaps[j].origin[2] );
		}
	}
	HZM_ReflectEnsurePlanarFbo();
	ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT map %s surfaces %d shaders %d panes %d rooms %d probes %d size %d planarfbo %d\n",
	           w->baseName, nSurf, nShader, s_numPanes, nRoom, tr.numCubemaps, r_cubemapSize->integer, tr.hzmPlanarFbo ? 1 : 0 );
}

void R_HZM_ReflectMapEnd( void )
{
	s_mapOn = qfalse;
	s_numPanes = 0;
	s_curPane = -1;
	s_planarLive = qfalse;
}

/*
================
RB_HZM_ReflectStage - back end, RB_IterateStagesGeneric: qtrue = draw this stage with tr.hzmReflectShader
================
*/
qboolean RB_HZM_ReflectStage( const shaderCommands_t *input, const shaderStage_t *pStage, int stage )
{
	int probe = input->cubemapIndex & HZM_REFL_PROBEMASK;

	if ( !s_mapOn || stage != 0 || !probe || !input->shader->hzmReflect || !tr.hzmReflectShader.program ) {
		return qfalse;
	}
	if ( backEnd.currentEntity != &tr.worldEntity || backEnd.depthFill || backEnd.projection2D || input->fogNum
	     || glState.vertexAnimation || glState.boneAnimation || r_lightmap->integer
	     || pStage->bundle[0].tcGen != TCGEN_ENVIRONMENT_MAPPED || input->shader->numDeforms
	     || probe > tr.numCubemaps || !tr.cubemaps[probe - 1].image
	     || ( backEnd.viewParms.flags & ( VPF_HZMPLANAR | VPF_SHADOWMAP | VPF_DEPTHSHADOW ) )
	     || ( tr.renderCubeFbo && ( backEnd.viewParms.targetFbo == tr.renderCubeFbo || glState.currentFBO == tr.renderCubeFbo ) )
	     || R_HZM_ReflectLevel() < 1 ) {
		return qfalse;
	}
	return qtrue;
}

void RB_HZM_ReflectUniforms( shaderProgram_t *sp, const shaderCommands_t *input, const shaderStage_t *pStage )
{
	const cubemap_t	*cubemap = &tr.cubemaps[( input->cubemapIndex & HZM_REFL_PROBEMASK ) - 1];
	vec4_t			v, r0, r1, r2;
	qboolean		glass = ( input->shader->hzmReflect == HZM_REFL_GLASS ) ? qtrue : qfalse;
	qboolean		planar;

	s_draws++;
	if ( pStage->glslShaderGroup == tr.lightallShader ) {
		// a stage gl2 collapsed into lightall (env picture + lightmap): the lightall path bound the lightmap on TB_LIGHTMAP
		// and set none of the generic program's second-bundle uniforms.
		vec4_t st0, st1;
		int    k;
		VectorSet4( st0, 1.0f, 0.0f, 0.0f, 0.0f );
		VectorSet4( st1, 0.0f, 1.0f, 0.0f, 0.0f );
		for ( k = 0; k < 8; k++ ) {
			GLSL_SetUniformVec4( sp, UNIFORM_TEXTURE1MATRIX0 + k, ( k & 1 ) ? st1 : st0 );
		}
		GLSL_SetUniformInt( sp, UNIFORM_TEXTURE1TCGEN, TCGEN_LIGHTMAP );
		// r_hzmReflectDbg 32 = multiply by the pane's own lightmap as retail did with its fixed picture. Not by default: the
		// probe already holds the reflected scene AS LIT, and a second lighting term made the glass five times too dark.
		GLSL_SetUniformInt( sp, UNIFORM_TEXTURE1ENV,
		                    ( ( r_hzmReflectDbg->integer & 32 ) && pStage->bundle[TB_LIGHTMAP].image[0] ) ? 1 : 0 );
	}
	GL_BindToTMU( cubemap->image, TB_CUBEMAP );
	VectorSubtract( cubemap->origin, backEnd.viewParms.or.origin, v );
	v[3] = 1.0f;
	VectorScale4( v, 1.0f / MAX( 64.0f, r_hzmReflectRadius->value ), v );     // the proxy sphere (live), not the probe's own radius
	GLSL_SetUniformVec4( sp, UNIFORM_CUBEMAPINFO, v );

	// the planar picture belongs to the main view only (it was rendered from that camera, mirrored)
	planar = ( glass && s_planarLive && tr.hzmPlanarImage && !backEnd.viewParms.targetFbo && !backEnd.viewParms.isPortal
	           && !backEnd.viewParms.isPortalSky ) ? qtrue : qfalse;
	GL_BindToTMU( planar ? tr.hzmPlanarImage : tr.whiteImage, TB_HZMPLANAR );
	r0[0] = glass ? r_hzmReflectGlass->value : r_hzmReflectMetal->value;
	r0[1] = glass ? r_hzmReflectGrazing->value : 0.0f;
	r0[2] = r_hzmReflectLod->value;
	r0[3] = planar ? s_planarMix : 0.0f;
	Vector4Copy( s_planarPlane, r1 );
	r2[0] = 1.0f / MAX( 1, backEnd.viewParms.viewportWidth );
	r2[1] = 1.0f / MAX( 1, backEnd.viewParms.viewportHeight );
	r2[2] = 0.6f * s_planarCut;                             // the planar picture fades into the probe over the last 40 %
	r2[3] = 1.0f / MAX( 1.0f, 0.4f * s_planarCut );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMREFL0, r0 );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMREFL1, r1 );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMREFL2, r2 );
	VectorSet4( r2, r_hzmReflectProbe->value, ( r_hzmReflectDbg->integer & 128 ) ? 1.0f : 0.0f,
	            ( r_hzmReflectDbg->integer & 64 ) ? 1.0f : 0.0f, 0.0f );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMREFL3, r2 );
	VectorSet4( r2, ( glass && ( input->cubemapIndex & HZM_REFL_ROOM ) && r_hzmReflectRooms->integer ) ? 1.0f : 0.0f,
	            r_hzmReflectRoomsLit->value, r_hzmReflectRoomsLamp->value, r_hzmReflectRoomsDay->value );
	GLSL_SetUniformVec4( sp, UNIFORM_HZMREFL4, r2 );
}

// R_inPVS (tr_world.c) dereferences whatever ri.CM_ClusterPVS returns, and that crashed the client on the first frame a
// pane was in range (2026-11-11). The renderer's own vis data, with every doubtful case counted as visible.
static qboolean HZM_ReflInPVS( const vec3_t p1, const vec3_t p2 )
{
	const mnode_t	*a, *b;
	const byte		*vis;

	if ( !tr.world || !tr.world->vis ) {
		return qtrue;
	}
	a = R_PointInLeaf( p1 );
	b = R_PointInLeaf( p2 );
	if ( a->cluster < 0 || a->cluster >= tr.world->numClusters || b->cluster < 0 || b->cluster >= tr.world->numClusters ) {
		return qtrue;
	}
	vis = tr.world->vis + a->cluster * tr.world->clusterBytes;
	return ( vis[b->cluster >> 3] & ( 1 << ( b->cluster & 7 ) ) ) ? qtrue : qfalse;
}

qboolean R_HZM_ReflectPlanarTaken( void )
{
	return s_planarLive;
}

static void HZM_ReflectPerf( int level )
{
	static int s_t0, s_frames;
	int now = ri.Milliseconds();

	if ( !r_hzmReflectDbg || !( r_hzmReflectDbg->integer & 2 ) ) {
		s_frames = 0;
		return;
	}
	if ( !s_frames ) {
		s_t0 = now;
	}
	s_frames++;
	if ( now - s_t0 >= 1000 ) {
		ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT perf level %d planar %d pane %d draws %d frames %d mean %.3f ms\n", level,
		           ( s_planarLive || tr.hzmPlanarLive ) ? 1 : 0, s_curPane, s_draws, s_frames - 1,
		           (float)( now - s_t0 ) / (float)( s_frames - 1 ) );
		s_frames = 0;
		s_draws = 0;
	}
}

/*
================
R_HZM_ReflectPlanarView - front end, from RE_RenderScene before the water's planar view and the main view. Level 2
only: picks the nearest flat pane the camera faces inside the cut-off and renders the scene mirrored through its plane
into tr.hzmPlanarFbo. One view a frame: when it renders, the water's planar view is skipped (R_HZM_ReflectPlanarTaken).
================
*/
void R_HZM_ReflectPlanarView( viewParms_t *mainParms, const refdef_t *fd )
{
	viewParms_t	pp;
	hzmPane_t	*p;
	float		cut, bestD;
	int			i, best = -1, level = R_HZM_ReflectLevel(), oldNoOblique, now;

	HZM_ReflectPerf( level );       // reads last frame's state
	s_planarLive = qfalse;
	if ( !s_mapOn || level < 2 || !s_numPanes || !tr.hzmPlanarFbo || !tr.hzmPlanarImage || tr.hzmOmahaWorld ) {
		s_curPane = -1;
		return;
	}
	if ( ( fd->rdflags & RDF_NOWORLDMODEL ) || mainParms->isPortal || mainParms->isPortalSky || mainParms->targetFbo
	     || ( mainParms->flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW ) ) ) {
		return;
	}
	cut = r_hzmReflectDist->value;
	if ( cut < 32.0f ) {
		cut = 32.0f;
	}
	bestD = cut;
	for ( i = 0; i < s_numPanes; i++ ) {
		vec3_t	q, d;
		float	side, dist, len;
		int		k;

		p = &s_panes[i];
		side = DotProduct( p->normal, fd->vieworg ) - p->dist;
		if ( side < 4.0f || side >= cut ) {
			continue;
		}
		for ( k = 0; k < 3; k++ ) {
			q[k] = fd->vieworg[k] < p->mins[k] ? p->mins[k] : ( fd->vieworg[k] > p->maxs[k] ? p->maxs[k] : fd->vieworg[k] );
		}
		VectorSubtract( q, fd->vieworg, d );
		len = VectorLength( d );
		if ( len >= cut ) {
			continue;
		}
		if ( len > 32.0f && DotProduct( d, fd->viewaxis[0] ) < 0.2f * len ) {
			continue;       // beside or behind the camera
		}
		dist = ( i == s_curPane ) ? len * 0.75f : len;      // the pane already shown keeps the view until another is clearly nearer
		if ( dist < bestD ) {
			bestD = dist;
			best = i;
		}
	}
	if ( best < 0 ) {
		s_curPane = -1;
		return;
	}
	p = &s_panes[best];
	{
		vec3_t c;
		for ( i = 0; i < 3; i++ ) {
			c[i] = 0.5f * ( p->mins[i] + p->maxs[i] ) + 8.0f * p->normal[i];
		}
		if ( !HZM_ReflInPVS( fd->vieworg, c ) ) {
			s_curPane = -1;
			return;     // the nearest pane is behind a wall: no view at all this frame (never the second nearest: no ping-pong)
		}
	}
	now = ri.Milliseconds();
	if ( best != s_curPane ) {
		// a pane on the plane already shown takes over without a fade: the picture is the same one
		if ( s_curPane < 0 || DotProduct( p->normal, s_panes[s_curPane].normal ) < 0.999f
		     || fabs( p->dist - s_panes[s_curPane].dist ) > 1.0f ) {
			s_switchTime = now;
		}
		s_curPane = best;
		if ( ( r_hzmReflectDbg->integer & 1 ) ) {
			ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT pane %d n %.2f %.2f %.2f d %.0f at %.0f u\n", best, p->normal[0], p->normal[1],
			           p->normal[2], p->dist, bestD );
		}
	}
	s_planarMix = ( now - s_switchTime ) / 250.0f;
	if ( s_planarMix > 1.0f ) {
		s_planarMix = 1.0f;
	}
	s_planarCut = cut;
	VectorCopy( p->normal, s_planarPlane );
	s_planarPlane[3] = p->dist;

	pp = *mainParms;
	pp.viewportX = 0;
	pp.viewportY = 0;
	pp.viewportWidth = tr.hzmPlanarFbo->width;
	pp.viewportHeight = tr.hzmPlanarFbo->height;
	pp.isPortal = qfalse;       // MOHAA reads isPortal as the portal sky and drops the entities (bug-4273)
	pp.isMirror = ( r_hzmReflectDbg->integer & 8 ) ? qfalse : qtrue;
	pp.flags = VPF_NOVIEWMODEL | VPF_NOCUBEMAPS | VPF_HZMPLANAR;
	VectorCopy( fd->vieworg, pp.pvsOrigin );
	VectorMA( fd->vieworg, -2.0f * ( DotProduct( p->normal, fd->vieworg ) - p->dist ), p->normal, pp.or.origin );
	for ( i = 0; i < 3; i++ ) {
		VectorMA( fd->viewaxis[i], -2.0f * DotProduct( p->normal, fd->viewaxis[i] ), p->normal, pp.or.axis[i] );
	}
	// the oblique near plane (R_SetupProjectionZ): the normal points AWAY from the mirrored camera, toward the side that is
	// kept - the Q3 mirror convention (R_MirrorViewBySurface). Half a unit in front of the glass so the pane and the wall
	// it sits in are cut with everything behind them.
	Com_Memset( &pp.portalPlane, 0, sizeof( pp.portalPlane ) );
	VectorCopy( p->normal, pp.portalPlane.normal );
	pp.portalPlane.dist = p->dist + 0.5f;
	pp.targetFbo = tr.hzmPlanarFbo;
	pp.targetFboLayer = 0;
	pp.targetFboCubemapIndex = 0;
	oldNoOblique = hzmPlanarNoOblique;
	hzmPlanarNoOblique = ( r_hzmReflectDbg->integer & 4 ) ? 1 : 0;
	hzmReflNoBody = ( r_hzmReflectDbg->integer & 16 ) ? qtrue : qfalse;
	if ( r_hzmReflectDbg->integer & 1 ) {
		ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT planar view begin\n" );
	}
	R_RenderView( &pp );
	if ( r_hzmReflectDbg->integer & 1 ) {
		ri.Printf( PRINT_ALL, "^~^~^ HZMREFLECT planar view end\n" );
	}
	hzmPlanarNoOblique = oldNoOblique;
	s_planarLive = qtrue;
}
