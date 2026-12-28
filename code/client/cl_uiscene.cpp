/*
 * [HZM menus3d spike] Scene3D - a menu widget that renders a LIVE 3D scene (static models, no world / no server) behind the menu
 * widgets, with a flyable camera and 3D hotspots that follow it.  Same refdef path as the armory operator / inventory preview
 * (cl_invrender.cpp: ClearScene / AddRefEntityToScene / RenderScene with RDF_NOWORLDMODEL), so nothing new is needed in the renderer.
 *
 *   Scene3D
 *   {
 *       name "atticscene"
 *       scenemodel "models/menu/attic_a.tik" 0 0 0 0     // model, origin x y z, yaw
 *       scenecam   x y z  pitch yaw roll  fov_y          // set the camera (and the "home" the widget returns to)
 *       scenehot   "radio" x y z radius "pushmenu hzm_radios"
 *   }
 *   widgetcommand / globalwidgetcommand atticscene scenefly <seconds> x y z pitch yaw roll fov_y   // eased fly, key/click skips
 *
 * A hotspot is a sphere in world space; hovering it sets the cvar ui_scene_hot to its name, a click runs its command.  When the
 * widget is shown again after being hidden away from its home camera (BACK from the opened menu) it flies home by itself.
 */

#include "cl_ui.h"
void CL_CompositeAttachOnTagXf(refEntity_t &base, qhandle_t attachModel, const char *attachTag, const float *xfIn);   // cl_invrender.cpp
#include "../qcommon/tiki.h"

// [v1.10.62 attic clock] a scene model whose anim field is clock_h / clock_m / clock_s is a clock hand: drawn in its bind pose
// (no skc playback) and turned about its own forward (X) axis to the player's local PC time, clockwise as seen from the front.
// One OS time call per drawn frame (cached on uid.time).  Hour = (h%12 + m/60 + s/3600) * 30, minute = (m + s/60) * 6,
// second = s * 6 with the milliseconds: a smooth sweep, like the synchronous electric wall clocks of the period.
// ui_scene_clock "h m s" (test hook) freezes the clock at that time.  An older engine does not know the kind: it plays the
// tik's own clock_* anim (a fixed 10:10:30 pose), so the hands sit at a display time instead of failing.
#include <chrono>
#include <ctime>
static int SceneClockKind(const str& anim)
{
    if (anim.length() != 7 || Q_stricmpn(anim.c_str(), "clock_", 6)) {
        return 0;
    }
    const char c = anim[6];
    return c == 'h' || c == 'H' ? 1 : (c == 'm' || c == 'M' ? 2 : (c == 's' || c == 'S' ? 3 : 0));
}

static float SceneClockAngle(int kind)
{
    static int   lastTime = -1;
    static float ang[4];
    if (uid.time != lastTime) {
        lastTime = uid.time;
        double      h = 0, m = 0, sec = 0;
        const char *fix = Cvar_VariableString("ui_scene_clock");
        if (!fix || sscanf(fix, "%lf %lf %lf", &h, &m, &sec) != 3) {
            const auto now = std::chrono::system_clock::now();
            const time_t tt  = std::chrono::system_clock::to_time_t(now);
            const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
            struct tm lt;
#ifdef _WIN32
            localtime_s(&lt, &tt);
#else
            localtime_r(&tt, &lt);
#endif
            h   = lt.tm_hour;
            m   = lt.tm_min;
            sec = lt.tm_sec + (ms < 0 ? 0 : ms) / 1000.0;
        }
        ang[1] = (float)((fmod(h, 12.0) + m / 60.0 + sec / 3600.0) * 30.0);
        ang[2] = (float)((m + sec / 60.0) * 6.0);
        ang[3] = (float)(sec * 6.0);
    }
    return kind >= 1 && kind <= 3 ? ang[kind] : 0.0f;
}

/*
[v1.10.67] THE ATTIC WINDOW'S OUTSIDE (scenewx). User: "make the window in the main menu actually show outside ... a tree and the sky?
With the time of day mirroring the time of day in real life. Also, occasionally rain and thunderstorms other times sunny".
One director for the whole UI (static: the weather holds across menus and widgets):
  * hour      local time (the attic clock's source), or ui_wxHour (0..24, -1 = real) to force it
  * keyframes night / dawn / day / golden / dusk weights, piecewise-linear blends between set hours (no hard switch)
  * weather   fair / overcast / rain / storm, picked at random (fair 55 %, overcast 22 %, rain 16 %, storm 7 %) and held 20-40
              minutes, then picked again; ui_wxWeather 1..4 forces one (0 = auto). Amounts ease towards the state over ~20 s
  * lightning in a storm every 7-22 s: a double flash, then the thunder 1.2-4 s later (sound/menu/hzm_wx_thunder<n>.wav, quiet
              copies of the mod's own thunder); ui_wxFlash 1 fires one now
Scene models tagged `scenewx <model> <role> [key]` get their entity colour from it each frame (their shaders use rgbGen / alphaGen
entity): sky <key> (additive, rgb = weight), cloud (blend, alpha = overcast, rgb = daylight), tint (rgb = the outside light), lights
(additive, rgb = night-ness: lit windows), rain (alpha = rain), flash (additive, rgb = lightning). While a flash is up, a scene that
has wx models also lays a faint additive white over itself (the room lit through the window).
*/
struct wxState_t {
    float hour;
    float key[5];          // night, dawn, day, golden, dusk
    float overcast, rain, storm;
    float intensity;       // [rain73] the continuous rain intensity 0..1 (drizzle < .15, light < .35, steady < .6, heavy < .85, storm)
    float fog;             // [rain73] fog 0..1: calm morning fog, or the storm's haze
    float roomFlash;       // the strike as the room glow sees it (before ui_wxFlashGain)
    float flash;
    vec3_t tint;
    float daylight;
};
static const char *s_wxKeys[5] = {"night", "dawn", "day", "golden", "dusk"};

static int WxKeyIndex(const char *k)
{
    for (int i = 0; i < 5; i++) {
        if (!Q_stricmp(k, s_wxKeys[i])) {
            return i;
        }
    }
    return 2;
}

// [v1.10.73] the window's SOUND tab (ui_wxAmbLevel, archived): 0 off, 1 LOW (-6 dB), 2 MED (the default), 3 HIGH (+5 dB)
static float WxAmbLevelGain(void)
{
    const int l = Cvar_VariableIntegerValue("ui_wxAmbLevel");
    return l <= 0 ? 0.0f : (l == 1 ? 0.5f : (l == 2 ? 1.0f : 1.8f));
}

static const wxState_t& WxUpdate(void)
{
    static wxState_t st;
    static int       last = -1;
    static int       cur = -1, holdUntil = 0, nextFlash = 0, flashAt = -100000, thunderAt = 0, thunderN = 0;
    static float     strikeKm = 2.0f;          // [rain73] how far the last strike was: the thunder's delay and loudness, the flash's strength
    static float     amt[3] = {0, 0, 0};
    static int       lastAmt = 0;
    if (uid.time == last) {
        return st;
    }
    const int now = uid.time;
    last          = now;
    // ---- the hour
    double h = Cvar_VariableValue("ui_wxHour");
    if (!Cvar_VariableString("ui_wxHour")[0] || h < 0.0) {
        const auto   n  = std::chrono::system_clock::now();
        const time_t tt = std::chrono::system_clock::to_time_t(n);
        struct tm    lt;
#ifdef _WIN32
        localtime_s(&lt, &tt);
#else
        localtime_r(&tt, &lt);
#endif
        h = lt.tm_hour + lt.tm_min / 60.0 + lt.tm_sec / 3600.0;
    }
    h       = fmod(fmod(h, 24.0) + 24.0, 24.0);
    st.hour = (float)h;
    // ---- keyframe weights: (hour, key) stops, linear between neighbours
    static const float T[] = {0.0f, 5.0f, 6.4f, 8.2f, 17.2f, 18.7f, 19.9f, 21.2f, 24.0f};
    static const int   K[] = {0, 0, 1, 2, 2, 3, 4, 0, 0};
    for (int i = 0; i < 5; i++) {
        st.key[i] = 0.0f;
    }
    for (int i = 0; i < 8; i++) {
        if (h >= T[i] && h <= T[i + 1]) {
            const float u = (float)((h - T[i]) / (T[i + 1] - T[i]));
            const float e = u * u * (3.0f - 2.0f * u);
            st.key[K[i]] += 1.0f - e;
            st.key[K[i + 1]] += e;
            break;
        }
    }
    // ---- [rain73] the weather: a regime held 20-40 min (fair 55 % / overcast 22 % / rain 16 % / storm 7 %, as before), and inside it a
    // CONTINUOUS rain intensity I: showers that build (1-3 min), peak, hold and ease, over the regime's base. Fog F: a calm morning
    // fog (dawn / morning, fair or overcast, about as often as storms) that rolls in over ~a minute, holds and lifts, or the storm's
    // haze (F follows I past 0.75). The old consumers keep st.overcast / st.rain / st.storm, now derived from I.
    // QA: ui_wxWeather 1..4 forces a regime (as before); ui_wxForce "I F" holds intensity and fog (both 0..1); "" = live.
    // Mirrors for content / logs: ui_wxRainI, ui_wxFogF (twice a second).
    const int forced = Cvar_VariableIntegerValue("ui_wxWeather");
    static int   showerT0 = 0, showerUp = 0, showerHold = 0, showerDown = 0, nextShower = 0;
    static float showerPk = 0.0f, I = 0.0f, F = 0.0f, fogTarget = 0.0f;
    static int   fogUntil = 0, lastMirror = 0;
    int          want     = cur;
    if (forced >= 1 && forced <= 4) {
        want = forced - 1;
    } else if (cur < 0 || now >= holdUntil) {
        const int r = rand() % 100;
        want        = r < 55 ? 0 : (r < 77 ? 1 : (r < 93 ? 2 : 3));
        holdUntil   = now + (20 + rand() % 21) * 60000;
        // a calm morning fog: dawn / morning (05:00-10:30), only in a fair or overcast regime, ~1 regime in 12 (storms are ~1 in 14)
        fogTarget = 0.0f;
        if (want <= 1 && h >= 5.0 && h <= 10.5 && rand() % 12 == 0) {
            fogTarget = 0.45f + 0.5f * (rand() % 100) / 100.0f;
            fogUntil  = now + (8 + rand() % 18) * 60000;
        }
    }
    static int lastForced = 0;
    const bool snap       = forced >= 1 && forced <= 4 && forced != lastForced;      // a forced change (QA / the menu cvar) cuts, no fade
    lastForced            = forced;
    cur                   = want;
    // the regime's base and its showers' peaks
    static const float BASE[4] = {0.0f, 0.0f, 0.18f, 0.55f}, PK0[4] = {0.0f, 0.10f, 0.32f, 0.85f}, PK1[4] = {0.0f, 0.16f, 0.62f, 1.00f};
    static const float OVC[4]  = {0.0f, 0.80f, 0.92f, 1.0f};
    if (cur >= 1 && now >= nextShower && (!showerT0 || now > showerT0 + showerUp + showerHold + showerDown)) {
        // the next shower (overcast: an occasional drizzle only)
        if (cur >= 2 || rand() % 3 == 0) {
            showerT0   = now;
            showerUp   = (60 + rand() % 121) * 1000;                    // builds 1-3 min
            showerHold = (cur == 3 ? 60 + rand() % 181 : 30 + rand() % 91) * 1000;      // a storm's peak holds 1-4 min
            showerDown = (90 + rand() % 150) * 1000;                    // eases 1.5-4 min
            showerPk   = PK0[cur] + (PK1[cur] - PK0[cur]) * (rand() % 100) / 100.0f;
        }
        nextShower = now + (2 + rand() % 6) * 60000;
    }
    float target = BASE[cur];
    if (showerT0 && cur >= 1) {
        const float ts = (float)(now - showerT0);
        float       e  = 0.0f;
        if (ts < showerUp) {
            const float u = ts / showerUp;
            e             = u * u * (3.0f - 2.0f * u);
        } else if (ts < showerUp + showerHold) {
            e = 1.0f;
        } else if (ts < showerUp + showerHold + showerDown) {
            const float u = (ts - showerUp - showerHold) / showerDown;
            e             = 1.0f - u * u * (3.0f - 2.0f * u);
        }
        target = target + (showerPk - target) * e * (showerPk > target ? 1.0f : 0.0f);
    }
    if (cur == 0) {
        target = 0.0f;
    }
    const float fogMorning = (fogTarget > 0.0f && now < fogUntil) ? fogTarget : 0.0f;
    const char *fc = Cvar_VariableString("ui_wxForce");
    float       fI = -1.0f, fF = -1.0f;
    if (fc[0]) {
        sscanf(fc, "%f %f", &fI, &fF);
    }
    {
        const float dt = lastAmt ? (now - lastAmt) * 0.001f : 0.0f;
        lastAmt        = now;
        const float aI = dt > 0.0f ? 1.0f - expf(-dt / 20.0f) : 0.0f;          // intensity eases over ~20 s
        const float aF = dt > 0.0f ? 1.0f - expf(-dt / 45.0f) : 0.0f;          // fog rolls in / lifts over ~a minute
        const float aO = dt > 0.0f ? 1.0f - expf(-dt / 6.0f) : 0.0f;
        const float fT = fogMorning > 0.0f ? fogMorning : 0.0f;
        if (fI >= 0.0f) {
            I = fI > 1.0f ? 1.0f : fI;
        } else if (cur < 0 || snap || !lastAmt) {
            I = target;
        } else {
            I += (target - I) * aI;
        }
        const float haze = I > 0.75f ? (I - 0.75f) / 0.25f * 0.9f : 0.0f;    // the storm's haze swallows the town at its peak
        const float fogT = fT > haze ? fT : haze;
        if (fF >= 0.0f) {
            F = fF > 1.0f ? 1.0f : fF;
        } else if (snap) {
            F = fogT;
        } else {
            F += (fogT - F) * aF;
        }
        const float ovT = OVC[cur] > I ? OVC[cur] : (I > 0.05f ? 0.9f + 0.1f * I : OVC[cur]);
        if (snap || cur < 0) {
            amt[0] = ovT;
        } else {
            amt[0] += (ovT - amt[0]) * aO;
        }
        if (fF >= 0.0f || fI >= 0.0f) {
            amt[0] = ovT > F ? ovT : F;
        }
    }
    // the old consumers: rain = it is raining (drizzle already shows), storm = the heavy end
    const float rainA = I < 0.03f ? 0.0f : (I > 0.30f ? 1.0f : (I - 0.03f) / 0.27f);
    const float stormA = I < 0.70f ? 0.0f : (I > 0.95f ? 1.0f : (I - 0.70f) / 0.25f);
    amt[1] = rainA * (0.35f + 0.65f * (I > 0.6f ? 1.0f : I / 0.6f));        // a drizzle is a light rain layer, not a full one
    amt[2] = stormA;
    st.overcast = amt[0];
    {                                                  // banners and the like: their storm flap (scenemodelcvar ui_wxWindy)
        static int windy = -1;
        const int  wn    = amt[2] > 0.5f ? 1 : 0;
        if (wn != windy) {
            windy = wn;
            Cvar_Set("ui_wxWindy", wn ? "1" : "0");
        }
    }
    st.rain      = amt[1];
    st.storm     = amt[2];
    st.intensity = I;
    st.fog       = F;
    if (now - lastMirror > 500) {
        lastMirror = now;
        Cvar_Set("ui_wxRainI", va("%.2f", I));
        Cvar_Set("ui_wxFogF", va("%.2f", F));
    }
    // ---- lightning
    if (st.storm < 0.5f) {
        nextFlash = 0;                                 // a strike still pending when the storm ended never comes
    }
    if (Cvar_VariableIntegerValue("ui_wxFlash")) {
        Cvar_Set("ui_wxFlash", "0");
        nextFlash = now;
    }
    if (st.storm > 0.5f && !nextFlash) {
        nextFlash = now + 4000 + rand() % 6000;
    }
    if (nextFlash && now >= nextFlash) {
        flashAt   = now;
        // [rain73] each strike at its own distance (0.4-6 km, most of them far): the thunder follows at the speed of sound,
        // ~2.9 s a km (a near one cracks almost at once, a far one rumbles in 15 s later), louder the nearer it is
        strikeKm  = 0.4f + 5.6f * powf((rand() % 1000) / 1000.0f, 1.4f);
        thunderAt = now + (int)(strikeKm * 2915.0f) + 80;
        nextFlash = st.storm > 0.5f ? now + (int)((7000 + rand() % 15000) / (0.5f + st.storm)) : 0;      // [rain73] denser at the peak
    }
    {
        const float t = (now - flashAt) * 0.001f;
        float       f = 0.0f;
        if (t >= 0.0f && t < 1.2f) {
            f = expf(-t / 0.07f) + (t > 0.16f ? 0.75f * expf(-(t - 0.16f) / 0.12f) : 0.0f) + (t > 0.42f ? 0.25f * expf(-(t - 0.42f) / 0.12f) : 0.0f);
            f *= strikeKm < 1.0f ? 1.0f : (strikeKm > 6.0f ? 0.45f : 1.0f - 0.11f * (strikeKm - 1.0f));      // [rain73] a far strike lights less
        }
        st.flash = f > 1.0f ? 1.0f : f;
        st.roomFlash = st.flash;
        const char *fh = Cvar_VariableString("ui_wxFlashHold");          // QA: freeze the strike at a level (stills)
        if (fh[0] && atof(fh) >= 0.0) {
            st.flash = st.roomFlash = (float)atof(fh);
        }
        const char *g = Cvar_VariableString("ui_wxFlashGain");          // QA: scales the strike in the window layers
        if (g[0]) {
            st.flash *= (float)atof(g);
        }
    }
    if (thunderAt && now >= thunderAt) {
        thunderAt = 0;
        thunderN  = (thunderN % 3) + 1;
        const char *onCv = Cvar_VariableString("ui_wxAmbience");
        if ((!onCv[0] || atoi(onCv) != 0) && Cvar_VariableIntegerValue("ui_wxAmbLevel") > 0) {
            // [v1.10.73 user: "I honestly don't hear it raining"] was 0.08 at home (MED 0.16): ~-28 dB under the menu music, lost.
            // Now ~-13 dB (RMS over the clap; its peaks are right up with the music) at home and ~-8 dB at the window or the skylight
            const float close = Cvar_VariableIntegerValue("ui_atcStop") >= 3 ? 1.0f : 0.0f;
            float       tv    = WxAmbLevelGain() * (0.55f + 0.30f * close) * Cvar_VariableValue("ui_wxAmbVol");
            tv *= strikeKm < 0.8f ? 1.35f : (1.5f / (0.3f + strikeKm) > 0.35f ? 1.5f / (0.3f + strikeKm) : 0.35f);   // [rain73] near = loud, far = a low rumble
            thunderN = strikeKm < 1.5f ? 1 : (strikeKm < 3.5f ? 2 : 3);                                              // (the sharper clap for the near ones)
            if (Cvar_VariableIntegerValue("ui_wxDebug")) {
                Com_Printf("^~^~^ WXTHUNDER %.1f km, %.1f s after the flash, vol %.2f, thunder%d\n", strikeKm, (now - flashAt) * 0.001f, tv, thunderN);
            }
            S_StartLocalSoundVolume(va("sound/menu/hzm_wx_thunder%d.wav", thunderN), tv > 1.0f ? 1.0f : tv);
        }
    }
    // ---- the outside light (silhouettes, the tree): by time, dimmed by cloud, lifted by a flash
    static const float C[5][3] = {{0.20f, 0.24f, 0.38f}, {0.86f, 0.72f, 0.70f}, {1.0f, 1.0f, 1.0f}, {1.0f, 0.78f, 0.55f}, {0.58f, 0.50f, 0.66f}};
    static const float D[5]    = {0.12f, 0.55f, 1.0f, 0.85f, 0.40f};
    st.daylight = 0.0f;
    for (int c = 0; c < 3; c++) {
        st.tint[c] = 0.0f;
    }
    for (int i = 0; i < 5; i++) {
        for (int c = 0; c < 3; c++) {
            st.tint[c] += C[i][c] * st.key[i];
        }
        st.daylight += D[i] * st.key[i];
    }
    const float dim = 1.0f - 0.36f * st.overcast - 0.20f * st.rain;            // rain: wet, darker roofs
    const float lum = 0.3f * st.tint[0] + 0.59f * st.tint[1] + 0.11f * st.tint[2];
    static const float WET[3] = {0.90f, 0.95f, 1.06f};                            // ... and a little colder and greyer
    for (int c = 0; c < 3; c++) {
        st.tint[c] += (lum * WET[c] - st.tint[c]) * 0.35f * st.rain;
        st.tint[c] = st.tint[c] * dim + st.flash * 0.25f;
        if (st.tint[c] > 1.0f) {
            st.tint[c] = 1.0f;
        }
    }
    if (Cvar_VariableIntegerValue("ui_wxDebug")) {
        static int lastDbg = 0;
        if (now - lastDbg > 2000) {
            lastDbg = now;
            Com_Printf("^~^~^ WX hour %.2f night %.2f dawn %.2f day %.2f golden %.2f dusk %.2f | overcast %.2f rain %.2f storm %.2f flash %.2f\n",
                       st.hour, st.key[0], st.key[1], st.key[2], st.key[3], st.key[4], st.overcast, st.rain, st.storm, st.flash);
        }
    }
    return st;
}


// ---- [v1.10.67] the window's outdoor ambience (user: "I'd like to hear the ambience when you look out the windows too"): soft loops
// and occasional one-shots from sound/menu/amb/ (gen: H:\hzm_work\wx\amb\tools), driven by the same hour / weather state as the
// pictures. All of it rides under the menu music at the effects volume (s_volume); quieter in the home view (a muffled bed), louder
// in the LOOK OUTSIDE view (ui_atcStop 3). Off: ui_wxAmbience 0 (archived; also the thunder). Level: ui_wxAmbVol (archived, 1).
// ui_wxDebug 1 logs every one-shot and the loop levels ("^~^~^ WXAMB").
static int s_wxAmbDrawn = -100000;      // last frame the attic drew its ambience
static bool s_wxAmbLoops = false;       // our loops are in the sound system's loop list

