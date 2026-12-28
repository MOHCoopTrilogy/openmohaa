/*
===========================================================================
HZM coop - demo editor menu (F1 during demo playback). See cl_demomenu.h for the registration API.

The panel lists every registered tool by section, each line with its shortcut key and its control: an ON/OFF
switch, a -/slider/+ value, a text box or a button. Mouse-driven (its own cursor while open; the camera and the
timeline do not see the mouse), Esc or F1 closes it, the wheel scrolls a tall list. It is drawn over every HUD
mode, never into an F10 render, and only exists while a demo plays - in play F1 is the player's own key.
===========================================================================
*/
#include "client.h"
#include "cl_demomenu.h"

int CL_FontStringWidth(fontheader_t *pFont, const char *pszString, int iMaxLen); // cl_ui.cpp

#define DM_MAX_ITEMS 160 // [v1.10.59] room for the next tools

typedef struct {
    char           section[24];
    char           label[48];
    char           key[16];
    demoMenuKind_t kind;
    char           cvar[64];
    char           cmd[96];
    float          min, max, step;
    char           fmt[16];
} dmItem_t;

static dmItem_t s_dmItems[DM_MAX_ITEMS];
static int      s_dmNumItems;

void CL_DemoMenu_Add(const demoMenuItem_t *in)
{
    dmItem_t *it;
    int       i;

    if (!in || !in->label) {
        return;
    }
    // re-registering the same label (a second init, a vid_restart) replaces the line
    for (i = 0; i < s_dmNumItems; i++) {
        if (!Q_stricmp(s_dmItems[i].label, in->label)) {
            break;
        }
    }
    if (i == s_dmNumItems) {
        if (s_dmNumItems >= DM_MAX_ITEMS) {
            Com_Printf("Demo menu: full, '%s' not added\n", in->label);
            return;
        }
        s_dmNumItems++;
    }
    it = &s_dmItems[i];
    Com_Memset(it, 0, sizeof(*it));
    Q_strncpyz(it->section, in->section ? in->section : "Tools", sizeof(it->section));
    Q_strncpyz(it->label, in->label, sizeof(it->label));
    Q_strncpyz(it->key, in->key ? in->key : "", sizeof(it->key));
    it->kind = in->kind;
    Q_strncpyz(it->cvar, in->cvar ? in->cvar : "", sizeof(it->cvar));
    Q_strncpyz(it->cmd, in->cmd ? in->cmd : "", sizeof(it->cmd));
    it->min  = in->min;
    it->max  = in->max;
    it->step = in->step;
    Q_strncpyz(it->fmt, in->fmt ? in->fmt : "%g", sizeof(it->fmt));
}

/*
==================
the panel
==================
*/
#define DM_MAX_ROWS (DM_MAX_ITEMS * 2)

typedef struct {
    int   item;       // -1 = a section heading
    char  heading[24];
    float x, y, w, h; // screen rect (before scrolling)
} dmRow_t;

static struct {
    qboolean open;
    float    cx, cy;     // cursor
    qboolean placed;
    float    scroll, maxScroll;
    int      drag;       // item whose slider is held, -1 none
    int      edit;       // item whose text box is open, -1 none
    char     text[128];
    int      hover;      // item under the cursor, -1 none
    int      hoverPart;  // 0 the line, 1 '-', 2 slider, 3 '+', 4 the control, 5 close
    // layout of the last frame
    dmRow_t  rows[DM_MAX_ROWS];
    int      numRows;
    float    px, py, pw, ph, s, listTop, listBottom;
    float    ctlX, ctlW; // the control column, relative to a row
} dm = {qfalse, 0, 0, qfalse, 0, 0, -1, -1, "", -1, 0};

qboolean CL_DemoMenu_IsOpen(void)
{
    return dm.open;
}

