/*
===========================================================================
HZM coop [engraving 2026-11-09] - named images whose pixels come from the client, not from a file.

The personal weapon engraving (client/cl_engrave.cpp) is carved on the CPU into an RGBA buffer and handed here by
name. The image is created under that name (so a shader stage "map <name>" finds it in the hash before it ever looks
on disk), never purged between levels (r_sequence -1, like the gore slots), and re-specified in place when the text
changes. (gl2 copy: the image table is rebuilt on every map's registration, so the recreate hook matters here.) Mipmaps are built here with a box filter so the small, far engraving does not shimmer. The pixels are not
light-scaled or recompressed: the engraving's RGB is a 2x-modulate map whose 128 must stay exactly 128.

The renderer keeps its own copy of the last pixels per name so R_CreateBuiltinImages can bring the image back after
anything that clears the image table inside this DLL's lifetime; a vid_restart reloads the DLL (statics are zeroed),
and the client sends the pixels again after every renderer start.
===========================================================================
*/
#include "tr_local.h"

#define HZM_DYNIMG_MAX 64 // [benchsize] 3 images x 8 word slots (per-gun words), [bug-14585] 25 of the Film Room, + room

typedef struct {
    char  name[MAX_QPATH];
    int   width, height;
    byte *pic;
} hzmDynImage_t;

static hzmDynImage_t s_dynImages[HZM_DYNIMG_MAX];

static image_t *R_HZM_DynFind(const char *name)
{
    int i;

    for (i = 0; i < tr.numImages; i++) {
        if (tr.images[i] && tr.images[i]->imgName[0] && !strcmp(tr.images[i]->imgName, name)) {
            return tr.images[i];
        }
    }
    return NULL;
}

static void R_HZM_DynSpecify(image_t *image, const byte *pic, int width, int height)
{
    byte *level, *next;
    int   w = width, h = height, mip = 0, x, y, c;

    level = ri.Malloc(width * height * 4);
    Com_Memcpy(level, pic, width * height * 4);

    for (;;) {
        qglTextureImage2DEXT(image->texnum, GL_TEXTURE_2D, mip, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, level);
        if (w == 1 && h == 1) {
            break;
        }
        {
            int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
            next = ri.Malloc(nw * nh * 4);
            for (y = 0; y < nh; y++) {
                for (x = 0; x < nw; x++) {
                    int x0 = x * (w / nw), y0 = y * (h / nh), x1 = x0 + (w > 1 ? 1 : 0), y1 = y0 + (h > 1 ? 1 : 0);
                    for (c = 0; c < 4; c++) {
                        next[(y * nw + x) * 4 + c] = (byte)((level[(y0 * w + x0) * 4 + c] + level[(y0 * w + x1) * 4 + c]
                                                             + level[(y1 * w + x0) * 4 + c] + level[(y1 * w + x1) * 4 + c] + 2) >> 2);
                    }
                }
            }
            ri.Free(level);
            level = next;
            w = nw;
            h = nh;
            mip++;
        }
    }
    ri.Free(level);

    qglTextureParameterfEXT(image->texnum, GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    qglTextureParameterfEXT(image->texnum, GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    qglTextureParameterfEXT(image->texnum, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    qglTextureParameterfEXT(image->texnum, GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    image->width = image->uploadWidth = width;
    image->height = image->uploadHeight = height;
    image->internalFormat = GL_RGBA8;
    image->bytesUsed = width * height * 4 * 4 / 3;
}

static void R_HZM_DynUpload(const hzmDynImage_t *d)
{
    static byte dummy[16 * 16 * 4];
    image_t    *image = R_HZM_DynFind(d->name);

    if (!image) {
        image = R_CreateImage(d->name, dummy, 16, 16, IMGTYPE_COLORALPHA,
                              IMGFLAG_MIPMAP | IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE | IMGFLAG_CLAMPTOEDGE, GL_RGBA8);
        if (!image) {
            return;
        }
    }
    image->r_sequence = -1; // builtin-style: never purged between levels
    R_HZM_DynSpecify(image, d->pic, d->width, d->height);
}

/*
===============
RE_SetDynamicImage

exported: create or replace the named image with these RGBA pixels (width and height powers of two)
===============
*/
void RE_SetDynamicImage(const char *name, int width, int height, const byte *rgba)
{
    hzmDynImage_t *d = NULL;
    int            i;

    if (!name || !name[0] || !rgba || width < 1 || height < 1 || width > 4096 || height > 4096
        || (width & (width - 1)) || (height & (height - 1))) {
        return;
    }
    for (i = 0; i < HZM_DYNIMG_MAX; i++) {
        if (s_dynImages[i].name[0] && !strcmp(s_dynImages[i].name, name)) {
            d = &s_dynImages[i];
            break;
        }
    }
    if (!d) {
        for (i = 0; i < HZM_DYNIMG_MAX; i++) {
            if (!s_dynImages[i].name[0]) {
                d = &s_dynImages[i];
                break;
            }
        }
    }
    if (!d) {
        ri.Printf(PRINT_WARNING, "RE_SetDynamicImage: no free slot for %s\n", name);
        return;
    }
    if (d->pic && (d->width != width || d->height != height)) {
        ri.Free(d->pic);
        d->pic = NULL;
    }
    if (!d->pic) {
        d->pic = ri.Malloc(width * height * 4);
    }
    Q_strncpyz(d->name, name, sizeof(d->name));
    d->width  = width;
    d->height = height;
    Com_Memcpy(d->pic, rgba, width * height * 4);
    R_HZM_DynUpload(d);
}

/*
===============
R_HZM_DynImagesRecreate

called at the end of R_CreateBuiltinImages: brings every client image back after the image table was rebuilt
===============
*/
void R_HZM_DynImagesRecreate(void)
{
    int i;

    for (i = 0; i < HZM_DYNIMG_MAX; i++) {
        if (s_dynImages[i].name[0] && s_dynImages[i].pic) {
            R_HZM_DynUpload(&s_dynImages[i]);
        }
    }
}
