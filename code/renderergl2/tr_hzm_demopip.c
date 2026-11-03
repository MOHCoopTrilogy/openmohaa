/*
===========================================================================
HZM coop [demo-pip] demo picture-in-picture: another player's eyes in a screen corner while a demo plays.

The client publishes the watched player's eye and the corner each frame in the ROM cvar demo_pip
(cl_filmroom.cpp CL_FR_PipFrame): "slot  x y z  pitch yaw roll  fov  rx ry rw rh", rect in fractions of
the screen from the top left; empty = off.

  FRONT END (R_HzmPipRenderView, from RE_RenderScene, world scenes only, BEFORE the main view): the same
  scene - same entity, light and poly lists - from that eye, into its own FBO (VPF_HZMPIP). No view weapon,
  no cubemaps, no sun shadow cascades (those belong to the main frustum). The watched player's own body and
  everything attached to it stay out (R_HzmPipSkipEntity); an RF_HZM_PIPONLY entity (cgame's stand-in body
  for the first-person player, cg_demopip.c) is drawn in this view only.
  BACK END (RB_HzmPipComposite, end of RB_PostProcess, after every main-view pass): the picture is tone-mapped
  with the main view's exposure straight into the corner. It runs after the lens composite, the bug-3462
  scope pass, the screen / injury effects, the visual filter and the blur, so none of the main view's lens
  or scope state reaches it - its own pixels never go through those passes at all.
===========================================================================
*/

#include "tr_local.h"
#include "tr_fbo.h"
#include "tr_postprocess.h"

qboolean R_CheckFBO(const FBO_t *fbo);                    // tr_fbo.c (no header declares it)
FBO_t   *FBO_Create(const char *name, int width, int height);

#define PIP_MAX_FRAC 0.5f   // the FBO is allocated once at this fraction of the scene; the view uses part of it

static cvar_t  *s_pipCv;
static cvar_t  *s_pipLiteCv;   // [bug-10402] r_hzmPipLite (also read by tr_backend.c)
#define s_pipFbo   tr.hzmPipFbo     // in tr: cleared with everything else on a renderer restart
#define s_pipColor tr.hzmPipColor
#define s_pipDepth tr.hzmPipDepth
#define s_pipCapW  tr.hzmPipCapW
#define s_pipCapH  tr.hzmPipCapH

typedef struct {
	qboolean valid;     // front end rendered it this frame; the back end consumes it
	int      slot;
	int      w, h;      // used part of the FBO
	float    rect[4];   // rx ry rw rh (top-left fractions)
	FBO_t   *fbo;
} hzmPipView_t;
static hzmPipView_t s_pip = { qfalse, -1 };

/*
HZM coop [v1.10.62] demo split screen: up to four players' eyes side by side, each a tile view like the corner one.
The client publishes demo_split1 .. demo_split4 (cl_filmroom.cpp CL_FR_SplitFrame), each in demo_pip's format; the
tiles cover the whole screen (the main view under them is not seen). Their FBOs are made the first time a split is
used, at the display's size (half its width, all its height: the biggest tile), so nobody pays for them otherwise.
*/
#define HZM_SPLIT_MAX 4
static hzmPipView_t s_split[HZM_SPLIT_MAX];
static cvar_t      *s_splitCv[HZM_SPLIT_MAX];
static int          s_skipSlot = -1; // the eye being drawn now: its own body stays out

static qboolean R_HzmSplitEnsureFbo(int k)
{
	int w, h, fmt;

	if (tr.hzmSplitFbo[k]) {
		return qtrue;
	}
	if (!glRefConfig.framebufferObject || glConfig.vidWidth <= 0 || glConfig.vidHeight <= 0) {
		return qfalse;
	}
	w   = ((glConfig.vidWidth + 1) / 2) & ~1;
	h   = glConfig.vidHeight & ~1;
	fmt = (r_hdr->integer && glRefConfig.textureFloat) ? GL_RGBA16F_ARB : GL_RGBA8;
	tr.hzmSplitColor[k] = R_CreateImage(va("*hzmSplit%d", k), NULL, w, h, IMGTYPE_COLORALPHA, IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, fmt);
	tr.hzmSplitDepth[k] = R_CreateImage(va("*hzmSplitDepth%d", k), NULL, w, h, IMGTYPE_COLORALPHA, IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, GL_DEPTH_COMPONENT24);
	tr.hzmSplitFbo[k]   = FBO_Create(va("_hzmSplit%d", k), w, h);
	FBO_AttachImage(tr.hzmSplitFbo[k], tr.hzmSplitColor[k], GL_COLOR_ATTACHMENT0, 0);
	FBO_AttachImage(tr.hzmSplitFbo[k], tr.hzmSplitDepth[k], GL_DEPTH_ATTACHMENT, 0);
	R_CheckFBO(tr.hzmSplitFbo[k]);
	tr.hzmSplitCapW = w;
	tr.hzmSplitCapH = h;
	ri.Printf(PRINT_DEVELOPER, "^~^~^ DEMOSPLIT fbo %d %dx%d\n", k, w, h);
	return qtrue;
}

