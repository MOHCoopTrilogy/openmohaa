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
  per train: a height that shoals (Green's law), breaks at 0.78 of the depth and runs on as a bore of 0.55 of it; a crest
        that sharpens and leans as it steepens. The wave index changes in the TROUGH and the trough level does not depend
        on the wave's own height, so the surface is continuous everywhere (the lighting-only form stepped at the crest).
*/
#ifndef HZM_SWELL_H
#define HZM_SWELL_H

#include <math.h>

#define HZM_SWELL_SLOPE     0.030f      // the bed slope the travel time is built on (u_HzmFx2.z)
#define HZM_SWELL_EDGE_IN   32.0f       // the still-water edge lies this far seaward of the sheet's land edge
#define HZM_SWELL_K         1.45f       // default height scale: mean breaker 36 u = 0.9 m = 3 ft (Omaha, 6 June: 3-4 ft)
#define HZM_SWELL_CAP       18.0f       // the ride: a man is lifted by at most this (1.5 ft)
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
	       + 0.24f * (float)sin( x / 233.0 + 4.1 ) + 0.15f * (float)sin( x / 127.0 + 2.2 );
}

static float HzmSwell_TauD( float sd )
{
	return 2.0f * (float)sqrt( ( ( sd > 0.0f ? sd : 0.0f ) + 30.0f ) / ( 386.0f * HZM_SWELL_SLOPE ) );
}

static float HzmSwell_Train( float sd, float tau, float T, float amp, float seed, float t, float env, float per )
{
	float dd  = ( sd > 0.0f ? sd : 0.0f ) + 30.0f;
	float h   = dd * HZM_SWELL_SLOPE;
	float ph  = ( t + tau ) / T + seed;
	float n   = (float)floor( ph + 0.5f );
	float p   = ph - (float)floor( ph );
	float nn  = n - per * (float)floor( n / per );
	float rnd = nn * ( 31.0f / 80.0f ) + seed * 0.377f + 0.25f;
	float g   = (float)pow( 60.0f / ( h > 3.0f ? h : 3.0f ), 0.25f );
	float Hs, Hb, r, brk, H, stp, q, f0, Hsm, Hm;

	rnd -= (float)floor( rnd );
	Hs  = amp * ( 0.55f + 0.9f * rnd ) * env * g;
	Hb  = 0.78f * h + 1.0f;
	r   = Hs / Hb;
	brk = HzmSwell_Step( 0.92f, 1.12f, r );
	H   = Hs + ( 0.55f * h + 1.0f - Hs ) * brk;
	stp = r < 0.0f ? 0.0f : ( r > 1.1f ? 1.1f : r );
	q   = p + ( 0.10f + 0.10f * brk ) * stp * (float)sin( 6.2831853 * p );
	f0  = (float)pow( 0.5f + 0.5f * (float)cos( 6.2831853 * q ), 1.0f + 3.0f * stp );
	Hsm = amp * env * g;
	Hm  = Hsm + ( 0.55f * h + 1.0f - Hsm ) * HzmSwell_Step( 0.92f, 1.12f, Hsm / Hb );
	return H * f0 - 0.35f * Hm;
}

// the surface above its still level at (x, y), time t in seconds (any value: wrapped to 1000 s here), height scale K
static float HzmSwell_Eta( const hzmSwellSheet_t *s, float x, float y, double time, float K )
{
	float t   = (float)( time - 1000.0 * floor( time / 1000.0 ) );
	float sd  = ( s->edgeY - HZM_SWELL_EDGE_IN ) - y;
	float tau, e1, e2, hh;

	if ( sd <= -32.0f || sd >= 2600.0f || K <= 0.0f ) {
		return 0.0f;
	}
	tau = HzmSwell_TauD( sd ) + HzmSwell_TauX( x );
	e1  = 1.0f + 0.09f * (float)sin( x / 489.7 + 0.0816814 * t );
	e2  = 1.0f + 0.09f * (float)sin( x / 367.0 - 0.0565487 * t + 2.0 );
	hh  = HzmSwell_Train( sd, tau, 6.25f, 21.0f, 0.0f, t, e1, 160.0f )
	    + HzmSwell_Train( sd, tau, 12.5f, 9.0f, 0.0f, t, e2, 80.0f )
	    + HzmSwell_Train( sd, tau, 6.25f, 6.0f, 0.5f, t, 0.5f * ( e1 + e2 ), 160.0f );
	return K * hh * ( 1.0f - HzmSwell_Step( 1300.0f, 2600.0f, sd ) ) * HzmSwell_Step( -32.0f, 40.0f, sd );
}

// THE RIDE: how far a standing man with his feet at (x, y, feetZ) is carried up by the swell. Only the part of a crest
// above the still level lifts him, never more than the cap, and only where the still water is deep enough at his feet -
// in knee or waist water the wave rises up his legs instead. A man whose feet are on a deck, a beam or a ladder is not in
// deep water by this measure and is not lifted. *etaOut: the surface above its still level at him.
static float HzmSwell_Ride( const hzmSwellSheet_t *s, float x, float y, float feetZ, double time, float K, float *etaOut )
{
	float eta = HzmSwell_Eta( s, x, y, time, K );
	float d   = HzmSwell_WaterZ( s, y ) - feetZ;
	float up  = eta > 0.0f ? eta : 0.0f;

	if ( etaOut ) {
		*etaOut = eta;
	}
	if ( up > HZM_SWELL_CAP ) {
		up = HZM_SWELL_CAP;
	}
	return up * HzmSwell_Step( HZM_SWELL_D0, HZM_SWELL_D1, d ) * ( 1.0f - HzmSwell_Step( 150.0f, 220.0f, d ) );
}

#endif