static float WxRand(float a, float b) { return a + (b - a) * (float)(rand() % 10000) / 10000.0f; }

static int s_wxOneUntil = 0;           // [v1.10.67 user: "overbearing"] at most one ambience one-shot at a time over the bed

static void WxAmbPlay(const char *name, float vol, bool dbg)
{
    if (vol <= 0.002f) {
        return;
    }
    const int now = Sys_Milliseconds();
    if (now < s_wxOneUntil) {
        if (dbg) {
            Com_Printf("^~^~^ WXAMB skip %s (one already playing)\n", name);
        }
        return;
    }
    const int  stopV = Cvar_VariableIntegerValue("ui_atcStop");
    char        fn[MAX_QPATH];   // [bug-11457] own copy: S_RegisterSound prints, and a print may recycle va()
    Com_sprintf(fn, sizeof(fn), (stopV == 3 || stopV == 4) ? "sound/menu/amb/%s.wav" : "sound/menu/amb/%s_h.wav", name);   // the room hears it muffled
    const sfxHandle_t h = S_RegisterSound(fn, qfalse, qfalse);
    const float       len = h ? S_GetSoundTime(h) : 0.0f;
    s_wxOneUntil          = now + (int)((len > 0.0f ? len : 8.0f) * 1000.0f) + 600;
    S_StartLocalSoundVolume(fn, vol);
    if (dbg) {
        Com_Printf("^~^~^ WXAMB play %s vol %.3f\n", name, vol);
    }
}


// a short queue of delayed one-shots (the aircraft passes start their sound when the picture's pass begins)
struct wxAmbQ_t {
    char  name[48];
    int   at;
    float vol;
};
static wxAmbQ_t s_wxQ[6];
static void WxAmbPlay(const char *name, float vol, bool dbg);

static void WxAmbSchedule(const char *name, int at, float vol, bool dbg)
{
    for (int i = 0; i < 6; i++) {
        if (!s_wxQ[i].name[0]) {
            Q_strncpyz(s_wxQ[i].name, name, sizeof(s_wxQ[i].name));
            s_wxQ[i].at  = at;
            s_wxQ[i].vol = vol;
            return;
        }
    }
}

// ---- [v1.10.67] aircraft (user: "Occasionally seeing planes fly out in the distance and when you go to look at the top window"; then
// "the planes should be triggered when you click look up, just not every single time"). The game's own flying models (Fw 190, Stuka,
// P-47, C-47) as scene models with role "plane" and key kind*8+slot; this director moves them. Two kinds of pass:
//   gable    rare and random (every 3-7 min): a high formation, a pair of fighters, a single Stuka, a low Fw 190 - crossing the town
//   skylight LOOK UP (ui_atcStop 4) rolls 40 % per click, never twice running: a pass starts 3.2 s after the click, through the frame
// Never in a storm (storm < 0.5), off with ui_wxAmbience 0. Sound: one-shots from sound/menu/amb (wx_plane_*), synced to the closest
// approach. ui_wxPlane <n> forces a pass now (QA: 1-4 gable, 5-7 skylight).
struct wxPlaneSlot_t {
    bool   on;
    vec3_t org;
    float  yaw;
};
static wxPlaneSlot_t s_wxPl[4][8];

struct wxPass_t {
    int    kind, count;
    vec3_t mid, dir, step;         // the lead's position at tPeak, the flight direction (unit), the formation offset per slot
    float  speed, half;            // units / s, half the visible duration (s)
    int    t0, tPeak;              // ms
};

static void WxPassPlace(const wxPass_t& p, int now)
{
    const float t = (now - p.tPeak) * 0.001f;
    if (now < p.t0 || fabsf(t) > p.half + 2.0f) {
        return;
    }
    for (int k = 0; k < p.count && k < 8; k++) {
        wxPlaneSlot_t& s = s_wxPl[p.kind][k];
        const float     tk = t - 0.18f * k;           // the wingmen a beat behind
        for (int c = 0; c < 3; c++) {
            s.org[c] = p.mid[c] + p.dir[c] * p.speed * tk + p.step[c] * k;
        }
        s.yaw = RAD2DEG(atan2f(p.dir[1], p.dir[0]));
        s.on  = true;
    }
}

static void WxPlanes(const wxState_t& w, int now, float master, bool dbg)
{
    static wxPass_t gable = {}, sky = {};
    static bool     gableOn = false, skyOn = false, lastHit = false;
    static int      nextGable = 0;
    for (int i = 0; i < 4; i++) {
        for (int k = 0; k < 8; k++) {
            s_wxPl[i][k].on = false;
        }
    }
    const char *onCv = Cvar_VariableString("ui_wxAmbience");
    const bool  on   = (!onCv[0] || atoi(onCv) != 0) && w.storm < 0.5f;
    int         force = Cvar_VariableIntegerValue("ui_wxPlane");
    if (force) {
        Cvar_Set("ui_wxPlane", "0");
    }
    if (!nextGable) {
        nextGable = now + (int)WxRand(90000, 240000);
    }
    // ---- LOOK UP: the click sets ui_wxLookUp 1
    if (Cvar_VariableIntegerValue("ui_wxLookUp")) {
        Cvar_Set("ui_wxLookUp", "0");
        const bool hit = on && !lastHit && (rand() % 100) < 40;
        lastHit        = hit;
        if (hit) {
            force = 5 + rand() % 3;
        }
        if (dbg) {
            Com_Printf("^~^~^ WXPLANE look up: %s\n", hit ? "a pass" : "nothing this time");
        }
    }
    if (force >= 5 && force <= 7 && (on || Cvar_VariableIntegerValue("ui_wxPlaneTest"))) {
        // the skylight (game units): its centre and its outward normal; flights cross it along game x
        static const vec3_t C = {202.7f, 152.3f, 157.0f}, N = {0.0f, 0.4205f, 0.9073f};
        wxPass_t p = {};
        const char *snd = "wx_plane_over_bombers";
        float       D = 1300.0f, tPk = 1.6f;
        if (force == 5) {          // a bomber formation, high
            p.kind = 0, p.count = 3 + rand() % 3, p.speed = 220.0f, D = 1150.0f, tPk = 4.5f;
            VectorSet(p.step, -90.0f, 70.0f, 0.0f);
        } else if (force == 6) {   // a single fighter, low and fast
            p.kind = 1, p.count = 1, p.speed = 750.0f, D = 620.0f, tPk = 1.5f, snd = "wx_plane_over_fighter";
        } else {                   // a pair
            p.kind = 1, p.count = 2, p.speed = 650.0f, D = 720.0f, tPk = 2.0f, snd = "wx_plane_over_pair";
            VectorSet(p.step, -60.0f, 90.0f, 0.0f);
        }
        const float sgn = (rand() & 1) ? 1.0f : -1.0f;
        VectorSet(p.dir, sgn, 0.0f, 0.0f);
        VectorMA(C, D, N, p.mid);
        p.half  = 1700.0f / p.speed;
        p.t0    = now + 3200;
        p.tPeak = p.t0 + (int)(tPk * 1000.0f);
        sky     = p;
        skyOn   = true;
        WxAmbSchedule(snd, p.t0, 1.6f * master, dbg);
    }
    if (now >= nextGable || (force >= 1 && force <= 4)) {
        nextGable = now + (int)WxRand(180000, 420000);
        if (on || force) {
            const int type = force ? force : 1 + rand() % 4;
            wxPass_t  p    = {};
            const char *snd = "wx_plane_far1";
            float z = 260.0f, x = 1500.0f, tPk = 6.0f;
            if (type == 1) {          // a high formation of transports / bombers
                p.kind = 0, p.count = 3 + rand() % 4, p.speed = 160.0f, z = 300.0f, x = 1650.0f, snd = "wx_plane_far1";
                VectorSet(p.step, 70.0f, 60.0f, 4.0f);
            } else if (type == 2) {   // a pair of fighters, high
                p.kind = 3, p.count = 2, p.speed = 260.0f, z = 260.0f, snd = "wx_plane_far2";
                VectorSet(p.step, 40.0f, 50.0f, 6.0f);
            } else if (type == 3) {   // a single Stuka
                p.kind = 2, p.count = 1, p.speed = 220.0f, z = 230.0f, snd = "wx_plane_far3";
            } else {                  // a low Fw 190 over the rooftops
                p.kind = 1, p.count = 1, p.speed = 380.0f, z = 175.0f, x = 1050.0f, tPk = 3.5f, snd = "wx_plane_far2";
            }
            const float sgn = (rand() & 1) ? 1.0f : -1.0f;
            VectorSet(p.dir, 0.0f, sgn, 0.0f);
            VectorSet(p.mid, x, 160.0f, z);
            p.half  = 1300.0f / p.speed;
            p.t0    = now;
            p.tPeak = now + (int)(tPk * 1000.0f);
            gable   = p;
            gableOn = true;
            WxAmbSchedule(snd, now, 0.30f * master, dbg);
            if (dbg) {
                Com_Printf("^~^~^ WXPLANE gable pass type %d kind %d x%d\n", type, p.kind, p.count);
            }
        }
    }
    if (gableOn) {
        WxPassPlace(gable, now);
        static int lastPl = 0;
        if (dbg && now - lastPl > 1000) {
            lastPl = now;
            const wxPlaneSlot_t& L0 = s_wxPl[gable.kind][0];
            Com_Printf("^~^~^ WXPLANE lead on %d at %.0f %.0f %.0f yaw %.0f\n", L0.on, L0.org[0], L0.org[1], L0.org[2], L0.yaw);
        }
        gableOn = now < gable.tPeak + (int)((gable.half + 3.0f) * 1000.0f);
    }
    if (skyOn) {
        WxPassPlace(sky, now);
        skyOn = now < sky.tPeak + (int)((sky.half + 3.0f) * 1000.0f);
    }
}

static void WxAmbience(const wxState_t& w, int now)
{
    struct loop_t {
        const char *name;
        sfxHandle_t h, hh;         // the window version, the room version (_h: through closed glass)
    };
    static loop_t L[6] = {{"wx_rain_roof", 0, 0}, {"wx_rain_glass", 0, 0}, {"wx_rain_heavy", 0, 0}, {"wx_drips", 0, 0}, {"wx_wind", 0, 0}, {"wx_night", 0, 0}};
    static int    last = 0, nextBird = 0, nextGust = 0, nextDog = 0, nextTrain = 0, nextOwl = 0, nextPA = 0, lastDbg = 0;
    static int    bellHour = -1, bellLeft = 0, bellNext = 0;
    static float  wet = 0.0f, close = 0.0f;
    static bool reg = false;
    if (!reg) {
        reg = true;
        Cvar_Get("ui_wxAmbience", "1", CVAR_ARCHIVE);     // the off switch (the AUDIO options' Window Ambience)
        Cvar_Get("ui_wxAmbVol", "1", CVAR_ARCHIVE);
        Cvar_Get("ui_wxAmbLevel", "2", CVAR_ARCHIVE);     // the window's SOUND tab: 0 off, 1 low (-6 dB), 2 med (default), 3 high (+5 dB)
    }
    const bool    dbg = Cvar_VariableIntegerValue("ui_wxDebug") != 0;
    const char   *onCv = Cvar_VariableString("ui_wxAmbience");
    const bool    on   = !onCv[0] || atoi(onCv) != 0;
    const char   *vCv  = Cvar_VariableString("ui_wxAmbVol");
    const int     lvl  = Cvar_VariableIntegerValue("ui_wxAmbLevel");
    const float   user = (vCv[0] ? (float)atof(vCv) : 1.0f) * (lvl <= 0 ? 0.0f : 1.0f);
    const float   lg   = WxAmbLevelGain();
    const float   dt   = last ? (now - last) * 0.001f : 0.0f;
    last               = now;
    s_wxAmbDrawn       = Sys_Milliseconds();

    if (clc.state == CA_ACTIVE) {
        return;          // in a game the cgame owns the loop list
    }
    S_ClearLoopingSounds();
    s_wxAmbLoops = false;
    if (!on || user <= 0.0f) {
        return;
    }
    // the LOOK OUTSIDE view: louder and clearer (eased ~1.5 s)
    const float closeT = Cvar_VariableIntegerValue("ui_atcStop") >= 3 ? 1.0f : 0.0f;      // the window or the skylight
    close += (closeT - close) * (dt > 0.0f ? 1.0f - expf(-dt / 0.6f) : 1.0f);
    // [v1.10.67 user: "the generated ambient sounds are overbearing everything else"] the one-shots (birds, bell, tank, chatter,
    // loudspeaker, dogs, owl, gusts) keep that subtle level: master is the v1.10.72 MED / LOW scale, unchanged.
    // [v1.10.73 user: "I honestly don't hear it raining outside in the main menu" / "You'd think you'd hear pattering on the windows
    // and roofs, and rain in general"] the v1.10.67 cut also took the RAIN beds to ~-40 dB under the music at home (MED; -46 at
    // LOW) - silent. The beds now have their own gains (docs/proposals/leaderboard_2026-11-10/AUDIO73.md has the dB table): three
    // rain layers clearly under the music at home, muffled (the _h copies) - the roof and skylight drumming ~-14 dB, the patter on
    // the window ~-16 dB, the wide wash outside ~-18 dB (a storm adds ~+6 dB of heavy rain) - and open and louder at the window or
    // the skylight (~-6 to -8 dB). Wind, drips and night sounds stay low (~-26 dB). LOW -6 dB, HIGH +5 dB.
    // [rain73] fog damps the distant one-shots (-6 dB at thick fog); planes and the loudspeaker stay away in fog (below)
    const float master = user * (lvl >= 2 ? 2.0f : 1.0f) * 0.08f * (1.0f + close) * (1.0f - 0.5f * w.fog);
    const float beds   = user * lg;
    // wetness: what drips after the rain stops (~2 min)
    wet = w.rain > wet ? w.rain : wet * (dt > 0.0f ? expf(-dt / 120.0f) : 1.0f);
    const float night = w.key[0] + 0.5f * w.key[4];
    const float dayk  = w.key[1] + w.key[2] + 0.6f * w.key[3];
    // home (muffled, _h) and window (open) gains per bed at full rain / storm / wind; crossfaded with the view
    static const float gHome[6] = {0.75f, 0.55f, 0.50f, 0.13f, 0.10f, 0.10f};
    static const float gWin[6]  = {1.00f, 1.00f, 0.90f, 0.30f, 0.30f, 0.25f};
    // [rain73] the three rain layers follow the continuous intensity: a drizzle is a gentle patter, a storm heavy drumming
    const float I_ = w.intensity;
    const float lv[6] = {
        sqrtf(w.rain) * (0.45f + 0.55f * I_),                      // rain on the roof and the skylight: soft drumming -> heavy (sqrt: a drizzle is heard)
        sqrtf(w.rain) * (0.55f + 0.45f * I_),                      // patter on the window glass
        w.rain * (0.20f + 0.80f * I_ * I_),                        // the wide wash of rain outside: grows fastest at the heavy end
        wet * (1.0f - w.rain),                                     // dripping after it
        0.40f + 0.25f * w.overcast + 0.35f * w.storm,              // wind
        (night > 1.0f ? 1.0f : night) * (1.0f - w.rain),           // crickets
    };
    for (int i = 0; i < 6; i++) {
        if (!L[i].h) {
            L[i].h  = S_RegisterSound(va("sound/menu/amb/%s.wav", L[i].name), qfalse, qfalse);
            L[i].hh = S_RegisterSound(va("sound/menu/amb/%s_h.wav", L[i].name), qfalse, qfalse);
        }
        // the room hears the muffled version, the window the open one: crossfaded with the view; window rain x2 (QA mix: -17 dB)
        static const vec3_t zero = {0, 0, 0};
        float       vw = lv[i] * beds * gWin[i] * close, vh = lv[i] * beds * gHome[i] * (1.0f - close);
        vw = vw > 1.0f ? 1.0f : vw;
        vh = vh > 1.0f ? 1.0f : vh;
        if (L[i].h && vw > 0.002f) {
            S_AddLoopingSound(zero, zero, L[i].h, vw, -1.0f, -1.0f, 1.0f, 1 /* LOOPSOUND_FLAG_NO_PAN: centred, not spatialized */);
            s_wxAmbLoops = true;
        }
        if (L[i].hh && vh > 0.002f) {
            S_AddLoopingSound(zero, zero, L[i].hh, vh, -1.0f, -1.0f, 1.0f, 1);
            s_wxAmbLoops = true;
        }
    }
    if (dbg && now - lastDbg > 2000) {
        lastDbg = now;
        Com_Printf("^~^~^ WXAMB loops roof %.3f glass %.3f heavy %.3f drips %.3f wind %.3f night %.3f | close %.2f master %.2f\n",
                   lv[0] * beds * gHome[0], lv[1] * beds * gHome[1], lv[2] * beds * gHome[2], lv[3] * beds * gHome[3], lv[4] * beds * gHome[4],
                   lv[5] * beds * gHome[5], close, master);
    }
    const char *test = Cvar_VariableString("ui_wxAmbTest");           // QA: play a named one-shot now (logged with ui_wxDebug)
    if (test[0]) {
        const str t = test;
        Cvar_Set("ui_wxAmbTest", "");
        s_wxOneUntil = 0;
        WxAmbPlay(t.c_str(), 0.3f * master, true);
    }
    // one-shots, each on its own random clock
    const bool calm = w.storm < 0.3f;
    if (!nextBird) {
        nextBird = now + (int)WxRand(4000, 12000);
        nextGust = now + (int)WxRand(15000, 40000);
        nextDog = now + (int)WxRand(60000, 180000);
        nextTrain = now + (int)WxRand(150000, 420000);
        nextOwl = now + (int)WxRand(30000, 90000);
        nextPA = now + (int)WxRand(120000, 300000);
    }
    if (now >= nextBird) {
        nextBird = now + (int)WxRand(5000, 16000);
        if (dayk > 0.5f && w.rain < 0.3f) {
            WxAmbPlay(va("wx_birds%d", 1 + rand() % 6), (0.15f + 0.15f * close) * master * dayk * (1.0f - w.overcast * 0.5f), dbg);
        }
    }
    if (now >= nextGust) {
        nextGust = now + (int)WxRand(18000, 55000) * (w.storm > 0.5f ? 0.5f : 1.0f);
        if (w.overcast > 0.3f || rand() % 3 == 0) {
            WxAmbPlay(va("wx_gust%d", 1 + rand() % 4), (0.18f + 0.30f * w.storm) * master, dbg);
        }
    }
    if (now >= nextDog) {
        nextDog = now + (int)WxRand(120000, 360000);
        if (calm) {
            WxAmbPlay(va("wx_dog%d", 1 + rand() % 3), 0.11f * master, dbg);
        }
    }
    if (now >= nextTrain) {
        nextTrain = now + (int)WxRand(300000, 720000);
        if (calm) {
            WxAmbPlay(rand() % 3 ? "wx_train" : "wx_whistle", 0.11f * master, dbg);
        }
    }
    if (now >= nextOwl) {
        nextOwl = now + (int)WxRand(60000, 180000);
        if (night > 0.6f && w.rain < 0.3f) {
            WxAmbPlay("wx_owl", 0.13f * master, dbg);
        }
    }
    // a tank through the streets out of sight, and soldiers talking in the street below - never over the loudspeaker or each other
    static int nextTank = 0, nextChat = 0, busyUntil = 0, lastChat = 0;
    if (!nextTank) {
        nextTank = now + (int)WxRand(180000, 420000);
        nextChat = now + (int)WxRand(60000, 150000);
    }
    if (now >= nextTank) {
        nextTank = now + (int)WxRand(300000, 720000);
        if (w.storm < 0.5f) {
            WxAmbPlay(rand() & 1 ? "wx_tank1" : "wx_tank2", 0.13f * master * (1.0f - 0.4f * w.rain), dbg);
        }
    }
    if (now >= nextChat && now >= busyUntil) {
        nextChat = now + (int)WxRand(150000, 360000);
        if (w.rain < 0.3f && w.storm < 0.3f) {
            int n = 1 + rand() % 6;
            if (n == lastChat) {
                n = n % 6 + 1;
            }
            lastChat  = n;
            busyUntil = now + 16000;
            WxAmbPlay(va("wx_chat%d", n), 0.24f * master, dbg);
        }
    }
    // a German loudspeaker announcement across the town (the game's own m2l2 base PA lines): rarely, by day, never in a storm
    if (now >= nextPA) {
        nextPA = now + (int)WxRand(240000, 540000);
        if (night < 0.5f && calm && w.fog < 0.4f && w.flash < 0.01f && now >= busyUntil) {
            busyUntil = now + 13000;
            WxAmbPlay(va("wx_pa%d", 1 + rand() % 4), 0.10f * master, dbg);
        }
    }
    // the church bell strikes the hour (07-21 h): the hour's count, gently, 2.8 s apart
    const int hr = (int)floorf(w.hour + 1e-4f);
    if (bellHour < 0) {
        bellHour = hr;           // no strike for the hour the menu opened in
    } else if (hr != bellHour) {
        bellHour = hr;
        if (hr >= 7 && hr <= 21) {
            bellLeft = hr % 12 ? hr % 12 : 12;
            bellNext = now + 400;
        }
    }
    if (bellLeft > 0 && now >= bellNext) {
        bellLeft--;
        bellNext = now + 2800;
        WxAmbPlay("wx_bell", 0.15f * master * (1.0f - 0.4f * w.rain), dbg);
    }
    WxPlanes(w, now, master, dbg);
    for (int i = 0; i < 6; i++) {
        if (s_wxQ[i].name[0] && now >= s_wxQ[i].at) {
            s_wxOneUntil = 0;                  // a pass the picture shows always has its sound (it then holds the others off)
            WxAmbPlay(s_wxQ[i].name, s_wxQ[i].vol, dbg);
            s_wxQ[i].name[0] = 0;
        }
    }
}

