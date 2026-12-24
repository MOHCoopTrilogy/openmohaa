/*
HZM [omahawater, 2026-12-22, user: "Shouldn't waves also have more depth? Maybe make it so players are kinda lifted up by
them slightly so they don't end up under the water."]

THE OMAHA SWELL AS ONE FUNCTION. The height of the beach water above its still level at a place and a time, as a pure
function of world x, y and the scene clock (seconds, the same clock on every client: cg.time). Three places evaluate it and
must agree, so it is written three times from this one definition and from nothing else:

    here                              C: the renderer (tr_hzm_water.c) and the client game (the ride: cg_view.c, cg_modelanim.c)
    renderergl2/glsl/hzmwater_vp.glsl the water surface is displaced by it
    renderergl2/glsl/hzmwater_fp.glsl the foam, the breaking and the lighting ride on the same crests (HzmSurfTrain)
    (H:/hzm_work/omahawater/tools/swell_model.py is the python port the offline previews use)

No texture, no sin-hash: sines, sqrt, pow and a rational sequence only, so a CPU and a graphics card give the same answer.
Everything is periodic in 1000 s (the water pass wraps its clock there): every time term is a whole number of cycles per
1000 s, and the per-wave height sequence repeats every 160 (6.25 s train) or 80 (12.5 s train) waves.

  sd    seaward distance from the still-water edge (the land edge of the waterline sheet, 32 u seaward)
  tau   travel time to the edge over a bed of slope sl (shallow water: crests slow and bunch up), plus an along-shore
        delay so no crest is a ruled line
  per train: a height that shoals (Green's law), breaks at 0.78 of the depth and runs on as a bore of 0.55 of it; a front
        that steepens while the back stays long and round (HzmSwell_Shape). The wave index changes in the TROUGH and the trough level does not depend
        on the wave's own height, so the surface is continuous everywhere (the lighting-only form stepped at the crest).
  farther out than HZM_SWELL_FAR0 the trains hand over to the open sea's long swell: the three waves the coop sea mesh
        used to heave by (scripts/zz_coop_sea.shader deformVertexes: periods 6.25, 4 and 4.17 s, up to 32 u), here as
        sines of place and time. The displaced mesh does not add its own deform any more, so this function is the whole
        height from the horizon to the sand.
*/
#ifndef HZM_SWELL_H
#define HZM_SWELL_H

#include <math.h>

#define HZM_SWELL_SLOPE     0.030f      // the bed slope the travel time is built on (u_HzmFx2.z)
#define HZM_SWELL_EDGE_IN   32.0f       // the still-water edge lies this far seaward of the sheet's land edge
#define HZM_SWELL_K         1.45f       // default height scale: mean breaker 36 u = 0.9 m = 3 ft (Omaha, 6 June: 3-4 ft)
#define HZM_SWELL_FAR0      2000.0f     // seaward of this the breakers' trains give way to the open sea's swell ...
#define HZM_SWELL_FAR1      3600.0f     // ... wholly from here
#define HZM_SWELL_CAP       20.0f       // the ride: the lift levels off toward this (1.7 ft); a tanh, so no kink at the top
#define HZM_SWELL_CAPE      24.0f       // ... for a crest this high over the still level it is 0.76 of it
#define HZM_SWELL_EYE       82.0f       // a standing man's eye over his feet ...
#define HZM_SWELL_OVER      14.0f       // ... which the ride keeps at least this far over the drawn water (offline: 1.5 million places and times, least 12)
#define HZM_SWELL_D0        40.0f       // ... not at all in water shallower than this at his feet (waist),
#define HZM_SWELL_D1        56.0f       // ... fully from this depth (chest)

typedef struct {
	float seamY, edgeY, seamZ, edgeZ;   // the waterline sheet: its seam with the open sea and its land edge (m3l1a: -2160 -768 -520 -479)
} hzmSwellSheet_t;

static float HzmSwell_Step( float a, float b, float x )
{
	float t = ( x - a ) / ( b - a );

	t = t < 0.0f ? 0.0f : ( t > 1.0f ? 1.0f : t );
	return t * t * ( 3.0f - 2.0f * t );
}

// the still-water level at y: flat at the seam's height over the open sea, the sheet's own ramp up the beach
static float HzmSwell_WaterZ( const hzmSwellSheet_t *s, float y )
{
	float f;

	if ( y <= s->seamY ) {
		return s->seamZ;
	}
	f = ( y - s->seamY ) / ( s->edgeY - s->seamY > 1.0f ? s->edgeY - s->seamY : 1.0f );
	return s->seamZ + ( s->edgeZ - s->seamZ ) * ( f > 1.0f ? 1.0f : f );
}

static float HzmSwell_TauX( float x )
{
	return x * 0.00025f + 0.9f * (float)sin( x / 1300.0 ) + 0.5f * (float)sin( x / 570.0 ) + 0.36f * (float)sin( x / 431.0 + 1.3 )
	       + 0.24f * (float)sin( x / 233.0 + 4.1 ) + 0.15f * (float)sin( x / 127.0 + 2.2 ) + 0.07f * (float)sin( x / 61.0 + 0.7 );
}

