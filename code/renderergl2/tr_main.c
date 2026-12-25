/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Quake III Arena source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Quake III Arena source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/
// tr_main.c -- main control flow for each frame

#include "tr_local.h"
extern int hzmPlanarNoOblique;     // tr_hzm_water.c (planar debug)

#include <string.h> // memcpy

trGlobals_t		tr;

static float	s_flipMatrix[16] = {
	// convert from our coordinate system (looking down X)
	// to OpenGL's coordinate system (looking down -Z)
	0, 0, -1, 0,
	-1, 0, 0, 0,
	0, 1, 0, 0,
	0, 0, 0, 1
};


refimport_t	ri;

// entities that will have procedurally generated surfaces will just
// point at this for their sorting surface
surfaceType_t	entitySurface = SF_ENTITY;

/*
================
R_CompareVert
================
*/
qboolean R_CompareVert(srfVert_t * v1, srfVert_t * v2, qboolean checkST)
{
	int             i;

	for(i = 0; i < 3; i++)
	{
		if(floor(v1->xyz[i] + 0.1) != floor(v2->xyz[i] + 0.1))
		{
			return qfalse;
		}

		if(checkST && ((v1->st[0] != v2->st[0]) || (v1->st[1] != v2->st[1])))
		{
			return qfalse;
		}
	}

	return qtrue;
}

/*
=============
R_CalcTexDirs

Lengyel, Eric. �Computing Tangent Space Basis Vectors for an Arbitrary Mesh�. Terathon Software 3D Graphics Library, 2001. http://www.terathon.com/code/tangent.html
=============
*/
void R_CalcTexDirs(vec3_t sdir, vec3_t tdir, const vec3_t v1, const vec3_t v2,
				   const vec3_t v3, const vec2_t w1, const vec2_t w2, const vec2_t w3)
{
	float			x1, x2, y1, y2, z1, z2;
	float			s1, s2, t1, t2, r;

	x1 = v2[0] - v1[0];
	x2 = v3[0] - v1[0];
	y1 = v2[1] - v1[1];
	y2 = v3[1] - v1[1];
	z1 = v2[2] - v1[2];
	z2 = v3[2] - v1[2];

	s1 = w2[0] - w1[0];
	s2 = w3[0] - w1[0];
	t1 = w2[1] - w1[1];
	t2 = w3[1] - w1[1];

	r = s1 * t2 - s2 * t1;
	if (r) r = 1.0f / r;

	VectorSet(sdir, (t2 * x1 - t1 * x2) * r, (t2 * y1 - t1 * y2) * r, (t2 * z1 - t1 * z2) * r);
	VectorSet(tdir, (s1 * x2 - s2 * x1) * r, (s1 * y2 - s2 * y1) * r, (s1 * z2 - s2 * z1) * r);
}

/*
=============
R_CalcTangentSpace

Lengyel, Eric. �Computing Tangent Space Basis Vectors for an Arbitrary Mesh�. Terathon Software 3D Graphics Library, 2001. http://www.terathon.com/code/tangent.html
=============
*/
vec_t R_CalcTangentSpace(vec3_t tangent, vec3_t bitangent, const vec3_t normal, const vec3_t sdir, const vec3_t tdir)
{
	vec3_t n_cross_t;
	vec_t n_dot_t, handedness;

	// Gram-Schmidt orthogonalize
	n_dot_t = DotProduct(normal, sdir);
	VectorMA(sdir, -n_dot_t, normal, tangent);
	VectorNormalize(tangent);

	// Calculate handedness
	CrossProduct(normal, sdir, n_cross_t);
	handedness = (DotProduct(n_cross_t, tdir) < 0.0f) ? -1.0f : 1.0f;

	// Calculate orthogonal bitangent, if necessary
	if (bitangent)
		CrossProduct(normal, tangent, bitangent);

	return handedness;
}

qboolean R_CalcTangentVectors(srfVert_t * dv[3])
{
	int             i;
	float           bb, s, t;
	vec3_t          bary;


	/* calculate barycentric basis for the triangle */
	bb = (dv[1]->st[0] - dv[0]->st[0]) * (dv[2]->st[1] - dv[0]->st[1]) - (dv[2]->st[0] - dv[0]->st[0]) * (dv[1]->st[1] - dv[0]->st[1]);
	if(fabs(bb) < 0.00000001f)
		return qfalse;

	/* do each vertex */
	for(i = 0; i < 3; i++)
	{
		vec4_t tangent;
		vec3_t normal, bitangent, nxt;

		// calculate s tangent vector
		s = dv[i]->st[0] + 10.0f;
		t = dv[i]->st[1];
		bary[0] = ((dv[1]->st[0] - s) * (dv[2]->st[1] - t) - (dv[2]->st[0] - s) * (dv[1]->st[1] - t)) / bb;
		bary[1] = ((dv[2]->st[0] - s) * (dv[0]->st[1] - t) - (dv[0]->st[0] - s) * (dv[2]->st[1] - t)) / bb;
		bary[2] = ((dv[0]->st[0] - s) * (dv[1]->st[1] - t) - (dv[1]->st[0] - s) * (dv[0]->st[1] - t)) / bb;

		tangent[0] = bary[0] * dv[0]->xyz[0] + bary[1] * dv[1]->xyz[0] + bary[2] * dv[2]->xyz[0];
		tangent[1] = bary[0] * dv[0]->xyz[1] + bary[1] * dv[1]->xyz[1] + bary[2] * dv[2]->xyz[1];
		tangent[2] = bary[0] * dv[0]->xyz[2] + bary[1] * dv[1]->xyz[2] + bary[2] * dv[2]->xyz[2];

		VectorSubtract(tangent, dv[i]->xyz, tangent);
		VectorNormalize(tangent);

		// calculate t tangent vector
		s = dv[i]->st[0];
		t = dv[i]->st[1] + 10.0f;
		bary[0] = ((dv[1]->st[0] - s) * (dv[2]->st[1] - t) - (dv[2]->st[0] - s) * (dv[1]->st[1] - t)) / bb;
		bary[1] = ((dv[2]->st[0] - s) * (dv[0]->st[1] - t) - (dv[0]->st[0] - s) * (dv[2]->st[1] - t)) / bb;
		bary[2] = ((dv[0]->st[0] - s) * (dv[1]->st[1] - t) - (dv[1]->st[0] - s) * (dv[0]->st[1] - t)) / bb;

		bitangent[0] = bary[0] * dv[0]->xyz[0] + bary[1] * dv[1]->xyz[0] + bary[2] * dv[2]->xyz[0];
		bitangent[1] = bary[0] * dv[0]->xyz[1] + bary[1] * dv[1]->xyz[1] + bary[2] * dv[2]->xyz[1];
		bitangent[2] = bary[0] * dv[0]->xyz[2] + bary[1] * dv[1]->xyz[2] + bary[2] * dv[2]->xyz[2];

		VectorSubtract(bitangent, dv[i]->xyz, bitangent);
		VectorNormalize(bitangent);

		// store bitangent handedness
		R_VaoUnpackNormal(normal, dv[i]->normal);
		CrossProduct(normal, tangent, nxt);
		tangent[3] = (DotProduct(nxt, bitangent) < 0.0f) ? -1.0f : 1.0f;

		R_VaoPackTangent(dv[i]->tangent, tangent);

		// debug code
		//% Sys_FPrintf( SYS_VRB, "%d S: (%f %f %f) T: (%f %f %f)\n", i,
		//%     stv[ i ][ 0 ], stv[ i ][ 1 ], stv[ i ][ 2 ], ttv[ i ][ 0 ], ttv[ i ][ 1 ], ttv[ i ][ 2 ] );
	}

	return qtrue;
}


/*
=================
R_CullLocalBox

Returns CULL_IN, CULL_CLIP, or CULL_OUT
=================
*/
int R_CullLocalBox(vec3_t localBounds[2]) {
#if 0
	int		i, j;
	vec3_t	transformed[8];
	float	dists[8];
	vec3_t	v;
	cplane_t	*frust;
	int			anyBack;
	int			front, back;

	if ( r_nocull->integer ) {
		return CULL_CLIP;
	}

	// transform into world space
	for (i = 0 ; i < 8 ; i++) {
		v[0] = bounds[i&1][0];
		v[1] = bounds[(i>>1)&1][1];
		v[2] = bounds[(i>>2)&1][2];

		VectorCopy( tr.or.origin, transformed[i] );
		VectorMA( transformed[i], v[0], tr.or.axis[0], transformed[i] );
		VectorMA( transformed[i], v[1], tr.or.axis[1], transformed[i] );
		VectorMA( transformed[i], v[2], tr.or.axis[2], transformed[i] );
	}

	// check against frustum planes
	anyBack = 0;
	for (i = 0 ; i < 4 ; i++) {
		frust = &tr.viewParms.frustum[i];

		front = back = 0;
		for (j = 0 ; j < 8 ; j++) {
			dists[j] = DotProduct(transformed[j], frust->normal);
			if ( dists[j] > frust->dist ) {
				front = 1;
				if ( back ) {
					break;		// a point is in front
				}
			} else {
				back = 1;
			}
		}
		if ( !front ) {
			// all points were behind one of the planes
			return CULL_OUT;
		}
		anyBack |= back;
	}

	if ( !anyBack ) {
		return CULL_IN;		// completely inside frustum
	}

	return CULL_CLIP;		// partially clipped
#else
	int             j;
	vec3_t          transformed;
	vec3_t          v;
	vec3_t          worldBounds[2];

	if(r_nocull->integer)
	{
		return CULL_CLIP;
	}

	// transform into world space
	ClearBounds(worldBounds[0], worldBounds[1]);

	for(j = 0; j < 8; j++)
	{
		v[0] = localBounds[j & 1][0];
		v[1] = localBounds[(j >> 1) & 1][1];
		v[2] = localBounds[(j >> 2) & 1][2];

		R_LocalPointToWorld(v, transformed);

		AddPointToBounds(transformed, worldBounds[0], worldBounds[1]);
	}

	return R_CullBox(worldBounds);
#endif
}

/*
=================
R_CullBox

Returns CULL_IN, CULL_CLIP, or CULL_OUT
=================
*/
int R_CullBox(vec3_t worldBounds[2]) {
	int             i;
	cplane_t       *frust;
	qboolean        anyClip;
	int             r, numPlanes;

	numPlanes = (tr.viewParms.flags & VPF_FARPLANEFRUSTUM) ? 5 : 4;

	// check against frustum planes
	anyClip = qfalse;
	for(i = 0; i < numPlanes; i++)
	{
		frust = &tr.viewParms.frustum[i];

		r = BoxOnPlaneSide(worldBounds[0], worldBounds[1], frust);

		if(r == 2)
		{
			// completely outside frustum
			return CULL_OUT;
		}
		if(r == 3)
		{
			anyClip = qtrue;
		}
	}

	if(!anyClip)
	{
		// completely inside frustum
		return CULL_IN;
	}

	// partially clipped
	return CULL_CLIP;
}

/*
** R_CullLocalPointAndRadius
*/
int R_CullLocalPointAndRadius( const vec3_t pt, float radius )
{
	vec3_t transformed;

	R_LocalPointToWorld( pt, transformed );

	return R_CullPointAndRadius( transformed, radius );
}

/*
** R_CullPointAndRadius
*/
int R_CullPointAndRadiusEx( const vec3_t pt, float radius, const cplane_t* frustum, int numPlanes )
{
	int		i;
	float	dist;
	const cplane_t	*frust;
	qboolean mightBeClipped = qfalse;

	if ( r_nocull->integer ) {
		return CULL_CLIP;
	}

	// check against frustum planes
	for (i = 0 ; i < numPlanes ; i++) 
	{
		frust = &frustum[i];

		dist = DotProduct( pt, frust->normal) - frust->dist;
		if ( dist < -radius )
		{
			return CULL_OUT;
		}
		else if ( dist <= radius ) 
		{
			mightBeClipped = qtrue;
		}
	}

	if ( mightBeClipped )
	{
		return CULL_CLIP;
	}

	return CULL_IN;		// completely inside frustum
}

/*
** R_CullPointAndRadius
*/
int R_CullPointAndRadius( const vec3_t pt, float radius )
{
	return R_CullPointAndRadiusEx(pt, radius, tr.viewParms.frustum, (tr.viewParms.flags & VPF_FARPLANEFRUSTUM) ? 5 : 4);
}

/*
** R_CharShadowsActive
**
** HZM gl2 real character shadows. Single source of truth for "the r_charShadows feature
** is live this frame". Everything the feature changes is gated on this, so r_charShadows 0
** (the default) restores today's behaviour exactly, with no rebuild and no vid_restart.
**
** It also stands in for r_depthPrepass at the sites that gate the sun-shadow chain
** (tr_scene.c sunCol/sunAmbCol, tr_scene.c VPF_USESUNLIGHT, tr_backend.c the depth-fill +
** shadowmask block). The live sandbox archives r_depthPrepass to 0, and without this the
** whole feature would silently no-op there.
*/
qboolean R_CharShadowsActive( void )
{
	if ( !r_charShadows || !r_charShadows->integer ) {
		return qfalse;
	}
	return (qboolean)( glRefConfig.framebufferObject
	                && r_sunlightMode->integer
	                && ( r_forceSun->integer || tr.sunShadows ) );
}

/*
** R_DlightShadowsActive
**
** HZM gl2 dynamic-light cast shadows. Single source of truth for "the r_hzmDlightShadows
** feature is live this frame". The default (0) short-circuits on the first line, so every
** guarded path - the dispatch in RE_RenderScene and the receive pass in tr_shade.c -
** reduces to what it is today with no rebuild and no vid_restart.
**
** The FBO test is load-bearing, not defensive: without framebufferObject the pshadow depth
** targets (tr.pshadowFbos, R_InitFBOs) do not exist at all and the upstream code falls back
** to copying the BACK BUFFER into the shadow map, which would corrupt the visible frame.
*/
qboolean R_DlightShadowsActive( void )
{
	if ( !r_hzmDlightShadows || !r_hzmDlightShadows->integer ) {
		return qfalse;
	}
	if ( !glRefConfig.framebufferObject || !tr.pshadowFbos[0] ) {
		return qfalse;
	}
	return (qboolean)( r_hzmDlightShadowLights->integer > 0 && r_hzmDlightShadowMax->integer > 0 );
}

/*
=================
R_LocalNormalToWorld

=================
*/
void R_LocalNormalToWorld (const vec3_t local, vec3_t world) {
	world[0] = local[0] * tr.or.axis[0][0] + local[1] * tr.or.axis[1][0] + local[2] * tr.or.axis[2][0];
	world[1] = local[0] * tr.or.axis[0][1] + local[1] * tr.or.axis[1][1] + local[2] * tr.or.axis[2][1];
	world[2] = local[0] * tr.or.axis[0][2] + local[1] * tr.or.axis[1][2] + local[2] * tr.or.axis[2][2];
}

/*
=================
R_LocalPointToWorld

=================
*/
void R_LocalPointToWorld (const vec3_t local, vec3_t world) {
	world[0] = local[0] * tr.or.axis[0][0] + local[1] * tr.or.axis[1][0] + local[2] * tr.or.axis[2][0] + tr.or.origin[0];
	world[1] = local[0] * tr.or.axis[0][1] + local[1] * tr.or.axis[1][1] + local[2] * tr.or.axis[2][1] + tr.or.origin[1];
	world[2] = local[0] * tr.or.axis[0][2] + local[1] * tr.or.axis[1][2] + local[2] * tr.or.axis[2][2] + tr.or.origin[2];
}

/*
=================
R_WorldToLocal

=================
*/
void R_WorldToLocal (const vec3_t world, vec3_t local) {
	local[0] = DotProduct(world, tr.or.axis[0]);
	local[1] = DotProduct(world, tr.or.axis[1]);
	local[2] = DotProduct(world, tr.or.axis[2]);
}

/*
==========================
R_TransformModelToClip

==========================
*/
void R_TransformModelToClip( const vec3_t src, const float *modelMatrix, const float *projectionMatrix,
							vec4_t eye, vec4_t dst ) {
	int i;

	for ( i = 0 ; i < 4 ; i++ ) {
		eye[i] = 
			src[0] * modelMatrix[ i + 0 * 4 ] +
			src[1] * modelMatrix[ i + 1 * 4 ] +
			src[2] * modelMatrix[ i + 2 * 4 ] +
			1 * modelMatrix[ i + 3 * 4 ];
	}

	for ( i = 0 ; i < 4 ; i++ ) {
		dst[i] = 
			eye[0] * projectionMatrix[ i + 0 * 4 ] +
			eye[1] * projectionMatrix[ i + 1 * 4 ] +
			eye[2] * projectionMatrix[ i + 2 * 4 ] +
			eye[3] * projectionMatrix[ i + 3 * 4 ];
	}
}

/*
==========================
R_TransformClipToWindow

==========================
*/
void R_TransformClipToWindow( const vec4_t clip, const viewParms_t *view, vec4_t normalized, vec4_t window ) {
	normalized[0] = clip[0] / clip[3];
	normalized[1] = clip[1] / clip[3];
	normalized[2] = ( clip[2] + clip[3] ) / ( 2 * clip[3] );

	window[0] = 0.5f * ( 1.0f + normalized[0] ) * view->viewportWidth;
	window[1] = 0.5f * ( 1.0f + normalized[1] ) * view->viewportHeight;
	window[2] = normalized[2];

	window[0] = (int) ( window[0] + 0.5 );
	window[1] = (int) ( window[1] + 0.5 );
}


/*
==========================
myGlMultMatrix

==========================
*/
void myGlMultMatrix( const float *a, const float *b, float *out ) {
	int		i, j;

	for ( i = 0 ; i < 4 ; i++ ) {
		for ( j = 0 ; j < 4 ; j++ ) {
			out[ i * 4 + j ] =
				a [ i * 4 + 0 ] * b [ 0 * 4 + j ]
				+ a [ i * 4 + 1 ] * b [ 1 * 4 + j ]
				+ a [ i * 4 + 2 ] * b [ 2 * 4 + j ]
				+ a [ i * 4 + 3 ] * b [ 3 * 4 + j ];
		}
	}
}

/*
=================
R_RotateForEntity

Generates an orientation for an entity and viewParms
Does NOT produce any GL calls
Called by both the front end and the back end
=================
*/
void R_RotateForEntity( const trRefEntity_t *ent, const viewParms_t *viewParms,
					   orientationr_t *or ) {
	float	glMatrix[16];
	vec3_t	delta;
	float	axisLength;

	if ( ent->e.reType != RT_MODEL ) {
		*or = viewParms->world;
		return;
	}

	VectorCopy( ent->e.origin, or->origin );

	VectorCopy( ent->e.axis[0], or->axis[0] );
	VectorCopy( ent->e.axis[1], or->axis[1] );
	VectorCopy( ent->e.axis[2], or->axis[2] );

	glMatrix[0] = or->axis[0][0];
	glMatrix[4] = or->axis[1][0];
	glMatrix[8] = or->axis[2][0];
	glMatrix[12] = or->origin[0];

	glMatrix[1] = or->axis[0][1];
	glMatrix[5] = or->axis[1][1];
	glMatrix[9] = or->axis[2][1];
	glMatrix[13] = or->origin[1];

	glMatrix[2] = or->axis[0][2];
	glMatrix[6] = or->axis[1][2];
	glMatrix[10] = or->axis[2][2];
	glMatrix[14] = or->origin[2];

	glMatrix[3] = 0;
	glMatrix[7] = 0;
	glMatrix[11] = 0;
	glMatrix[15] = 1;

	Mat4Copy(glMatrix, or->transformMatrix);
	myGlMultMatrix( glMatrix, viewParms->world.modelMatrix, or->modelMatrix );

	// calculate the viewer origin in the model's space
	// needed for fog, specular, and environment mapping
	VectorSubtract( viewParms->or.origin, or->origin, delta );

	// compensate for scale in the axes if necessary
	if ( ent->e.nonNormalizedAxes ) {
		axisLength = VectorLength( ent->e.axis[0] );
		if ( !axisLength ) {
			axisLength = 0;
		} else {
			axisLength = 1.0f / axisLength;
		}
	} else {
		axisLength = 1.0f;
	}

	or->viewOrigin[0] = DotProduct( delta, or->axis[0] ) * axisLength;
	or->viewOrigin[1] = DotProduct( delta, or->axis[1] ) * axisLength;
	or->viewOrigin[2] = DotProduct( delta, or->axis[2] ) * axisLength;
}

/*
=================
R_RotateForViewer

Sets up the modelview matrix for a given viewParm
=================
*/
void R_RotateForViewer (void) 
{
	float	viewerMatrix[16];
	vec3_t	origin;

	Com_Memset (&tr.or, 0, sizeof(tr.or));
	tr.or.axis[0][0] = 1;
	tr.or.axis[1][1] = 1;
	tr.or.axis[2][2] = 1;
	VectorCopy (tr.viewParms.or.origin, tr.or.viewOrigin);

	// transform by the camera placement
	VectorCopy( tr.viewParms.or.origin, origin );

	viewerMatrix[0] = tr.viewParms.or.axis[0][0];
	viewerMatrix[4] = tr.viewParms.or.axis[0][1];
	viewerMatrix[8] = tr.viewParms.or.axis[0][2];
	viewerMatrix[12] = -origin[0] * viewerMatrix[0] + -origin[1] * viewerMatrix[4] + -origin[2] * viewerMatrix[8];

	viewerMatrix[1] = tr.viewParms.or.axis[1][0];
	viewerMatrix[5] = tr.viewParms.or.axis[1][1];
	viewerMatrix[9] = tr.viewParms.or.axis[1][2];
	viewerMatrix[13] = -origin[0] * viewerMatrix[1] + -origin[1] * viewerMatrix[5] + -origin[2] * viewerMatrix[9];

	viewerMatrix[2] = tr.viewParms.or.axis[2][0];
	viewerMatrix[6] = tr.viewParms.or.axis[2][1];
	viewerMatrix[10] = tr.viewParms.or.axis[2][2];
	viewerMatrix[14] = -origin[0] * viewerMatrix[2] + -origin[1] * viewerMatrix[6] + -origin[2] * viewerMatrix[10];

	viewerMatrix[3] = 0;
	viewerMatrix[7] = 0;
	viewerMatrix[11] = 0;
	viewerMatrix[15] = 1;

	// convert from our coordinate system (looking down X)
	// to OpenGL's coordinate system (looking down -Z)
	myGlMultMatrix( viewerMatrix, s_flipMatrix, tr.or.modelMatrix );

	tr.viewParms.world = tr.or;

}