// HZM coop [v1.10.58] tell cgame, which then hides the key hint under the menu (bug-10370)
static void DM_PublishOpen(void)
{
    if (strcmp(Cvar_VariableString("demo_menuOn"), dm.open ? "1" : "0")) {
        Cvar_Set("demo_menuOn", dm.open ? "1" : "0");
    }
}

void CL_DemoMenu_Close(void)
{
    dm.open = qfalse;
    DM_PublishOpen();
    dm.drag = dm.edit = -1;
}

void CL_DemoMenu_Toggle(void)
{
    if (dm.open) {
        CL_DemoMenu_Close();
        return;
    }
    dm.open = qtrue;
    dm.drag = dm.edit = -1;
    DM_PublishOpen();
    if (!dm.placed) {
        dm.cx     = cls.glconfig.vidWidth * 0.5f;
        dm.cy     = cls.glconfig.vidHeight * 0.5f;
        dm.placed = qtrue;
    }
}

static fontheader_t *DM_Font(void)
{
    return re.LoadFont("verdana-14");
}

static float DM_TextW(const char *t, float scale)
{
    fontheader_t *f = DM_Font();
    return f ? (float)CL_FontStringWidth(f, t, -1) * scale : 0.0f;
}

static void DM_Text(const char *t, float x, float y, float scale, const float *rgba)
{
    fontheader_t *font = DM_Font();
    vec2_t        sc;
    vec4_t        shadow = {0, 0, 0, rgba[3] * 0.8f};
    if (!font) {
        return;
    }
    sc[0] = sc[1] = scale;
    re.SetColor(shadow);
    re.DrawString(font, t, (x + 1.0f) / scale, (y + 1.0f) / scale, -1, sc);
    re.SetColor(rgba);
    re.DrawString(font, t, x / scale, y / scale, -1, sc);
    re.SetColor(NULL);
}

static void DM_Box(float x, float y, float w, float h, const float *rgba)
{
    re.SetColor(rgba);
    re.DrawBox(x, y, w, h);
}

static float DM_Value(const dmItem_t *it)
{
    return it->cvar[0] ? Cvar_VariableValue(it->cvar) : 0.0f;
}

static void DM_Run(const char *text)
{
    Cbuf_ExecuteText(EXEC_NOW, va("%s\n", text));
}

static void DM_SetValue(const dmItem_t *it, float v)
{
    if (it->step > 0) {
        v = it->min + floor((v - it->min) / it->step + 0.5f) * it->step;
    }
    v = v < it->min ? it->min : (v > it->max ? it->max : v);
    if (it->cmd[0]) {
        DM_Run(va("%s %g", it->cmd, v));
    } else if (it->cvar[0]) {
        Cvar_Set(it->cvar, va("%g", v));
    }
}

static void DM_Click(const dmItem_t *it)
{
    switch (it->kind) {
    case DMK_TOGGLE:
        if (it->cmd[0]) {
            DM_Run(it->cmd);
        } else if (it->cvar[0]) {
            Cvar_Set(it->cvar, DM_Value(it) != 0.0f ? "0" : "1");
        }
        break;
    case DMK_ACTION:
        if (it->cmd[0]) {
            DM_Run(it->cmd);
        }
        break;
    case DMK_TEXT:
        dm.edit = (int)(it - s_dmItems);
        Q_strncpyz(dm.text, it->cvar[0] ? Cvar_VariableString(it->cvar) : "", sizeof(dm.text));
        break;
    default:
        break;
    }
}

static void DM_ApplyText(void)
{
    const dmItem_t *it;
    char            clean[128];
    int             i, j = 0;

    if (dm.edit < 0) {
        return;
    }
    it = &s_dmItems[dm.edit];
    for (i = 0; dm.text[i] && j < (int)sizeof(clean) - 1; i++) {
        if (dm.text[i] != '"' && dm.text[i] != ';' && dm.text[i] != '\n') {
            clean[j++] = dm.text[i];
        }
    }
    clean[j] = 0;
    if (it->cmd[0]) {
        DM_Run(va("%s \"%s\"", it->cmd, clean));
    } else if (it->cvar[0]) {
        Cvar_Set(it->cvar, clean);
    }
    dm.edit = -1;
}

