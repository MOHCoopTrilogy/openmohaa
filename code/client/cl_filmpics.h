/*
===========================================================================
HZM coop [bug-14585] - the Film Room's pictures: loaded beside the game, a fixed number of them (cl_filmpics.cpp).
===========================================================================
*/

#pragma once

// where a recording's picture comes from: its own (demos/<name>.jpg) or, without one, art out of the game's files
typedef struct {
    const char *demo;  // the recording's name
    const char *art;   // "" = its own picture; else the art's path
    char        osPath[MAX_OSPATH]; // its own picture on disk
    long long   stamp; // its own picture's time
} filmPicSource_t;

void        FilmPics_Frame(void);                                    // once per drawn frame, before the two below
int         FilmPics_Card(const filmPicSource_t *src);               // a material handle, 0 = not in yet, -1 = there is none
void        FilmPics_WantShot(const filmPicSource_t *src, float aspect); // the big picture; NULL = none
const char *FilmPics_ShotMaterial(void);                             // its material name once one is in, else NULL
void        FilmPics_Forget(const char *demo);                       // before its files are renamed or deleted: waits for the loader
void        FilmPics_RendererStarted(void);
void        FilmPics_Stats(int *uploads, double *uploadMs, double *worstMs); // since the last call (ui_frStats)