/*
** SetFarClip
*/
static void R_SetFarClip( void )
{
	float	farthestCornerDistance = 0;
	int		i;

	// if not rendering the world (icons, menus, etc)
	// set a 2k far clip plane
	if ( tr.refdef.rdflags & RDF_NOWORLDMODEL ) {
		tr.viewParms.zFar = 2048;
		return;
	}

	//
	// set far clipping planes dynamically
	//
	farthestCornerDistance = 0;
	for ( i = 0; i < 8; i++ )
	{
		vec3_t v;
		vec3_t vecTo;
		float distance;

		if ( i & 1 )
		{
			v[0] = tr.viewParms.visBounds[0][0];
		}
		else
		{
			v[0] = tr.viewParms.visBounds[1][0];
		}

		if ( i & 2 )
		{
			v[1] = tr.viewParms.visBounds[0][1];
		}
		else
		{
			v[1] = tr.viewParms.visBounds[1][1];
		}

		if ( i & 4 )
		{
			v[2] = tr.viewParms.visBounds[0][2];
		}
		else
		{
			v[2] = tr.viewParms.visBounds[1][2];
		}

		VectorSubtract( v, tr.viewParms.or.origin, vecTo );

		distance = vecTo[0] * vecTo[0] + vecTo[1] * vecTo[1] + vecTo[2] * vecTo[2];

		if ( distance > farthestCornerDistance )
		{
			farthestCornerDistance = distance;
		}
	}
	tr.viewParms.zFar = sqrt( farthestCornerDistance );
}

/*
=================
R_SetupFrustum

Set up the culling frustum planes for the current view using the results we got from computing the first two rows of
the projection matrix.
=================
*/
void R_SetupFrustum (viewParms_t *dest, float xmin, float xmax, float ymax, float zProj, float zFar, float stereoSep)
{
	vec3_t ofsorigin;
	float oppleg, adjleg, length;
	int i;
	
	if(stereoSep == 0 && xmin == -xmax)
	{
		// symmetric case can be simplified
		VectorCopy(dest->or.origin, ofsorigin);

		length = sqrt(xmax * xmax + zProj * zProj);
		oppleg = xmax / length;
		adjleg = zProj / length;

		VectorScale(dest->or.axis[0], oppleg, dest->frustum[0].normal);
		VectorMA(dest->frustum[0].normal, adjleg, dest->or.axis[1], dest->frustum[0].normal);

		VectorScale(dest->or.axis[0], oppleg, dest->frustum[1].normal);
		VectorMA(dest->frustum[1].normal, -adjleg, dest->or.axis[1], dest->frustum[1].normal);
	}
	else
	{
		// In stereo rendering, due to the modification of the projection matrix, dest->or.origin is not the
		// actual origin that we're rendering so offset the tip of the view pyramid.
		VectorMA(dest->or.origin, stereoSep, dest->or.axis[1], ofsorigin);
	
		oppleg = xmax + stereoSep;
		length = sqrt(oppleg * oppleg + zProj * zProj);
		VectorScale(dest->or.axis[0], oppleg / length, dest->frustum[0].normal);
		VectorMA(dest->frustum[0].normal, zProj / length, dest->or.axis[1], dest->frustum[0].normal);

		oppleg = xmin + stereoSep;
		length = sqrt(oppleg * oppleg + zProj * zProj);
		VectorScale(dest->or.axis[0], -oppleg / length, dest->frustum[1].normal);
		VectorMA(dest->frustum[1].normal, -zProj / length, dest->or.axis[1], dest->frustum[1].normal);
	}

	length = sqrt(ymax * ymax + zProj * zProj);
	oppleg = ymax / length;
	adjleg = zProj / length;

	VectorScale(dest->or.axis[0], oppleg, dest->frustum[2].normal);
	VectorMA(dest->frustum[2].normal, adjleg, dest->or.axis[2], dest->frustum[2].normal);

	VectorScale(dest->or.axis[0], oppleg, dest->frustum[3].normal);
	VectorMA(dest->frustum[3].normal, -adjleg, dest->or.axis[2], dest->frustum[3].normal);
	
	for (i=0 ; i<4 ; i++) {
		dest->frustum[i].type = PLANE_NON_AXIAL;
		dest->frustum[i].dist = DotProduct (ofsorigin, dest->frustum[i].normal);
		SetPlaneSignbits( &dest->frustum[i] );
	}

	if (zFar != 0.0f)
	{
		vec3_t farpoint;

		VectorMA(ofsorigin, zFar, dest->or.axis[0], farpoint);
		VectorScale(dest->or.axis[0], -1.0f, dest->frustum[4].normal);

		dest->frustum[4].type = PLANE_NON_AXIAL;
		dest->frustum[4].dist = DotProduct (farpoint, dest->frustum[4].normal);
		SetPlaneSignbits( &dest->frustum[4] );
		dest->flags |= VPF_FARPLANEFRUSTUM;
	}

	//
	// OPENMOHAA-specific stuff
	//=========================
	
	if (dest->isPortalSky) {
		// since 2.0: skybox farplane
		if (r_skybox_farplane->integer) {
			dest->farplane_distance = r_skybox_farplane->value;

            sscanf(
                r_farplane_color->string,
                "%f %f %f",
                &dest->farplane_color[0],
                &dest->farplane_color[1],
                &dest->farplane_color[2]
			);

			if (r_farplane_nocull->integer > 0) {
				dest->farplane_cull = 0;
			} else if (r_farplane_nocull->integer == 0) {
				dest->farplane_cull = 1;
            } else {
                dest->farplane_cull = 2;
            }
		}
	}
	else if (r_farplane->integer)
	{
		dest->farplane_distance = r_farplane->value;
		dest->farplane_bias = r_farplane_bias->value;

		sscanf(
			r_farplane_color->string,
			"%f %f %f",
			&dest->farplane_color[0],
			&dest->farplane_color[1],
			&dest->farplane_color[2]);

			if (r_farplane_nocull->integer > 0) {
				dest->farplane_cull = 0;
			} else if (r_farplane_nocull->integer == 0) {
				dest->farplane_cull = 1;
            } else {
                dest->farplane_cull = 2;
            }
	}

	if (dest->farplane_distance)
	{
		vec3_t farPoint;
		float realPlaneLen;
		float tmp;
		vec4_t fogColor;

		dest->fog.len = dest->farplane_distance;
		dest->fog.oolen = 1.0 / dest->farplane_distance;
		VectorMA(dest->or.origin, dest->farplane_distance, dest->or.axis[0], farPoint);

		VectorNegate(dest->or.axis[0], dest->frustum[4].normal);
		dest->frustum[4].type = PLANE_NON_AXIAL;
		dest->frustum[4].dist = DotProduct(farPoint, dest->frustum[4].normal);
		SetPlaneSignbits(&dest->frustum[4]);

		dest->fog.enabled = r_farplane_nofog->integer == 0;
		if (dest->farplane_cull) {
            // extra fustum for culling
            dest->flags |= VPF_FARPLANEFRUSTUM;
			dest->fog.extrafrustums = 1;
		} else {
			dest->fog.extrafrustums = 0;
		}
	}
	else
	{
		dest->fog.enabled = 0;
		dest->fog.extrafrustums = 0;
    }

    //=========================
}

/*
===============
R_SetupProjection
===============
*/
void R_SetupProjection(viewParms_t *dest, float zProj, float zFar, qboolean computeFrustum)
{
	float	xmin, xmax, ymin, ymax;
	float	width, height, stereoSep = r_stereoSeparation->value;

	/*
	 * offset the view origin of the viewer for stereo rendering 
	 * by setting the projection matrix appropriately.
	 */

	if(stereoSep != 0)
	{
		if(dest->stereoFrame == STEREO_LEFT)
			stereoSep = zProj / stereoSep;
		else if(dest->stereoFrame == STEREO_RIGHT)
			stereoSep = zProj / -stereoSep;
		else
			stereoSep = 0;
	}

	ymax = zProj * tan(dest->fovY * M_PI / 360.0f);
	ymin = -ymax;

	xmax = zProj * tan(dest->fovX * M_PI / 360.0f);
	xmin = -xmax;

	// HZM coop [v1.10.59] demo photo mode: tile (r_photoTileX, r_photoTileY) of an r_photoTiles grid
	// (main and portal views; the PiP view is off while a photo is taken)
	if (r_photoTiles && r_photoTiles->integer > 1 && !(dest->flags & VPF_SHADOWMAP))
	{
		int   pn = r_photoTiles->integer;
		float tw = (xmax - xmin) / pn, th = (ymax - ymin) / pn;
		xmin += tw * r_photoTileX->integer;
		xmax = xmin + tw;
		ymax -= th * r_photoTileY->integer;
		ymin = ymax - th;
	}

	width = xmax - xmin;
	height = ymax - ymin;
	
	dest->projectionMatrix[0] = 2 * zProj / width;
	dest->projectionMatrix[4] = 0;
	dest->projectionMatrix[8] = (xmax + xmin + 2 * stereoSep) / width;
	dest->projectionMatrix[12] = 2 * zProj * stereoSep / width;

	dest->projectionMatrix[1] = 0;
	dest->projectionMatrix[5] = 2 * zProj / height;
	dest->projectionMatrix[9] = ( ymax + ymin ) / height;	// normally 0
	dest->projectionMatrix[13] = 0;

	dest->projectionMatrix[3] = 0;
	dest->projectionMatrix[7] = 0;
	dest->projectionMatrix[11] = -1;
	dest->projectionMatrix[15] = 0;
	
	// Now that we have all the data for the projection matrix we can also setup the view frustum.
	if(computeFrustum)
		R_SetupFrustum(dest, xmin, xmax, ymax, zProj, zFar, stereoSep);
}

/*
===============
R_SetupProjectionZ

Sets the z-component transformation part in the projection matrix
===============
*/
void R_SetupProjectionZ(viewParms_t *dest)
{
	float zNear, zFar, depth;
	
	zNear = r_znear->value;
	zFar	= dest->zFar;

	depth	= zFar - zNear;

	dest->projectionMatrix[2] = 0;
	dest->projectionMatrix[6] = 0;
	dest->projectionMatrix[10] = -( zFar + zNear ) / depth;
	dest->projectionMatrix[14] = -2 * zFar * zNear / depth;

	if (dest->isPortal || ((dest->flags & VPF_HZMPLANAR) && !hzmPlanarNoOblique))
	{
		float	plane[4];
		float	plane2[4];
		vec4_t q, c;

		// transform portal plane into camera space
		plane[0] = dest->portalPlane.normal[0];
		plane[1] = dest->portalPlane.normal[1];
		plane[2] = dest->portalPlane.normal[2];
		plane[3] = dest->portalPlane.dist;

		plane2[0] = -DotProduct (dest->or.axis[1], plane);
		plane2[1] = DotProduct (dest->or.axis[2], plane);
		plane2[2] = -DotProduct (dest->or.axis[0], plane);
		plane2[3] = DotProduct (plane, dest->or.origin) - plane[3];

		// Lengyel, Eric. "Modifying the Projection Matrix to Perform Oblique Near-plane Clipping".
		// Terathon Software 3D Graphics Library, 2004. http://www.terathon.com/code/oblique.html
		q[0] = (SGN(plane2[0]) + dest->projectionMatrix[8]) / dest->projectionMatrix[0];
		q[1] = (SGN(plane2[1]) + dest->projectionMatrix[9]) / dest->projectionMatrix[5];
		q[2] = -1.0f;
		q[3] = (1.0f + dest->projectionMatrix[10]) / dest->projectionMatrix[14];

		VectorScale4(plane2, 2.0f / DotProduct4(plane2, q), c);

		dest->projectionMatrix[2]  = c[0];
		dest->projectionMatrix[6]  = c[1];
		dest->projectionMatrix[10] = c[2] + 1.0f;
		dest->projectionMatrix[14] = c[3];

	}

}

/*
===============
R_SetupProjectionOrtho
===============
*/
void R_SetupProjectionOrtho(viewParms_t *dest, vec3_t viewBounds[2])
{
	float xmin, xmax, ymin, ymax, znear, zfar;
	//viewParms_t *dest = &tr.viewParms;
	int i;
	vec3_t pop;

	// Quake3:   Projection:
	//
	//    Z  X   Y  Z
	//    | /    | /
	//    |/     |/
	// Y--+      +--X

	xmin  =  viewBounds[0][1];
	xmax  =  viewBounds[1][1];
	ymin  = -viewBounds[1][2];
	ymax  = -viewBounds[0][2];
	znear =  viewBounds[0][0];
	zfar  =  viewBounds[1][0];

	dest->projectionMatrix[0]  = 2 / (xmax - xmin);
	dest->projectionMatrix[4]  = 0;
	dest->projectionMatrix[8]  = 0;
	dest->projectionMatrix[12] = (xmax + xmin) / (xmax - xmin);

	dest->projectionMatrix[1]  = 0;
	dest->projectionMatrix[5]  = 2 / (ymax - ymin);
	dest->projectionMatrix[9]  = 0;
	dest->projectionMatrix[13] = (ymax + ymin) / (ymax - ymin);

	dest->projectionMatrix[2]  = 0;
	dest->projectionMatrix[6]  = 0;
	dest->projectionMatrix[10] = -2 / (zfar - znear);
	dest->projectionMatrix[14] = -(zfar + znear) / (zfar - znear);

	dest->projectionMatrix[3]  = 0;
	dest->projectionMatrix[7]  = 0;
	dest->projectionMatrix[11] = 0;
	dest->projectionMatrix[15] = 1;

	VectorScale(dest->or.axis[1],  1.0f, dest->frustum[0].normal);
	VectorMA(dest->or.origin, viewBounds[0][1], dest->frustum[0].normal, pop);
	dest->frustum[0].dist = DotProduct(pop, dest->frustum[0].normal);

	VectorScale(dest->or.axis[1], -1.0f, dest->frustum[1].normal);
	VectorMA(dest->or.origin, -viewBounds[1][1], dest->frustum[1].normal, pop);
	dest->frustum[1].dist = DotProduct(pop, dest->frustum[1].normal);

	VectorScale(dest->or.axis[2],  1.0f, dest->frustum[2].normal);
	VectorMA(dest->or.origin, viewBounds[0][2], dest->frustum[2].normal, pop);
	dest->frustum[2].dist = DotProduct(pop, dest->frustum[2].normal);

	VectorScale(dest->or.axis[2], -1.0f, dest->frustum[3].normal);
	VectorMA(dest->or.origin, -viewBounds[1][2], dest->frustum[3].normal, pop);
	dest->frustum[3].dist = DotProduct(pop, dest->frustum[3].normal);

	VectorScale(dest->or.axis[0], -1.0f, dest->frustum[4].normal);
	VectorMA(dest->or.origin, -viewBounds[1][0], dest->frustum[4].normal, pop);
	dest->frustum[4].dist = DotProduct(pop, dest->frustum[4].normal);
	
	for (i = 0; i < 5; i++)
	{
		dest->frustum[i].type = PLANE_NON_AXIAL;
		SetPlaneSignbits (&dest->frustum[i]);
	}

	dest->flags |= VPF_FARPLANEFRUSTUM;
}

/*
=================
R_MirrorPoint
=================
*/
void R_MirrorPoint (vec3_t in, orientation_t *surface, orientation_t *camera, vec3_t out) {
	int		i;
	vec3_t	local;
	vec3_t	transformed;
	float	d;

	VectorSubtract( in, surface->origin, local );

	VectorClear( transformed );
	for ( i = 0 ; i < 3 ; i++ ) {
		d = DotProduct(local, surface->axis[i]);
		VectorMA( transformed, d, camera->axis[i], transformed );
	}

	VectorAdd( transformed, camera->origin, out );
}

void R_MirrorVector (vec3_t in, orientation_t *surface, orientation_t *camera, vec3_t out) {
	int		i;
	float	d;

	VectorClear( out );
	for ( i = 0 ; i < 3 ; i++ ) {
		d = DotProduct(in, surface->axis[i]);
		VectorMA( out, d, camera->axis[i], out );
	}
}


/*
=============
R_PlaneForSurface
=============
*/
void R_PlaneForSurface (surfaceType_t *surfType, cplane_t *plane) {
	srfBspSurface_t	*tri;
	srfPoly_t		*poly;
	srfVert_t		*v1, *v2, *v3;
	vec4_t			plane4;

	if (!surfType) {
		Com_Memset (plane, 0, sizeof(*plane));
		plane->normal[0] = 1;
		return;
	}
	switch (*surfType) {
	case SF_FACE:
		*plane = ((srfBspSurface_t *)surfType)->cullPlane;
		return;
	case SF_TRIANGLES:
		tri = (srfBspSurface_t *)surfType;
		v1 = tri->verts + tri->indexes[0];
		v2 = tri->verts + tri->indexes[1];
		v3 = tri->verts + tri->indexes[2];
		PlaneFromPoints( plane4, v1->xyz, v2->xyz, v3->xyz );
		VectorCopy( plane4, plane->normal ); 
		plane->dist = plane4[3];
		return;
	case SF_POLY:
		poly = (srfPoly_t *)surfType;
		PlaneFromPoints( plane4, poly->verts[0].xyz, poly->verts[1].xyz, poly->verts[2].xyz );
		VectorCopy( plane4, plane->normal ); 
		plane->dist = plane4[3];
		return;
	default:
		Com_Memset (plane, 0, sizeof(*plane));
		plane->normal[0] = 1;		
		return;
	}
}

/*
=================
R_GetPortalOrientation

entityNum is the entity that the portal surface is a part of, which may
be moving and rotating.

Returns qtrue if it should be mirrored
=================
*/
qboolean R_GetPortalOrientations( drawSurf_t *drawSurf, int entityNum, 
							 orientation_t *surface, orientation_t *camera,
							 vec3_t pvsOrigin, qboolean *mirror ) {
	int			i;
	cplane_t	originalPlane, plane;
	trRefEntity_t	*e;
	float		d;
	vec3_t		transformed;

	// create plane axis for the portal we are seeing
	R_PlaneForSurface( drawSurf->surface, &originalPlane );

	// rotate the plane if necessary
	if ( entityNum != REFENTITYNUM_WORLD ) {
		tr.currentEntityNum = entityNum;
		tr.currentEntity = &tr.refdef.entities[entityNum];

		// get the orientation of the entity
		R_RotateForEntity( tr.currentEntity, &tr.viewParms, &tr.or );

		// rotate the plane, but keep the non-rotated version for matching
		// against the portalSurface entities
		R_LocalNormalToWorld( originalPlane.normal, plane.normal );
		plane.dist = originalPlane.dist + DotProduct( plane.normal, tr.or.origin );

		// translate the original plane
		originalPlane.dist = originalPlane.dist + DotProduct( originalPlane.normal, tr.or.origin );
	} else {
		plane = originalPlane;
	}

	VectorCopy( plane.normal, surface->axis[0] );
	PerpendicularVector( surface->axis[1], surface->axis[0] );
	CrossProduct( surface->axis[0], surface->axis[1], surface->axis[2] );

	// locate the portal entity closest to this plane.
	// origin will be the origin of the portal, origin2 will be
	// the origin of the camera
	for ( i = 0 ; i < tr.refdef.num_entities ; i++ ) {
		e = &tr.refdef.entities[i];
		if ( e->e.reType != RT_PORTALSURFACE ) {
			continue;
		}

		d = DotProduct( e->e.origin, originalPlane.normal ) - originalPlane.dist;
		if ( d > 64 || d < -64) {
			continue;
		}

		// get the pvsOrigin from the entity
		VectorCopy( e->e.oldorigin, pvsOrigin );

		// if the entity is just a mirror, don't use as a camera point
		if ( e->e.oldorigin[0] == e->e.origin[0] && 
			e->e.oldorigin[1] == e->e.origin[1] && 
			e->e.oldorigin[2] == e->e.origin[2] ) {
			VectorScale( plane.normal, plane.dist, surface->origin );
			VectorCopy( surface->origin, camera->origin );
			VectorSubtract( vec3_origin, surface->axis[0], camera->axis[0] );
			VectorCopy( surface->axis[1], camera->axis[1] );
			VectorCopy( surface->axis[2], camera->axis[2] );

			*mirror = qtrue;
			return qtrue;
		}

		// project the origin onto the surface plane to get
		// an origin point we can rotate around
		d = DotProduct( e->e.origin, plane.normal ) - plane.dist;
		VectorMA( e->e.origin, -d, surface->axis[0], surface->origin );
			
		// now get the camera origin and orientation
		VectorCopy( e->e.oldorigin, camera->origin );
		AxisCopy( e->e.axis, camera->axis );
		VectorSubtract( vec3_origin, camera->axis[0], camera->axis[0] );
		VectorSubtract( vec3_origin, camera->axis[1], camera->axis[1] );

		// optionally rotate
		if ( e->e.oldframe ) {
			// if a speed is specified
			if ( e->e.frame ) {
				// continuous rotate
				d = (tr.refdef.time/1000.0f) * e->e.frame;
				VectorCopy( camera->axis[1], transformed );
				RotatePointAroundVector( camera->axis[1], camera->axis[0], transformed, d );
				CrossProduct( camera->axis[0], camera->axis[1], camera->axis[2] );
			} else {
				// bobbing rotate, with skinNum being the rotation offset
				d = sin( tr.refdef.time * 0.003f );
				d = e->e.skinNum + d * 4;
				VectorCopy( camera->axis[1], transformed );
				RotatePointAroundVector( camera->axis[1], camera->axis[0], transformed, d );
				CrossProduct( camera->axis[0], camera->axis[1], camera->axis[2] );
			}
		}
		else if ( e->e.skinNum ) {
			d = e->e.skinNum;
			VectorCopy( camera->axis[1], transformed );
			RotatePointAroundVector( camera->axis[1], camera->axis[0], transformed, d );
			CrossProduct( camera->axis[0], camera->axis[1], camera->axis[2] );
		}
		*mirror = qfalse;
		return qtrue;
	}

	// if we didn't locate a portal entity, don't render anything.
	// We don't want to just treat it as a mirror, because without a
	// portal entity the server won't have communicated a proper entity set
	// in the snapshot

	// unfortunately, with local movement prediction it is easily possible
	// to see a surface before the server has communicated the matching
	// portal surface entity, so we don't want to print anything here...

	//ri.Printf( PRINT_ALL, "Portal surface without a portal entity\n" );

	return qfalse;
}