static float HzmSwell_TauD( float sd )
{
	return 2.0f * (float)sqrt( ( ( sd > 0.0f ? sd : 0.0f ) + 30.0f ) / ( 386.0f * HZM_SWELL_SLOPE ) );
}

// a crest is not a ruled edge: the height of each wave goes up and down along its length, in hummocks of 210 to 1300 u that
// are its own (their places come from the wave's index), before it breaks and, a little less, while it runs on as a bore
static float HzmSwell_Crv( float x, float nn, float seed )
{
	float a = nn * ( 13.0f / 80.0f ) + seed * 0.7f, b = nn * ( 27.0f / 80.0f ) + 0.3f, c = nn * ( 51.0f / 80.0f ) + 0.6f;
	float d = nn * ( 33.0f / 80.0f ) + 0.1f;

	a -= (float)floor( a );
	b -= (float)floor( b );
	c -= (float)floor( c );
	d -= (float)floor( d );
	return 1.0f + 0.22f * (float)sin( x / 97.0 + 6.2831853 * a ) + 0.17f * (float)sin( x / 57.0 + 6.2831853 * b )
	       + 0.10f * (float)sin( x / 33.0 + 6.2831853 * c ) + 0.18f * (float)sin( x / 211.0 + 6.2831853 * d );
}

// ... nor does it lie on a ruled line: how far (in periods) this wave's crest runs behind its own place here. The trough,
// where the wave's index changes, stays where it is
static float HzmSwell_Off( float x, float nn, float seed, float T )
{
	float a = nn * ( 19.0f / 80.0f ) + seed * 0.7f + 0.15f, b = nn * ( 37.0f / 80.0f ) + 0.45f;

	a -= (float)floor( a );
	b -= (float)floor( b );
	return 6.25f / T * ( 0.034f * (float)sin( x / 83.0 + 6.2831853 * a ) + 0.018f * (float)sin( x / 41.0 + 6.2831853 * b ) );
}

// the profile of one wave, 0 in the troughs and 1 at the crest; p = its phase 0..1 (just above 0 = behind the crest, just
// under 1 = in front). A swell far out is a sine. As it steepens (stp 0..1.1) the front draws together and
// the back stays long and round: the two halves are a cosine each over a stretched phase, flat at the
// crest and in the trough, so there is no kink anywhere. (It was one narrow peak, the same on both sides: a tent roof.)
static float HzmSwell_Shape( float p, float off, float stp )
{
	float s = p > 0.5f ? p - 1.0f : p, A, X;

	s += off * ( 1.0f - 4.0f * s * s );
	A  = s < 0.0f ? 1.0f + 6.5f * stp : 1.0f + 2.0f * stp;
	X  = 2.0f * (float)fabs( s );
	X  = X > 1.0f ? 1.0f : X;
	X  = X * A / ( 1.0f + ( A - 1.0f ) * X );
	return 0.5f + 0.5f * (float)cos( 3.14159265 * X );
}

static float HzmSwell_Train( float x, float sd, float tau, float T, float amp, float seed, float t, float env, float per )
{
	float dd  = ( sd > 0.0f ? sd : 0.0f ) + 30.0f;
	float h   = dd * HZM_SWELL_SLOPE;
	float ph  = ( t + tau ) / T + seed;
	float n   = (float)floor( ph + 0.5f );
	float p   = ph - (float)floor( ph );
	float nn  = n - per * (float)floor( n / per );
	float rnd = nn * ( 31.0f / 80.0f ) + seed * 0.377f + 0.25f;
	float g   = (float)pow( 60.0f / ( h > 3.0f ? h : 3.0f ), 0.25f );
	float Hs, Hb, r, brk, H, stp, f0, Hsm, Hm, crv = HzmSwell_Crv( x, nn, seed );

	rnd -= (float)floor( rnd );
	Hs  = amp * ( 0.55f + 0.9f * rnd ) * env * g * crv;
	Hb  = 0.78f * h + 1.0f;
	r   = Hs / Hb;
	brk = HzmSwell_Step( 0.86f, 1.50f, r );     // a broken stretch passes into a whole one over a long run of the crest: no notch in it
	H   = Hs + ( ( 0.55f * h + 1.0f ) * ( 0.3f + 0.7f * crv ) - Hs ) * brk;
	stp = r < 0.0f ? 0.0f : ( r > 1.1f ? 1.1f : r );
	f0  = HzmSwell_Shape( p, HzmSwell_Off( x, nn, seed, T ), stp );
	Hsm = amp * env * g;
	Hm  = Hsm + ( 0.55f * h + 1.0f - Hsm ) * HzmSwell_Step( 0.92f, 1.12f, Hsm / Hb );
	return H * f0 - 0.35f * Hm;
}