// called every client frame: when the attic stopped drawing (another menu, the console's full screen) its loops must stop too
void UI_SceneAmbienceTick(void)
{
    if (s_wxAmbLoops && clc.state != CA_ACTIVE && Sys_Milliseconds() - s_wxAmbDrawn > 300) {
        S_ClearLoopingSounds();
        s_wxAmbLoops = false;
    }
}

static void WxEntityColor(const wxState_t& w, int role, int key, byte *rgba)
{
    float r = 1, g = 1, b = 1, a = 1;
    switch (role) {
    case 1: {                                                  // sky <key>: additive, its weight; cloud cover hides it
        const float k = w.key[key] * (1.0f - 0.92f * w.overcast);
        r = g = b = k;
        break;
    }
    case 2: {                                                  // cloud deck: blended over the sky, lit by the daylight
        a = w.overcast;
        const float l = (0.18f + 0.82f * w.daylight) * (1.0f - 0.42f * w.rain - 0.22f * w.storm) + 0.2f * w.flash;   // rain and storm decks run darker
        r = l * (0.92f + 0.08f * w.key[3]);
        g = l * 0.94f;
        b = l * (0.98f + 0.04f * w.key[0]);
        break;
    }
    case 7:                                                    // aircraft: lit by the outside light like the town
    case 3:                                                    // tint: the outside light
        r = w.tint[0], g = w.tint[1], b = w.tint[2];
        break;
    case 4: {                                                  // lit windows: night-ness
        const float k = w.key[0] + 0.55f * w.key[4] + 0.25f * w.overcast * (1.0f - w.key[2]);
        r = g = b = k > 1.0f ? 1.0f : k;
        break;
    }
    case 5:                                                    // rain
        a = w.rain;
        r = g = b = 0.45f + 0.55f * w.daylight + 0.5f * w.flash;
        break;
    case 6:                                                    // flash
        r = g = b = 0.45f * w.flash;
        break;
    case 8: {                                                  // [rain73] fog bank <weight %>: alpha = fog x the card's depth weight;
        // grey lit by the daylight and the outside tint, lit up by a lightning strike, a faint warm glow from the lit windows at night
        a = w.fog * (float)key / 100.0f;
        const float l = (0.16f + 0.52f * w.daylight) * (1.0f - 0.25f * w.storm);     // [rain73 v2] the overcast sky's grey (QA: read as white glass)
        const float glow = 0.10f * w.key[0];
        r = l * (0.55f + 0.45f * w.tint[0]) + glow * 1.0f + 0.55f * w.flash;
        g = l * (0.55f + 0.45f * w.tint[1]) + glow * 0.75f + 0.55f * w.flash;
        b = l * (0.58f + 0.45f * w.tint[2]) + glow * 0.45f + 0.60f * w.flash;
        break;
    }
    }
    rgba[0] = (byte)(255.0f * (r < 0 ? 0 : (r > 1 ? 1 : r)));
    rgba[1] = (byte)(255.0f * (g < 0 ? 0 : (g > 1 ? 1 : g)));
    rgba[2] = (byte)(255.0f * (b < 0 ? 0 : (b > 1 ? 1 : b)));
    rgba[3] = (byte)(255.0f * (a < 0 ? 0 : (a > 1 ? 1 : a)));
}

// bumped after every renderer restart (vid_restart): the cached model handles of every Scene3D are stale then and must be registered again
static int s_sceneRendererEpoch = 0;

/*
[HZM menuload 2026-11-10] EVERY ROOM PRESENT BEFORE IT IS SEEN
Every Scene3D (the attic, the MP room, the war map, records, medals, the bench ...) used to register its models in
its own first Draw: the whole attic in ONE frame (10.8 s frozen after a map load, 9 s at boot), the actors 45
frames later ("load lazily"), a stage prop when its animation first asked for it, and another room's models only
when that room was first entered - so characters and props popped in after the camera arrived.
Now a scene that has anything unregistered draws the loading veil instead of itself and registers, ~50 ms of
models a frame, its own models first and then those of EVERY other Scene3D (all urc menus are built at UI start),
including all actors, choice-group members and stage props. It is revealed (veil fades out) only when nothing
is left, so no frame ever shows a room with a missing actor or prop, and a room entered later has nothing to
load. The screen stays live with a progress bar (uiwinman.cpp) instead of freezing. With the renderer keeping
the menu's textures over a map load (r_hzmKeepMenuImages) and a disconnect keeping the registration
(cl_menuKeepRenderer), the work left after a game is model / shader parsing only.
r_hzmPreload is paused while menu models register: the shader-preload learner otherwise wrote the menu's ~150
shaders into the map's hzm_preload list, adding ~12 s to that map's next load (measured 2233 -> 13973 ms).
One line per load: ^~^~^ MENULOAD ready why=<boot|menu|disconnect> ms=<from the start> models=<registered> ...
*/
static class UIScene3D *s_allScenes[256];
static int              s_numScenes;
static int              s_loadMark = 1;          // 1 = from engine start (boot)
static const char      *s_loadWhy  = "boot";
static int              s_loadModels, s_loadRegMs, s_loadFrames;
static float            s_loadProgress = -1.0f;  // < 0 = no loading bar

float UI_SceneLoadProgress(void)
{
    return s_loadProgress;
}

void UI_SceneLoadMark(const char *why)
{
    s_loadMark   = Sys_Milliseconds();
    s_loadWhy    = why;
    s_loadModels = s_loadRegMs = s_loadFrames = 0;
}

static void SceneHzpPause(bool pause)
{
    static char saved[32];
    static bool paused = false;

    if (pause && !paused) {
        Q_strncpyz(saved, Cvar_VariableString("r_hzmPreload"), sizeof(saved));
        if (saved[0] && atoi(saved)) {
            Cvar_Set("r_hzmPreload", "0");
            paused = true;
        }
    } else if (!pause && paused) {
        Cvar_Set("r_hzmPreload", saved);
        paused = false;
    }
}
void       UI_SceneRendererRestart(void)
{
    s_sceneRendererEpoch++;
    extern bool s_sceneBgPending;
    s_sceneBgPending = true; // every room has to register again: the ones not on screen in the background
}

/*
[rain73] DYNAMIC RAIN in the menu scene (stages 2 + 3 of docs/proposals/rain73_2026-11-10/PLAN.md). Gated to scenes that carry the
weather layers (m_hasWx) and to the menu (never in a game: the cgame owns the scene there). Everything is drawn as polys into the
scene being rendered (RE_AddPolyToScene, GL2 r_maxpolys 131072), no allocation per frame:
  * FALLING RAIN (stage 3): persistent streaks in two boxes OUTDOORS only - beyond the gable wall (x > 362) and clear of the
    attic's wing (y > -18), and above the roof plane over the skylight. Count follows the intensity I, the slant follows the wind,
    a lightning strike lights them. Billboards along their fall, nearer = longer and fainter.
  * DROPS ON THE GLASS (stage 2): a small simulation per pane (the gable pane, the skylight), in the pane's own plane: drops land at
    a rate set by I, grow, merge when they touch, and RUN DOWN the pane's fall line once heavy enough (the skylight's runs follow its
    slope), leaving a wet trail that fades; when the rain stops nothing new lands and the glass slowly dries.
Shaders (content, hzm_wxrain73.shader): hzm_wx_streak, hzm_wx_glassdrop, hzm_wx_glasstrail - rgbGen / alphaGen vertex.
QA: ui_wxRainParts 0 switches both off (the content's static sheets / drops are retired in the rain73 urcs).
*/
struct wxPane_t {
    vec3_t org, u, v, n;   // origin (top-left, outside face), u across, v DOWN the fall line, n outward; u/v in game units
    float  w, h;           // extent along u / v
    float  slope;          // 1 = vertical glass, ~0.4 = the skylight (gravity along the pane is weaker)
};
struct wxDrop_t {
    float x, y, r, vy, life;
    int   trail;            // 1 = a wet-trail bead (fades), 0 = a drop
};
#define WX_MAXDROPS 360
#define WX_MAXSTREAK 1600
static wxPane_t s_wxPanes[2];
static wxDrop_t s_wxDrops[2][WX_MAXDROPS];
static int      s_wxNDrops[2];
static float    s_wxStreak[WX_MAXSTREAK][4];          // x y z, phase
static bool     s_wxRainInit = false;
static qhandle_t s_wxShStreak, s_wxShDrop, s_wxShTrail, s_wxShDrop2, s_wxShDrop3, s_wxShSkyDrop;
static int      s_wxRainEpoch = -1;

static float WxFrand(void) { return (rand() & 32767) / 32767.0f; }

static void WxRainInit(void)
{
    // the gable pane (gen_window_view: window67.json, the drops quad just outside the mullions at x 360.6)
    wxPane_t& g = s_wxPanes[0];
    VectorSet(g.org, 360.9f, 251.4f, 109.6f);
    VectorSet(g.u, 0, -1, 0);
    VectorSet(g.v, 0, 0, -1);
    VectorSet(g.n, 1, 0, 0);
    g.w = 82.8f, g.h = 51.2f, g.slope = 1.0f;
    // the skylight (SKY_CORNERS, game units): high edge y 128.6 z 168.2 -> low edge y 175.9 z 146.2; outward normal (0, .42, .91)
    wxPane_t& s = s_wxPanes[1];
    VectorSet(s.n, 0.0f, 0.4205f, 0.9073f);
    VectorSet(s.org, 232.05f + 0.0f, 128.6f + 0.4205f * 1.2f, 168.2f + 0.9073f * 1.2f);
    VectorSet(s.u, -1, 0, 0);
    {
        vec3_t d = {0.0f, 175.9f - 128.6f, 146.2f - 168.2f};
        VectorNormalize(d);
        VectorCopy(d, s.v);
    }
    s.w = 58.8f, s.h = 52.2f, s.slope = 0.42f;
    s_wxNDrops[0] = s_wxNDrops[1] = 0;
    for (int i = 0; i < WX_MAXSTREAK; i++) {
        s_wxStreak[i][0] = WxFrand();
        s_wxStreak[i][1] = WxFrand();
        s_wxStreak[i][2] = WxFrand();
        s_wxStreak[i][3] = WxFrand();
    }
    s_wxRainInit = true;
}

static void WxPanePoint(const wxPane_t& p, float x, float y, float lift, vec3_t out)
{
    for (int k = 0; k < 3; k++) {
        out[k] = p.org[k] + p.u[k] * x + p.v[k] * y + p.n[k] * lift;
    }
}

static void WxQuad(qhandle_t sh, const vec3_t c, const vec3_t a, const vec3_t b, const byte *rgba)
{
    polyVert_t v[4];
    for (int k = 0; k < 3; k++) {
        v[0].xyz[k] = c[k] - a[k] - b[k];
        v[1].xyz[k] = c[k] + a[k] - b[k];
        v[2].xyz[k] = c[k] + a[k] + b[k];
        v[3].xyz[k] = c[k] - a[k] + b[k];
    }
    v[0].st[0] = 0, v[0].st[1] = 1;
    v[1].st[0] = 1, v[1].st[1] = 1;
    v[2].st[0] = 1, v[2].st[1] = 0;
    v[3].st[0] = 0, v[3].st[1] = 0;
    for (int i = 0; i < 4; i++) {
        memcpy(v[i].modulate, rgba, 4);
    }
    re.AddPolyToScene(sh, 4, v, 1);
}

static void WxRainDraw(const wxState_t& w, const vec3_t vieworg, float dt)
{
    if (Cvar_VariableString("ui_wxRainParts")[0] && !Cvar_VariableIntegerValue("ui_wxRainParts")) {
        return;
    }
    if (!s_wxRainInit) {
        WxRainInit();
    }
    if (s_wxRainEpoch != s_sceneRendererEpoch) {          // (a vid_restart frees the shader handles)
        s_wxRainEpoch = s_sceneRendererEpoch;
        s_wxShStreak  = re.RegisterShader("hzm_wx_streak");
        s_wxShDrop    = re.RegisterShader("hzm_wx_glassdrop");
        s_wxShTrail   = re.RegisterShader("hzm_wx_glasstrail");
        s_wxShDrop2   = re.RegisterShader("hzm_wx_glassdrop2");
        s_wxShDrop3   = re.RegisterShader("hzm_wx_glassdrop3");
        s_wxShSkyDrop = re.RegisterShader("hzm_wx_skydrop");
    }
    dt = dt < 0.0f ? 0.0f : (dt > 0.1f ? 0.1f : dt);
    const float I    = w.intensity;
    const float wind = 0.12f + 0.55f * I + 0.25f * w.storm;            // slant (fraction of the fall speed, along +y)
    const float lit  = 0.40f + 0.55f * w.daylight + 0.9f * w.flash;
    // ---------------------------------------------------------------- falling rain (stage 3)
    if (I > 0.02f && s_wxShStreak) {
        const int   nG  = (int)(1200.0f * powf(I, 0.8f));
        const int   nS  = (int)(380.0f * powf(I, 0.8f));
        const float fall = 470.0f;                                       // ~9 m/s at 52.5 u/m
        for (int i = 0; i < nG + nS && i < WX_MAXSTREAK; i++) {
            float *s = s_wxStreak[i];
            s[2] -= dt * fall / (i < nG ? 700.0f : 420.0f);
            s[1] += dt * fall * wind / (i < nG ? 640.0f : 280.0f);
            if (s[2] < 0.0f) {
                s[2] += 1.0f, s[0] = WxFrand();
            }
            if (s[1] > 1.0f) {
                s[1] -= 1.0f;
            }
            vec3_t p;
            if (i < nG) {      // the gable box: x 362..1300 (nearer is denser), y -18..470, z -300..400
                const float d = s[0] * s[0];
                VectorSet(p, 362.0f + 938.0f * d, -18.0f + 488.0f * s[1], -300.0f + 700.0f * s[2]);
            } else {           // over the skylight: x 140..265, y 95..210, z from the roof plane + 3 up to +420
                const float y  = 95.0f + 115.0f * s[1];
                const float rz = 146.2f + (175.9f - y) * (22.0f / 47.3f) + 3.0f;
                VectorSet(p, 140.0f + 125.0f * s[0], y, rz + 420.0f * s[2]);
            }
            vec3_t vel = {0.0f, wind, -1.0f};
            VectorNormalize(vel);
            vec3_t toEye;
            VectorSubtract(vieworg, p, toEye);
            const float dist = VectorNormalize(toEye);
            vec3_t side;
            CrossProduct(vel, toEye, side);
            VectorNormalize(side);
            const float var = 0.55f + 0.9f * s[3];                       // [rain73 v2] each streak its own length / weight (less regular)
            const bool  over = i >= nG;                                   // over the skylight: seen from BELOW, the fall is foreshortened
            const float len = (4.0f + 0.009f * dist) * var * (over ? 0.30f : 1.0f);   // [rain73 v3] (LOOK UP QA: long straight lines)
            const float wid = 0.08f + 0.0009f * dist;                     // thinner (QA)
            vec3_t a, b;
            VectorScale(side, wid, a);
            VectorScale(vel, len, b);
            const float al = (0.08f + 0.26f * I) * (0.6f + 0.5f * (1.0f - s[3])) * (dist < 60.0f ? dist / 60.0f : 1.0f) * (over ? 0.55f : 1.0f);
            byte c[4] = {(byte)(255.0f * (lit > 1 ? 1 : lit) * 0.86f), (byte)(255.0f * (lit > 1 ? 1 : lit) * 0.90f),
                         (byte)(255.0f * (lit > 1 ? 1 : lit)), (byte)(255.0f * (al > 1 ? 1 : al))};
            WxQuad(s_wxShStreak, p, a, b, c);
        }
    }
    // ---------------------------------------------------------------- drops on the glass (stage 2)
    if (!s_wxShDrop) {
        return;
    }
    for (int pi = 0; pi < 2; pi++) {
        const wxPane_t& pn = s_wxPanes[pi];
        wxDrop_t       *D  = s_wxDrops[pi];
        int&            n  = s_wxNDrops[pi];
        // land: up to ~45 a second on the pane at a storm's peak
        float land = dt * 70.0f * I * I * (pi ? 1.3f : 1.0f);
        // [rain73 v3] drops and trail beads have their own budgets (QA: on the skylight the trails filled the array and nothing new landed)
        int nDrops = 0, nTrail = 0;
        for (int i = 0; i < n; i++) {
            (D[i].trail ? nTrail : nDrops)++;
        }
        while (land > 0.0f && nDrops < 200 && n < WX_MAXDROPS - 8) {
            nDrops++;
            if (land < 1.0f && WxFrand() > land) {
                break;
            }
            land -= 1.0f;
            wxDrop_t& d = D[n++];
            d.x = WxFrand() * pn.w, d.y = WxFrand() * pn.h;
            d.r = (0.16f + 0.26f * WxFrand() * WxFrand() + 0.06f * WxFrand()) * (pi ? 0.62f : 1.0f), d.vy = 0.0f, d.life = 1.0f, d.trail = 0;   // the skylight's beads are seen closer   // [rain73 v3] 3-9 px at 1080p: visible, varied
        }
        // grow (fine spray), run, trail, dry
        const float runAt = pi ? 0.80f : 0.62f;                          // a drop runs once heavier than this (the skylight's grip is longer)
        for (int i = 0; i < n; i++) {
            wxDrop_t& d = D[i];
            if (d.trail) {
                d.life -= dt / (6.0f + 4.0f * I);
                continue;
            }
            d.r += dt * 0.05f * I * WxFrand();
            if (I < 0.02f) {
                d.r -= dt * 0.008f;                                      // drying
            }
            if (d.r > runAt) {
                d.vy += dt * (14.0f * pn.slope) * (d.r / runAt);
                d.vy  = d.vy > 18.0f * pn.slope ? 18.0f * pn.slope : d.vy;
                const float y0 = d.y;
                d.y += d.vy * dt;
                d.x += (WxFrand() - 0.5f) * dt * 2.0f;                     // a little wander
                d.r -= dt * 0.035f;                                      // it leaves water behind
                if (n < WX_MAXDROPS && nTrail < 140 && (int)(y0 / 0.6f) != (int)(d.y / 0.6f)) {
                    nTrail++;
                    wxDrop_t& tr = D[n++];
                    tr.x = d.x, tr.y = y0, tr.r = d.r * 0.30f, tr.vy = 0.0f, tr.life = 1.0f, tr.trail = 1;
                }
            }
        }
        // merge (a running drop swallows what it touches) and cull the dead / fallen off
        for (int i = 0; i < n; i++) {
            wxDrop_t& a = D[i];
            if (a.trail || a.r <= 0.0f) {
                continue;
            }
            for (int j = i + 1; j < n; j++) {
                wxDrop_t& b = D[j];
                if (b.trail || b.r <= 0.0f) {
                    continue;
                }
                const float dx = a.x - b.x, dy = a.y - b.y, rr = a.r + b.r;
                if (dx * dx + dy * dy < rr * rr * 0.6f) {
                    wxDrop_t& big = a.r >= b.r ? a : b;
                    wxDrop_t& sm  = a.r >= b.r ? b : a;
                    big.r = sqrtf(big.r * big.r + sm.r * sm.r);
                    big.vy = big.vy > sm.vy ? big.vy : sm.vy;
                    sm.r = 0.0f;
                }
            }
        }
        int k = 0;
        for (int i = 0; i < n; i++) {
            const wxDrop_t& d = D[i];
            if ((d.trail && d.life > 0.0f) || (!d.trail && d.r > 0.03f && d.y < pn.h + 1.0f)) {
                D[k++] = d;
            }
        }
        n = k;
        // draw: a lens sprite per drop (dark up the pane, light down it), trails as faint beads
        for (int i = 0; i < n; i++) {
            const wxDrop_t& d = D[i];
            vec3_t c, a, b;
            const float run = d.trail ? 0.0f : (d.vy > 0.0f ? (d.vy / (4.0f * pn.slope) > 2.5f ? 2.5f : d.vy / (4.0f * pn.slope)) : 0.0f);
            const float rx = d.trail ? d.r * 0.8f : d.r * (1.0f - 0.18f * run);
            const float ry = d.trail ? d.r * 1.6f : d.r * (1.0f + 0.15f + 0.9f * run);      // [rain73 v2] a running drop stretches up the pane
            WxPanePoint(pn, d.x, d.y - (ry - d.r), 0.25f, c);                              // (its head stays where the drop is)
            VectorScale(pn.u, rx, a);
            VectorScale(pn.v, -ry, b);                                  // texture v up = up the pane
            const float al = (d.trail ? 0.38f * d.life : 0.72f) * (pi ? 1.0f : 1.0f);       // [rain73 v3] the skylight's drops against the cloud
            const float l  = (0.55f + 0.45f * w.daylight + 0.6f * w.flash) * (pi ? 1.05f : 1.0f);
            byte col[4] = {(byte)(255.0f * (l > 1 ? 1 : l)), (byte)(255.0f * (l > 1 ? 1 : l)), (byte)(255.0f * (l > 1 ? 1 : l)), (byte)(255.0f * al)};
            const int shape = (int)(d.x * 7.31f + d.r * 113.0f) % 3;
            const qhandle_t dsh = d.trail ? s_wxShTrail : (run > 0.6f && s_wxShDrop3 ? s_wxShDrop3 : (shape != 0 && s_wxShDrop2 ? s_wxShDrop2 : s_wxShDrop));
            WxQuad((pi && !d.trail && run < 0.6f && shape != 1 && s_wxShSkyDrop) ? s_wxShSkyDrop : dsh, c, a, b, col);      // [rain73 v3] the skylight's beads have body
        }
    }
}