static qboolean IsMirror( const drawSurf_t *drawSurf, int entityNum )
{
	int			i;
	cplane_t	originalPlane, plane;
	trRefEntity_t	*e;
	float		d;

	// create plane axis for the portal we are seeing
	R_PlaneForSurface( drawSurf->surface, &originalPlane );

	// rotate the plane if necessary
	if ( entityNum != REFENTITYNUM_WORLD ) 
	{
		tr.currentEntityNum = entityNum;
		tr.currentEntity = &tr.refdef.entities[entityNum];

		// get the orientation of the entity
		R_RotateForEntity( tr.currentEntity, &tr.viewParms, &tr.or );

		// rotate the plane, but keep the non-rotated version for matching
		// against the portalSurface entities
		R_LocalNormalToWorld( originalPlane.normal, plane.normal );
		plane.dist = originalPlane.dist + DotProduct( plane.normal, tr.or.origin );

		// translate the original plane
		originalPlane.dist = originalPlane.dist + DotProduct( originalPlane.normal, tr.or.origin );
	} 

	// locate the portal entity closest to this plane.
	// origin will be the origin of the portal, origin2 will be
	// the origin of the camera
	for ( i = 0 ; i < tr.refdef.num_entities ; i++ ) 
	{
		e = &tr.refdef.entities[i];
		if ( e->e.reType != RT_PORTALSURFACE ) {
			continue;
		}

		d = DotProduct( e->e.origin, originalPlane.normal ) - originalPlane.dist;
		if ( d > 64 || d < -64) {
			continue;
		}

		// if the entity is just a mirror, don't use as a camera point
		if ( e->e.oldorigin[0] == e->e.origin[0] && 
			e->e.oldorigin[1] == e->e.origin[1] && 
			e->e.oldorigin[2] == e->e.origin[2] ) 
		{
			return qtrue;
		}

		return qfalse;
	}
	return qfalse;
}

/*
** SurfIsOffscreen
**
** Determines if a surface is completely offscreen.
*/
static qboolean SurfIsOffscreen( const drawSurf_t *drawSurf, vec4_t clipDest[128] ) {
	float shortest = 100000000;
	int entityNum;
	int numTriangles;
	shader_t *shader;
	int		fogNum;
	int dlighted;
	int pshadowed;
	vec4_t clip, eye;
	int i;
	unsigned int pointOr = 0;
	unsigned int pointAnd = (unsigned int)~0;
	qboolean bStaticModel;

	R_RotateForViewer();

	R_DecomposeSort( drawSurf->sort, &entityNum, &shader, &fogNum, &dlighted, &pshadowed,
			&bStaticModel );
	RB_BeginSurface( shader, fogNum, drawSurf->cubemapIndex);
	rb_surfaceTable[ *drawSurf->surface ]( drawSurf->surface );

	assert( tess.numVertexes < 128 );

	for ( i = 0; i < tess.numVertexes; i++ )
	{
		int j;
		unsigned int pointFlags = 0;

		R_TransformModelToClip( tess.xyz[i], tr.or.modelMatrix, tr.viewParms.projectionMatrix, eye, clip );

		for ( j = 0; j < 3; j++ )
		{
			if ( clip[j] >= clip[3] )
			{
				pointFlags |= (1 << (j*2));
			}
			else if ( clip[j] <= -clip[3] )
			{
				pointFlags |= ( 1 << (j*2+1));
			}
		}
		pointAnd &= pointFlags;
		pointOr |= pointFlags;
	}

	// trivially reject
	if ( pointAnd )
	{
		return qtrue;
	}

	// determine if this surface is backfaced and also determine the distance
	// to the nearest vertex so we can cull based on portal range.  Culling
	// based on vertex distance isn't 100% correct (we should be checking for
	// range to the surface), but it's good enough for the types of portals
	// we have in the game right now.
	numTriangles = tess.numIndexes / 3;

	for ( i = 0; i < tess.numIndexes; i += 3 )
	{
		vec3_t normal, tNormal;

		float len;

		VectorSubtract( tess.xyz[tess.indexes[i]], tr.viewParms.or.origin, normal );

		len = VectorLengthSquared( normal );			// lose the sqrt
		if ( len < shortest )
		{
			shortest = len;
		}

		R_VaoUnpackNormal(tNormal, tess.normal[tess.indexes[i]]);

		if ( DotProduct( normal, tNormal ) >= 0 )
		{
			numTriangles--;
		}
	}
	if ( !numTriangles )
	{
		return qtrue;
	}

	// mirrors can early out at this point, since we don't do a fade over distance
	// with them (although we could)
	if ( IsMirror( drawSurf, entityNum ) )
	{
		return qfalse;
	}

	if ( shortest > (tess.shader->portalRange*tess.shader->portalRange) )
	{
		return qtrue;
	}

	return qfalse;
}

/*
========================
R_MirrorViewBySurface

Returns qtrue if another view has been rendered
========================
*/
qboolean R_MirrorViewBySurface (drawSurf_t *drawSurf, int entityNum) {
	vec4_t			clipDest[128];
	viewParms_t		newParms;
	viewParms_t		oldParms;
	orientation_t	surface, camera;

	// don't recursively mirror
	if (tr.viewParms.isPortal) {
		ri.Printf( PRINT_DEVELOPER, "WARNING: recursive mirror/portal found\n" );
		return qfalse;
	}

	if ( r_noportals->integer || (r_fastsky->integer == 1) ) {
		return qfalse;
	}

	// trivially reject portal/mirror
	if ( SurfIsOffscreen( drawSurf, clipDest ) ) {
		return qfalse;
	}

	// save old viewParms so we can return to it after the mirror view
	oldParms = tr.viewParms;

	newParms = tr.viewParms;
	newParms.isPortal = qtrue;
	newParms.zFar = 0.0f;
	newParms.flags &= ~VPF_FARPLANEFRUSTUM;
	if ( !R_GetPortalOrientations( drawSurf, entityNum, &surface, &camera, 
		newParms.pvsOrigin, &newParms.isMirror ) ) {
		return qfalse;		// bad portal, no portalentity
	}

	// Never draw viewmodels in portal or mirror views.
	newParms.flags |= VPF_NOVIEWMODEL;

	R_MirrorPoint (oldParms.or.origin, &surface, &camera, newParms.or.origin );

	VectorSubtract( vec3_origin, camera.axis[0], newParms.portalPlane.normal );
	newParms.portalPlane.dist = DotProduct( camera.origin, newParms.portalPlane.normal );
	
	R_MirrorVector (oldParms.or.axis[0], &surface, &camera, newParms.or.axis[0]);
	R_MirrorVector (oldParms.or.axis[1], &surface, &camera, newParms.or.axis[1]);
	R_MirrorVector (oldParms.or.axis[2], &surface, &camera, newParms.or.axis[2]);

	// OPTIMIZE: restrict the viewport on the mirrored view

	// render the mirror view
	R_RenderView (&newParms);

	tr.viewParms = oldParms;

	return qtrue;
}

/*
=================
R_SpriteFogNum

See if a sprite is inside a fog volume
=================
*/
int R_SpriteFogNum( trRefEntity_t *ent ) {
	int				i, j;
	fog_t			*fog;

	if ( tr.refdef.rdflags & RDF_NOWORLDMODEL ) {
		return 0;
	}

	if ( ent->e.renderfx & RF_CROSSHAIR ) {
		return 0;
	}

	for ( i = 1 ; i < tr.world->numfogs ; i++ ) {
		fog = &tr.world->fogs[i];
		for ( j = 0 ; j < 3 ; j++ ) {
			if ( ent->e.origin[j] - ent->e.radius >= fog->bounds[1][j] ) {
				break;
			}
			if ( ent->e.origin[j] + ent->e.radius <= fog->bounds[0][j] ) {
				break;
			}
		}
		if ( j == 3 ) {
			return i;
		}
	}

	return 0;
}

/*
==========================================================================================

DRAWSURF SORTING

==========================================================================================
*/

/*
===============
R_Radix
===============
*/
static ID_INLINE void R_Radix( int byte, int size, drawSurf_t *source, drawSurf_t *dest )
{
  int           count[ 256 ] = { 0 };
  int           index[ 256 ];
  int           i;
  unsigned char *sortKey = NULL;
  unsigned char *end = NULL;

  sortKey = ( (unsigned char *)&source[ 0 ].sort ) + byte;
  end = sortKey + ( size * sizeof( drawSurf_t ) );
  for( ; sortKey < end; sortKey += sizeof( drawSurf_t ) )
    ++count[ *sortKey ];

  index[ 0 ] = 0;

  for( i = 1; i < 256; ++i )
    index[ i ] = index[ i - 1 ] + count[ i - 1 ];

  sortKey = ( (unsigned char *)&source[ 0 ].sort ) + byte;
  for( i = 0; i < size; ++i, sortKey += sizeof( drawSurf_t ) )
    dest[ index[ *sortKey ]++ ] = source[ i ];
}

/*
===============
R_RadixSort

Radix sort with 4 byte size buckets
===============
*/
static void R_RadixSort( drawSurf_t *source, int size )
{
  static drawSurf_t scratch[ MAX_DRAWSURFS ];
#ifdef Q3_LITTLE_ENDIAN
  R_Radix( 0, size, source, scratch );
  R_Radix( 1, size, scratch, source );
  R_Radix( 2, size, source, scratch );
  R_Radix( 3, size, scratch, source );
#else
  R_Radix( 3, size, source, scratch );
  R_Radix( 2, size, scratch, source );
  R_Radix( 1, size, source, scratch );
  R_Radix( 0, size, scratch, source );
#endif //Q3_LITTLE_ENDIAN
}

//==========================================================================================

// HZM gl2 shadow hardening (r_shadowHarden, plan P1a). See tr_local.h.
qboolean r_drawSurfNoWrap = qfalse;
int      r_hzmShadowCharWould = 0;   // [perf1 A2] see tr_local.h
int      r_drawSurfCap = MAX_DRAWSURFS;
int      r_drawSurfDrops = 0;

/*
=================
R_DepthViewAllows / R_DepthViewSkips

The ONE predicate for "a depth-only pass does not draw this surface". RB_DepthFillSkip (backend) and
R_DepthViewSkipsFrontend (R_AddDrawSurf / static models, r_shadowHarden 1) both call it, so a shadow view can
never add a surface its only pass would throw away - and the two can never diverge.
allowChars / allowCutout can only be true for a VPF_DEPTHSHADOW view; the main-view prepass keeps both
historical exclusions (bug-gl2-foliage-white, bug-gl2-invisible-live-char-depthprepass).
=================
*/
void R_DepthViewAllows(int viewFlags, int shadowCascade, qboolean *allowChars, qboolean *allowCutout)
{
	qboolean isShadowView = (qboolean)((viewFlags & VPF_DEPTHSHADOW) != 0);

	*allowChars  = (qboolean)(isShadowView
	                          && (( r_charShadows->integer && shadowCascade > 0 )
	                              || (( viewFlags & VPF_PSHADOW )
	                                  && r_hzmDlightShadowChars && r_hzmDlightShadowChars->integer )
	                              // HZM gl2 bug-3009 (E1): the frontend admits characters into every non-sun-cascade
	                              // depth view while the gate is on (tr_model.cpp); this pass must draw them too, or
	                              // r_shadows 4 (VPF_NONE extra) would still skip them here
	                              || ( shadowCascade == 0 && R_PshadowCharGate() )
	                              // HZM gl2 P3: W holds no entities, so its only "character" hits are static-model
	                              // surfaces whose static index aliases a character's refentity slot - dropping those
	                              // would make W depend on who stood where when it was baked
	                              || ( viewFlags & VPF_SUNWORLD )));
	*allowCutout = (qboolean)(isShadowView && ((r_charShadows->integer && r_shadowCastFoliage->integer)
	                          // HZM gl2 P3 B0 (vet R2): alpha-tested world surfaces are baked, so they are in W
	                          || (viewFlags & VPF_SUNWORLD)));
}

qboolean R_DepthViewSkips(const shader_t *shader, const trRefEntity_t *entities, int numEntities, int entityNum,
                          qboolean isStatic, qboolean allowChars, qboolean allowCutout)
{
	if (!shader || shader->sort == SS_PORTAL) {
		return qfalse;
	}
	if (shader->sort != SS_OPAQUE) {
		return qtrue;                       // genuinely translucent: never a depth writer
	}
	if (shader->hasAlphaTest && !allowCutout) {
		return qtrue;                       // bug-gl2-foliage-white (main prepass only)
	}
	// HZM gl2 [bug-11456] only a REAL refentity of THIS view may be dereferenced. A static model's sort key carries its
	// static index in the entity field, and a slot at or past num_entities is left over from an earlier scene: the
	// first cubemap bake of a map load (R_RenderCubemapSide, no entities) read the 3D menu's freed tiki through a
	// static index and crashed the joining client (tester dumps, m5l2b, R_DepthViewSkips+0x66).
	if (!allowChars && !isStatic && entities && entityNum >= 0 && entityNum < numEntities && entityNum < MAX_REFENTITIES) {
		const trRefEntity_t *ce = &entities[entityNum];
		if (ce->e.tiki && ce->e.tiki->a && ce->e.tiki->a->bIsCharacter) {
			return qtrue;                   // bug-gl2-invisible-live-char-depthprepass
		}
	}
	return qfalse;
}

// frontend form for the view being built: the entity number and shader are decomposed from the sort key
// exactly as the backend will decompose them, so the verdict is the backend's own.
qboolean R_DepthViewSkipsFrontend(const shader_t *shader)
{
	qboolean allowChars, allowCutout;
	unsigned sort;
	int entityNum;
	const shader_t *sortedShader;

	if (!(tr.viewParms.flags & VPF_DEPTHSHADOW) || !shader) {
		return qfalse;
	}
	sort = (shader->sortedIndex << QSORT_SHADERNUM_SHIFT) | tr.shiftedEntityNum | tr.shiftedIsStatic;
	entityNum = ( sort >> QSORT_REFENTITYNUM_SHIFT ) & REFENTITYNUM_MASK;
	sortedShader = tr.sortedShaders[ ( sort >> QSORT_SHADERNUM_SHIFT ) & (MAX_SORTED_SHADERS-1) ];
	R_DepthViewAllows(tr.viewParms.flags, tr.viewParms.shadowCascade, &allowChars, &allowCutout);
	return R_DepthViewSkips(sortedShader, tr.refdef.entities, tr.refdef.num_entities, entityNum,
	                        (qboolean)(tr.shiftedIsStatic != 0), allowChars, allowCutout);
}

/*
=================
R_AddDrawSurf
=================
*/
void R_AddDrawSurf( surfaceType_t *surface, shader_t *shader, 
				   int fogIndex, int dlightMap, int pshadowMap, int cubemap ) {
	int			index;

	if ( r_drawSurfNoWrap ) {
		// HZM gl2 shadow hardening: never wrap. A wrap overwrote the lists of views already sorted and
		// issued (the frame's first views are the shadow cascades), and once a view's first index passed
		// the end its own range went empty - the main view drew nothing.
		if ( tr.refdef.numDrawSurfs >= r_drawSurfCap ) {
			r_drawSurfDrops++;
			return;
		}
		if ( ( tr.viewParms.flags & VPF_DEPTHSHADOW ) && R_DepthViewSkipsFrontend( shader ) ) {
			return;
		}
	}
	// HZM water presets: the planar reflection view never draws the water it reflects (it would cover the whole view
	// from underneath)
	if ( ( tr.viewParms.flags & VPF_HZMPLANAR ) && shader->hzmWater ) {
		return;
	}
	// HZM Omaha surf zone (tr_hzm_water.c): the coop surf mesh's foam would double the break line
	{
		extern shader_t *hzmSurfHideShader;
		extern qboolean hzmSurfHideOn;
		extern int hzmSurfHideDbg[3];     // [0] counting on (r_hzmWaterFxDbg 16), [1] skipped, [2] same name but still drawn
		if ( hzmSurfHideOn && shader == hzmSurfHideShader ) {
			hzmSurfHideDbg[1]++;
			return;
		}
		if ( hzmSurfHideDbg[0] && hzmSurfHideOn && !Q_stricmp( shader->name, "coop_surf_bore" ) ) {
			hzmSurfHideDbg[2]++;
		}
	}

	// instead of checking for overflow, we just mask the index
	// so it wraps around
	index = tr.refdef.numDrawSurfs & DRAWSURF_MASK;
	// the sort data is packed into a single 32 bit value so it can be
	// compared quickly during the qsorting process
	// HZM (engine-limits audit): the fog field used to be packed here as
	// ( fogIndex << QSORT_FOGNUM_SHIFT ). QSORT_FOGNUM_SHIFT is 2 and the decoder reads it 5 bits
	// wide (& 31), i.e. bits 2..6 - but QSORT_REFENTITYNUM_SHIFT is 4, so any fogIndex >= 4
	// wrote straight into the refentity field and R_DecomposeSort then handed the backend the
	// WRONG entity (wrong model transform). World surfaces got away with it because
	// REFENTITYNUM_WORLD is all-ones, but brush models on a map with 4+ fog volumes did not.
	// The fog field is write-only in this fork - R_DecomposeSort unconditionally forces
	// *fogNum = 0 - so the safe fix is to stop packing it. If fog is ever re-enabled it needs
	// bits of its own (only 2 and 3 are free) before it can go back into the key.
	(void)fogIndex;
	tr.refdef.drawSurfs[index].sort = (shader->sortedIndex << QSORT_SHADERNUM_SHIFT)
		| tr.shiftedEntityNum
		| ((int)pshadowMap << QSORT_PSHADOW_SHIFT) | (int)dlightMap
		| tr.shiftedIsStatic;
	tr.refdef.drawSurfs[index].cubemapIndex = cubemap;
	tr.refdef.drawSurfs[index].surface = surface;
	tr.refdef.numDrawSurfs++;
}

/*
=================
R_DecomposeSort
=================
*/
void R_DecomposeSort( unsigned sort, int *entityNum, shader_t **shader, 
					 int *fogNum, int *dlightMap, int *pshadowMap,
                     qboolean *bStaticModel
			) {
	*fogNum = ( sort >> QSORT_FOGNUM_SHIFT ) & 31;
	// HZM (engine-limits audit): mask with the encodable ceiling, not the array size - they are
	// equal in gl2 today but only because shift 17 + SHADERNUM_BITS 14 happens to fit in 32.
	*shader = tr.sortedShaders[ ( sort >> QSORT_SHADERNUM_SHIFT ) & (MAX_SORTED_SHADERS-1) ];
	*entityNum = ( sort >> QSORT_REFENTITYNUM_SHIFT ) & REFENTITYNUM_MASK;
	*pshadowMap = (sort >> QSORT_PSHADOW_SHIFT ) & 1;
    *dlightMap = sort & 1;

	//
	// OPENMOHAA-specific stuff
	//=========================
	*fogNum = 0;
    *bStaticModel = sort & (1 << QSORT_STATICMODEL_SHIFT);
    //=========================
}

