/*
===========================================================================
Copyright (C) 2023 the OpenMoHAA team

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

OpenMoHAA source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with OpenMoHAA source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/

// DESCRIPTION:
// FPS view model animation

#include "cg_local.h"
#include "tiki.h"

static const char *AnimPrefixList[] = {
    "",
    "unarmed",
    "papers",
    "colt45",
    "p38",
    "histandard",
    "garand",
    "kar98",
    "kar98sniper",
    "springfield",
    "thompson",
    "mp40",
    "bar",
    "mp44",
    "fraggrenade",
    "stielhandgranate",
    "bazooka",
    "panzerschreck",
    "shotgun",
    //
    // Team Assault and Team Tactics weapons
    "mg42portable",
    "webley",
    "nagantrev",
    "beretta",
    "enfield",
    "svt",
    "mosin",
    "g43",
    "enfieldl42a1",
    "carcano",
    "delisle",
    "sten",
    "ppsh",
    "moschetto",
    "fg42",
    "vickers",
    "breda",
    "f1grenade",
    "millsgrenade",
    "nebelhandgranate",
    "m18smokegrenade",
    "rdg1smokegrenade",
    "bomba",
    "bombabreda",
    "mine",
    "minedetector",
    "minedetectoraxis",
    "detonator",
    "kar98mortar",
    "PIAT",
    // HZM coop [user 2026-08-17] appended - MUST stay index-aligned with animPrefix_e below.
    // Appended rather than inserted so no existing prefix index shifts.
    "type100",
    // [user 2026-08-17] index-aligned with animPrefix_e below; appended, never inserted.
    "johnson",
    "dp28",
    "m10"
};

enum animPrefix_e {
    WPREFIX_NONE,
    WPREFIX_UNARMED,
    WPREFIX_PAPERS,
    WPREFIX_COLT45,
    WPREFIX_P38,
    WPREFIX_HISTANDARD,
    WPREFIX_GARAND,
    WPREFIX_KAR98,
    WPREFIX_KAR98SNIPER,
    WPREFIX_SPRINGFIELD,
    WPREFIX_THOMPSON,
    WPREFIX_MP40,
    WPREFIX_BAR,
    WPREFIX_MP44,
    WPREFIX_FRAGGRENADE,
    WPREFIX_STIELHANDGRANATE,
    WPREFIX_BAZOOKA,
    WPREFIX_PANZERSCHRECK,
    WPREFIX_SHOTGUN,
    //
    // Team Assault and Team Tactics weapons
    WPREFIX_MG42_PORTABLE,
    WPREFIX_WEBLEY,
    WPREFIX_NAGANTREV,
    WPREFIX_BERETTA,
    WPREFIX_ENFIELD,
    WPREFIX_SVT,
    WPREFIX_MOSIN,
    WPREFIX_G43,
    WPREFIX_ENFIELDL42A,
    WPREFIX_CARCANO,
    WPREFIX_DELISLE,
    WPREFIX_STEN,
    WPREFIX_PPSH,
    WPREFIX_MOSCHETTO,
    WPREFIX_FG42,
    WPREFIX_VICKERS,
    WPREFIX_BREDA,
    WPREFIX_F1_GRENADE,
    WPREFIX_MILLS_GRENADE,
    WPREFIX_NEBELHANDGRANATE,
    WPREFIX_M18_SMOKE_GRENADE,
    WPREFIX_RDG1_SMOKE_GRENADE,
    WPREFIX_BOMBA,
    WPREFIX_BOMBA_BREDA,
    WPREFIX_MINE,
    WPREFIX_MINE_DETECTOR,
    WPREFIX_MINE_DETECTOR_AXIS,
    WPREFIX_DETONATOR,
    WPREFIX_KAR98_MORTAR,
    WPREFIX_PIAT,
    WPREFIX_TYPE100,       // [user 2026-08-17] matches "type100" in AnimPrefixList
    WPREFIX_JOHNSON,       // [user 2026-08-17] matches "johnson" in AnimPrefixList
    WPREFIX_DP28,          // [user 2026-08-17] matches "dp28" in AnimPrefixList
    WPREFIX_M10            // [user 2026-08-17] matches "m10" in AnimPrefixList
};

int CG_GetVMAnimPrefixIndex()
{
    const char *szWeaponName;
    int         iWeaponClass;

    static char szSkinBase[64];

    iWeaponClass = cg.snap->ps.stats[STAT_EQUIPPED_WEAPON];
    szWeaponName = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);

    //
    // [user 2026-08-17] A skin variant is named "<Base Gun> (<Finish>)". Resolve it to the base
    // gun before any of the name matching below, so a re-skin inherits the right hands instead of
    // dropping through to its weapon class default. Doing this per-variant would mean an entry
    // here for every gun times every finish; doing it once costs nothing and covers all of them.
    // A skin must never change how the weapon animates - that is what makes it a skin.
    //
    if (CoopStripSkinSuffix(szWeaponName, szSkinBase, sizeof(szSkinBase))) {
        szWeaponName = szSkinBase;
    }

    // HZM coop [reload audit phase B] TEST-ONLY: coop_vmPrefixTest "<weapon name>=<prefix>" swaps one gun's
    // whole first-person prefix for a slot-run comparison. Default empty = off.
    {
        static cvar_t *pPrefixTest = NULL;
        const char    *eq;
        int            k;

        if (!pPrefixTest) {
            pPrefixTest = cgi.Cvar_Get("coop_vmPrefixTest", "", 0);
        }
        eq = pPrefixTest->string[0] ? strchr(pPrefixTest->string, '=') : NULL;
        if (eq && (int)(eq - pPrefixTest->string) == (int)strlen(szWeaponName)
            && !Q_stricmpn(pPrefixTest->string, szWeaponName, (int)(eq - pPrefixTest->string))) {
            for (k = 1; k < (int)(sizeof(AnimPrefixList) / sizeof(AnimPrefixList[0])); k++) {
                if (AnimPrefixList[k] && !Q_stricmp(AnimPrefixList[k], eq + 1)) {
                    return k;
                }
            }
        }
    }

    if (iWeaponClass & WEAPON_CLASS_ANY_ITEM) {
        if (!Q_stricmp(szWeaponName, "Papers")) {
            return WPREFIX_PAPERS;
        }
        if (!Q_stricmp(szWeaponName, "Packed MG42 Turret")) {
            return WPREFIX_MG42_PORTABLE;
        }
    } else if (iWeaponClass & WEAPON_CLASS_PISTOL) {
        if (!Q_stricmp(szWeaponName, "Colt 45")) {
            return WPREFIX_COLT45;
        }
        if (!Q_stricmp(szWeaponName, "Walther P38")) {
            return WPREFIX_P38;
        }
        if (!Q_stricmp(szWeaponName, "Hi-Standard Silenced")) {
            return WPREFIX_HISTANDARD;
        }

        //
        // Team Assault and Team Tactics
        //
        if (!Q_stricmp(szWeaponName, "Webley Revolver")) {
            return WPREFIX_WEBLEY;
        }
        if (!Q_stricmp(szWeaponName, "Nagant Revolver")) {
            return WPREFIX_NAGANTREV;
        }
        if (!Q_stricmp(szWeaponName, "Beretta")) {
            return WPREFIX_BERETTA;
        }
        //
        // HZM coop [user 2026-08-17]: East's Mauser C96 is rigged to the P38 skeleton - that is
        // what let his mod ship as a P38 replacement and inherit its animations. Without this the
        // pistol-class fallback below would hand it Colt 45 hands, which is the wrong rig.
        //
        if (!Q_stricmp(szWeaponName, "Mauser C96")) {
            return WPREFIX_P38;
        }
        //
        // HZM coop [user 2026-08-17]: the S&W M10 gets its own prefix because East shipped a real
        // 141 KB first-person reload with it - a revolver reload looks nothing like a Colt's
        // magazine swap, so borrowing the Colt's hands would have thrown the good part away.
        //
        if (!Q_stricmp(szWeaponName, "S&W M10 .38")) {
            return WPREFIX_M10;
        }
        // HZM coop [reload audit phase B] the renamed colt45_colt1911w.tik is a Webley break-top mesh (the pack
        // ships webley_* world anims for it): it takes the Webley's hands, and its torso is RELOAD_WEBLEY.
        if (!Q_stricmp(szWeaponName, "Webley Mk VI")) {
            return WPREFIX_WEBLEY;
        }

        return WPREFIX_COLT45;
    } else if (iWeaponClass & WEAPON_CLASS_RIFLE) {
        if (!Q_stricmp(szWeaponName, "M1 Garand")) {
            return WPREFIX_GARAND;
        }
        if (!Q_stricmp(szWeaponName, "Mauser KAR 98K")) {
            return WPREFIX_KAR98;
        }
        if (!Q_stricmp(szWeaponName, "KAR98 - Sniper")) {
            return WPREFIX_KAR98SNIPER;
        }
        if (!Q_stricmp(szWeaponName, "Springfield '03 Sniper")) {
            return WPREFIX_SPRINGFIELD;
        }

        //
        // Team Assault and Team Tactics
        //
        if (!Q_stricmp(szWeaponName, "Lee-Enfield")) {
            return WPREFIX_ENFIELD;
        }
        if (!Q_stricmp(szWeaponName, "SVT 40")) {
            return WPREFIX_SVT;
        }
        if (!Q_stricmp(szWeaponName, "Mosin Nagant Rifle")) {
            return WPREFIX_MOSIN;
        }
        // HZM coop [g43 irons 2026-10-12] "G 43 Irons" = the G43 without its scope (coop_g43_irons*.tik): the same
        // hands. It is a base name of its own on purpose - the scope table (cg_hzmscope.c) lists "G 43".
        if (!Q_stricmp(szWeaponName, "G 43") || !Q_stricmp(szWeaponName, "G 43 Irons")) {
            return WPREFIX_G43;
        }
        if (!Q_stricmp(szWeaponName, "Enfield L42A1")) {
            return WPREFIX_ENFIELDL42A;
        }
        if (!Q_stricmp(szWeaponName, "Carcano")) {
            return WPREFIX_CARCANO;
        }
        if (!Q_stricmp(szWeaponName, "DeLisle")) {
            return WPREFIX_DELISLE;
        }

        //
        // HZM coop [user 07-12]: imported (xw) rifles share their vanilla base gun's 1P anim set
        // (reload/bolt/charge/fire viewmodels + their client sounds) instead of the garand fallback.
        //
        if (!Q_stricmp(szWeaponName, "G43 Sniper")) {
            return WPREFIX_G43;
        }
        if (!Q_stricmp(szWeaponName, "StG44 Scoped")) {
            return WPREFIX_MP44;
        }
        if (!Q_stricmp(szWeaponName, "Arisaka Type 99") || !Q_stricmp(szWeaponName, "Arisaka Sniper")) {
            return WPREFIX_KAR98;
        }
        if (!Q_stricmp(szWeaponName, "Silenced Kar98 Sniper")) {
            return WPREFIX_KAR98SNIPER;
        }
        if (!Q_stricmp(szWeaponName, "Mosin-Nagant Sniper") || !Q_stricmp(szWeaponName, "Silenced Mosin Sniper")) {
            return WPREFIX_MOSIN;
        }
        if (!Q_stricmp(szWeaponName, "Carcano Sniper")) {
            return WPREFIX_CARCANO;
        }
        if (!Q_stricmp(szWeaponName, "Lee-Enfield Sniper")) {
            return WPREFIX_ENFIELD;
        }
        if (!Q_stricmp(szWeaponName, "Springfield M1903")) {
            return WPREFIX_SPRINGFIELD;
        }
        //
        // HZM coop [user 2026-08-17]: the Johnson gets its OWN prefix rather than borrowing the
        // Garand's, because East shipped a real 91-frame first-person reload with it. Mapping it
        // to WPREFIX_GARAND would have thrown that away - the same defect as the FG42 wearing StG
        // 44 hands and the Type 100 wearing the Sten's.
        //
        if (!Q_stricmp(szWeaponName, "Johnson M1941")) {
            return WPREFIX_JOHNSON;
        }

        return WPREFIX_GARAND;
    } else if (iWeaponClass & WEAPON_CLASS_SMG) {
        if (!Q_stricmp(szWeaponName, "Thompson")) {
            return WPREFIX_THOMPSON;
        }
        if (!Q_stricmp(szWeaponName, "MP40")) {
            return WPREFIX_MP40;
        }
        //
        // Team Assault and Team Tactics
        //
        if (!Q_stricmp(szWeaponName, "Sten Mark II")) {
            return WPREFIX_STEN;
        }
        // HZM coop [newguns 2026-11-09]: the MP 28 (BrendanStakenburg's CC BY model) is rigged on the Sten's bones:
        // both feed from a magazine on the LEFT side.
        if (!Q_stricmp(szWeaponName, "MP28")) {
            return WPREFIX_STEN;
        }
        if (!Q_stricmp(szWeaponName, "PPSH SMG")) {
            return WPREFIX_PPSH;
        }
        if (!Q_stricmp(szWeaponName, "Moschetto")) {
            return WPREFIX_MOSCHETTO;
        }

        //
        // HZM coop [user 07-12]: imported (xw) SMGs share their vanilla base gun's 1P anim set:
        // Type 100 -> Sten (user spec), Grease Guns / Silenced MP40 / Silenced PPS-43 -> MP40
        // (user spec), Beretta M38 (moschetto) -> Moschetto.
        //
        if (!Q_stricmp(szWeaponName, "Type 100 SMG")) {
            // HZM coop [user 2026-08-17] - was WPREFIX_STEN, per the 07-12 spec above. That spec was
            // made on the assumption the xw pack shipped no first-person animations for this gun.
            // It does: models/human/animation/viewmodel/type100/ carries five DISTINCT anims
            // (verified by hash, not by size - four of them share a byte count by coincidence),
            // including a 76-frame reload. Borrowing the Sten's threw all of that away. Same defect
            // as the FG42's WPREFIX_MP44 mapping, found by auditing the pack for shipped-but-
            // unreferenced content. Revert this one line to go back to Sten hands.
            return WPREFIX_TYPE100;
        }
        if (!Q_stricmp(szWeaponName, "M3 Grease Gun") || !Q_stricmp(szWeaponName, "Silenced Grease Gun")
            || !Q_stricmp(szWeaponName, "Silenced MP40") || !Q_stricmp(szWeaponName, "Silenced PPS-43")) {
            return WPREFIX_MP40;
        }
        if (!Q_stricmp(szWeaponName, "Beretta M38")) {
            return WPREFIX_MOSCHETTO;
        }

        return WPREFIX_THOMPSON;
    } else if (iWeaponClass & WEAPON_CLASS_MG) {
        if (!Q_stricmp(szWeaponName, "BAR")) {
            return WPREFIX_BAR;
        }
        if (!Q_stricmp(szWeaponName, "StG 44")) {
            return WPREFIX_MP44;
        }
        //
        // HZM coop [user 2026-08-17]: Lt. Pato shipped real first-person animations with the DP-28
        // - fire, a 161 KB reload and a pullout - so it gets its own prefix. He wired them by
        // overwriting the BAR's aliases in his own fps_anims_mg.txt; giving the DP a prefix instead
        // is what lets both guns keep their hands.
        //
        if (!Q_stricmp(szWeaponName, "DP-28")) {
            return WPREFIX_DP28;
        }
        //
        // Team Assault and Team Tactics
        //
        // HZM coop [fg42 irons 2026-10-13] "FG 42 Irons" = the FG 42 without its scope (coop_fg42_irons*.tik): the same hands
        if (!Q_stricmp(szWeaponName, "FG 42") || !Q_stricmp(szWeaponName, "FG 42 Irons")) {
            // HZM coop [user 2026-08-17] - was WPREFIX_MP44, which is why the FG42 kept using StG 44
            // hands: the engine asked for mp44_* aliases, so repointing the fg42_* ones in
            // fps_anims_mg.txt could never take effect. WPREFIX_FG42 was declared in the enum and the
            // "fg42" string sits at the matching index in AnimPrefixList, but it was NEVER RETURNED
            // anywhere - a prefix wired up on both sides and left unreachable in the middle.
            // Now that DaRKaNGeL's real fg42_stand_idle/fire/reload animations exist, this is the
            // line that lets them be selected. cgame.dll-only change.
            return WPREFIX_FG42;
        }
        if (!Q_stricmp(szWeaponName, "Vickers-Berthier")) {
            return WPREFIX_VICKERS;
        }
        // HZM coop [newguns 2026-11-09]: the Bren (maximiliaanmaene's CC BY model) is rigged on the Vickers-Berthier's
        // bones - the same .303 top-magazine LMG - so it uses the VB's hands (docs/proposals/newguns_2026-11-09).
        if (!Q_stricmp(szWeaponName, "Bren")) {
            return WPREFIX_VICKERS;
        }
        if (!Q_stricmp(szWeaponName, "Breda")) {
            return WPREFIX_BREDA;
        }

        return WPREFIX_BAR;
    } else if (iWeaponClass & WEAPON_CLASS_GRENADE) {
        if (!Q_stricmp(szWeaponName, "Frag Grenade")) {
            return WPREFIX_FRAGGRENADE;
        }
        if (!Q_stricmp(szWeaponName, "Stielhandgranate")) {
            return WPREFIX_STIELHANDGRANATE;
        }
        //
        // Team Assault and Team Tactics
        //
        if (!Q_stricmp(szWeaponName, "F1 Grenade")) {
            return WPREFIX_F1_GRENADE;
        }
        if (!Q_stricmp(szWeaponName, "Mills Grenade")) {
            return WPREFIX_MILLS_GRENADE;
        }
        if (!Q_stricmp(szWeaponName, "Nebelhandgranate")) {
            return WPREFIX_NEBELHANDGRANATE;
        }
        if (!Q_stricmp(szWeaponName, "M18 Smoke Grenade")) {
            return WPREFIX_M18_SMOKE_GRENADE;
        }
        if (!Q_stricmp(szWeaponName, "RDG-1 Smoke Grenade")) {
            return WPREFIX_RDG1_SMOKE_GRENADE;
        }
        if (!Q_stricmp(szWeaponName, "Bomba A Mano")) {
            return WPREFIX_BOMBA;
        }
        if (!Q_stricmp(szWeaponName, "Bomba A Mano Breda")) {
            return WPREFIX_BOMBA_BREDA;
        }
        if (!Q_stricmp(szWeaponName, "LandmineAllies")) {
            return WPREFIX_MINE;
        }
        if (!Q_stricmp(szWeaponName, "LandmineAxis")) {
            return WPREFIX_MINE;
        }
        if (!Q_stricmp(szWeaponName, "Minensuchgerat")) {
            return WPREFIX_MINE_DETECTOR_AXIS;
        }
        if (!Q_stricmp(szWeaponName, "Minedetector")) {
            return WPREFIX_MINE_DETECTOR;
        }

        return WPREFIX_FRAGGRENADE;
    } else if (iWeaponClass & WEAPON_CLASS_HEAVY) {
        if (!Q_stricmp(szWeaponName, "Bazooka")) {
            return WPREFIX_BAZOOKA;
        }
        if (!Q_stricmp(szWeaponName, "Panzerschreck")) {
            return WPREFIX_PANZERSCHRECK;
        }
        //
        // HZM coop [user 2026-08-17]: East's Panzerfaust is a re-skin of the Panzerschreck MESH, so
        // the Panzerschreck's hands are not a fallback here - they are the correct rig. He shipped
        // no first-person animations of his own.
        //
        if (!Q_stricmp(szWeaponName, "Panzerfaust")) {
            return WPREFIX_PANZERSCHRECK;
        }
        if (!Q_stricmp(szWeaponName, "Gewehrgranate")) {
            return WPREFIX_KAR98_MORTAR;
        }
        if (!Q_stricmp(szWeaponName, "Shotgun")) {
            return WPREFIX_SHOTGUN;
        }
        //
        // Team Assault and Team Tactics
        //
        if (!Q_stricmp(szWeaponName, "PIAT")) {
            return WPREFIX_PIAT;
        }

        return WPREFIX_BAZOOKA;
    }

    return WPREFIX_UNARMED;
}


// HZM coop [user 2026-08-20] MINIMUM VIEWMODEL CROSSBLEND.
//
// "coming out of ads is still not smooth, it seems pretty choppy with the anims" - and the reason
// is data, not code. The blend duration between two viewmodel animations comes from the TIKI's
// authored `crossblend` value. A survey of all 688 retail weapon tikis found that only 32 declare
// one at all (every one of those is 0.1). The other 656 declare nothing, so Anim_CrossblendTime
// returns 0, which the caller reads as "no crossblend" and takes a HARD CUT between states.
//
// So on the overwhelming majority of weapons there was never any blend between viewmodel animation
// states at all. ADS is the `charge` animation in this codebase, so entering and leaving sights is
// an idle<->charge state change - i.e. exactly one of those hard cuts, on almost every gun. That is
// the "choppy anims" half of the ADS complaint, and it is distinct from the POSE snap fixed
// separately in cg_view.c/cg_modelanim.c.
//
// Rather than edit 656 tiki files (which we do not ship and would have to start shipping), impose a
// floor here. Authored values still win when they are LONGER.
//
// FIRE is deliberately exempt. A fire animation restarts on every shot, and blending each shot into
// the previous one would smear exactly the snap that makes a weapon feel like it discharges. Its
// authored value - usually none - is left alone.
// The animation being blended AWAY from. g_iLastVMAnim has already been overwritten with the
// INCOMING animation by the time the first crossblend call site runs, so testing it alone would
// catch entering ADS and miss leaving it - which is the direction actually complained about.
// HZM coop - client-only viewmodel anim id for the lower/raise idle gesture. NOT a server value.
#define COOP_VM_ANIM_IDLELOWER 15
// HZM coop [aimed per-shot cycle 2026-10-12] client-only: the hands rack a hand-cycled gun after an aimed shot
#define COOP_VM_ANIM_CYCLE 16

static int s_iCoopPrevVMAnim = -1;
// HZM coop [heavy lane 2026-10-13, shotgun] the reload in progress STARTED on an empty gun (taken when its `reload` row
// is chosen): the end of a start / single / end reload racks the action only then (apply_sgpump.py)
static qboolean s_coopReloadFromEmpty = qtrue;
// HZM coop [heavy lane 2026-10-13, shotgun] the end row now starting is a BREAK-OFF with a round chambered: the server
// stepped the view-anim change counter by two (state RELOAD_SHOTGUN_BREAK_QUICK, apply_sgbreak.py)
static qboolean s_coopReloadBreak = qfalse;
// HZM coop [stress reload 2026-10-25, README item 6] WHICH RELOAD IS RUNNING. The server picks calm / stress / mishap once
// per reload (Player::CoopReloadPick) and publishes it in STAT_MGHEAT bits 8-9 for the length of the torso reload; the
// view model latches it on the frame the reload row starts, so the hands row and the gun's client clips of one reload
// agree for its whole length. coop_vmReloadVar 0 = always calm (off switch).
static int s_coopRelVar = 0;
int        CG_CoopReloadVar(void)
{
    return s_coopRelVar;
}
static void CoopLatchReloadVar(void)
{
    static cvar_t *pOn = NULL;
    int            v = 0;
    if (!pOn) {
        pOn = cgi.Cvar_Get("coop_vmReloadVar", "1", 0);
    }
    if (pOn->integer && cg.snap && !(cg.snap->ps.pm_flags & PMF_TURRET)) {
        v = (cg.snap->ps.stats[STAT_MGHEAT] >> 8) & 3;
        if (v > 2) {
            v = 0;
        }
    }
    s_coopRelVar = v;
}

qboolean        CG_CoopReloadFromEmpty(void)
{
    return s_coopReloadFromEmpty;
}
static qboolean s_coopAdsClip = qfalse; // HZM coop [adsanim] the clip being started is a <gun>_<anim>_ads variant
static qboolean s_coopAdsBolt = qfalse; // HZM coop [adsreload] ...and it is a bolt (rechamber) clip
static int      s_coopAdsSlot = -1;     // HZM coop [adsbolt] slot playing an _ads clip (-1 = none)
static qboolean s_coopAdsScopedReload = qfalse; // [scopes1025] the _ads clip is a SCOPED per-weapon reload row (coopr_<key>_reload*_ads): a hold class for the rig
static int      s_coopSwapSlot = -1;    // HZM coop [adsbolt] slot of the hip clip swapped in on ADS release
static char     s_szCoopHipAnim[MAX_QPATH]; // HZM coop [adsbolt] the hip clip the _ads clip stands in for
int             g_iCoopVmTagSnap = -100000; // HZM coop [adsbolt] cg.time of an ADS-release swap (no tag fade)

// HZM coop [weaponview 2026-10-04] F2: the crossblend weight was LINEAR in time - a velocity step at the first and the
// last frame of every clip change (ADS in/out, reload in/out, bolt in/out), which reads as a small pop at both ends.
// Smoothstep keeps the same duration and the same midpoint and starts/ends at zero rate. Applied identically where the
// fraction is DISPLAYED and where it is frozen into the slot weights on a mid-blend change, so weights stay continuous.
static int   s_coopSlotAim[MAX_FRAMEINFOS]; // HZM coop [weaponview] 1 = the clip in this slot is an aim pose
static float s_fCoopVMAimW = 1.0f;         // displayed weight of aim-pose clips, this frame
static float s_fCoopVMCurW = 1.0f;         // displayed weight of the newest clip, this frame

static int CoopVMAnimIsAim(int a)
{
    return (a == VM_ANIM_IDLE || a == VM_ANIM_IDLE_0 || a == VM_ANIM_IDLE_1 || a == VM_ANIM_IDLE_2 || a == VM_ANIM_CHARGE);
}

// HZM coop [adsbolt] the newest view clip is a <gun>_<anim>_ads clip: both its weapon tags are keyed ON the gun, so
// cg_modelanim.c keeps the local view weapon on tag_weapon_right through the server's attachtohand offhand.
// HZM coop [adsbolt] an _ads clip's hand rides ONE mesh's bolt, but a view-model prefix is shared by other meshes
// (kar98: the Gewehr 98 variant and the Arisaka Type 99, whose knobs sit 1-1.5 u elsewhere). The clip plays only
// on the gun it was authored on and its re-skins (same sight geometry = same mesh). Prefixes not listed: no guard.
static qboolean CoopAdsClipFitsHeldGun(const char *prefix)
{
    static const char *kAuthored[][2] = {{"kar98", "Mauser KAR 98K"}, {"springfield", "Springfield M1903"},
                                         {"mosin", "Mosin Nagant Rifle"}, {"enfield", "Lee-Enfield"}};
    int i;

    if (!cg.snap || cg.snap->ps.activeItems[1] < 0) {
        return qfalse;
    }
    {   // [scopes1025] a SCOPED rifle held up to the eye may play a prefix `_ads` row only on the prefixes whose rows were baked for the scoped guns; every other scoped gun on a shared
        // prefix (Arisaka / silenced Kar98 / Mosin ... ) plays its own per-weapon row (`coopr_<weapon key>_rechamber_ads`, picked in CG_ViewModelAnimation) or the hip clip - never
        // a clip authored for another mesh. Unscoped guns fall through to the iron-sight guard below (the old kScoped short-circuit wrongly refused them: unscoped Springfield /
        // Mosin / Enfield lost their authored aimed bolt).
        static const char *kScoped[] = {"kar98sniper", "springfield"};
        int                j;
        if (CG_HzmScopeRaiseOwns()) {
            // [scopehold 2026-11-01] under the scope a PREFIX `_ads` row is never trusted by default: the prefix is shared with iron-sight guns (garand -> the
            // Garand sniper / silenced Garand, springfield -> the iron M1903) and every clip baked for the scoped eye so far swung the rifle out of the eye
            // (BOLT_HANDOFF.md). The held scoped aim pose takes the bolt / reload instead (CoopScopeHoldRow). coop_scopePrefixAds 1 = the old test path.
            if (cgi.Cvar_Get("coop_scopePrefixAds", "0", 0)->integer && cgi.Cvar_Get("coop_scopeBoltAds", "1", CVAR_ARCHIVE)->integer) {
                for (j = 0; j < 2; j++) {
                    if (!Q_stricmp(prefix, kScoped[j])) {
                        return qtrue;
                    }
                }
            }
            return qfalse;
        }
    }
    for (i = 0; i < (int)(sizeof(kAuthored) / sizeof(kAuthored[0])); i++) {
        if (!Q_stricmp(prefix, kAuthored[i][0])) {
            return CG_AdsSightSameMesh(CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]), kAuthored[i][1]);
        }
    }
    return qtrue;
}

// HZM coop [adsprop 2026-10-05] a reload's ammo prop (models/ammo/*) attached by the server before the reload view
// clip has taken over would hang on the aim/idle clip's weapon tag - a magazine standing beside the gun for a few
// frames. Hidden until a reload-family clip is the newest clip and holds at least half of the crossblend.
qboolean CG_VMAmmoPropEarly(dtiki_t *tiki)
{
    const char *name = tiki ? cgi.TIKI_Name(tiki) : NULL;
    int         a;

    if (!name || !strstr(name, "ammo/")) {
        return qfalse;
    }
    if (CG_VMScopeHoldClip()) {
        return qtrue;   // [scopehold] the hands hold the scoped aim pose through the reload: the clip / round would hang beside the rifle
    }
    a = cgi.anim->g_iLastVMAnim;
    if ((a == VM_ANIM_RELOAD || a == VM_ANIM_RELOAD_SINGLE || a == VM_ANIM_RELOAD_END || a == VM_ANIM_RECHAMBER)
        && CG_VMCurWeight() >= 0.5f) {
        return qfalse;
    }
    return qtrue;
}

// HZM coop [aimed per-shot cycle 2026-10-12] the client-only cycle clip is what the hands are playing right now
qboolean CG_VMAimedCycleActive(void)
{
    return (cgi.anim && cgi.anim->g_iLastVMAnim == COOP_VM_ANIM_CYCLE) ? qtrue : qfalse;
}

qboolean CG_VMAdsTagRight(void)
{
    // HZM coop [adsreload] bolt clips only: a reload clip keeps the server's tag (its ammo prop rides the other hand)
    // HZM coop [ads rifles 2026-10-12] ...and only while the aimed bolt clip is still BLENDING IN (that is what the
    // override is for: the aim pose's tag_weapon_left sits ~16 u up the fore-end). Once the clip is alone on screen
    // both of its tags hold the gun, and the gun must ride the server's tag - the OFF hand, which is still. Kept on
    // tag_weapon_right for the whole clip it hung off the hand that travels to the bolt: the clip's tag keys undo that
    // hand's motion only AT the clip's frames (40 fps), and between them lerp(arm) x lerp(tag) is not the gun's pose,
    // so the rifle jittered 10-20 px (about 1 deg, single rendered frames up to 3 deg) for the 0.2 s of the reach and
    // again on the hand's way back to the grip - the "3-8 % at the two ends of each clip" of runs ra5-ra7, and the
    // same in the shipped hand-keyed clips (run rb3, VMH probe: tag R for all 69 frames, gun y -0.82..-1.11..-0.57).
    // [scopehold] the held scoped aim pose: the gun stays in the right hand for the whole bolt / reload - the pose's tag_weapon_left sits up the fore-end,
    // so following the server's attachtohand offhand would shove the rifle (and the lens) off the eye
    if (CG_VMScopeHoldClip()) {
        return qtrue;
    }
    // ...and while the scope is up with the hands in an aim pose at all: the server's offhand hand-off can arrive a frame before the reload row that starts the
    // hold (run b8 Carcano: the lens jumped 0.17 of the screen on the reload's first frame and eased back with the tag fade)
    // (not inside an authored aimed BOLT clip: its right hand travels to the bolt, the still left hand must carry the gun - below)
    if (cgi.anim && CG_HzmScopeRaiseOwns() && cgi.Cvar_Get("coop_scopeHoldCycle", "1", CVAR_ARCHIVE)->integer
        && s_coopSlotAim[cgi.anim->g_iCurrentVMAnimSlot]
        && !(s_coopAdsBolt && s_coopAdsSlot >= 0 && s_coopAdsSlot == cgi.anim->g_iCurrentVMAnimSlot)) {
        return qtrue;
    }
    return (s_coopAdsSlot >= 0 && s_coopAdsSlot == cgi.anim->g_iCurrentVMAnimSlot && s_coopAdsBolt
            && s_fCoopVMCurW < 0.999f)
             ? qtrue
             : qfalse;
}

// HZM coop [ads rifles 2026-10-12] the hands play a `<gun>_rechamber_ads` clip (blending in or alone): the held gun
// then shows its tik's `rechamber_ads` (cg_modelanim.c) - the hand rides THAT clip's bolt
qboolean CG_VMAdsBoltClip(void)
{
    return (cgi.anim && s_coopAdsSlot >= 0 && s_coopAdsSlot == cgi.anim->g_iCurrentVMAnimSlot && s_coopAdsBolt) ? qtrue : qfalse;
}

// [scopes1025] the newest view clip is a scoped per-weapon reload _ads row: cg_view.c holds the aim correction at full weight while it plays
qboolean CG_VMScopedReloadAdsClip(void)
{
    return (cgi.anim && s_coopAdsSlot >= 0 && s_coopAdsSlot == cgi.anim->g_iCurrentVMAnimSlot && s_coopAdsScopedReload) ? qtrue : qfalse;
}

// [scopehold 2026-11-01] the newest view clip is the held scoped aim pose standing in for a bolt / reload (no hands motion, no ammo prop)
static qboolean s_coopScopeHold = qfalse;
static qboolean s_coopScopeRepick = qfalse; // [scopehold] this anim "change" is the scope coming up mid bolt / reload, not a new clip from the server
qboolean CG_VMScopeHoldClip(void)
{
    return (cgi.anim && s_coopAdsSlot >= 0 && s_coopAdsSlot == cgi.anim->g_iCurrentVMAnimSlot && s_coopScopeHold) ? qtrue : qfalse;
}

// HZM coop [ads rifles 2026-10-12] an aimed bolt clip is the only clip on screen: both weapon tags hold the gun
qboolean CG_VMAdsBoltSolo(void)
{
    return (s_coopAdsSlot >= 0 && s_coopAdsSlot == cgi.anim->g_iCurrentVMAnimSlot && s_coopAdsBolt
            && s_fCoopVMCurW >= 0.999f)
             ? qtrue
             : qfalse;
}

float CG_VMAimWeight(void)
{
    return s_fCoopVMAimW;
}

float CG_VMCurWeight(void)
{
    return s_fCoopVMCurW; // displayed share of the newest clip (1 = no crossblend running)
}

static float CoopVMBlendShape(float f)
{
    if (CG_VmHandFix() < 0.5f || f <= 0.0f || f >= 1.0f) {
        return f;
    }
    return f * f * (3.0f - 2.0f * f);
}

static float CoopVMCrossblend(dtiki_t *pTiki, int index)
{
    static cvar_t *pBlend   = NULL;
    float          authored = cgi.Anim_CrossblendTime(pTiki, index);

    // HZM coop [adsbolt] the hip clip swapped in on ADS release blends on its own (longer) time
    if (s_coopSwapSlot >= 0 && s_coopSwapSlot == cgi.anim->g_iCurrentVMAnimSlot
        && index == cgi.anim->g_VMFrameInfo[s_coopSwapSlot].index) {
        cvar_t *pSw = cgi.Cvar_Get("coop_vmAdsSwapBlend", "0.25", 0);
        return pSw->value > 0.0f ? pSw->value : 0.25f;
    }
    // HZM coop [adsbolt] an _ads clip starts bit-identical to the `charge` aim pose it replaces, so it needs no
    // 0.3 s ADS floor - and that long blend dragged the gun with the right hand as it left the grip (run ab2):
    // tag_weapon_right is a child of the hand, and its blended local swings while the hand travels.
    if (s_coopAdsSlot >= 0 && s_coopAdsSlot == cgi.anim->g_iCurrentVMAnimSlot
        && index == cgi.anim->g_VMFrameInfo[s_coopAdsSlot].index) {
        cvar_t *pIn = cgi.Cvar_Get("coop_vmAdsInBlend", "0.06", 0);
        return pIn->value >= 0.0f ? pIn->value : 0.06f;
    }
    if (!pBlend) {
        pBlend = cgi.Cvar_Get("coop_vmBlend", "0.12", CVAR_ARCHIVE); // 0 = vanilla hard cuts
    }
    // FIRE is exempt because it restarts every shot and blending each into the last would smear
    // the discharge snap. RELOAD_SINGLE and LADDERSTEP are exempt for a sharper reason: they 
    // restart against THEMSELVES - once per shell, once per rung - so a floor would cross-fade an
    // animation with a time-shifted copy of itself and average the hand positions into mush.
    if (cgi.anim->g_iLastVMAnim == VM_ANIM_FIRE || cgi.anim->g_iLastVMAnim == VM_ANIM_FIRE_SECONDARY
        || cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD_SINGLE
        || cgi.anim->g_iLastVMAnim == VM_ANIM_LADDERSTEP) {
        return authored;
    }
    // [user 2026-08-21] "STG44 anim still not great coming out of ads its still very jolty."
    //
    // The pose and the animation were still finishing at different times. The ADS pose factor eases
    // out at 8.5/s - about 350 ms to settle - while the general crossblend floor is 120 ms. So the
    // viewmodel animation had fully returned to idle while the sight rotation, screen shift and
    // world zoom were still travelling for another ~230 ms. Two halves of one motion arriving a
    // fifth of a second apart is exactly what reads as a jolt, and it is why fixing the pose and
    // then the zoom each helped without curing it.
    //
    // ADS is the `charge` animation in this codebase, so give that transition its own floor matched
    // to the pose ease. Everything else keeps the shorter general floor - a reload or a bolt cycle
    // does not want a third of a second of blend.
    if (cgi.anim->g_iLastVMAnim == VM_ANIM_CHARGE || s_iCoopPrevVMAnim == VM_ANIM_CHARGE) {
        static cvar_t *pBlendAds = NULL;
        if (!pBlendAds) {
            pBlendAds = cgi.Cvar_Get("coop_vmBlendAds", "0.30", CVAR_ARCHIVE);
        }
        if (authored < pBlendAds->value) {
            return pBlendAds->value;
        }
        return authored;
    }
    if (authored < pBlend->value) {
        return pBlend->value;
    }
    return authored;
}

// HZM coop [reload audit phase B] "Mosin-Nagant Sniper" -> "mosin_nagant_sniper"
static void CoopWeaponKey(const char *name, char *out, int outSize)
{
    int n = 0, gap = 0;

    for (; *name && n < outSize - 1; name++) {
        char c = *name;
        if (c >= 'A' && c <= 'Z') {
            c = c - 'A' + 'a';
        }
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            if (gap && n > 0 && n < outSize - 2) {
                out[n++] = '_';
            }
            out[n++] = c;
            gap      = 0;
        } else {
            gap = 1;
        }
    }
    out[n] = 0;
}

// HZM coop [reload audit phase B] exact weapon name first, then the "(Finish)"-stripped base
static void CoopPerWeaponReloadAnim(dtiki_t *pTiki, const char *suffix, char *anim, int animSize)
{
    const char *wpn;
    char        base[64], key[64], tryName[MAX_QPATH];
    int         pass;

    if (!pTiki || !cg.snap || cg.snap->ps.activeItems[1] < 0) {
        return;
    }
    wpn = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
    if (!wpn || !*wpn) {
        return;
    }
    for (pass = 0; pass < 2; pass++) {
        if (pass == 0) {
            CoopWeaponKey(wpn, key, sizeof(key));
        } else {
            if (!CoopStripSkinSuffix(wpn, base, sizeof(base))) {
                return;
            }
            CoopWeaponKey(base, key, sizeof(key));
        }
        Com_sprintf(tryName, sizeof(tryName), "coopr_%s_%s", key, suffix);
        if (cgi.Anim_NumForName(pTiki, tryName) != -1) {
            Q_strncpyz(anim, tryName, animSize);
            return;
        }
    }
}

// HZM coop [discguns 2026-11-16, bug-11349] a SCOPED per-weapon row `coopr_<weapon key>_<sfx>`: the held gun's exact key first, then
// its base gun's key ("(Finish)" / disc-variant name stripped, the byo alias rows) when the held gun is the SAME MESH as that base
// (CG_AdsSightSameMesh: a finish skin, a converted disc gun whose sight row names the base as its twin). The exact-key-only lookup
// left every finish skin and disc variant of a scoped rifle on the hip bolt / hip shot. -> qtrue + the row name in out.
static qboolean CoopScopedRowName(dtiki_t *pTiki, const char *sfx, char *out, int outSize)
{
    char        key[MAX_QPATH], base[64];
    const char *wpn;

    if (!pTiki || !cg.snap || cg.snap->ps.activeItems[1] < 0) {
        return qfalse;
    }
    wpn = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
    CoopWeaponKey(wpn, key, sizeof(key));
    Com_sprintf(out, outSize, "coopr_%s_%s", key, sfx);
    if (cgi.Anim_NumForName(pTiki, out) != -1) {
        return qtrue;
    }
    if (CoopStripSkinSuffix(wpn, base, sizeof(base)) && CG_AdsSightSameMesh(wpn, base)) {
        CoopWeaponKey(base, key, sizeof(key));
        Com_sprintf(out, outSize, "coopr_%s_%s", key, sfx);
        if (cgi.Anim_NumForName(pTiki, out) != -1) {
            return qtrue;
        }
    }
    Com_sprintf(out, outSize, "coopr_%s_%s", key, sfx);   // the name a caller logs; not in the tiki
    return qfalse;
}

// HZM coop [heavy lane 2026-10-13, shotgun pump] the aimed per-shot cycle of ONE gun: `coopr_<weapon key>_<suffix>_ads`
// (suffix "cycle" / "cyclelast"). Found by the exact weapon name, or by its "(Finish)"-stripped base when the held gun
// is the same mesh as that base gun (a different gun whose name merely ends in "(...)" does not borrow the row).
static qboolean s_coopCycleWpn  = qfalse; // the running cycle came from a per-weapon row
static qboolean s_coopCycleLast = qfalse; // ... and it followed the last round

static int CoopPerWeaponCycleRow(dtiki_t *pTiki, const char *suffix)
{
    char        anim[MAX_QPATH], ads[MAX_QPATH], base[64], key[64], exact[MAX_QPATH];
    const char *wpn;
    int         iAds;

    if (!pTiki || !cg.snap || cg.snap->ps.activeItems[1] < 0) {
        return -1;
    }
    anim[0] = 0;
    CoopPerWeaponReloadAnim(pTiki, suffix, anim, sizeof(anim));
    if (!anim[0]) {
        return -1;
    }
    Com_sprintf(ads, sizeof(ads), "%s_ads", anim);
    iAds = cgi.Anim_NumForName(pTiki, ads);
    if (iAds == -1) {
        return -1;
    }
    wpn = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
    CoopWeaponKey(wpn, key, sizeof(key));
    Com_sprintf(exact, sizeof(exact), "coopr_%s_%s", key, suffix);
    if (cgi.Anim_NumForName(pTiki, exact) == -1 && CoopStripSkinSuffix(wpn, base, sizeof(base))
        && !CG_AdsSightSameMesh(wpn, base)) {
        return -1;
    }
    return iAds;
}

void CG_ViewModelAnimation(refEntity_t *pModel)
{
    int         i;
    int         iAnimFlags;
    float       fCrossblendTime, fCrossblendFrac, fCrossblendAmount;
    float       fAnimLength;
    int         iAnimPrefixIndex;
    const char *pszAnimSuffix;
    char        szAnimName[MAX_QPATH];
    dtiki_t    *pTiki;
    qboolean    bAnimChanged;
    qboolean    bWeaponChanged;

    fCrossblendFrac = 0.0;
    bAnimChanged    = qfalse;
    bWeaponChanged  = qfalse; // Added in OPM
    pTiki           = pModel->tiki;

    if (cgi.anim->g_iLastEquippedWeaponStat == cg.snap->ps.stats[STAT_EQUIPPED_WEAPON]
        && !strcmp(cgi.anim->g_szLastActiveItem, CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]))) {
        iAnimPrefixIndex = cgi.anim->g_iLastAnimPrefixIndex;
    } else {
        iAnimPrefixIndex                    = CG_GetVMAnimPrefixIndex();
        cgi.anim->g_iLastEquippedWeaponStat = cg.snap->ps.stats[STAT_EQUIPPED_WEAPON];
        Q_strncpyz(cgi.anim->g_szLastActiveItem, CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]), sizeof(cgi.anim->g_szLastActiveItem));
        cgi.anim->g_iLastAnimPrefixIndex = iAnimPrefixIndex;

        bAnimChanged   = qtrue;
        bWeaponChanged = qtrue;
    }

    if (cgi.anim->g_iLastVMAnim == -1) {
        Com_sprintf(szAnimName, sizeof(szAnimName), "%s_idle", AnimPrefixList[iAnimPrefixIndex]);
        cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index = cgi.Anim_NumForName(pTiki, szAnimName);

        if (cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index == -1) {
            cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index = cgi.Anim_NumForName(pTiki, "idle");
            cgi.DPrintf("Warning: Couldn't find view model animation %s\n", szAnimName);
        }

        cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].time   = 0.0;
        cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].weight = 1.0;
        cgi.anim->g_iLastVMAnim                                        = 0;
        s_coopSlotAim[cgi.anim->g_iCurrentVMAnimSlot]                  = 1; // idle
    }

    // HZM coop [heavy lane 2026-10-13] LONG RELOAD ROWS (apply_reloadfinish.py): the torso leaves its reload state
    // (FG 42: 2.33 s) and the server sends idle / charge while the weapon's own `reload` row still holds
    // WEAPON_RELOADING (3.0 s). A hands row that opted in (`coopr_*`, `fg42_reload*`) and has time left is played
    // to its end before that idle / charge is taken; any other change replaces it at once. Display only.
    qboolean bCoopHoldReload = qfalse;
    {
        static cvar_t *pFinish = NULL;
        if (!pFinish) {
            pFinish = cgi.Cvar_Get("coop_vmReloadFinish", "1", 0);
        }
        if (pFinish->integer && !bWeaponChanged && cg.snap->ps.iViewModelAnimChanged != cgi.anim->g_iLastVMAnimChanged
            && cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD
            && (cg.snap->ps.iViewModelAnim == VM_ANIM_IDLE || cg.snap->ps.iViewModelAnim == VM_ANIM_CHARGE)) {
            int iSlot = cgi.anim->g_iCurrentVMAnimSlot;
            int iRow  = cgi.anim->g_VMFrameInfo[iSlot].index;
            if (iRow >= 0 && cgi.anim->g_VMFrameInfo[iSlot].weight > 0.0f) {
                const char *pszRow = cgi.Anim_NameForNum(pTiki, iRow);
                float       fLeft  = cgi.Anim_Time(pTiki, iRow) - cgi.anim->g_VMFrameInfo[iSlot].time;
                if (pszRow && (!Q_stricmpn(pszRow, "coopr_", 6) || !Q_stricmpn(pszRow, "fg42_reload", 11))
                    && fLeft > 0.05f && fLeft < 1.5f) {
                    bCoopHoldReload = qtrue;
                }
            }
        }
    }
    if (!bCoopHoldReload && cg.snap->ps.iViewModelAnimChanged != cgi.anim->g_iLastVMAnimChanged) {
        s_coopReloadBreak = (cg.snap->ps.iViewModelAnim == VM_ANIM_RELOAD_END
                             && ((cg.snap->ps.iViewModelAnimChanged - cgi.anim->g_iLastVMAnimChanged) & 3) == 2
                             && (cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD || cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD_SINGLE))
                                ? qtrue
                                : qfalse;
        bAnimChanged                   = qtrue;
        s_iCoopPrevVMAnim              = cgi.anim->g_iLastVMAnim; // what we are blending FROM
        cgi.anim->g_iLastVMAnim        = cg.snap->ps.iViewModelAnim;
        cgi.anim->g_iLastVMAnimChanged = cg.snap->ps.iViewModelAnimChanged;
    }
    // [scopehold 2026-11-01] SCOPED IN WHILE a hip bolt / reload clip plays (it started at the hip, or the scope was dropped and taken again): pick the row again
    // now, as if the clip had just started, so the scoped hold below takes it - otherwise the scope came up on the hip reload and the picture fell back to the
    // hip view until the reload ended (run b4 new_fire, gate 0 for the whole raise)
    {   // edge only: the frame the scoped aim begins (never every frame - a gun with no idle row would restart its clip each frame)
        static qboolean s_prevScopedAim = qfalse;
        const qboolean  bScopedAim      = (CG_HzmScopeRaiseOwns() && CG_AimingDownSights()) ? qtrue : qfalse;
        if (bScopedAim && !s_prevScopedAim && !bAnimChanged && !bWeaponChanged && s_coopAdsSlot < 0 && cg.snap->ps.stats[STAT_HEALTH] > 0
            && (cgi.anim->g_iLastVMAnim == VM_ANIM_RECHAMBER || cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD
                || cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD_SINGLE || cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD_END)
            && cgi.Cvar_Get("coop_scopeHoldCycle", "1", CVAR_ARCHIVE)->integer) {
            bAnimChanged      = qtrue;
            s_iCoopPrevVMAnim = cgi.anim->g_iLastVMAnim;
            s_coopScopeRepick = qtrue;   // the held pose only: no authored row restarted from its first frame, no bolt jolts for a cycle already under way
        }
        s_prevScopedAim = bScopedAim;
    }

    // HZM coop [aimed per-shot cycle 2026-10-12] user: "That hi standard needs a first person ads cock animation
    // between shots too". The aimed pistol fire plays the static aim pose (`charge`); a gun that is cycled by hand
    // after every shot (silenced Hi-Standard, fire delay 1.0 s) then never showed it. When the clip ammo drops
    // while aiming, the aim pose is up and rounds are left, play `<prefix>_cycle_ads` if fps_anims has that row
    // (no row = nothing happens). Client-only id, started and ended here; any real change from the server above
    // simply replaces it (the next shot, a reload, a weapon switch).
    {
        static cvar_t *pCycle       = NULL;
        static int     s_cycClip    = -1;
        static int     s_cycItem    = -1;
        static int     s_cycEnd     = 0;
        int            iClip        = cg.snap->ps.stats[STAT_CLIPAMMO];
        int            iItem        = cg.snap->ps.activeItems[1];
        if (!pCycle) {
            pCycle = cgi.Cvar_Get("coop_vmAimedCycle", "1", 0);
        }
        if (cgi.anim->g_iLastVMAnim != COOP_VM_ANIM_CYCLE) {
            s_cycEnd = 0;
        }
        if (iItem == s_cycItem && s_cycClip > 0 && iClip >= 0 && iClip < s_cycClip && pCycle->integer
            && cgi.anim->g_iLastVMAnim == VM_ANIM_CHARGE && CG_AimingDownSights()) {
            char szCyc[MAX_QPATH];
            int  iCyc;
            // [heavy lane, shotgun pump] the gun's own row first (and its last-round row); the prefix row as before
            iCyc            = CoopPerWeaponCycleRow(pTiki, iClip > 0 ? "cycle" : "cyclelast");
            s_coopCycleWpn  = (iCyc != -1) ? qtrue : qfalse;
            s_coopCycleLast = (iCyc != -1 && iClip == 0) ? qtrue : qfalse;
            if (iCyc == -1 && iClip > 0) {
                Com_sprintf(szCyc, sizeof(szCyc), "%s_cycle_ads", AnimPrefixList[iAnimPrefixIndex]);
                iCyc = cgi.Anim_NumForName(pTiki, szCyc);
            }
            if (iCyc != -1) {
                bAnimChanged            = qtrue;
                s_iCoopPrevVMAnim       = cgi.anim->g_iLastVMAnim;
                cgi.anim->g_iLastVMAnim = COOP_VM_ANIM_CYCLE;
                s_cycEnd                = cg.time + (int)(cgi.Anim_Time(pTiki, iCyc) * 1000.0f) - 50;
            }
        } else if (s_cycEnd && cg.time >= s_cycEnd && cgi.anim->g_iLastVMAnim == COOP_VM_ANIM_CYCLE) {
            bAnimChanged            = qtrue; // back to the aim pose
            s_iCoopPrevVMAnim       = cgi.anim->g_iLastVMAnim;
            cgi.anim->g_iLastVMAnim = VM_ANIM_CHARGE;
            s_cycEnd                = 0;
        }
        s_cycClip = iClip;
        s_cycItem = iItem;
    }

    /*
    HZM coop [user 2026-08-21] IDLE WEAPON HANDLING - "occassional animations play in relationship to
    the way each gun reloads. Adjusting the slide or bolt on a weapon, things like that."

    Deliberately NOT procedural. Every weapon already ships a `rechamber` animation - the bolt/slide
    gesture, authored for that specific gun by the people who made it - so the right move is to PLAY
    it occasionally rather than fake bone motion. A Kar98 works its bolt, a pistol works its slide,
    and each looks correct because it is that weapon's own art.

    The viewmodel is client-only, so cgame can choose a clip without the server's involvement. The
    hard rule is that a REAL animation change must always win: this only injects when bAnimChanged is
    already false, i.e. the server said nothing this frame. The moment the server fires, reloads or
    switches weapons, its change lands normally on the block above and the flourish is simply
    abandoned mid-gesture - which is correct, because whatever the player just did matters more.

    Gated hard on being genuinely idle and calm: CoopWFeelStress() is the project's single stress
    scalar (suppression, hurt, winded, speed), and nobody inspects their bolt while being shot at.
    Interval is long and re-rolled every time so it never becomes a visible loop.

    If a weapon has no `rechamber` row, the existing -1 fallback substitutes "idle" and this is a
    harmless no-op for that gun - no detection needed.
    */
    if (!bAnimChanged && cg.snap && cg.snap->ps.stats[STAT_HEALTH] > 0) {
        static cvar_t *pBolt     = NULL;
        static int     s_iBoltAt = 0;      // when the next flourish may start
        static int     s_iBoltEnd = 0;     // when the current one reverts
        static unsigned s_boltSeed = 1664525u;
        static int     s_iBoltLast = 0;
        static int     s_iBoltPick  = VM_ANIM_RECHAMBER;   // which gesture the current run chose

        // [user 2026-08-21] "We need to get rid of the bolt idle animations they are funky. Undo
        // those. Just keep the inspect anim." DEFAULTED OFF.
        //
        // Injecting an authored animation client-side was always going to sit awkwardly: the clip
        // was authored as part of a reload or a draw, with its own entry and exit poses, and playing
        // it standalone from idle means blending into and out of the middle of a gesture. The
        // PROCEDURAL inspect has no such problem - it moves the weapon from wherever it actually is.
        //
        // Kept behind the cvar rather than deleted: the plumbing (client-only anim id, the server-
        // change-always-wins rule, the calm/idle gating) is sound and was not the thing that felt
        // wrong. coop_idleBolt 1 brings it back if it is ever worth revisiting with better clips.
        // [user 2026-08-22] CLEAR THE FOSSIL. "I do remember asking to remove the bolting anim. I
        // really just want the gun side view because it works." Defaulting it off did NOT remove it:
        // CVAR_ARCHIVE means the value lives in the player's saved config, Cvar_Get on an existing
        // cvar keeps that value and only updates the reset string, and coop_defaults.cfg execs
        // BEFORE the saved config so it cannot override one either. The user's omconfig.cfg still
        // carried `seta coop_idleBolt "1"` from the day it was being tested, so the 08-21 removal
        // never reached the machine that asked for it - and their log proves it kept firing (20x
        // garand_idlelower, 18x thompson_idlelower, 13x thompson_rechamber "Couldn't find view model
        // animation"). That is TRAPS T7 / bug-1990: a value in a saved config is a fossil, not a
        // decision, and a removal has to actively clear it.
        //
        // So clear it ONCE per session, here, at the only place that knows the feature is retired.
        // pBolt is a static, so this runs exactly once and never again - which deliberately leaves
        // `coop_idleBolt 1` working at the console for the rest of that session if the gesture is
        // ever revisited with clips that exist. It also stops the value being written back as 1.
        //
        // NOT REMOVED, and not the same thing as the INSPECT: coop_idleInspect (cg_view.c) is the
        // procedural gun side-view the user explicitly wants kept, and is untouched by this.
        if (!pBolt) {
            pBolt = cgi.Cvar_Get("coop_idleBolt", "0", CVAR_ARCHIVE);
            if (pBolt->integer) {
                cgi.Cvar_Set("coop_idleBolt", "0");
            }
        }

        /* re-seed after any gap (third person, death, cutscene) so a stale timer cannot fire the
           instant the player returns to a live first-person view */
        if (s_iBoltLast == 0 || (cg.time - s_iBoltLast) > 500) {
            s_iBoltAt  = cg.time + 12000;
            s_iBoltEnd = 0;
        }
        s_iBoltLast = cg.time;

        if (pBolt->integer > 0) {
            float    fSpeed;
            qboolean bCalm;

            fSpeed = (float)sqrt(cg.predicted_player_state.velocity[0] * cg.predicted_player_state.velocity[0]
                                 + cg.predicted_player_state.velocity[1] * cg.predicted_player_state.velocity[1]);
            bCalm  = (CoopWFeelStress() < 0.22f && fSpeed < 20.0f
                      && !CG_AimingDownSights() && !cg.snap->ps.stats[STAT_INZOOM]
                      && cg.snap->ps.iViewModelAnim == VM_ANIM_IDLE) ? qtrue : qfalse;

            if (s_iBoltEnd != 0) {
                /* a flourish is running - end it on its own clock, or the moment calm breaks */
                if (cg.time >= s_iBoltEnd || !bCalm) {
                    s_iBoltEnd                     = 0;
                    s_boltSeed                     = s_boltSeed * 1664525u + 1013904223u;
                    s_iBoltAt                      = cg.time + 22000 + (int)(s_boltSeed % 26000u);
                    bAnimChanged                   = qtrue;
                    s_iCoopPrevVMAnim              = cgi.anim->g_iLastVMAnim;
                    cgi.anim->g_iLastVMAnim        = VM_ANIM_IDLE;
                } else {
                    cgi.anim->g_iLastVMAnim = s_iBoltPick;   // hold whichever gesture we started
                }
            } else if (bCalm && s_iBoltAt != 0 && cg.time >= s_iBoltAt) {
                // Two gestures, chosen at random. `rechamber` is the bolt/slide work and exists on
                // ELEVEN bolt-action rifles only; every SMG, pistol, MG and the shotgun has none, so
                // for those it silently degrades to idle via the -1 fallback and nothing happens.
                // `idlelower` is retail cut content (viewmodel/lower_rifle_stand.skc, authored and
                // never wired) and is now defined for EVERY weapon, so it is the one that gives the
                // Thompson and the pistols an idle at all. Picking between them means bolt guns get
                // both and everything else effectively gets the lower - at the cost of the occasional
                // no-op cycle on a gun with no rechamber, which is invisible.
                s_boltSeed = s_boltSeed * 1664525u + 1013904223u;
                s_iCoopPrevVMAnim              = cgi.anim->g_iLastVMAnim;
                cgi.anim->g_iLastVMAnim        = ((s_boltSeed >> 9) & 1u)
                                                     ? VM_ANIM_RECHAMBER : COOP_VM_ANIM_IDLELOWER;
                s_iBoltPick                    = cgi.anim->g_iLastVMAnim;
                s_iBoltEnd                     = cg.time
                                                 + ((cgi.anim->g_iLastVMAnim == COOP_VM_ANIM_IDLELOWER)
                                                        ? 1500 : 1100);
                bAnimChanged                   = qtrue;
            }
        }
    }

    if (bAnimChanged) {
        switch (cgi.anim->g_iLastVMAnim) {
        case VM_ANIM_CHARGE:
            pszAnimSuffix = "charge";
            break;
        case VM_ANIM_FIRE:
            pszAnimSuffix = "fire";
            break;
        case VM_ANIM_FIRE_SECONDARY:
            pszAnimSuffix = "fire_secondary";
            break;
        case VM_ANIM_RECHAMBER:
            pszAnimSuffix = "rechamber";
            break;
        case COOP_VM_ANIM_CYCLE:
            pszAnimSuffix = s_coopCycleLast ? "cyclelast" : "cycle";
            break;
        case COOP_VM_ANIM_IDLELOWER:
            // HZM coop [user 2026-08-21] the lower/raise idle gesture. CLIENT-ONLY: this value is
            // never networked - the server has no idea it exists - it is only ever written locally
            // by the idle-flourish block below. It reuses id 15, the last value the 4-bit
            // iNetViewModelAnim field could ever carry, so it cannot collide with a real server anim.
            pszAnimSuffix = "idlelower";
            break;
        case VM_ANIM_RELOAD:
            pszAnimSuffix = "reload";
            break;
        case VM_ANIM_RELOAD_SINGLE:
            pszAnimSuffix = "reload_single";
            break;
        case VM_ANIM_RELOAD_END:
            pszAnimSuffix = "reload_end";
            break;
        case VM_ANIM_PULLOUT:
            pszAnimSuffix = "pullout";
            break;
        case VM_ANIM_PUTAWAY:
            pszAnimSuffix = "putaway";
            break;
        case VM_ANIM_LADDERSTEP:
            pszAnimSuffix = "ladderstep";
            break;
        case VM_ANIM_IDLE_0:
            pszAnimSuffix = "idle0";
            break;
        case VM_ANIM_IDLE_1:
            pszAnimSuffix = "idle1";
            break;
        case VM_ANIM_IDLE_2:
            pszAnimSuffix = "idle2";
            break;
        case VM_ANIM_DISABLED:
            pszAnimSuffix = "disabled";
            break;
        default:
        case VM_ANIM_IDLE:
            pszAnimSuffix = "idle";
            break;
        }

        Com_sprintf(szAnimName, sizeof(szAnimName), "%s_%s", AnimPrefixList[iAnimPrefixIndex], pszAnimSuffix);
        // HZM coop [reload audit phase B] per-weapon reload clip (apply_reloadclips.py): coopr_<weapon key>_<suffix>
        // wins when the hands tiki has it - lets one gun of a shared prefix get the reload that fits ITS feed.
        // [rifle lane 2026-10-12, same rule as the pistol lane's ads-next] also the aim pose (`charge`): the iron-sight
        // G43 ("G 43 Irons") shares the g43 prefix but aims over its own sights - coopr_g_43_irons_charge.
        // [pistol lane 2026-10-12] also the aim pose (`charge`: the Luger sits differently in the hand than the Colt
        // whose rows it borrows) and the client-only per-shot cycle (Welrod).
        if (cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD || cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD_SINGLE
            || cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD_END || cgi.anim->g_iLastVMAnim == VM_ANIM_CHARGE
            || (cgi.anim->g_iLastVMAnim == COOP_VM_ANIM_CYCLE && s_coopCycleWpn)) {
            CoopPerWeaponReloadAnim(pTiki, pszAnimSuffix, szAnimName, sizeof(szAnimName));
        } else {
            // HZM coop [ads smg lane 2026-10-13] per-weapon HOLD: the same coopr_<weapon key>_<suffix> rule for every
            // other view animation (idle, idle0-2, charge, fire, ...), so one gun of a shared prefix can be HELD the
            // way its own mesh asks (user: the MP18 - prefix mp40, whose hands hold a magazine housing under the gun -
            // is held by its side magazine like the Sten). No row = the prefix row, silently; looked up only when the
            // animation changes. coop_vmPerWeaponRows 0 = off.
            static cvar_t *pPerWeapon = NULL;
            if (!pPerWeapon) {
                pPerWeapon = cgi.Cvar_Get("coop_vmPerWeaponRows", "1", 0);
            }
            if (pPerWeapon->integer) {
                CoopPerWeaponReloadAnim(pTiki, pszAnimSuffix, szAnimName, sizeof(szAnimName));
            }
        }
        // HZM coop [dbshotgun 2026-10-12 b] the HANDS follow the held gun's empty-clip swap (cg_modelanim.c:
        // `reload_single` -> `reload_single_first`): a per-weapon row `coopr_<weapon>_reload_single` that starts on an
        // EMPTY clip plays `coopr_<weapon>_reload_single_l` when the hands tiki has it - the double barrel's first
        // shell goes into the LEFT chamber, so the loading hand has a clip for each chamber. Only coopr_ rows are
        // looked at and no other gun has a `_l` row: nothing else changes. The aimed `_ads` suffix below is
        // appended to whichever name this leaves. (`_l`, not `_first`: a tiki alias holds 47 characters and
        // `coopr_shotgun_double_barrel_reload_single_first_ads` is 51 - it was never found and the hip clip played.)
        if (cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD_SINGLE && cg.snap && cg.snap->ps.stats[STAT_CLIPAMMO] == 0
            && !Q_strncmp(szAnimName, "coopr_", 6)) {
            char szFirst[MAX_QPATH];
            Com_sprintf(szFirst, sizeof(szFirst), "%s_l", szAnimName);
            if (cgi.Anim_NumForName(pTiki, szFirst) != -1) {
                Q_strncpyz(szAnimName, szFirst, sizeof(szAnimName));
            }
        }
        // [scopehold 2026-11-01] a rifle the modern scope owns never plays `charge` (the server's ADS row): its scoped aim pose is the IDLE row + the rig.
        // `charge` animates hand bones `idle` does not, and the skeleton gives a bone the full pose of any clip with weight on it - so on every scope
        // raise the hands snapped to the charge pose the frame it started and back the frame its crossblend weight ran out (0.008 -> 0.006, run b17):
        // with v1.10.50's later `idle` that second snap landed at the eye - the rifle hopped ~0.45 u and the lens 0.1-0.16 of the screen.
        // coop_scopeChargeIdle 0 = the server's row as before.
        if (cgi.anim->g_iLastVMAnim == VM_ANIM_CHARGE && !bWeaponChanged && CG_HzmScopeOwnsAds()
            && cgi.Cvar_Get("coop_scopeChargeIdle", "1", 0)->integer) {
            char szIdle[MAX_QPATH];
            Com_sprintf(szIdle, sizeof(szIdle), "%s_idle", AnimPrefixList[iAnimPrefixIndex]);
            CoopPerWeaponReloadAnim(pTiki, "idle", szIdle, sizeof(szIdle));
            if (cgi.Anim_NumForName(pTiki, szIdle) != -1) {
                Q_strncpyz(szAnimName, szIdle, sizeof(szAnimName));
            }
        }
        // HZM coop [revolver reload 2026-10-12] EMPTY GUN: a reload that STARTS on an empty magazine / cylinder plays
        // `<row>_empty` when fps_anims defines it (user: "reloading could be as easy as dumping the entire rounds out
        // if they are all spent") - the row carries what only an empty gun shows, e.g. the cases falling as a
        // top-break opens. No row = the normal reload row, silently. The `_ads` step below then looks for
        // `<row>_empty_ads`. Client-only; the clip ammo is the snapshot's, so every client that predicts it agrees.
        if (cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD && cg.snap && cg.snap->ps.stats[STAT_MAXCLIPAMMO] > 0) {
            s_coopReloadFromEmpty = (cg.snap->ps.stats[STAT_CLIPAMMO] == 0) ? qtrue : qfalse;
        }
        // HZM coop [heavy lane, shotgun] a reload that started with rounds in the gun ends WITHOUT the pump:
        // `<row>_loaded` for the end row when fps_anims has it (the `_ads` step below then finds `<row>_loaded_ads`)
        if (cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD_END && !s_coopReloadFromEmpty) {
            char szLoaded[MAX_QPATH];
            Com_sprintf(szLoaded, sizeof(szLoaded), "%s_%s", szAnimName, s_coopReloadBreak ? "break" : "loaded");
            if (cgi.Cvar_Get("coop_vmEmptyReload", "1", 0)->integer && cgi.Anim_NumForName(pTiki, szLoaded) == -1
                && s_coopReloadBreak) {
                Com_sprintf(szLoaded, sizeof(szLoaded), "%s_loaded", szAnimName); // no break row: the normal end
            }
            if (cgi.Cvar_Get("coop_vmEmptyReload", "1", 0)->integer && cgi.Anim_NumForName(pTiki, szLoaded) != -1) {
                Q_strncpyz(szAnimName, szLoaded, sizeof(szAnimName));
            }
        }
        if (cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD && cg.snap && cg.snap->ps.stats[STAT_MAXCLIPAMMO] > 0
            && cg.snap->ps.stats[STAT_CLIPAMMO] == 0) {
            static cvar_t *pEmptyRows = NULL;
            char           szEmpty[MAX_QPATH];
            if (!pEmptyRows) {
                pEmptyRows = cgi.Cvar_Get("coop_vmEmptyReload", "1", 0);
            }
            Com_sprintf(szEmpty, sizeof(szEmpty), "%s_empty", szAnimName);
            if (pEmptyRows->integer && cgi.Anim_NumForName(pTiki, szEmpty) != -1) {
                Q_strncpyz(szAnimName, szEmpty, sizeof(szAnimName));
            }
        }
        // HZM coop [stress reload 2026-10-25] THE HANDS OF A STRESSED / FUMBLED RELOAD: `cv_<key>_reload[_empty]_s` (stress)
        // or `_m` (mishap) in place of the calm `coopr_<key>_reload[_empty]` when the hands tiki has it (the `_ads` step below
        // then looks for `..._s_ads`). Same choreography, other timing, so a gun whose rows are not baked yet keeps the
        // calm clip. (`cv_`, not `coopr_`: a tiki alias holds 47 characters and the long skin keys need the three.)
        if (cgi.anim->g_iLastVMAnim == VM_ANIM_RELOAD) {
            CoopLatchReloadVar();
            if (s_coopRelVar) {
                char szVar[MAX_QPATH];
                if (!Q_strncmp(szAnimName, "coopr_", 6)) {
                    Com_sprintf(szVar, sizeof(szVar), "cv_%s_%s", szAnimName + 6, s_coopRelVar == 2 ? "m" : "s");
                } else {
                    Com_sprintf(szVar, sizeof(szVar), "%s_%s", szAnimName, s_coopRelVar == 2 ? "m" : "s"); /* a prefix row: kar98_reload_s */
                }
                if (cgi.Anim_NumForName(pTiki, szVar) != -1) {
                    Q_strncpyz(szAnimName, szVar, sizeof(szAnimName));
                } else if (cgi.Cvar_Get("coop_vmTrace", "0", 0)->integer) {
                    cgi.Printf("^~^~^ RELVAR no hands row %s\n", szVar);
                }
            }
        }
        // HZM coop [adsanim 2026-10-04 / adsbolt] AIMED BOLT: a reload or bolt that starts while aiming plays the
        // gun's dedicated `<prefix>_<suffix>_ads` clip when fps_anims defines one (hand-keyed to start and end in
        // the `charge` aim pose with the cheek near the stock), and the slot is flagged as an aim pose below so the
        // ADS framing never fades out to the hip and back. No row = today's hip clip, silently. Client-only; same
        // frame count and frame time as the hip clip, so the server's timing is unchanged.
        s_coopAdsClip = qfalse;
        s_coopAdsScopedReload = qfalse;
        {
            static cvar_t *pAdsAnims = NULL;
            int            a         = cgi.anim->g_iLastVMAnim;
            if (!pAdsAnims) {
                pAdsAnims = cgi.Cvar_Get("coop_vmAdsAnims", "1", 0);
            }
            if (pAdsAnims->integer && !bWeaponChanged && CG_AimingDownSights()
                && (a == VM_ANIM_RELOAD || a == VM_ANIM_RELOAD_SINGLE || a == VM_ANIM_RELOAD_END
                    || a == VM_ANIM_RECHAMBER || a == COOP_VM_ANIM_CYCLE)) {
                char     szAds[MAX_QPATH];
                qboolean bPerWpnScoped = qfalse;
                Com_sprintf(szAds, sizeof(szAds), "%s_ads", szAnimName);
                // [scopes1025] a scoped bolt: the gun's OWN row `coopr_<weapon key>_rechamber_ads` (exists = a clip was baked for exactly this gun; no row = the hip bolt, silently)
                // The same for the scoped RELOAD: `coopr_<key>_reload_ads` / `_reload_single_ads` / `_reload_end_ads` - exists = played, and the rig treats it as a hold class (below); none = today's reload
                {
                    const char *pszSfx = (a == VM_ANIM_RECHAMBER)      ? "rechamber"
                                         : (a == VM_ANIM_RELOAD)        ? "reload"
                                         : (a == VM_ANIM_RELOAD_SINGLE) ? "reload_single"
                                         : (a == VM_ANIM_RELOAD_END)    ? "reload_end"
                                                                        : NULL;
                    if (pszSfx && cg.snap && cg.snap->ps.activeItems[1] >= 0 && CG_HzmScopeRaiseOwns()
                        && cgi.Cvar_Get("coop_scopeBoltAds", "1", CVAR_ARCHIVE)->integer) {
                        char szSfxAds[64], szPer[MAX_QPATH];
                        Com_sprintf(szSfxAds, sizeof(szSfxAds), "%s_ads", pszSfx);
                        CoopScopedRowName(pTiki, szSfxAds, szPer, sizeof(szPer));     // [discguns] exact key, then the same-mesh base
                        // [scopehold 2026-11-01] the Springfield's baked scoped RELOAD rows hold the scope off to the left, far too close, with the fingers
                        // sweeping across it, and end with the rifle flipped upright for ~3 frames (runs b4 / b13): by default a scoped reload takes the held
                        // aim pose instead (coop_scopeAuthoredRows 1 = the baked reload rows again). Its baked BOLT row is clean now that the lens follows the
                        // rifle and the gun rides the still hand (run b14: reticle centred through the cycle) - played (coop_scopeAuthoredBolt 0 = held pose).
                        if (cgi.Anim_NumForName(pTiki, szPer) != -1
                            && !s_coopScopeRepick
                            && (cgi.Cvar_Get("coop_scopeAuthoredRows", "0", 0)->integer
                                || (a == VM_ANIM_RECHAMBER && cgi.Cvar_Get("coop_scopeAuthoredBolt", "1", 0)->integer))) {
                            Q_strncpyz(szAds, szPer, sizeof(szAds));
                            bPerWpnScoped = qtrue;
                        }
                    }
                }
                if (CG_CoopBrace() > 0.5f) { // HZM coop [adsbrace] braced: the brace carries the weight
                    char szAdsB[MAX_QPATH];
                    Com_sprintf(szAdsB, sizeof(szAdsB), "%s_adsb", szAnimName);
                    if (cgi.Anim_NumForName(pTiki, szAdsB) != -1) {
                        Q_strncpyz(szAds, szAdsB, sizeof(szAds));
                    }
                }
                if (cgi.Anim_NumForName(pTiki, szAds) != -1
                    && (bPerWpnScoped || CoopAdsClipFitsHeldGun(AnimPrefixList[iAnimPrefixIndex]))) {
                    Q_strncpyz(s_szCoopHipAnim, szAnimName, sizeof(s_szCoopHipAnim));
                    Q_strncpyz(szAnimName, szAds, sizeof(szAnimName));
                    s_coopAdsClip = qtrue;
                    s_coopAdsBolt = (a == VM_ANIM_RECHAMBER) ? qtrue : qfalse;
                    s_coopAdsScopedReload = (bPerWpnScoped && a != VM_ANIM_RECHAMBER && !Q_stricmpn(szAds, "coopr_", 6)) ? qtrue : qfalse;
                }
            }
        }
        // [scopes1025] A SCOPED rifle fired in ADS: the vanilla `fire` row (a hip pose) used to play for ~0.25 s, the aim slot lost its weight, the view snapped to the hip pose (scope off the eye,
        // surround un-blurred) until the bolt row brought it back. Now the shot stays in the ADS hold class: the gun's own `coopr_<key>_fire_ads` row when the hands tiki has it, otherwise the aim
        // pose (`charge`) is simply held - bit-identical, so the sight stays solved at full weight, the lens stays live, and the feel layer's recoil kick plays on top.
        // coop_scopeFireHold 0 = the old fire row.
        if ((cgi.anim->g_iLastVMAnim == VM_ANIM_FIRE || cgi.anim->g_iLastVMAnim == VM_ANIM_FIRE_SECONDARY) && !bWeaponChanged && !s_coopAdsClip
            && cg.snap && cg.snap->ps.activeItems[1] >= 0 && CG_HzmScopeRaiseOwns() && CG_AimingDownSights()
            && cgi.Cvar_Get("coop_scopeFireHold", "1", CVAR_ARCHIVE)->integer) {
            char szTry[MAX_QPATH];
            if (!CoopScopedRowName(pTiki, "fire_ads", szTry, sizeof(szTry))) {     // [discguns] exact key, then the same-mesh base
                // the scoped ADS pose is the server's IDLE clip + the rig correction (not `charge`, which is a different pose: the lens jumped 0.15 of the screen the first frame)
                Com_sprintf(szTry, sizeof(szTry), "%s_idle", AnimPrefixList[iAnimPrefixIndex]);
                CoopPerWeaponReloadAnim(pTiki, "idle", szTry, sizeof(szTry));
            }
            if (cgi.Anim_NumForName(pTiki, szTry) != -1) {
                Q_strncpyz(s_szCoopHipAnim, szAnimName, sizeof(s_szCoopHipAnim));
                Q_strncpyz(szAnimName, szTry, sizeof(szAnimName));
                s_coopAdsClip = qtrue;
                s_coopAdsBolt = qfalse;
            }
        }
        // [scopehold 2026-11-01] user: "make sure all scoped ads bolt cocks and reloads occur with the player still looking down the scope". A SCOPED rifle up at
        // the eye played the HIP bolt / reload clip (no scoped gun has a scoped row: the baked ones swung the rifle out of the eye), the aim slot lost its weight,
        // the lens left the magnified-main mode (cg_hzmscope.c: gate < 0.5) and the view fell back to the hip picture with the rifle at the hip. Now the bolt
        // (rechamber, the aimed cycle) and every reload row with no scoped row of its own HOLD the scoped aim pose, as the shot already does: the aim slot keeps
        // its weight, the rig stays solved, the main view stays the magnified picture. The server's timing and the gun's own bolt / reload sounds (weapon tik)
        // are untouched; scoping out mid-reload hands over to the hip clip at the same clip time (the ADS-release swap below). coop_scopeHoldCycle 0 = as before.
        s_coopScopeHold = qfalse;
        {
            const int a = cgi.anim->g_iLastVMAnim;
            if ((a == VM_ANIM_RECHAMBER || a == COOP_VM_ANIM_CYCLE || a == VM_ANIM_RELOAD || a == VM_ANIM_RELOAD_SINGLE || a == VM_ANIM_RELOAD_END)
                && !bWeaponChanged && !s_coopAdsClip && cg.snap && cg.snap->ps.activeItems[1] >= 0 && CG_HzmScopeRaiseOwns() && CG_AimingDownSights()
                && cgi.Cvar_Get("coop_scopeHoldCycle", "1", CVAR_ARCHIVE)->integer) {
                char szTry[MAX_QPATH];
                // the scoped ADS pose is the server's IDLE clip + the rig correction (see the shot above: `charge` is another pose)
                Com_sprintf(szTry, sizeof(szTry), "%s_idle", AnimPrefixList[iAnimPrefixIndex]);
                CoopPerWeaponReloadAnim(pTiki, "idle", szTry, sizeof(szTry));
                if (cgi.Anim_NumForName(pTiki, szTry) != -1) {
                    Q_strncpyz(s_szCoopHipAnim, szAnimName, sizeof(s_szCoopHipAnim));
                    Q_strncpyz(szAnimName, szTry, sizeof(szAnimName));
                    s_coopAdsClip = qtrue;
                    s_coopAdsBolt = qfalse;
                    s_coopScopeHold = qtrue;
                }
            }
        }
        // [scopehold 2026-11-01] user: "there should be slight jolts by the bolt being pulled when in ads" / "realistic weight movement": a bolt cycle at
        // the eye schedules its jolts (cg_view.c CG_ScopeBoltJolt), timed on the gun's own HIP bolt row (the server's timing)
        if (cgi.anim->g_iLastVMAnim == VM_ANIM_RECHAMBER && !bWeaponChanged && !s_coopScopeRepick && cg.snap && CG_HzmScopeRaiseOwns() && CG_AimingDownSights()) {
            const int iHip = cgi.Anim_NumForName(pTiki, s_coopAdsClip ? s_szCoopHipAnim : szAnimName);
            CG_ScopeBoltStart(iHip != -1 ? cgi.Anim_Time(pTiki, iHip) : 1.0f);
        }
        s_coopScopeRepick = qfalse;
        {   // HZM coop [heavy lane 2026-10-13] harness trace of the row that starts now (apply_vmtrace.py)
            static cvar_t *pTrace = NULL;
            if (!pTrace) {
                pTrace = cgi.Cvar_Get("coop_vmTrace", "0", 0);
            }
            if (pTrace->integer) {
                const char *wpnName = (cg.snap && cg.snap->ps.activeItems[1] >= 0)
                                          ? CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1])
                                          : "";
                cgi.Printf("^~^~^ VMANIM t=%d id=%d row=%s ads=%d draw=%d wpn=%s\n", cg.time, cgi.anim->g_iLastVMAnim, szAnimName,
                           s_coopAdsClip ? 1 : 0, cg_drawviewmodel ? cg_drawviewmodel->integer : -1, wpnName ? wpnName : "");
            }
        }
        if (!bWeaponChanged) {
            fCrossblendTime =
                CoopVMCrossblend(pTiki, cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index);
            fCrossblendAmount = cgi.anim->g_iCurrentVMDuration / 1000.0;

            if (fCrossblendAmount < fCrossblendTime && fCrossblendAmount > 0.0) {
                fCrossblendFrac = CoopVMBlendShape(fCrossblendAmount / fCrossblendTime);
                for (i = 0; i < MAX_FRAMEINFOS; ++i) {
                    if (cgi.anim->g_VMFrameInfo[i].weight) {
                        if (i == cgi.anim->g_iCurrentVMAnimSlot) {
                            cgi.anim->g_VMFrameInfo[i].weight = fCrossblendFrac;
                        } else {
                            cgi.anim->g_VMFrameInfo[i].weight *= (1.0 - fCrossblendFrac);
                        }
                    }
                }
            }
        } else {
            fCrossblendTime   = 0;
            fCrossblendAmount = 0;
            fCrossblendFrac   = 0;
        }

        cgi.anim->g_iCurrentVMAnimSlot = (cgi.anim->g_iCurrentVMAnimSlot + 1) % MAX_FRAMEINFOS;
        s_coopSlotAim[cgi.anim->g_iCurrentVMAnimSlot] = CoopVMAnimIsAim(cgi.anim->g_iLastVMAnim) || s_coopAdsClip;
        s_coopAdsSlot  = s_coopAdsClip ? cgi.anim->g_iCurrentVMAnimSlot : -1; // HZM coop [adsbolt]
        s_coopSwapSlot = -1;
        cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index = cgi.Anim_NumForName(pTiki, szAnimName);

        if (cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index == -1) {
            cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index = cgi.Anim_NumForName(pTiki, "idle");
            cgi.DPrintf("Warning: Couldn't find view model animation %s\n", szAnimName);
        }

        cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].time   = 0.0;
        cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].weight = 1.0;
        cgi.anim->g_iCurrentVMDuration                                 = 0;

        if (!bWeaponChanged) {
            fCrossblendTime =
                CoopVMCrossblend(pTiki, cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index);
            if (!fCrossblendTime) {
                for (i = 0; i < MAX_FRAMEINFOS; ++i) {
                    if (i != cgi.anim->g_iCurrentVMAnimSlot) {
                        cgi.anim->g_VMFrameInfo[i].weight = 0.0;
                    }
                }

                cgi.anim->g_bCrossblending = qfalse;
            } else {
                cgi.anim->g_bCrossblending = qtrue;
            }
        } else {
            // Added in OPM
            //  If there is a new weapon, don't do any crossblend
            cgi.anim->g_bCrossblending = qfalse;

            // clear crossblend values
            for (i = 0; i < MAX_FRAMEINFOS; ++i) {
                if (i != cgi.anim->g_iCurrentVMAnimSlot) {
                    cgi.anim->g_VMFrameInfo[i].weight = 0.0;
                }
            }
        }
    }

    // HZM coop [adsbolt] ADS RELEASED WHILE AN _ads CLIP PLAYS: hand over to the hip clip at the same clip time.
    // The weights are folded exactly as an anim change folds them, so nothing steps; the hip slot is not an aim
    // slot, so the rig correction and the weapon-fov zoom fade out on this same crossblend (weaponview F3).
    if (s_coopAdsSlot >= 0 && !bAnimChanged) {
        if (s_coopAdsSlot != cgi.anim->g_iCurrentVMAnimSlot) {
            s_coopAdsSlot = -1;
        } else if (!CG_AimingDownSights()) {
            int iOld = cgi.anim->g_iCurrentVMAnimSlot;
            int iHip = cgi.Anim_NumForName(pTiki, s_szCoopHipAnim);
            s_coopAdsSlot = -1;
            if (iHip != -1) {
                float fT = cgi.anim->g_VMFrameInfo[iOld].time;
                if (cgi.anim->g_bCrossblending) {
                    float fTm = CoopVMCrossblend(pTiki, cgi.anim->g_VMFrameInfo[iOld].index);
                    float fAm = cgi.anim->g_iCurrentVMDuration / 1000.0f;
                    if (fAm < fTm && fAm > 0.0f) {
                        float fFr = CoopVMBlendShape(fAm / fTm);
                        for (i = 0; i < MAX_FRAMEINFOS; ++i) {
                            if (cgi.anim->g_VMFrameInfo[i].weight) {
                                if (i == iOld) {
                                    cgi.anim->g_VMFrameInfo[i].weight = fFr;
                                } else {
                                    cgi.anim->g_VMFrameInfo[i].weight *= (1.0 - fFr);
                                }
                            }
                        }
                    }
                }
                cgi.anim->g_iCurrentVMAnimSlot = (iOld + 1) % MAX_FRAMEINFOS;
                s_coopSlotAim[cgi.anim->g_iCurrentVMAnimSlot]                  = 0;
                cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index  = iHip;
                cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].time   = fT;
                cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].weight = 1.0;
                cgi.anim->g_iCurrentVMDuration                                 = 0;
                cgi.anim->g_bCrossblending                                     = qtrue;
                s_coopSwapSlot   = cgi.anim->g_iCurrentVMAnimSlot;
                g_iCoopVmTagSnap = cg.time; // the gun goes back to the server's tag at once: both tags hold it
            }
        }
    }

    cgi.anim->g_iCurrentVMDuration += cg.frametime;
    if (cgi.anim->g_bCrossblending) {
        fCrossblendTime = CoopVMCrossblend(pTiki, cgi.anim->g_VMFrameInfo[cgi.anim->g_iCurrentVMAnimSlot].index);
        fCrossblendAmount = cgi.anim->g_iCurrentVMDuration / 1000.0;
        if (fCrossblendAmount >= fCrossblendTime || fCrossblendAmount <= 0.0) {
            // clear crossblend values
            for (i = 0; i < MAX_FRAMEINFOS; ++i) {
                if (i != cgi.anim->g_iCurrentVMAnimSlot) {
                    cgi.anim->g_VMFrameInfo[i].weight = 0.0;
                }
            }

            cgi.anim->g_bCrossblending = qfalse;
        } else {
            fCrossblendFrac = CoopVMBlendShape(fCrossblendAmount / fCrossblendTime);
        }
    }

    for (i = 0; i < MAX_FRAMEINFOS; ++i) {
        if (!cgi.anim->g_VMFrameInfo[i].weight) {
            // clear the weight values of the ref entity
            pModel->frameInfo[i].index  = 0;
            pModel->frameInfo[i].time   = 0.0;
            pModel->frameInfo[i].weight = 0.0;
        } else {
            fAnimLength = cgi.Anim_Time(pTiki, cgi.anim->g_VMFrameInfo[i].index);
            cgi.anim->g_VMFrameInfo[i].time += cg.frametime / 1000.0;

            if (cgi.anim->g_VMFrameInfo[i].time > fAnimLength) {
                if (pTiki) {
                    if (cgi.Anim_Flags(pTiki, cgi.anim->g_VMFrameInfo[i].index) & TAF_DELTADRIVEN) {
                        cgi.anim->g_VMFrameInfo[i].time -= fAnimLength;
                    } else {
                        cgi.anim->g_VMFrameInfo[i].time = fAnimLength;
                    }
                } else {
                    cgi.anim->g_VMFrameInfo[i].time = 0.f;
                }
            }

            pModel->frameInfo[i].index = cgi.anim->g_VMFrameInfo[i].index;
            pModel->frameInfo[i].time  = cgi.anim->g_VMFrameInfo[i].time;

            if (cgi.anim->g_bCrossblending) {
                if (i == cgi.anim->g_iCurrentVMAnimSlot) {
                    pModel->frameInfo[i].weight = fCrossblendFrac;
                } else {
                    pModel->frameInfo[i].weight = cgi.anim->g_VMFrameInfo[i].weight * (1.0 - fCrossblendFrac);
                }
            } else {
                pModel->frameInfo[i].weight = 1.0;
            }
        }
    }

    pModel->actionWeight = 1.0;
    if (cgi.Cvar_Get("coop_vmTrace", "0", 0)->integer > 1) {   // [scopehold] per-frame crossblend trace (coop_vmTrace 2)
        char b[256];
        int  n = 0;
        for (i = 0; i < MAX_FRAMEINFOS && n < 200; ++i) {
            if (pModel->frameInfo[i].weight > 0.0001f) {
                n += Com_sprintf(b + n, sizeof(b) - n, " %d:%s@%.3f=%.3f", i, cgi.Anim_NameForNum(pTiki, pModel->frameInfo[i].index), pModel->frameInfo[i].time, pModel->frameInfo[i].weight);
            }
        }
        b[n] = 0;
        cgi.Printf("^~^~^ VMXB t=%d xb=%d dur=%d bt=%.3f cur=%d%s\n", cg.time, (int)cgi.anim->g_bCrossblending, cgi.anim->g_iCurrentVMDuration,
                   cgi.anim->g_bCrossblending ? fCrossblendTime : -1.0f, cgi.anim->g_iCurrentVMAnimSlot, b);
    }
    {
        float sw = 0.0f, sa = 0.0f;
        for (i = 0; i < MAX_FRAMEINFOS; ++i) {
            sw += pModel->frameInfo[i].weight;
            if (s_coopSlotAim[i]) {
                sa += pModel->frameInfo[i].weight;
            }
        }
        s_fCoopVMAimW = (sw > 0.0001f) ? sa / sw : 1.0f;
        s_fCoopVMCurW = (sw > 0.0001f) ? pModel->frameInfo[cgi.anim->g_iCurrentVMAnimSlot].weight / sw : 1.0f;
    }
}

