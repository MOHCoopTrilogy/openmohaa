// HZM coop - limb segments (C0), see tr_hzm_limb.cpp
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
int       R_LimbMaskFor(const trRefEntity_t *ent);
#define LIMB_PASS_BODY  0
#define LIMB_PASS_CAP   1
#define LIMB_PASS_BLOOD 2
#define LIMB_PASS_CORE  3 // the wound core of a destroyed face
shader_t *R_LimbCapShader(void);
shader_t *R_LimbBloodShader(void);
shader_t *R_LimbCoreShader(skelHeaderGame_t *skel, int mask);
int       R_LimbPassOf(const shader_t *s);
int       R_LimbHeadBone(skelHeaderGame_t *skel); // index of Bip01 Head in this .skd, -1 = it has none
qboolean  R_LimbIsCapPass(const shader_t *s);
qboolean  R_LimbSurfaceHasCap(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask);
int       R_LimbEmit(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask, int pass, unsigned int baseVertex,
                     unsigned int baseIndex);
void      R_LimbShutdown(void);
#ifdef __cplusplus
}
#endif