/*
=================
R_SortDrawSurfs
=================
*/
void R_SortDrawSurfs( drawSurf_t *drawSurfs, int numDrawSurfs,
	drawSurf_t *spriteSurfs, int numSpriteSurfs
) {
	shader_t		*shader;
	int				fogNum;
	int				entityNum;
	int				dlighted;
	int             pshadowed;
    int				i;
    qboolean		bStaticModel;

	//ri.Printf(PRINT_ALL, "firstDrawSurf %d numDrawSurfs %d\n", (int)(drawSurfs - tr.refdef.drawSurfs), numDrawSurfs);

	// it is possible for some views to not have any surfaces
	if ( numDrawSurfs < 1 ) {
		// we still need to add it for hyperspace cases
		R_AddDrawSurfCmd( drawSurfs, numDrawSurfs );
		R_AddSpriteSurfCmd( spriteSurfs, numSpriteSurfs );
		return;
	}

	// sort the drawsurfs by sort type, then orientation, then shader
	R_RadixSort( drawSurfs, numDrawSurfs );
	R_RadixSort( spriteSurfs, numSpriteSurfs );

	// skip pass through drawing if rendering a shadow map
	if (tr.viewParms.flags & (VPF_SHADOWMAP | VPF_DEPTHSHADOW))
	{
		R_AddDrawSurfCmd( drawSurfs, numDrawSurfs );
		return;
	}

	// HZM gl2 re-port (bug-gl2-portalsky): render the 3D skybox scene first,
	// before any portal/mirror pass-through of this view, mirroring gl1
	// R_SortDrawSurfs (gl1 tr_main.c:1322). Placed after the shadow-map
	// early-out (gl1 has no such path) so shadow views never trigger it;
	// R_Sky_Render additionally self-gates on numSurfs / sky_portal /
	// skyRendered / isPortalSky.
	R_Sky_Render();

	// check for any pass through drawing, which
	// may cause another view to be rendered first
	for ( i = 0 ; i < numDrawSurfs ; i++ ) {
		R_DecomposeSort( (drawSurfs+i)->sort, &entityNum, &shader, &fogNum, &dlighted, &pshadowed, &bStaticModel );

		if ( shader->sort > SS_PORTAL ) {
			break;
		}

		// no shader should ever have this sort type
		if ( shader->sort == SS_BAD ) {
			ri.Error (ERR_DROP, "Shader '%s'with sort == SS_BAD", shader->name );
		}

		// if the mirror was completely clipped away, we may need to check another surface
		if ( R_MirrorViewBySurface( (drawSurfs+i), entityNum) ) {
			// this is a debug option to see exactly what is being mirrored
			if ( r_portalOnly->integer ) {
				return;
			}
			break;		// only one mirror view at a time
		}
	}

	R_AddDrawSurfCmd( drawSurfs, numDrawSurfs );
    R_AddSpriteSurfCmd( spriteSurfs, numSpriteSurfs );
}

// ^~^~^ SKELDISP (TEMPORARY, deterministic): one-shot-per-model-handle dispatch trace. Reveals, with
// no in-game input, whether a character model's entity actually reaches the RT_MODEL/MOD_TIKI dispatch
// (and thus R_AddSkelSurfaces) or resolves to MOD_BAD. A model that registers (SKELREG ok, tr_model.cpp)
// but never appears here => cgame never submits its entity. REMOVE with the rest of the skel trace.
static unsigned char g_skeldispSeen[MAX_MOD_KNOWN];

// HZM [2026-09-27] console quiet (docs/proposals/console_quiet_2026-09-27): bug-1153 gated the SKEL* forensics behind
// r_skeldiag but missed this one-shot and SKELDRAW's (tr_model.cpp), so ~170 lines a map still
// printed. Both now need r_skeltrace 1 (CVAR_TEMP like r_skeldiag - not CVAR_CHEAT, bug-1148).
// Checked BEFORE the handle is marked seen, so turning it on mid-map still logs every new model.
static qboolean R_SkelTraceOn(void)
{
	static cvar_t *r_skeltrace = NULL;

	if (!r_skeltrace) {
		r_skeltrace = ri.Cvar_Get("r_skeltrace", "0", CVAR_TEMP);
	}
	return (qboolean)(r_skeltrace->integer != 0);
}

static void R_AddEntitySurface (int entityNum)
{
	trRefEntity_t	*ent;
	shader_t		*shader;

	tr.currentEntityNum = entityNum;

	ent = tr.currentEntity = &tr.refdef.entities[tr.currentEntityNum];

	ent->needDlights = qfalse;

	// preshift the value we are going to OR into the drawsurf sort
	tr.shiftedEntityNum = tr.currentEntityNum << QSORT_REFENTITYNUM_SHIFT;

	//
	// the weapon model must be handled special --
	// we don't want the hacked weapon position showing in 
	// mirrors, because the true body position will already be drawn
	//
	if ( (ent->e.renderfx & RF_FIRST_PERSON) && (tr.viewParms.flags & VPF_NOVIEWMODEL)) {
		return;
	}
	// HZM coop [demo-pip] the corner view leaves out the watched player himself; its stand-in bodies stay out of every other view
	if ( ( ent->e.renderfx & RF_HZM_PIPONLY ) || ( tr.viewParms.flags & VPF_HZMPIP ) ) {
		if ( R_HzmPipSkipEntity( ent ) ) {
			return;
		}
	}
	// HZM coop [demo-fx] the outline mask view: only outlined players / AI and what hangs off them; and they never cast shadows from it
	if ( ( tr.viewParms.flags & VPF_HZMXRAY ) && !R_HzmXrayTeam( ent, tr.refdef.entities, tr.refdef.num_entities ) ) {
		return;
	}
	// HZM coop [scopes1025] the rifle layer: nothing but the first-person (view weapon / arms) entities
	if ( (tr.viewParms.flags & VPF_ONLYVIEWMODEL) && !(ent->e.renderfx & RF_FIRST_PERSON)) {
		return;
	}

	// HZM foliage shadows: a scripted (build-mode) foliage script_model whose shadow maps/<map>.hzmlm baked into the
	// lightmap (matched by its spawn origin) stays out of the per-frame shadow maps, like the baked static models.
	if ( ( tr.viewParms.flags & VPF_DEPTHSHADOW ) && tr.hzmFoliageNumEnts > 0 && ent->e.reType == RT_MODEL ) {
		int hzmE;

		for ( hzmE = 0; hzmE < tr.hzmFoliageNumEnts; hzmE++ ) {
			if ( fabs( ent->e.origin[0] - tr.hzmFoliageBakedEnt[hzmE][0] ) < 2.0f
			     && fabs( ent->e.origin[1] - tr.hzmFoliageBakedEnt[hzmE][1] ) < 2.0f
			     && fabs( ent->e.origin[2] - tr.hzmFoliageBakedEnt[hzmE][2] ) < 2.0f ) {
				return;
			}
		}
	}

	// HZM gl2 re-port (bug-gl2-portalsky): sky-room entities (RF_SKYENTITY)
	// only draw inside the portal sky view and normal entities never do,
	// mirroring gl1 R_AddEntitySurfaces (gl1 tr_main.c:1469-1478).
	if (tr.viewParms.isPortalSky) {
		// Expecting a sky entity in a sky portal
		if (!(ent->e.renderfx & RF_SKYENTITY)) {
			return;
		}
	} else {
		if (ent->e.renderfx & RF_SKYENTITY) {
			return;
		}
	}

	// HZM gl2 PARITY FIX (portal-only entities leaking into the primary view).
	// MOHAA's SERVER tags each entity per-snapshot with the visibility domain it was
	// reached through (server/sv_snapshot.c:558-563):
	//     portalEnt  -> RF_SHADOW_PLANE   "only reachable through a SVF_PORTAL entity"
	//     portalsky  -> RF_SKYENTITY      "sky-room entity"
	//     both       -> RF_WRAP_FRAMES    (the dedupe path, sv_snapshot.c:530-532)
	// gl1 honours all three (renderergl1/tr_main.c:1427-1435) and gl2 honoured only the
	// RF_SKYENTITY pair above - this isPortal/RF_SHADOW_PLANE block was simply never
	// ported into R_AddEntitySurface. It IS present in gl2's own R_AddSpriteSurfaces
	// (tr_main.c, "if (tr.viewParms.isPortal)" in the sprite loop), so sprites obeyed
	// the rule while entities did not.
	// Two consequences of the omission, both gl2-only:
	//   1. a portal-only entity was drawn in the PRIMARY view, where there is no portal
	//      clip plane - it renders through walls, at the position the portal PVS pass
	//      found it, and nothing ever removes it while the portal keeps flagging it;
	//   2. RF_SHADOW_PLANE is ALSO the renderer's planar-shadow flag (tr_mesh.c,
	//      tr_animation.c, tr_model_iqm.c all test it), so such an entity silently opted
	//      into a projected shadow using refEntity.shadowPlane - which nothing in this
	//      codebase ever sets, because MOHAA repurposed the bit as a visibility tag.
	// Byte-for-byte the gl1 rule.
	if (tr.viewParms.isPortal) {
		if (!(ent->e.renderfx & (RF_WRAP_FRAMES | RF_SHADOW_PLANE))) {
			return;
		}
	} else {
		if (ent->e.renderfx & RF_SHADOW_PLANE) {
			return;
		}
	}

	// simple generated models, like sprites and beams, are not culled
	switch ( ent->e.reType ) {
	case RT_PORTALSURFACE:
		break;		// don't draw anything
	case RT_SPRITE:
	case RT_BEAM:
	case RT_LIGHTNING:
	case RT_RAIL_CORE:
	case RT_RAIL_RINGS:
		// self blood sprites, talk balloons, etc should not be drawn in the primary
		// view.  We can't just do this check for all entities, because md3
		// entities may still want to cast shadows from them
		if ( (ent->e.renderfx & RF_THIRD_PERSON) && !tr.viewParms.isPortal) {
			return;
		}
		shader = R_GetShaderByHandle( ent->e.customShader );
		R_AddDrawSurf( &entitySurface, shader, R_SpriteFogNum( ent ), 0, 0, 0 /*cubeMap*/ );
		break;

	case RT_MODEL:
		// we must set up parts of tr.or for model culling
		R_RotateForEntity( ent, &tr.viewParms, &tr.or );

		tr.currentModel = R_GetModelByHandle( ent->e.hModel );
		// ^~^~^ SKELDISP (temporary): first dispatch of each TIKI/BAD model handle.
		{
			int hm = ent->e.hModel;
			if (R_SkelTraceOn() && hm >= 0 && hm < MAX_MOD_KNOWN && !g_skeldispSeen[hm]) {
				g_skeldispSeen[hm] = 1;
				if (tr.currentModel && (tr.currentModel->type == MOD_TIKI || tr.currentModel->type == MOD_BAD)) {
					ri.Printf(PRINT_ALL,
						"^~^~^ SKELDISP ent=%d hModel=%d modtype=%s model=%s rfx=0x%x reType=%d\n",
						ent->e.entityNumber, hm,
						(tr.currentModel->type == MOD_TIKI) ? "TIKI" : "BAD",
						tr.currentModel->name, ent->e.renderfx, ent->e.reType);
				}
			}
		}
		if (!tr.currentModel) {
			R_AddDrawSurf( &entitySurface, tr.defaultShader, 0, 0, 0, 0 /*cubeMap*/  );
		} else {
			switch ( tr.currentModel->type ) {
			case MOD_MESH:
				R_AddMD3Surfaces( ent );
				break;
			case MOD_MDR:
				R_MDRAddAnimSurfaces( ent );
				break;
			case MOD_IQM:
				R_AddIQMSurfaces( ent );
				break;
			case MOD_BRUSH:
				// HZM: a brush-model entity flagged RF_NOSHADOW (cgame sets it for every SOLID_BMODEL mover) is
				// not drawn into the sun/depth shadow maps - promoted gates/doors cast no streak shadows.
				if ( ( tr.viewParms.flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW ) ) && ( ent->e.renderfx & RF_NOSHADOW ) ) {
					break;
				}
				R_AddBrushModelSurfaces( ent );
				break;
			//
			// OPENMOHAA-specific stuff
			//=========================
			case MOD_SPRITE:
				ri.Printf(PRINT_ALL, "sprite model '%s' being added to renderer!\n", tr.currentModel->name);
                break;
            case MOD_TIKI:
                {
                    // HZM gl2 [perf1 A2] r_hzmShadowCharReject 2: an entity the reject would have dropped must not
                    // have added a draw surface (see R_AddSkelSurfaces)
                    int hzmSurfsBefore = tr.refdef.numDrawSurfs;

                    r_hzmShadowCharWould = 0;
                    R_AddSkelSurfaces(ent);
                    if (r_hzmShadowCharWould) {
                        hzmPerf.verifyShadowChar++;
                        if (tr.refdef.numDrawSurfs != hzmSurfsBefore) {
                            hzmPerf.verifyShadowCharBad++;
                        }
                        r_hzmShadowCharWould = 0;
                    }
                }
                break;
			//=========================
			case MOD_BAD:		// null model axis
				if ( (ent->e.renderfx & RF_THIRD_PERSON) && !tr.viewParms.isPortal) {
					break;
				}
				R_AddDrawSurf( &entitySurface, tr.defaultShader, 0, 0, 0, 0 );
				break;
			default:
				ri.Error( ERR_DROP, "R_AddEntitySurfaces: Bad modeltype" );
				break;
			}
		}
		break;
	default:
		ri.Error( ERR_DROP, "R_AddEntitySurfaces: Bad reType" );
	}
}

/*
=============
R_AddEntitySurfaces
=============
*/
/*
HZM draw audit (docs/tools/byoaudit/drawaudit.py, the release absence gate). Dev-only, off unless asked:
  r_hzmdrawdump [tag]   the NEXT primary 3D view logs every refentity the cgame submitted - its entity number,
                        model, origin, renderfx and how many draw surfaces it added (0 = submitted but culled or
                        dropped: it does not draw). Lines: "^~^~^ DRAWAUDIT <tag> ent=<n> surfs=<k> ...".
  r_hzmDrawOnly <n>     (cheat) the primary view adds only refentities whose entity number is n; with r_drawworld 0
                        a screenshot then shows that entity alone, so its drawn pixels can be counted. -1 = off.
An entity the cgame never submitted is absent from the dump; drawaudit.py compares the dump with the converter's
placements and reports both kinds.
*/
int r_hzmDrawDumpArm = 0;
char r_hzmDrawDumpTag[64];
static cvar_t *r_hzmDrawOnly;

void R_HzmDrawDump_f( void ) {
	Q_strncpyz( r_hzmDrawDumpTag, ri.Cmd_Argc() > 1 ? ri.Cmd_Argv( 1 ) : "-", sizeof( r_hzmDrawDumpTag ) );
	r_hzmDrawDumpArm = 1;
}

static qboolean R_HzmPrimaryView( void ) {
	if ( tr.refdef.rdflags & RDF_NOWORLDMODEL ) {
		return qfalse;
	}
	if ( tr.viewParms.isPortal ) {
		return qfalse;
	}
	return ( tr.viewParms.flags & ( VPF_SHADOWMAP | VPF_DEPTHSHADOW | VPF_HZMPLANAR | VPF_HZMPIP | VPF_HZMXRAY |
		VPF_ONLYVIEWMODEL | VPF_PSHADOW | VPF_SUNWORLD | VPF_SUNSTABLE ) ) ? qfalse : qtrue;
}

void R_AddEntitySurfaces (void) {
	int i;
	qboolean primary, audit;
	int only;

	if ( !r_drawentities->integer ) {
		return;
	}

	//
	// OPENMOHAA-specific stuff
	//=========================
    tr.shiftedIsStatic = 0;
    //=========================

	if ( !r_hzmDrawOnly ) {
		r_hzmDrawOnly = ri.Cvar_Get( "r_hzmDrawOnly", "-1", CVAR_CHEAT | CVAR_TEMP );
	}
	primary = R_HzmPrimaryView();
	audit = ( r_hzmDrawDumpArm && primary ) ? qtrue : qfalse;
	only = primary ? r_hzmDrawOnly->integer : -1;
	if ( audit ) {
		ri.Printf( PRINT_ALL, "^~^~^ DRAWAUDIT %s begin refents=%d time=%d view=%.0f %.0f %.0f drops=%d\n",
			r_hzmDrawDumpTag, tr.refdef.num_entities, tr.refdef.time,
			tr.refdef.vieworg[0], tr.refdef.vieworg[1], tr.refdef.vieworg[2], r_drawSurfDrops );
	}

	for ( i = 0; i < tr.refdef.num_entities; i++) {
		const refEntity_t *e = &tr.refdef.entities[i].e;
		int before = tr.refdef.numDrawSurfs;
		if ( only >= 0 && e->entityNumber != only ) {
			continue;
		}
		R_AddEntitySurface(i);
		if ( audit ) {
			const model_t *m = ( e->reType == RT_MODEL ) ? R_GetModelByHandle( e->hModel ) : NULL;
			ri.Printf( PRINT_ALL, "^~^~^ DRAWAUDIT %s ent=%d surfs=%d model=%s type=%d retype=%d rfx=0x%x org=%.0f %.0f %.0f parent=%d\n",
				r_hzmDrawDumpTag, e->entityNumber, tr.refdef.numDrawSurfs - before,
				m ? m->name : "-", m ? (int)m->type : -1, e->reType, e->renderfx,
				e->origin[0], e->origin[1], e->origin[2], e->parentEntity );
		}
	}
	if ( audit ) {
		ri.Printf( PRINT_ALL, "^~^~^ DRAWAUDIT %s end drawsurfs=%d drops=%d\n", r_hzmDrawDumpTag,
			tr.refdef.numDrawSurfs, r_drawSurfDrops );
		r_hzmDrawDumpArm = 0;
	}
}


/*
====================
R_GenerateDrawSurfs
====================
*/
void R_GenerateDrawSurfs( void ) {
	const qboolean onlyVm = (tr.viewParms.flags & (VPF_ONLYVIEWMODEL | VPF_HZMXRAY)) ? qtrue : qfalse;   // HZM coop [scopes1025] / [demo-fx] the outline mask: no world either

	if (!onlyVm) {
	R_AddWorldSurfaces ();

	R_AddPolygonSurfaces();
	R_AddTerrainMarkSurfaces(); // HZM [dismember-59] decals on terrain (never called in the gl2 port)
	}

	// set the projection matrix with the minimum zfar
	// now that we have the world bounded
	// this needs to be done before entities are
	// added, because they use the projection
	// matrix for lod calculation

	// dynamically compute far clip plane distance
	if (tr.viewParms.flags & VPF_HZMXRAY)
	{
		tr.viewParms.zFar = R_HzmXrayZFar();   // [demo-fx] no world to bound: a fixed far plane the outline pass knows
	}
	else if (onlyVm)
	{
		tr.viewParms.zFar = 1024.0f;   // [scopes1025] no world to bound: the rifle layer only needs the arm's length
	}
	else if (!(tr.viewParms.flags & VPF_SHADOWMAP))
	{
		R_SetFarClip();
	}

	// we know the size of the clipping volume. Now set the rest of the projection matrix.
	R_SetupProjectionZ (&tr.viewParms);

	//
	// HZM gl2 re-port Fix 3: separate (un-zoomed) projection for the first-person view weapon.
	// cgame sets r_weaponfovx to the un-zoomed fov_x; when ADS zooms the WORLD fov down, the gun
	// would otherwise magnify off the bottom of the screen. Build a second projection at the weapon
	// fov (copying the COMPLETED world matrix) and swap it in for RF_DEPTHHACK surfaces in the
	// backend. Ported from gl1 tr_main.c R_SetupProjection; the fov terms reduce to 1/tan(fov/2)
	// so no zProj factor is needed. Mono only - the stereo path has its own projection swap.
	//
	tr.viewParms.weaponFovActive = qfalse;
	// HZM coop [viewclip 2026-11-09] user: "some guns clip into the camera and you end up seeing inside of them or through
	// them". This projection was built only while ADS made the weapon fov differ from the world's, so at the HIP the view
	// weapon was drawn with the WORLD near plane (r_znear 4): every frame of every gun that came within 4 u of the eye
	// (reloads, bolt work, sprint and lean poses, scope eyecups) was sliced open. r_weaponProjAlways 1 (default) builds it
	// every frame, so the view weapon always gets r_weaponznear; at the hip it is otherwise identical (same fov, no shift).
	static cvar_t *r_weaponProjAlways = NULL;
	if ( !r_weaponProjAlways ) { r_weaponProjAlways = ri.Cvar_Get( "r_weaponProjAlways", "1", CVAR_ARCHIVE ); }
	if ( tr.viewParms.stereoFrame == STEREO_CENTER
		&& r_weaponfovx && r_weaponfovx->value > 1.0f
		&& ( r_weaponProjAlways->integer || fabs( r_weaponfovx->value - tr.viewParms.fovX ) > 0.05f || onlyVm ) )   // [scopes1025] the rifle layer always gets the weapon near plane
	{
		float wxmax, wymax, xmax, ymax;
		float zFar  = tr.viewParms.zFar;
		float zNear = r_znear->value;

		wxmax = tan( r_weaponfovx->value * M_PI / 360.0f );
		xmax  = tan( tr.viewParms.fovX * M_PI / 360.0f );
		ymax  = tan( tr.viewParms.fovY * M_PI / 360.0f );
		// preserve the world aspect ratio (ymax/xmax) so the gun is not stretched
		wymax = ( xmax != 0.0f ) ? ( wxmax * ( ymax / xmax ) ) : ymax;

		Com_Memcpy( tr.viewParms.weaponProjectionMatrix, tr.viewParms.projectionMatrix, sizeof( tr.viewParms.weaponProjectionMatrix ) );
		tr.viewParms.weaponProjectionMatrix[0] = 1.0f / wxmax;
		tr.viewParms.weaponProjectionMatrix[5] = 1.0f / wymax;

		// pull the weapon's near plane closer than the world's so the rear of the raised ADS
		// viewmodel is not sliced off ([0]/[5] are fov-only; only [10]/[14] carry the near plane)
		{
			float wzNear = ( r_weaponznear && r_weaponznear->value > 0.05f ) ? r_weaponznear->value : zNear;
			if ( wzNear > zNear ) { wzNear = zNear; }
			tr.viewParms.weaponProjectionMatrix[10] = -( zFar + wzNear ) / ( zFar - wzNear );
			tr.viewParms.weaponProjectionMatrix[14] = -2.0f * zFar * wzNear / ( zFar - wzNear );
		}

		// screen-space nudge to line the iron sights up with the screen centre
		if ( r_weaponshifty ) { tr.viewParms.weaponProjectionMatrix[9] = r_weaponshifty->value; }
		if ( r_weaponshiftx ) { tr.viewParms.weaponProjectionMatrix[8] = r_weaponshiftx->value; }

		tr.viewParms.weaponFovActive = qtrue;
	}

	R_AddEntitySurfaces ();

	//
	// OPENMOHAA-specific stuff
    //=========================
    if (!onlyVm) {
    R_AddSpriteSurfaces();
    }
	//=========================
}