static qboolean R_HzmPipEnsureFbo(void)
{
	int w, h, fmt;

	if (s_pipFbo) {
		return qtrue;
	}
	if (!glRefConfig.framebufferObject || tr.sceneWidth <= 0 || tr.sceneHeight <= 0) {
		return qfalse;
	}
	w   = ((int)(tr.sceneWidth * PIP_MAX_FRAC + 0.5f)) & ~1;
	h   = ((int)(tr.sceneHeight * PIP_MAX_FRAC + 0.5f)) & ~1;
	fmt = (r_hdr->integer && glRefConfig.textureFloat) ? GL_RGBA16F_ARB : GL_RGBA8;

	s_pipColor = R_CreateImage("*hzmDemoPip", NULL, w, h, IMGTYPE_COLORALPHA, IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, fmt);
	s_pipDepth = R_CreateImage("*hzmDemoPipDepth", NULL, w, h, IMGTYPE_COLORALPHA, IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, GL_DEPTH_COMPONENT24);
	s_pipFbo   = FBO_Create("_hzmDemoPip", w, h);
	FBO_AttachImage(s_pipFbo, s_pipColor, GL_COLOR_ATTACHMENT0, 0);
	FBO_AttachImage(s_pipFbo, s_pipDepth, GL_DEPTH_ATTACHMENT, 0);
	R_CheckFBO(s_pipFbo);
	s_pipCapW = w;
	s_pipCapH = h;
	return qtrue;
}

