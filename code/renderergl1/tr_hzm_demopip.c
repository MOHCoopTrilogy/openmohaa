/*
===========================================================================
HZM coop [demo-pip] demo picture-in-picture, gl1: the plain fallback.

gl2 (renderergl2/tr_hzm_demopip.c) renders the corner view into its own buffer and tone-maps it in after the
main post chain. gl1 has no such buffers: the same scene is drawn a second time straight into the corner of the
frame, AFTER the main view (whose post-FX composite has already run inline), with no post-FX of its own
(viewParms.hzmPip gates RB_PostFxApply). Same entity rules as gl2: no view weapon, not the watched player
himself or anything attached to him, and RF_HZM_PIPONLY bodies only here.
===========================================================================
*/

#include "tr_local.h"

static cvar_t *s_pipCv;
static int     s_pipSlot = -1;

qboolean R_HzmPipSkipEntity(const trRefEntity_t *ent)
{
	const trRefEntity_t *e;
	int                  k, p;

	if (ent->e.renderfx & RF_HZM_PIPONLY) {
		return tr.viewParms.hzmPip ? qfalse : qtrue;
	}
	if (!tr.viewParms.hzmPip) {
		return qfalse;
	}
	if (ent->e.renderfx & RF_FIRST_PERSON) {
		return qtrue;   // the main view's arms and gun
	}
	e = ent;
	for (k = 0; k < 4 && s_pipSlot >= 0; k++) {
		if (e->e.entityNumber == s_pipSlot) {
			return qtrue;
		}
		p = e->e.parentEntity;
		if (p < 0 || p == ENTITYNUM_NONE || p >= tr.refdef.num_entities || &tr.refdef.entities[p] == e) {
			break;
		}
		e = &tr.refdef.entities[p];
	}
	return qfalse;
}

void R_HzmPipRenderView(const viewParms_t *mainParms)
{
	viewParms_t pip;
	vec3_t      eye, ang, saveOrg, saveAxis[3];
	float       fov, r[4], ratio, fovX, x;
	byte        saveMask[MAX_MAP_AREA_BYTES];
	int         slot, w, h;

	if (!s_pipCv) {
		s_pipCv = ri.Cvar_Get("demo_pip", "", CVAR_ROM);
	}
	s_pipSlot = -1;
	if (!s_pipCv->string[0]
	    || sscanf(s_pipCv->string, "%d %f %f %f %f %f %f %f %f %f %f %f", &slot, &eye[0], &eye[1], &eye[2], &ang[0], &ang[1], &ang[2],
	              &fov, &r[0], &r[1], &r[2], &r[3]) != 12) {
		return;
	}
	w = (int)(r[2] * glConfig.vidWidth + 0.5f);
	h = (int)(r[3] * glConfig.vidHeight + 0.5f);
	if (w < 32 || h < 32 || r[2] > 0.5f || r[3] > 0.5f) {
		return;
	}
	s_pipSlot = slot;

	pip = *mainParms;
	VectorCopy(eye, pip.ori.origin);
	AnglesToAxis(ang, pip.ori.axis);
	VectorCopy(eye, pip.pvsOrigin);
	pip.viewportX      = (int)(r[0] * glConfig.vidWidth + 0.5f);
	pip.viewportY      = glConfig.vidHeight - (int)(r[1] * glConfig.vidHeight + 0.5f) - h;
	pip.viewportWidth  = w;
	pip.viewportHeight = h;
	ratio    = (float)w / (float)h * (3.0f / 4.0f);
	fovX     = (float)(atan(tan(fov * (M_PI / 360.0)) * ratio) * (360.0 / M_PI));
	x        = (float)w / (float)tan(fovX * (M_PI / 360.0));
	pip.fovX = fovX;
	pip.fovY = (float)(atan2((float)h, x) * (360.0 / M_PI));
	pip.isPortal        = qfalse;
	pip.isMirror        = qfalse;
	pip.isPortalSky     = qfalse;
	pip.weaponFovActive = qfalse;
	pip.hzmPip          = qtrue;

	VectorCopy(tr.refdef.vieworg, saveOrg);
	VectorCopy(tr.refdef.viewaxis[0], saveAxis[0]);
	VectorCopy(tr.refdef.viewaxis[1], saveAxis[1]);
	VectorCopy(tr.refdef.viewaxis[2], saveAxis[2]);
	Com_Memcpy(saveMask, tr.refdef.areamask, sizeof(saveMask));
	VectorCopy(eye, tr.refdef.vieworg);
	VectorCopy(pip.ori.axis[0], tr.refdef.viewaxis[0]);
	VectorCopy(pip.ori.axis[1], tr.refdef.viewaxis[1]);
	VectorCopy(pip.ori.axis[2], tr.refdef.viewaxis[2]);
	Com_Memset(tr.refdef.areamask, 0, sizeof(tr.refdef.areamask));
	tr.refdef.areamaskModified = qtrue;

	R_RenderView(&pip);

	VectorCopy(saveOrg, tr.refdef.vieworg);
	VectorCopy(saveAxis[0], tr.refdef.viewaxis[0]);
	VectorCopy(saveAxis[1], tr.refdef.viewaxis[1]);
	VectorCopy(saveAxis[2], tr.refdef.viewaxis[2]);
	Com_Memcpy(tr.refdef.areamask, saveMask, sizeof(saveMask));
	tr.refdef.areamaskModified = qtrue;
}