/*
================
R_DebugPolygon
================
*/
void R_DebugPolygon( int color, int numPoints, float *points ) {
	// FIXME: implement this
#if 0
	int		i;

	GL_State( GLS_DEPTHMASK_TRUE | GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE );

	// draw solid shade

	qglColor3f( color&1, (color>>1)&1, (color>>2)&1 );
	qglBegin( GL_POLYGON );
	for ( i = 0 ; i < numPoints ; i++ ) {
		qglVertex3fv( points + i * 3 );
	}
	qglEnd();

	// draw wireframe outline
	GL_State( GLS_POLYMODE_LINE | GLS_DEPTHMASK_TRUE | GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE );
	qglDepthRange( 0, 0 );
	qglColor3f( 1, 1, 1 );
	qglBegin( GL_POLYGON );
	for ( i = 0 ; i < numPoints ; i++ ) {
		qglVertex3fv( points + i * 3 );
	}
	qglEnd();
	qglDepthRange( 0, 1 );
#endif
}

/*
====================
R_DebugGraphics

Visualization aid for movement clipping debugging
====================
*/
void R_DebugGraphics( void ) {
	if ( tr.refdef.rdflags & RDF_NOWORLDMODEL ) {
		return;
	}
	if ( !r_debugSurface->integer ) {
		return;
	}

	R_IssuePendingRenderCommands();

	GL_BindToTMU(tr.whiteImage, TB_COLORMAP);
	GL_Cull( CT_FRONT_SIDED );
	ri.CM_DrawDebugSurface( R_DebugPolygon );
}

#define CIRCLE_LENGTH		25

/*
================
R_DebugCircle
================
*/
void R_DebugCircle(const vec3_t org, float radius, float r, float g, float b, float alpha, qboolean horizontal) {
    int				i;
    float			ang;
	debugline_t* line;
	vec3_t			forward, right;
	vec3_t			pos, lastpos;

	if (!ri.DebugLines || !ri.numDebugLines) {
		return;
	}

	if (horizontal)
	{
		VectorSet(forward, 1, 0, 0);
		VectorSet(right, 0, 1, 0);
	}
	else
	{
		VectorCopy(tr.refdef.viewaxis[1], right);
		VectorCopy(tr.refdef.viewaxis[2], forward);
	}

	VectorClear(pos);
	VectorClear(lastpos);

	for (i = 0; i < CIRCLE_LENGTH; i++) {
		VectorCopy(pos, lastpos);

		ang = DEG2RAD((float)(i * 15));
		pos[0] = (org[0] + sin(ang) * radius * forward[0]) +
			cos(ang) * radius * right[0];
		pos[1] = (org[1] + sin(ang) * radius * forward[1]) +
			cos(ang) * radius * right[1];
		pos[2] = (org[2] + sin(ang) * radius * forward[2]) +
			cos(ang) * radius * right[2];

		if (i > 0)
		{
			if (*ri.numDebugLines >= r_numdebuglines->integer) {
				ri.Printf(PRINT_ALL, "R_DebugCircle: Exceeded MAX_DEBUG_LINES\n");
				return;
			}

			line = &(*ri.DebugLines)[*ri.numDebugLines];
			(*ri.numDebugLines)++;
			VectorCopy(lastpos, line->start);
			VectorCopy(pos, line->end);
			VectorSet(line->color, r, g, b);
			line->alpha = alpha;
			line->width = 1.0;
			line->factor = 1;
			line->pattern = -1;
		}
	}
}

/*
================
R_DebugLine
================
*/
void R_DebugLine(const vec3_t start, const vec3_t end, float r, float g, float b, float alpha) {
	debugline_t* line;

	if (!ri.DebugLines || !ri.numDebugLines) {
		return;
	}

	if (*ri.numDebugLines >= r_numdebuglines->integer) {
		ri.Printf(PRINT_ALL, "R_DebugLine: Exceeded MAX_DEBUG_LINES\n");
		return;
	}

	line = &(*ri.DebugLines)[*ri.numDebugLines];
	(*ri.numDebugLines)++;
	VectorCopy(start, line->start);
	VectorCopy(end, line->end);
	VectorSet(line->color, r, g, b);
	line->alpha = alpha;
	line->width = 1.0;
	line->factor = 1;
	line->pattern = -1;
}

/*
================
R_DrawDebugLines
================
*/
void R_DrawDebugLines(void) {
	// FIXME: unimplemented
#if 0
	debugline_t* line;
	int i;
	float width;
	int factor;
	unsigned short pattern;

	if (!ri.DebugLines || !ri.numDebugLines) {
		return;
	}

	if (!*ri.numDebugLines) {
		return;
	}

	if (tr.refdef.rdflags & RDF_NOWORLDMODEL) {
		return;
	}

	if (tr.viewParms.isPortalSky) {
		return;
	}

	R_IssuePendingRenderCommands();
    GL_BindToTMU(tr.whiteImage, 0);
	if (r_debuglines_depthmask->integer) {
		GL_State(GLS_POLYMODE_LINE | GLS_DEPTHMASK_TRUE);
	} else {
		GL_State(GLS_POLYMODE_LINE);
	}

    qglDisableClientState(GL_COLOR_ARRAY);
    qglDisableClientState(GL_TEXTURE_COORD_ARRAY);

    width = 1.0;
    factor = 4;
    pattern = -1;

    if (r_stipplelines->integer)
    {
        qglEnable(GL_LINE_STIPPLE);
        qglLineStipple(4, -1);
        qglLineWidth(1.0f);
    }

	qglBegin(GL_LINES);

	for (i = 0; i < *ri.numDebugLines; i++) {
		line = &(*ri.DebugLines)[i];

		if (r_stipplelines->integer) {
			if (line->width != width || line->factor != factor || line->pattern != pattern) {
				qglEnd();
				qglLineStipple(line->factor, line->pattern);
                qglLineWidth(line->width);
                qglBegin(GL_LINES);
                factor = line->factor;
                width = line->width;
                pattern = line->pattern;
			}
		}

		qglColor4f(line->color[0], line->color[1], line->color[2], line->alpha);
        qglVertex3fv(line->start);
        qglVertex3fv(line->end);
	}

    qglEnd();

    if (r_stipplelines->integer)
    {
        qglDisable(GL_LINE_STIPPLE);
        qglLineStipple(1, -1);
        qglLineWidth(1.0);
    }

    qglDepthRange(0.0, 1.0);
#endif
}

/*
================
R_DrawDebugLines
================
*/
void R_DrawDebugStrings(void) {
	int i;
	debugstring_t* string;

	if (!ri.DebugStrings || !ri.numDebugStrings) {
		return;
	}

	if (!*ri.numDebugStrings) {
		return;
	}

    if (tr.refdef.rdflags & RDF_NOWORLDMODEL) {
        return;
    }

    if (tr.viewParms.isPortalSky) {
        return;
    }

	for (i = 0; i < *ri.numDebugStrings; i++) {
		string = &(*ri.DebugStrings)[i];

		R_DrawFloatingString(
			tr.pFontDebugStrings,
			string->szText,
			string->pos,
			string->color,
			string->scale,
			64
		);
	}
}


/*
================
R_RenderView

A view may be either the actual camera view,
or a mirror / remote location
================
*/
void R_RenderView (viewParms_t *parms) {
	int		firstDrawSurf;
    int		numDrawSurfs;
    int		firstSpriteSurf;

	if ( parms->viewportWidth <= 0 || parms->viewportHeight <= 0 ) {
		return;
	}

	tr.viewCount++;

	tr.viewParms = *parms;
	tr.viewParms.frameSceneNum = tr.frameSceneNum;
	tr.viewParms.frameCount = tr.frameCount;

    firstDrawSurf = tr.refdef.numDrawSurfs;
    firstSpriteSurf = tr.refdef.numSpriteSurfs;

	tr.viewCount++;

	// set viewParms.world
	R_RotateForViewer ();

	R_SetupProjection(&tr.viewParms, r_zproj->value, tr.viewParms.zFar, qtrue);

	// HZM gl2 re-port (bug-gl2-portalsky): reset the per-view sky portal
	// surface list, mirroring gl1 R_RenderView (gl1 tr_main.c:1832).
	// R_Sky_Reset self-gates when this view IS the portal sky.
	R_Sky_Reset();

	R_GenerateDrawSurfs();

	// if we overflowed MAX_DRAWSURFS, the drawsurfs
	// wrapped around in the buffer and we will be missing
	// the first surfaces, not the last ones
	numDrawSurfs = tr.refdef.numDrawSurfs;
	if ( numDrawSurfs > MAX_DRAWSURFS ) {
		numDrawSurfs = MAX_DRAWSURFS;
	}
	// HZM gl2 shadow hardening: a view whose first index is already at the end sorts an EMPTY list (still
	// cleared, never a negative count or a stale one). Unreachable with the no-wrap cap; kept as a guard.
	if ( r_drawSurfNoWrap && firstDrawSurf > numDrawSurfs ) {
		firstDrawSurf = numDrawSurfs;
	}

	R_SortDrawSurfs( tr.refdef.drawSurfs + firstDrawSurf, numDrawSurfs - firstDrawSurf,
        tr.refdef.spriteSurfs + firstSpriteSurf, tr.refdef.numSpriteSurfs - firstSpriteSurf
	);

	// draw main system development information (surface outlines, etc)
	R_DebugGraphics();
}


void R_RenderDlightCubemaps(const refdef_t *fd)
{
	int i;

	for (i = 0; i < tr.refdef.num_dlights; i++)
	{
		viewParms_t		shadowParms;
		int j;

		// use previous frame to determine visible dlights
		if ((1 << i) & tr.refdef.dlightMask)
			continue;

		Com_Memset( &shadowParms, 0, sizeof( shadowParms ) );

		shadowParms.viewportX = tr.refdef.x;
		shadowParms.viewportY = glConfig.vidHeight - ( tr.refdef.y + PSHADOW_MAP_SIZE );
		shadowParms.viewportWidth = PSHADOW_MAP_SIZE;
		shadowParms.viewportHeight = PSHADOW_MAP_SIZE;
		shadowParms.isPortal = qfalse;
		shadowParms.isMirror = qtrue; // because it is

		shadowParms.fovX = 90;
		shadowParms.fovY = 90;

		shadowParms.flags = VPF_SHADOWMAP | VPF_DEPTHSHADOW | VPF_NOVIEWMODEL;
		shadowParms.zFar = tr.refdef.dlights[i].radius;

		VectorCopy( tr.refdef.dlights[i].origin, shadowParms.or.origin );

		for (j = 0; j < 6; j++)
		{
			switch(j)
			{
				case 0:
					// -X
					VectorSet( shadowParms.or.axis[0], -1,  0,  0);
					VectorSet( shadowParms.or.axis[1],  0,  0, -1);
					VectorSet( shadowParms.or.axis[2],  0,  1,  0);
					break;
				case 1: 
					// +X
					VectorSet( shadowParms.or.axis[0],  1,  0,  0);
					VectorSet( shadowParms.or.axis[1],  0,  0,  1);
					VectorSet( shadowParms.or.axis[2],  0,  1,  0);
					break;
				case 2: 
					// -Y
					VectorSet( shadowParms.or.axis[0],  0, -1,  0);
					VectorSet( shadowParms.or.axis[1],  1,  0,  0);
					VectorSet( shadowParms.or.axis[2],  0,  0, -1);
					break;
				case 3: 
					// +Y
					VectorSet( shadowParms.or.axis[0],  0,  1,  0);
					VectorSet( shadowParms.or.axis[1],  1,  0,  0);
					VectorSet( shadowParms.or.axis[2],  0,  0,  1);
					break;
				case 4:
					// -Z
					VectorSet( shadowParms.or.axis[0],  0,  0, -1);
					VectorSet( shadowParms.or.axis[1],  1,  0,  0);
					VectorSet( shadowParms.or.axis[2],  0,  1,  0);
					break;
				case 5:
					// +Z
					VectorSet( shadowParms.or.axis[0],  0,  0,  1);
					VectorSet( shadowParms.or.axis[1], -1,  0,  0);
					VectorSet( shadowParms.or.axis[2],  0,  1,  0);
					break;
			}

			R_RenderView(&shadowParms);
			R_AddCapShadowmapCmd( i, j );
		}
	}
}


// HZM gl2 dynamic-light cast shadows: the "render the depth maps" half of
// R_RenderPshadowMaps, lifted verbatim into its own function so the dlight-driven builder
// below can reuse it instead of duplicating ~80 lines of view setup. Pure code motion -
// R_RenderPshadowMaps' own call passes (0, num_pshadows, VPF_NONE), which is exactly the
// loop it replaced.
static void R_RenderPshadowMapRange( int firstShadow, int numShadows, int extraViewFlags );

void R_RenderPshadowMaps(const refdef_t *fd)
{
	int i;

	// first, make a list of shadows
	for ( i = 0; i < tr.refdef.num_entities; i++)
	{
		trRefEntity_t *ent = &tr.refdef.entities[i];

		if((ent->e.renderfx & (RF_FIRST_PERSON | RF_NOSHADOW | RF_HZM_PIPONLY)))   // [demo-pip] a corner-view-only body casts nothing
			continue;

		//if((ent->e.renderfx & RF_THIRD_PERSON))
			//continue;

		if (ent->e.reType == RT_MODEL)
		{
			model_t *model = R_GetModelByHandle( ent->e.hModel );
			pshadow_t shadow;
			float radius = 0.0f;
			float scale = 1.0f;
			vec3_t diff;
			int j;

			if (!model)
				continue;

			if (ent->e.nonNormalizedAxes)
			{
				scale = VectorLength( ent->e.axis[0] );
			}

			switch (model->type)
			{
				case MOD_MESH:
				{
					mdvFrame_t *frame = &model->mdv[0]->frames[ent->e.frame];

					radius = frame->radius * scale;
				}
				break;

				case MOD_MDR:
				{
					// FIXME: never actually tested this
					mdrHeader_t *header = model->modelData;
					int frameSize = (size_t)( &((mdrFrame_t *)0)->bones[ header->numBones ] );
					mdrFrame_t *frame = ( mdrFrame_t * ) ( ( byte * ) header + header->ofsFrames + frameSize * ent->e.frame);

					radius = frame->radius;
				}
				break;
				case MOD_IQM:
				{
					// FIXME: never actually tested this
					iqmData_t *data = model->modelData;
					vec3_t diag;
					float *framebounds;

					framebounds = data->bounds + 6*ent->e.frame;
					VectorSubtract( framebounds+3, framebounds, diag );
					radius = 0.5f * VectorLength( diag );
				}
				break;
				// OPENMOHAA-specific stuff
				//=========================
				case MOD_TIKI:
					radius = ri.TIKI_GlobalRadius(model->d.tiki);
                    break;
				case MOD_SPRITE:
				{
					float w;

					radius = model->d.sprite->width * model->d.sprite->scale * 0.5;
					w = model->d.sprite->height * model->d.sprite->scale * 0.5;

					if (radius <= w) {
						radius = w;
					}
				}
					break;
				//=========================

				default:
					break;
			}

			if (!radius)
				continue;

			// Cull entities that are behind the viewer by more than lightRadius
			VectorSubtract(ent->e.origin, fd->vieworg, diff);
			if (DotProduct(diff, fd->viewaxis[0]) < -r_pshadowDist->value)
				continue;

			memset(&shadow, 0, sizeof(shadow));

			shadow.numEntities = 1;
			shadow.entityNums[0] = i;
			shadow.viewRadius = radius;
			shadow.lightRadius = r_pshadowDist->value;
			VectorCopy(ent->e.origin, shadow.viewOrigin);
			shadow.sort = DotProduct(diff, diff) / (radius * radius);
			VectorCopy(ent->e.origin, shadow.entityOrigins[0]);
			shadow.entityRadiuses[0] = radius;

			for (j = 0; j < MAX_CALC_PSHADOWS; j++)
			{
				pshadow_t swap;

				if (j + 1 > tr.refdef.num_pshadows)
				{
					tr.refdef.num_pshadows = j + 1;
					tr.refdef.pshadows[j] = shadow;
					break;
				}

				// sort shadows by distance from camera divided by radius
				// FIXME: sort better
				if (tr.refdef.pshadows[j].sort <= shadow.sort)
					continue;

				swap = tr.refdef.pshadows[j];
				tr.refdef.pshadows[j] = shadow;
				shadow = swap;
			}
		}
	}

	// next, merge touching pshadows
	for ( i = 0; i < tr.refdef.num_pshadows; i++)
	{
		pshadow_t *ps1 = &tr.refdef.pshadows[i];
		int j;

		for (j = i + 1; j < tr.refdef.num_pshadows; j++)
		{
			pshadow_t *ps2 = &tr.refdef.pshadows[j];
			int k;
			qboolean touch;

			if (ps1->numEntities == 8)
				break;

			touch = qfalse;
			if (SpheresIntersect(ps1->viewOrigin, ps1->viewRadius, ps2->viewOrigin, ps2->viewRadius))
			{
				for (k = 0; k < ps1->numEntities; k++)
				{
					if (SpheresIntersect(ps1->entityOrigins[k], ps1->entityRadiuses[k], ps2->viewOrigin, ps2->viewRadius))
					{
						touch = qtrue;
						break;
					}
				}
			}

			if (touch)
			{
				vec3_t newOrigin;
				float newRadius;

				BoundingSphereOfSpheres(ps1->viewOrigin, ps1->viewRadius, ps2->viewOrigin, ps2->viewRadius, newOrigin, &newRadius);
				VectorCopy(newOrigin, ps1->viewOrigin);
				ps1->viewRadius = newRadius;

				ps1->entityNums[ps1->numEntities] = ps2->entityNums[0];
				VectorCopy(ps2->viewOrigin, ps1->entityOrigins[ps1->numEntities]);
				ps1->entityRadiuses[ps1->numEntities] = ps2->viewRadius;

				ps1->numEntities++;

				for (k = j; k < tr.refdef.num_pshadows - 1; k++)
				{
					tr.refdef.pshadows[k] = tr.refdef.pshadows[k + 1];
				}

				j--;
				tr.refdef.num_pshadows--;
			}
		}
	}

	// cap number of drawn pshadows
	if (tr.refdef.num_pshadows > MAX_DRAWN_PSHADOWS)
	{
		tr.refdef.num_pshadows = MAX_DRAWN_PSHADOWS;
	}

	// next, fill up the rest of the shadow info
	for ( i = 0; i < tr.refdef.num_pshadows; i++)
	{
		pshadow_t *shadow = &tr.refdef.pshadows[i];
		vec3_t up;
		vec3_t ambientLight, directedLight, lightDir;

		VectorSet(lightDir, 0.57735f, 0.57735f, 0.57735f);
#if 1
		R_LightForPoint(shadow->viewOrigin, ambientLight, directedLight, lightDir);

		// sometimes there's no light
		if (DotProduct(lightDir, lightDir) < 0.9f)
			VectorSet(lightDir, 0.0f, 0.0f, 1.0f);
#endif

		if (shadow->viewRadius * 3.0f > shadow->lightRadius)
		{
			shadow->lightRadius = shadow->viewRadius * 3.0f;
		}

		VectorMA(shadow->viewOrigin, shadow->viewRadius, lightDir, shadow->lightOrigin);

		// make up a projection, up doesn't matter
		VectorScale(lightDir, -1.0f, shadow->lightViewAxis[0]);
		VectorSet(up, 0, 0, -1);

		if ( fabsf(DotProduct(up, shadow->lightViewAxis[0])) > 0.9f )
		{
			VectorSet(up, -1, 0, 0);
		}

		CrossProduct(shadow->lightViewAxis[0], up, shadow->lightViewAxis[1]);
		VectorNormalize(shadow->lightViewAxis[1]);
		CrossProduct(shadow->lightViewAxis[0], shadow->lightViewAxis[1], shadow->lightViewAxis[2]);

		VectorCopy(shadow->lightViewAxis[0], shadow->cullPlane.normal);
		shadow->cullPlane.dist = DotProduct(shadow->cullPlane.normal, shadow->lightOrigin);
		shadow->cullPlane.type = PLANE_NON_AXIAL;
		SetPlaneSignbits(&shadow->cullPlane);
	}

	// next, render shadowmaps
	R_RenderPshadowMapRange( 0, tr.refdef.num_pshadows, VPF_NONE );
}