class UIScene3D : public UIWidget
{
    struct animPlay_t {
        str   alts;
        float t0;
        bool  loop;
        float rate;
    };
    // ---- staged actors (actorstage / actorcycle / actorprop): a model stands at a fixed spot and loops animation cycles; no walking ----
    struct stageCycle_t {
        float weight, tmin, tmax;
        str   seq;             // comma list: 'a|alt' once, 'b|alt~' looped for the rest of the cycle
    };
    struct stageProp_t {
        str       model, tag, when;   // when: attached only while the playing animation alias contains this text ('' = always)
        float     xf[7];
        qhandle_t handle;
    };
    struct stage_t {
        float pos[2], yaw;
        str   idle;
        float idleMin, idleMax;
        Container<stageCycle_t *> cycles;
        Container<stageProp_t *>  props;
        int   state, tok, cyc;
        float clock, timer, total, cycT0, seqT0;
        unsigned rng;
        animPlay_t cur, prev;
        float blendT0;
    };
    struct sceneModel_t {
        stage_t  *stage;
        str       name;
        qhandle_t handle;
        vec3_t    origin;
        float     yaw;
        str       anim;      // optional: loop this TIKI animation (actors)
        str       hide;      // optional: comma list of surface names to nodraw (helmet indoors)
        str       group;     // optional: models sharing a group name are alternatives - ONE is chosen at random when the world first draws (actor coin flip)
        bool      off;
        int       animStart;
        // [v1.10.62 gramophone] runtime overrides set by scenemodelanim / scenemodelhide (globalwidgetcommand <scene> ...)
        bool      hidden;    // scenemodelhide: not drawn (still registered, so showing it again does not hitch); separate from the choice-group `off`
        str       ovSeq;     // scenemodelanim: comma list of anims played in order, each once; the LAST one loops (or holds with `once`). '' = the urc anim
        bool      ovOnce;    // hold the last frame of the last anim instead of looping it
        float     ovOffset;  // seconds into the sequence at the restart (e.g. a groove position along a long `play` anim)
        int       ovStart;   // uid.time of the restart
        // [v1.10.66] scenemodelcvar: drawn only while a cvar holds a value (the gramophone's 3D sleeve / record of the playing track)
        str       gateCvar;
        str       gateVal;
        int       wxRole;    // [v1.10.67] scenewx: 0 none, 1 sky, 2 cloud, 3 tint, 4 lights, 5 rain, 6 flash, 7 plane, 8 fog [rain73]
        int       wxKey;
        // [joincards 2026-11-16] scenemodellook: the model is drawn as the player's WORN coop character (uniform, helmet, gloves) -
        // lookFmt is a printf pattern taking the uniform's base name (models/human/hzm_menu/cards/%s.tik: the card player's anims
        // on that uniform's body); the urc model is the fallback whenever the derived one does not load
        str       lookFmt;
        str       lookKey;          // the cvar values the look below was resolved from ('' = not resolved yet)
        qhandle_t lookHandle;       // 0 = not registered yet, -1 = failed (the urc model draws)
        qhandle_t lookHelm;         // 0 = none
        int       lookGlove;        // hand-surface skin index (0 = bare hands)
    };
    struct sceneHot_t {
        str    name;
        vec3_t pos;
        float  radius;
        str    command;
        str    caption;
        int    stop;                   // optional: the hotspot is live only while cvar ui_atcStop == stop (-1 = always)
        str    widget;                 // optional: name of a sibling Button that is re-framed to this hotspot every frame (mouse / keyboard / pad focus all work on it)
        SafePtr<UIWidget> w;
        float  glow;                   // 0..1 hover light, faded smoothly (~0.2 s) toward 1 while hovered / focused
        float  box[4];                 // optional hit box (scenehotbox): centre offset x y and half size w h, in pixels at 1080 px screen height (scaled with the screen); box[2] == 0 = the square of `radius`
        // [v1.10.63] scenehotfx: while this hotspot is hovered / focused, a sound repeats every fxPeriod s, one model plays fxAnim,
        // one model is shown and another hidden (the attic projector: reels turn, the clatter runs, the lamp-lit body replaces the dark one)
        str    fxSound, fxAnimModel, fxAnim, fxShow, fxHide;
        float  fxPeriod;
        bool   fxOn;
        int    fxNext;
    };
    struct sceneLabel_t {
        str               widget;            // a sibling Label re-framed every frame to the projected rectangle of a 3D board (the chalkboard under the MEDAL OF HONOR sign)
        vec3_t            c;
        float             hw, hh;           // half extents: hw along world Y, hh along world Z
        SafePtr<UIWidget> w;
    };
    struct sceneLight_t {
        vec3_t org;
        float  radius;
        vec3_t color;
    };
    struct cam_t {
        vec3_t org;
        vec3_t ang;
        float  fov;
    };

    Container<sceneModel_t *> m_models;
    Container<sceneHot_t *>   m_hots;
    Container<sceneLight_t *> m_lights;
    Container<sceneLabel_t *> m_labels;
    int                       m_glowLast;
    int                       m_drawn;
    cam_t                     m_cur, m_from, m_to, m_home, m_ret;
    bool                      m_retSet;
    int                       m_flyStart;
    float                     m_flyDur;
    bool                      m_flying;
    bool                      m_root;      // the scene is the main menu itself (sceneroot): ESC at the shelf flies home through UI_SceneEscape()
    bool                      m_leaveSoft; // [HZM mpui] sceneleave 1: no veil dip on the way back (the covering menu showed the same room)
    bool                      m_leaving;   // sceneleave: a flat menu is about to open over the scene; fly back as soon as it is shown again
    bool                      m_snap;      // a fly just ended: with keyboard / pad navigation active, put the cursor on the first live hotspot so the D-pad has somewhere to start
    int                       m_lastDraw;
    int                       m_hover;
    // [v1.10.63] scenepeek: a hotspot outside the home view (the attic's rifle rack on the right wall) - hovering / focusing it, or its
    // screen-edge cue, turns the camera to m_peek; moving the cursor back into the left 40 % of the screen, or onto another hotspot, turns it home
    str                       m_peekHot;
    cam_t                     m_peek;
    float                     m_peekSecs;
    bool                      m_peeked;
    bool                      m_peekArm;
    int                       m_peekCvar;  // last ui_scene_peek written (-1 = never): a fly elsewhere (SceneFly) clears m_peeked outside the per-frame block

    // ---- actor life director (ui_atticActorLife): the choice-group "actor1" model walks a round of stations on the attic floor, each with a stock animation ----
    struct dirStation_t {
        str   name;
        float yaw, tmin, tmax;
        int   n;
        float wp[10][2];       // path from the hub to the station position (last point)
        str   seq;             // comma list: "a|alt" once, "b|alt~" looped for the rest of the stay
    };
    Container<dirStation_t *> m_stations;
    bool   m_dirOn;
    int    m_rendEpoch;          // s_sceneRendererEpoch the model handles were registered under
    float  m_hub[3];
    float  m_speed;
    float  m_turnRate;
    str    m_idleAlts, m_walkAlts, m_breakAlts;
    float  m_breakMin, m_breakMax;
    // runtime
    int    m_dState;           // 0 start, 1 wait, 2 walk, 3 turn to the station yaw, 4 station sequence
    float  m_dTimer, m_dPos[2], m_dYaw, m_dTargetYaw, m_aClock;
    int    m_dAt;              // station index the actor stands at (-1 = hub)
    int    m_dNext;
    int    m_bag[16], m_bagN, m_lastStation;
    float  m_path[40][2];
    int    m_pathN, m_pathI;
    int    m_seqTok;
    float  m_seqT0, m_seqTotal;
    float  m_stClock0;          // director clock when the station sequence began (the stay is measured from here)
    unsigned m_rng;
    animPlay_t m_aCur, m_aPrev;
    float      m_blendT0;
    int        m_dirLast;
    int        m_dirFrame;
    int        m_stageLast;
    int        m_readyEpoch;   // [menuload] s_sceneRendererEpoch every model of this scene was registered under (-1 = not yet)
    bool       m_loadVeil;     // [menuload] this scene drew the loading veil: fade it out when the last model is in

public:
    CLASS_PROTOTYPE(UIScene3D);

    UIScene3D();
    ~UIScene3D();
    void CheckEpoch();
    int  RegisterPending(int deadline, int *done);
    friend void UI_SceneLoadMark(const char *why);
    void SceneModel(Event *ev);
    void SceneCam(Event *ev);
    void SceneFly(Event *ev);
    void SceneReturn(Event *ev);
    void SceneBack(Event *ev);
    friend bool UI_SceneEscape(void);
    void SceneRoot(Event *ev);
    void SceneLeave(Event *ev);
    void ActorHub(Event *ev);
    void ActorStation(Event *ev);
    void ActorBreak(Event *ev);
    void ActorStage(Event *ev);
    void ActorCycle(Event *ev);
    void ActorProp(Event *ev);
    void StageUpdate(sceneModel_t *m, dtiki_t *tiki, float dt);
    void StageSetAnim(stage_t *s, const str& alts, bool loop, float rate);
    float StageRand(stage_t *s, float a, float b);
    float DirRand(float a, float b);
    void  DirSetAnim(const str& alts, bool loop, float rate);
    void  DirPickNext();
    void  DirUpdate(dtiki_t *tiki, float dt);
    int   DirResolve(dtiki_t *tiki, const str& alts);
    float DirAnimTime(dtiki_t *tiki, const str& alts, float clockNow, const animPlay_t& a, bool *looped);
    bool TryEscape();
    static UIScene3D *s_rootScene;
    static int        s_rootDrawn;
    void SceneHot(Event *ev);
    void SceneLabel(Event *ev);
    void SceneHotBox(Event *ev);
    void SceneHotFx(Event *ev);
    void ScenePeek(Event *ev);
    void HotFxApply(sceneHot_t *h, bool on);
    void SceneLight(Event *ev);
    void SceneModelAnim(Event *ev);
    void SceneModelHide(Event *ev);
    void SceneModelCvar(Event *ev);
    void SceneModelLook(Event *ev);
    void LookResolve(sceneModel_t *m, bool force);
    void SceneWx(Event *ev);
    bool m_hasWx;
    bool ModelMatches(int i, const sceneModel_t *m, const str& key) const;
    float OverrideAnim(sceneModel_t *m, dtiki_t *tiki, int *idxOut);
    void OnClick(Event *ev);
    void Draw(void) override;

private:
    void StartFly(const cam_t& to, float seconds);
    void Project(const vec3_t p, const vec3_t org, vec3_t axis[3], float w, float h, float fovx, float fovy, float *sx, float *sy, float *depth) const;
};

Event EV_Scene_Model
(
    "scenemodel",
    EV_DEFAULT,
    "sffffSSS",
    "model x y z yaw [anim] [hidesurfaces] [choicegroup]",
    "Scene3D: add a model (tik) at an origin and yaw; optional looping animation and a comma list of surfaces to hide."
);
Event EV_Scene_Cam
(
    "scenecam",
    EV_DEFAULT,
    "fffffff",
    "x y z pitch yaw roll fov_y",
    "Scene3D: set the camera (also its home)."
);
Event EV_Scene_Fly
(
    "scenefly",
    EV_DEFAULT,
    "ffffffff",
    "seconds x y z pitch yaw roll fov_y",
    "Scene3D: fly the camera to a pose, smoothstep eased; any key / click / pad button skips to the end."
);
Event EV_Scene_Return
(
    "scenereturn",
    EV_DEFAULT,
    "fffffff",
    "x y z pitch yaw roll fov_y",
    "Scene3D: the pose the camera flies to by itself when the widget is shown again (BACK from an opened menu); default = the home pose."
);

Event EV_Scene_Back
(
    "sceneback",
    EV_DEFAULT,
    NULL,
    NULL,
    "Scene3D: ESC. When ui_atcStop is above 0 the camera flies back to the home pose (ui_atcStop 0, the return pose is dropped; with ui_atcAuto 1 the menu then pops); otherwise the menu is popped."
);

Event EV_Scene_Root
(
    "sceneroot",
    EV_DEFAULT,
    NULL,
    NULL,
    "Scene3D: this scene IS the main menu (ui_atticMain): ESC while ui_atcStop is 1 (the shelf) flies back home instead of popping, nothing else changes."
);

Event EV_Scene_Leave
(
    "sceneleave",
    EV_DEFAULT,
    "I",
    "seamless",
    "[HZM mpui] seamless 1: the menu opened over the scene draws the same room at the same pose, so BACK flies home without the black dip. Scene3D: a flat menu is about to be pushed over the scene; when the scene is drawn again the camera flies back (to the return pose, else home) at once instead of after the 1.5 s hitch guard."
);

Event EV_Scene_ActorHub
(
    "actorhub",
    EV_DEFAULT,
    "fffssf",
    "x y yaw idle walk speed",
    "Scene3D: the actor life director - home spot (MOHAA units), idle / walk animation alternatives ('a|b'), walk speed (units per second)."
);

Event EV_Scene_ActorStation
(
    "actorstation",
    EV_DEFAULT,
    "sfffss",
    "name yaw tmin tmax path seq",
    "Scene3D: a station of the round: facing yaw, stay seconds (random between), the floor path from the hub 'x y,x y,...' (the last point is where he stands), the animation sequence 'a,b~,c' (~ = looped)."
);

Event EV_Scene_ActorBreak
(
    "actorbreak",
    EV_DEFAULT,
    "sff",
    "anims tmin tmax",
    "Scene3D: the pause between stations (idle / look-around alternatives, stay seconds)."
);

Event EV_Scene_ActorStage
(
    "actorstage",
    EV_DEFAULT,
    "sfffsff",
    "model x y yaw idle idlemin idlemax",
    "Scene3D: a staged actor - the named model stands at x y facing yaw and loops animation cycles in place (the idle alternatives between them, idlemin..idlemax seconds)."
);

Event EV_Scene_ActorCycle
(
    "actorcycle",
    EV_DEFAULT,
    "sfffs",
    "model weight tmin tmax seq",
    "Scene3D: a cycle of a staged actor: picked by weight, lasts tmin..tmax seconds; seq = comma list of animations (a|alt once, b|alt~ looped for the rest)."
);

Event EV_Scene_ActorProp
(
    "actorprop",
    EV_DEFAULT,
    "ssssfffffff",
    "model propmodel tag when offx offy offz scale pitch yaw roll",
    "Scene3D: a prop model held on a bone tag of a staged actor, shown only while the playing animation alias contains `when` (empty = always)."
);

Event EV_Scene_Hot
(
    "scenehot",
    EV_DEFAULT,
    "sffffsSSF",
    "name x y z radius command [caption] [focuswidget] [stop]",
    "Scene3D: a clickable sphere in the scene; hover sets ui_scene_hot (1-based index, 0 = none) and prints the caption beside the object, a click stuffs the command."
);
Event EV_Scene_Label
(
    "scenelabel",
    EV_DEFAULT,
    "sfffff",
    "widget x y z halfw halfh",
    "Scene3D: a Label widget that is re-framed every frame (while the camera rests at home) to the projected rectangle of a 3D board centred at x y z, half width along world Y, half height along world Z - the chalk caption of the hovered hotspot."
);

Event EV_Scene_HotFx
(
    "scenehotfx",
    EV_DEFAULT,
    "ssfSSSS",
    "name sound period [animmodel(s, a|b) anim [showmodel [hidemodel]]]",
    "Scene3D: while the named hotspot is hovered / focused: `sound` plays every `period` seconds (- = none), model `animmodel` plays "
    "`anim` (back to its urc anim when the hover ends), `showmodel` is shown and `hidemodel` hidden (swapped back after). Models as for scenemodelanim; - = none."
);

Event EV_Scene_Peek
(
    "scenepeek",
    EV_DEFAULT,
    "sffffffff",
    "name seconds x y z pitch yaw roll fov",
    "Scene3D: the named hotspot sits outside the home view - while the camera rests at home and that hotspot is hovered / focused (ui_scene_hot), "
    "turn to this pose; turn home when the cursor goes back into the left 40 % of the screen or another hotspot is hovered. Sets ui_scene_peek 0/1."
);

Event EV_Scene_HotBox
(
    "scenehotbox",
    EV_DEFAULT,
    "sffff",
    "name offx offy halfw halfh",
    "Scene3D: gives the named hotspot a rectangular hit box (pixels at 1080 px screen height, scaled with the screen): centre offset from the projected point and half width / height - for tall narrow things such as doors."
);

Event EV_Scene_Light
(
    "scenelight",
    EV_DEFAULT,
    "fffffff",
    "x y z radius r g b",
    "Scene3D: a dynamic light of the scene's fake light set (lights characters; baked models ignore it)."
);

Event EV_Scene_ModelAnim
(
    "scenemodelanim",
    EV_DEFAULT,
    "ssSF",
    "model anims [loop|once] [startsec]",
    "Scene3D: restart animation on scene model(s) - model = 1-based scenemodel index, the tik path, or its base name (hzm_gram_arm); every match is changed. "
    "anims = comma list played in order, each once, the LAST one loops (or holds its last frame with `once`); 'default' = back to the urc anim. "
    "startsec = seconds into the sequence to start at."
);

Event EV_Scene_Wx
(
    "scenewx",
    EV_DEFAULT,
    "ssS",
    "model role [key]",
    "Scene3D: the attic window's outside - the model takes its entity colour from the time-of-day / weather director each frame. "
    "role: sky <night|dawn|day|golden|dusk>, cloud, tint, lights, rain, flash. Cvars: ui_wxHour (-1 = local time), ui_wxWeather "
    "(0 auto, 1 fair, 2 overcast, 3 rain, 4 storm), ui_wxFlash 1 (a lightning flash now), ui_wxDebug."
);

Event EV_Scene_ModelCvar
(
    "scenemodelcvar",
    EV_DEFAULT,
    "sss",
    "model cvar value",
    "Scene3D: draw scene model(s) only while `cvar` equals `value` (case-insensitive; numbers compare as numbers) - model as for "
    "scenemodelanim. The attic gramophone: one 3D sleeve / record per track, gated on ui_mmSleeve."
);

Event EV_Scene_ModelLook
(
    "scenemodellook",
    EV_DEFAULT,
    "ss",
    "model pattern",
    "Scene3D: draw scene model(s) as the player's worn coop character - `pattern` with %s = the uniform (coop_loSkin, default "
    "american_army) is the body, plus the helmet (coop_loAHelm) and gloves (coop_loAGlove) the armory equipped; the urc model "
    "draws when that body does not load. The MP room's card player."
);

Event EV_Scene_ModelHide
(
    "scenemodelhide",
    EV_DEFAULT,
    "si",
    "model hide",
    "Scene3D: hide (1) or show (0) scene model(s) - model as for scenemodelanim."
);

CLASS_DECLARATION(UIWidget, UIScene3D, NULL) {
    {&EV_Scene_ModelAnim, &UIScene3D::SceneModelAnim},
    {&EV_Scene_ModelHide, &UIScene3D::SceneModelHide},
    {&EV_Scene_ModelCvar, &UIScene3D::SceneModelCvar},
    {&EV_Scene_ModelLook, &UIScene3D::SceneModelLook},
    {&EV_Scene_Wx,     &UIScene3D::SceneWx},
    {&EV_Scene_Model,  &UIScene3D::SceneModel},
    {&EV_Scene_Cam,    &UIScene3D::SceneCam  },
    {&EV_Scene_Fly,    &UIScene3D::SceneFly  },
    {&EV_Scene_Hot,    &UIScene3D::SceneHot  },
    {&EV_Scene_HotBox, &UIScene3D::SceneHotBox},
    {&EV_Scene_HotFx,  &UIScene3D::SceneHotFx},
    {&EV_Scene_Peek,   &UIScene3D::ScenePeek},
    {&EV_Scene_Label,  &UIScene3D::SceneLabel},
    {&EV_Scene_Return, &UIScene3D::SceneReturn},
    {&EV_Scene_Back,   &UIScene3D::SceneBack},
    {&EV_Scene_Root,   &UIScene3D::SceneRoot},
    {&EV_Scene_Leave,  &UIScene3D::SceneLeave},
    {&EV_Scene_ActorHub, &UIScene3D::ActorHub},
    {&EV_Scene_ActorStation, &UIScene3D::ActorStation},
    {&EV_Scene_ActorBreak, &UIScene3D::ActorBreak},
    {&EV_Scene_ActorStage, &UIScene3D::ActorStage},
    {&EV_Scene_ActorCycle, &UIScene3D::ActorCycle},
    {&EV_Scene_ActorProp,  &UIScene3D::ActorProp},
    {&EV_Scene_Light,  &UIScene3D::SceneLight},
    {&W_LeftMouseDown, &UIScene3D::OnClick   },
    {NULL,             NULL                  }
};

UIScene3D::UIScene3D()
{
    memset(&m_cur, 0, sizeof(m_cur));
    m_cur.fov = 60;
    m_from = m_to = m_home = m_ret = m_cur;
    m_retSet = false;
    m_flyStart = 0;
    m_flyDur   = 0;
    m_flying   = false;
    m_snap     = false;
    m_lastDraw = 0;
    m_root     = false;
    m_leaving  = false;
    m_leaveSoft = false;
    m_hover    = -1;
    m_peekSecs = 0.5f;
    m_peeked   = false;
    m_peekArm  = true;
    m_peekCvar = -1;
    m_hasWx    = false;
    m_drawn    = 0;
    m_dirOn    = false;
    m_stageLast = 0;
    m_glowLast  = 0;
    m_rendEpoch = s_sceneRendererEpoch;
    m_readyEpoch = -1;
    m_loadVeil   = false;
    if (s_numScenes < (int)(sizeof(s_allScenes) / sizeof(s_allScenes[0]))) {
        s_allScenes[s_numScenes++] = this;
    }
    m_speed    = 60.0f;
    m_turnRate = 150.0f;
    m_breakMin = 1.5f;
    m_breakMax = 3.5f;
    m_dState   = 0;
    m_dAt      = -1;
    m_dNext    = -1;
    m_bagN     = 0;
    m_lastStation = -1;
    m_aClock   = 0.0f;
    m_rng      = 2463534242u;
    m_blendT0  = -10.0f;
    m_dirLast  = 0;
    m_dirFrame = -1;
    m_pathN = m_pathI = 0;
    m_seqTok = 0;
    m_seqT0 = m_seqTotal = m_stClock0 = 0.0f;
}