// the sections in the order they were first registered, split into two columns of about equal height
static void DM_Layout(void)
{
    char        secs[16][24];
    int         nsec = 0, i, j, col;
    float       W = (float)cls.glconfig.vidWidth, H = (float)cls.glconfig.vidHeight;
    float       s, pad, rh, colW, y[2], colH[16], total = 0, run = 0;
    int         secCol[16];

    s = H / 720.0f;
    if (s < 0.75f) {
        s = 0.75f;
    }
    dm.s  = s;
    pad   = 14.0f * s;
    rh    = 23.0f * s;
    dm.pw = 980.0f * s;
    if (dm.pw > W - 32.0f) {
        dm.pw = W - 32.0f;
    }
    colW    = (dm.pw - pad * 3.0f) * 0.5f;
    dm.ctlW = colW * 0.40f;
    dm.ctlX = colW - dm.ctlW;

    for (i = 0; i < s_dmNumItems; i++) {
        for (j = 0; j < nsec && Q_stricmp(secs[j], s_dmItems[i].section); j++) {
        }
        if (j == nsec && nsec < 16) {
            Q_strncpyz(secs[nsec], s_dmItems[i].section, sizeof(secs[0]));
            colH[nsec] = rh * 1.35f;
            nsec++;
        }
        if (j < 16) {
            colH[j] += rh;
        }
    }
    for (i = 0; i < nsec; i++) {
        total += colH[i] + rh * 0.4f;
    }
    for (i = 0; i < nsec; i++) {
        secCol[i] = (run < total * 0.5f - colH[i] * 0.3f) ? 0 : 1; // fill the left column to about half
        run += colH[i] + rh * 0.4f;
    }

    dm.ph = H - 64.0f * s;
    dm.px = (W - dm.pw) * 0.5f;
    dm.py = (H - dm.ph) * 0.5f;
    dm.listTop    = dm.py + 46.0f * s;
    dm.listBottom = dm.py + dm.ph - 30.0f * s;

    dm.numRows = 0;
    y[0] = y[1] = dm.listTop;
    for (i = 0; i < nsec; i++) {
        col = secCol[i];
        if (dm.numRows < DM_MAX_ROWS) {
            dmRow_t *r = &dm.rows[dm.numRows++];
            r->item    = -1;
            Q_strncpyz(r->heading, secs[i], sizeof(r->heading));
            r->x = dm.px + pad + col * (colW + pad);
            r->y = y[col];
            r->w = colW;
            r->h = rh * 1.35f;
            y[col] += r->h;
        }
        for (j = 0; j < s_dmNumItems; j++) {
            if (Q_stricmp(s_dmItems[j].section, secs[i]) || dm.numRows >= DM_MAX_ROWS) {
                continue;
            }
            dmRow_t *r = &dm.rows[dm.numRows++];
            r->item    = j;
            r->x       = dm.px + pad + col * (colW + pad);
            r->y       = y[col];
            r->w       = colW;
            r->h       = rh;
            y[col] += rh;
        }
        y[col] += rh * 0.4f;
    }
    dm.maxScroll = (y[0] > y[1] ? y[0] : y[1]) - dm.listBottom;
    if (dm.maxScroll < 0) {
        dm.maxScroll = 0;
    }
    if (dm.scroll > dm.maxScroll) {
        dm.scroll = dm.maxScroll;
    }
}

// the parts of a row's control: -, slider, + (value) or the whole control
static void DM_Parts(const dmRow_t *r, float ry, float *mx, float *sx, float *sw, float *px, float *bh)
{
    float s = dm.s, x0 = r->x + dm.ctlX;
    *bh = r->h - 6.0f * s;
    *mx = x0;
    *sx = x0 + *bh + 4.0f * s;
    *sw = dm.ctlW - (*bh) * 2.0f - 8.0f * s - 54.0f * s;
    *px = *sx + *sw + 4.0f * s;
    (void)ry;
}