/*
=====================
R_RenderPshadowMapRange

HZM gl2: the depth-map rendering half of R_RenderPshadowMaps, unchanged except that it
takes an explicit [firstShadow, firstShadow+numShadows) range and an extra view-flag mask.
Both callers (upstream's lightgrid-driven R_RenderPshadowMaps and the dlight-driven
R_RenderDlightShadowMaps) share it, so their view setup can never drift apart.

`i` indexes tr.refdef.pshadows[] AND tr.pshadowFbos[]/tr.pshadowMaps[] - the receive pass
(ProjectPshadowVBOGLSL) binds tr.pshadowMaps[l] for shadow l, so the two must stay in
lockstep. Callers must therefore keep firstShadow+numShadows <= MAX_DRAWN_PSHADOWS.
=====================
*/
static void R_RenderPshadowMapRange( int firstShadow, int numShadows, int extraViewFlags )
{
	viewParms_t		shadowParms;
	int i;

	for ( i = firstShadow; i < firstShadow + numShadows; i++)
	{
		int firstDrawSurf;
		int firstSpriteSurf;
		pshadow_t *shadow = &tr.refdef.pshadows[i];
		int j;

		Com_Memset( &shadowParms, 0, sizeof( shadowParms ) );

		if (glRefConfig.framebufferObject)
		{
			shadowParms.viewportX = 0;
			shadowParms.viewportY = 0;
		}
		else
		{
			shadowParms.viewportX = tr.refdef.x;
			shadowParms.viewportY = glConfig.vidHeight - ( tr.refdef.y + PSHADOW_MAP_SIZE );
		}
		shadowParms.viewportWidth = PSHADOW_MAP_SIZE;
		shadowParms.viewportHeight = PSHADOW_MAP_SIZE;
		shadowParms.isPortal = qfalse;
		shadowParms.isMirror = qfalse;

		shadowParms.fovX = 90;
		shadowParms.fovY = 90;

		if (glRefConfig.framebufferObject)
			shadowParms.targetFbo = tr.pshadowFbos[i];

		shadowParms.flags = (viewParmFlags_t)( VPF_DEPTHSHADOW | VPF_NOVIEWMODEL | extraViewFlags );
		shadowParms.zFar = shadow->lightRadius;

		VectorCopy(shadow->lightOrigin, shadowParms.or.origin);
		
		VectorCopy(shadow->lightViewAxis[0], shadowParms.or.axis[0]);
		VectorCopy(shadow->lightViewAxis[1], shadowParms.or.axis[1]);
		VectorCopy(shadow->lightViewAxis[2], shadowParms.or.axis[2]);

		{
			tr.viewCount++;

			tr.viewParms = shadowParms;
			tr.viewParms.frameSceneNum = tr.frameSceneNum;
			tr.viewParms.frameCount = tr.frameCount;

            firstDrawSurf = tr.refdef.numDrawSurfs;
            firstSpriteSurf = tr.refdef.numSpriteSurfs;

			tr.viewCount++;

			// set viewParms.world
			R_RotateForViewer ();

			{
				float xmin, xmax, ymin, ymax, znear, zfar;
				viewParms_t *dest = &tr.viewParms;
				vec3_t pop;

				xmin = ymin = -shadow->viewRadius;
				xmax = ymax = shadow->viewRadius;
				znear = 0;
				zfar = shadow->lightRadius;

				dest->projectionMatrix[0] = 2 / (xmax - xmin);
				dest->projectionMatrix[4] = 0;
				dest->projectionMatrix[8] = (xmax + xmin) / (xmax - xmin);
				dest->projectionMatrix[12] =0;

				dest->projectionMatrix[1] = 0;
				dest->projectionMatrix[5] = 2 / (ymax - ymin);
				dest->projectionMatrix[9] = ( ymax + ymin ) / (ymax - ymin);	// normally 0
				dest->projectionMatrix[13] = 0;

				dest->projectionMatrix[2] = 0;
				dest->projectionMatrix[6] = 0;
				dest->projectionMatrix[10] = 2 / (zfar - znear);
				dest->projectionMatrix[14] = 0;

				dest->projectionMatrix[3] = 0;
				dest->projectionMatrix[7] = 0;
				dest->projectionMatrix[11] = 0;
				dest->projectionMatrix[15] = 1;

				VectorScale(dest->or.axis[1],  1.0f, dest->frustum[0].normal);
				VectorMA(dest->or.origin, -shadow->viewRadius, dest->frustum[0].normal, pop);
				dest->frustum[0].dist = DotProduct(pop, dest->frustum[0].normal);

				VectorScale(dest->or.axis[1], -1.0f, dest->frustum[1].normal);
				VectorMA(dest->or.origin, -shadow->viewRadius, dest->frustum[1].normal, pop);
				dest->frustum[1].dist = DotProduct(pop, dest->frustum[1].normal);

				VectorScale(dest->or.axis[2],  1.0f, dest->frustum[2].normal);
				VectorMA(dest->or.origin, -shadow->viewRadius, dest->frustum[2].normal, pop);
				dest->frustum[2].dist = DotProduct(pop, dest->frustum[2].normal);

				VectorScale(dest->or.axis[2], -1.0f, dest->frustum[3].normal);
				VectorMA(dest->or.origin, -shadow->viewRadius, dest->frustum[3].normal, pop);
				dest->frustum[3].dist = DotProduct(pop, dest->frustum[3].normal);

				VectorScale(dest->or.axis[0], -1.0f, dest->frustum[4].normal);
				VectorMA(dest->or.origin, -shadow->lightRadius, dest->frustum[4].normal, pop);
				dest->frustum[4].dist = DotProduct(pop, dest->frustum[4].normal);

				for (j = 0; j < 5; j++)
				{
					dest->frustum[j].type = PLANE_NON_AXIAL;
					SetPlaneSignbits (&dest->frustum[j]);
				}

				dest->flags |= VPF_FARPLANEFRUSTUM;
			}

			for (j = 0; j < shadow->numEntities; j++)
			{
				R_AddEntitySurface(shadow->entityNums[j]);
			}

			if ( r_drawSurfNoWrap ) {
				// HZM gl2 shadow hardening: clamp the range; an exhausted list gives an empty (cleared) map
				int lastDrawSurf = MIN( tr.refdef.numDrawSurfs, MAX_DRAWSURFS );
				if ( firstDrawSurf > lastDrawSurf ) {
					firstDrawSurf = lastDrawSurf;
				}
				R_SortDrawSurfs( tr.refdef.drawSurfs + firstDrawSurf, lastDrawSurf - firstDrawSurf,
					tr.refdef.spriteSurfs + firstSpriteSurf, tr.refdef.numSpriteSurfs - firstSpriteSurf
				);
			} else {
			R_SortDrawSurfs( tr.refdef.drawSurfs + firstDrawSurf, tr.refdef.numDrawSurfs - firstDrawSurf,
				tr.refdef.spriteSurfs + firstSpriteSurf, tr.refdef.numSpriteSurfs - firstSpriteSurf
			);
			}

			if (!glRefConfig.framebufferObject)
				R_AddCapShadowmapCmd( i, -1 );
		}
	}
}


/*
================================================================================
HZM gl2 DYNAMIC-LIGHT CAST SHADOWS (r_hzmDlightShadows)

Upstream rend2 builds its projected shadows from R_LightForPoint - the STATIC lightgrid
direction - and only when r_shadows == 4, which MOHAA's cg_shadows never is. Everything
downstream of the shadow LIST, though, is light-agnostic: R_PshadowSurface culls world
surfaces against pshadow_t::lightOrigin/lightRadius/cullPlane, and pshadow_fp.glsl does a
genuine point-light falloff `1 - |frag-lightOrigin|^2 / lightRadius^2` around that same
origin. So the list is the only thing that has to change to turn it into a dynamic-light
shadow system: put the DLIGHT's origin in lightOrigin and its radius in lightRadius, and
the existing receive pass produces a shadow that is cast away from the flash and fades out
at the edge of the flash's reach.

Where the lights come from in THIS game (all default-on, no content work needed):
  cgame  cg_parsemsg.cpp   coop_muzzleLight 160  55 ms per bullet, ANY shooter
  cgame  cg_parsemsg.cpp   coop_explLight   420 260 ms per explosion
  cgame  cg_ents.c         CG_EntityEffects: every entity carrying constantLight
  fgame  explosion.cpp / weaputils.cpp  dlight_radius on explosions and projectiles
  fgame  entity.cpp        script setLight/lightRadius/lightStyle on any entity
Transient cgame lights shrink as they fade (radius * f), which is what makes
r_hzmDlightShadowMinRadius double as a "only while it is still bright" gate.

GEOMETRY NOTE - why pshadow_t::lightOrigin is NOT the dlight's position.
The depth map is an ORTHOGRAPHIC slab of half-width viewRadius around the light axis,
spanning depth 0..lightRadius forward from lightOrigin, and pshadow_fp reconstructs (s,t)
as the fragment's offset from that axis divided by viewRadius. Because s and t are measured
PERPENDICULAR to the axis, sliding lightOrigin along the axis does not move the shadow at
all - it only chooses the depth range and where the distance falloff is measured from.
That freedom is what makes the feature workable: pinning lightOrigin to the real dlight
would require the caster to fit inside 0..dlightRadius, i.e. d + viewRadius <= radius, and
a 53-unit actor (TIKI_GlobalRadius for a standing human is 0.7 * |bbox|, roughly 53) simply
cannot fit inside a 160-unit muzzle flash at any useful distance. So, exactly as upstream
does, lightOrigin sits on the caster's bounding sphere facing the light, and lightRadius
becomes the light's REMAINING reach past that point - which is what makes the shadow fade
out roughly where the light itself dies, floored at 3*viewRadius so the caster (diameter
2*viewRadius) can never be clipped by the far plane.
The dlight's actual position is still what sets the shadow's DIRECTION, which is the whole
point. What is given up is an exactly physical falloff origin.
================================================================================
*/

/*
=====================
R_DlightShadowCasterRadius

Bounding-sphere radius of a potential caster, or 0 if it must not cast. Deliberately
narrower than R_RenderPshadowMaps' switch: MOD_SPRITE is excluded (FX billboards - muzzle
flashes and smoke puffs casting shadows of themselves is not a feature), and MOD_MDR /
MOD_IQM are excluded because MOHAA ships neither and upstream flags both "never actually
tested this".
=====================
*/
static float R_DlightShadowCasterRadius( const trRefEntity_t *ent )
{
	model_t *model;
	float    scale = 1.0f;

	if ( ent->e.reType != RT_MODEL ) {
		return 0.0f;
	}

	model = R_GetModelByHandle( ent->e.hModel );
	if ( !model ) {
		return 0.0f;
	}

	if ( ent->e.nonNormalizedAxes ) {
		scale = VectorLength( ent->e.axis[0] );
	}

	switch ( model->type )
	{
		case MOD_TIKI:
			if ( !model->d.tiki ) {
				return 0.0f;
			}
			// TIKI entities are scaled by refEntity_t::scale, not by the axes
			// (tr_model.cpp R_AddSkelSurfaces: tiki_scale = load_scale * e.scale).
			// Upstream's R_RenderPshadowMaps drops this and undersizes the slab for any
			// scaled model; the real per-entity R_GetRadius cannot be used here because it
			// calls R_UpdatePoseInternal, which has side effects we must not trigger once
			// per light per entity.
			if ( ent->e.scale > 0.0f ) {
				scale *= ent->e.scale;
			}
			return ri.TIKI_GlobalRadius( model->d.tiki ) * scale;

		case MOD_MESH:
			if ( !model->mdv[0] || ent->e.frame < 0 || ent->e.frame >= model->mdv[0]->numFrames ) {
				return 0.0f;
			}
			return model->mdv[0]->frames[ent->e.frame].radius * scale;

		default:
			return 0.0f;
	}
}

/*
=====================
R_FinalizeDlightPshadow

Turn a collected caster sphere into a renderable pshadow lit by dl. Returns qfalse if the
sphere no longer satisfies the two geometric requirements above, in which case the caller
drops it - that is the post-merge re-check.
=====================
*/
static qboolean R_FinalizeDlightPshadow( pshadow_t *ps, const dlight_t *dl, qboolean spotMask )
{
	vec3_t up, dirToLight;
	float  d, reach;

	VectorSubtract( dl->origin, ps->viewOrigin, dirToLight );
	d = VectorNormalize( dirToLight );

	if ( d <= ps->viewRadius * 0.5f ) {
		return qfalse;              // light sits essentially at the caster's centre:
		                            // no stable direction, and it would jitter per frame
	}
	if ( d - ps->viewRadius >= dl->radius ) {
		return qfalse;              // caster lies entirely outside the light's reach
	}

	// Projection origin on the caster's bounding sphere, facing the light. See the
	// GEOMETRY NOTE above: this does not move the shadow, it only guarantees the caster
	// fits in the depth range.
	VectorMA( ps->viewOrigin, ps->viewRadius, dirToLight, ps->lightOrigin );

	// How far the light still reaches past that point - the shadow's length, and the
	// radius pshadow_fp's `1 - dist^2/R^2` falloff uses.
	reach = dl->radius - ( d - ps->viewRadius );
	// HZM gl2 [2026-09-26] S4: a headlight reaches 1100 u, and the receive pass re-draws every world surface inside the
	// slab - its shadow is capped (r_hzmSpotShadowReach), where the pool is faint anyway. Floored just below, as ever.
	if ( spotMask && r_hzmSpotShadowReach && r_hzmSpotShadowReach->value > 0.0f && reach > r_hzmSpotShadowReach->value ) {
		reach = r_hzmSpotShadowReach->value;
	}
	if ( reach < ps->viewRadius * 3.0f ) {
		reach = ps->viewRadius * 3.0f;   // upstream's floor; also keeps the caster
		                                 // (diameter 2*viewRadius) off the far plane
	}
	ps->lightRadius = reach;

	// lightViewAxis[0] is the direction light TRAVELS, i.e. light -> caster.
	VectorScale( dirToLight, -1.0f, ps->lightViewAxis[0] );

	VectorSet( up, 0, 0, -1 );
	if ( fabsf( DotProduct( up, ps->lightViewAxis[0] ) ) > 0.9f ) {
		VectorSet( up, -1, 0, 0 );
	}

	CrossProduct( ps->lightViewAxis[0], up, ps->lightViewAxis[1] );
	VectorNormalize( ps->lightViewAxis[1] );
	CrossProduct( ps->lightViewAxis[0], ps->lightViewAxis[1], ps->lightViewAxis[2] );

	VectorCopy( ps->lightViewAxis[0], ps->cullPlane.normal );
	ps->cullPlane.dist = DotProduct( ps->cullPlane.normal, ps->lightOrigin );
	ps->cullPlane.type = PLANE_NON_AXIAL;
	SetPlaneSignbits( &ps->cullPlane );

	// HZM gl2 [2026-09-26] S4: the cone mask pshadow_fp applies on receive - the shadow exists only where the spot
	// actually lights (inside its cone, within its pool). Zero = no mask (every muzzle flash / explosion shadow).
	if ( spotMask ) {
		VectorCopy( dl->origin, ps->hzmSpotApex );
		ps->hzmSpotApex[3] = dl->radius;
		R_HZM_SpotUniformVec( dl, dl->hzmAxis, qfalse, ps->hzmSpotCone );
	} else {
		VectorSet4( ps->hzmSpotApex, 0.0f, 0.0f, 0.0f, 0.0f );
		VectorSet4( ps->hzmSpotCone, 0.0f, 0.0f, 0.0f, 0.0f );
	}

	return qtrue;
}

/*
=====================
R_RenderDlightShadowMaps
=====================
*/
void R_RenderDlightShadowMaps(const refdef_t *fd)
{
	int   lightOrder[MAX_DLIGHTS];
	float lightScore[MAX_DLIGHTS];
	int   numLights = 0;
	int   maxLights, maxShadows, maxCasters, allowChars;
	float maxDist, maxDistSq, minRadius;
	int   firstShadow;
	int   i, j, k, n;
	int   numCandidateLights = 0;
	// HZM gl2 [2026-09-26] S4 spot shadows
	qboolean spotShadows;
	int      spotCasters, bestSpot = -1, spotUsed = 0;
	float    bestSpotScore = 0.0f;

	if ( !R_DlightShadowsActive() ) {
		return;
	}
	if ( tr.refdef.num_dlights <= 0 || tr.refdef.num_entities <= 0 ) {
		return;
	}

	maxShadows = r_hzmDlightShadowMax->integer;
	if ( maxShadows > MAX_DRAWN_PSHADOWS ) {
		maxShadows = MAX_DRAWN_PSHADOWS;
	}
	// Never stomp shadows another builder already produced this frame (only possible if a
	// user also sets cg_shadows 4, which MOHAA's UI never does).
	firstShadow = tr.refdef.num_pshadows;
	if ( firstShadow >= maxShadows ) {
		return;
	}

	maxLights = r_hzmDlightShadowLights->integer;
	if ( maxLights < 1 ) {
		maxLights = 1;
	} else if ( maxLights > MAX_DLIGHTS ) {
		maxLights = MAX_DLIGHTS;   // lightOrder[]/lightScore[] are MAX_DLIGHTS long
	}

	maxCasters = r_hzmDlightShadowCasters->integer;
	if ( maxCasters < 1 ) {
		maxCasters = 1;
	} else if ( maxCasters > 8 ) {
		maxCasters = 8;   // pshadow_t::entityNums[8]
	}

	maxDist = r_hzmDlightShadowDist->value;
	if ( maxDist <= 0.0f ) {
		maxDist = 1400.0f;
	}
	maxDistSq = maxDist * maxDist;

	minRadius = r_hzmDlightShadowMinRadius->value;
	if ( minRadius < 1.0f ) {
		minRadius = 1.0f;
	}

	allowChars = r_hzmDlightShadowChars->integer;

	spotShadows = R_HZM_SpotShadowsOn();
	spotCasters = r_hzmSpotShadowCasters ? r_hzmSpotShadowCasters->integer : 2;
	if ( spotCasters < 1 ) {
		spotCasters = 1;
	}
	if ( spotCasters > maxCasters ) {
		spotCasters = maxCasters;
	}

	//
	// 1. rank the scene's dlights and keep the best maxLights of them
	//
	for ( i = 0; i < tr.refdef.num_dlights && i < MAX_DLIGHTS; i++ )
	{
		const dlight_t *dl = &tr.refdef.dlights[i];
		vec3_t          diff;
		float           dist, bright, score;
		qboolean        isSpot;

		// HZM gl2 [2026-09-25] Phase R3 NOSHADOW: a light flagged hzm_dlight_noshadow (the cgame headlights - no
		// shipped light sets it) never takes a shadow slot, so a headlight cannot steal one from a muzzle flash.
		// [2026-09-26] S4: while r_hzmSpotShadows is on a SPOT casts anyway, but is ranked APART (below) and can only
		// ever hold ONE light slot, and only when there are two - it never takes a muzzle flash's last one.
		isSpot = ( spotShadows && dl->hzmSpot == HZM_SPOT_READY ) ? qtrue : qfalse;
		if ( ( dl->type & hzm_dlight_noshadow ) && !isSpot ) {
			continue;
		}

		if ( dl->radius < minRadius ) {
			continue;
		}

		bright = dl->color[0];
		if ( dl->color[1] > bright ) { bright = dl->color[1]; }
		if ( dl->color[2] > bright ) { bright = dl->color[2]; }
		if ( bright <= 0.02f ) {
			continue;               // a black light casts nothing worth 4 render passes
		}

		VectorSubtract( dl->origin, fd->vieworg, diff );
		dist = VectorLength( diff );
		if ( dist > maxDist ) {
			continue;
		}
		// behind the viewer by more than its own reach: nothing it lights can be on screen
		if ( DotProduct( diff, fd->viewaxis[0] ) < -dl->radius ) {
			continue;
		}

		numCandidateLights++;

		// bigger, brighter and nearer wins
		score = ( bright * dl->radius ) / ( dist + 1.0f );

		if ( isSpot ) {
			if ( score > bestSpotScore ) {
				bestSpot      = i;
				bestSpotScore = score;
			}
			continue;
		}

		// insertion sort, best first, truncated at maxLights. curIdx/curScore are the
		// value being carried down the list; the outer loop's `i` is never touched.
		{
			int   curIdx   = i;
			float curScore = score;

			for ( j = 0; j < maxLights; j++ )
			{
				int   swapIdx;
				float swapScore;

				if ( j >= numLights ) {
					lightOrder[j] = curIdx;
					lightScore[j] = curScore;
					numLights = j + 1;
					break;
				}
				if ( lightScore[j] >= curScore ) {
					continue;
				}
				swapIdx       = lightOrder[j];
				swapScore     = lightScore[j];
				lightOrder[j] = curIdx;
				lightScore[j] = curScore;
				curIdx        = swapIdx;
				curScore      = swapScore;
			}
		}
	}

	// HZM gl2 [2026-09-26] S4: the best spot takes light slot 0 - built first, so its shadow maps do not flicker with the
	// muzzle flashes competing for the rest - and only when there are at least two slots (one stays a muzzle flash's)
	if ( bestSpot >= 0 && maxLights >= 2 ) {
		if ( numLights > maxLights - 1 ) {
			numLights = maxLights - 1;
		}
		for ( j = numLights; j > 0; j-- ) {
			lightOrder[j] = lightOrder[j - 1];
			lightScore[j] = lightScore[j - 1];
		}
		lightOrder[0] = bestSpot;
		lightScore[0] = bestSpotScore;
		numLights++;
		spotUsed = 1;
	}

	//
	// 2. for each surviving light, collect casters and build the shadow list
	//
	for ( n = 0; n < numLights && tr.refdef.num_pshadows < maxShadows; n++ )
	{
		const dlight_t *dl = &tr.refdef.dlights[ lightOrder[n] ];
		int lightFirst = tr.refdef.num_pshadows;
		int lightCount = 0;
		int writeIdx;
		// HZM gl2 [2026-09-26] S4: this light is the spot ranked above (same test), with its own caster cap
		const qboolean spotLight = ( spotShadows && dl->hzmSpot == HZM_SPOT_READY ) ? qtrue : qfalse;
		const int      lightMaxCasters = spotLight ? spotCasters : maxCasters;

		for ( i = 0; i < tr.refdef.num_entities; i++ )
		{
			trRefEntity_t *ent = &tr.refdef.entities[i];
			pshadow_t      shadow;
			vec3_t         diff;
			float          radius, d;

			if ( ent->e.renderfx & ( RF_FIRST_PERSON | RF_NOSHADOW | RF_DEPTHHACK | RF_SKYENTITY | RF_HZM_PIPONLY ) ) {
				continue;
			}

			radius = R_DlightShadowCasterRadius( ent );
			if ( radius <= 0.0f ) {
				continue;
			}
			// A caster bigger than the light is both physically silly and the one real
			// perf cliff here: lightRadius is floored at 3*viewRadius, so a 400-unit
			// vehicle would claim a 1200-unit shadow volume and R_PshadowSurface would
			// then flag - and ProjectPshadowVBOGLSL re-draw - a large slice of the map.
			if ( radius > dl->radius * 0.75f ) {
				continue;
			}

			// HZM gl2 [2026-09-26] S4: never the lamp's own vehicle, and nothing its cone and pool do not reach
			// (R_HZM_DlightFactorAt = attenuation x sphere-dilated cone, the lit pool's own law)
			if ( spotLight && ( ent->e.entityNumber == dl->hzmOwner
				|| R_HZM_DlightFactorAt( dl, ent->e.origin, radius ) < 0.01f ) ) {
				continue;
			}

			// bIsCharacter actors are the point of the feature, but they are also the
			// entities RB_DepthFillSkip drops from depth passes; if the caller has turned
			// that admission back off, do not spend a depth view rendering nothing.
			if ( !allowChars && ent->e.tiki && ent->e.tiki->a && ent->e.tiki->a->bIsCharacter ) {
				continue;
			}

			// Same two tests R_FinalizeDlightPshadow applies, done early so a hopeless
			// caster never occupies a slot in the (small) per-light window. They are
			// re-applied after the merge step, which grows viewRadius and moves viewOrigin.
			VectorSubtract( ent->e.origin, dl->origin, diff );
			d = VectorLength( diff );
			if ( d <= radius * 0.5f ) {
				continue;           // no stable light direction
			}
			if ( d - radius >= dl->radius ) {
				continue;           // caster entirely outside the light's reach
			}

			VectorSubtract( ent->e.origin, fd->vieworg, diff );
			if ( DotProduct( diff, diff ) > maxDistSq ) {
				continue;
			}

			Com_Memset( &shadow, 0, sizeof( shadow ) );
			shadow.numEntities = 1;
			shadow.entityNums[0] = i;
			shadow.viewRadius = radius;
			VectorCopy( ent->e.origin, shadow.viewOrigin );
			VectorCopy( ent->e.origin, shadow.entityOrigins[0] );
			shadow.entityRadiuses[0] = radius;
			// nearest to the light relative to its own size first - that is the caster
			// whose shadow is largest and sharpest
			shadow.sort = ( d * d ) / ( radius * radius );

			for ( j = 0; j < lightMaxCasters; j++ )
			{
				pshadow_t swap;

				if ( lightFirst + j >= maxShadows ) {
					break;          // global cap reached
				}
				if ( j >= lightCount ) {
					lightCount = j + 1;
					tr.refdef.pshadows[lightFirst + j] = shadow;
					break;
				}
				if ( tr.refdef.pshadows[lightFirst + j].sort <= shadow.sort ) {
					continue;
				}
				swap = tr.refdef.pshadows[lightFirst + j];
				tr.refdef.pshadows[lightFirst + j] = shadow;
				shadow = swap;
			}
		}

		//
		// 3. merge touching casters of THIS light into shared maps. Never across lights -
		//    two lights give the same caster two different lightOrigins, and a merged
		//    pshadow carries exactly one.
		//
		for ( i = lightFirst; i < lightFirst + lightCount; i++ )
		{
			pshadow_t *ps1 = &tr.refdef.pshadows[i];

			for ( j = i + 1; j < lightFirst + lightCount; j++ )
			{
				pshadow_t *ps2 = &tr.refdef.pshadows[j];
				qboolean   touch;

				if ( ps1->numEntities == 8 ) {
					break;
				}

				touch = qfalse;
				if ( SpheresIntersect( ps1->viewOrigin, ps1->viewRadius, ps2->viewOrigin, ps2->viewRadius ) )
				{
					for ( k = 0; k < ps1->numEntities; k++ )
					{
						if ( SpheresIntersect( ps1->entityOrigins[k], ps1->entityRadiuses[k], ps2->viewOrigin, ps2->viewRadius ) )
						{
							touch = qtrue;
							break;
						}
					}
				}

				if ( touch )
				{
					vec3_t newOrigin;
					float  newRadius;

					BoundingSphereOfSpheres( ps1->viewOrigin, ps1->viewRadius, ps2->viewOrigin, ps2->viewRadius, newOrigin, &newRadius );
					VectorCopy( newOrigin, ps1->viewOrigin );
					ps1->viewRadius = newRadius;

					ps1->entityNums[ps1->numEntities] = ps2->entityNums[0];
					VectorCopy( ps2->viewOrigin, ps1->entityOrigins[ps1->numEntities] );
					ps1->entityRadiuses[ps1->numEntities] = ps2->viewRadius;

					ps1->numEntities++;

					for ( k = j; k < lightFirst + lightCount - 1; k++ )
					{
						tr.refdef.pshadows[k] = tr.refdef.pshadows[k + 1];
					}

					j--;
					lightCount--;
				}
			}
		}

		//
		// 4. resolve each surviving sphere against the light, dropping any the merge grew
		//    out of range, and compact the survivors down.
		//
		writeIdx = lightFirst;
		for ( i = lightFirst; i < lightFirst + lightCount; i++ )
		{
			if ( !R_FinalizeDlightPshadow( &tr.refdef.pshadows[i], dl, spotLight ) ) {
				continue;
			}
			if ( writeIdx != i ) {
				tr.refdef.pshadows[writeIdx] = tr.refdef.pshadows[i];
			}
			writeIdx++;
		}

		tr.refdef.num_pshadows = writeIdx;
	}

	//
	// 5. render the depth maps. VPF_PSHADOW is what tells RB_RenderDrawSurfList that this
	//    depth-fill pass is a caster's ONLY chance and character actors must not be
	//    skipped the way they are in the main-view z-prepass.
	//
	if ( tr.refdef.num_pshadows > firstShadow )
	{
		R_RenderPshadowMapRange( firstShadow, tr.refdef.num_pshadows - firstShadow, VPF_PSHADOW );
	}

	if ( r_hzmDlightShadowDebug && r_hzmDlightShadowDebug->integer )
	{
		static int lastPrint = 0;

		if ( tr.refdef.time - lastPrint > 1000 || tr.refdef.time < lastPrint )
		{
			lastPrint = tr.refdef.time;
			ri.Printf( PRINT_ALL,
				"^~^~^ DLSHADOW dlights=%d passed=%d used=%d maps=%d (cap %d) ents=%d spot=%d\n",
				tr.refdef.num_dlights, numCandidateLights, numLights,
				tr.refdef.num_pshadows - firstShadow, maxShadows,
				tr.refdef.num_entities, spotUsed );
		}
	}
}