// the open sea's long swell, K taken out (at the default K these are the sea mesh's own 17.8 + 7.4 + 7.1 u): it eases from
// full height to 0.72 of it far out, so the water grows toward the shore
static float HzmSwell_Open( float x, float y, float t, float sd )
{
	float u = x + y + 7672.0f;
	float g = 0.72f + 0.28f * (float)exp( -( sd > 1810.0f ? sd - 1810.0f : 0.0f ) / 1200.0f );

	return g * ( 12.293f * (float)sin( 6.2831853 * ( 0.16 * t - u / 3396.0 ) ) + 5.131f * (float)sin( 6.2831853 * ( 0.25 * t - u / 1390.0 ) )
	             + 4.928f * (float)sin( 6.2831853 * ( 0.24 * t - u / 1500.0 ) ) );
}

// the surface above its still level at (x, y), time t in seconds (any value: wrapped to 1000 s here), height scale K
static float HzmSwell_Eta( const hzmSwellSheet_t *s, float x, float y, double time, float K )
{
	float t   = (float)( time - 1000.0 * floor( time / 1000.0 ) );
	float sd  = ( s->edgeY - HZM_SWELL_EDGE_IN ) - y;
	float tau, e1, e2, hh;

	float open;

	if ( sd <= -32.0f || K <= 0.0f ) {
		return 0.0f;
	}
	open = HzmSwell_Step( HZM_SWELL_FAR0, HZM_SWELL_FAR1, sd );
	tau = HzmSwell_TauD( sd ) + HzmSwell_TauX( x );
	e1  = 1.0f + 0.09f * (float)sin( x / 489.7 + 0.0816814 * t );
	e2  = 1.0f + 0.09f * (float)sin( x / 367.0 - 0.0565487 * t + 2.0 );
	hh  = HzmSwell_Train( x, sd, tau, 6.25f, 21.0f, 0.0f, t, e1, 160.0f )
	    + HzmSwell_Train( x, sd, tau, 12.5f, 9.0f, 0.0f, t, e2, 80.0f )
	    + HzmSwell_Train( x, sd, tau, 6.25f, 6.0f, 0.5f, t, 0.5f * ( e1 + e2 ), 160.0f );
	hh  = hh * ( 1.0f - open ) * HzmSwell_Step( -32.0f, 40.0f, sd );
	if ( open > 0.0f ) {
		hh += open * HzmSwell_Open( x, y, t, sd );
	}
	return K * hh;
}

// how white the crest of the 6.25 s train is at this place: 0 = whole water, 1 = broken. nn: the wave's index (any), as floor(phase)
static float HzmSwell_Lip( float x, float sd, float n, float t )
{
	float h   = ( ( sd > 0.0f ? sd : 0.0f ) + 30.0f ) * HZM_SWELL_SLOPE;
	float nn  = n - 160.0f * (float)floor( n / 160.0f );
	float rnd = nn * ( 31.0f / 80.0f ) + 0.25f;
	float e1  = 1.0f + 0.09f * (float)sin( x / 489.7 + 0.0816814 * t );

	rnd -= (float)floor( rnd );
	return HzmSwell_Step( 0.86f, 1.12f, 21.0f * ( 0.55f + 0.9f * rnd ) * e1 * (float)pow( 60.0f / ( h > 3.0f ? h : 3.0f ), 0.25f )
	                                        * HzmSwell_Crv( x, nn, 0.0f ) / ( 0.78f * h + 1.0f ) );
}

// THE RIDE: how far a standing man with his feet at (x, y, feetZ) is carried up by the swell. Only the part of a crest
// above the still level lifts him, levelling off toward the cap, and only where the still water is deep enough at his feet -
// in knee or waist water the wave rises up his legs instead. A man whose feet are on a deck, a beam or a ladder is not in
// deep water by this measure and is not lifted. *etaOut: the surface above its still level at him.
static float HzmSwell_Ride( const hzmSwellSheet_t *s, float x, float y, float feetZ, double time, float K, float *etaOut )
{
	float eta = HzmSwell_Eta( s, x, y, time, K );
	float d   = HzmSwell_WaterZ( s, y ) - feetZ;
	float up  = eta > 0.0f ? eta : 0.0f, q;

	if ( etaOut ) {
		*etaOut = eta;
	}
	up = HZM_SWELL_CAP * (float)tanh( up / HZM_SWELL_CAPE ) * HzmSwell_Step( HZM_SWELL_D0, HZM_SWELL_D1, d );
	// a crest that would still close over his eyes carries him higher: as much as keeps them clear of it, eased in (no kink)
	q  = eta - ( HZM_SWELL_EYE - d ) + HZM_SWELL_OVER - up;
	if ( d > 8.0f && q > -30.0f ) {
		up += 5.0f * (float)log( 1.0 + exp( ( q < 200.0f ? q : 200.0f ) / 5.0 ) ) * HzmSwell_Step( -30.0f, -8.0f, q );
	}
	return up * ( 1.0f - HzmSwell_Step( 150.0f, 220.0f, d ) );
}

#endif