UIScene3D::~UIScene3D()
{
    for (int i = 0; i < s_numScenes; i++) {
        if (s_allScenes[i] == this) {
            s_allScenes[i] = s_allScenes[--s_numScenes];
            break;
        }
    }
}

// the renderer was restarted under us (vid_restart, a map load): every cached handle is stale - register all models again
void UIScene3D::CheckEpoch()
{
    if (m_rendEpoch == s_sceneRendererEpoch) {
        return;
    }
    m_rendEpoch = s_sceneRendererEpoch;
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *mm = m_models.ObjectAt(i);
        mm->handle = 0;
        mm->lookKey    = "";     // scenemodellook: re-register the worn look on the new renderer
        mm->lookHandle = 0;
        mm->lookHelm   = 0;
        if (mm->stage) {
            for (int k = 1; k <= mm->stage->props.NumObjects(); k++) {
                mm->stage->props.ObjectAt(k)->handle = 0;
            }
        }
    }
}

// registers what is not registered yet (every model, actors, choice-group members and stage props alike) until `deadline`
// (at least one); returns how many are still left. *done counts the ones registered here.
int UIScene3D::RegisterPending(int deadline, int *done)
{
    int left = 0;

    CheckEpoch();
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (!m->handle) {
            if (*done && Sys_Milliseconds() >= deadline) {
                left++;
            } else {
                const int t0 = Sys_Milliseconds();
                m->handle    = re.RegisterModel(m->name.c_str());
                if (!m->handle) {
                    m->handle = -1;
                }
                s_loadRegMs += Sys_Milliseconds() - t0;
                (*done)++;
                if (Cvar_VariableIntegerValue("ui_scene_debug")) {
                    Com_Printf("^~^~^ SCENE3D load %s %d ms\n", m->name.c_str(), Sys_Milliseconds() - t0);
                }
            }
        }
        if (m->lookFmt.length() && !m->lookHandle) {
            // scenemodellook: the worn look is part of the room - registered behind the veil like the rest, so it never pops in
            if (*done && Sys_Milliseconds() >= deadline) {
                left++;
            } else {
                const int t0 = Sys_Milliseconds();
                LookResolve(m, true);
                s_loadRegMs += Sys_Milliseconds() - t0;
                (*done)++;
            }
        }
        if (m->stage) {
            for (int k = 1; k <= m->stage->props.NumObjects(); k++) {
                stageProp_t *pr = m->stage->props.ObjectAt(k);
                if (pr->handle) {
                    continue;
                }
                if (*done && Sys_Milliseconds() >= deadline) {
                    left++;
                    continue;
                }
                const int t0 = Sys_Milliseconds();
                pr->handle   = re.RegisterModel(pr->model.c_str());
                if (!pr->handle) {
                    pr->handle = -1;
                }
                s_loadRegMs += Sys_Milliseconds() - t0;
                (*done)++;
            }
        }
    }
    if (!left) {
        m_readyEpoch = s_sceneRendererEpoch;
    }
    return left;
}

/*
[HZM menuload] THE BENCH'S NEXT GUNS, IN THE BACKGROUND
The weapon bench (hzm_wpnview) shows ui_wvModel - one of 1620 finish variants, each its own tik - and its Label
registered the model the frame the player picked it: a hitch on every step. Preloading all 1620 would cost minutes
and gigabytes, so the six guns one step away (ui_wvNextE / PrevE / NextV / PrevV / NextG / PrevG, each an
"exec ui/wpnview/eNNN.cfg") are registered in the background while the bench is up, one per frame, after
the menu is ready; the next pick finds its model registered.
*/
static bool BenchModelOf(const char *cfg, char *out, int outSize)
{
    static char cacheCfg[16][MAX_QPATH], cacheMdl[16][MAX_QPATH];
    static int  cacheNext;
    void       *buf = NULL;
    bool        ok  = false;

    for (int i = 0; i < 16; i++) {
        if (!Q_stricmp(cacheCfg[i], cfg)) {
            Q_strncpyz(out, cacheMdl[i], outSize);
            return out[0] != 0;
        }
    }
    out[0] = 0;
    const long len = FS_ReadFile(cfg, &buf);
    if (len > 0 && buf) {
        const char *p = strstr((const char *)buf, "set ui_wvModel \"");
        if (p) {
            p += 16;
            int n = 0;
            while (p[n] && p[n] != '"' && p[n] != '\n' && n < outSize - 1) {
                out[n] = p[n];
                n++;
            }
            out[n] = 0;
            ok     = n > 0;
        }
    }
    if (buf) {
        FS_FreeFile(buf);
    }
    Q_strncpyz(cacheCfg[cacheNext], cfg, MAX_QPATH);
    Q_strncpyz(cacheMdl[cacheNext], out, MAX_QPATH);
    cacheNext = (cacheNext + 1) % 16;
    return ok;
}

static void SceneBenchPump(void)
{
    static const char *nb[] = {"ui_wvNextE", "ui_wvPrevE", "ui_wvNextV", "ui_wvPrevV", "ui_wvNextG", "ui_wvPrevG"};
    static char        done[64][MAX_QPATH];
    static int         nDone, doneNext, doneEpoch = -1, lastFrame;

    if (uid.time == lastFrame || !Cvar_VariableString("ui_wvModel")[0]) {
        return;
    }
    lastFrame = uid.time;
    if (doneEpoch != s_sceneRendererEpoch) {
        doneEpoch = s_sceneRendererEpoch;
        nDone = doneNext = 0;
    }
    for (int i = 0; i < 6; i++) {
        const char *v = Cvar_VariableString(nb[i]);
        char        mdl[MAX_QPATH];
        bool        seen = false;

        if (Q_stricmpn(v, "exec ", 5) || !BenchModelOf(v + 5, mdl, sizeof(mdl))) {
            continue;
        }
        for (int k = 0; k < nDone && !seen; k++) {
            seen = !Q_stricmp(done[k], mdl);
        }
        if (seen) {
            continue;
        }
        Q_strncpyz(done[doneNext], mdl, MAX_QPATH);
        doneNext = (doneNext + 1) % 64;
        if (nDone < 64) {
            nDone++;
        }
        SceneHzpPause(true);
        const int t0 = Sys_Milliseconds();
        re.RegisterModel(mdl);
        SceneHzpPause(false);
        if (Cvar_VariableIntegerValue("ui_scene_debug")) {
            Com_Printf("^~^~^ BENCHPRE %s %d ms\n", mdl, Sys_Milliseconds() - t0);
        }
        return; // one a frame
    }
}

// [menuload] at boot every room loads behind the first veil (their textures are not loaded yet: one of them can take ~1 s);
// after that (a map load or a disconnect: the textures were kept, a model is a few ms) the room on screen gates its own
// reveal and the other rooms follow in the background, one model a frame, before anybody can walk into them
static bool s_sceneBootAll = true;
bool        s_sceneBgPending = true;
static int  s_bgStart;
static bool s_loadCoverUp;    // [bug-14361] the full veil belongs to a room that is still loading
static bool s_loadCoverDrawn; // ... and that room was drawn in this frame

// one loading step: this scene first, then every other one; returns what is left over all of them.
// budgetMs 0 = exactly one model (the background pump)
static int SceneLoadStep(UIScene3D *first, int budgetMs)
{
    const int deadline = Sys_Milliseconds() + budgetMs;
    int       done = 0, left;

    SceneHzpPause(true);
    left = first->RegisterPending(deadline, &done);
    for (int i = 0; i < s_numScenes; i++) {
        if (s_allScenes[i] != first) {
            left += s_allScenes[i]->RegisterPending(deadline, &done);
        }
    }
    SceneHzpPause(false);
    s_loadModels += done;
    if (left && budgetMs) {
        s_loadProgress = (float)s_loadModels / (float)(s_loadModels + left);
    }
    return left;
}

void UIScene3D::SceneModel(Event *ev)
{
    sceneModel_t *m = new sceneModel_t;
    m->name         = ev->GetString(1);
    m->handle       = 0;
    m->origin[0]    = ev->GetFloat(2);
    m->origin[1]    = ev->GetFloat(3);
    m->origin[2]    = ev->GetFloat(4);
    m->yaw          = ev->GetFloat(5);
    m->anim         = ev->NumArgs() >= 6 ? ev->GetString(6) : "";
    m->hide         = ev->NumArgs() >= 7 ? ev->GetString(7) : "";
    m->group        = ev->NumArgs() >= 8 ? ev->GetString(8) : "";
    m->off          = false;
    m->animStart    = 0;
    m->stage        = NULL;
    m->hidden       = false;
    m->ovOnce       = false;
    m->ovOffset     = 0.0f;
    m->ovStart      = 0;
    m->wxRole       = 0;
    m->wxKey        = 2;
    m->lookHandle   = 0;
    m->lookHelm     = 0;
    m->lookGlove    = 0;
    m_models.AddObject(m);
}

// a scene model is addressed by its 1-based scenemodel index, its tik path, or the tik's base name without folder / extension
bool UIScene3D::ModelMatches(int i, const sceneModel_t *m, const str& key) const
{
    const char *k = key.c_str();
    if (!*k) {
        return false;
    }
    bool numeric = true;
    for (const char *p = k; *p; p++) {
        if (*p < '0' || *p > '9') {
            numeric = false;
            break;
        }
    }
    if (numeric) {
        return atoi(k) == i;
    }
    if (!str::icmp(m->name, key)) {
        return true;
    }
    const char *base = m->name.c_str();
    for (const char *p = base; *p; p++) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    const char  *dot = strrchr(base, '.');
    const size_t n   = dot ? (size_t)(dot - base) : strlen(base);
    return n == strlen(k) && !Q_stricmpn(base, k, (int)n);
}

void UIScene3D::SceneModelAnim(Event *ev)
{
    const str key   = ev->GetString(1);
    const str anims = ev->GetString(2);
    const str mode  = ev->NumArgs() >= 3 ? ev->GetString(3) : "";
    const float off = ev->NumArgs() >= 4 ? ev->GetFloat(4) : 0.0f;
    int       hits  = 0;
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (!ModelMatches(i, m, key)) {
            continue;
        }
        hits++;
        if (!str::icmp(anims, "default")) {
            m->ovSeq     = "";
            m->animStart = uid.time;       // the urc anim restarts too
        } else {
            m->ovSeq = anims;
        }
        m->ovOnce   = !str::icmp(mode, "once");
        m->ovOffset = off > 0.0f ? off : 0.0f;
        m->ovStart  = uid.time;
    }
    if (!hits) {
        Com_Printf("scenemodelanim: no scene model '%s'\n", key.c_str());
    } else if (Cvar_VariableIntegerValue("ui_scene_debug")) {
        Com_Printf("^~^~^ SCENE3D modelanim %s '%s' %s +%.2f (%d)\n", key.c_str(), anims.c_str(), mode.c_str(), off, hits);
    }
}

void UIScene3D::SceneModelHide(Event *ev)
{
    const str key  = ev->GetString(1);
    const bool hid = ev->GetInteger(2) != 0;
    int        hits = 0;
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (ModelMatches(i, m, key)) {
            m->hidden = hid;
            hits++;
        }
    }
    if (!hits) {
        Com_Printf("scenemodelhide: no scene model '%s'\n", key.c_str());
    }
}

void UIScene3D::SceneModelCvar(Event *ev)
{
    const str key  = ev->GetString(1);
    int       hits = 0;
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (ModelMatches(i, m, key)) {
            m->gateCvar = ev->GetString(2);
            m->gateVal  = ev->GetString(3);
            hits++;
        }
    }
    if (!hits) {
        Com_Printf("scenemodelcvar: no scene model '%s'\n", key.c_str());
    }
}

void UIScene3D::SceneModelLook(Event *ev)
{
    const str key  = ev->GetString(1);
    int       hits = 0;
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (ModelMatches(i, m, key)) {
            m->lookFmt    = ev->GetString(2);
            m->lookKey    = "";
            m->lookHandle = 0;
            m->lookHelm   = 0;
            m->lookGlove  = 0;
            hits++;
        }
    }
    if (!hits) {
        Com_Printf("scenemodellook: no scene model '%s'\n", key.c_str());
    }
}

// [joincards] the quoted value of the first `set <cvar> "` in a generated armory page cfg (ui/loadout/...); false = no such file / line
static bool LookCfgValue(const char *cfg, const char *needle, char *out, int outSize)
{
    void *buf = NULL;
    out[0]    = 0;
    const long len = FS_ReadFile(cfg, &buf);
    if (len <= 0 || !buf) {
        return false;
    }
    const char *p  = strstr((const char *)buf, needle);
    bool        ok = false;
    if (p) {
        p += strlen(needle);
        int n = 0;
        while (p[n] && p[n] != '"' && p[n] != '\r' && p[n] != '\n' && n < outSize - 1) {
            out[n] = p[n];
            n++;
        }
        out[n] = 0;
        ok     = true;
    }
    FS_FreeFile(buf);
    return ok;
}

// the digits after `tag` in an archived armory token ("append name ,hn03" -> 3); -1 = no token
static int LookToken(const char *cvar, const char *tag)
{
    const char *v = Cvar_VariableString(cvar);
    const char *p = v ? strstr(v, tag) : NULL;
    if (!p || !isdigit((unsigned char)p[strlen(tag)])) {
        return -1;
    }
    return atoi(p + strlen(tag));
}

// [joincards 2026-11-16] the coop character the player WEARS, read from the same archived cvars the server replays on join:
//   uniform  coop_loSkin    base name the server confirmed (helmet.scr::armory_skin_applyIdx); unset = american_army, the free default
//   helmet   coop_loAHelm   ",hnNN" -> ui/loadout/helm/hNN.cfg's coop_loHelm; page 1 / no token = Standard Issue = that uniform's
//                           own piece (its skin page's coop_loStdH); a page with no helmet and no Standard Issue ref = bare head
//   gloves   coop_loAGlove  ",gnN" -> the hand surface's skin index N (gen_gloves.py order)
// The armory preview (coop_loChar / coop_loHelm / coop_loGlove) is NOT used: it holds the last PREVIEWED item, locked ones included.
void UIScene3D::LookResolve(sceneModel_t *m, bool force)
{
    const char *skinCv = Cvar_VariableString("coop_loSkin");
    const str   key    = str(skinCv) + "|" + Cvar_VariableString("coop_loAHelm") + "|" + Cvar_VariableString("coop_loAGlove");
    if (!force && m->lookHandle && !str::cmp(key, m->lookKey)) {
        return;
    }
    m->lookKey = key;

    char skin[64];
    int  n = 0;
    for (const char *p = skinCv; *p && n < (int)sizeof(skin) - 1; p++) {
        if (!isalnum((unsigned char)*p) && *p != '_') {
            n = 0;          // anything but a plain base name is not a uniform
            break;
        }
        skin[n++] = *p;
    }
    skin[n] = 0;
    if (!skin[0]) {
        Q_strncpyz(skin, "american_army", sizeof(skin));
    }

    char path[MAX_QPATH];
    Com_sprintf(path, sizeof(path), m->lookFmt.c_str(), skin);
    m->lookHandle = re.RegisterModel(path);
    if (!m->lookHandle || !re.R_Model_GetHandle(m->lookHandle)) {
        Com_Printf("^~^~^ SCENELOOK %s: no body %s - the urc model draws\n", m->name.c_str(), path);
        m->lookHandle = -1;
        m->lookHelm   = 0;
        m->lookGlove  = 0;
        return;
    }

    char helm[MAX_QPATH];
    helm[0]    = 0;
    int  hpage = LookToken("coop_loAHelm", ",hn");
    bool std   = hpage <= 1;
    if (!std) {
        char cfg[MAX_QPATH], ref[64];
        Com_sprintf(cfg, sizeof(cfg), "ui/loadout/helm/h%02d.cfg", hpage);
        if (!LookCfgValue(cfg, "set coop_loHelm \"", helm, sizeof(helm))) {
            std = true;     // an unknown page: the uniform's own piece, as the armory opens
        } else if (!helm[0]) {
            std = LookCfgValue(cfg, "set coop_loHelmStdRef \"", ref, sizeof(ref)) && ref[0];
        }
    }
    if (std) {
        // the uniform's skin page carries its Standard Issue piece: find the page by the body it previews
        char want[MAX_QPATH];
        Com_sprintf(want, sizeof(want), "set coop_loChar \"models/player/%s_nohat.tik\"", skin);
        helm[0] = 0;
        for (int s = 1; s <= 400; s++) {
            char cfg[MAX_QPATH], body[MAX_QPATH];
            Com_sprintf(cfg, sizeof(cfg), "ui/loadout/skin/s%02d.cfg", s);
            void      *buf = NULL;
            const long len = FS_ReadFile(cfg, &buf);
            if (len <= 0 || !buf) {
                break;      // the pages are numbered without gaps
            }
            const bool mine = strstr((const char *)buf, want) != NULL;
            FS_FreeFile(buf);
            if (mine) {
                LookCfgValue(cfg, "set coop_loStdH \"set coop_loHelm ", body, sizeof(body));
                Q_strncpyz(helm, body, sizeof(helm));
                break;
            }
        }
    }
    m->lookHelm = 0;
    if (helm[0]) {
        m->lookHelm  = re.RegisterModel(helm);
        dtiki_t *ht = m->lookHelm ? re.R_Model_GetHandle(m->lookHelm) : NULL;
        if (!ht) {
            m->lookHelm = 0;
        } else if (TIKI_Tag_NameToNum(ht, "Bip01") >= 0) {
            // a piece rigged on a FULL character skeleton (brit/german beret, Soviet seaman hat - bug-2085, open) is attached by its
            // rig's root, so it hangs in mid-air a head-height off the bone (it floated beside the locker); every working helmet is a
            // one-bone Box01 prop. Bare head rather than a hat in the air.
            Com_Printf("^~^~^ SCENELOOK %s: helmet %s is a full-skeleton piece (bug-2085) - not drawn\n", m->name.c_str(), helm);
            m->lookHelm = 0;
        }
    }

    const int g  = LookToken("coop_loAGlove", ",gn");
    m->lookGlove = g > 0 && g <= 7 ? g : 0;
    Com_Printf("^~^~^ SCENELOOK %s: body %s helmet %s gloves %d\n", m->name.c_str(), path, helm[0] ? helm : "(none)", m->lookGlove);
}

void UIScene3D::SceneWx(Event *ev)
{
    static const char *roles[] = {"", "sky", "cloud", "tint", "lights", "rain", "flash", "plane", "fog"};
    const str key  = ev->GetString(1);
    const str role = ev->GetString(2);
    int       r    = 0;
    for (int i = 1; i < 9; i++) {
        if (!Q_stricmp(role.c_str(), roles[i])) {
            r = i;
        }
    }
    const int k = ev->NumArgs() >= 3 ? ((r == 7 || r == 8) ? atoi(ev->GetString(3)) : WxKeyIndex(ev->GetString(3))) : (r == 8 ? 100 : 2);   // plane: kind*8+slot; fog: its weight %
    int hits = 0;
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (ModelMatches(i, m, key)) {
            m->wxRole = r;
            m->wxKey  = k;
            hits++;
        }
    }
    if (r) {
        m_hasWx = true;
    }
    if (!hits || !r) {
        Com_Printf("scenewx: no scene model '%s' or no role '%s'\n", key.c_str(), role.c_str());
    }
}

// frame of a scenemodelanim sequence: walk the comma list, each anim once; the last loops or (once) holds its last frame
float UIScene3D::OverrideAnim(sceneModel_t *m, dtiki_t *tiki, int *idxOut)
{
    float       t = (uid.time - m->ovStart) * 0.001f / UIWidget::CamSlow() + m->ovOffset;
    const char *p = m->ovSeq.c_str();
    *idxOut       = -1;
    while (*p) {
        const char *e = strchr(p, ',');
        size_t      n = e ? (size_t)(e - p) : strlen(p);
        char        tok[96];
        if (n >= sizeof(tok)) {
            n = sizeof(tok) - 1;
        }
        memcpy(tok, p, n);
        tok[n] = 0;
        p += n + (e ? 1 : 0);
        const int idx = DirResolve(tiki, str(tok));
        if (idx < 0) {
            continue;          // unknown name: skipped
        }
        const float len  = TIKI_Anim_Time(tiki, idx);
        const bool  last = !*p;
        *idxOut          = idx;
        if (!last) {
            if (t < len) {
                return t;
            }
            t -= len;
            continue;
        }
        if (len > 0.05f) {
            if (!m->ovOnce) {
                t = t - len * floor(t / len);
            } else if (t > len) {
                t = len - 0.001f;
            }
        }
        return t < 0.0f ? 0.0f : t;
    }
    // the list ended on unknown names: hold the last known anim's final frame
    if (*idxOut >= 0) {
        const float len = TIKI_Anim_Time(tiki, *idxOut);
        return len > 0.001f ? len - 0.001f : 0.0f;
    }
    return 0.0f;
}

void UIScene3D::SceneCam(Event *ev)
{
    for (int i = 0; i < 3; i++) {
        m_cur.org[i] = ev->GetFloat(1 + i);
        m_cur.ang[i] = ev->GetFloat(4 + i);
    }
    m_cur.fov = ev->GetFloat(7);
    m_home    = m_cur;
    m_flying  = false;
}