static void DM_UpdateHover(void)
{
    int   i;
    float s = dm.s;

    dm.hover     = -1;
    dm.hoverPart = 0;
    // the close box in the title bar
    if (dm.cx >= dm.px + dm.pw - 34.0f * s && dm.cx <= dm.px + dm.pw - 8.0f * s && dm.cy >= dm.py + 8.0f * s
        && dm.cy <= dm.py + 34.0f * s) {
        dm.hoverPart = 5;
        return;
    }
    if (dm.cy < dm.listTop || dm.cy > dm.listBottom) {
        return;
    }
    for (i = 0; i < dm.numRows; i++) {
        const dmRow_t *r  = &dm.rows[i];
        float          ry = r->y - dm.scroll;
        if (r->item < 0 || dm.cx < r->x || dm.cx > r->x + r->w || dm.cy < ry || dm.cy > ry + r->h) {
            continue;
        }
        dm.hover = r->item;
        if (dm.cx >= r->x + dm.ctlX) {
            if (s_dmItems[r->item].kind == DMK_VALUE) {
                float mx, sx, sw, px, bh;
                DM_Parts(r, ry, &mx, &sx, &sw, &px, &bh);
                dm.hoverPart = dm.cx < sx ? 1 : (dm.cx < sx + sw ? 2 : (dm.cx < px + bh ? 3 : 4));
            } else {
                dm.hoverPart = 4;
            }
        }
        return;
    }
}

static void DM_SliderAt(int item, float x)
{
    int i;
    for (i = 0; i < dm.numRows; i++) {
        if (dm.rows[i].item == item) {
            float mx, sx, sw, px, bh, f;
            const dmItem_t *it = &s_dmItems[item];
            DM_Parts(&dm.rows[i], dm.rows[i].y - dm.scroll, &mx, &sx, &sw, &px, &bh);
            f = sw > 1.0f ? (x - sx) / sw : 0.0f;
            f = f < 0 ? 0 : (f > 1 ? 1 : f);
            DM_SetValue(it, it->min + (it->max - it->min) * f);
            return;
        }
    }
}

void CL_DemoMenu_Mouse(int dx, int dy)
{
    float k = cls.glconfig.vidHeight / 900.0f;
    if (k < 0.5f) {
        k = 0.5f;
    }
    dm.cx += dx * k;
    dm.cy += dy * k;
    dm.cx = dm.cx < 0 ? 0 : (dm.cx > cls.glconfig.vidWidth - 1 ? cls.glconfig.vidWidth - 1 : dm.cx);
    dm.cy = dm.cy < 0 ? 0 : (dm.cy > cls.glconfig.vidHeight - 1 ? cls.glconfig.vidHeight - 1 : dm.cy);
    if (dm.drag >= 0) {
        DM_SliderAt(dm.drag, dm.cx);
    }
}