static float CalcSplit(float n, float f, float i, float m)
{
	return (n * pow(f / n, i / m) + (f - n) * i / m) / 2.0f;
}


void R_RenderSunShadowMaps(const refdef_t *fd, int level)
{
	viewParms_t		shadowParms;
	vec4_t lightDir, lightCol;
	vec3_t lightViewAxis[3];
	vec3_t lightOrigin;
	float splitZNear, splitZFar, splitBias;
	float viewZNear, viewZFar;
	vec3_t lightviewBounds[2];
	qboolean lightViewIndependentOfCameraView = qfalse;

	if (r_forceSun->integer == 2)
	{
		int scale = 32768;
		float angle = (fd->time % scale) / (float)scale * M_PI;
		lightDir[0] = cos(angle);
		lightDir[1] = sin(35.0f * M_PI / 180.0f);
		lightDir[2] = sin(angle) * cos(35.0f * M_PI / 180.0f);
		lightDir[3] = 0.0f;

		if (1) //((fd->time % (scale * 2)) < scale)
		{
			lightCol[0] = 
			lightCol[1] = 
			lightCol[2] = CLAMP(sin(angle) * 2.0f, 0.0f, 1.0f) * 2.0f;
			lightCol[3] = 1.0f;
		}
		else
		{
			lightCol[0] = 
			lightCol[1] = 
			lightCol[2] = CLAMP(sin(angle) * 2.0f * 0.1f, 0.0f, 0.1f);
			lightCol[3] = 1.0f;
		}

		VectorCopy4(lightDir, tr.refdef.sunDir);
		VectorCopy4(lightCol, tr.refdef.sunCol);
		VectorScale4(lightCol, 0.2f, tr.refdef.sunAmbCol);
	}
	else
	{
		VectorCopy4(tr.refdef.sunDir, lightDir);
	}

	viewZNear = r_shadowCascadeZNear->value;
	viewZFar = R_OmahaShadowFar() > 0.0f ? MAX( R_OmahaShadowFar(), 64.0f ) : r_shadowCascadeZFar->value;     // [omahawater] bug-14129
	splitBias = r_shadowCascadeZBias->value;

	switch(level)
	{
		case 0:
		default:
			//splitZNear = r_znear->value;
			//splitZFar  = 256;
			splitZNear = viewZNear;
			splitZFar = CalcSplit(viewZNear, viewZFar, 1, 3) + splitBias;
			break;
		case 1:
			splitZNear = CalcSplit(viewZNear, viewZFar, 1, 3) + splitBias;
			splitZFar = CalcSplit(viewZNear, viewZFar, 2, 3) + splitBias;
			//splitZNear = 256;
			//splitZFar  = 896;
			break;
		case 2:
			splitZNear = CalcSplit(viewZNear, viewZFar, 2, 3) + splitBias;
			splitZFar = viewZFar;
			//splitZNear = 896;
			//splitZFar  = 3072;
			break;
	}
	
	if (level != 3)
		VectorCopy(fd->vieworg, lightOrigin);
	else
		VectorCopy(tr.world->lightGridOrigin, lightOrigin);

	// Make up a projection
	VectorScale(lightDir, -1.0f, lightViewAxis[0]);

	if (level == 3 || lightViewIndependentOfCameraView)
	{
		// Use world up as light view up
		VectorSet(lightViewAxis[2], 0, 0, 1);
	}
	else if (level == 0)
	{
		// Level 0 tries to use a diamond texture orientation relative to camera view
		// Use halfway between camera view forward and left for light view up
		VectorAdd(fd->viewaxis[0], fd->viewaxis[1], lightViewAxis[2]);
	}
	else
	{
		// Use camera view up as light view up
		VectorCopy(fd->viewaxis[2], lightViewAxis[2]);
	}

	// Check if too close to parallel to light direction
	if (fabsf(DotProduct(lightViewAxis[2], lightViewAxis[0])) > 0.9f)
	{
		if (level == 3 || lightViewIndependentOfCameraView)
		{
			// Use world left as light view up
			VectorSet(lightViewAxis[2], 0, 1, 0);
		}
		else if (level == 0)
		{
			// Level 0 tries to use a diamond texture orientation relative to camera view
			// Use halfway between camera view forward and up for light view up
			VectorAdd(fd->viewaxis[0], fd->viewaxis[2], lightViewAxis[2]);
		}
		else
		{
			// Use camera view left as light view up
			VectorCopy(fd->viewaxis[1], lightViewAxis[2]);
		}
	}

	// clean axes
	CrossProduct(lightViewAxis[2], lightViewAxis[0], lightViewAxis[1]);
	VectorNormalize(lightViewAxis[1]);
	CrossProduct(lightViewAxis[0], lightViewAxis[1], lightViewAxis[2]);

	// Create bounds for light projection using slice of view projection
	{
		mat4_t lightViewMatrix;
		vec4_t point, base, lightViewPoint;
		float lx, ly;

		base[3] = 1;
		point[3] = 1;
		lightViewPoint[3] = 1;

		Mat4View(lightViewAxis, lightOrigin, lightViewMatrix);

		ClearBounds(lightviewBounds[0], lightviewBounds[1]);

		if (level != 3)
		{
			// add view near plane
			lx = splitZNear * tan(fd->fov_x * M_PI / 360.0f);
			ly = splitZNear * tan(fd->fov_y * M_PI / 360.0f);
			VectorMA(fd->vieworg, splitZNear, fd->viewaxis[0], base);

			VectorMA(base,   lx, fd->viewaxis[1], point);
			VectorMA(point,  ly, fd->viewaxis[2], point);
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			VectorMA(base,  -lx, fd->viewaxis[1], point);
			VectorMA(point,  ly, fd->viewaxis[2], point);
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			VectorMA(base,   lx, fd->viewaxis[1], point);
			VectorMA(point, -ly, fd->viewaxis[2], point);
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			VectorMA(base,  -lx, fd->viewaxis[1], point);
			VectorMA(point, -ly, fd->viewaxis[2], point);
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);
			

			// add view far plane
			lx = splitZFar * tan(fd->fov_x * M_PI / 360.0f);
			ly = splitZFar * tan(fd->fov_y * M_PI / 360.0f);
			VectorMA(fd->vieworg, splitZFar, fd->viewaxis[0], base);

			VectorMA(base,   lx, fd->viewaxis[1], point);
			VectorMA(point,  ly, fd->viewaxis[2], point);
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			VectorMA(base,  -lx, fd->viewaxis[1], point);
			VectorMA(point,  ly, fd->viewaxis[2], point);
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			VectorMA(base,   lx, fd->viewaxis[1], point);
			VectorMA(point, -ly, fd->viewaxis[2], point);
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			VectorMA(base,  -lx, fd->viewaxis[1], point);
			VectorMA(point, -ly, fd->viewaxis[2], point);
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);
		}
		else
		{
			// use light grid size as level size
			// FIXME: could be tighter
			vec3_t bounds;

			bounds[0] = tr.world->lightGridSize[0] * tr.world->lightGridBounds[0];
			bounds[1] = tr.world->lightGridSize[1] * tr.world->lightGridBounds[1];
			bounds[2] = tr.world->lightGridSize[2] * tr.world->lightGridBounds[2];

			point[0] = tr.world->lightGridOrigin[0];
			point[1] = tr.world->lightGridOrigin[1];
			point[2] = tr.world->lightGridOrigin[2];
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			point[0] = tr.world->lightGridOrigin[0] + bounds[0];
			point[1] = tr.world->lightGridOrigin[1];
			point[2] = tr.world->lightGridOrigin[2];
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			point[0] = tr.world->lightGridOrigin[0];
			point[1] = tr.world->lightGridOrigin[1] + bounds[1];
			point[2] = tr.world->lightGridOrigin[2];
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			point[0] = tr.world->lightGridOrigin[0] + bounds[0];
			point[1] = tr.world->lightGridOrigin[1] + bounds[1];
			point[2] = tr.world->lightGridOrigin[2];
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			point[0] = tr.world->lightGridOrigin[0];
			point[1] = tr.world->lightGridOrigin[1];
			point[2] = tr.world->lightGridOrigin[2] + bounds[2];
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			point[0] = tr.world->lightGridOrigin[0] + bounds[0];
			point[1] = tr.world->lightGridOrigin[1];
			point[2] = tr.world->lightGridOrigin[2] + bounds[2];
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			point[0] = tr.world->lightGridOrigin[0];
			point[1] = tr.world->lightGridOrigin[1] + bounds[1];
			point[2] = tr.world->lightGridOrigin[2] + bounds[2];
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);

			point[0] = tr.world->lightGridOrigin[0] + bounds[0];
			point[1] = tr.world->lightGridOrigin[1] + bounds[1];
			point[2] = tr.world->lightGridOrigin[2] + bounds[2];
			Mat4Transform(lightViewMatrix, point, lightViewPoint);
			AddPointToBounds(lightViewPoint, lightviewBounds[0], lightviewBounds[1]);
		}

		if (!glRefConfig.depthClamp)
			lightviewBounds[0][0] = lightviewBounds[1][0] - 8192;

		// Moving the Light in Texel-Sized Increments
		// from http://msdn.microsoft.com/en-us/library/windows/desktop/ee416324%28v=vs.85%29.aspx
		//
		if (lightViewIndependentOfCameraView)
		{
			float cascadeBound, worldUnitsPerTexel, invWorldUnitsPerTexel;

			cascadeBound = MAX(lightviewBounds[1][0] - lightviewBounds[0][0], lightviewBounds[1][1] - lightviewBounds[0][1]);
			cascadeBound = MAX(cascadeBound, lightviewBounds[1][2] - lightviewBounds[0][2]);
			worldUnitsPerTexel = cascadeBound / tr.sunShadowFbo[level]->width;
			invWorldUnitsPerTexel = 1.0f / worldUnitsPerTexel;

			VectorScale(lightviewBounds[0], invWorldUnitsPerTexel, lightviewBounds[0]);
			lightviewBounds[0][0] = floor(lightviewBounds[0][0]);
			lightviewBounds[0][1] = floor(lightviewBounds[0][1]);
			lightviewBounds[0][2] = floor(lightviewBounds[0][2]);
			VectorScale(lightviewBounds[0], worldUnitsPerTexel, lightviewBounds[0]);

			VectorScale(lightviewBounds[1], invWorldUnitsPerTexel, lightviewBounds[1]);
			lightviewBounds[1][0] = floor(lightviewBounds[1][0]);
			lightviewBounds[1][1] = floor(lightviewBounds[1][1]);
			lightviewBounds[1][2] = floor(lightviewBounds[1][2]);
			VectorScale(lightviewBounds[1], worldUnitsPerTexel, lightviewBounds[1]);
		}

		//ri.Printf(PRINT_ALL, "level %d znear %f zfar %f\n", level, lightviewBounds[0][0], lightviewBounds[1][0]);		
		//ri.Printf(PRINT_ALL, "xmin %f xmax %f ymin %f ymax %f\n", lightviewBounds[0][1], lightviewBounds[1][1], -lightviewBounds[1][2], -lightviewBounds[0][2]);
	}

	{
		int firstDrawSurf;
		int firstSpriteSurf;

		Com_Memset( &shadowParms, 0, sizeof( shadowParms ) );

		if (glRefConfig.framebufferObject)
		{
			shadowParms.viewportX = 0;
			shadowParms.viewportY = 0;
		}
		else
		{
			shadowParms.viewportX = tr.refdef.x;
			shadowParms.viewportY = glConfig.vidHeight - ( tr.refdef.y + tr.sunShadowFbo[level]->height );
		}
		shadowParms.viewportWidth  = tr.sunShadowFbo[level]->width;
		shadowParms.viewportHeight = tr.sunShadowFbo[level]->height;
		shadowParms.isPortal = qfalse;
		shadowParms.isMirror = qfalse;

		shadowParms.fovX = 90;
		shadowParms.fovY = 90;

		if (glRefConfig.framebufferObject)
			shadowParms.targetFbo = tr.sunShadowFbo[level];

		shadowParms.flags = VPF_DEPTHSHADOW | VPF_DEPTHCLAMP | VPF_ORTHOGRAPHIC | VPF_NOVIEWMODEL;
		shadowParms.zFar = lightviewBounds[1][0];

		// HZM gl2 real character shadows: tag which cascade this is so R_AddSkelSurfaces can
		// budget character casters per cascade. 1-based, because the Com_Memset above (and
		// every other view setup) zeroes the field, so 0 reliably means "not a sun cascade
		// view". This propagates to the backend for free: R_AddDrawSurfCmd copies tr.viewParms
		// whole and tr.viewParms is assigned from shadowParms just below.
		shadowParms.shadowCascade = level + 1;

		VectorCopy(lightOrigin, shadowParms.or.origin);
		
		VectorCopy(lightViewAxis[0], shadowParms.or.axis[0]);
		VectorCopy(lightViewAxis[1], shadowParms.or.axis[1]);
		VectorCopy(lightViewAxis[2], shadowParms.or.axis[2]);

		VectorCopy(lightOrigin, shadowParms.pvsOrigin );

		{
			tr.viewCount++;

			tr.viewParms = shadowParms;
			tr.viewParms.frameSceneNum = tr.frameSceneNum;
			tr.viewParms.frameCount = tr.frameCount;

			firstDrawSurf = tr.refdef.numDrawSurfs;
			firstSpriteSurf = tr.refdef.numSpriteSurfs;

			tr.viewCount++;

			// set viewParms.world
			R_RotateForViewer ();

			R_SetupProjectionOrtho(&tr.viewParms, lightviewBounds);

			R_AddWorldSurfaces ();

			R_AddPolygonSurfaces();

			R_AddEntitySurfaces ();

			if ( r_drawSurfNoWrap ) {
				// HZM gl2 shadow hardening: there was NO clamp here - an overflow made the radix sort run past
				// the end of the list. Clamp; an exhausted list gives an empty (cleared) map, never a stale one.
				int lastDrawSurf = MIN( tr.refdef.numDrawSurfs, MAX_DRAWSURFS );
				if ( firstDrawSurf > lastDrawSurf ) {
					firstDrawSurf = lastDrawSurf;
				}
				R_SortDrawSurfs( tr.refdef.drawSurfs + firstDrawSurf, lastDrawSurf - firstDrawSurf,
					tr.refdef.spriteSurfs + firstSpriteSurf, tr.refdef.numSpriteSurfs - firstSpriteSurf );
			} else {
			R_SortDrawSurfs( tr.refdef.drawSurfs + firstDrawSurf, tr.refdef.numDrawSurfs - firstDrawSurf,
				tr.refdef.spriteSurfs + firstSpriteSurf, tr.refdef.numSpriteSurfs - firstSpriteSurf );
			}
		}

		Mat4Multiply(tr.viewParms.projectionMatrix, tr.viewParms.world.modelMatrix, tr.refdef.sunShadowMvp[level]);
	}
}