void UIScene3D::StartFly(const cam_t& to, float seconds)
{
    if (Cvar_VariableIntegerValue("ui_scene_debug")) {
        Com_Printf("^~^~^ SCENE3D fly to %.1f %.1f %.1f in %.2f s\n", to.org[0], to.org[1], to.org[2], seconds);
    }
    m_from     = m_cur;
    m_to       = to;
    m_flyStart = uid.time;
    m_flyDur   = seconds * UIWidget::CamSlow();
    m_flying   = true;
    UIWidget::NoteCamMove(m_flyDur);
}

void UIScene3D::SceneFly(Event *ev)
{
    cam_t to;
    for (int i = 0; i < 3; i++) {
        to.org[i] = ev->GetFloat(2 + i);
        to.ang[i] = ev->GetFloat(5 + i);
    }
    to.fov = ev->GetFloat(8);
    m_peeked = false;
    StartFly(to, ev->GetFloat(1));
}

void UIScene3D::ScenePeek(Event *ev)
{
    m_peekHot  = ev->GetString(1);
    m_peekSecs = ev->GetFloat(2);
    for (int i = 0; i < 3; i++) {
        m_peek.org[i] = ev->GetFloat(3 + i);
        m_peek.ang[i] = ev->GetFloat(6 + i);
    }
    m_peek.fov = ev->GetFloat(9);
}

void UIScene3D::SceneReturn(Event *ev)
{
    for (int i = 0; i < 3; i++) {
        m_ret.org[i] = ev->GetFloat(1 + i);
        m_ret.ang[i] = ev->GetFloat(4 + i);
    }
    m_ret.fov = ev->GetFloat(7);
    m_retSet  = true;
}

void UIScene3D::SceneBack(Event *ev)
{
    if (Cvar_VariableIntegerValue("ui_scene_debug")) {
        Com_Printf("^~^~^ SCENE3D sceneback stop %d home %.1f %.1f %.1f cur %.1f %.1f %.1f\n", Cvar_VariableIntegerValue("ui_atcStop"),
                   m_home.org[0], m_home.org[1], m_home.org[2], m_cur.org[0], m_cur.org[1], m_cur.org[2]);
    }
    // [v1.10.67 user: "going back doesn't actually push the camera back on either windows"] globalwidgetcommand reaches EVERY
    // scene named atticscene - the copies in the other attic menus too. A hidden copy took the BACK first, cleared ui_atcStop and
    // flew its own (unseen) camera, and the visible scene then saw stop 0 and only popped the menu. Only the scene being drawn acts,
    // and it flies home whenever it is away from home.
    if (!m_lastDraw || uid.time - m_lastDraw > 300) {
        return;
    }
    vec3_t dHome;
    VectorSubtract(m_cur.org, m_home.org, dHome);
    const bool away = m_flying || VectorLength(dHome) > 1.0f;
    if (Cvar_VariableIntegerValue("ui_atcStop") > 0 || away) {
        Cvar_Set("ui_atcStop", "0");
        m_retSet = false;
        StartFly(m_home, 0.6f);
        if (Cvar_VariableIntegerValue("ui_atcAuto")) {
            Cbuf_AddText("uiafter 0.62 popmenu 1\n");     // entered straight from the flat main menu: BACK from the shelf pulls out and leaves
        }
    } else {
        Cbuf_AddText("popmenu 1\n");
    }
}

UIScene3D *UIScene3D::s_rootScene = NULL;
int        UIScene3D::s_rootDrawn = -100000;

void UIScene3D::SceneRoot(Event *ev)
{
    m_root = true;
}

void UIScene3D::SceneLeave(Event *ev)
{
    m_leaving   = true;
    m_leaveSoft = ev->NumArgs() >= 1 && ev->GetInteger(1) != 0;
    m_peeked    = false;
}

bool UIScene3D::TryEscape()
{
    if (Cvar_VariableIntegerValue("ui_scene_debug")) {
        Com_Printf("^~^~^ SCENE3D tryescape root %d drawn %d stop %d\n", (int)m_root, uid.time - s_rootDrawn, Cvar_VariableIntegerValue("ui_atcStop"));
    }
    const int stopNow = Cvar_VariableIntegerValue("ui_atcStop");      // 1 = the options shelf, 3 = the window, 4 = the skylight ([v1.10.67])
    vec3_t dHome;
    VectorSubtract(m_cur.org, m_home.org, dHome);
    const bool awayWin = (stopNow == 0 && (m_flying || VectorLength(dHome) > 1.0f) && !m_leaving);      // (a stop cleared by a hidden copy)
    if (!m_root || uid.time - s_rootDrawn > 400 || (stopNow != 1 && stopNow != 3 && stopNow != 4 && !awayWin)) {
        return false;
    }
    Cvar_Set("ui_atcStop", "0");
    m_retSet = false;
    StartFly(m_home, 0.6f);
    return true;
}

// ESC from cl_ui.cpp: true when the root attic scene consumed it (shelf -> home)
bool UI_SceneEscape(void)
{
    if (Cvar_VariableIntegerValue("ui_atticActive") != 1) {
        return false;          // in a game the flat main menu is shown: ESC pops it as usual
    }
    return UIScene3D::s_rootScene && UIScene3D::s_rootScene->TryEscape();
}

void UIScene3D::ActorHub(Event *ev)
{
    m_hub[0]   = ev->GetFloat(1);
    m_hub[1]   = ev->GetFloat(2);
    m_hub[2]   = ev->GetFloat(3);
    m_idleAlts = ev->GetString(4);
    m_walkAlts = ev->GetString(5);
    m_speed    = ev->GetFloat(6);
    m_dirOn    = true;
}

void UIScene3D::ActorStation(Event *ev)
{
    if (m_stations.NumObjects() >= 16) {
        return;
    }
    dirStation_t *st = new dirStation_t;
    st->name = ev->GetString(1);
    st->yaw  = ev->GetFloat(2);
    st->tmin = ev->GetFloat(3);
    st->tmax = ev->GetFloat(4);
    st->n    = 0;
    {
        const char *q = ev->GetString(5).c_str();
        float       x, y;
        int         used;
        while (st->n < 10 && sscanf(q, " %f %f%n", &x, &y, &used) == 2) {
            st->wp[st->n][0] = x;
            st->wp[st->n][1] = y;
            st->n++;
            q += used;
            while (*q == ',' || *q == ' ') {
                q++;
            }
        }
    }
    st->seq = ev->GetString(6);
    m_stations.AddObject(st);
}

void UIScene3D::ActorBreak(Event *ev)
{
    m_breakAlts = ev->GetString(1);
    m_breakMin  = ev->GetFloat(2);
    m_breakMax  = ev->GetFloat(3);
}

float UIScene3D::DirRand(float a, float b)
{
    m_rng ^= m_rng << 13;
    m_rng ^= m_rng >> 17;
    m_rng ^= m_rng << 5;
    return a + (b - a) * ((m_rng & 0xFFFFFF) / 16777215.0f);
}

void UIScene3D::DirSetAnim(const str& alts, bool loop, float rate)
{
    if (!m_aCur.alts.length() || str::cmp(m_aCur.alts, alts) || m_aCur.loop != loop) {
        m_aPrev    = m_aCur;
        m_blendT0  = m_aClock;
        m_aCur.alts = alts;
        m_aCur.t0   = m_aClock;
        m_aCur.loop = loop;
        m_aCur.rate = rate;
    }
}

// the next station from a shuffled bag (never the one he stands at), path = back to the hub along his own path, then the new one
void UIScene3D::DirPickNext()
{
    const int ns = m_stations.NumObjects();
    if (ns <= 0) {
        m_dNext = -1;
        return;
    }
    if (m_bagN <= 0) {
        m_bagN = ns;
        for (int i = 0; i < ns; i++) {
            m_bag[i] = i;
        }
        for (int i = ns - 1; i > 0; i--) {
            const int j = (int)DirRand(0.0f, (float)(i + 1) - 0.001f);
            const int t = m_bag[i];
            m_bag[i] = m_bag[j];
            m_bag[j] = t;
        }
        if (ns > 1 && m_bag[m_bagN - 1] == m_lastStation) {
            const int t = m_bag[0];
            m_bag[0] = m_bag[m_bagN - 1];
            m_bag[m_bagN - 1] = t;
        }
    }
    m_dNext = m_bag[--m_bagN];
    m_lastStation = m_dNext;
    m_pathN = 0;
    if (m_dAt >= 0) {
        dirStation_t *c = m_stations.ObjectAt(m_dAt + 1);
        for (int i = c->n - 2; i >= 0 && m_pathN < 38; i--) {
            m_path[m_pathN][0] = c->wp[i][0];
            m_path[m_pathN][1] = c->wp[i][1];
            m_pathN++;
        }
    }
    m_path[m_pathN][0] = m_hub[0];
    m_path[m_pathN][1] = m_hub[1];
    m_pathN++;
    dirStation_t *nx = m_stations.ObjectAt(m_dNext + 1);
    for (int i = 0; i < nx->n && m_pathN < 40; i++) {
        m_path[m_pathN][0] = nx->wp[i][0];
        m_path[m_pathN][1] = nx->wp[i][1];
        m_pathN++;
    }
    m_pathI = 0;
}

int UIScene3D::DirResolve(dtiki_t *tiki, const str& alts)
{
    const char *p = alts.c_str();
    while (*p) {
        const char *e = strchr(p, '|');
        char        name[64];
        size_t      n = e ? (size_t)(e - p) : strlen(p);
        if (n >= sizeof(name)) {
            n = sizeof(name) - 1;
        }
        memcpy(name, p, n);
        name[n] = 0;
        const int idx = TIKI_Anim_NumForName(tiki, name);
        if (idx >= 0) {
            return idx;
        }
        p += n + (e ? 1 : 0);
    }
    return -1;
}

// local time of an animation play at clock `clockNow`: looped = wraps, else holds the last frame
float UIScene3D::DirAnimTime(dtiki_t *tiki, const str& alts, float clockNow, const animPlay_t& a, bool *looped)
{
    const int idx = DirResolve(tiki, alts);
    float     t   = (clockNow - a.t0) * a.rate;
    if (t < 0.0f) {
        t = 0.0f;
    }
    const float len = idx >= 0 ? TIKI_Anim_Time(tiki, idx) : 0.0f;
    if (len > 0.05f) {
        if (a.loop) {
            t = t - len * floor(t / len);
        } else if (t > len) {
            t = len - 0.001f;
        }
    }
    if (looped) {
        *looped = a.loop;
    }
    return t;
}

void UIScene3D::DirUpdate(dtiki_t *tiki, float dt)
{
    m_aClock += dt;
    if (m_dState == 0) {
        m_dPos[0] = m_hub[0];
        m_dPos[1] = m_hub[1];
        m_dYaw    = m_hub[2];
        m_dAt     = -1;
        DirSetAnim(m_idleAlts, true, 1.0f);
        m_dTimer  = DirRand(0.8f, 1.5f);
        m_dState  = 1;
        return;
    }
    if (dt <= 0.0f) {
        return;
    }
    switch (m_dState) {
    case 1:       // wait (idle / look-around), then the next station
        m_dTimer -= dt;
        if (m_dTimer <= 0.0f) {
            DirPickNext();
            if (m_dNext >= 0) {
                m_dState = 2;
            } else {
                m_dTimer = 4.0f;
            }
        }
        break;
    case 2: {     // walk the path
        if (m_pathI >= m_pathN) {
            m_dAt         = m_dNext;
            m_dTargetYaw  = m_stations.ObjectAt(m_dAt + 1)->yaw;
            DirSetAnim(m_idleAlts, true, 1.0f);
            m_dState = 3;
            break;
        }
        const float dx = m_path[m_pathI][0] - m_dPos[0], dy = m_path[m_pathI][1] - m_dPos[1];
        const float dist = sqrt(dx * dx + dy * dy);
        if (dist < 3.0f) {
            m_pathI++;
            break;
        }
        const float want = atan2(dy, dx) * 180.0f / M_PI;
        float       da   = want - m_dYaw;
        da               = da - 360.0f * floor(da / 360.0f + 0.5f);
        const float maxT = m_turnRate * dt;
        m_dYaw += (da > maxT ? maxT : (da < -maxT ? -maxT : da));
        if (fabs(da) < 45.0f) {
            DirSetAnim(m_walkAlts, true, m_speed / 75.0f);
            const float step = m_speed * dt < dist ? m_speed * dt : dist;
            const float ry   = m_dYaw * M_PI / 180.0f;
            m_dPos[0] += cos(ry) * step;
            m_dPos[1] += sin(ry) * step;
        } else {
            DirSetAnim(m_idleAlts, true, 1.0f);
        }
        break;
    }
    case 3: {     // turn to face the station, then start its sequence
        float da = m_dTargetYaw - m_dYaw;
        da       = da - 360.0f * floor(da / 360.0f + 0.5f);
        const float maxT = (m_turnRate * 0.8f) * dt;
        m_dYaw += (da > maxT ? maxT : (da < -maxT ? -maxT : da));
        if (fabs(da) < 2.0f) {
            dirStation_t *st = m_stations.ObjectAt(m_dAt + 1);
            m_seqTok   = 0;
            m_seqT0    = m_aClock;
            m_stClock0 = m_aClock;
            m_seqTotal = DirRand(st->tmin, st->tmax);
            m_dTimer   = 0.0f;
            m_dState   = 4;
        }
        break;
    }
    case 4: {     // the station's animation sequence
        dirStation_t *st = m_stations.ObjectAt(m_dAt + 1);
        // find the token m_seqTok
        const char *p = st->seq.c_str();
        for (int k = 0; k < m_seqTok && *p; k++) {
            const char *e = strchr(p, ',');
            if (!e) {
                p += strlen(p);
                break;
            }
            p = e + 1;
        }
        if (!*p) {
            DirSetAnim(m_breakAlts.length() ? m_breakAlts : m_idleAlts, true, 1.0f);
            m_dTimer = DirRand(m_breakMin, m_breakMax);
            m_dState = 1;
            break;
        }
        const char *e = strchr(p, ',');
        char        tok[96];
        size_t      n = e ? (size_t)(e - p) : strlen(p);
        if (n >= sizeof(tok)) {
            n = sizeof(tok) - 1;
        }
        memcpy(tok, p, n);
        tok[n] = 0;
        bool loop = false;
        if (n > 0 && tok[n - 1] == '~') {
            loop     = true;
            tok[n - 1] = 0;
        }
        str alts(tok);
        if (m_dTimer == 0.0f) {          // token start
            DirSetAnim(alts, loop, 1.0f);
            m_dTimer = 0.001f;
            m_seqT0  = m_aClock;
        }
        const int   idx = DirResolve(tiki, alts);
        const float len = idx >= 0 ? TIKI_Anim_Time(tiki, idx) : 1.0f;
        const float run = m_aClock - m_seqT0;
        bool        done;
        const float stayed = m_aClock - m_stClock0;
        if (loop) {
            // a looped token fills what is left of the stay (the once-tokens before it count against it)
            done = stayed >= m_seqTotal && run >= 1.5f;
        } else {
            // a once-token plays out, but is cut short once the stay is over
            done = run >= len - 0.05f || (stayed >= m_seqTotal && run >= 2.0f);
        }
        if (done) {
            m_seqTok++;
            m_dTimer = 0.0f;
        }
        break;
    }
    }
}

void UIScene3D::ActorStage(Event *ev)
{
    const str nm = ev->GetString(1);
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (str::icmp(m->name, nm)) {
            continue;
        }
        if (!m->stage) {
            m->stage         = new stage_t;
            m->stage->state  = 0;
            m->stage->tok    = 0;
            m->stage->cyc    = -1;
            m->stage->clock  = m->stage->timer = m->stage->total = m->stage->cycT0 = m->stage->seqT0 = 0.0f;
            m->stage->blendT0 = -10.0f;
            m->stage->rng    = 2463534242u ^ (unsigned)(i * 40503);
            m->stage->cur.t0 = m->stage->prev.t0 = 0.0f;
            m->stage->cur.loop = m->stage->prev.loop = true;
            m->stage->cur.rate = m->stage->prev.rate = 1.0f;
        }
        m->stage->pos[0]  = ev->GetFloat(2);
        m->stage->pos[1]  = ev->GetFloat(3);
        m->stage->yaw     = ev->GetFloat(4);
        m->stage->idle    = ev->GetString(5);
        m->stage->idleMin = ev->GetFloat(6);
        m->stage->idleMax = ev->GetFloat(7);
        return;
    }
}

void UIScene3D::ActorCycle(Event *ev)
{
    const str nm = ev->GetString(1);
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (!m->stage || str::icmp(m->name, nm)) {
            continue;
        }
        stageCycle_t *c = new stageCycle_t;
        c->weight = ev->GetFloat(2);
        c->tmin   = ev->GetFloat(3);
        c->tmax   = ev->GetFloat(4);
        c->seq    = ev->GetString(5);
        m->stage->cycles.AddObject(c);
        return;
    }
}

void UIScene3D::ActorProp(Event *ev)
{
    const str nm = ev->GetString(1);
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (!m->stage || str::icmp(m->name, nm)) {
            continue;
        }
        stageProp_t *p = new stageProp_t;
        p->model  = ev->GetString(2);
        p->tag    = ev->GetString(3);
        p->when   = ev->GetString(4);
        for (int k = 0; k < 7; k++) {
            p->xf[k] = ev->GetFloat(5 + k);
        }
        p->handle = 0;
        m->stage->props.AddObject(p);
        return;
    }
}

float UIScene3D::StageRand(stage_t *s, float a, float b)
{
    s->rng ^= s->rng << 13;
    s->rng ^= s->rng >> 17;
    s->rng ^= s->rng << 5;
    return a + (b - a) * ((s->rng & 0xFFFFFF) / 16777215.0f);
}

void UIScene3D::StageSetAnim(stage_t *s, const str& alts, bool loop, float rate)
{
    if (!s->cur.alts.length() || str::cmp(s->cur.alts, alts) || s->cur.loop != loop) {
        s->prev        = s->cur;
        s->blendT0     = s->clock;
        s->cur.alts    = alts;
        s->cur.t0      = s->clock;
        s->cur.loop    = loop;
        s->cur.rate    = rate;
    }
}

// one staged actor: idle -> (weighted) cycle -> idle ...; frozen when dt == 0 (camera away from home)
void UIScene3D::StageUpdate(sceneModel_t *m, dtiki_t *tiki, float dt)
{
    stage_t *s = m->stage;
    s->clock += dt;
    if (s->state == 0) {
        StageSetAnim(s, s->idle, true, 1.0f);
        s->timer = StageRand(s, s->idleMin, s->idleMax);
        s->state = 1;
        return;
    }
    if (dt <= 0.0f) {
        return;
    }
    if (s->state == 1) {
        s->timer -= dt;
        if (s->timer > 0.0f) {
            return;
        }
        const int nc = s->cycles.NumObjects();
        if (nc <= 0) {
            s->timer = 3.0f;
            return;
        }
        float tot = 0.0f;
        for (int i = 1; i <= nc; i++) {
            tot += s->cycles.ObjectAt(i)->weight;
        }
        float r = StageRand(s, 0.0f, tot);
        int   pick = nc - 1;
        for (int i = 1; i <= nc; i++) {
            r -= s->cycles.ObjectAt(i)->weight;
            if (r <= 0.0f) {
                pick = i - 1;
                break;
            }
        }
        stageCycle_t *c = s->cycles.ObjectAt(pick + 1);
        s->cyc    = pick;
        s->tok    = 0;
        s->total  = StageRand(s, c->tmin, c->tmax);
        s->cycT0  = s->clock;
        s->timer  = 0.0f;
        s->state  = 2;
        return;
    }
    // state 2: the cycle's animation sequence
    stageCycle_t *c = s->cycles.ObjectAt(s->cyc + 1);
    const char   *p = c->seq.c_str();
    for (int k = 0; k < s->tok && *p; k++) {
        const char *e = strchr(p, ',');
        if (!e) {
            p += strlen(p);
            break;
        }
        p = e + 1;
    }
    if (!*p) {
        StageSetAnim(s, s->idle, true, 1.0f);
        s->timer = StageRand(s, s->idleMin, s->idleMax);
        s->state = 1;
        return;
    }
    const char *e = strchr(p, ',');
    char        tok[96];
    size_t      n = e ? (size_t)(e - p) : strlen(p);
    if (n >= sizeof(tok)) {
        n = sizeof(tok) - 1;
    }
    memcpy(tok, p, n);
    tok[n] = 0;
    bool loop = false;
    if (n > 0 && tok[n - 1] == '~') {
        loop       = true;
        tok[n - 1] = 0;
    }
    const str alts(tok);
    if (s->timer == 0.0f) {
        StageSetAnim(s, alts, loop, 1.0f);
        s->timer = 0.001f;
        s->seqT0 = s->clock;
    }
    const int   idx    = DirResolve(tiki, alts);
    const float len    = idx >= 0 ? TIKI_Anim_Time(tiki, idx) : 1.0f;
    const float run    = s->clock - s->seqT0;
    const float stayed = s->clock - s->cycT0;
    bool        done;
    if (loop) {
        done = stayed >= s->total && run >= 1.5f;
    } else {
        done = run >= len - 0.05f || (stayed >= s->total && run >= 2.0f);
    }
    if (done) {
        s->tok++;
        s->timer = 0.0f;
    }
}

void UIScene3D::SceneHot(Event *ev)
{
    sceneHot_t *h = new sceneHot_t;
    h->name       = ev->GetString(1);
    h->pos[0]     = ev->GetFloat(2);
    h->pos[1]     = ev->GetFloat(3);
    h->pos[2]     = ev->GetFloat(4);
    h->radius     = ev->GetFloat(5);
    h->command    = ev->GetString(6);
    h->caption    = ev->NumArgs() >= 7 ? ev->GetString(7) : "";
    h->widget     = ev->NumArgs() >= 8 ? ev->GetString(8) : "";
    h->stop       = ev->NumArgs() >= 9 ? (int)ev->GetFloat(9) : -1;
    h->box[0] = h->box[1] = h->box[2] = h->box[3] = 0.0f;
    h->glow   = 0.0f;
    h->fxPeriod = 0.0f;
    h->fxOn     = false;
    h->fxNext   = 0;
    m_hots.AddObject(h);
}