// qtrue = the menu used the key. Other keys go on to the editor's shortcuts (they keep working with it open).
qboolean CL_DemoMenu_Key(int key, qboolean down)
{
    if (!dm.open) {
        return qfalse;
    }
    if (dm.edit >= 0) {
        // the text box has the keyboard
        if (!down) {
            return qtrue;
        }
        if (key == K_ENTER || key == K_KP_ENTER) {
            DM_ApplyText();
        } else if (key == K_ESCAPE) {
            dm.edit = -1;
        } else if (key == K_BACKSPACE) {
            int n = (int)strlen(dm.text);
            if (n > 0) {
                dm.text[n - 1] = 0;
            }
        } else if (key == K_MOUSE1) {
            DM_ApplyText();
        }
        return qtrue; // printable keys arrive as chars (CL_DemoMenu_Char)
    }
    if (key == K_ESCAPE || key == K_F1) {
        if (down) {
            CL_DemoMenu_Close();
        }
        return qtrue;
    }
    if (key == K_MWHEELUP || key == K_MWHEELDOWN) {
        if (down) {
            dm.scroll += (key == K_MWHEELDOWN ? 1.0f : -1.0f) * 60.0f * dm.s;
            dm.scroll = dm.scroll < 0 ? 0 : (dm.scroll > dm.maxScroll ? dm.maxScroll : dm.scroll);
        }
        return qtrue;
    }
    if (key == K_MOUSE1) {
        if (!down) {
            dm.drag = -1;
            return qtrue;
        }
        DM_UpdateHover();
        if (dm.hoverPart == 5) {
            CL_DemoMenu_Close();
        } else if (dm.hover >= 0) {
            const dmItem_t *it = &s_dmItems[dm.hover];
            if (it->kind == DMK_VALUE) {
                float v = DM_Value(it);
                if (dm.hoverPart == 1) {
                    DM_SetValue(it, v - it->step);
                } else if (dm.hoverPart == 3) {
                    DM_SetValue(it, v + it->step);
                } else if (dm.hoverPart == 2) {
                    dm.drag = dm.hover;
                    DM_SliderAt(dm.hover, dm.cx);
                }
            } else if (dm.hoverPart == 4 || it->kind == DMK_TOGGLE || it->kind == DMK_ACTION) {
                DM_Click(it); // the whole line is a target for a switch or a button
            }
        }
        return qtrue;
    }
    if (key == K_MOUSE2 || key == K_MOUSE3 || key == K_MOUSE4 || key == K_MOUSE5) {
        return qtrue;
    }
    return qfalse;
}

qboolean CL_DemoMenu_Char(int ch)
{
    int n;
    if (!dm.open || dm.edit < 0) {
        return qfalse;
    }
    if (ch >= 32 && ch < 127) {
        n = (int)strlen(dm.text);
        if (n < (int)sizeof(dm.text) - 1) {
            dm.text[n]     = (char)ch;
            dm.text[n + 1] = 0;
        }
    }
    return qtrue;
}