void CG_CalcViewModelMovement(float fViewBobPhase, float fViewBobAmp, vec_t *vVelocity, vec_t *vMovement)
{
    int    i;
    float  fPhase, fDelta;
    vec3_t vTargOfs;
    vec3_t vNorm;

    fPhase       = sin(fViewBobPhase + M_PI / 10) * fViewBobAmp * vm_sway_side->value;
    vMovement[0] = fPhase * vm_sway_front->value;
    vMovement[1] = fPhase;

    fPhase       = sin(fViewBobPhase - 0.94 + fViewBobPhase - 0.94 + M_PI);
    vMovement[2] = (sin((fViewBobPhase - 0.94) * 4.0 + M_PI / 2) * 0.125 + fPhase) * fViewBobAmp * vm_sway_up->value;

    if (cg.predicted_player_state.walking) {
        if (cg.predicted_player_state.viewheight == CROUCH_EYE_HEIGHT) {
            if (cgi.anim->g_iLastAnimPrefixIndex == WPREFIX_BAZOOKA
                || cgi.anim->g_iLastAnimPrefixIndex == WPREFIX_PANZERSCHRECK) {
                vTargOfs[0] = vm_offset_rocketcrouch_front->value;
                vTargOfs[1] = vm_offset_rocketcrouch_side->value;
                vTargOfs[2] = vm_offset_rocketcrouch_up->value;
            } else if (cgi.anim->g_iLastAnimPrefixIndex == WPREFIX_SHOTGUN) {
                vTargOfs[0] = vm_offset_shotguncrouch_front->value;
                vTargOfs[1] = vm_offset_shotguncrouch_side->value;
                vTargOfs[2] = vm_offset_shotguncrouch_up->value;
            } else {
                vTargOfs[0] = vm_offset_crouch_front->value;
                vTargOfs[1] = vm_offset_crouch_side->value;
                vTargOfs[2] = vm_offset_crouch_up->value;
            }
        } else {
            memset(vTargOfs, 0, sizeof(vTargOfs));
        }
    } else {
        vTargOfs[0] = vm_offset_air_front->value;
        vTargOfs[1] = vm_offset_air_side->value;
        vTargOfs[2] = vm_offset_air_up->value;
    }

    // HZM coop [ironsights 2026-09-28] the stock crouch / in-air viewmodel offset (vm_offset_crouch_side 2.25:
    // the whole gun steps 2.25u LEFT when you crouch) is a hip-fire pose. Under ADS it knocked the sights off
    // the line - the reason the crouch rows of s_adsGunTune needed up to 38.5 deg of yaw. It eases out with the
    // rig weight (same eased curve; back in during a reload while aimed) for guns the rig solve aligns.
    if (CG_AdsRigSolveOwns()) {
        VectorScale(vTargOfs, 1.0f - CG_AdsRigWeight(), vTargOfs);
    }

    if (cg.predicted_player_state.walking) {
        fDelta = VectorLength(vVelocity) - vm_offset_vel_base->value;
        if (fDelta > 0.0) {
            if (fDelta > 250.0 - vm_offset_vel_base->value) {
                fDelta = 250.0 - vm_offset_vel_base->value;
            }

            fPhase = fDelta / (250.0 - vm_offset_vel_base->value);
            vTargOfs[0] += fPhase * vm_offset_vel_front->value;
            vTargOfs[1] += fPhase * vm_offset_vel_side->value;
            vTargOfs[2] += fPhase * vm_offset_vel_up->value;
        }
    } else if (vVelocity[2]) {
        vTargOfs[2] -= vVelocity[2] * vm_offset_upvel->value;
    }

    for (i = 0; i < 3; i++) {
        fDelta = vTargOfs[i] - cgi.anim->g_vCurrentVMPosOffset[i];
        cgi.anim->g_vCurrentVMPosOffset[i] += cg.frametime / 1000.0 * fDelta * vm_offset_speed->value;

        if (fDelta > 0.0) {
            if (cgi.anim->g_vCurrentVMPosOffset[i] > vTargOfs[i]) {
                cgi.anim->g_vCurrentVMPosOffset[i] = vTargOfs[i];
            }
        } else if (fDelta < 0.0) {
            if (cgi.anim->g_vCurrentVMPosOffset[i] < vTargOfs[i]) {
                cgi.anim->g_vCurrentVMPosOffset[i] = vTargOfs[i];
            }
        }
    }

    VectorAdd(vMovement, cgi.anim->g_vCurrentVMPosOffset, vMovement);
    if (cg.predicted_player_state.fLeanAngle) {
        // [user 2026-08-20] THE REASON LEAN+ADS NEVER WORKED. This drops the VIEW WEAPON by up to
        // |leanAngle| * 0.1 = 4.0-4.5 units (leanMax is 40-45) while the CAMERA does not move down
        // with it, so the sights fall below the aim point by an amount that scales continuously
        // with lean angle. No per-gun tune column could ever correct that - the error is a
        // continuous function of a continuous input, whereas the tune table has two discrete pose
        // columns (standing, crouch). Two ADS dampers were added for lean previously
        // (cg_adsLeanRoll, cg_adsLeanShift) and BOTH were registered at 1.0 - full strength - which
        // is consistent with someone damping the two visible effects, finding the sights still did
        // not line up because THIS third one was untouched, and reverting to vanilla.
        float fLower = vm_lean_lower->value;
        if (CG_VmHandFix() > 0.5f) {
            // HZM coop [weaponview 2026-10-04] F4: follow the EASED ADS pose (smoothstep), not the button - the binary test
            // dropped/raised the whole rig |lean| * 0.1 = 4-4.5 u in ONE frame at every ADS press/release while leaning.
            static cvar_t *pALL = NULL;
            float          p = CG_AdsPoseFactor();
            if (!pALL) { pALL = cgi.Cvar_Get("cg_adsLeanLower", "0", CVAR_ARCHIVE); }
            p = p * p * (3.0f - 2.0f * p);
            fLower *= 1.0f - p * (1.0f - pALL->value);
        } else if (CG_AimingDownSights()) {
            static cvar_t *pALL = NULL;
            if (!pALL) { pALL = cgi.Cvar_Get("cg_adsLeanLower", "0", CVAR_ARCHIVE); }
            fLower *= pALL->value;
        }
        vMovement[2] -= fabs(cg.predicted_player_state.fLeanAngle) * fLower;
    }

    if (VectorNormalize2(vMovement, vNorm) > vm_offset_max->value) {
        VectorScale(vNorm, vm_offset_max->value, vMovement);
    }
}