/*
R_HzmPipSkipEntity - qtrue when this view must not draw the entity (tr_main.c R_AddEntitySurface and the shadow lists)
*/
qboolean R_HzmPipSkipEntity(const trRefEntity_t *ent)
{
	const trRefEntity_t *e;
	int                  k, p;

	if (ent->e.renderfx & RF_HZM_PIPONLY) {
		if ((tr.viewParms.flags & VPF_HZMPIP) && s_skipSlot >= 0 && ent->e.entityNumber == s_skipSlot) {
			return qtrue; // [v1.10.62] his own split-screen tile: the stand-in body would sit on the camera
		}
		return (tr.viewParms.flags & VPF_HZMPIP) ? qfalse : qtrue;
	}
	if (!(tr.viewParms.flags & VPF_HZMPIP) || s_skipSlot < 0) {
		return qfalse;
	}
	// inside the watched player's head: his body, gun, helmet ... (anything whose parent chain reaches him)
	e = ent;
	for (k = 0; k < 4; k++) {
		if (e->e.entityNumber == s_skipSlot) {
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

static void R_HzmPipOneView(const viewParms_t *mainParms, hzmPipView_t *v, int slot, const vec3_t eye, const vec3_t ang, float fov,
                            const float *rect, FBO_t *fbo, int capW, int capH);

/*
Front end. mainParms is the main view's (complete) parms; it is not changed.
*/
void R_HzmPipRenderView(const viewParms_t *mainParms)
{
	vec3_t      eye, ang;
	float       fov, rect[4];
	int         slot, k;

	// [v1.10.62] the split-screen tiles first (the corner view, if any, goes over them)
	for (k = 0; k < HZM_SPLIT_MAX; k++) {
		s_split[k].valid = qfalse;
		if (!s_splitCv[k]) {
			s_splitCv[k] = ri.Cvar_Get(va("demo_split%d", k + 1), "", CVAR_ROM);
		}
		if (!s_splitCv[k]->string[0]
		    || sscanf(s_splitCv[k]->string, "%d %f %f %f %f %f %f %f %f %f %f %f", &slot, &eye[0], &eye[1], &eye[2], &ang[0], &ang[1], &ang[2],
		              &fov, &rect[0], &rect[1], &rect[2], &rect[3]) != 12
		    || rect[2] <= 0.0f || rect[3] <= 0.0f || rect[2] > 0.51f || rect[3] > 1.0f || !R_HzmSplitEnsureFbo(k)) {
			continue;
		}
		R_HzmPipOneView(mainParms, &s_split[k], slot, eye, ang, fov, rect, tr.hzmSplitFbo[k], tr.hzmSplitCapW, tr.hzmSplitCapH);
	}

	s_pip.valid = qfalse;
	if (!s_pipCv) {
		s_pipCv = ri.Cvar_Get("demo_pip", "", CVAR_ROM);
	}
	if (!s_pipCv->string[0]) {
		s_pip.slot = -1;
		return;
	}
	if (sscanf(s_pipCv->string, "%d %f %f %f %f %f %f %f %f %f %f %f", &slot, &eye[0], &eye[1], &eye[2], &ang[0], &ang[1], &ang[2],
	           &fov, &rect[0], &rect[1], &rect[2], &rect[3]) != 12) {
		s_pip.slot = -1;
		return;
	}
	if (rect[2] <= 0.0f || rect[3] <= 0.0f || rect[2] > PIP_MAX_FRAC || rect[3] > PIP_MAX_FRAC || !R_HzmPipEnsureFbo()) {
		s_pip.slot = -1;
		return;
	}
	R_HzmPipOneView(mainParms, &s_pip, slot, eye, ang, fov, rect, s_pipFbo, s_pipCapW, s_pipCapH);
}

static void R_HzmPipOneView(const viewParms_t *mainParms, hzmPipView_t *v, int slot, const vec3_t eye, const vec3_t ang, float fov,
                            const float *rect, FBO_t *fbo, int capW, int capH)
{
	viewParms_t pip;
	vec3_t      saveOrg, saveAxis[3];
	float       ratio, fovX, fovY, x;
	byte        saveMask[MAX_MAP_AREA_BYTES];
	int         w, h;

	// [bug-10402] the corner at DISPLAY resolution: it was sized from the scene, so r_renderScale 2 (3440x1440 -> a 6880x2880 scene) rendered a
	// 0.3-wide corner at 2064x864 for a 1032-pixel box - four times the pixels the screen shows. A smaller render scale keeps the scene's size.
	// r_hzmPipLite 0 = as before
	{
		int bw = tr.sceneWidth, bh = tr.sceneHeight;

		if (!s_pipLiteCv) {
			s_pipLiteCv = ri.Cvar_Get("r_hzmPipLite", "1", 0);
		}
		if (s_pipLiteCv->integer && glConfig.vidWidth > 0 && glConfig.vidHeight > 0) {
			bw = glConfig.vidWidth < bw ? glConfig.vidWidth : bw;
			bh = glConfig.vidHeight < bh ? glConfig.vidHeight : bh;
		}
		w = ((int)(rect[2] * bw + 0.5f)) & ~1;
		h = ((int)(rect[3] * bh + 0.5f)) & ~1;
	}
	if (w > capW) w = capW;
	if (h > capH) h = capH;
	if (w < 32 || h < 32) {
		v->slot = -1;
		return;
	}
	v->slot    = slot;
	s_skipSlot = slot;

	pip = *mainParms;
	VectorCopy(eye, pip.or.origin);
	AnglesToAxis(ang, pip.or.axis);
	VectorCopy(eye, pip.pvsOrigin);
	pip.viewportX      = 0;
	pip.viewportY      = 0;
	pip.viewportWidth  = w;
	pip.viewportHeight = h;
	// the player's fov is a 4:3 horizontal one, widened for the view's aspect exactly as the cgame widens cg_fov
	{
		// HZM coop [v1.10.61] a scoped corner zooms like the main scope: the cgame publishes the optic's own magnification
		// as a fov (cg_demopip.c CG_DemoPipScope), the server's tik zoom fov (20 = 4x) is only what the server uses
		static cvar_t *scopeFov;
		if (!scopeFov) {
			scopeFov = ri.Cvar_Get("demo_pipScopeFov", "0", 0);
		}
		if (fov <= 30.0f && scopeFov->value > 0.0f) {
			fov = scopeFov->value;
		}
	}
	ratio = (float)w / (float)h * (3.0f / 4.0f);
	fovX  = (float)(atan(tan(fov * (M_PI / 360.0)) * ratio) * (360.0 / M_PI));
	x     = (float)w / (float)tan(fovX * (M_PI / 360.0));
	fovY  = (float)(atan2((float)h, x) * (360.0 / M_PI));
	pip.fovX           = fovX;
	pip.fovY           = fovY;
	pip.targetFbo      = fbo;
	pip.targetFboLayer = 0;
	pip.targetFboCubemapIndex = 0;
	pip.isPortal       = qfalse;
	pip.flags          = VPF_NOVIEWMODEL | VPF_NOCUBEMAPS | VPF_HZMPIP;

	// the scene's refdef is the main camera's: during this view it is the watched eye (sprites, LOD, fog read it), and every
	// area is open - the server's area mask is the recorded player's, the watched player may stand behind a door he cannot see
	VectorCopy(tr.refdef.vieworg, saveOrg);
	VectorCopy(tr.refdef.viewaxis[0], saveAxis[0]);
	VectorCopy(tr.refdef.viewaxis[1], saveAxis[1]);
	VectorCopy(tr.refdef.viewaxis[2], saveAxis[2]);
	Com_Memcpy(saveMask, tr.refdef.areamask, sizeof(saveMask));
	VectorCopy(eye, tr.refdef.vieworg);
	VectorCopy(pip.or.axis[0], tr.refdef.viewaxis[0]);
	VectorCopy(pip.or.axis[1], tr.refdef.viewaxis[1]);
	VectorCopy(pip.or.axis[2], tr.refdef.viewaxis[2]);
	Com_Memset(tr.refdef.areamask, 0, sizeof(tr.refdef.areamask));
	tr.refdef.areamaskModified = qtrue;

	R_RenderView(&pip);

	VectorCopy(saveOrg, tr.refdef.vieworg);
	VectorCopy(saveAxis[0], tr.refdef.viewaxis[0]);
	VectorCopy(saveAxis[1], tr.refdef.viewaxis[1]);
	VectorCopy(saveAxis[2], tr.refdef.viewaxis[2]);
	Com_Memcpy(tr.refdef.areamask, saveMask, sizeof(saveMask));
	tr.refdef.areamaskModified = qtrue;   // the main view marks its own leaves again

	s_skipSlot = -1;
	v->w   = w;
	v->h   = h;
	v->fbo = fbo;
	Com_Memcpy(v->rect, rect, sizeof(v->rect));
	v->valid = qtrue;
}

/*
Back end: the finished picture into the corner of dst (scene or display buffer), last of the post chain.
toneMap: dst holds the main view after its tone stage, so the HDR picture takes the same tone map and exposure.
*/
static void RB_HzmPipCompositeOne(hzmPipView_t *v, FBO_t *dst, qboolean toneMap)
{
	ivec4_t srcBox, dstBox;
	int     dw, dh;

	if (!v->valid) {
		return;
	}
	v->valid = qfalse;
	if (!dst || !v->fbo || (backEnd.refdef.rdflags & RDF_NOWORLDMODEL)) {
		return;
	}
	dw = dst->width;
	dh = dst->height;
	srcBox[0] = 0;
	srcBox[1] = 0;
	srcBox[2] = v->w;
	srcBox[3] = v->h;
	dstBox[0] = (int)(v->rect[0] * dw + 0.5f);
	dstBox[2] = (int)(v->rect[2] * dw + 0.5f);
	dstBox[3] = (int)(v->rect[3] * dh + 0.5f);
	dstBox[1] = dh - (int)(v->rect[1] * dh + 0.5f) - dstBox[3];   // GL boxes start at the bottom
	if (dstBox[2] < 8 || dstBox[3] < 8) {
		return;
	}
	if (toneMap && r_hdr->integer && (r_toneMap->integer || r_forceToneMap->integer)) {
		// the main view measured the exposure this frame: use its levels, do not measure the corner
		RB_ToneMap(v->fbo, srcBox, dst, dstBox, r_autoExposure->integer || r_forceAutoExposure->integer, qtrue);
	} else {
		FBO_Blit(v->fbo, srcBox, NULL, dst, dstBox, NULL, NULL, 0);
	}
}

void RB_HzmPipComposite(FBO_t *dst, qboolean toneMap)
{
	int k;
	for (k = 0; k < HZM_SPLIT_MAX; k++) {
		RB_HzmPipCompositeOne(&s_split[k], dst, toneMap); // [v1.10.62] the split-screen tiles
	}
	RB_HzmPipCompositeOne(&s_pip, dst, toneMap);
}