void CL_DemoMenu_Draw(void)
{
    vec4_t bg = {0.04f, 0.04f, 0.05f, 0.86f}, edge = {1.0f, 0.86f, 0.52f, 0.55f}, gold = {1.0f, 0.86f, 0.52f, 1.0f};
    vec4_t text = {0.92f, 0.90f, 0.85f, 1.0f}, dim = {0.62f, 0.60f, 0.56f, 1.0f}, rowHi = {1.0f, 0.86f, 0.52f, 0.10f};
    vec4_t off = {0.22f, 0.22f, 0.24f, 0.95f}, on = {0.78f, 0.62f, 0.25f, 0.95f}, track = {0.18f, 0.18f, 0.20f, 1.0f};
    vec4_t keyBg = {0.16f, 0.16f, 0.18f, 0.95f}, black = {0, 0, 0, 1};
    float  s, ts;
    int    i;

    if (!dm.open || CL_VideoRecording() || !CL_DemoEd_Enabled() || clc.state != CA_ACTIVE) {
        return;
    }
    DM_Layout();
    DM_UpdateHover();
    s  = dm.s;
    ts = 0.88f * s;

    // panel + title
    DM_Box(dm.px, dm.py, dm.pw, dm.ph, bg);
    DM_Box(dm.px, dm.py, dm.pw, 2.0f * s, edge);
    DM_Text("DEMO EDITOR", dm.px + 16.0f * s, dm.py + 12.0f * s, 1.15f * s, gold);
    DM_Text("click to change  -  the keys still work  -  F1 or Esc closes", dm.px + 170.0f * s, dm.py + 15.0f * s,
            0.8f * s, dim);
    DM_Box(dm.px + dm.pw - 34.0f * s, dm.py + 8.0f * s, 26.0f * s, 26.0f * s, dm.hoverPart == 5 ? on : off);
    DM_Text("X", dm.px + dm.pw - 25.0f * s, dm.py + 12.0f * s, 0.95f * s, text);

    for (i = 0; i < dm.numRows; i++) {
        const dmRow_t *r  = &dm.rows[i];
        float          ry = r->y - dm.scroll, cy;
        if (ry < dm.listTop - 1.0f || ry + r->h > dm.listBottom + 1.0f) {
            continue; // scrolled out
        }
        if (r->item < 0) {
            DM_Text(r->heading, r->x, ry + 8.0f * s, 0.95f * s, gold);
            DM_Box(r->x, ry + r->h - 3.0f * s, r->w, 1.0f, edge);
            continue;
        }
        {
            const dmItem_t *it  = &s_dmItems[r->item];
            float           bh  = r->h - 6.0f * s;
            float           cx0 = r->x + dm.ctlX;
            char            val[64];

            cy = ry + 3.0f * s;
            if (dm.hover == r->item) {
                DM_Box(r->x - 4.0f * s, ry, r->w + 8.0f * s, r->h, rowHi);
            }
            DM_Text(it->label, r->x + 4.0f * s, ry + 4.0f * s, ts, text);
            // the shortcut, in a key cap just left of the control
            if (it->key[0]) {
                float kw = DM_TextW(it->key, 0.78f * s) + 10.0f * s;
                DM_Box(cx0 - kw - 8.0f * s, cy + 1.0f * s, kw, bh - 2.0f * s, keyBg);
                DM_Text(it->key, cx0 - kw - 3.0f * s, ry + 5.0f * s, 0.78f * s, gold);
            }
            switch (it->kind) {
            case DMK_TOGGLE: {
                qboolean v = DM_Value(it) != 0.0f;
                DM_Box(cx0, cy, 64.0f * s, bh, v ? on : off);
                const char *w = v ? "ON" : "OFF";
                if (!strcmp(it->fmt, "SHOW|HIDE")) { // [bug-14726]
                    w = v ? "SHOW" : "HIDE";
                }
                DM_Text(w, cx0 + (64.0f * s - DM_TextW(w, ts)) * 0.5f, ry + 4.0f * s, ts, v ? black : dim);
                break;
            }
            case DMK_VALUE: {
                float mx, sx, sw, px, b, f, v = DM_Value(it);
                DM_Parts(r, ry, &mx, &sx, &sw, &px, &b);
                f = it->max > it->min ? (v - it->min) / (it->max - it->min) : 0.0f;
                f = f < 0 ? 0 : (f > 1 ? 1 : f);
                DM_Box(mx, cy, b, b, (dm.hover == r->item && dm.hoverPart == 1) ? on : off);
                DM_Text("-", mx + b * 0.36f, ry + 3.0f * s, ts, text);
                DM_Box(sx, cy + b * 0.42f, sw, b * 0.16f, track);
                DM_Box(sx, cy + b * 0.42f, sw * f, b * 0.16f, on);
                DM_Box(sx + sw * f - 3.0f * s, cy + 1.0f * s, 6.0f * s, b - 2.0f * s, gold);
                DM_Box(px, cy, b, b, (dm.hover == r->item && dm.hoverPart == 3) ? on : off);
                DM_Text("+", px + b * 0.3f, ry + 3.0f * s, ts, text);
                Com_sprintf(val, sizeof(val), it->fmt, v);
                DM_Text(val, px + b + 6.0f * s, ry + 4.0f * s, ts, gold);
                break;
            }
            case DMK_TEXT: {
                const char *cur = dm.edit == r->item ? va("%s%s", dm.text, (cls.realtime / 400) & 1 ? "_" : " ")
                                                     : (it->cvar[0] ? Cvar_VariableString(it->cvar) : "");
                DM_Box(cx0, cy, dm.ctlW, bh, dm.edit == r->item ? keyBg : off);
                DM_Text(cur[0] ? cur : "(click to type)", cx0 + 6.0f * s, ry + 4.0f * s, ts, cur[0] ? text : dim);
                break;
            }
            case DMK_ACTION:
                DM_Box(cx0, cy, 64.0f * s, bh, (dm.hover == r->item) ? on : off);
                DM_Text("GO", cx0 + 21.0f * s, ry + 4.0f * s, ts, dm.hover == r->item ? black : text);
                if (it->cvar[0]) {
                    DM_Text(Cvar_VariableString(it->cvar), cx0 + 72.0f * s, ry + 4.0f * s, ts, dim);
                }
                break;
            }
        }
    }
    if (dm.maxScroll > 0) {
        DM_Text(dm.scroll < dm.maxScroll ? "mouse wheel: more below" : "mouse wheel: back up", dm.px + 16.0f * s,
                dm.listBottom + 8.0f * s, 0.78f * s, dim);
    }
    // the cursor
    DM_Box(dm.cx - 1.0f * s, dm.cy - 7.0f * s, 2.0f * s, 14.0f * s, gold);
    DM_Box(dm.cx - 7.0f * s, dm.cy - 1.0f * s, 14.0f * s, 2.0f * s, gold);
    re.SetColor(NULL);
}