void UIScene3D::SceneLabel(Event *ev)
{
    sceneLabel_t *l = new sceneLabel_t;
    l->widget = ev->GetString(1);
    l->c[0]   = ev->GetFloat(2);
    l->c[1]   = ev->GetFloat(3);
    l->c[2]   = ev->GetFloat(4);
    l->hw     = ev->GetFloat(5);
    l->hh     = ev->GetFloat(6);
    m_labels.AddObject(l);
}

void UIScene3D::SceneHotBox(Event *ev)
{
    const str nm = ev->GetString(1);
    for (int i = 1; i <= m_hots.NumObjects(); i++) {
        sceneHot_t *h = m_hots.ObjectAt(i);
        if (!str::icmp(h->name, nm)) {
            h->box[0] = ev->GetFloat(2);
            h->box[1] = ev->GetFloat(3);
            h->box[2] = ev->GetFloat(4);
            h->box[3] = ev->GetFloat(5);
            return;
        }
    }
}

void UIScene3D::SceneHotFx(Event *ev)
{
    const str nm = ev->GetString(1);
    for (int i = 1; i <= m_hots.NumObjects(); i++) {
        sceneHot_t *h = m_hots.ObjectAt(i);
        if (!str::icmp(h->name, nm)) {
            h->fxSound     = ev->GetString(2);
            h->fxPeriod    = ev->GetFloat(3);
            h->fxAnimModel = ev->NumArgs() >= 4 ? ev->GetString(4) : "";
            h->fxAnim      = ev->NumArgs() >= 5 ? ev->GetString(5) : "";
            h->fxShow      = ev->NumArgs() >= 6 ? ev->GetString(6) : "";
            h->fxHide      = ev->NumArgs() >= 7 ? ev->GetString(7) : "";
            h->fxOn        = false;
            h->fxNext      = 0;
            return;
        }
    }
    Com_Printf("scenehotfx: no hotspot '%s'\n", nm.c_str());
}

void UIScene3D::HotFxApply(sceneHot_t *h, bool on)
{
    h->fxOn = on;
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        bool animHit = false;
        if (h->fxAnimModel.length() && h->fxAnimModel != "-") {       // a '|' list: several models play the anim (both projector reels)
            const char *pp = h->fxAnimModel.c_str();
            while (*pp && !animHit) {
                const char *e = strchr(pp, '|');
                char        tok[128];
                const size_t n = e ? (size_t)(e - pp) : strlen(pp);
                Q_strncpyz(tok, pp, n + 1 < sizeof(tok) ? n + 1 : sizeof(tok));
                animHit = ModelMatches(i, m, str(tok));
                pp += n + (e ? 1 : 0);
            }
        }
        if (animHit) {
            m->ovSeq    = on ? h->fxAnim : str("");
            m->ovOnce   = false;
            m->ovOffset = 0.0f;
            m->ovStart  = uid.time;
        }
        if (h->fxShow.length() && h->fxShow != "-" && ModelMatches(i, m, h->fxShow)) {
            m->hidden = !on;
        }
        if (h->fxHide.length() && h->fxHide != "-" && ModelMatches(i, m, h->fxHide)) {
            m->hidden = on;
        }
    }
    h->fxNext = uid.time;
}

void UIScene3D::SceneLight(Event *ev)
{
    sceneLight_t *l = new sceneLight_t;
    for (int i = 0; i < 3; i++) {
        l->org[i]   = ev->GetFloat(1 + i);
        l->color[i] = ev->GetFloat(5 + i);
    }
    l->radius = ev->GetFloat(4);
    m_lights.AddObject(l);
}

void UIScene3D::Project(const vec3_t p, const vec3_t org, vec3_t axis[3], float w, float h, float fovx, float fovy, float *sx, float *sy, float *depth) const
{
    vec3_t d;
    VectorSubtract(p, org, d);
    const float x = DotProduct(d, axis[0]);
    const float y = DotProduct(d, axis[1]);
    const float z = DotProduct(d, axis[2]);
    *depth        = x;
    if (x < 1.0f) {
        *sx = *sy = -99999.0f;
        return;
    }
    *sx = w * 0.5f - (y / x) * (w * 0.5f) / tan(fovx * M_PI / 360.0);
    *sy = h * 0.5f - (z / x) * (h * 0.5f) / tan(fovy * M_PI / 360.0);
}

// [user 2026-11-11] "instead of the load bar when you launch the game, just keep the moh emblem spinning we have as the
// intro, make it load behind that": the launch memorial (cl_ui.cpp UI_MemorialDraw) calls this every frame, so the boot
// load of every room runs under its medal; the memorial holds until nothing is left. Returns what is left (0 = done,
// or nothing to do: no 3D menu / not the boot load).
int UI_SceneBootPump(int budgetMs)
{
    if (!s_sceneBootAll || !s_numScenes) {
        return 0;
    }
    s_loadFrames++;
    const int left = SceneLoadStep(s_allScenes[0], budgetMs);
    if (!left) {
        s_sceneBootAll   = false;
        s_sceneBgPending = false;
        s_loadProgress   = -1.0f;
    }
    return left;
}

// [bug-14361] Only the room itself lifts its loading veil, in the draw after its last model. A client that connects or
// loads a map before that (+connect, a console join, the memorial skipped or off) never draws the room again: the veil
// stayed up, black over the whole game, until the menu came back. Called once a frame between the menus and the veil:
// once the client is on its way into a game, a loading veil whose room was not drawn in this frame goes. A 3D menu
// opened in the game draws every frame while it loads and keeps its veil; the `uiveil` dips never set s_loadCoverUp.
// The load itself is left as it is: the room resumes it, behind a fresh veil, when it is drawn again.
void UI_SceneLoadCoverCheck(void)
{
    const bool drawn = s_loadCoverDrawn;

    s_loadCoverDrawn = false;
    if (!s_loadCoverUp || drawn) {
        return;
    }
    if (!UI_LeftMainMenu()) {
        // [bug-14724] a full-screen menu lies over the room that is loading (the What's New card after an update, with the
        // opening emblem off): the room is not drawn, so nothing moved its load on and the veil hid that menu for good. Go
        // on with the load here and lift the veil when it is done.
        if (s_numScenes) {
            s_loadFrames++;
            if (!SceneLoadStep(s_allScenes[0], 30)) {
                s_sceneBootAll   = false;
                s_sceneBgPending = false;
                s_loadProgress   = -1.0f;
                s_loadCoverUp    = false;
                UIWidget::VeilSnap(1.0f);
                UIWidget::VeilTo(0.0f, 0.3f);
                Com_Printf("^~^~^ MENULOAD cover lifted: the rooms were loaded under another menu\n");
            }
        }
        return;
    }
    s_loadCoverUp = false;
    UIWidget::VeilSnap(0.0f);
    Com_Printf("^~^~^ MENULOAD cover lifted: the client left the menu before its room was loaded\n");
}

void UIScene3D::OnClick(Event *ev)
{
    if (m_hover >= 0 && m_hover < m_hots.NumObjects() && !UIWidget::CamMoveActive()) {
        const str cmd = m_hots.ObjectAt(m_hover + 1)->command;
        Cbuf_AddText(va("%s\n", cmd.c_str()));
    }
}

