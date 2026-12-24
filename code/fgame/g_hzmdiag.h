/*
===========================================================================
HZM coop [bug-3486] - game.dll's part of the in-game bug report (see qcommon/hzm_diag.h). g_hzmdiag.cpp.

Script errors are remembered here whether or not `developer` is set: the console prints are developer-gated and stay
exactly as they were, so a normal player's report used to arrive with no script errors at all.
===========================================================================
*/

#pragma once

// the source position the script engine is about to print for an error (gamescript.cpp PrintSourcePos)
void G_HzmScriptErrorPos(const char *file, int line, const char *sourceLine);
// one script error / compile failure; `kind` is a short label ("Script Error", "compile", "thread", ...)
void G_HzmScriptError(const char *kind, const char *text);
// HZM coop [sofix 2026-12-23] sv_hzmHitchLog <ms> (0 = off): a script compiled or a model loaded that took that long
void G_HzmHitchNote(const char *kind, const char *name, int ms);

// HZM coop [sofix 2026-12-23] sv_hzmHitchLog: one server frame that took 60 ms or more, with the CPU time this thread
// really used in it (a stop with little CPU time is the PC being busy elsewhere, not the game), and the time since the last
class G_HzmHitchFrame
{
    int       iStart;
    int       iPart;
    int       iWorst;
    int       iWorstEnt;
    long long iCpu;
    char      parts[256];

public:
    G_HzmHitchFrame();
    ~G_HzmHitchFrame();
    void Part(const char *name); // the time since the last Part goes under this name
    int  Now() const;
    void Ent(int iEnt, int iBegin); // keeps the entity whose turn took longest
};