void R_RenderCubemapSide( int cubemapIndex, int cubemapSide, qboolean subscene )
{
	refdef_t refdef;
	viewParms_t	parms;

	memset( &refdef, 0, sizeof( refdef ) );
	refdef.rdflags = 0;
	VectorCopy(tr.cubemaps[cubemapIndex].origin, refdef.vieworg);

	switch(cubemapSide)
	{
		case 0:
			// -X
			VectorSet( refdef.viewaxis[0], -1,  0,  0);
			VectorSet( refdef.viewaxis[1],  0,  0, -1);
			VectorSet( refdef.viewaxis[2],  0,  1,  0);
			break;
		case 1: 
			// +X
			VectorSet( refdef.viewaxis[0],  1,  0,  0);
			VectorSet( refdef.viewaxis[1],  0,  0,  1);
			VectorSet( refdef.viewaxis[2],  0,  1,  0);
			break;
		case 2: 
			// -Y
			VectorSet( refdef.viewaxis[0],  0, -1,  0);
			VectorSet( refdef.viewaxis[1],  1,  0,  0);
			VectorSet( refdef.viewaxis[2],  0,  0, -1);
			break;
		case 3: 
			// +Y
			VectorSet( refdef.viewaxis[0],  0,  1,  0);
			VectorSet( refdef.viewaxis[1],  1,  0,  0);
			VectorSet( refdef.viewaxis[2],  0,  0,  1);
			break;
		case 4:
			// -Z
			VectorSet( refdef.viewaxis[0],  0,  0, -1);
			VectorSet( refdef.viewaxis[1],  1,  0,  0);
			VectorSet( refdef.viewaxis[2],  0,  1,  0);
			break;
		case 5:
			// +Z
			VectorSet( refdef.viewaxis[0],  0,  0,  1);
			VectorSet( refdef.viewaxis[1], -1,  0,  0);
			VectorSet( refdef.viewaxis[2],  0,  1,  0);
			break;
	}

	refdef.fov_x = 90;
	refdef.fov_y = 90;

	refdef.x = 0;
	refdef.y = 0;
	refdef.width = tr.renderCubeFbo->width;
	refdef.height = tr.renderCubeFbo->height;

	refdef.time = 0;

	if (!subscene)
	{
		RE_BeginScene(&refdef);

		// FIXME: sun shadows aren't rendered correctly in cubemaps
		// fix involves changing r_FBufScale to fit smaller cubemap image size, or rendering cubemap to framebuffer first
		if(0) //(glRefConfig.framebufferObject && r_sunlightMode->integer && (r_forceSun->integer || tr.sunShadows))
		{
			R_RenderSunShadowMaps(&refdef, 0);
			R_RenderSunShadowMaps(&refdef, 1);
			R_RenderSunShadowMaps(&refdef, 2);
			R_RenderSunShadowMaps(&refdef, 3);
		}
	}

	{
		vec3_t ambient, directed, lightDir;
		float scale;

		R_LightForPoint(tr.refdef.vieworg, ambient, directed, lightDir);
		scale = directed[0] + directed[1] + directed[2] + ambient[0] + ambient[1] + ambient[2] + 1.0f;

		// only print message for first side
		if (scale < 1.0001f && cubemapSide == 0)
		{
			ri.Printf(PRINT_ALL, "cubemap %d %s (%f, %f, %f) is outside the lightgrid or inside a wall!\n", cubemapIndex, tr.cubemaps[cubemapIndex].name, tr.refdef.vieworg[0], tr.refdef.vieworg[1], tr.refdef.vieworg[2]);
		}
	}

	Com_Memset( &parms, 0, sizeof( parms ) );

	parms.viewportX = 0;
	parms.viewportY = 0;
	parms.viewportWidth = tr.renderCubeFbo->width;
	parms.viewportHeight = tr.renderCubeFbo->height;
	parms.isPortal = qfalse;
	parms.isMirror = qtrue;
	parms.flags =  VPF_NOVIEWMODEL | VPF_NOCUBEMAPS;

	parms.fovX = 90;
	parms.fovY = 90;

	VectorCopy( refdef.vieworg, parms.or.origin );
	VectorCopy( refdef.viewaxis[0], parms.or.axis[0] );
	VectorCopy( refdef.viewaxis[1], parms.or.axis[1] );
	VectorCopy( refdef.viewaxis[2], parms.or.axis[2] );

	VectorCopy( refdef.vieworg, parms.pvsOrigin );

	// FIXME: sun shadows aren't rendered correctly in cubemaps
	// fix involves changing r_FBufScale to fit smaller cubemap image size, or rendering cubemap to framebuffer first
	if (0) //(r_depthPrepass->value && ((r_forceSun->integer) || tr.sunShadows))
	{
		parms.flags = VPF_USESUNLIGHT;
	}

	parms.targetFbo = tr.renderCubeFbo;
	parms.targetFboLayer = cubemapSide;
	parms.targetFboCubemapIndex = cubemapIndex;

	R_RenderView(&parms);

	if (!subscene)
		RE_EndScene();
}

//
// OPENMOHAA-specific stuff
//

void R_AdjustVisBoundsForSprite(refSprite_t* ent, viewParms_t* viewParms, orientationr_t* or )
{
	if (tr.viewParms.visBounds[0][0] > ent->origin[0] - ent->scale) {
		tr.viewParms.visBounds[0][0] = ent->origin[0] - ent->scale;
    }
    if (tr.viewParms.visBounds[0][1] > ent->origin[1] - ent->scale) {
        tr.viewParms.visBounds[0][1] = ent->origin[1] - ent->scale;
    }
    if (tr.viewParms.visBounds[0][2] > ent->origin[2] - ent->scale) {
        tr.viewParms.visBounds[0][2] = ent->origin[2] - ent->scale;
    }

	if (tr.viewParms.visBounds[1][0] < ent->origin[0] + ent->scale) {
        tr.viewParms.visBounds[1][0] = ent->origin[0] + ent->scale;
    }
    if (tr.viewParms.visBounds[1][1] < ent->origin[1] + ent->scale) {
        tr.viewParms.visBounds[1][1] = ent->origin[1] + ent->scale;
    }
    if (tr.viewParms.visBounds[1][2] < ent->origin[2] + ent->scale) {
        tr.viewParms.visBounds[1][2] = ent->origin[2] + ent->scale;
    }
}

/*
=================
R_AddSpriteSurf
=================
*/
static int hzmSprMax, hzmSprRefused;   // [smoke&fire D9] r_hzmSpriteStats: peak surfs / refused sprites per frame

void R_AddSpriteSurf(surfaceType_t* surface, shader_t* shader, float zDistance)
{
	int index;

	if (zDistance > MAX_SPRITE_DIST_SQUARED) {
		zDistance = MAX_SPRITE_DIST_SQUARED;
	}

	// HZM (engine-limits audit): this wrapped the write index at MAX_SPRITES (2048) while the
	// destination is backEndData->spriteSurfs[MAX_SPRITESURFS] (32768) and *every* consumer
	// counts in MAX_SPRITESURFS units - R_RenderView slices [firstSpriteSurf, numSpriteSurfs)
	// and R_SortDrawSurfs clamps the count to MAX_SPRITESURFS. numSpriteSurfs accumulates over
	// ALL views in a frame (portal sky, mirrors, sun-cascade shadow views), so 2 busy views were
	// enough to push it past 2048: the writes wrapped back onto slot 0 while later views handed
	// R_SortDrawSurfs a base pointer above 2048 - i.e. never-written slots. The radix sort then
	// ordered garbage and RB_RenderSpriteSurfList dereferenced a stale/NULL surface pointer.
	//
	// Bound the index by the array it actually indexes, and refuse (loudly, once) rather than
	// wrap when the array is genuinely full - wrapping is what turned an overflow into a crash,
	// and it would also leave firstSpriteSurf pointing past the end of the array.
	if (tr.refdef.numSpriteSurfs >= MAX_SPRITESURFS) {
		static qboolean overflowWarned = qfalse;

		hzmSprRefused++;

		if (!overflowWarned) {
			overflowWarned = qtrue;
			ri.Printf(
				PRINT_WARNING,
				"R_AddSpriteSurf: MAX_SPRITESURFS (%d) exceeded - sprites dropped."
				" Raise MAX_SPRITESURFS in tr_local.h (it sizes backEndData_t::spriteSurfs).\n",
				MAX_SPRITESURFS
			);
		}
		return;
	}

	index = tr.refdef.numSpriteSurfs;
    tr.refdef.spriteSurfs[index].sort = (int)(MAX_SPRITE_DIST_SQUARED - zDistance) | (shader->sortedIndex << QSORT_SHADERNUM_SHIFT);
    tr.refdef.spriteSurfs[index].surface = surface;
    tr.refdef.numSpriteSurfs++;
	if (tr.refdef.numSpriteSurfs > hzmSprMax) {
		hzmSprMax = tr.refdef.numSpriteSurfs;
	}
}

void R_AddSpriteSurfaces()
{
	refSprite_t* sprite;
	vec3_t delta;
	// [smoke&fire D9] per-frame sprite-surf accounting for r_hzmSpriteStats (main views vs shadow views)
	static int statT, statFrame = -1, statShadowViews, statShadowSkipped, statMainViews;

	if (!r_drawsprites->integer) {
		return;
	}

	if (r_hzmSpriteStats && r_hzmSpriteStats->integer) {
		if (statFrame != tr.frameCount) {
			int now = ri.Milliseconds();
			statFrame = tr.frameCount;
			if (now - statT >= 2000) {
				ri.Printf(PRINT_ALL, "^~^~^ SPRSTAT sprites %d surfs %d/%d refused %d main_views %d shadow_views %d shadow_sprites_%s %d skip %d\n",
					tr.refdef.num_sprites, hzmSprMax, MAX_SPRITESURFS, hzmSprRefused, statMainViews, statShadowViews,
					r_hzmShadowSpriteSkip->integer ? "skipped" : "added", statShadowSkipped, r_hzmShadowSpriteSkip->integer);
				statT = now;
			}
			statShadowViews = statShadowSkipped = statMainViews = 0;
			hzmSprMax = hzmSprRefused = 0;
		}
		if (tr.viewParms.flags & (VPF_SHADOWMAP | VPF_DEPTHSHADOW)) {
			statShadowViews++;
			statShadowSkipped += tr.refdef.num_sprites;
		} else {
			statMainViews++;
		}
	}

	// [smoke&fire D9] a shadow / depth-only view discards its sprites (R_SortDrawSurfs returns before the sprite
	// command), but every such view - dlight cubemaps / shadow maps and up to 4 sun cascades, all BEFORE the main
	// view - used to append every sprite first: about 7 views x 4,700 sprites fill MAX_SPRITESURFS and the MAIN
	// view's sprites are refused (R_AddSpriteSurf). Skip them here; r_hzmShadowSpriteSkip 0 restores the old path.
	if ((tr.viewParms.flags & (VPF_SHADOWMAP | VPF_DEPTHSHADOW)) && r_hzmShadowSpriteSkip && r_hzmShadowSpriteSkip->integer) {
		return;
	}

	for (tr.currentSpriteNum = 0; tr.currentSpriteNum < tr.refdef.num_sprites; ++tr.currentSpriteNum)
	{
		sprite = &tr.refdef.sprites[tr.currentSpriteNum];

        if (tr.viewParms.isPortalSky) {
			if (!(sprite->renderfx & RF_SKYENTITY)) {
				continue;
			}
        } else {
			if (sprite->renderfx & RF_SKYENTITY) {
				continue;
			}
		}
        
		if (tr.viewParms.isPortal) {
			if (!(sprite->renderfx & (RF_SHADOW_PLANE | RF_WRAP_FRAMES))) {
				continue;
			}
		} else {
			if (sprite->renderfx & RF_SHADOW_PLANE) {
				continue;
			}
		}

		tr.currentEntityNum = ENTITYNUM_WORLD;
        tr.shiftedEntityNum = tr.currentEntityNum << QSORT_REFENTITYNUM_SHIFT;
		if (sprite->hModel && sprite->hModel < tr.numModels) {
			tr.currentModel = tr.models[sprite->hModel];
		} else {
			tr.currentModel = tr.models[0];
		}

		if (tr.currentModel->type != MOD_SPRITE) {
			continue;
		}

		R_AdjustVisBoundsForSprite(&tr.refdef.sprites[tr.currentSpriteNum], &tr.viewParms, &tr.or );
		sprite->shaderNum = tr.currentModel->d.sprite->shader->sortedIndex;

		VectorSubtract(sprite->origin, tr.refdef.vieworg, delta);
		R_AddSpriteSurf(&sprite->surftype, tr.currentModel->d.sprite->shader, VectorLengthSquared(delta));
	}
}

/*
=================
R_RotateForStaticModel

Generates an orientation for a static model and viewParms
=================
*/
void R_RotateForStaticModel( cStaticModelUnpacked_t *SM, const viewParms_t *viewParms,
					   orientationr_t *ori ) {
	float	glMatrix[16];
	vec3_t	delta;
	float	tiki_scale;

	tiki_scale = SM->tiki->load_scale * SM->scale;

	VectorCopy( SM->origin, ori->origin );

	VectorCopy( SM->axis[0], ori->axis[0] );
	VectorCopy( SM->axis[1], ori->axis[1] );
	VectorCopy( SM->axis[2], ori->axis[2] );

	glMatrix[0]  = ori->axis[0][0] * tiki_scale;
	glMatrix[4]  = ori->axis[1][0] * tiki_scale;
	glMatrix[8]  = ori->axis[2][0] * tiki_scale;
	glMatrix[12] = ori->origin[0];

	glMatrix[1]  = ori->axis[0][1] * tiki_scale;
	glMatrix[5]  = ori->axis[1][1] * tiki_scale;
	glMatrix[9]  = ori->axis[2][1] * tiki_scale;
	glMatrix[13] = ori->origin[1];

	glMatrix[2]  = ori->axis[0][2] * tiki_scale;
	glMatrix[6]  = ori->axis[1][2] * tiki_scale;
	glMatrix[10] = ori->axis[2][2] * tiki_scale;
	glMatrix[14] = ori->origin[2];

	glMatrix[3]  = 0;
	glMatrix[7]  = 0;
	glMatrix[11] = 0;
	glMatrix[15] = 1;

	myGlMultMatrix( glMatrix, viewParms->world.modelMatrix, ori->modelMatrix );

	// calculate the viewer origin in the model's space
	// needed for fog, specular, and environment mapping
	VectorSubtract( viewParms->or.origin, ori->origin, delta );

	ori->viewOrigin[0] = DotProduct( delta, ori->axis[0] );
	ori->viewOrigin[1] = DotProduct( delta, ori->axis[1] );
	ori->viewOrigin[2] = DotProduct( delta, ori->axis[2] );
}

int R_DistanceCullLocalPointAndRadius(float fDist, const vec3_t pt, float radius) {
	vec3_t transformed;

	R_LocalPointToWorld(pt, transformed);

	return R_DistanceCullPointAndRadius(fDist, transformed, radius);
}

int R_DistanceCullPointAndRadius(float fDist, const vec3_t pt, float radius) {
	if (!r_nocull->integer)
	{
		vec3_t vDelta;
		float fLengthSquared;
		float fTotalDistSquared;

		VectorSubtract(pt, tr.viewParms.or.origin, vDelta);
		fLengthSquared = VectorLengthSquared(vDelta);
		fTotalDistSquared = Square(fDist + radius);

		if (Square(fDist + radius) < Square(vDelta[2]) + fLengthSquared) {
			return CULL_OUT;
		} else if (Square(fDist - radius) > Square(vDelta[2]) + fLengthSquared) {
			return CULL_IN;
		}
	}

	return CULL_CLIP;
}

/*
** SurfIsOffscreen
**
** Determines if a surface is completely offscreen.
*/
qboolean SurfIsOffscreen2(const srfBspSurface_t* surface, shader_t* shader, int entityNum) {
	float shortest = 100000000;
	int numTriangles;
	qboolean doRange;
	orientationr_t surfOr;
	unsigned int* indices;
	vec4_t clip, eye;
	int i;
	unsigned int pointOr = 0;
	unsigned int pointAnd = (unsigned int)~0;

	if (surface->surfaceType != SF_FACE) {
		ri.Printf(PRINT_WARNING, "WARNING: SurfIsOffscreen called on non-bmodel!\n");
		return qfalse;
	}
	
	if ( glConfig.smpActive ) {		// FIXME!  we can't do RB_BeginSurface/RB_EndSurface stuff with smp!
		return qfalse;
	}

	if (entityNum == ENTITYNUM_WORLD) {
		surfOr = tr.viewParms.world;
	} else {
		R_RotateForEntity(&tr.refdef.entities[entityNum], &tr.viewParms, &surfOr);
	}

	for ( i = 0; i < surface->numVerts; i++ )
	{
		int j;
		unsigned int pointFlags = 0;

		R_TransformModelToClip( surface->verts[i].xyz, surfOr.modelMatrix, tr.viewParms.projectionMatrix, eye, clip );

		for ( j = 0; j < 3; j++ )
		{
			if ( clip[j] >= clip[3] )
			{
				pointFlags |= (1 << (j*2));
			}
			else if ( clip[j] <= -clip[3] )
			{
				pointFlags |= ( 1 << (j*2+1));
			}
		}
		pointAnd &= pointFlags;
		pointOr |= pointFlags;
	}

	// trivially reject
	if ( pointAnd )
	{
		return qtrue;
	}

	// determine if this surface is backfaced and also determine the distance
	// to the nearest vertex so we can cull based on portal range.  Culling
	// based on vertex distance isn't 100% correct (we should be checking for
	// range to the surface), but it's good enough for the types of portals
	// we have in the game right now.
	numTriangles = surface->numIndexes / 3;

	// HZM [user 08-02]: OUT-OF-BOUNDS / STALE-SURFACE GUARD - this loop was the faulting
	// instruction in 4 of 10 WER minidumps (3x t3l1 "crashes on load", 1x t3l2 "crashed when
	// the plane flew overhead" - one and the same bug). The access violation was on
	//     movss xmm0, [rsi + rax]   where rax = indices[i] * 0x3C (0x3C == sizeof(srfVert_t))
	// i.e. exactly the VectorSubtract below. In three of the four dumps indices[i] came back
	// as obvious garbage (one was 0x616c5f00 - ASCII "\0_la", i.e. it was reading out of a
	// STRING), while numIndexes was a sane 9-12 and i was 6 every time. So the loop bound is
	// fine and it is surface->indexes / surface->verts that point at the wrong memory.
	// The only live caller is R_Sky_Render (tr_sky_portal.cpp), which blind-casts
	// tr.portalsky.skySurfs[i]->data to srfBspSurface_t* - so a stale or wrongly-typed
	// entry in that 32-slot array lands here still claiming SF_FACE and passing the check
	// above. This guard turns a hard crash into a skipped sky portal.
	// NOTE this is containment, not the cure: the real fix is to stop stale pointers
	// entering tr.portalsky.skySurfs[] in the first place (reset numSurfs per view, and
	// filter R_Sky_AddSurf to SF_FACE at collection time in tr_world.c).
	if ( !surface->indexes || !surface->verts || surface->numVerts <= 0 ) {
		return qfalse;
	}

	for ( i = 0; i < surface->numIndexes; i += 3 )
	{
		vec3_t normal;
		float dot;
		float len;
		const glIndex_t* indices;
		unsigned idx;

		// HZM [user 08-02]: *** THIS WAS THE ACTUAL CRASH. *** This declaration used to be
		// "unsigned* indices", carried over verbatim when this function was re-ported from
		// gl1. But the two renderers disagree on the index width:
		//     renderergl1/tr_local.h:53  typedef unsigned int   glIndex_t;   // 32-bit
		//     renderergl2/tr_local.h:61  typedef unsigned short glIndex_t;   // 16-bit
		// so in gl2 surface->indexes is a *16-bit* array being read through a 32-bit
		// pointer: every indices[i] silently fused TWO adjacent indices into one bogus
		// value, and the stride ran off the end of the buffer at twice the intended rate.
		// That is precisely what the minidumps showed - garbage like 0x616c5f00 (= shorts
		// 0x5f00,0x616c) and a fault at i==6 on a 9-12 index buffer, every time.
		// The compiler was telling us: warning C4133 "'=': incompatible types - from
		// 'glIndex_t *const' to 'unsigned int *'".
		indices = surface->indexes;

		idx = indices[i];
		if ( idx >= (unsigned)surface->numVerts ) {
			// corrupt/stale surface - do not trust any of it
			return qfalse;
		}

		VectorSubtract( surface->verts[idx].xyz, surfOr.viewOrigin, normal);

		if (shader->fDistRange > 0) {
			len = VectorLengthSquared(normal);			// lose the sqrt
			if (len < shortest)
			{
				shortest = len;
			}
		}

		if ( ( dot = DotProduct( normal, surface->cullPlane.normal ) ) >= 0 )
		{
			numTriangles--;
		}
	}
	if ( !numTriangles )
	{
		return qtrue;
	}

	if (shader->fDistRange > 0.0)
	{
		if (shortest > Square(shader->fDistRange))
		{
			return qtrue;
		}
	}

	return qfalse;
}

static qboolean DrawSurfIsOffscreen(drawSurf_t* drawSurf) {
	// FIXME: unimplemented (GL2)
#if 0
	int entityNum;
	shader_t* shader;
	int dlighted;
	qboolean bStaticModel;

	R_DecomposeSort(drawSurf->sort, &entityNum, &shader, &dlighted, &bStaticModel);
	return SurfIsOffscreen2((srfBspSurface_t*)drawSurf->surface, shader, entityNum);
#endif
	return qfalse; // HZM [2026-11-01] body is #if 0 and nothing calls this; GCC/Clang -Werror=return-type needs a value
}