void UIScene3D::Draw(void)
{
    const float W = (float)uid.vidWidth, H = (float)uid.vidHeight;

    CheckEpoch();
    if (m_readyEpoch != s_sceneRendererEpoch || s_sceneBootAll) {
        // [menuload] this room (at boot: any room) is not registered: the loading veil and a step of the load, never a part-built room
        if (!s_loadMark) {
            UI_SceneLoadMark("menu");
        }
        s_loadFrames++;
        const int left   = SceneLoadStep(this, 50);
        s_sceneBootAll   = s_sceneBootAll && left > 0;
        s_sceneBgPending = left > 0;
        if (m_readyEpoch != s_sceneRendererEpoch || s_sceneBootAll) {
            UIWidget::VeilSnap(1.0f);
            m_loadVeil       = true;
            s_loadCoverUp    = true;
            s_loadCoverDrawn = true;
            return;
        }
        s_bgStart = Sys_Milliseconds();
        s_loadProgress = -1.0f;
        if (m_loadVeil) {
            m_loadVeil    = false;
            s_loadCoverUp = false;
            UIWidget::VeilSnap(1.0f);
            UIWidget::VeilTo(0.0f, 0.3f);
        }
    }
    if (s_loadMark && Cvar_VariableIntegerValue("ui_scene_debug")) {
        for (int i = 0; i < s_numScenes; i++) {
            UIScene3D *s = s_allScenes[i];
            int        n = 0;
            for (int k = 1; k <= s->m_models.NumObjects(); k++) {
                n += s->m_models.ObjectAt(k)->handle == 0;
            }
            Com_Printf("^~^~^ SCENELIST %d %p '%s' models=%d unreg=%d ready=%d epoch=%d/%d\n", i, (void *)s, s->getName(), s->m_models.NumObjects(), n,
                       s->m_readyEpoch, s->m_rendEpoch, s_sceneRendererEpoch);
        }
    }
    if (s_loadMark) {
        Com_Printf("^~^~^ MENULOAD ready why=%s ms=%d models=%d reg_ms=%d frames=%d scenes=%d\n", s_loadWhy, Sys_Milliseconds() - s_loadMark,
                   s_loadModels, s_loadRegMs, s_loadFrames, s_numScenes);
        s_loadMark = 0;
    } else if (s_sceneBgPending) {
        // the other rooms, a few ms of models a frame, while this one is on screen
        if (!s_bgStart) {
            s_bgStart = Sys_Milliseconds();
        }
        s_sceneBgPending = SceneLoadStep(this, 4) > 0; // ~4 ms of models (at least one) a frame
        s_loadProgress   = -1.0f;        // (no bar over a live room)
        if (!s_sceneBgPending) {
            Com_Printf("^~^~^ MENULOAD background done ms=%d models=%d\n", Sys_Milliseconds() - s_bgStart, s_loadModels);
            s_bgStart = 0;
        }
    } else {
        SceneBenchPump(); // the menu is up and nothing is loading: the bench's next guns
    }

    // BACK from the opened menu: the widget is shown again away from home -> fly home by itself
    // [debug] ui_scene_pose "x y z pitch yaw roll fov": hold the camera on that pose (no fly, no auto-return)
    const char *forcePose = Cvar_VariableString("ui_scene_pose");
    if (forcePose && forcePose[0]) {
        float v[7] = {0};
        if (sscanf(forcePose, "%f %f %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) == 7) {
            for (int i = 0; i < 3; i++) {
                m_cur.org[i] = v[i];
                m_cur.ang[i] = v[3 + i];
            }
            m_cur.fov = v[6];
            m_flying  = false;
        } else {
            forcePose = NULL;
        }
    }
    // a flat menu pushed over the scene stops its Draw (the camera fly may be frozen half way): when the scene is drawn again after a hotspot announced the leave
    // (sceneleave), finish that fly and fly back at once
    const bool resumed = m_leaving && m_lastDraw && uid.time - m_lastDraw > 150;
    if (resumed && m_flying) {
        m_cur    = m_to;
        m_flying = false;
    }
    {
        const cam_t& tgt = m_retSet ? m_ret : m_home;
        // 1500 ms: a covered scene (a flat menu opened over it) is away for seconds; a render hitch (lazy model / shader load, ~800 ms seen) must not fly the camera home
        if (!(forcePose && forcePose[0]) && m_lastDraw && (resumed || uid.time - m_lastDraw > 1500) && !m_flying && (VectorCompare(m_cur.org, tgt.org) == 0 || m_cur.fov != tgt.fov)) {
            StartFly(tgt, 0.6f);
            m_leaving = false;
        }
    }
    if (resumed && m_leaveSoft) {
        m_leaving   = false;
        m_leaveSoft = false;
    } else if (resumed) {
        m_leaving = false;
        UIWidget::VeilSnap(1.0f);          // BACK from a flat menu: dip - black first, then the attic fades up while the camera flies home
        UIWidget::VeilTo(0.0f, 0.24f);
    }
    m_lastDraw = uid.time;
    if (m_root) {
        s_rootScene = this;
        s_rootDrawn = uid.time;
    }

    if (m_flying) {
        const bool  skipped = UIWidget::s_camSkipMs >= m_flyStart;
        float       u       = (m_flyDur > 0 && !skipped) ? (uid.time - m_flyStart) / (1000.0f * m_flyDur) : 1.0f;
        u                   = u < 0 ? 0 : (u > 1 ? 1 : u);
        const float e       = u * u * (3.0f - 2.0f * u);
        for (int i = 0; i < 3; i++) {
            m_cur.org[i] = m_from.org[i] + (m_to.org[i] - m_from.org[i]) * e;
            float da     = m_to.ang[i] - m_from.ang[i];
            da           = da - 360.0f * floor(da / 360.0f + 0.5f);       // shortest way round
            m_cur.ang[i] = m_from.ang[i] + da * e;
        }
        m_cur.fov = m_from.fov + (m_to.fov - m_from.fov) * e;
        if (u >= 1.0f) {
            m_cur    = m_to; // land EXACTLY on the target: from + (to - from) * 1 is not always to in floats (the chalk's at-home test)
            m_flying = false;
            m_snap   = true;
        }
    }

    const float fovy = m_cur.fov;
    const float fovx = 2.0f * atan(tan(fovy * M_PI / 360.0) * W / H) * 180.0f / M_PI;

    refdef_t rd {};
    rd.x       = 0;
    rd.y       = 0;
    rd.width   = (int)W;
    rd.height  = (int)H;
    rd.fov_x   = fovx;
    rd.fov_y   = fovy;
    rd.rdflags = RDF_HUD | RDF_NOWORLDMODEL;
    rd.time    = uid.time;
    VectorCopy(m_cur.org, rd.vieworg);
    AnglesToAxis(m_cur.ang, rd.viewaxis);

    if (m_drawn == 0) {
        // coin flip per choice group (each time the world loads): keep exactly one member of every group
        for (int i = 1; i <= m_models.NumObjects(); i++) {
            sceneModel_t *a = m_models.ObjectAt(i);
            if (!a->group.length()) {
                continue;
            }
            int members[16], n = 0;
            for (int j = 1; j <= m_models.NumObjects() && n < 16; j++) {
                if (!str::cmp(m_models.ObjectAt(j)->group, a->group)) {
                    members[n++] = j;
                }
            }
            if (!n || members[0] != i) {
                continue;          // roll each group once, from its first member
            }
            const unsigned seed = (unsigned)Sys_Milliseconds() * 2654435761u + (unsigned)i * 40503u;
            const int      pick = n ? (int)((seed >> 12) % (unsigned)n) : 0;
            for (int k = 0; k < n; k++) {
                m_models.ObjectAt(members[k])->off = (k != pick);
            }
            if (Cvar_VariableIntegerValue("ui_scene_debug")) {
                Com_Printf("^~^~^ SCENE3D choice '%s': member %d of %d -> %s\n", a->group.c_str(), pick + 1, n, m_models.ObjectAt(members[pick])->name.c_str());
            }
        }
    }
    m_drawn++;
    re.ClearScene();
    for (int i = 1; i <= m_lights.NumObjects(); i++) {
        sceneLight_t *l = m_lights.ObjectAt(i);
        re.AddLightToScene(l->org, l->radius, l->color[0], l->color[1], l->color[2], 0);
    }
    const bool dbg = Cvar_VariableIntegerValue("ui_scene_debug") != 0;
    const char *lifeCv0 = Cvar_VariableString("ui_atticActorLife");      // unset = on; 0 = the actors stand in a static idle
    const bool  lifeOn  = !lifeCv0[0] || atoi(lifeCv0) != 0;
    float       stageDt = 0.0f;
    {
        // staged actors advance only while the camera rests at the home view (frozen during a fly / at the shelf)
        // [v1.10.42] user: "they tend to freeze anims when you jump from options and other places instead of constantly doing them" - the
        // exact home-pose compare missed a camera that came back a hair off home, so the cast stayed frozen. They live all the time now.
        const bool atHome0 = true;
        if (m_stageLast && atHome0) {
            stageDt = (uid.time - m_stageLast) * 0.001f / UIWidget::CamSlow();
            if (stageDt > 0.1f) {
                stageDt = 0.1f;
            }
        }
        m_stageLast = uid.time;
    }
    for (int i = 1; i <= m_models.NumObjects(); i++) {
        sceneModel_t *m = m_models.ObjectAt(i);
        if (m->off) {
            continue;
        }
        if (!m->handle) {
            const int t0 = Sys_Milliseconds();
            m->handle = re.RegisterModel(m->name.c_str());
            // [menuload] should never happen any more (RegisterPending covers every model): a room drew something it had not loaded
            Com_Printf("^~^~^ MENULOAD late model %s %d ms\n", m->name.c_str(), Sys_Milliseconds() - t0);
            if (dbg) {
                Com_Printf("^~^~^ SCENE3D load %s %d ms\n", m->name.c_str(), Sys_Milliseconds() - t0);
            }
            if (!m->handle) {
                m->handle = -1;
            } else if (Cvar_VariableIntegerValue("ui_atticStageDbg")) {
                vec3_t bmn, bmx;
                re.ModelBounds(m->handle, bmn, bmx);
                Com_Printf("^~^~^ MODELBOUNDS %s mins %.1f %.1f %.1f maxs %.1f %.1f %.1f\n", m->name.c_str(), bmn[0], bmn[1], bmn[2], bmx[0], bmx[1], bmx[2]);
            }
        }
        if (m->handle <= 0 || m->hidden) {
            continue;          // scenemodelhide: registered, not drawn
        }
        if (m->gateCvar.length()) {
            const char *cv = Cvar_VariableString(m->gateCvar.c_str());
            char       *e1, *e2;
            const double a = strtod(cv, &e1), b = strtod(m->gateVal.c_str(), &e2);
            const bool numeric = *cv && !*e1 && m->gateVal.length() && !*e2;
            if (numeric ? a != b : Q_stricmp(cv, m->gateVal.c_str()) != 0) {
                continue;      // scenemodelcvar: not this one's turn
            }
        }
        refEntity_t ent {};
        ent.scale        = 1.0f;
        ent.hModel       = m->handle;
        ent.entityNumber = ENTITYNUM_NONE;
        ent.tiki         = re.R_Model_GetHandle(m->handle);
        if (!ent.tiki) {
            continue;
        }
        if (m->lookFmt.length()) {
            // scenemodellook: the player's worn coop character takes the urc model's place (same spot, anims, props)
            LookResolve(m, false);
            dtiki_t *lt = m->lookHandle > 0 ? re.R_Model_GetHandle(m->lookHandle) : NULL;
            if (lt) {
                ent.hModel = m->lookHandle;
                ent.tiki   = lt;
                if (m->lookGlove > 0) {
                    // the armory's glove recipe (cl_invrender.cpp): a skin index on the hand surface, MDL_SURFACE_SKININDEX bit layout
                    const int bits = (m->lookGlove & 3) | ((m->lookGlove & 4) << 4);
                    for (int s = 0; s < lt->num_surfaces && s < MAX_MODEL_SURFACES; s++) {
                        if (!Q_stricmp(lt->surfaces[s].name, "hand")) {
                            ent.surfaces[s] = (byte)((ent.surfaces[s] & ~0x43) | bits);
                            break;
                        }
                    }
                }
            }
        }
        VectorCopy(m->origin, ent.origin);
        vec3_t a = {0, m->yaw, 0};
        const int clockKind = SceneClockKind(m->anim);
        if (clockKind) {
            a[2] = -SceneClockAngle(clockKind);      // roll: clockwise seen from the front (the model's +X looks out of the dial)
        }
        const char *lifeCv = Cvar_VariableString("ui_atticActorLife");      // unset = on; 0 = the old static idle
        const bool directed = m_dirOn && m->group.length() && (!lifeCv[0] || atoi(lifeCv) != 0);
        const bool staged   = m->stage != NULL;
        if (staged) {
            if (lifeOn) {
                StageUpdate(m, ent.tiki, stageDt);
            }
            ent.origin[0] = m->stage->pos[0];
            ent.origin[1] = m->stage->pos[1];
            a[1]          = m->stage->yaw;
        }
        if (directed) {
            // the director advances only while the camera rests at the home view (frozen during a fly / at the shelf; a covered scene is not drawn at all)
            const bool atHome = true;   // [v1.10.42] always live, as the staged cast above
            float      dt     = 0.0f;
            if (m_dirLast && atHome) {
                dt = (uid.time - m_dirLast) * 0.001f / UIWidget::CamSlow();
                if (dt > 0.1f) {
                    dt = 0.1f;
                }
            }
            m_dirLast = uid.time;
            if (m_dirFrame != m_drawn) {
                m_dirFrame = m_drawn;
                DirUpdate(ent.tiki, dt);
            }
            ent.origin[0] = m_dPos[0];
            ent.origin[1] = m_dPos[1];
            a[1]          = m_dYaw;
        }
        AnglesToAxis(a, ent.axis);
        ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
        if (m->ovSeq.length() && !staged && !directed) {
            // scenemodelanim: the exposure pull-down still follows the urc's anim field, so a prop does not change brightness when it starts moving
            if (m->anim.length()) {
                ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = 150;
            }
            int         idx = -1;
            const float t   = OverrideAnim(m, ent.tiki, &idx);
            if (idx >= 0) {
                ent.frameInfo[0].index  = idx;
                ent.frameInfo[0].time   = t;
                ent.frameInfo[0].weight = 1.0f;
                ent.actionWeight        = 1.0f;
            }
        } else if (m->anim.length() && staged && lifeOn) {
            stage_t *st = m->stage;
            ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = 150;
            const int idxC = DirResolve(ent.tiki, st->cur.alts);
            const int idxI = DirResolve(ent.tiki, st->idle);
            const int idx0 = idxC >= 0 ? idxC : idxI;
            float     w    = (st->clock - st->blendT0) / 0.30f;
            w              = w < 0.0f ? 0.0f : (w > 1.0f ? 1.0f : w);
            if (idx0 >= 0) {
                ent.frameInfo[0].index  = idx0;
                ent.frameInfo[0].time   = DirAnimTime(ent.tiki, idxC >= 0 ? st->cur.alts : st->idle, st->clock, st->cur, NULL);
                ent.frameInfo[0].weight = w < 1.0f && st->prev.alts.length() ? w : 1.0f;
                ent.actionWeight        = 1.0f;
                if (w < 1.0f && st->prev.alts.length()) {
                    const int idxP = DirResolve(ent.tiki, st->prev.alts);
                    if (idxP >= 0) {
                        ent.frameInfo[1].index  = idxP;
                        ent.frameInfo[1].time   = DirAnimTime(ent.tiki, st->prev.alts, st->clock, st->prev, NULL);
                        ent.frameInfo[1].weight = 1.0f - w;
                    }
                }
            }
        } else if (m->anim.length() && directed) {
            ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = 150;
            const int idxC = DirResolve(ent.tiki, m_aCur.alts);
            const int idxI = DirResolve(ent.tiki, m_idleAlts);
            const int idx0 = idxC >= 0 ? idxC : idxI;
            float     w    = (m_aClock - m_blendT0) / 0.30f;
            w              = w < 0.0f ? 0.0f : (w > 1.0f ? 1.0f : w);
            if (idx0 >= 0) {
                ent.frameInfo[0].index  = idx0;
                ent.frameInfo[0].time   = DirAnimTime(ent.tiki, idxC >= 0 ? m_aCur.alts : m_idleAlts, m_aClock, m_aCur, NULL);
                ent.frameInfo[0].weight = w < 1.0f && m_aPrev.alts.length() ? w : 1.0f;
                ent.actionWeight        = 1.0f;
                if (w < 1.0f && m_aPrev.alts.length()) {
                    const int idxP = DirResolve(ent.tiki, m_aPrev.alts);
                    if (idxP >= 0) {
                        ent.frameInfo[1].index  = idxP;
                        ent.frameInfo[1].time   = DirAnimTime(ent.tiki, m_aPrev.alts, m_aClock, m_aPrev, NULL);
                        ent.frameInfo[1].weight = 1.0f - w;
                    }
                }
            }
        } else if (clockKind) {
            // a clock hand: bind pose, turned by the roll above; no skc time (its clock_* anim is the old engines' fixed pose)
        } else if (m->anim.length()) {
            ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = 150;   // actors are fullbright without a world: pull them down to the room's exposure
            const int idx = TIKI_Anim_NumForName(ent.tiki, m->anim.c_str());
            if (idx >= 0) {
                if (!m->animStart) {
                    m->animStart = uid.time;
                }
                float t   = (uid.time - m->animStart) * 0.001f / UIWidget::CamSlow();   // ui_camslow (video capture): the actor idles on the slowed clock too
                float len = TIKI_Anim_Time(ent.tiki, idx);
                if (len > 0.05f) {
                    t = t - len * floor(t / len);
                }
                ent.frameInfo[0].index  = idx;
                ent.frameInfo[0].time   = t;
                ent.frameInfo[0].weight = 1.0f;
                ent.actionWeight        = 1.0f;
            }
        }
        if (m->hide.length() && ent.tiki->num_surfaces > 0) {
            for (int sidx = 0; sidx < ent.tiki->num_surfaces && sidx < MAX_MODEL_SURFACES; sidx++) {
                const char *sn = ent.tiki->surfaces[sidx].name;
                const char *h  = m->hide.c_str();
                const size_t L = strlen(sn);
                while (*h) {
                    const char *e = strchr(h, ',');
                    const size_t n = e ? (size_t)(e - h) : strlen(h);
                    if (n == L && !Q_stricmpn(sn, h, (int)n)) {
                        ent.surfaces[sidx] |= TIKI_SURF_NODRAW;
                    }
                    h += n + (e ? 1 : 0);
                }
            }
        }
        if (m->wxRole) {
            WxEntityColor(WxUpdate(), m->wxRole, m->wxKey, ent.shaderRGBA);
            if (m->wxRole == 7) {
                const wxPlaneSlot_t& pl = s_wxPl[(m->wxKey >> 3) & 3][m->wxKey & 7];
                if (!pl.on) {
                    continue;
                }
                VectorCopy(pl.org, ent.origin);
                const vec3_t pa = {0.0f, pl.yaw, 0.0f};
                AnglesToAxis(pa, ent.axis);
                if (Cvar_VariableIntegerValue("ui_wxDebug") > 1) {
                    Com_Printf("^~^~^ WXPLANE draw %s at %.0f %.0f %.0f rgba %d %d %d %d\n", m->name.c_str(), ent.origin[0], ent.origin[1], ent.origin[2],
                               ent.shaderRGBA[0], ent.shaderRGBA[1], ent.shaderRGBA[2], ent.shaderRGBA[3]);
                }
            }
            if ((m->wxRole == 1 || m->wxRole == 4 || m->wxRole == 6) ? !(ent.shaderRGBA[0] | ent.shaderRGBA[1] | ent.shaderRGBA[2]) : !ent.shaderRGBA[3]) {
                continue;      // an invisible layer this frame: not drawn
            }
        }
        if (dbg && m->anim.length()) Com_Printf("^~^~^ SCENE3D actor add idx tiki=%p surfs=%d\n", (void *)ent.tiki, ent.tiki->num_surfaces);
        re.AddRefEntityToScene(&ent, ENTITYNUM_NONE);
        if (m->lookFmt.length() && ent.hModel == m->lookHandle && m->lookHelm > 0) {
            // the worn helmet on the head, seated as the armory preview seats it (identity transform on the bone)
            CL_CompositeAttachOnTagXf(ent, m->lookHelm, "Bip01 Head", NULL);
        }
        if (m->stage && lifeOn) {
            stage_t *st = m->stage;
            for (int k = 1; k <= st->props.NumObjects(); k++) {
                stageProp_t *pr = st->props.ObjectAt(k);
                if (pr->when.length() && !strstr(st->cur.alts.c_str(), pr->when.c_str())) {
                    continue;
                }
                if (!pr->handle) {
                    pr->handle = re.RegisterModel(pr->model.c_str());
                    Com_Printf("^~^~^ MENULOAD late prop %s\n", pr->model.c_str());
                    if (!pr->handle) {
                        pr->handle = -1;
                    }
                }
                if (pr->handle > 0) {
                    CL_CompositeAttachOnTagXf(ent, pr->handle, pr->tag.c_str(), pr->xf);
                }
            }
            if (Cvar_VariableIntegerValue("ui_atticStageDbg")) {
                static int lastDbg = 0;
                if (uid.time - lastDbg > 500) {
                    lastDbg = uid.time;
                    static const char *tags[] = {"Bip01 L Hand", "Bip01 R Hand", "tag_weapon_left", "tag_weapon_right", "Bip01 L Finger1", "Bip01 R Finger1", "Bip01 Head"};
                    for (int q = 0; q < 7; q++) {
                        const int tn = TIKI_Tag_NameToNum(ent.tiki, tags[q]);
                        if (tn < 0) {
                            Com_Printf("^~^~^ STAGEDBG %s tag %s MISSING\n", m->name.c_str(), tags[q]);
                            continue;
                        }
                        re.ForceUpdatePose(&ent);
                        orientation_t o = re.TIKI_Orientation(&ent, tn);
                        vec3_t        wv;
                        MatrixTransformVector(o.origin, ent.axis, wv);
                        VectorAdd(wv, ent.origin, wv);
                        Com_Printf("^~^~^ STAGEDBG %s %s %.1f %.1f %.1f anim=%s\n", m->name.c_str(), tags[q], wv[0], wv[1], wv[2], st->cur.alts.c_str());
                    }
                }
            }
        }
        if (dbg && m->anim.length()) Com_Printf("^~^~^ SCENE3D actor added\n");
    }
    if (dbg) Com_Printf("^~^~^ SCENE3D render begin\n");
    if (dbg) {
        static int lastMs = 0, nf = 0, accMs = 0;
        const int  nowMs = Sys_Milliseconds();
        if (lastMs) {
            accMs += nowMs - lastMs;
            if (++nf == 240) {
                Com_Printf("^~^~^ SCENE3D frame %.2f ms avg (%.0f fps) over 240 frames, %dx%d\n", accMs / 240.0f, 240000.0f / accMs, (int)W, (int)H);
                nf = accMs = 0;
            }
        }
        lastMs = nowMs;
    }
    const int tr0 = Sys_Milliseconds();
    if (m_hasWx && clc.state != CA_ACTIVE) {                                // [rain73] dynamic rain: streaks outdoors + drops on the glass
        static int lastRain = 0;
        const float rdt     = lastRain ? (uid.time - lastRain) * 0.001f : 0.0f;
        lastRain            = uid.time;
        const auto r0 = std::chrono::steady_clock::now();
        WxRainDraw(WxUpdate(), rd.vieworg, rdt);
        if (Cvar_VariableIntegerValue("ui_wxDebug")) {                       // [rain73] QA: the dynamic rain's CPU per frame
            static double us = 0.0, mx = 0.0;
            static int    nf = 0;
            const double  d  = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - r0).count();
            us += d;
            mx = d > mx ? d : mx;
            if (++nf == 240) {
                Com_Printf("^~^~^ WXRAIN cpu %.3f ms/frame avg, %.3f max (240 frames), I %.2f F %.2f drops %d/%d\n", us / 240000.0, mx / 1000.0,
                           WxUpdate().intensity, WxUpdate().fog, s_wxNDrops[0], s_wxNDrops[1]);
                us = mx = 0.0;
                nf = 0;
            }
        }
    }
    re.RenderScene(&rd);
    if (dbg) {
        static int   n = 0, acc = 0;
        acc += Sys_Milliseconds() - tr0;
        if (++n == 120) {
            Com_Printf("^~^~^ SCENE3D RenderScene cpu %.2f ms/frame (120 frames)\n", acc / 120.0f);
            n = acc = 0;
        }
    }

    // hotspots follow the camera. A hotspot with a focus widget re-frames that sibling Button to its projected rect, so the stock input stack (mouse hover/click,
    // keyboard + D-pad focus moves the cursor onto it, A/Enter) drives it; the button's own hovercommand sets ui_scene_hot. Unbound hotspots use a plain cursor test.
    int   hover = -1;
    float best  = 1e9f;
    const bool cvarDriven = Cvar_VariableIntegerValue("ui_scene_hot") > 0;
    for (int i = 1; i <= m_hots.NumObjects(); i++) {
        sceneHot_t *h = m_hots.ObjectAt(i);
        float       sx, sy, depth;
        Project(h->pos, rd.vieworg, rd.viewaxis, W, H, fovx, fovy, &sx, &sy, &depth);
        const bool  stopOk = h->stop < 0 || Cvar_VariableIntegerValue("ui_atcStop") == h->stop;
        const float rpx = depth > 1.0f ? h->radius / depth * (H * 0.5f) / tan(fovy * M_PI / 360.0) : 0.0f;
        if (Cvar_VariableIntegerValue("ui_scene_hotdump")) { // [film room] where each hotspot projects (one frame)
            Com_Printf("^~^~^ SCENEHOT %s sx=%.0f sy=%.0f r=%.0f depth=%.0f W=%.0f H=%.0f w=%s\n", h->name.c_str(), sx, sy, rpx, depth, W, H, h->widget.c_str());
        }
        if (h->widget.length()) {
            if (!h->w && m_parent) {
                h->w = m_parent->FindWidgetByName(h->widget.c_str());
            }
            if (h->w) {
                const bool live = depth > 1.0f && !m_flying && stopOk;
                // frame is relative to the parent container, whose origin is this widget's screen origin
                if (live && m_snap) {
                    m_snap = false;
                    if (Cvar_VariableIntegerValue("ui_keyNavActive")) {
                        CL_SetMousePos((int)sx, (int)sy);
                    }
                }
                float hx = rpx, hy = rpx, cx = sx, cy = sy;
                if (h->box[2] > 0.0f) {
                    const float k = H / 1080.0f;
                    cx += h->box[0] * k;
                    cy += h->box[1] * k;
                    hx = h->box[2] * k;
                    hy = h->box[3] * k;
                }
                h->w->setFrame(UIRect2D(live ? cx - hx - m_screenframe.pos.x : -9999.0f, live ? cy - hy - m_screenframe.pos.y : -9999.0f, live ? hx * 2.0f : 1.0f, live ? hy * 2.0f : 1.0f));
            }
            continue;
        }
        if (depth < 1.0f || !stopOk) {
            continue;
        }
        const float dx = uid.mouseX - sx, dy = uid.mouseY - sy;
        if (dx * dx + dy * dy <= rpx * rpx && depth < best) {
            best  = depth;
            hover = i - 1;
        }
    }
    {
        // chalk captions: frame each label to its 3D board while the camera rests at home; off-screen otherwise
        // [v1.10.47] user: "after you go into any one of the menus the chalk stops working" - the flight back from a door / submenu
        // lands a hair off home (float error), and an EXACT compare then hid the captions for good. Near enough is home.
        vec3_t     dHome;
        VectorSubtract(m_cur.org, m_home.org, dHome);
        const bool atHomeL = !m_flying && VectorLength(dHome) < 1.0f && fabsf(m_cur.fov - m_home.fov) < 0.5f;
        for (int i = 1; i <= m_labels.NumObjects(); i++) {
            sceneLabel_t *l = m_labels.ObjectAt(i);
            if (!l->w && m_parent) {
                l->w = m_parent->FindWidgetByName(l->widget.c_str());
            }
            if (!l->w) {
                continue;
            }
            float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
            bool  ok = atHomeL;
            for (int k = 0; k < 4 && ok; k++) {
                vec3_t p = {l->c[0], l->c[1] + ((k & 1) ? l->hw : -l->hw), l->c[2] + ((k & 2) ? l->hh : -l->hh)};
                float  sx, sy, depth;
                Project(p, rd.vieworg, rd.viewaxis, W, H, fovx, fovy, &sx, &sy, &depth);
                if (depth < 1.0f) {
                    ok = false;
                    break;
                }
                minx = sx < minx ? sx : minx;
                maxx = sx > maxx ? sx : maxx;
                miny = sy < miny ? sy : miny;
                maxy = sy > maxy ? sy : maxy;
            }
            l->w->setFrame(UIRect2D(ok ? minx - m_screenframe.pos.x : -9999.0f, ok ? miny - m_screenframe.pos.y : -9999.0f, ok ? maxx - minx : 1.0f, ok ? maxy - miny : 1.0f));
            // [v1.10.43] user: "font sizes need to be correct for each one so they don't run off" - scale the caption so it fills ~88% of the
            // board's width and ~70% of its height, whichever is tighter, at any resolution and for any caption length.
            if (ok && l->w->getFont() && l->w->getTitle() && l->w->getTitle()[0]) {
                const float tw = (float)l->w->getFont()->getWidth(l->w->getTitle(), -1);
                const float th = (float)l->w->getFont()->getHeight(NULL);
                if (tw > 0.0f && th > 0.0f) {
                    float s  = 0.88f * (maxx - minx) / tw;
                    float s2 = 0.70f * (maxy - miny) / th;
                    if (s2 < s) {
                        s = s2;
                    }
                    l->w->setTextFitScale(s, s);
                }
            }
        }
    }
    m_snap = false;
    bool anyBound = false;
    for (int i = 1; i <= m_hots.NumObjects(); i++) {
        if (m_hots.ObjectAt(i)->widget.length()) {
            anyBound = true;
        }
    }
    if (anyBound) {
        hover = m_flying ? -1 : Cvar_VariableIntegerValue("ui_scene_hot") - 1;          // set by the proxy button's hover / focus commands
        if (hover >= m_hots.NumObjects()) {
            hover = -1;
        }
        m_hover = hover;
    } else if (hover != m_hover) {
        m_hover = hover;
        Cvar_Set("ui_scene_hot", va("%d", hover + 1));    // 1-based hotspot index, 0 = none (enabledcvar compares numerically)
    }
    (void)cvarDriven;
    if (m_peekHot.length() && !(forcePose && forcePose[0])) {
        int idx = 0;
        for (int i = 1; i <= m_hots.NumObjects(); i++) {
            if (m_hots.ObjectAt(i)->name == m_peekHot) {
                idx = i;
            }
        }
        const int raw = Cvar_VariableIntegerValue("ui_scene_hot");
        if (raw != idx) {
            m_peekArm = true;                 // after a turn home, the hotspot must be left once before it can turn the camera again
        }
        vec3_t dOrg;
        VectorSubtract(m_cur.org, m_home.org, dOrg);
        const bool homeOrg = VectorLength(dOrg) < 1.0f && fabsf(m_cur.fov - m_home.fov) < 0.5f;
        if (idx && !m_flying && !m_peeked && m_peekArm && homeOrg && raw == idx && !m_leaving && Cvar_VariableIntegerValue("ui_atcStop") == 0) {
            vec3_t dAng;
            VectorSubtract(m_cur.ang, m_home.ang, dAng);
            if (VectorLength(dAng) < 0.5f) {
                StartFly(m_peek, m_peekSecs);
                m_peeked = true;
            }
        } else if (idx && m_peeked && !m_flying && ((raw > 0 && raw != idx) || uid.mouseX < W * 0.40f)) {
            StartFly(m_home, m_peekSecs);
            m_peeked  = false;
            m_peekArm = false;
            if (raw == idx) {
                Cvar_Set("ui_scene_hot", "0");    // the edge cue / proxy can set it again on the next hover
            }
        }
        if ((m_peeked ? 1 : 0) != m_peekCvar) {
            m_peekCvar = m_peeked ? 1 : 0;
            Cvar_Set("ui_scene_peek", m_peeked ? "1" : "0");
        }
    }
    for (int i = 1; i <= m_hots.NumObjects(); i++) {
        sceneHot_t *h = m_hots.ObjectAt(i);
        if (!h->fxSound.length() && !h->fxAnimModel.length() && !h->fxShow.length() && !h->fxHide.length()) {
            continue;
        }
        // [v1.10.68] ui_scene_fxon <hotspot name>: that hotspot's fx run without a hover and through a fly (the projector runs
        // while the film room's PLAY flies to the screen); the cvar is cleared by the urc when the film starts
        const char *fxon = Cvar_VariableString("ui_scene_fxon");
        const bool on = (i - 1 == m_hover && !m_flying) || (fxon[0] && !str::icmp(h->name, fxon));
        if (on != h->fxOn) {
            HotFxApply(h, on);
        }
        if (on && h->fxSound.length() && h->fxSound != "-" && h->fxPeriod > 0.05f && uid.time >= h->fxNext) {
            S_StartLocalSound(h->fxSound.c_str(), qtrue);
            h->fxNext = uid.time + (int)(h->fxPeriod * 1000.0f);
        }
    }
    set2D();
    if (m_hasWx) {                       // [v1.10.67] a lightning flash lights the room through the window: a faint cool additive wash
        const wxState_t& w = WxUpdate();
        WxAmbience(w, uid.time);
        // (the strike's light in the room is a 3D model now - hzm_wx_roomflash, an additive box round the room drawn without a depth
        // test, role flash: a 2D overlay here came out solid white whatever colour it was given)
    }
    // hover light: the hovered / focused hotspot brightens as if its lamp were turned up - an additive warm glow over the object / area, faded smoothly (~0.2 s) in and out.
    // (The room is baked, so a dynamic light cannot light it; the glow is the 2D stand-in.)  No ring, no caption: the name goes on the chalkboard (scenelabel).
    {
        static UIReggedMaterial *s_glow = NULL;
        if (!s_glow) {
            s_glow = uWinMan.RegisterShader("hzm_hot_glow");
        }
        float dtg = 0.0f;
        if (m_glowLast) {
            dtg = (uid.time - m_glowLast) * 0.001f / UIWidget::CamSlow();
            if (dtg > 0.1f) {
                dtg = 0.1f;
            }
        }
        m_glowLast = uid.time;
        const float stepg = dtg / 0.2f;
        for (int i = 1; i <= m_hots.NumObjects(); i++) {
            sceneHot_t *h      = m_hots.ObjectAt(i);
            const float target = (i - 1 == m_hover && !m_flying) ? 1.0f : 0.0f;
            h->glow += (target > h->glow) ? (target - h->glow < stepg ? target - h->glow : stepg) : -(h->glow - target < stepg ? h->glow - target : stepg);
            if (h->glow < 0.004f || !s_glow) {
                continue;
            }
            float sx, sy, depth;
            Project(h->pos, rd.vieworg, rd.viewaxis, W, H, fovx, fovy, &sx, &sy, &depth);
            if (depth < 1.0f) {
                continue;
            }
            const float rpx = h->radius / depth * (H * 0.5f) / tan(fovy * M_PI / 360.0);
            float       cx = sx, cy = sy, hx = rpx * 1.9f, hy = rpx * 1.9f;
            if (h->box[2] > 0.0f) {
                const float kk = H / 1080.0f;
                cx += h->box[0] * kk;
                cy += h->box[1] * kk;
                hx = h->box[2] * kk * 1.7f;
                hy = h->box[3] * kk * 1.45f;
            }
            const float I = 0.62f * h->glow * h->glow * (3.0f - 2.0f * h->glow);     // smoothstep
            vec4_t      col = {0.42f * I, 0.74f * I, 1.0f * I, 1.0f};                  // the 2D path takes the vertex colour as B,G,R,A: warm lamp light
            uii.Rend_SetColor(col);
            uii.Rend_DrawPicStretched(cx - m_screenframe.pos.x - hx, cy - m_screenframe.pos.y - hy, hx * 2.0f, hy * 2.0f, 0, 0, 1, 1, s_glow->GetMaterial());
        }
    }
}