/*
==================
demo_menutest - harness only: the cursor onto a line's control and a click, so a scripted test can drive the menu
without knowing its layout.  demo_menutest click "<label>" [ctl | minus | plus | slider <0-1>]   |   where
==================
*/
void CL_DemoMenu_Test_f(void)
{
    int i;
    if (!dm.open) {
        Com_Printf("demo_menutest: the menu is closed\n");
        return;
    }
    DM_Layout();
    if (!Q_stricmp(Cmd_Argv(1), "where")) {
        DM_UpdateHover();
        Com_Printf("^~^~^ DEMOMENU cursor %.0f %.0f hover %s part %d\n", dm.cx, dm.cy,
                   dm.hover >= 0 ? s_dmItems[dm.hover].label : "-", dm.hoverPart);
        return;
    }
    for (i = 0; i < dm.numRows; i++) {
        const dmRow_t *r = &dm.rows[i];
        const char    *part = Cmd_Argv(3);
        float          mx, sx, sw, px, bh, ry;
        if (r->item < 0 || Q_stricmp(s_dmItems[r->item].label, Cmd_Argv(2))) {
            continue;
        }
        // scroll it into view first
        if (r->y - dm.scroll < dm.listTop) {
            dm.scroll = r->y - dm.listTop;
        } else if (r->y + r->h - dm.scroll > dm.listBottom) {
            dm.scroll = r->y + r->h - dm.listBottom;
        }
        ry = r->y - dm.scroll;
        DM_Parts(r, ry, &mx, &sx, &sw, &px, &bh);
        dm.cy = ry + r->h * 0.5f;
        if (!Q_stricmp(part, "minus")) {
            dm.cx = mx + bh * 0.5f;
        } else if (!Q_stricmp(part, "plus")) {
            dm.cx = px + bh * 0.5f;
        } else if (!Q_stricmp(part, "slider")) {
            dm.cx = sx + sw * (float)atof(Cmd_Argv(4));
        } else {
            dm.cx = r->x + dm.ctlX + 20.0f * dm.s;
        }
        CL_DemoMenu_Key(K_MOUSE1, qtrue);
        CL_DemoMenu_Key(K_MOUSE1, qfalse);
        Com_Printf("^~^~^ DEMOMENU clicked %s (%s) -> %s = %s\n", s_dmItems[r->item].label, part[0] ? part : "ctl",
                   s_dmItems[r->item].cvar, s_dmItems[r->item].cvar[0] ? Cvar_VariableString(s_dmItems[r->item].cvar) : "-");
        return;
    }
    Com_Printf("demo_menutest: no line '%s'\n", Cmd_Argv(2));
}
