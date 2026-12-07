/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#include "draw.h"
#include "kreisel_save.h"
#include "kreisel_engine.h"
#include "kreisel_plugin.h"
#include "kreisel_arp.h"
#include "gfx.h"
#include "gfx_rec.h"   /* (the pills recorded in a G_RECORD build: tools/ui_pill_check.py) */
#include <math.h>
#include "kreisel_math.h"
#include "kreisel_level.h"
#include "kreisel_engine_names.h"
#include <stdio.h>
#include <string.h>

/* The screen is a header, a picture and a row of cards. The picture shows what the page edits (the steps, the wave, the
 * shape of an envelope); the cards are its parameters, small. Everything is placed from the screen size, not from a
 * device's knobs, so a narrower or wider profile just changes the grid. Panels and cards are flat: a SURF fill and a
 * 1 px edge. */
#define HEAD_H 24
#define HEAD2_H 28      /* the second header (a line above it, a line under it): the engine and the preset, on the synth pages */
#define LINE_Y 27       /* the line under the header; the content starts 3 below it, and ends 2 above the line over the cards */
#define MARGIN 3
#define PAD 6
#define PIC_PAD 2       /* the picture has no box: it runs to the screen's margins, as the cards and the header do */
#define GAP 3
#define CARD_H 24       /* a card at rest: its label (centred) and a gauge, no box */
#define CARD_FULL 44    /* a card touched: the value and unit show too, growing upward over the picture */

static const KProfile PROFILES[] = {
    {"handheld", 320, 180, K_IN_PAD | K_IN_TOUCH, 0, 4},     /* a game handheld (Switch Lite: 1280 x 720 is 4 x this) */
    {"fm1", 240, 240, K_IN_KNOBS | K_IN_KEYS, 4, 4, 0, 0, 0.f, K_FONT_BITMAP},   /* M-VAVE FM-1: no FPU, the baked bitmaps */
    {"zero", 320, 170, K_IN_KEYBOARD, 0, 4},                     /* M5Stack CardputerZero: a keyboard, no touch */
    {"cores3", 320, 240, K_IN_TOUCH, 0, 4},               /* M5Stack CoreS3: touch only (a single-precision FPU: vector, to be measured) */
    /* real screens (pixels and diagonal; the diagonals are from memory and unverified) */
    {"mpc", 0, 0, K_IN_KNOBS | K_IN_KEYS, 3, 3, 320, 240, 2.4f},   /* Akai MPC Sample: three knobs, 16 pads (not a target yet) */
    {"psp", 0, 0, K_IN_PAD, 0, 4, 480, 272, 4.3f},
    {"switch", 640, 360, K_IN_PAD | K_IN_TOUCH | K_IN_KEYBOARD, 0, 4},   /* Nintendo Switch: 1280 x 720 is 2 x this (its own layouts) */
    {"deck", 0, 0, K_IN_PAD | K_IN_TOUCH, 0, 4, 1280, 800, 7.0f},
    {"ally", 0, 0, K_IN_PAD | K_IN_TOUCH, 0, 4, 1920, 1080, 7.0f},
};
const KProfile *k_profile_find(const char *n)
{
    size_t i;
    for (i = 0; i < sizeof PROFILES / sizeof *PROFILES; i++)
        if (!strcmp(PROFILES[i].name, n)) return &PROFILES[i];
    return NULL;
}
int k_profile_cursor(const KProfile *p) { return (p->input & (K_IN_PAD | K_IN_KEYBOARD | K_IN_TOUCH)) != 0; }
float k_profile_scale(const KProfile *p)
{
    if (p->diag <= 0 || p->px_w <= 0) return 1.0f;
    return sqrtf((float)p->px_w * p->px_w + (float)p->px_h * p->px_h) / p->diag / 160.0f;
}
void k_profile_size(const KProfile *p, int *w, int *h)
{
    float s = k_profile_scale(p);
    if (p->diag <= 0 || p->px_w <= 0) { *w = p->w; *h = p->h; return; }
    *w = (int)(p->px_w / s + .5f);
    *h = (int)(p->px_h / s + .5f);
}
KTier k_profile_tier(const KProfile *p)
{
    int w, h;
    k_profile_size(p, &w, &h);
    return w < 450 ? K_TIER_S : w < 780 ? K_TIER_M : K_TIER_L;
}
const KProfile *k_profile_default(void) { return &PROFILES[0]; }
int k_profile_count(void) { return (int)(sizeof PROFILES / sizeof *PROFILES); }
const KProfile *k_profile_at(int i) { return &PROFILES[i]; }

static GCanvas cv;
static KTheme th;
static KThemeId theme_id;
/* each track has a colour of its own: its chip in the header, its strip's label in the mixer, its row on HOME */
static const KApp *hue_app;   /* the app being drawn: the tracks' colours are its */
static const uint32_t PALETTE[K_PALETTE] = {   /* the owner's table (2026-11-05): full colours, the panel shows them pale otherwise */
    0xFF0000, 0xFF7300, 0xFFDC00, 0x00FF46, 0x00AFFF, 0x006EFF, 0xCD00FF, 0xFF008C};
static const char *const PALETTE_NAME[K_PALETTE] = {"Red", "Orange", "Yellow", "Green", "Cyan", "Blue", "Purple", "Pink"};
static uint32_t track_hue(int t)
{
    uint32_t c = PALETTE[hue_app ? hue_app->tcolor[t % K_TRACKS] % K_PALETTE : t % K_PALETTE];
    return c;
}
static float card_open[K_ITEM_SLOTS];   /* how far each parameter's card is open, 0..1 */
static uint32_t now, last_now;
static KFeel feel = {90.f, 160.f, 1300u};
KFeel *ui_feel(void) { return &feel; }     /* the platform's clock, set at the start of ui_draw */
static const KProfile *prof;
static int PW, PH;         /* the canvas size */
static int line_y = LINE_Y;   /* the line under the header (lower on a page with a second header) */
static KRect pic;          /* the panel of the picture */
static KRect cards_area;   /* the row of cards under it */
static KRect whole;        /* both: the lists and the song table use all of it */
static KRect header_page;
static KRect header_meter;   /* the output's meter in the header: a finger slid along it sets MASTER (ui_touch) */
static KRect menu_rows[K_PAGE_COUNT];
static KRect mix_strips[K_TRACKS];
static KRect sw_lane_tabs[K_LANES], sw_lane_rows[K_LANES];   /* the Switch's DRUM: its lanes' tabs (switch_view_drum) */   /* the mixer's strips on a screen without cards (pic_mixer_wide): a touch picks the track */
/* what a tap can hit on the overlays (ui_tap): SAVE's slot rows (and which slot each is), its two sides, its four actions; the
 * settings' tabs and box */
static KRect save_rows[K_USER_PRESETS > K_SONG_SLOTS ? K_USER_PRESETS : K_SONG_SLOTS], save_tabs[2], save_cards[4], set_tabs[K_SETTING_TABS], set_box;
static int save_row_slot[K_USER_PRESETS > K_SONG_SLOTS ? K_USER_PRESETS : K_SONG_SLOTS], save_rows_n;
static int menu_rows_n;

/* the ENV pages (the LFO page is not there yet) have a second header: the engine and the preset */
static int phase_env_track(const KApp *a)
{
    return a && !k_track_missing(a, a->track) &&
        k_engine_uid(a->sound[a->track]) == K_UID('K','P','H','S');
}
static const char *track_page_name(const KApp *a, KPage page)
{
    if (phase_env_track(a) && (page == K_PAGE_ENV1 || page == K_PAGE_ENV2)) return "EG";   /* (DCO DCW DCA) */
    return k_page_name(page);
}
static int drum_track(const KApp *a)   /* the track in hand plays Kreisel's DRUM (its ENV is its lane's, its LFO reaches a lane) */
{
    return k_engine_uid(a->sound[a->track]) == K_UID('D', 'R', 'U', 'M') && !k_track_missing(a, a->track);
}
static int panel_page(const KApp *a)   /* a synth page drawn as the panel (no second header, no cards): on the 240 x 240 screen, and
                                       * ENV 1 and 2 paired on a wide one */
{
    if (a && (a->lay & K_LAY_ENV_PAIR) && a->page == K_PAGE_ENV1 && PW >= 300 && PH <= 200) return 1;
    if (a && phase_env_track(a) && a->page == K_PAGE_ENV1) return 1;   /* (PHASE's three envelopes: no cards on any screen) */
    if (a && PW >= 300 && PH <= 200 && (a->page == K_PAGE_LFO || (a->page == K_PAGE_ENV1 && drum_track(a)))) return 1;   /* (the wide panel: wide_panel_view) */
    if (a && (a->lay & K_LAY_SYNTH_ALL) && a->page == K_PAGE_SOUND) return 1;   /* (the Switch's synth: switch_synth_view) */
    return a && PW == 240 && PH == 240 && (a->page == K_PAGE_ENV1 || a->page == K_PAGE_ENV2 || a->page == K_PAGE_LFO);
}
static int has_head2(const KApp *a)
{
    if (panel_page(a)) return 0;
    return a && (a->page == K_PAGE_ENV1 || a->page == K_PAGE_ENV2 || a->page == K_PAGE_ENV_DEST);   /* (the synth page has its engine row instead) */
}
static int cards_open(const KApp *a);
/* a page drawn as its own controls, no cards under it: a screen with no knobs to stand for (the Switch), on the pages that have
 * such a view (the mixer's strips) */
static int no_cards(const KApp *a) { return a && prof && !prof->knobs && cv.w >= 600 && a->page == K_PAGE_MIXER; }
static void layout_for(const KApp *a)
{
    line_y = LINE_Y + (has_head2(a) ? HEAD2_H : 0);
    whole = (KRect){MARGIN, line_y + 3, PW - 2 * MARGIN, PH - (line_y + 3) - MARGIN};
    cards_area = (KRect){MARGIN, PH - MARGIN - CARD_H, PW - 2 * MARGIN, CARD_H};
    pic = (KRect){MARGIN, whole.y, whole.w, cards_area.y - 5 - whole.y - (cards_open(a) ? CARD_FULL - CARD_H + 1 : 0)};   /* (open cards rise into that room) */
    if (a && (a->page == K_PAGE_SOUND || a->page == K_PAGE_EDIT || panel_page(a) || no_cards(a))) pic = whole;   /* SOUND, EDIT: their rows are the controls, no cards under them */
}
void ui_draw_set_theme(KThemeId id) { theme_id = id; k_theme(&th, id); }
KThemeId ui_draw_theme(void) { return theme_id; }
unsigned k_profile_layout(const KProfile *p)
{
    int pw, ph;
    k_profile_size(p, &pw, &ph);
    return (pw > ph ? K_LAY_ENV_PAIR : 0u) | (p->input & K_IN_KNOBS ? K_LAY_FX_ALGO : 0u) | (!p->knobs && pw >= 600 ? K_LAY_SYNTH_ALL : 0u);
}
int ui_draw_init(const KProfile *p, KThemeId id)
{
    int pw, ph;
    prof = p;
    k_profile_size(p, &pw, &ph);
    if (!g_init(&cv, pw, ph)) return 0;
    ui_draw_set_theme(id);
    g_font_vector(p->font != K_FONT_BITMAP);   /* the device's text (a build with no vector faces keeps the bitmaps) */
    PW = pw; PH = ph;
    cards_area = (KRect){MARGIN, ph - MARGIN - CARD_H, pw - 2 * MARGIN, CARD_H};
    layout_for(NULL);
    return 1;
}
void ui_draw_shutdown(void)
{
    g_free(&cv);
}
const GCanvas *ui_draw_canvas(void) { return &cv; }
static int inside(KRect r, int x, int y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }
int ui_hit_header(int x, int y) { return inside((KRect){header_page.x - 6, 0, header_page.w + 12, HEAD_H}, x, y); }
int ui_hit_meter(int x, int y) { return header_meter.w > 0 && inside(header_meter, x, y); }
int ui_hit_menu_index(const KApp *a, int x, int y)
{
    int i;
    if (!a->menu_open && !a->settings_open) return -1;   /* (the settings' rows are kept in the same list) */
    for (i = 0; i < menu_rows_n; i++)
        if (inside(menu_rows[i], x, y)) return i;
    return -1;
}

/* a tap (touch, a mouse click) at x, y of the screen, as every platform sends it: on the overlays their rows, tabs and actions;
 * on a page the header's page name (the page menu) or a focus target */
static void tap_act(KApp *a, KActionType t, int x, int y, uint32_t ms) { k_dispatch(a, (KAction){t, x, y, ms}); }
/* the cursor under a finger: a touch fades it out (the finger is the pointer); any other input (a pad's, a key's: an action not the
 * touch's own) brings it back at once (draw_cursor) */
static struct { int hide; uint32_t ms, seen; } cur_touch;
static void touch_hides_cursor(const KApp *a, uint32_t ms) { if (!cur_touch.hide) cur_touch.ms = ms; cur_touch.hide = 1; cur_touch.seen = a->act_n; }
static void tap_body(KApp *a, int x, int y, uint32_t ms);
static int roll_touch(KApp *a, int phase, int x, int y, uint32_t ms);   /* the piano roll's own (pic_roll): 1 when it took the touch */
void ui_tap(KApp *a, int x, int y, uint32_t ms) { if (!roll_touch(a, -1, x, y, ms)) tap_body(a, x, y, ms); touch_hides_cursor(a, ms); }   /* (-1: a tap alone, as the web sends it) */
static void tap_body(KApp *a, int x, int y, uint32_t ms)
{
    int i;
    if (a->save_open && !a->name_open) {
        const int kind = a->save_open - 1;
        for (i = 0; i < 2; i++) if (inside(save_tabs[i], x, y)) { if (i != kind) tap_act(a, K_ACT_LEFT, 0, 0, ms); return; }
        for (i = 0; i < save_rows_n; i++)
            if (inside(save_rows[i], x, y)) { tap_act(a, K_ACT_POINTER, -1, save_row_slot[i], ms); return; }
        for (i = 0; i < 4; i++)
            if (inside(save_cards[i], x, y)) {   /* an action: armed by the first tap, done by the second */
                if (a->save_act == i + 1) tap_act(a, K_ACT_ACCEPT, 0, 0, ms); else tap_act(a, K_ACT_PARAM_DELTA, i, 1, ms);
                return;
            }
        return;   /* (inside the overlay, nothing there: nothing) */
    }
    if (a->settings_open) {
        for (i = 0; i < K_SETTING_TABS; i++)
            if (inside(set_tabs[i], x, y)) {
                const int d = i - k_setting_tab(a->settings_sel);
                if (d) tap_act(a, K_ACT_TYPE_DELTA, d, 0, ms);
                return;
            }
        i = ui_hit_menu_index(a, x, y);
        if (i >= 0) tap_act(a, K_ACT_POINTER, -1, i, ms);
        else if (!inside(set_box, x, y)) tap_act(a, K_ACT_BACK, 0, 0, ms);   /* outside the box: it closes */
        return;
    }
    if (a->menu_open) {
        i = ui_hit_menu_index(a, x, y);
        tap_act(a, i >= 0 ? K_ACT_POINTER : K_ACT_BACK, -1, i, ms);
        return;
    }
    if ((a->lay & K_LAY_SYNTH_ALL) && a->page == K_PAGE_SOUND && k_is_drum(a, a->track))   /* the Switch's DRUM: a lane's tab takes it */
        for (i = 0; i < K_LANES; i++)
            if (inside(sw_lane_tabs[i], x, y)) { tap_act(a, K_ACT_LANE_SELECT, i, 0, ms); return; }   /* (the pattern under them: a picture, no target) */
    if (no_cards(a) && a->page == K_PAGE_MIXER)   /* a strip of another track: that track first (its controls are then the targets) */
        for (i = 0; i < K_TRACKS; i++)
            if (i != a->track && inside(mix_strips[i], x, y)) { tap_act(a, K_ACT_TRACK_DELTA, i - a->track, 0, ms); return; }
    if (ui_hit_header(x, y)) tap_act(a, K_ACT_PAGE_MENU, 0, 0, ms);   /* touching the page name opens the page list */
    else tap_act(a, K_ACT_POINTER, x, y, ms);
}

/* a touch that moves: down taps (ui_tap); then, when the finger landed on a value (a card, a knob, a fader, a song cell, the
 * engine's bar), sliding it up turns the value up, down turns it down: a step every 4 px of the canvas (8 physical px on a
 * Switch, whose 1280 x 720 shows 640 x 360 twice). phase 0 down, 1 moved, 2 up */
static struct { int on, drag, inv, y, master, x; } touch;
void ui_touch(KApp *a, int phase, int x, int y, uint32_t ms)
{
    /* the header's meter: a finger on it shows MASTER, slid right louder, left softer (3 px a step); a device with no knob for
     * it (the CoreS3) has its volume there */
    if (phase == 0 && !a->menu_open && !a->settings_open && !a->save_open && !a->save_ask && ui_hit_meter(x, y)) {
        touch.on = 1; touch.drag = 0; touch.master = 1; touch.x = x;
        k_dispatch(a, (KAction){K_ACT_MASTER_DELTA, 0, 0, ms});   /* (the balloon, at the level as it is) */
        return;
    }
    if (touch.master) {
        if (phase == 1) {
            const int steps = (x - touch.x) / 3;
            if (steps) { k_dispatch(a, (KAction){K_ACT_MASTER_DELTA, steps, 0, ms}); touch.x += steps * 3; }
        } else if (phase == 2) touch.on = touch.master = 0;
        return;
    }
    if (roll_touch(a, phase, x, y, ms)) { touch_hides_cursor(a, ms); return; }
    if (phase == 0) {   /* a drag turns only what the finger landed on: a value node it hit, on the same page, no overlay before or after */
        const int over = a->menu_open || a->settings_open || a->save_open || a->save_ask;
        const int hit = over || ui_hit_header(x, y) ? -1 : k_hit_focus(a, x, y);
        const KPage pg = a->page;
        const KNodeKind k = hit >= 0 ? a->focus[hit].kind : K_NODE_STEP;
        ui_tap(a, x, y, ms);
        touch.on = 1; touch.y = y;
        touch.drag = hit >= 0 && a->page == pg && !a->menu_open && !a->settings_open && !a->save_open && !a->save_ask &&
                     a->focused == hit && (k == K_NODE_PARAM || k == K_NODE_SCENE || k == K_NODE_SOUND);
        /* ORGAN's drawbars are pulled down (0 in, 8 out): a finger down pulls one out, the value up */
        touch.inv = touch.drag && k == K_NODE_PARAM && pg == K_PAGE_SOUND && !k_track_missing(a, a->track) &&
                    k_engine_uid(a->sound[a->track]) == K_UID('K', 'O', 'G', 'N') && a->focus[hit].index >= 3 && a->focus[hit].index < 12;
    } else if (phase == 1 && touch.on && touch.drag) {
        const int steps = (touch.y - y) / 4;
        if (steps) { k_dispatch(a, (KAction){K_ACT_VALUE_DELTA, touch.inv ? -steps : steps, 0, ms}); touch.y -= steps * 4; touch_hides_cursor(a, ms); }
    } else if (phase == 2) touch.on = 0;
}

const char *ui_param_name(KPage page, int index)
{
    if (K_IS_HOME(page)) { static const char *const R[4] = {"MAC", "LEVEL", "PAN", "Color"}; return R[index < 4 ? 0 : 1 + (index - 4) / K_TRACKS]; }   /* its rows: for the four tracks, each card with its track's colour */
    /* a label has to fit the card on the smallest screen (55 px, 43 inside: ui_test checks); LEVEL is spelled out */
    static const char *env1[4] = {"ATK", "DEC", "SUS", "REL"};
    static const char *env2[4] = {"DLY", "HOLD", "CRV", "AMT"};
    static const char *dest[4] = {"PIT", "FLT", "SHP", "AMP"};
    static const char *mixer[4] = {"LEVEL", "PAN", "BUS1", "BUS2"};   /* what a row of the mixer sets, for the four tracks */
    static const char *bus1[4] = {"SIZE", "DCY", "TONE", "RTN"};    /* a reverb on bus 1 */
    static const char *bus2[4] = {"TIME", "FB", "TONE", "RTN"};       /* a delay on bus 2 */
    const char **p = env1;
    if (page == K_PAGE_SOUND) return "";   /* the synth's labels are its engine's (ui_item_name) */
    if (page == K_PAGE_ENV1 && index >= 4) { static const char *const D1[4] = {"PIT", "FLT", "SHP", ""}; return D1[index & 3]; }   /* where ENV 1 goes */
    if (page == K_PAGE_ENV2 && index >= 4) return index == 4 ? "LVL" : "";   /* where ENV 2 goes */
    switch (page) {
    case K_PAGE_ENV1: p = env1; break;
    case K_PAGE_ENV2: p = env2; break;
    case K_PAGE_ENV_DEST: p = dest; break;
    case K_PAGE_FX: return "FX";
    case K_PAGE_MIXER: return mixer[index];
    case K_PAGE_BUS1: p = bus1; break;
    case K_PAGE_BUS2: p = bus2; break;
    default: break;
    }
    return index >= 0 && index < 4 ? p[index] : "";   /* (a page of more items, LFO or EDIT, past its four: no label of its own) */
}

#define ICON 12
#define TICON 18        /* play and stop in the header: the triangle fills 45 % of its box across and 65 % down (smaller than 22) */
#define PICON 16        /* the page icon in the header */
#define BAT 28          /* the battery icon box in the header: the glyph fills 73 % of it across and 40 % down */
int ui_param_icon(KPage page, int index)
{
    if (K_IS_HOME(page)) page = K_PAGE_MIXER;
    static const int8_t env1[4] = {GI_P_ATTACK, GI_P_DECAY, GI_P_SUSTAIN, GI_P_RELEASE};
    static const int8_t env2[4] = {GI_P_TIME, GI_P_HOLD, GI_P_CURVE, GI_P_AMOUNT};
    static const int8_t dest[4] = {GI_P_PITCH, GI_P_CUTOFF, GI_P_SHAPE, GI_P_LEVEL};
    static const int8_t fx[4] = {GI_P_DIST, GI_P_CHORUS, GI_P_ECHO, GI_P_REVERB};
    static const int8_t bus1[4] = {GI_P_SIZE, GI_P_DECAY, GI_P_TONE, GI_P_RETURN};
    static const int8_t bus2[4] = {GI_P_TIME, GI_P_FEEDBACK, GI_P_TONE, GI_P_RETURN};
    const int8_t *p;
    if (index < 0 || index > 3 || page == K_PAGE_SOUND) return -1;
    switch (page) {
    case K_PAGE_ENV1: p = env1; break;
    case K_PAGE_ENV2: p = env2; break;
    case K_PAGE_ENV_DEST: p = dest; break;
    case K_PAGE_FX: p = fx; break;
    case K_PAGE_BUS1: p = bus1; break;
    case K_PAGE_BUS2: p = bus2; break;
    default: return -1;   /* the mixer's items carry a track's number instead */
    }
    return p[index];
}
#define ENGINE_NAME(k) (k_engine_at(k)->name)
/* Built-in sound icons in registry order (DRUM remains last). */
static int engine_icon(int k)
{
    static const short I[K_ENGINE_COUNT] = {GI_ENG_ANALOG, GI_ENG_PHASE, GI_ENG_TRIO, GI_ENG_LOFI, GI_ENG_WHEEL,
#if K_WITH_ENSEMBLE
                                            GI_P_WAVE,
#endif
#if K_WITH_VECTOR
                                            GI_P_WAVE,
#endif
                                            GI_ENG_PHASE, GI_P_NOISE};   /* (the table's order) */
    return (unsigned)k < K_ENGINE_COUNT ? I[k] : GI_P_GENERIC;
}
/* the preset of a track that plays none (no factory or user preset picked): INIT, as a synth's init patch (the names each
 * track once had, "Sub Bass" and so on, read as presets that were not there: 2026-11-07); a plugin: its name */
static const char *preset_name(int engine, int track)
{
    (void)track;
    if ((unsigned)engine >= K_ENGINE_COUNT) return k_engine_at(engine)->name;
    return "INIT";
}
/* a track's engine and preset as shown: a plugin missing says NO PLUGIN, and its id where the preset goes */
static const char *trk_engine(const KApp *a, int t) { return k_track_missing(a, t) ? "NO PLUGIN" : k_engine_at(a->sound[t])->name; }
static const char *trk_preset(const KApp *a, int t)
{
    static char id[8];
    if (k_track_missing(a, t)) {
        uint32_t u = a->missing[t].uid;
        int k;
        for (k = 0; k < 4; k++) { unsigned ch = (u >> (24 - 8 * k)) & 255u; id[k] = (char)(ch >= 0x21u && ch <= 0x7Eu ? ch : '?'); }
        id[4] = 0;
        return id;
    }
    if (a->preset_name[t][0]) {   /* a user preset's or a factory one's (PRESETS, SAVE > SOUND); changed since: a '*' after it */
        static char nm[K_NAME_LEN + 2];
        if (!a->preset_dirty[t] || (a->preset_slot[t] < 0 && a->factory[t] < 0)) return a->preset_name[t];
        snprintf(nm, sizeof nm, "%s*", a->preset_name[t]);
        return nm;
    }
    return preset_name(a->sound[t], t);
}
/* the engine's icon before a preset's name (its line work, size px square, centred on cy): the width it took, 0 for a missing plugin */
static int preset_icon(const KApp *a, int t, int x, int cy, int size, uint32_t col)
{
    if (k_track_missing(a, t)) return 0;
    g_icon(&cv, x, cy - size / 2, size, (GIcon)engine_icon(a->sound[t]), col);
    return size + 4;
}
/* the inserts (FX page): what an effect is called, its two parameters, and their icons */
static const char *fx_name(int type)
{
    const KPlugin *p = k_effect_at(type);
    return p && p->desc ? p->desc->name : "NONE";
}
static const char *fx_label(int type, int param)
{
    const KPlugin *p = k_effect_at(type);
    return p && p->desc && param >= 0 && param < p->desc->nparams ?
           p->desc->edit[param].label : "-";
}
static int fx_icon(int type)
{
    switch(type) {
    case 1: return GI_P_DIST;
    case 2: return GI_P_CHORUS;
    case 3: return GI_P_ECHO;
    case 4: return GI_P_REVERB;
    case 0: return -1;
    default: return GI_P_GENERIC;
    }
}
static int fx_type(const KApp *a, int i)
{
    int slot = 0, t;
    k_fx_item(a, i, &slot, 0);
    t = a->params[a->track][K_PAGE_FX][slot * 4];
    return t < 0 ? 0 : t > k_effect_count() ? k_effect_count() : t;
}
static uint32_t fx_accent(int type)
{
    const KPlugin *p = k_effect_at(type);
    uint32_t col = p && p->desc ? k_fx_color_for_uid(p->desc->uid) : 0;
    return col ? col : th.mid; /* NONE and unclassified plugins use a neutral accent */
}
/* the label, the icon and the value text of an item of the page in hand: a page's own, or (the inserts) by the effect */
const char *ui_item_name(const KApp *a, KPage page, int i)
{
    if (a) page = k_item_page(a, page, &i);   /* a pair's second page */
    if (a && drum_track(a) && page == K_PAGE_ENV1) { static const char *const N[4] = {"ATK", "PDEP", "PTIM", "CLIK"}; return N[i & 3]; }
    if (phase_env_track(a) && (page == K_PAGE_ENV1 || page == K_PAGE_ENV2)) {   /* DCO | DCW | DCA, A D S R each */
        static const char *const N[4] = {"ATK", "DEC", "SUS", "REL"};
        return i >= 0 && i < 12 ? N[i & 3] : "";
    }
    if (a && drum_track(a) && page == K_PAGE_LFO && i >= 4 && i < 8) { static const char *const N[4] = {"PIT", "TONE", "DCAY", "LVL"}; return N[i & 3]; }
    if (k_page_desc(page)) return k_page_desc(page)[i].label;   /* LFO, ARP, SCL, CLOCK: the descriptor's */
    if (page == K_PAGE_SOUND && i >= k_engine_at(a->sound[a->track])->page2) return "";   /* past its SOUND half */
    if (page == K_PAGE_EDIT) { const KEngine *en = k_engine_at(a->sound[a->track]); return k_track_missing(a, a->track) || en->page2 + i >= en->nparams ? "" : en->edit[en->page2 + i].label; }   /* its second half */
    if (k_track_missing(a, a->track) && ((K_IS_HOME(page) && i < 4) || page == K_PAGE_SOUND)) return "";   /* no plugin: no knobs to show */
    if (page == K_PAGE_SOUND) return k_engine_at(a->sound[a->track])->edit[i].label;   /* its engine's, from K1 */
    if (K_IS_HOME(page) && i < 4) return k_engine_at(a->sound[a->track])->edit[k_engine_macro(a->sound[a->track], i)].label;   /* the track in hand's macros */
    if (page != K_PAGE_FX) return ui_param_name(page, i);
    {
        int slot, param;
        k_fx_item(a, i, &slot, &param);
        return param == -1 ? (slot ? "FX2" : "FX1") :
               param == -2 ? "MIX" : param == -3 ? "" : fx_label(fx_type(a, i), param);
    }
}
/* an icon by an engine parameter's label, as Felucca 2.0 chooses (icons.c): what a label is about; a knob for the rest */
static int label_icon(const char *l)
{
    static const struct { const char *label; int8_t icon; } M[] = {
        {"WAVE", GI_P_WAVE}, {"WAVE2", GI_P_WAVE}, {"DTN", GI_P_DETUNE}, {"MIX", GI_P_MIX}, {"NOIS", GI_P_NOISE}, {"CUT", GI_P_CUTOFF},
        {"FREQ", GI_P_CUTOFF}, {"RES", GI_P_RESO}, {"DRV", GI_P_DRIVE}, {"KTR", GI_P_KEYTRACK}, {"TRK", GI_P_KEYTRACK}, {"TONE", GI_P_TONE},
        {"COLR", GI_P_TONE}, {"SUB", GI_P_SUB}, {"ENV", GI_P_ENV}, {"CRSH", GI_P_BITS}, {"FOLD", GI_P_FOLD}, {"INT2", GI_P_PITCH},
        {"INT3", GI_P_PITCH}, {"PW", GI_P_SHAPE}, {"DCW", GI_P_SHAPE}, {"DRFT", GI_P_NOISE}, {"DENS", GI_P_NOISE}, {"CLICK", GI_P_ATTACK},
        {"MODE", GI_P_WAVE}, {"CHIP", GI_P_BITS}, {"VIB", GI_P_TIME}, {"SWP", GI_P_PITCH}, {"ROTR", GI_P_TIME},
        {"RATE", GI_P_TIME}, {"PHS", GI_P_DETUNE}, {"FADE", GI_P_FADE}, {"OCT", GI_P_OCTAVE}, {"GATE", GI_P_GATE}, {"ROOT", GI_P_PITCH},
        {"SCL", GI_P_SIZE}, {"QNT", GI_P_QUANT}, {"TRN", GI_P_TRANSPOSE}, {"BPM", GI_P_TEMPO}, {"SWG", GI_P_SWING}, {"CLK", GI_P_TIME},
        {"STEP", GI_PAGE_PATTERN}, {"NOTE", GI_PAGE_SONG}, {"LEN", GI_P_LEN}, {"VEL", GI_P_VEL}, {"LVL", GI_P_LEVEL},
        {"TUN", GI_P_TUNE}, {"DCY", GI_P_DECAY},
    };
    unsigned i;
    for (i = 0; i < sizeof M / sizeof M[0]; i++)
        if (!strcmp(l, M[i].label)) return M[i].icon;
    return GI_P_GENERIC;
}
int ui_item_icon(const KApp *a, KPage page, int i)
{
    int t;
    if (a) page = k_item_page(a, page, &i);
    if (phase_env_track(a) && (page == K_PAGE_ENV1 || page == K_PAGE_ENV2)) return i >= 0 && i < 12 ? ui_param_icon(K_PAGE_ENV1, i & 3) : -1;
    if (k_page_desc(page)) return k_page_desc(page)[i].label[0] ? label_icon(k_page_desc(page)[i].label) : -1;
    if (K_IS_HOME(page) && i < 4) return ui_item_name(a, page, i)[0] ? label_icon(ui_item_name(a, page, i)) : -1;
    if (page == K_PAGE_SOUND) return i >= k_engine_at(a->sound[a->track])->nparams ? -1 : label_icon(k_engine_at(a->sound[a->track])->edit[i].label);
    if (page != K_PAGE_FX) return ui_param_icon(page, i);
    {
        int slot, param;
        k_fx_item(a, i, &slot, &param);
        t = fx_type(a, i);
        return param == -1 ? fx_icon(t) : param == -2 ? GI_P_MIX :
               param == -3 ? -1 : label_icon(fx_label(t, param));
    }
}
/* the value as text, and its unit ("" for none); returns 0 when the item is not a number (an insert's effect, an empty slot) */
/* a value by its descriptor's format: a percentage of 0..127, a cutoff in Hz, a rate in Hz, a time, a note, a name ...; 0: not a number */
static int format_desc(const KParamDesc *d, int v, char *b, size_t n, const char **unit)
{
    *unit = "";
    switch (d->fmt) {
    case KF_PCT: snprintf(b, n, "%d", d->max == 100 ? v : (v * 100 + 63) / 127); *unit = "%"; return 1;
    case KF_CUTOFF: {
        float hz = 30.f * powf(16000.f / 30.f, (float)v / 127.f);
        if (hz < 1000.f) { snprintf(b, n, "%d", (int)(hz + .5f)); *unit = "Hz"; } else { snprintf(b, n, "%.1f", (double)(hz / 1000.f)); *unit = "kHz"; }
        return 1;
    }
    case KF_LFOHZ: {   /* 0.05 .. 40 Hz, exponential */
        float hz = .05f * powf(800.f, (float)v / 127.f);
        snprintf(b, n, hz < 10.f ? "%.2f" : "%.1f", (double)hz); *unit = "Hz";
        return 1;
    }
    case KF_TIME: {    /* 1 ms .. 10 s, exponential */
        float ms = powf(10000.f, (float)v / 127.f);
        if (ms < 100.f) { snprintf(b, n, "%.1f", (double)ms); *unit = "ms"; }
        else if (ms < 10000.f) { snprintf(b, n, "%d", (int)(ms + .5f)); *unit = "ms"; }
        else { snprintf(b, n, "%.1f", (double)(ms / 1000.f)); *unit = "s"; }
        return 1;
    }
    case KF_BIPCT: snprintf(b, n, v > 0 ? "+%d" : "%d", v * 100 / 64); *unit = "%"; return 1;
    case KF_SEMI: if (v > 0) snprintf(b, n, "+%d", v); else snprintf(b, n, "%d", v); *unit = "st"; return 1;
    case KF_NOTE: { static const char *const NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"}; snprintf(b, n, "%s", NN[(v % 12 + 12) % 12]); return 0; }
    case KF_BPM: snprintf(b, n, "%d", v); *unit = "BPM"; return 1;
    case KF_STEPS: snprintf(b, n, "%d", v + 1); *unit = "/16"; return 1;
    case KF_LINK_FENV: snprintf(b, n, "%+d", (v - 50) * 2); *unit = "%"; return 1;   /* the host's ENV -> filter, 50 none */
    case KF_MNOTE: {   /* 60 = C4 */
        static const char *const NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        snprintf(b, n, "%s%d", NN[(v % 12 + 12) % 12], v / 12 - 1); *unit = ""; return 0;
    }
    case KF_ENUM: snprintf(b, n, "%s", d->names[k_param_clamp(d, v)]); *unit = d->unit ? d->unit : ""; return 0;
    default: snprintf(b, n, "%d", v); *unit = d->unit ? d->unit : ""; return 1;
    }
}
/* a fader's dB as text, with no float printf (the FM-1's has none): "+6.0", "0.0", "-12.5", "-inf" */
static void db_text(int v, char *b, size_t n)
{
    int t;
    float d;
    if (v <= 0) { snprintf(b, n, "-inf"); return; }
    d = k_level_db(v) * 10.f;
    t = (int)(d < 0.f ? d - .5f : d + .5f);
    if (!t) snprintf(b, n, "0.0");
    else snprintf(b, n, "%c%d.%d", t < 0 ? '-' : '+', (t < 0 ? -t : t) / 10, (t < 0 ? -t : t) % 10);
}
int ui_item_value(const KApp *a, KPage page, int i, char *b, size_t n, const char **unit)
{
    int v = k_param_get(a, page, i);
    page = k_item_page(a, page, &i);   /* a pair's second page */
    *unit = "%";
    if (k_page_desc(page)) return format_desc(&k_page_desc(page)[i], v, b, n, unit);
    if (k_track_missing(a, a->track) && ((K_IS_HOME(page) && i < 4) || page == K_PAGE_SOUND)) { b[0] = 0; *unit = ""; return 0; }
    if (K_IS_HOME(page) && i < 4) return format_desc(&k_engine_at(a->sound[a->track])->edit[k_engine_macro(a->sound[a->track], i)], v, b, n, unit);
    if (K_IS_HOME(page) && i >= K_HOME_COLOR0) { snprintf(b, n, "%s", PALETTE_NAME[v % K_PALETTE]); *unit = ""; return 0; }
    {   /* a fader in dB, a pan from -50 to +50 (the mixer, HOME's LEVEL and PAN rows, the buses' RTN) */
        const int row = page == K_PAGE_MIXER ? i : K_IS_HOME(page) && i >= 4 ? (i - 4) / K_TRACKS : (page == K_PAGE_BUS1 || page == K_PAGE_BUS2) && i == 3 ? 0 : -1;
        if (row == 0) { db_text(v, b, n); *unit = "dB"; return 1; }
        if (row == 1) { snprintf(b, n, v == 50 ? "0" : "%+d", v - 50); *unit = ""; return 1; }
    }
    if ((page == K_PAGE_ENV1 && i >= 4) || (page == K_PAGE_ENV2 && i == 4)) { snprintf(b, n, "%+d", (v - 50) * 2); *unit = "%"; return 1; }   /* a destination: 50 none */
    if (page == K_PAGE_SOUND && i >= k_engine_at(a->sound[a->track])->page2) { b[0] = 0; *unit = ""; return 0; }
    if (page == K_PAGE_EDIT) { const KEngine *en = k_engine_at(a->sound[a->track]); if (k_track_missing(a, a->track) || en->page2 + i >= en->nparams) { b[0] = 0; *unit = ""; return 0; } return format_desc(&en->edit[en->page2 + i], v, b, n, unit); }
    if (page == K_PAGE_SOUND) return format_desc(&k_engine_at(a->sound[a->track])->edit[i], v, b, n, unit);   /* the engine's own */
    if (page == K_PAGE_FX) {
        int slot, param;
        const KPlugin *plug;
        k_fx_item(a, i, &slot, &param);
        if (param == -1) { snprintf(b, n, "%s", fx_name(v)); *unit = ""; return 0; }
        if (param == -3) { b[0] = 0; *unit = ""; return 0; }
        if (param == -2) { snprintf(b, n, "%d", v); return 1; }
        plug = k_effect_at(fx_type(a, i));
        if (!plug) { snprintf(b, n, "-"); *unit = ""; return 0; }
        return format_desc(&plug->desc->edit[param], v, b, n, unit);
    }
    snprintf(b, n, "%d", v);
    return 1;
}
int ui_param_track(KPage page, int index) { return K_IS_HOME(page) && index >= 4 ? K_HOME_TRACK(index) + 1 : 0; }   /* the track an item is for, 1.., or 0 (the macros: the track in hand's, no number) */
static GIcon page_icon(KPage p)
{
    switch (p) {
    case K_PAGE_HOME: case K_PAGE_TRACKS: return GI_PAGE_MIXER;
    case K_PAGE_STEP: return GI_PAGE_PATTERN;
    case K_PAGE_DRUM: return GI_PAGE_DRUM;
    case K_PAGE_ROLL: return GI_PAGE_SCL;   /* the piano */
    case K_PAGE_SONG: return GI_PAGE_SONG;
    case K_PAGE_SOUND: case K_PAGE_EDIT: return GI_PAGE_SOUND;
    case K_PAGE_FX: return GI_PAGE_FX;
    case K_PAGE_MIXER: return GI_PAGE_MIXER;
    case K_PAGE_BUS1: case K_PAGE_BUS2: return GI_PAGE_BUS;
    case K_PAGE_LFO: return GI_PAGE_LFO;
    case K_PAGE_ARP: return GI_PAGE_ARP;
    case K_PAGE_SCL: return GI_PAGE_SCL;
    case K_PAGE_CLOCK: return GI_PAGE_CLOCK;
    default: return GI_PAGE_ENV;
    }
}

/* -------------------------------------------------------------- header --- */
/* the second header: the engine (its icon and name) and the preset (no presets yet: the number is the sound's) */
static void draw_header2(const KApp *a)
{
    char b[24];
    int cy = LINE_Y + 1 + (HEAD2_H - 1) / 2, k = a->sound[a->track], w;
    g_icon2(&cv, MARGIN, cy - 10, 20, (GIcon)engine_icon(k), k_mix(th.bg, th.text, 22), th.text);
    g_text(&cv, MARGIN + 26, cy - g_text_h(GF_M) / 2, GF_M, trk_engine(a, a->track), k_track_missing(a, a->track) ? th.rec : th.text);
    snprintf(b, sizeof b, "%s", trk_preset(a, a->track));
    w = g_text_w(GF_M, b);
    g_text(&cv, cv.w - MARGIN - 4 - w, cy - g_text_h(GF_M) / 2, GF_M, b, th.mid);
}
/* the header at rest: the track, play, the tempo and four beat dots, the page's icon. What a control just changed (the
 * level, the octave, the preset, a new page) drops in a balloon from the top for a moment (draw_balloon). */
static void text_fit(int x, int y, GFont f, const char *str, int maxw, uint32_t col);
/* the balloon (a preset's name, the octave, a page, SAVE's word): the hint's box, dropping from the top to just under the header,
 * the tempo left in sight. (MASTER is not a balloon but a gauge beside the tempo: draw_header.) */
static void draw_balloon(const KApp *a)
{
    /* as the hint (draw_hint), from the top: down in 180 ms under the header, holds, and goes back up */
    char b[32];
    int32_t shown = (int32_t)(now - a->balloon.in_ms), held = (int32_t)(now - a->balloon.held_ms);
    int h = 26, w, x0, rest, y, tw, ic, slide = 0, shake = 0;
    float k, side;
    if (!a->balloon.kind || a->balloon.kind == K_BALLOON_MASTER || a->balloon.kind == K_BALLOON_HINT) return;
    if (!k_balloon_active(&a->balloon, now)) return;
    if ((a->balloon.kind == K_BALLOON_PRESET || a->balloon.kind == K_BALLOON_NO_PRESET) &&
        (a->page == K_PAGE_SOUND || a->page == K_PAGE_EDIT || a->page == K_PAGE_ENV1 || a->page == K_PAGE_ENV2 ||
         a->page == K_PAGE_ENV_DEST || a->page == K_PAGE_LFO || K_IS_HOME(a->page))) return;   /* a synth page names the preset itself;
                                                 * HOME too (its tile and its cards say it) */
    if (shown < 0) shown = 0;
    if (held < 0) held = 0;
    if (held >= (int32_t)(K_BALLOON_HOLD_MS + K_BALLOON_OUT_MS)) return;
    switch (a->balloon.kind) {
    case K_BALLOON_OCTAVE: snprintf(b, sizeof b, "OCT %+d", a->octave); break;
    case K_BALLOON_PRESET: case K_BALLOON_DIRTY: snprintf(b, sizeof b, "%s", trk_preset(a, a->track)); break;
    case K_BALLOON_NO_PRESET: snprintf(b, sizeof b, "No presets"); break;
    case K_BALLOON_MISSING: snprintf(b, sizeof b, "NO PLUGIN"); break;
    case K_BALLOON_SAVED: snprintf(b, sizeof b, "Saved"); break;
    case K_BALLOON_SAVE_FAIL: snprintf(b, sizeof b, "Not saved"); break;
    case K_BALLOON_LOADED: snprintf(b, sizeof b, "Loaded"); break;
    case K_BALLOON_ERASED: snprintf(b, sizeof b, "Erased"); break;
    case K_BALLOON_NAMED: snprintf(b, sizeof b, "Renamed"); break;
    case K_BALLOON_STOP: snprintf(b, sizeof b, "Stop to save"); break;
    case K_BALLOON_TRACKS: snprintf(b, sizeof b, "Song of more tracks"); break;   /* (a larger device's: it does not open here) */
    default: snprintf(b, sizeof b, "%s", track_page_name(a, a->page)); break;
    }
    k = shown < 180 ? (float)shown / 180.f : 1.f;   /* down in 180 ms, easing out */
    k = 1.f - (1.f - k) * (1.f - k);
    side = a->balloon.kind == K_BALLOON_PRESET && a->balloon.dir ? 1.f - k : 0.f;   /* PRESETS: from the side it turned to, not from the top */
    if (side > 0.f) k = 1.f;
    if (held >= (int32_t)K_BALLOON_HOLD_MS) { float o = (float)(held - (int32_t)K_BALLOON_HOLD_MS) / (float)K_BALLOON_OUT_MS; k *= 1.f - o * o; }   /* and up */
    /* (a later detent while it is up: the name changes in place, no slide: turned on and on, it is not animated) */
    if (a->balloon.kind == K_BALLOON_DIRTY && shown < 420) {   /* no: a shake, as a wrong password's field (two and a half swings, dying) */
        const float t = (float)shown / 420.f;
        shake = (int)(sinf(t * 6.2831853f * 3.5f) * 7.f * (1.f - t) + (sinf(t * 6.2831853f * 3.5f) >= 0.f ? .5f : -.5f));
    }
    ic = (a->balloon.kind == K_BALLOON_PRESET || a->balloon.kind == K_BALLOON_DIRTY) && !k_track_missing(a, a->track) ? 16 + 4 : 0;   /* a preset: its engine's icon before it */
    tw = g_text_w(GF_M, b);
    if (tw > cv.w - 2 * MARGIN - 40 - ic) tw = cv.w - 2 * MARGIN - 40 - ic;
    w = tw + ic + 24 < 96 ? 96 : tw + ic + 24;
    x0 = (cv.w - w) / 2 + shake + a->balloon.dir * (int)(side * (float)((cv.w + w) / 2 + 8) + .5f); rest = HEAD_H + 6;
    y = rest - (int)((float)(rest + h + 6) * (1.f - k) + .5f);
    g_drop(&cv, x0, y, w, h, 6, 3, 50);
    g_rrect_frame(&cv, x0, y, w, h, 9, a->balloon.kind == K_BALLOON_DIRTY ? th.rec : th.edge, th.surf);   /* (refused: a red rim) */
    {
        const int tx = x0 + (w - tw - ic) / 2 + slide;
        if (ic) preset_icon(a, a->track, tx, y + h / 2, 16, th.mid);
        text_fit(tx + ic, y + (h - g_text_h(GF_M)) / 2 - 1, GF_M, b, tw, th.text);
    }
}
/* the hint (K_BALLOON_HINT): a balloon that pops up from the bottom of the screen, holds, and drops back: the control on a round
 * cushion, then what it does, "(ALGORITHM) move row" */
static void draw_hint(const KApp *a)
{
    const int lanes = (prof->input & K_IN_KEYS) && k_is_drum(a, a->track);   /* a drum track on a device with keys: they pick the lane */
    const char *cap = lanes ? "BLACK KEY" : "SELECT", *what = lanes ? "select lane" : "move row";   /* (the white keys are the lane's steps) */
    /* the page's (SYNTH: a page opened) or a drum track's, arrived at on any page (KApp.hint: only where the keys pick the lane) */
    const KBalloon *b = a->balloon.kind == K_BALLOON_HINT && k_balloon_active(&a->balloon, now) ? &a->balloon : &a->hint;
    int32_t shown = (int32_t)(now - b->in_ms), held = (int32_t)(now - b->held_ms);
    int cw, ww, w2, h = 26, x0, rest, y, travel;
    float k;
    if (b->kind != K_BALLOON_HINT || !k_balloon_active(b, now) || (b == &a->hint && !lanes)) return;
    if (shown < 0) shown = 0;
    if (held < 0) held = 0;
    if (held >= (int32_t)(K_BALLOON_HOLD_MS + K_BALLOON_OUT_MS)) return;
    k = shown < 180 ? (float)shown / 180.f : 1.f;   /* up in 180 ms, easing out */
    k = 1.f - (1.f - k) * (1.f - k);
    if (held >= (int32_t)K_BALLOON_HOLD_MS) { float o = (float)(held - (int32_t)K_BALLOON_HOLD_MS) / (float)K_BALLOON_OUT_MS; k *= 1.f - o * o; }   /* and down */
    cw = g_text_w(GF_S, cap) + 12; ww = g_text_w(GF_M, what); w2 = 8 + cw + 8 + ww + 12;
    x0 = (cv.w - w2) / 2; rest = cv.h - MARGIN - 6 - h; travel = cv.h - rest;
    y = rest + (int)((float)travel * (1.f - k) + .5f);
    g_drop(&cv, x0, y, w2, h, 6, 3, 50);
    g_rrect_frame(&cv, x0, y, w2, h, 9, th.edge, th.surf);
    g_rrect(&cv, x0 + 6, y + 4, cw, h - 8, (h - 8) / 2, k_mix(th.surf, th.text, 72));   /* the cushion: round at the ends */
    g_text_box(&cv, x0 + 6, y + 4, cw, h - 8, GF_S, cap, th.ink, 0);
    g_text(&cv, x0 + 6 + cw + 8, y + (h - g_text_h(GF_M)) / 2 - 1, GF_M, what, th.text);   /* (1 px up: on the cushion's middle) */
}
/* SAVE's question on a synth page (KApp.save_ask): overwrite the user preset in hand? SAVE again yes, anything else no */
static void draw_save_ask(const KApp *a)
{
    const int w = cv.w - 2 * MARGIN - 24 < 220 ? cv.w - 2 * MARGIN - 24 : 220, h = 78, x = (cv.w - w) / 2, y = (cv.h - h) / 2 + 6;
    const int lh = g_text_h(GF_M);
    char l2[32];
    if (!a->save_ask) return;
    g_drop(&cv, x, y, w, h, 8, 4, 70);
    g_rrect_frame(&cv, x, y, w, h, 10, th.accent, th.surf);
    g_text_box(&cv, x, y + 8, w, lh, GF_M, "Overwrite preset?", th.text, 0);
    snprintf(l2, sizeof l2, "%s", a->preset_name[a->track]);
    g_text_box(&cv, x + 10, y + 10 + lh, w - 20, lh, GF_M, l2, th.accent, 0);
    {   /* the answer: SAVE on a cushion, as the hint's controls */
        const char *cap = "SAVE", *yes = "yes   other: no";
        const int cw = g_text_w(GF_S, cap) + 12, tw = g_text_w(GF_S, yes), all = cw + 6 + tw, bx = x + (w - all) / 2, by = y + h - 24;
        g_rrect(&cv, bx, by, cw, 16, 8, k_mix(th.surf, th.text, 72));
        g_text_box(&cv, bx, by, cw, 16, GF_S, cap, th.ink, 0);
        g_text(&cv, bx + cw + 6, by + (16 - g_text_h(GF_S)) / 2, GF_S, yes, th.mid);
    }
}
static void draw_header(const KApp *a)
{
    char b[32];
    int x = MARGIN, cy = HEAD_H / 2, w, d, right;
    g_vgrad(&cv, 0, 0, cv.w, HEAD_H + 2, k_mix(th.bg, 0xFFFFFF, 9), k_mix(th.bg, 0xFFFFFF, 3));   /* the bar: a step lighter than the ground, a dark line under it */
    g_hline_a(&cv, 0, HEAD_H + 2, cv.w, 0x000000, 150);
    b[0] = (char)('1' + a->track); b[1] = 0;
    g_colored(&cv, x, cy - 10, 20, 20, 5, track_hue(a->track));   /* the track in hand: its number in its colour */
    g_text_box(&cv, x, cy - 10, 20, 20, GF_M, b, th.ink, 0);
    /* one gap between the parts of a group (HGAP): chip, play, record | tempo, beat, level | page, battery */
#define HGAP 8
    x += 20 + HGAP;
    g_icon(&cv, x - TICON * 6 / 22, cy - TICON / 2, TICON, a->playing ? GI_PLAY : GI_STOP, th.text);   /* the Fill glyphs: solid (its ink 6/22 in from its box, 11/22 wide) */
    x += TICON * 11 / 22 + HGAP;
    if (a->recording)   /* a red circle while recording, in a place of its own: the tempo does not move for it */
        g_icon(&cv, x - 3, cy - 9, 18, GI_RECORD, th.rec);
    snprintf(b, sizeof b, "%d.0", a->bpm);
    w = g_text_w(GF_M, b);
    {   /* the tempo with its four beat dots, and the output's meter: a pair, centred as a whole */
        int dots = HGAP + 10, gap = HGAP, gw = 44;   /* (the meter: wider than the master's gauge it replaced, 2026-11-07) */
        int px = (cv.w - (w + dots + gap + gw)) / 2, gx;
        if (a->recording && px < 74) px = 74;   /* (the record circle, 53..71, has its place) */
        x = g_text(&cv, px, cy - g_text_h(GF_M) / 2 - 1, GF_M, b, th.text);   /* (1 px up: the figures' ink on the bar's middle, as the chip, play, dots, battery) */
        for (d = 0; d < 4; d++)   /* four dots count the beat while playing: 2 x 2, as tall as the figures (10 px), clockwise from the top left */
            g_rrect(&cv, px + w + HGAP + (d == 1 || d == 2) * 6, cy - 5 + (d >> 1) * 6, 4, 4, 2, d == a->beat ? th.accent : th.dim);
        gx = px + w + dots + gap;
        header_meter = (KRect){gx - 6, 0, gw + 12, HEAD_H};   /* (its touch target: the bar's height, 6 px either side) */
        /* the output's level, left over right: two lanes of 2 px, a pixel apart (5 px: centred on the bar
                                     * with the dots' 10), green to -14 dB, yellow to -5, red over; no number, no box, always shown */
        {   int ln;
            for (ln = 0; ln < 2; ln++) {
                const int ly = cy - 3 + ln * 3, fill = gw * a->out_lv[ln] / 100;
                g_fill(&cv, gx, ly, gw, 2, k_mix(th.bg, th.text, 14));
                if (fill > 0) {
                    const int g1 = gw * 70 / 100, g2 = gw * 90 / 100;
                    g_fill(&cv, gx, ly, fill < g1 ? fill : g1, 2, th.ok);
                    if (fill > g1) g_fill(&cv, gx + g1, ly, (fill < g2 ? fill : g2) - g1, 2, 0xFFD60A);
                    if (fill > g2) g_fill(&cv, gx + g2, ly, fill - g2, 2, th.rec);
                }
            } }
    }
    w = PICON;
    right = cv.w - MARGIN - 4;
    if (a->battery >= 0) {   /* the battery, top right: low is the warning colour */
        GIcon bi = a->charging ? GI_BATTERY_CHARGING : (GIcon)(GI_BATTERY_0 + a->battery);
        int bx = cv.w - MARGIN - (BAT * 438 + 250) / 500;   /* the glyph's nub (x 438 of 500) at the margin */
        right = bx + BAT * 75 / 500;                         /* its left edge (x 75) */
        uint32_t line = a->charging ? th.ok : a->battery <= 1 ? th.rec : th.text;   /* charging: the bolt is green */
        g_icon2(&cv, bx, cy - BAT / 2, BAT, bi, k_mix(th.bg, a->charging ? th.text : line, 30), line);
        right -= HGAP - 1;   /* (the page icon's ink stops a pixel inside its box) */
    }
    header_page = (KRect){right - w, 0, w, HEAD_H};
    g_icon2(&cv, header_page.x, cy - PICON / 2, PICON, page_icon(a->page), k_mix(th.bg, th.text, 22), a->menu_open ? th.text : th.mid);
}

/* --------------------------------------------------------------- parts --- */
/* a lit face: lighter at the top, darker at the bottom, a hair of light on the top edge (what keeps a part from being flat) */
static void face(int x, int y, int w, int h, int r, uint32_t col, int light, int dark)
{
    g_rrect_grad(&cv, x, y, w, h, r, k_mix(col, 0xFFFFFF, light), k_mix(col, 0x000000, dark));
}
static void panel_box(KRect r)   /* a panel: raised, lit from above, a soft shadow under it */
{
    g_panel(&cv, r.x, r.y, r.w, r.h, 8, th.surf, 40);
}
/* an inactive section: a recess */
static void ghost_box(int x, int y, int w, int h) { g_sunken(&cv, x, y, w, h, 8, th.bg); }
/* a knob with a dark metal face inside its ring */
static void knob(int cx, int cy, int r, int v, int bip, uint32_t arc, uint32_t ring, uint32_t mark)
{
    g_knob_face(&cv, cx, cy, r, k_mix(th.bg, th.text, 22));
    g_knob(&cv, cx, cy, r, v, bip, arc, ring, mark);
}
/* a fader slot: a groove, dark at its core */
static void slot(int cx, int y, int h)
{
    g_rrect(&cv, cx - 1, y, 3, h, 1, k_mix(th.bg, th.text, 16));
    g_rrect(&cv, cx, y + 1, 1, h - 1, 0, k_mix(th.bg, 0x000000, 80));
}
/* a tab: round at the top, square at the bottom */
static void tab_shape(int x, int y, int w, int h, uint32_t col)
{
    g_rrect(&cv, x, y, w, h, 6, col);
    g_fill(&cv, x, y + h / 2, w, h - h / 2, col);
}
static void tab_shape_a(int x, int y, int w, int h, uint32_t col, int alpha)
{
    g_rrect_a(&cv, x, y, w, h / 2 + 3, 5, col, alpha);
    g_rrect_a(&cv, x, y + h / 2, w, h - h / 2, 0, col, alpha);
}
/* a well: a recess for what is shown (a graph, a grid): darker than the ground, shaded along its top edge, lit along its bottom one */
static void well(KRect r) { g_sunken(&cv, r.x, r.y, r.w, r.h, 8, th.bg); }
/* a curve with a glow: a broad faint stroke under the line */
static void curve_glow(const float *xy, int n, float thick, uint32_t col)
{
    g_curve(&cv, xy, n, thick + 2.f, k_mix(th.bg, col, 20));
    g_curve(&cv, xy, n, thick, col);
}
static void chip(const char *s, KRect r, int selected, GFont f)
{
    if (selected) g_colored(&cv, r.x, r.y, r.w, r.h, 5, th.sel); else g_panel(&cv, r.x, r.y, r.w, r.h, 5, th.raise, 0);
    g_text_box(&cv, r.x, r.y, r.w, r.h, f, s, selected ? th.ink : th.text, 0);
}
/* a card is open while its parameter was touched or turned within the hold (several knobs can be turned together) */
static int touched_recent(const KApp *a, int i) { return i >= 0 && i < K_ITEM_SLOTS && (a->touched >> i & 1u) && now - a->touch_ms[i] < feel.hold_ms; }
/* the pages whose picture does not need the whole room (the envelopes, the LFO) keep their cards open, the values showing */
static int cards_open(const KApp *a) { return a && (a->page == K_PAGE_ENV1 || a->page == K_PAGE_ENV2 || a->page == K_PAGE_ENV_DEST || a->page == K_PAGE_LFO || a->page == K_PAGE_ARP); }   /* (ARP: always open) */
static int card_wanted(const KApp *a, int i) { return touched_recent(a, i) || (cards_open(a) && i < k_param_count(a->page)); }
static int hot_param(const KApp *a, int i)
{
    if (!k_profile_cursor(prof)) return touched_recent(a, i);   /* no cursor: the ones just turned */
    return a->focus_count && a->focus[a->focused].kind == K_NODE_PARAM && a->focus[a->focused].index == i;
}

/* a card's label in mixed case: the tables keep Felucca's capitals (WAVE, CUT, DRV ...), the card shows them as Wave, Cut, Drv; a few stay
 * as they are (BPM, FX1, FX2). Lower case is narrower, so what fits in capitals fits here. */
static const char *card_label(const char *s, char *out, size_t n)
{
    static const char *const KEEP[] = {"BPM", "FX1", "FX2", "B1", "B2", "RTN", "FB"};
    size_t i, w = 0;
    for (i = 0; i < sizeof KEEP / sizeof KEEP[0]; i++)
        if (!strcmp(s, KEEP[i])) return s;
    for (i = 0; s[i] && w + 1 < n; i++, w++) {
        char c = s[i], prev = i ? s[i - 1] : ' ';
        out[w] = (c >= 'A' && c <= 'Z' && prev != ' ' && prev != '-' && prev != '/') ? (char)(c + 32) : c;
    }
    out[w] = 0;
    return out;
}
/* a parameter card. At rest: its label and a thin gauge. Touched or turned: it grows upward over the picture and shows
 * its value and unit too, for a moment. i: the parameter; pos: its place in the window (the knob that turns it, counting
 * from the left); rest: the card at rest (the focus rectangle stays there while the drawn card moves). */
static int card_dim;   /* the card is of a row that is not the one the knobs hold */
/* the item is a destination of the host's modulation the track's engine does not read (KEngine.nomod: ENV 1's FLT and SHP, the
 * LFO's Filter and Shape): it still turns, and is shown dim */
static int mod_unused(const KApp *a, KPage pg, int i)
{
    const unsigned nm = k_track_missing(a, a->track) ? 0u : k_engine_at(a->sound[a->track])->nomod;   /* (missing: the sine reads all) */
    pg = k_item_page(a, pg, &i);
    if (!nm || (pg != K_PAGE_ENV1 && pg != K_PAGE_LFO)) return 0;
    return (i == 5 && (nm & K_NOMOD_FILTER)) || (i == 6 && (nm & K_NOMOD_SHAPE));
}
static void card(KApp *a, int i, int pos, KRect rest)
{
    int v = k_param_get(a, a->page, i), hot = hot_param(a, i), vx, cx, gw, gy;
    uint32_t gcol = a->page == K_PAGE_FX ? fx_accent(fx_type(a, i)) : a->page == K_PAGE_MIXER ? track_hue(a->track) : K_IS_HOME(a->page) ? track_hue(i < 4 ? a->track : K_HOME_TRACK(i)) : th.sel;   /* the gauge of a track's card: in the track's colour */
    float open = card_open[i];
    int grow = (int)((CARD_FULL - CARD_H) * open + .5f), pad = (int)(6 * open + .5f), alpha = (int)(255 * open + .5f);
    KRect r = {rest.x, rest.y - grow, rest.w, rest.h + grow};
    char b[8];
    (void)pos;
    cx = r.x + pad + 4; gw = r.w - 2 * pad - 8;   /* 4 px in from each side: the gauge stays inside the tab */
    gy = rest.y + rest.h - 6 - (int)((CARD_FULL - CARD_H + 1) * open + .5f);   /* the gauge rises with the box: the value goes under it */
    k_set_bounds(a, K_NODE_PARAM, i, rest);
    if (!ui_item_name(a, a->page, i)[0]) return;   /* a blank card: room for what is to come */
    {   /* each card is a tab of its own: round at the top, square below, plain grey; the one in use lit, with a bar on top */
        uint32_t grey = k_mix(th.bg, th.text, 11), top = k_mix(grey, 0xFFFFFF, 7), bot = k_mix(grey, 0x000000, 7);
        int hh = (rest.h - 1) / 2;
        g_drop(&cv, rest.x, rest.y, rest.w, rest.h, 0, 3, 45);
        tab_shape(rest.x, rest.y, rest.w, rest.h, k_mix(grey, 0x000000, 60));
        g_rrect_grad(&cv, rest.x + 1, rest.y + 1, rest.w - 2, rest.h - 1, 5, top, bot);   /* the square foot: the same gradient, carried on */
        g_vgrad(&cv, rest.x + 1, rest.y + 1 + hh, rest.w - 2, rest.h - 1 - hh, k_mix(top, bot, hh * 100 / (rest.h - 2)), bot);
        g_hline_a(&cv, rest.x + 5, rest.y + 1, rest.w - 10, 0xFFFFFF, 34);
    }
    if (alpha > 0) {   /* the box appears only for the card in use */
        uint32_t grey = k_mix(th.bg, th.text, 11);
        g_rrect_a(&cv, r.x, r.y, r.w, r.h, 6, k_mix(grey, 0x000000, 60), alpha);
        g_rrect_grad_a(&cv, r.x + 1, r.y + 1, r.w - 2, r.h - 2, 5, k_mix(grey, 0xFFFFFF, 7), k_mix(grey, 0x000000, 7), alpha);   /* the grey it has closed: only size and place animate */
        g_hline_a(&cv, r.x + 6, r.y + 1, r.w - 12, 0xFFFFFF, 34 * alpha / 255);
    }
    {   /* the label, centred; for a track's item (the mixer) the track's number first, in a blue cushion */
        char cased[24];
        const char *name = card_label(ui_item_name(a, a->page, i), cased, sizeof cased);
        int trk = ui_param_track(a->page, i), ico = ui_item_icon(a, a->page, i);
        uint32_t ink = card_dim ? th.dim : a->page == K_PAGE_FX ? gcol : th.mid;
        if (trk) {
            int nw = g_text_w(GF_S, name), total = 12 + 3 + nw, lx = r.x + (r.w - total) / 2;
            char nb[2] = {(char)('0' + trk), 0};
            g_colored(&cv, lx, r.y + 2, 12, 13, 4, track_hue(trk - 1));
            g_text_box(&cv, lx, r.y + 1, 12, 15, GF_S, nb, th.ink, 0);
            g_text(&cv, lx + 15, r.y + 1, GF_S, name, ink);
        } else if (ico >= 0) {   /* an icon before the label, the pair centred */
            int nw = g_text_w(GF_S, name), total = 12 + 3 + nw, lx = r.x + (r.w - total) / 2;
            g_icon2(&cv, lx, r.y + 2, 12, (GIcon)ico, k_mix(th.bg, th.text, 48), ink);
            g_text(&cv, lx + 15, r.y + 1, GF_S, name, ink);
        } else {
            g_text_box(&cv, r.x + 2, r.y + 1, r.w - 4, 15, GF_S, name, ink, 0);
        }
    }
    if (a->page == K_PAGE_FX) {
        /* FX parameters live as rotary controls in the picture above. Cards
         * are labels and transient readouts, not a second set of bar gauges. */
        if (open > .5f) {
            const char *unit;
            int tw;
            ui_item_value(a, a->page, i, b, sizeof b, &unit);
            if (b[0]) {
                tw = g_text_w(GF_M, b) + (unit[0] ? 2 + g_text_w(GF_S, unit) : 0);
                vx = g_text(&cv, cx + (gw - tw) / 2, gy + 5, GF_M, b, th.text);
                if (unit[0]) g_text(&cv, vx + 2, gy + 9, GF_S, unit, th.mid);
            }
        }
        return;
    }
    if (k_page_desc(a->page)) {   /* where it stands in its range */
        const KParamDesc *d = &k_page_desc(a->page)[i];
        v = d->max > d->min ? (v - d->min) * 100 / (d->max - d->min) : 0;
    } else if (K_IS_HOME(a->page) && i >= K_HOME_COLOR0) v = v * 100 / (K_PALETTE - 1);   /* the colour: its place in the palette */
    else if (K_IS_HOME(a->page) && i < 4) {   /* a track's macro: where it stands in its range */
        const KParamDesc *d = &k_engine_at(a->sound[a->track])->edit[k_engine_macro(a->sound[a->track], i)];
        v = d->max > d->min ? (v - d->min) * 100 / (d->max - d->min) : 0;
    }   /* the colour: its place in the palette */
    else if (a->page == K_PAGE_SOUND && i >= 0 && i < k_engine_at(a->sound[a->track])->nparams) {   /* where it stands in its own range */
        const KParamDesc *d = &k_engine_at(a->sound[a->track])->edit[i];
        v = d->max > d->min ? (v - d->min) * 100 / (d->max - d->min) : 0;
    }
    v = v < 0 ? 0 : v > 100 ? 100 : v;   /* (the gauge stays in its track whatever the value) */
    g_rrect(&cv, cx, gy, gw, 3, 1, k_mix(th.bg, 0x000000, 55));   /* the trough: sunk */
    if (v > 0) g_colored(&cv, cx, gy, gw * v / 100 < 3 ? 3 : gw * v / 100, 3, 1, hot ? (gcol == th.sel ? th.accent : k_mix(gcol, 0xFFFFFF, 25)) : card_dim ? th.dim : gcol);
    if (open > .5f) {   /* the value and unit under the gauge, once the card is mostly open; centred, as the label is */
        int tw;
        const char *unit;
        ui_item_value(a, a->page, i, b, sizeof b, &unit);
        tw = g_text_w(GF_M, b) + (unit[0] ? 2 + g_text_w(GF_S, unit) : 0);
        vx = g_text(&cv, cx + (gw - tw) / 2, gy + 5, GF_M, b, th.text);
        if (unit[0]) g_text(&cv, vx + 2, gy + 9, GF_S, unit, th.mid);
    }
}
static void cards(KApp *a)
{
    int i, g = 2, vis = k_params_visible(a), cnt = k_param_count(a->page), total = cards_area.w - (vis - 1) * g, rows = 1, r;
    if (cnt > vis && !k_page_rowed(a->page)) {   /* more parameters than cards: the thumb of the window on that line (a rowed page shows its row in its picture) */
        g_fill(&cv, cards_area.x + cards_area.w * a->win / cnt, cards_area.y - 3, cards_area.w * vis / cnt, 1, th.mid);
    }
    for (r = 0; r < rows; r++) {   /* the inserts show both slots, the one the knobs hold bright */
        card_dim = rows > 1 && r != a->win / 4;
        for (i = 0; i < vis; i++) {   /* the remainder is spread, so the row is as wide as the picture above it */
            int x0 = cards_area.x + total * i / vis + i * g, x1 = cards_area.x + total * (i + 1) / vis + i * g;
            if (a->page == K_PAGE_SOUND && a->win == 0 && vis >= 2) {   /* the engine row: the engine card is two cards wide (the rest of the row is blank) */
                if (i == 1) continue;
                if (i == 0) x1 = cards_area.x + total * 2 / vis + g;
            }
            {   const int it = rows > 1 ? r * 4 + i : a->win + i, d0 = card_dim;
                card_dim = d0 || mod_unused(a, a->page, it);
                card(a, it, i, (KRect){x0, cards_area.y + r * (CARD_H + 2), x1 - x0, CARD_H});
                card_dim = d0; }
        }
    }
    card_dim = 0;
}
/* Moves each card toward open (the parameter last touched, for a moment) or shut. Returns 1 while one is moving or
 * the hold is running out, so the platform keeps drawing. */
static int cards_step(const KApp *a)
{
    int i, busy = 0;
    float dt = last_now && now >= last_now ? (float)(now - last_now) : 0;
    for (i = 0; i < K_ITEM_SLOTS; i++) {
        int want = card_wanted(a, i);
        float target = want ? 1.f : 0.f, step = dt / (want ? feel.open_ms : feel.close_ms);
        if (card_open[i] < target) { card_open[i] += step; if (card_open[i] > target) card_open[i] = target; }
        else if (card_open[i] > target) { card_open[i] -= step; if (card_open[i] < target) card_open[i] = target; }
        busy |= touched_recent(a, i) || card_open[i] != target;
    }
    last_now = now;
    return busy;
}

/* ------------------------------------------------------------- pictures --- */
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

/* the cells of a step row are 16 in four groups of four, the remainder spread so the row ends at the margin */
static KRect step_cell(int x0, int w, int i, int y, int h)
{
    int cw = w - 15 * 2 - 3 * 3;
    return (KRect){x0 + cw * i / K_STEPS + i * 2 + (i / 4) * 3, y, cw * (i + 1) / K_STEPS - cw * i / K_STEPS, h};
}
/* STEP: the notes of the track like a piano roll (a bar for each step that sounds: its pitch up, its length across,
 * its velocity in the brightness), the step in hand outlined, the playhead a tint; under it the row of the 16 steps */
/* the notes of the track in hand's pattern (KApp.roll): k the slot, n the note (KNote.at & 15 its step) */
#define FOR_PAT_NOTES(a, t, k, n) for ((k) = 0; (k) < K_ROLL_NOTES; (k)++) if (((n) = &(a)->roll[t][k])->len && ((n)->at >> 4) == (a)->pattern[t])
static int step_top(const KApp *a, int t, int pat, int st)   /* the highest note starting at step st of pattern pat (a miniature's mark), -1 none */
{
    int k, top = -1;
    for (k = 0; k < K_ROLL_NOTES; k++) { const KNote *n = &a->roll[t][k]; if (n->len && n->at == (uint8_t)(pat << 4 | st) && n->note > top) top = n->note; }
    return top;
}
static int ghost_at(const KApp *a, int t) { return !k_roll_count(a, t, a->pattern[t], a->cur[t]); }   /* the step in hand empty: its ghost (the next note) shows */
static void pic_step(KApp *a)
{
    int t = a->track, i, strip = 10, roll_h = pic.h - strip - GAP - 2 * PIC_PAD, x0 = pic.x + PIC_PAD, w = pic.w - 2 * PIC_PAD;
    int lo = 127, hi = 0, top, rows = 24, rh, ry = pic.y + PIC_PAD, sy = pic.y + pic.h - PIC_PAD - strip, cur = a->cur[t];
    uint16_t bits = a->steps[t][a->pattern[t]];
    {   const KNote *n; int k;
        FOR_PAT_NOTES(a, t, k, n) { if (n->note < lo) lo = n->note; if (n->note > hi) hi = n->note; }
        if (ghost_at(a, t) || hi < lo) { if (a->rnote[t] < lo) lo = a->rnote[t]; if (a->rnote[t] > hi) hi = a->rnote[t]; } }
    {   /* a window of two octaves on whole octaves (it holds still while a note moves within one), the lowest note's octave up */
        int base = lo / 12 * 12;
        if (hi - base >= rows) base = hi / 12 * 12 - 12;
        if (base < 0) base = 0;
        top = base + rows;
    }
    rh = roll_h / rows; if (rh < 2) rh = 2;
    for (i = 0; i < K_STEPS; i++) {   /* the columns */
        KRect c = step_cell(x0, w, i, ry, roll_h);
        int play = a->playing && a->step == i;
        g_rrect(&cv, c.x, c.y, c.w, c.h, 2, play ? k_mix(th.surf, th.theme, 30) : i / 4 % 2 ? k_mix(th.surf, th.text, 5) : k_mix(th.surf, th.text, 9));
    }
    for (i = top - rows; i < top; i++)   /* a line at each C, with the octave's number only in the mind */
        if (i % 12 == 0) g_fill(&cv, x0, ry + (top - i) * roll_h / rows - 1, w, 1, th.line);
    {   /* the notes: a bar each (a chord: one over another), the ghost of the next note on an empty step in hand */
        const KNote *n; int k;
        FOR_PAT_NOTES(a, t, k, n) {
            const int st = n->at & 15, j = st + n->len - 1 > K_STEPS - 1 ? K_STEPS - 1 : st + n->len - 1;
            const KRect c = step_cell(x0, w, st, ry, roll_h), e = step_cell(x0, w, j, ry, roll_h);
            int y = ry + (top - n->note) * roll_h / rows;
            if (y < ry) y = ry;
            if (y > ry + roll_h - rh) y = ry + roll_h - rh;
            face(c.x, y, e.x + e.w - c.x, rh, 1, k_mix(th.dim, th.theme, n->vel * 100 / 127), 16, 16);
        }
        if (ghost_at(a, t)) {
            const KRect c = step_cell(x0, w, cur, ry, roll_h);
            int y = ry + (top - a->rnote[t]) * roll_h / rows;
            if (y < ry) y = ry;
            if (y > ry + roll_h - rh) y = ry + roll_h - rh;
            g_rrect(&cv, c.x, y, c.w, rh, 1, k_mix(th.surf, th.text, 25));   /* a note not switched on, as a ghost */
        }
    }
    for (i = 0; i < K_STEPS; i++) {
        KRect c = step_cell(x0, w, i, ry, roll_h), s = step_cell(x0, w, i, sy, strip);
        int on = (bits >> i) & 1;
        k_set_bounds(a, K_NODE_STEP, i, s);
        if (on) { g_shadow(&cv, s.x, s.y, s.w, s.h, 3, 0, 0, 2, th.theme, 30); g_colored(&cv, s.x, s.y, s.w, s.h, 3, th.theme); }   /* a faint glow */
        else g_sunken(&cv, s.x, s.y, s.w, s.h, 3, th.raise);
        if (i == cur) {   /* the step in hand */
            g_rrect(&cv, c.x - 1, ry - 1, c.w + 2, 1, 0, th.accent);
            g_rrect(&cv, s.x - 1, s.y - 1, s.w + 2, 1, 0, th.accent);
            g_rrect(&cv, s.x - 1, s.y + s.h, s.w + 2, 1, 0, th.accent);
        }
    }
}
/* DRUM: a row of 16 cells for each lane, coloured by what the lane is (kick and snare, hats, claps and cymbals, toms), a switched-on
 * cell in the colour and an off one in a dark tint of it; the lane in hand has its name in a chip, the playhead lights its column.
 * A bracket under the grid marks the length of the pattern. */
/* a drum lane's name: its piece's (Kreisel's DRUM: "T8 TOM" -> "TM"), else the engine's lane names */
static const char *lane_label(const KApp *a, int t, int l)
{
    const KEngine *e = k_engine_at(a->sound[t]);
    static char b[K_LANES][3];
    const char *nm, *sp;
    if (e->uid != K_UID('D', 'R', 'U', 'M')) return e->lanes[l] ? e->lanes[l] : "-";
    nm = e->edit[0].names[k_param_clamp(&e->edit[0], a->lane_p[t][l][0])];
    sp = strchr(nm, ' ');
    sp = sp ? sp + 1 : nm;
    b[l][0] = sp[0];
    b[l][1] = !strcmp(sp, "TOM") ? 'M' : !strcmp(sp, "CNG") ? 'G' : sp[1];   /* TM, CG; SHA: SH */
    b[l][2] = 0;
    return b[l];
}
static uint32_t lane_hue(const KApp *a, int t, int l)   /* by what the lane plays: kick and snare pink, metal orange, toms cyan, the rest purple */
{
    const char *n = lane_label(a, t, l);
    if (!strcmp(n, "BD") || !strcmp(n, "SD")) return 0xD030B0;
    if (!strcmp(n, "CH") || !strcmp(n, "OH") || !strcmp(n, "CY")) return 0xD98A2B;
    if (!strcmp(n, "TM") || !strcmp(n, "CG")) return 0x5CCBCF;
    if (!strcmp(n, "CP")) return 0xA8CC40;
    return 0x8A44E0;
}
static void pic_drum(KApp *a)
{
    int t = a->track, l, i, lab = 20, gap = 2, br = 5, rh = (pic.h - 2 * PIC_PAD - br - (K_LANES - 1) * gap) / K_LANES, y0, x0 = pic.x + PIC_PAD + lab + 4, w = pic.w - 2 * PIC_PAD - lab - 4;
    y0 = pic.y + PIC_PAD;
    for (l = 0; l < K_LANES; l++) {
        int y = y0 + l * (rh + gap), cur = l == a->cur_lane[t];
        uint32_t hue = lane_hue(a, t, l);
        if (rh >= 9) g_text_box(&cv, pic.x + PIC_PAD, y, lab, rh, GF_S, lane_label(a, t, l), cur ? th.accent : th.dim, 0);
        for (i = 0; i < K_STEPS; i++) {
            KRect r = step_cell(x0, w, i, y, rh);
            int on = (a->lane_on[t][l] >> i) & 1, play = a->playing && a->step == i;
            uint32_t hot = play ? k_mix(hue, 0xFFFFFF, 35) : hue;
            k_set_bounds(a, K_NODE_STEP, l * K_STEPS + i, r);
            if (on) { if (play) g_shadow(&cv, r.x, r.y, r.w, r.h, 2, 0, 0, 2, hue, 35); g_colored(&cv, r.x, r.y, r.w, r.h, 2, hot); }
            else g_sunken(&cv, r.x, r.y, r.w, r.h, 2, k_mix(th.bg, hue, play ? 30 : 17));
        }
    }
    {   /* the bracket: the pattern's 16 steps */
        int by = pic.y + pic.h - PIC_PAD - br + 1;
        g_fill(&cv, x0, by, w, 1, th.mid);
        g_fill(&cv, x0, by - 2, 1, 3, th.mid);
        g_fill(&cv, x0 + w - 1, by - 2, 1, 3, th.mid);
    }
}

/* the scales' semitones (bit i: the note i above the root is in it), as SCL names them: CHR MAJ MIN DOR MIX PEN MPEN HARM PHRY LYD LOC MEL BLUES WHOLE DIMHW DIMWH */
static const uint16_t MASK[16] = {0xFFF, 0xAB5, 0x5AD, 0x6AD, 0x6B5, 0x295, 0x4A9, 0x9AD, 0x5AB, 0xAD5, 0x56B, 0xAAD, 0x4E9, 0x555, 0x6DB, 0xB6D};
/* ROLL: the piano roll, after Felucca 2.0's: 21 semitone rows, the highest on top, the grid across the whole picture (the C rows
 * are named faintly over its left edge); rows in the track's scale (SCL: root and scale) are tinted, a C row closes with a line;
 * a line between the steps, the beats brighter; a note is a bar on its row as long as its length (velocity in its brightness,
 * the note in hand in the accent); a note out of view leaves a 1 px mark on the edge; the cursor a frame round its column, the
 * playhead a 1 px accent line. The view fits the notes of the page, else follows the cursor's note, a third of the way a frame. */
#define ROLL_ROWS 21
static int roll_lo, roll_trk = -1, roll_moving, roll_manual;   /* roll_manual: the finger scrolled it (held until a pad's input) */
static struct { int on, x0, gw, top, rh, rows; } rg;   /* the grid as last drawn: the finger's cells */
static void roll_follow(const KApp *a)
{
    int t = a->track, k, lo = 127, hi = -1, tgt, d, cur = roll_lo, snap = roll_trk != t;
    const KNote *n;
    if (roll_manual && roll_trk == t && cur_touch.hide) { roll_moving = 0; return; }   /* (scrolled by the finger: kept) */
    roll_manual = 0;
    FOR_PAT_NOTES(a, t, k, n) { if (n->note < lo) lo = n->note; if (n->note > hi) hi = n->note; }
    if (hi < 0) lo = hi = a->rnote[t];
    if (hi - lo <= ROLL_ROWS - 1) tgt = !snap && !roll_moving && lo >= cur && hi <= cur + ROLL_ROWS - 1 ? cur : (lo + hi + 1) / 2 - ROLL_ROWS / 2;   /* all fit: centred, then kept */
    else tgt = a->rnote[t] - ROLL_ROWS / 2;   /* too wide: the note in hand in the middle */
    if (tgt < 0) tgt = 0;
    if (tgt > 128 - ROLL_ROWS) tgt = 128 - ROLL_ROWS;
    d = tgt - cur;
    roll_lo = snap ? tgt : cur + (d / 3 ? d / 3 : d > 0 ? 1 : d < 0 ? -1 : 0);
    roll_moving = roll_lo != tgt;
    roll_trk = t;
}
static void pic_roll(KApp *a)
{
    int t = a->track, i, k, rows = ROLL_ROWS, rh_all = pic.h - 2 * PIC_PAD, rh = rh_all / rows, top = pic.y + PIC_PAD + (rh_all - rh * rows) / 2;
    int x0 = pic.x + PIC_PAD, gw = pic.w - 2 * PIC_PAD, ybot = top + rows * rh, cur = a->cur[t];
    int root = a->params[t][K_PAGE_SCL][0], scl = a->params[t][K_PAGE_SCL][1];
#define RX(i) (x0 + gw * (i) / K_STEPS)   /* the columns share the whole width, the remainder spread */
    static const int BLACK[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    uint16_t bits = a->steps[t][a->pattern[t]];
    roll_follow(a);
    rg.on = 1; rg.x0 = x0; rg.gw = gw; rg.top = top; rg.rh = rh; rg.rows = rows;
    for (k = 0; k < rows; k++) {   /* the rows: tinted in the scale, the keys, the C names */
        int n = roll_lo + rows - 1 - k, y = top + k * rh, pc = n % 12, in = (MASK[scl & 15] >> ((n - root + 120) % 12)) & 1;
        if (scl == 0) in = !BLACK[pc];   /* chromatic: the white keys */
        g_fill(&cv, x0, y, gw, rh, in ? k_mix(th.bg, th.text, 6) : k_mix(th.bg, 0x000000, 25));
        if (pc == 0) g_fill(&cv, x0, y + rh - 1, gw, 1, th.line);
    }
    g_hline_a(&cv, x0, top, gw, 0x000000, 140); g_hline_a(&cv, x0, top + 1, gw, 0x000000, 60);   /* the recess: shaded under its top edge */
    for (i = 0; i <= K_STEPS; i++)   /* the step lines, the beats brighter */
        g_fill(&cv, RX(i) - (i == K_STEPS), top, 1, ybot - top, i % 4 ? k_mix(th.bg, th.text, 6) : th.line);
    for (k = 0; k < rows; k++) {   /* the C rows named, faintly, over the grid at its left edge (under the notes) */
        int n = roll_lo + rows - 1 - k;
        if (n % 12 == 0) {
            char b[6];
            snprintf(b, sizeof b, "C%d", n / 12 - 1);
            g_text(&cv, x0 + 3, top + k * rh + rh / 2 - g_text_h(GF_S) / 2, GF_S, b, k_mix(th.bg, th.text, 30));
        }
    }
    (void)bits;
    for (i = 0; i < K_STEPS; i++) {   /* the columns: the targets of the steps, the playhead */
        int x = RX(i), cw = RX(i + 1) - x;
        KRect col = {x, top, cw, ybot - top};
        k_set_bounds(a, K_NODE_STEP, i, col);
        if (a->playing && a->step == i) g_fill(&cv, x + cw / 2, top, 1, ybot - top, th.accent);
    }
    {   /* the notes: a bar each on its row (a chord, bars over each other), the note in hand in the accent; out of view a mark on
         * the edge; the step in hand empty, the next note's ghost */
        const KNote *n; int k;
        FOR_PAT_NOTES(a, t, k, n) {
            const int st = n->at & 15, j = st + n->len - 1 > K_STEPS - 1 ? K_STEPS - 1 : st + n->len - 1, x = RX(st), bw = RX(j + 1) - x - 1;
            const int r = roll_lo + rows - 1 - n->note, hot = k == a->rsel[t];
            if (n->note >= roll_lo + rows) { g_fill(&cv, x + 1, top, bw, 1, th.mid); continue; }
            if (n->note < roll_lo) { g_fill(&cv, x + 1, ybot - 1, bw, 1, th.mid); continue; }
            face(x + 1, top + r * rh + 1, bw, rh - 2, 1, hot ? th.accent : k_mix(th.dim, th.theme, n->vel * 100 / 127), 16, 16);
        }
        if (ghost_at(a, t) && a->rnote[t] >= roll_lo && a->rnote[t] < roll_lo + rows) {
            const int x = RX(cur), cw = RX(cur + 1) - x, r = roll_lo + rows - 1 - a->rnote[t];
            g_rrect(&cv, x + 1, top + r * rh + 1, cw - 1, rh - 2, 1, k_mix(th.bg, th.text, 22));   /* the note in hand, not switched on: a ghost */
        }
    }
    {   /* the cursor: a frame round its column */
        int fx = RX(cur) - 1, fw = RX(cur + 1) - RX(cur) + 2, fy = top - 2, fh = ybot - top + 4;
        g_fill(&cv, fx, fy, fw, 1, th.text); g_fill(&cv, fx, fy + fh - 1, fw, 1, th.text);
        g_fill(&cv, fx, fy, 1, fh, th.text); g_fill(&cv, fx + fw - 1, fy, 1, fh, th.text);
    }
}
/* the piano roll under a finger or a pointer, as a DAW's: down on an empty cell draws a note there (the last length, sliding right
 * makes it longer); down on a note takes it, sliding moves it in time and pitch, from its right end sizes it, let go unmoved
 * deletes it; down on the left edge (the C names) and sliding scrolls the rows. The note heard while it is held. A tap alone (the
 * web's, phase -1): a note on an empty cell, none on a note. Not on a drum track (its roll is DRUM) or under an overlay. */
static struct { int mode, slot, grab, start, moved, note, y0, lo0; } rd;   /* mode 0 none, 1 moving, 2 sizing, 3 drawn, 4 scrolling */
static int roll_cell(int x, int y, int *st, int *n, int clampit)
{
    int s, r;
    if (!rg.on || rg.gw <= 0 || rg.rh <= 0) return 0;
    if (!clampit && (x < rg.x0 || x >= rg.x0 + rg.gw || y < rg.top || y >= rg.top + rg.rows * rg.rh)) return 0;
    s = (x - rg.x0) * K_STEPS / rg.gw; r = (y - rg.top) / rg.rh;
    if (x < rg.x0) s = 0;
    if (y < rg.top) r = 0;
    *st = s < 0 ? 0 : s > K_STEPS - 1 ? K_STEPS - 1 : s;
    r = r < 0 ? 0 : r > rg.rows - 1 ? rg.rows - 1 : r;
    *n = roll_lo + rg.rows - 1 - r;
    return 1;
}
static void roll_hear(KApp *a, int note) { if (note != rd.note) { if (rd.note >= 0) k_preview(a, rd.note, 0); if (note >= 0) k_preview(a, note, 1); rd.note = note; } }
static int roll_touch(KApp *a, int phase, int x, int y, uint32_t ms)
{
    const int t = a->track, p = a->pattern[t];
    int st, n;
    (void)ms;
    if (phase <= 0) {
        if (a->page != K_PAGE_ROLL || k_is_drum(a, t) || a->menu_open || a->settings_open || a->save_open || a->save_ask || !roll_cell(x, y, &st, &n, 0)) return 0;
        if (phase < 0) {   /* a tap alone */
            const int hit = k_roll_at(a, t, p, st, n);
            if (hit >= 0) k_roll_remove(a, t, hit);
            else k_roll_select(a, t, k_roll_add(a, t, p, st, n, a->rlen[t], a->rvel[t]));
            return 1;
        }
        rd.moved = 0; rd.note = -1;
        if (x < rg.x0 + 14) { rd.mode = 4; rd.y0 = y; rd.lo0 = roll_lo; return 1; }   /* the left edge: the rows scroll */
        rd.slot = k_roll_at(a, t, p, st, n);
        if (rd.slot >= 0) {
            const KNote *k = &a->roll[t][rd.slot];
            const int s0 = k->at & 15, end = s0 + k->len - 1, xr = rg.x0 + rg.gw * (end + 1) / K_STEPS, cw = rg.gw / K_STEPS;
            rd.start = s0; rd.grab = st - s0;
            rd.mode = st == end && x >= xr - (cw / 3 > 4 ? cw / 3 : 4) ? 2 : 1;   /* (its right end, a third of its last cell: sizing) */
        } else {
            rd.slot = k_roll_add(a, t, p, st, n, a->rlen[t], a->rvel[t]);
            if (rd.slot < 0) { rd.mode = 0; return 1; }   /* (the track is full: nothing) */
            rd.start = st; rd.grab = 0; rd.mode = 3;
        }
        k_roll_select(a, t, rd.slot);
        roll_hear(a, a->roll[t][rd.slot].note);
        return 1;
    }
    if (!rd.mode) return 0;
    if (phase == 1) {
        if (rd.mode == 4) {
            const int lo = rd.lo0 + (y - rd.y0) / (rg.rh > 0 ? rg.rh : 1);
            roll_lo = lo < 0 ? 0 : lo > 128 - rg.rows ? 128 - rg.rows : lo;
            roll_manual = 1; roll_trk = t;
            return 1;
        }
        if (rd.slot < 0 || rd.slot >= K_ROLL_NOTES || !a->roll[t][rd.slot].len) { rd.mode = 0; return 1; }
        roll_cell(x, y, &st, &n, 1);
        {   const KNote *k = &a->roll[t][rd.slot];
            const int s0 = k->at & 15, len = k->len, note = k->note;
            if (rd.mode == 1) {
                const int ns = st - rd.grab < 0 ? 0 : st - rd.grab;
                if (ns != s0 || n != note) { k_roll_set(a, t, rd.slot, ns, n, len); rd.moved = 1; roll_hear(a, n); }
            } else {
                const int nl = st - s0 + 1 < 1 ? 1 : st - s0 + 1;
                if (nl != len) { k_roll_set(a, t, rd.slot, s0, note, nl); rd.moved = 1; }
            }
        }
        k_roll_select(a, t, rd.slot);
        return 1;
    }
    if (rd.mode == 1 && !rd.moved) k_roll_remove(a, t, rd.slot);   /* a tap on a note: gone */
    roll_hear(a, -1);
    rd.mode = 0;
    return 1;
}

/* a wave: one of four sources (TUNE: how many cycles, COLOR: how much of its character) */
static float wave(int kind, float ph, int color)
{
    float c = (float)color / 100.f, t = ph - floorf(ph), tau = 6.2831853f;
    switch (kind) {
    case 0: return (sinf(tau * t) + c * .5f * sinf(3.f * tau * t)) / (1.f + .5f * c);
    case 1: {   /* noise: smooth value noise from a hash */
        float u = ph * 22.f, f = u - floorf(u);
        unsigned i0 = (unsigned)(int)floorf(u), h0 = (i0 * 2654435761u) >> 8, h1 = ((i0 + 1u) * 2654435761u) >> 8;
        float a0 = (float)(h0 & 1023u) / 511.5f - 1.f, a1 = (float)(h1 & 1023u) / 511.5f - 1.f;
        return lerpf(a0, a1, f * f * (3.f - 2.f * f)) * (.4f + .6f * c);
    }
    case 2: return sinf(tau * t + c * 4.f * sinf(2.f * tau * t));
    default: return (2.f * t - 1.f) * (1.f - c) + (1.f - 4.f * fabsf(t - .5f)) * c;
    }
}
/* ANALOG's oscillator: wave w (SAW SQR TRI SIN P12 P25 P37; 10 SYNC, 11 SUB) at phase ph; sync is OSC 2's restart ratio */
static float analog_osc(int w, float ph, float ratio)
{
    float t = ph - floorf(ph);
    switch (w) {
    case 0: return 2.f * t - 1.f;
    case 1: return t < .5f ? 1.f : -1.f;
    case 2: return 1.f - 4.f * fabsf(t - .5f);
    case 3: return sinf(6.2831853f * t);
    case 4: case 5: case 6: return t < .125f * (float)(w - 3) ? 1.f : -1.f;   /* the pulses: 12.5, 25, 37.5 % */
    case 10: { float u = t * ratio; return 2.f * (u - floorf(u)) - 1.f; }   /* a saw that restarts with the first */
    default: { float u = t * .5f; return .6f * (t < .5f ? 1.f : -1.f) + .4f * ((u - floorf(u)) < .5f ? 1.f : -1.f); }   /* a square and its octave below */
    }
}
/* SYNTH, the vanilla view: built from the engine's data alone (its name, its rows' titles, its parameters' labels, formats and
 * ranges), so any engine or plugin has one; the engine's code draws nothing (an engine may be given a view of its own here, by
 * its id: SYNTH_VIEWS; none yet). Flat, after Logic for iPad: a section's title at the left over a hairline; a control is its
 * label, its value (in the accent) and a flat knob (a ring, the value an arc), or a switch for on / off. The engine's block on
 * top: ENGINE (KNOB 1 on that row) and the engine's name large; a row titled "" goes with it. The row the four knobs hold is
 * bright, the others faint; the control in hand lit. */
static void flat_knob(int cx, int cy, int r, int pct, int bip, uint32_t arc, uint32_t ring)
{
    g_knob(&cv, cx, cy, r, pct, bip, arc, ring, arc);
}
static void synth_control(KApp *a, KPage pg, int i, KRect r, int lit, int hot, int compact)
{
    char val[16], vu[24], lab[16];
    const KEngine *en = k_engine_at(a->sound[a->track]);
    const char *unit, *name = ui_item_name(a, pg, i);
    const KParamDesc *d = &en->edit[pg == K_PAGE_EDIT ? en->page2 + i : i];
    const uint32_t faint = k_mix(th.bg, th.text, 22);
    int lh = g_text_h(GF_S), v = k_param_get(a, pg, i), y = r.y, rad, room;
    if (!name[0]) return;
    snprintf(lab, sizeof lab, "%s", card_label(name, vu, sizeof vu));
    ui_item_value(a, pg, i, val, sizeof val, &unit);
    snprintf(vu, sizeof vu, "%s%s", val, d->fmt == KF_ENUM ? "" : unit);
    if (compact) { /* 320x180 VECTOR: keep a complete knob in each short row */
        g_text_box(&cv, r.x + 2, y, r.w / 2 - 2, lh + 1, GF_S, lab,
                   hot ? th.text : lit ? th.mid : faint, 0);
        g_text_box(&cv, r.x + r.w / 2, y, r.w - r.w / 2, lh + 1, GF_S, vu,
                   hot ? th.accent : lit ? k_mix(th.text, th.accent, 70) : faint, 0);
        y += lh + 3;
    } else {
        g_text_box(&cv, r.x, y, r.w, lh + 1, GF_S, lab, hot ? th.text : lit ? th.mid : faint, 0);
        y += lh;
        g_text_box(&cv, r.x, y, r.w, lh + 1, GF_S, vu, hot ? th.accent : lit ? k_mix(th.text, th.accent, 70) : faint, 0);
        y += lh + 2;
    }
    room = r.y + r.h - y;
    if (d->fmt == KF_ONOFF) {   /* a switch: a pill, its knob right and lit when on */
        int sw = 22, sh = 11, sx = r.x + (r.w - sw) / 2, sy = y + (room - sh) / 2;
        g_rrect(&cv, sx, sy, sw, sh, sh / 2, v ? (lit ? th.accent : faint) : k_mix(th.bg, th.text, 14));
        g_rrect(&cv, v ? sx + sw - sh + 1 : sx + 1, sy + 1, sh - 2, sh - 2, (sh - 2) / 2, lit ? th.text : faint);
        return;
    }
    rad = (room < r.w - 8 ? room : r.w - 8) / 2 - 1;
    if (rad > 16) rad = 16;
    if (rad < 5) return;   /* no room for a knob: the value says it */
    {
        int pct, bip = d->min < 0 && d->max > 0;
        if (d->fmt == KF_ENUM) { int nn = 0; while (d->names && d->names[nn]) nn++; pct = nn > 1 ? (k_param_clamp(d, v) - d->min) * 100 / (nn - 1) : 0; }
        else pct = d->max > d->min ? (v - d->min) * 100 / (d->max - d->min) : 0;
        flat_knob(r.x + r.w / 2, y + rad + 1, rad, pct, bip, hot ? th.accent : lit ? th.accent : faint, lit ? k_mix(th.bg, th.text, 26) : k_mix(th.bg, th.text, 12));
    }
}
/* VECTOR's display is host-owned. Besides X/Y, show the *assigned*
 * four wavetable names: position without corner identity was too ambiguous.
 * This is a visualisation only; the knobs, focus and engine logic are unchanged. */
static void vector_xy_pad(const KApp *a, KRect r)
{
    const KEngine *en = k_engine_at(a->sound[a->track]);
    const int *p = a->params[a->track][K_PAGE_SOUND] + 4;
    int side = r.h - 9, x, y, ix, iy, span, dx, dy, vx, vy, legend;
    static const char *const tags[4] = {"A", "B", "C", "D"};
    if (side > 78) side = 78;
    if (side > r.w / 2 - 12) side = r.w / 2 - 12;
    if (side < 25) return;
    x = r.x + r.w - side - 18;
    y = r.y + (r.h - side) / 2;
    legend = x - r.x - 7;
    vx = p[0] < 0 ? 0 : p[0] > 127 ? 127 : p[0];
    vy = p[1] < 0 ? 0 : p[1] > 127 ? 127 : p[1];
    ix = x + 5; iy = y + 5; span = side - 10;
    dx = ix + vx * (span - 1) / 127;
    dy = iy + vy * (span - 1) / 127;
    g_text(&cv, r.x + 5, r.y + 2, GF_S, a->page == K_PAGE_EDIT ? "CORNER WAVES" : "VECTOR WT", th.mid);
    for (int k = 0; k < 4; k++) {
        int wt = p[6 + k];
        char b[26];
        const KParamDesc *desc = &en->edit[6 + k];
        const char *name = desc->names && wt >= desc->min && wt <= desc->max ? desc->names[wt - desc->min] : "?";
        int cw = (legend - 10) / 2, tx = r.x + 5 + (k & 1) * (cw + 5);
        int ty = r.y + (r.h < 58 ? 17 : (r.h - 30) / 2) + (k / 2) * 15;
        snprintf(b, sizeof b, "%s %s", tags[k], name);
        g_text_box(&cv, tx, ty, cw, 13, GF_S, b, th.text, -1);
    }
    g_rrect_frame(&cv, x, y, side, side, 2, th.line, k_mix(th.bg, th.text, 6));
    g_line(&cv, ix, iy + span / 2, ix + span - 1, iy + span / 2, 1, th.line);
    g_line(&cv, ix + span / 2, iy, ix + span / 2, iy + span - 1, 1, th.line);
    g_fill(&cv, dx - 3, dy - 3, 7, 7, k_mix(th.bg, th.accent, 40));
    g_fill(&cv, dx - 1, dy - 1, 3, 3, th.accent);
    g_text(&cv, x - 9, y - 1, GF_S, "A", th.mid);
    g_text(&cv, x + side + 1, y - 1, GF_S, "B", th.mid);
    g_text(&cv, x - 9, y + side - 11, GF_S, "C", th.mid);
    g_text(&cv, x + side + 1, y + side - 11, GF_S, "D", th.mid);
}
/* the preset's line over a synth page: its icon and name, then the page's tabs (1 2 ..: the turns its page key gives, the one in
 * hand lit) where the page has more than one */
static void preset_line(const KApp *a, int x, int y, int xr)
{
    const int lh = g_text_h(GF_M);
    int at, n = k_page_tabs(a, &at), k, tx;
    tx = x + preset_icon(a, a->track, x, y + lh / 2, 16, th.text);
    g_text(&cv, tx, y, GF_M, trk_preset(a, a->track), th.text);
    tx = xr - n * 17 + 2;   /* the tabs at the right end */
    for (k = 0; k < n && k < 8; k++) {
        char b[4];
        const int on = k == at, bx = tx + k * 17;
        snprintf(b, sizeof b, "%d", k + 1);
        if (on) g_colored(&cv, bx, y + lh / 2 - 7, 15, 14, 3, th.text);
        else g_panel(&cv, bx, y + lh / 2 - 7, 15, 14, 3, k_mix(th.bg, th.text, 14), 0);
        g_text_box(&cv, bx, y + lh / 2 - 7, 15, 14, GF_S, b, on ? th.ink : th.mid, 0);
    }
}
static void pic_synth_vanilla(KApp *a)
{
    const int t = a->track, k = a->sound[t], row = a->win / 4, lh = g_text_h(GF_S), mx = k_track_missing(a, t), edit = a->page == K_PAGE_EDIT;
    const KEngine *en = k_engine_at(k);
    const int vector = !mx && en->uid == K_UID('K', 'V', 'E', 'C');
    const int nitems = edit ? (mx ? 0 : en->nparams - en->page2) : (mx ? 0 : en->page2), nrows = (nitems + 3) / 4;   /* (the engine: ALGORITHM, named over them) */
    int r, c, y, rh;
    KRect p = pic;
    g_fill(&cv, p.x, p.y, p.w, p.h, th.bg);
    preset_line(a, p.x + 6, p.y, p.x + p.w - 6);   /* the preset over SOUND and EDIT (as the panels), the page's tabs beside it */
    if (!edit) {   /* the engine at the right of it: its node (a D-pad's, a touch's) */
        char eb[24];
        const int ew = (snprintf(eb, sizeof eb, "<  %s  >", mx ? "NO PLUGIN" : en->name), g_text_w(GF_S, eb));
        g_text(&cv, p.x + p.w - 6 - ew, p.y + 3, GF_S, eb, mx ? th.rec : th.accent);
        k_set_bounds(a, K_NODE_SOUND, 0, (KRect){p.x + p.w - 8 - ew, p.y, ew + 4, g_text_h(GF_M)});
    }
    y = p.y + g_text_h(GF_M) + 4;
    if (vector) {
        /* SOUND needs room for two live knob rows. EDIT has one row:
         * spend its otherwise empty area on a larger corner assignment map. */
        const int banner = edit ? (p.h >= 165 ? 95 : 66) : (p.h >= 165 ? 70 : 48);
        KRect vr = {p.x + 5, y, p.w - 10, banner};
        vector_xy_pad(a, vr);
        y += banner;
    }
    rh = (p.y + p.h - y) / (nrows ? nrows : 1);
    for (r = 0; r < nrows; r++) {
        int on = r == row;
        if (vector && on && rh >= 23)
            g_rrect_frame(&cv, p.x + 2, y + 1, p.w - 4, rh - 2, 3,
                          k_mix(th.bg, th.accent, 75), k_mix(th.bg, th.accent, 5));
        else if (r) g_fill(&cv, p.x + 2, y, p.w - 4, 1, k_mix(th.bg, th.text, 12));
        for (c = 0; c < 4; c++) {
            int i = r * 4 + c, x0 = p.x + p.w * c / 4, x1 = p.x + p.w * (c + 1) / 4, hot = on && (hot_param(a, i) || touched_recent(a, i));
            KRect cr = {x0, y + 2, x1 - x0, rh - 2};
            if (i >= nitems) break;
            k_set_bounds(a, K_NODE_PARAM, i, cr);
            synth_control(a, edit ? K_PAGE_EDIT : K_PAGE_SOUND, i, cr,
                                 on || vector, hot, vector && cv.h <= 200);
            /* Instrument pages keep both knob rows legible; the compact
             * handheld control saves one text line so no ring is clipped. */
        }
        y += rh;
    }
}
/* ANALOG's own view (Kreisel's, KANL), on the 240 x 240 screen: as drawn in Kreisel.sketch, "SOUND - Analog". The preset over a
 * panel in its wooden frame; in it the engine's bar (K1: "< ANALOG >"), then PITCH and the two oscillators' waves (K2 .. K4, the
 * waves in little screens), then DETUNE, the two levels and NOISE (K1 .. K4 of the second row) ("SOUND - Analog (3 rows)"). The row the knobs hold is bright,
 * the others faint; the third row SYNC. ANALOG's filter is on EDIT (VCF, VCA). */
/* an engine's skin: the colours of its panel (the UI's, by the engine's id; never the engine's code). ENV, LFO and EDIT take the
 * skin of the track's engine. ANALOG black and white with amber screens and wooden cheeks, after the classic monophonic panel;
 * TRIO (its sound chip style) a white case, red-capped knobs, a grey screen and a pastel rainbow; PHASE (phase distortion) the
 * blue-grey panel with yellow screens; ORGAN all wood (wood 2: the grain over the whole panel); another engine the blue-grey with
 * amber screens. */
typedef struct {
    uint32_t panel, out, face, edge, ring, arc, mark, ink, bar, lcd, lcd_edge, line;
    uint8_t wood, rainbow;
} KSkin;
static KSkin sk;
static void sk_skin(const KApp *a)
{
    static const KSkin ANALOG = {0x141414, 0x000000, 0x1E1E1E, 0x4A4A4A, 0x5C5C5C, 0xE6E6E6, 0xF5F5F7, 0xF5F5F7, 0x0C0C0C, 0x000000, 0x4A4A4A, 0xFF9100, 1, 0};
    static const KSkin TRIO = {0xECEAE4, 0xBDBDB8, 0xA3A6AB, 0x7E8186, 0xCFCFCA, 0xE04848, 0xE04848, 0x2A2A2A, 0x5F6367, 0xC9CFD1, 0x9AA0A3, 0x2F3437, 0, 1};
    static const KSkin PHASE = {0x252A35, 0x0E1116, 0x3A3D45, 0x55585F, 0x787A80, 0x4588ED, 0xF5F5F7, 0xF5F5F7, 0x22262F, 0x000000, 0x55585F, 0xF2D94A, 0, 0};
    static const KSkin LOFI = {0x000000, 0xFCFCFC, 0x2A2A2A, 0x6A6A6A, 0x6A6A6A, 0xF83800, 0xFCFCFC, 0xFCFCFC, 0x000000, 0x000000, 0xFCFCFC, 0xFCFCFC, 0, 0};
    static const KSkin ORGAN = {0x6A4127, 0x24150B, 0x3B2416, 0x8A6040, 0x9C7452, 0xF2E3C2, 0xF2E3C2, 0xF2E3C2, 0x2E1B0F, 0x1A0F08, 0x8A6040, 0xFFB347, 2, 0};
    static const KSkin FM2 = {0x252A35, 0x0E1116, 0x3A3D45, 0x55585F, 0x787A80, 0x69CCB5, 0xF5F5F7, 0xF5F5F7, 0x22262F, 0x000000, 0x55585F, 0x6BE1C1, 0, 0};
    static const KSkin ENSEMBLE = {0xD4CCB8, 0x6A5C49, 0xE1D9C9, 0x9C8F75, 0xB5A98F, 0x566544, 0x304136, 0x304136, 0xA39B83, 0xD8DCBD, 0x9C8F75, 0x566544, 0, 0};
    static const KSkin DRUM = {0x141414, 0x000000, 0x1E1E1E, 0x4A4A4A, 0x5C5C5C, 0xE6E6E6, 0xF5F5F7, 0xF5F5F7, 0x0C0C0C, 0x000000, 0x4A4A4A, 0xFF9100, 0, 0};   /* ANALOG's, no wood */
    static const KSkin OTHER = {0x252A35, 0x0E1116, 0x3A3D45, 0x55585F, 0x787A80, 0x4588ED, 0xF5F5F7, 0xF5F5F7, 0x22262F, 0x000000, 0x55585F, 0xFF9100, 0, 0};
    uint32_t uid = k_track_missing(a, a->track) ? 0u : k_engine_uid(a->sound[a->track]);   /* (a missing plugin: the plain skin) */
    sk = uid == K_UID('K', 'A', 'N', 'L') ? ANALOG : uid == K_UID('K', 'T', 'R', 'I') ? TRIO : uid == K_UID('K', 'P', 'H', 'S') ? PHASE : uid == K_UID('K', 'L', 'O', 'F') ? LOFI : uid == K_UID('K', 'O', 'G', 'N') ? ORGAN : uid == K_UID('K', 'E', 'N', 'S') ? ENSEMBLE : uid == K_UID('K', 'F', 'M', '2') ? FM2 : uid == K_UID('D', 'R', 'U', 'M') ? DRUM : OTHER;
}
#define SK_FACE sk.face
#define SK_EDGE sk.edge
#define SK_RING sk.ring
#define SK_PANEL sk.panel
#define SK_OUT sk.out
#define SK_WOOD 0x5C3B24
#define SK_WOOD_HI 0x7A5235
#define SK_LCD_WAVE sk.line
#define SK_ARC sk.arc
#define SK_INK sk.ink
static int sk_kr = 10;   /* a knob's radius: 10 on 240, smaller where two pages share a screen */
static int sk_gap = 1;   /* from the knob's foot to its value */
uint32_t ui_knob_stat[3];   /* knobs drawn, on flat ground, copied (a platform's diagnostics) */
static void sk_knob(int cx, int cy, int pct, int bip, int lit, int hot)
{
    const int r = sk_kr, x0 = cx - r, y0 = cy - r, w = 2 * r + 1, h = 2 * r + 3;   /* (odd: centred on cx + .5, as its ring and mark; even, it sat
                                                                                   * half a pixel up and left of its gauge) */
    const uint32_t edge = lit ? SK_EDGE : k_mix(SK_PANEL, SK_EDGE, 50), face = lit ? SK_FACE : k_mix(SK_PANEL, SK_FACE, 50);
    /* its disc and shadow: on a flat ground they are always the same pixels, so a few are kept and copied (a knob's costliest part
     * on the FM-1); on wood or anything else under it they are drawn */
    static struct { uint32_t edge, face, bg; int r; uint32_t px[23 * 25]; } kc[4];
    static int knext;
    uint32_t bg = 0;
    int flat = x0 >= 0 && y0 >= 0 && x0 + w <= cv.w && y0 + h <= cv.h && w * h <= 23 * 25, k, j, i;
    if (flat) {
        bg = cv.px[y0 * cv.w + x0];
        for (j = 0; j < h && flat; j++) for (i = 0; i < w; i++) if (cv.px[(y0 + j) * cv.w + x0 + i] != bg) { flat = 0; break; }
    }
#ifdef G_RECORD
    flat = 0;   /* (the shapes are wanted: tools/ui_sketch, nothing copied) */
#endif
    ui_knob_stat[0]++; ui_knob_stat[1] += flat;
    for (k = 0; flat && k < 4; k++)
        if (kc[k].r == r && kc[k].edge == edge && kc[k].face == face && kc[k].bg == bg) {
            for (j = 0; j < h; j++) memcpy(&cv.px[(y0 + j) * cv.w + x0], &kc[k].px[j * w], (size_t)w * 4u);
            ui_knob_stat[2]++;
            break;
        }
    if (!flat || k == 4) {
        g_rrect_a_under(&cv, x0, y0 + 2, w, w, r, 0x000000, 85, x0, y0, w, w, r);   /* its shadow (under the knob, not blended where it hides it) */
        g_rrect_frame(&cv, x0, y0, w, w, r, edge, face);
        if (flat) {   /* kept for the next on this ground */
            k = knext; knext = (knext + 1) & 3;
            kc[k].r = r; kc[k].edge = edge; kc[k].face = face; kc[k].bg = bg;
            for (j = 0; j < h; j++) memcpy(&kc[k].px[j * w], &cv.px[(y0 + j) * cv.w + x0], (size_t)w * 4u);
        }
    }
    if (ui_mark) ui_mark(25);
    g_knob(&cv, cx, cy, r + 2, pct, bip, hot ? SK_ARC : lit ? SK_ARC : k_mix(SK_PANEL, SK_ARC, 35),
           lit ? SK_RING : k_mix(SK_PANEL, SK_RING, 40), lit ? sk.mark : k_mix(SK_PANEL, sk.mark, 40));
}
static int sk_pct(const KParamDesc *d, int v)
{
    if (d->fmt == KF_ENUM) { int nn = 0; while (d->names && d->names[nn]) nn++; return nn > 1 ? (k_param_clamp(d, v) - d->min) * 100 / (nn - 1) : 0; }
    return d->max > d->min ? (v - d->min) * 100 / (d->max - d->min) : 0;
}
/* the descriptor of item i of a synth page (SOUND, EDIT: the engine's; the host's pages have none: 0 .. 100) */
static const KParamDesc *sk_desc(const KApp *a, KPage pg, int i)
{
    const KEngine *en = k_engine_at(a->sound[a->track]);
    int k = pg == K_PAGE_SOUND ? i : pg == K_PAGE_EDIT ? en->page2 + i : -1;
    if (pg == K_PAGE_LFO) return k_page_desc(K_PAGE_LFO) + (i >= 0 && i <= 8 ? i : 0);   /* (8: a drum track's LANE) */
    return k >= 0 && k < en->nparams ? &en->edit[k] : 0;
}
/* a control of the panel: its label, a knob, its value under it. Its kind follows its descriptor: a switch for on / off, places
 * marked round the knob for a few names, a knob from the middle for a value either way (a destination, a semitone) */
static int sk_base = -1;   /* the Switch's SOUND: a control of ENV / LFO drawn on it is the SOUND item sk_base + i (k_synth_all_sub) */
static int sk_cw = 56;   /* a control's width (its label, its value, where it is hit): 56 on 240, narrower where two pages share a screen */
/* the FM-1's row in hand (SELECT picks it, the four knobs turn it): its labels in colour, the rest as they are (not on the Switch,
 * where every control is a target) */
static int sk_in_row(const KApp *a, int ti) { const int r0 = (a->win / 4) * 4; return !(a->lay & K_LAY_SYNTH_ALL) && ti >= r0 && ti < r0 + 4; }
/* the row in hand's colour: the track's own (its colour on HOME and the mixer), with ink dark or light on it as it is light or dark */
static uint32_t sk_row_ink(void) { return track_hue(hue_app ? hue_app->track : 0); }
static uint32_t sk_row_text(void)   /* the ink on it: of black and white the one of more contrast (WCAG) on each colour of the palette */
{
    static const uint8_t WHITE[K_PALETTE] = {0, 0, 0, 0, 0, 1, 0, 0};   /* (only Blue takes white: 4.5 : 1; the rest dark, 4.6 .. 14 : 1) */
    const int k = hue_app ? hue_app->tcolor[hue_app->track % K_TRACKS] % K_PALETTE : 0;
    return WHITE[k] ? 0xFFFFFF : 0x101010;
}
/* the pill under a label of the row in hand: at px, py, pw wide (its label tw wide, in a box of bw) */
static void sk_pill(int px, int py, int pw, int tw, int bw, const char *label)
{
    REC("pill", I_(px, py, pw, 13, tw, bw), I_(sk_row_ink()), label);
    g_rrect(&cv, px, py, pw, 13, 4, sk_row_ink());
}
/* a control's label: the row in hand's on a pill of the track's colour (a row told apart on any skin, a grey one too) */
static void sk_label(const KApp *a, int ti, int x, int y, int w, const char *label, uint32_t ink)
{
    if (sk_in_row(a, ti) && label && label[0]) {
        const int lw = g_text_w(GF_S, label);
        int tw = lw + 8;
        if (tw > w - 4) tw = w - 4 > lw + 4 ? w - 4 : lw + 4;   /* (close controls, their boxes overlapping: 2 px a side) */
        sk_pill(x + (w - tw) / 2, y + 1, tw, lw, w, label);
        g_text_box(&cv, x, y, w, 15, GF_S, label, sk_row_text(), 0);
    } else g_text_box(&cv, x, y, w, 15, GF_S, label, ink, 0);
}
static void sk_control(KApp *a, KPage pg, int i, int cx, int ly, int ky, const char *label, int lit)
{
    lit = lit && !mod_unused(a, pg, i);   /* a destination its engine does not read: dim */
    const KParamDesc *d = sk_desc(a, pg, i);
    const char *unit;
    char val[16], vu[24];
    const int ti = sk_base >= 0 ? sk_base + i : i;   /* (the item the focus and the touch know it by) */
    int hot = lit && (hot_param(a, ti) || touched_recent(a, ti)), v = k_param_get(a, pg, i), pct, bip, places = 0, q;
    uint32_t ink = hot ? SK_ARC : lit ? SK_INK : k_mix(SK_PANEL, SK_INK, 40);
    ui_item_value(a, pg, i, val, sizeof val, &unit);
    snprintf(vu, sizeof vu, "%s%s", val, d && d->fmt == KF_ENUM ? "" : unit);
    if (d && d->fmt == KF_ENUM && strlen(vu) > 2 && !strchr(vu, '&') && !strchr(vu, '%')) { int k2; for (k2 = 1; vu[k2]; k2++) if (vu[k2] >= 'A' && vu[k2] <= 'Z') vu[k2] = (char)(vu[k2] + 32); }   /* "Tri", "Notch"; LP stays */
    if (d && d->fmt == KF_ONOFF) {   /* a switch: a pill, its knob right and lit when on */
        int on = v != 0;
        sk_label(a, ti, cx - sk_cw / 2, ly, sk_cw, label, ink);
        g_rrect(&cv, cx - 12, ky - 6, 24, 12, 6, on ? (lit ? SK_ARC : k_mix(SK_PANEL, SK_ARC, 40)) : k_mix(SK_PANEL, 0x000000, 45));
        g_rrect(&cv, on ? cx + 1 : cx - 11, ky - 5, 10, 10, 5, lit ? SK_INK : k_mix(SK_PANEL, SK_INK, 40));
        g_text_box(&cv, cx - sk_cw / 2, ky + sk_kr + sk_gap, sk_cw, 15, GF_S, on ? "On" : "Off", ink, 0);
        k_set_bounds(a, K_NODE_PARAM, ti, (KRect){cx - sk_cw / 2, ly, sk_cw, ky + sk_kr + 16 - ly});
        return;
    }
    if (d) { pct = sk_pct(d, v); bip = (d->min < 0 && d->max > 0) || d->fmt == KF_LINK_FENV; if (d->fmt == KF_ENUM) { while (d->names && d->names[places]) places++; if (places > 6) places = 0; } }
    else { pct = v < 0 ? 0 : v > 100 ? 100 : v; { int ii = i; KPage pp = k_item_page(a, pg, &ii); bip = (pp == K_PAGE_ENV1 && ii >= 4) || (pp == K_PAGE_ENV2 && ii == 3) || (pp == K_PAGE_ENV2 && ii == 4); } }
    if (ui_mark) ui_mark(20);
    sk_label(a, ti, cx - sk_cw / 2, ly, sk_cw, label, ink);
    if (ui_mark) ui_mark(21);
    sk_knob(cx, ky, pct, bip, lit, hot);
    if (ui_mark) ui_mark(22);
    for (q = 0; q < places; q++) {   /* a rotary switch's places */
        float ang = (135.f + 270.f * (float)q / (float)(places - 1)) * 3.14159265f / 180.f;
        g_fill(&cv, cx + (int)lrintf(cosf(ang) * (float)(sk_kr + 6)), ky + (int)lrintf(sinf(ang) * (float)(sk_kr + 6)), 2, 2, lit ? SK_RING : k_mix(SK_PANEL, SK_RING, 40));
    }
    if (ui_mark) ui_mark(23);
    g_text_box(&cv, cx - sk_cw / 2, ky + sk_kr + sk_gap, sk_cw, 15, GF_S, vu, ink, 0);
        if (ui_mark) ui_mark(24);
    k_set_bounds(a, K_NODE_PARAM, ti, (KRect){cx - sk_cw / 2, ly, sk_cw, ky + sk_kr + 16 - ly});
}
static float sk_wave_at(int kind, int w, float t, float dcw);
/* a wave on a little screen: its label at the left over it, its name at the right; kind 0 ANALOG, 1 TRIO, 2 PHASE (dcw 0..1) */
static void sk_wave_w(KApp *a, int i, int x, int ly, int y, int w, const char *label, int lit, int kind, float dcw)
{
    const char *unit;
    char val[16];
    float xy[2 * 49];
    int q, hot = lit && (hot_param(a, i) || touched_recent(a, i)), v = k_param_get(a, K_PAGE_SOUND, i), h = 34;
    uint32_t ink = hot ? SK_ARC : lit ? SK_INK : k_mix(SK_PANEL, SK_INK, 40);
    ui_item_value(a, K_PAGE_SOUND, i, val, sizeof val, &unit);
    if (val[0] && val[1] != '&') { int k2; for (k2 = 1; val[k2]; k2++) if (val[k2] >= 'A' && val[k2] <= 'Z') val[k2] = (char)(val[k2] + 32); }   /* "Saw" (S&T stays) */
    g_text(&cv, x + 1, ly, GF_S, label, ink);
    g_text(&cv, x + w - 1 - g_text_w(GF_S, val), ly, GF_S, val, ink);
    g_rrect(&cv, x, y, w, h, 3, hot ? SK_ARC : sk.lcd_edge);   /* the little screen */
    g_rrect(&cv, x + 1, y + 1, w - 2, h - 2, 2, sk.lcd);
    for (q = 0; q <= 48; q++) {   /* one and a half of its wave */
        float tt = (float)q / 48.f, yy = sk_wave_at(kind, v, tt * 1.5f, dcw);
        yy = yy > 1.f ? 1.f : yy < -1.f ? -1.f : yy;
        xy[2 * q] = (float)(x + 7) + tt * (float)(w - 14);
        xy[2 * q + 1] = (float)(y + h / 2) - yy * (float)(h / 2 - 7);
    }
    g_curve(&cv, xy, 49, 1.2f, lit ? SK_LCD_WAVE : k_mix(sk.lcd, SK_LCD_WAVE, 45));
    k_set_bounds(a, K_NODE_PARAM, i, (KRect){x, ly, w, y + h - ly});
}
/* a wave's sample for a little screen, t in cycles: ANALOG's (analog_osc), TRIO's six, PHASE's eight bent by a DCW (0..1) */
static float sk_wave_at(int kind, int w, float t, float dcw)
{
    float ph = t - floorf(t);
    if (kind == 1) {   /* TRIO: TRI SAW PLS NOI S&T P&S */
        switch (w) {
        case 0: return ph < .5f ? 4.f * ph - 1.f : 3.f - 4.f * ph;
        case 1: return 2.f * ph - 1.f;
        case 2: return ph < .5f ? .9f : -.9f;
        case 3: { float hsh = sinf(floorf(t * 16.f) * 12.9898f) * 43758.5453f; return (hsh - floorf(hsh)) * 1.8f - .9f; }
        case 4: { int a = (int)(ph * 65535.f), tri = (int)((ph < .5f ? ph : 1.f - ph) * 2.f * 65535.f); return (float)(a & tri) / 32768.f - 1.f; }
        default: return ph >= .5f ? 2.f * ph - 1.f : -1.f;
        }
    }
    if (kind == 2) {   /* PHASE: a cosine through the bent phase */
        float d = .5f - dcw * .484f, q;
        #define PDW(x) ((x) < d ? (x) * .5f / d : .5f + ((x) - d) * .5f / (1.f - d))
        switch (w) {
        case 1: { float h = ph < .5f ? ph * 2.f : ph * 2.f - 1.f; q = PDW(h) * .5f + (ph < .5f ? 0.f : .5f); } break;
        case 2: q = PDW(ph); if (q > .5f) q = .5f; break;
        case 3: { float h = ph * 2.f - floorf(ph * 2.f); q = PDW(h); } break;
        case 4: q = ph < .5f ? PDW(ph) : PDW(ph) * .5f; break;
        case 5: case 6: case 7: {
            float win = w == 5 ? 1.f - ph : w == 6 ? (ph < .5f ? ph * 2.f : 2.f - ph * 2.f) : (ph < .25f ? ph * 4.f : ph > .75f ? (1.f - ph) * 4.f : 1.f);
            return (-cosf(6.2831853f * ph * (1.f + dcw * 7.f)) + 1.f) * win - 1.f;
        }
        default: q = PDW(ph); break;
        }
        #undef PDW
        return -cosf(6.2831853f * q);
    }
    return analog_osc(w, t, 1.f);
}
static void sk_wave(KApp *a, int i, int x, int ly, int y, const char *label, int lit)   /* (ANALOG's: 75 wide) */
{
    sk_wave_w(a, i, x, ly, y, 75, label, lit, 0, 0.f);
}
/* the frame every synth page shares on 240 x 240: the preset over a panel in its wooden frame */
static KRect sk_frame(const KApp *a)
{
    sk_skin(a);
    const int wx = whole.x, wy = whole.y;
    KRect pn = {wx, wy + 23, whole.w, whole.h - 23};
    g_fill_around(&cv, pic.x, pic.y, pic.w, pic.h, pn.x, pn.y + 8, pn.w, pn.h - 16, th.bg);   /* (not under the panel: it covers itself) */
    preset_line(a, wx + 6, wy, wx + whole.w - 6);
    g_rrect_frame(&cv, pn.x, pn.y, pn.w, pn.h, 8, SK_OUT, SK_PANEL);
    if (sk.wood == 2) {   /* all wood: a grain of streaks along the panel, lighter and darker by a hash of the line */
        int yy;
        for (yy = pn.y + 2; yy < pn.y + pn.h - 2; yy++) {
            uint32_t h = (uint32_t)yy * 2654435761u;
            h ^= h >> 13;
            if ((h & 3u) == 0u) g_hline_a(&cv, pn.x + 2, yy, pn.w - 4, (h & 16u) ? 0x9A6A44 : 0x3A2212, 40 + (int)((h >> 5) & 31u));
        }
    } else if (sk.wood) {   /* wooden cheeks */
        g_rrect(&cv, pn.x + 1, pn.y + 1, 5, pn.h - 2, 3, SK_WOOD); g_fill(&cv, pn.x + 2, pn.y + 2, 1, pn.h - 4, SK_WOOD_HI);
        g_rrect(&cv, pn.x + pn.w - 6, pn.y + 1, 5, pn.h - 2, 3, SK_WOOD); g_fill(&cv, pn.x + pn.w - 5, pn.y + 2, 1, pn.h - 4, SK_WOOD_HI);
    }
    return pn;
}
/* the little screen over the knobs of EDIT, ENV and LFO (where SOUND has its engine and its first row): black, the line in amber */
static KRect sk_screen(const char *tag, const char *right, int lit)
{
    KRect r = {whole.x + 11, whole.y + 27, whole.w - 23, 72};
    const uint32_t amber = lit ? SK_LCD_WAVE : k_mix(sk.lcd, SK_LCD_WAVE, 55);
    g_rrect_frame(&cv, r.x, r.y, r.w, r.h, 3, sk.lcd_edge, sk.lcd);
    if (tag) g_text(&cv, r.x + 6, r.y + 3, GF_S, tag, amber);
    if (right) g_text(&cv, r.x + r.w - 6 - g_text_w(GF_S, right), r.y + 3, GF_S, right, amber);
    return r;
}
static void sk_line(const float *xy, int n, int lit) { g_curve(&cv, xy, n, 1.2f, lit ? SK_LCD_WAVE : k_mix(sk.lcd, SK_LCD_WAVE, 55)); }
static void sk_corner(float x, float y, int lit) { g_fill(&cv, (int)lrintf(x) - 2, (int)lrintf(y) - 2, 4, 4, lit ? SK_LCD_WAVE : k_mix(sk.lcd, SK_LCD_WAVE, 55)); }
/* a page's two rows of knobs, at the heights of SOUND's second and third */
static void sk_rows(KApp *a, KPage pg, const char *const *L, int n)
{
    const int wx = whole.x, wy = whole.y;
    int i;
    for (i = 0; i < n; i++)
        if (L[i] && L[i][0]) sk_control(a, pg, i, wx + 33 + 56 * (i & 3), wy + (i < 4 ? 101 : 153), wy + (i < 4 ? 128 : 180), L[i], 1);   /* (all at full: the rows not in hand are veiled after, sk_row_frame) */
}
/* the engine's bar along the top of SOUND (K1): "< NAME >"; the skin's bar colour, and TRIO's pastel rainbow running off it */
static void sk_engine_bar(KApp *a, int row)
{
    const int bx = whole.x + 11, by = whole.y + 27, bw = whole.w - 23, bh = 20, on = 1, hot = 0;   /* (the engine: ALGORITHM; no knob of the rows) */
    const uint32_t light = 0xF5F5F7;   /* (every skin's bar is dark) */
    const uint32_t ink = hot ? SK_ARC : on ? light : k_mix(sk.bar, light, 45);
    const char *nm = k_engine_at(a->sound[a->track])->name;
    int tw = g_text_w(GF_S, nm), cx = bx + bw / 2, q;
    g_rrect_frame(&cv, bx, by, bw, bh, 3, hot ? SK_ARC : k_mix(sk.bar, 0x979797, 30), sk.bar);
    g_hline_a(&cv, bx + 2, by + 1, bw - 4, 0xFFFFFF, 18);
    g_text(&cv, cx - tw / 2, by + (bh - g_text_h(GF_S)) / 2, GF_S, nm, ink);
    for (q = 0; q < 10; q++) {   /* the arrows: a solid triangle each side, 6 wide and 10 tall, 12 from the name */
        int span = 6 - (q < 5 ? 5 - q : q - 4), lx = cx - tw / 2 - 12, rx = cx + tw / 2 + 12;
        if (span < 1) span = 1;
        g_fill(&cv, lx - span, by + 5 + q, span, 1, ink);
        g_fill(&cv, rx, by + 5 + q, span, 1, ink);
    }
    k_set_bounds(a, K_NODE_SOUND, 0, (KRect){bx, by, bw, bh});
    (void)row;
}
/* a switch standing up, for on / off (ANALOG's SYNC): its label over it, the thumb up when on, the state under it */
static void sk_switch_v(KApp *a, KPage pg, int i, int cx, int ly, const char *label)
{
    const int on = k_param_get(a, pg, i) != 0, hot = hot_param(a, i) || touched_recent(a, i), ty = ly + 16, th = 20;   /* (all of it over the next row's labels) */
    const uint32_t ink = hot ? SK_ARC : SK_INK;
    sk_label(a, i, cx - sk_cw / 2, ly, sk_cw, label, ink);
    g_rrect(&cv, cx - 6, ty, 12, th, 6, on ? SK_ARC : k_mix(SK_PANEL, 0x000000, 45));
    g_rrect_a(&cv, cx - 5, (on ? ty + 1 : ty + th - 11) + 1, 10, 10, 5, 0x000000, 90);
    g_rrect(&cv, cx - 5, on ? ty + 1 : ty + th - 11, 10, 10, 5, SK_INK);
    g_text_box(&cv, cx - sk_cw / 2, ty + th + 2, sk_cw, 15, GF_S, on ? "On" : "Off", ink, 0);
    k_set_bounds(a, K_NODE_PARAM, i, (KRect){cx - sk_cw / 2, ly, sk_cw, ty + th + 16 - ly});
}
/* ANALOG's SOUND (240 x 240): the engine's bar, then its three rows as the knobs take them: PITCH GLIDE DETUNE and SYNC standing up |
 * the two oscillators, each its wave on a little screen and its level | SUB, its octave, NOISE and its colour */
static int synth_view_kanalog(KApp *a)
{
    const int row = a->win / 4, wx = whole.x, wy = whole.y;
    static const char *const L1[3] = {"Pitch", "Glide", "Detune"}, *const L3[4] = {"Sub", "Sub Oct", "Noise", "Color"};
    int c;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;   /* (another screen: the vanilla view) */
    sk_frame(a);
    sk_engine_bar(a, row);
    for (c = 0; c < 3; c++) sk_control(a, K_PAGE_SOUND, c, wx + 33 + 56 * c, wy + 49, wy + 76, L1[c], 1);
    sk_switch_v(a, K_PAGE_SOUND, 3, wx + 33 + 168, wy + 49, "Sync");
    sk_wave_w(a, 4, wx + 9, wy + 101, wy + 117, 48, "W1", 1, 0, 0.f);   /* (a wave in a knob's column: 48 wide) */
    sk_control(a, K_PAGE_SOUND, 5, wx + 33 + 56, wy + 101, wy + 128, "Level 1", 1);
    sk_wave_w(a, 6, wx + 9 + 112, wy + 101, wy + 117, 48, "W2", 1, 0, 0.f);
    sk_control(a, K_PAGE_SOUND, 7, wx + 33 + 168, wy + 101, wy + 128, "Level 2", 1);
    for (c = 0; c < 4; c++) sk_control(a, K_PAGE_SOUND, 8 + c, wx + 33 + 56 * c, wy + 153, wy + 180, L3[c], 1);
    return 1;
}
/* LOFI's own view: a game console's screen. Black, the pixel font (8 x 8: Press Start 2P's, pixfont8.c), the same places as the
 * other engines' panels: the engine's bar, then three rows at the knobs' heights, a colour a row (PULSE red, MOTION yellow, NOISE
 * cyan); a parameter its name, its value and a gauge of eight blocks. The row the knobs hold bright, the others dim; the one in
 * hand pointed at. Beside the first row (K1's column, under the bar) a little scope of the chip's wave. EDIT: the scope large,
 * then OUTPUT (SRATE STEP LEVEL VEL). */
#define NES_WHITE 0xFCFCFC
static uint32_t lofi_dim(uint32_t c, int lit) { return lit ? c : k_mix(0x000000, c, 40); }
static void lofi_frame(KApp *a)
{
    const int wx = whole.x, wy = whole.y, row = a->win / 4;
    sk_skin(a);
    g_fill_around(&cv, pic.x, pic.y, pic.w, pic.h, wx, wy + 31, whole.w, whole.h - 39, th.bg);
    preset_line(a, wx + 6, wy, wx + whole.w - 6);
    g_rrect_frame(&cv, wx, wy + 23, whole.w, whole.h - 23, 8, 0x3A3A3A, 0x000000);
    if (a->page == K_PAGE_SOUND) {   /* the engine's bar: the place and size of every engine's (sk_engine_bar) */
        const int bx = wx + 11, by = wy + 27, bw = whole.w - 23, bh = 20, hot = 0;
        const char *nm = k_engine_at(a->sound[a->track])->name;
        const uint32_t ink = hot ? 0xF8D878 : lofi_dim(NES_WHITE, 1);
        int tw = g_pix8_w(nm, 1), cx = bx + bw / 2;
        g_rrect_frame(&cv, bx, by, bw, bh, 3, lofi_dim(NES_WHITE, 1), 0x000000);
        g_pix8(&cv, cx - tw / 2, by + 6, nm, ink, 1);
        g_pix8(&cv, cx - tw / 2 - 20, by + 6, "<", ink, 1);
        g_pix8(&cv, cx + tw / 2 + 12, by + 6, ">", ink, 1);
        k_set_bounds(a, K_NODE_SOUND, 0, (KRect){bx, by, bw, bh});
    }
}
static void lofi_item(KApp *a, KPage pg, int i, int cx, int y, const char *label, uint32_t col, int lit)
{
    const KParamDesc *d = sk_desc(a, pg, i);
    const char *unit;
    char val[16], vu[24];
    int hot = lit && (hot_param(a, i) || touched_recent(a, i)), v = k_param_get(a, pg, i), pct, n, q;
    const uint32_t lc = lofi_dim(col, lit), vc = hot ? 0xF8D878 : lofi_dim(NES_WHITE, lit);
    ui_item_value(a, pg, i, val, sizeof val, &unit);
    snprintf(vu, sizeof vu, "%s%s", val, d && (d->fmt == KF_ENUM || d->fmt == KF_ONOFF) ? "" : unit);
    if (d && d->fmt == KF_ONOFF) snprintf(vu, sizeof vu, "%s", v ? "ON" : "OFF");
    pct = d ? sk_pct(d, v) : v;
    n = (pct * 8 + 50) / 100;
    if (sk_in_row(a, i)) {   /* the row in hand: the label on a pill of the track's colour */
        const int lw = g_pix8_w(label, 1);
        sk_pill(cx - lw / 2 - 4, y, lw + 8, lw, 56, label);
        g_pix8(&cv, cx - lw / 2, y + 2, label, sk_row_text(), 1);
    } else g_pix8(&cv, cx - g_pix8_w(label, 1) / 2, y + 2, label, lc, 1);
    if (hot) g_pix8(&cv, cx - g_pix8_w(vu, 1) / 2 - 10, y + 16, ">", vc, 1);   /* the cursor */
    g_pix8(&cv, cx - g_pix8_w(vu, 1) / 2, y + 16, vu, vc, 1);
    for (q = 0; q < 8; q++) g_fill(&cv, cx - 23 + q * 6, y + 31, 4, 5, q < n ? lc : 0x262626);
    k_set_bounds(a, K_NODE_PARAM, i, (KRect){cx - 28, y, 56, 40});
}
/* the chip's wave (two cycles) in blocks of two pixels: its steps and its bits */
static void lofi_scope(const int *P, int x0, int y0, int w, int h, uint32_t col)
{
    static const uint32_t DUTY[4] = {0x20000000u, 0x40000000u, 0x80000000u, 0xC0000000u};
    const int bits = 16 - P[2] * 2 - (P[2] >= 7 ? 1 : 0);
    int q, prev = -1;
    for (q = 0; q < w; q += 2) {
        uint32_t ph = (uint32_t)((uint64_t)q * 2u * 0xFFFFFFFFu / (uint32_t)w);
        int32_t s, y;
        switch (P[0]) {
        case 1: { int32_t st = (int32_t)(ph >> 27); s = (st < 16 ? st : 31 - st) * 2184 - 16380; } break;
        case 2: s = (int32_t)(ph >> 28) * 2184 - 16380; break;
        case 3: s = 0; break;   /* OFF: a flat line */
        default: s = ph < DUTY[P[1] & 3] ? 14000 : -14000; break;
        }
        if (bits < 16) s = (s >> (16 - bits)) << (16 - bits);
        y = (y0 + h / 2 - s * (h / 2 - 2) / 16384) & ~1;
        if (prev >= 0 && prev != y) g_fill(&cv, x0 + q, prev < y ? prev : y, 2, (prev < y ? y - prev : prev - y) + 2, col);
        g_fill(&cv, x0 + q, y, 2, 2, col);
        prev = y;
    }
}
static int lofi_view_sel(KApp *a)
{
    static const char *const L[12] = {"WAVE", "DUTY", "CRSH", "SRATE", "SWP", "VIB", "ARP", "RATE", "NOISE", "LEVEL", "COLOR", "TONE"};   /* (a row a knob row) */
    static const uint32_t C[3] = {0xF83800, 0xF8B800, 0x3CBCFC};
    const int row = a->win / 4, wx = whole.x, wy = whole.y;
    int rr, c;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    lofi_frame(a);
    for (rr = 0; rr < 3; rr++) {
        const int y = wy + 50 + rr * 52;
        if (rr) for (c = wx + 12; c < wx + whole.w - 12; c += 4) g_fill(&cv, c, y - 3, 2, 1, 0x2A2A2A);   /* a dotted rule between rows */
        for (c = 0; c < 4; c++) {
            int i = rr * 4 + c;
            lofi_item(a, K_PAGE_SOUND, i, wx + 33 + 56 * c, y, L[i], C[rr], 1);
        }
    }
    return 1;
}
static int lofi_view_edit(KApp *a)
{
    static const char *const L[3] = {"STEP", "LEVEL", "VEL"};
    const int wx = whole.x, wy = whole.y, row = a->win / 4;
    int c;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    lofi_frame(a);
    g_rrect(&cv, wx + 11, wy + 27, whole.w - 23, 72, 3, 0x6A6A6A);   /* the screen of every EDIT (sk_screen) */
    g_rrect(&cv, wx + 12, wy + 28, whole.w - 25, 70, 2, 0x000000);
    g_pix8(&cv, wx + 17, wy + 32, "SCOPE", lofi_dim(NES_WHITE, 1), 1);
    lofi_scope(a->params[a->track][K_PAGE_SOUND] + 4, wx + 18, wy + 46, whole.w - 36, 44, 0xF83800);
    for (c = 0; c < 3; c++) lofi_item(a, K_PAGE_EDIT, c, wx + 33 + 56 * c, wy + 104, L[c], NES_WHITE, 1);
    return 1;
}
/* EDIT (VCF, VCA): the filter's response on the screen (its type at the left, the cutoff and resonance at the right), then CUT
 * RES DRV KTR, then TYPE ENV | LEVEL VEL */
/* EDIT (VCF, VCA): the filter's response on the screen (its type at the left, the cutoff and resonance at the right), then the
 * engine's EDIT rows (ANALOG: CUT RES DRV KTR | TYPE ENV LEVEL VEL; TRIO: MODE CUT RES KTR | DRV ENV LEVEL VEL). kt, kc, kr: the
 * engine's indexes of the type, the cutoff and the resonance; a NOTCH type draws its notch */
static int edit_view_filter(KApp *a, const char *const *L, int kt, int kc, int kr, int div)
{
    const KEngine *en = k_engine_at(a->sound[a->track]);
    const int *P = a->params[a->track][K_PAGE_SOUND] + 4, row = a->win / 4;
    char c1[16], c2[16], rd[32];
    const char *u1, *u2;
    float xy[2 * 61];
    KRect r;
    int q, ft;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    sk_frame(a);
    ui_item_value(a, K_PAGE_EDIT, kc - en->page2, c1, sizeof c1, &u1);
    ui_item_value(a, K_PAGE_EDIT, kr - en->page2, c2, sizeof c2, &u2);
    snprintf(rd, sizeof rd, "%s%s  %s%s", c1, u1, c2, u2);
    ft = k_param_clamp(&en->edit[kt], P[kt]);
    r = sk_screen(en->edit[kt].names[ft], rd, 1);
    {   /* its response, 40 Hz .. 16 kHz on a log axis */
        float fc = 30.f * powf(16000.f / 30.f, (float)P[kc] / 127.f), qq = .5f + (float)P[kr] / 127.f * 8.f;
        for (q = 0; q <= 60; q++) {
            float t = (float)q / 60.f, x = 40.f * powf(400.f, t) / fc, den = sqrtf((1.f - x * x) * (1.f - x * x) + x * x / (qq * qq));
            float m = (ft == 0 ? 1.f : ft == 1 ? x / qq : ft == 2 ? x * x : fabsf(1.f - x * x)) / den;
            m = m > 2.2f ? 2.2f : m;
            xy[2 * q] = (float)(r.x + 8) + t * (float)(r.w - 16);
            xy[2 * q + 1] = (float)(r.y + r.h - 8) - m / 2.2f * (float)(r.h - 26);
        }
        sk_line(xy, 61, 1);
    }
    sk_rows(a, K_PAGE_EDIT, L, 8);
    g_fill(&cv, whole.x + div, whole.y + 155, 1, 52, SK_OUT);   /* VCF | VCA */
    return 1;
}
static int edit_view_kanalog(KApp *a)
{
    static const char *const L[8] = {"Cutoff", "Reso", "Drive", "KeyTrk", "Type", "Env", "Level", "Vel"};
    return edit_view_filter(a, L, 16, 12, 13, 117);   /* (TYPE, CUT, RES: the engine's 16, 12, 13) */
}
static int edit_view_ktrio(KApp *a)
{
    static const char *const L[8] = {"Mode", "Cutoff", "Reso", "KeyTrk", "Drive", "Env", "Level", "Vel"};
    return edit_view_filter(a, L, 11, 12, 13, 117);
}
/* ORGAN's SOUND (Kreisel.sketch's console, after the tonewheel organs): all wood; the engine's bar, then the nine drawbars,
 * pulled down as the real ones (0 in, 8 out), their caps brown (the sub bars), white (the octaves) and black (the fifths and the
 * third). The first row: ENGINE (the bar), PERC and ROTR (sliding switches) and VIB; then the bars, four a row
 * (16' 5 1/3' 8' 4' | 2 2/3' 2' 1 3/5' 1 1/3' | 1'): the row in hand bright, the others dim. */
static const char *const KO_FOOT[9] = {"16", "5\x01", "8", "4", "2\x02", "2", "1\x03", "1\x01", "1"};   /* (\1 1/3 \2 2/3 \3 3/5: drawn small) */
static void ko_tiny(int x, int y, char ch, uint32_t ink)   /* a 3 x 5 digit: 1 2 3 5 */
{
    static const uint16_t G[4] = {0x2C97, 0x73E7, 0x73CF, 0x79CF};   /* rows of 3 bits, top first: 1 2 3 5 */
    const int g = ch == '1' ? 0 : ch == '2' ? 1 : ch == '3' ? 2 : 3;
    int r, c;
    for (r = 0; r < 5; r++)
        for (c = 0; c < 3; c++)
            if ((G[g] >> (14 - r * 3 - c)) & 1u) g_fill(&cv, x + c, y + r, 1, 1, ink);
}
static void ko_foot(int cx, int y, const char *f, uint32_t ink)   /* a footage: "16", "5" and 1/3 small beside it */
{
    static const char NUM[4] = {0, '1', '2', '3'}, DEN[4] = {0, '3', '3', '5'};
    const int fr = (unsigned char)f[1] < 4u ? f[1] : 0;
    char b[3] = {f[0], fr ? 0 : f[1], 0};
    const int w = g_pix5_w(b, 1) + (fr ? 5 : 0), x = cx - w / 2;
    g_pix5(&cv, x, y + 2, b, ink, 1);
    if (fr) {   /* its numerator over a bar over its denominator */
        ko_tiny(x + w - 3, y - 1, NUM[fr], ink);
        g_fill(&cv, x + w - 4, y + 5, 5, 1, ink);
        ko_tiny(x + w - 3, y + 7, DEN[fr], ink);
    }
}
#define KO_WELL 0x1C1714   /* the drawbars' well */
static int ko_step = 7;   /* a drawbar's step, px (the Switch's: longer, switch_view_korgan) */
static void ko_drawbar(KApp *a, int i, int cx, int y0, int lit)   /* (dark shafts, short) */
{
    static const uint32_t CAP[9] = {0x6B3A1E, 0x6B3A1E, 0xF0EBE0, 0xF0EBE0, 0x1C1C1C, 0xF0EBE0, 0x1C1C1C, 0x1C1C1C, 0xF0EBE0};
    const int v = k_param_get(a, K_PAGE_SOUND, i), k = i - 3, step = ko_step, hot = lit && (hot_param(a, i) || touched_recent(a, i));
    const int len = (v < 0 ? 0 : v > 8 ? 8 : v) * step, cap = CAP[k] == 0xF0EBE0 ? 0x1C1C1C : 0xF0EBE0;
    const uint32_t dim = KO_WELL, ink = hot ? 0xFFB347 : sk_in_row(a, i) ? sk_row_ink() : lit ? 0xF2E3C2 : k_mix(dim, 0xF2E3C2, 45);   /* (the row in hand: its footages in colour) */
    int q;
    char d[2] = {(char)('0' + (v < 0 ? 0 : v > 8 ? 8 : v)), 0};
    g_rrect(&cv, cx - 9, y0, 18, 5, 2, 0x050403);   /* the slot in the panel */
    if (len > 0) {   /* the shaft pulled out, as wide as the cap: dark, outlined, a tick a step */
        const uint32_t edge = lit ? 0xD8CBB0 : k_mix(dim, 0xD8CBB0, 50);
        g_fill(&cv, cx - 8, y0 + 3, 16, len, 0x0C0A08);
        g_fill(&cv, cx - 8, y0 + 3, 1, len, edge);
        g_fill(&cv, cx + 7, y0 + 3, 1, len, edge);
        for (q = 1; q <= v; q++) g_fill(&cv, cx - 4, y0 + 3 + q * step - 2, 8, 1, edge);
    }
    {   /* the cap: stepped, a narrow top over a full body, its value on it */
        const int cy = y0 + 3 + len;
        const uint32_t c = lit ? CAP[k] : k_mix(dim, CAP[k], 55);
        g_rrect_a(&cv, cx - 8, cy + 3, 16, 13, 3, 0x000000, 90);   /* (cap and shaft 16 px) */
        g_fill(&cv, cx - 5, cy, 10, 3, hot ? 0xFFB347 : c);
        g_rrect_frame(&cv, cx - 8, cy + 2, 16, 12, 3, hot ? 0xFFB347 : c, c);
        g_hline_a(&cv, cx - 5, cy + 3, 10, 0xFFFFFF, 45);
        g_pix5(&cv, cx - 2, cy + 4, d, lit ? (uint32_t)cap : k_mix(c, (uint32_t)cap, 60), 1);
    }
    ko_foot(cx, y0 + 3 + 8 * step + 17, KO_FOOT[k], ink);   /* the footage under the bar */
    k_set_bounds(a, K_NODE_PARAM, i, (KRect){cx - 10, y0, 20, 3 + 8 * step + 30});
}
/* a sliding switch across, for a few names (ORGAN's PERC): its label at the left, a track with a place a name and the thumb on
 * the one set, the names under their places (the one set bright) */
/* the label at (lx, ly), the track at (x, ty), w wide: above it (sk_switch_h) or at its left (the 320 x 180 ORGAN) */
static void sk_switch_at(KApp *a, KPage pg, int i, int lx, int ly, int x, int ty, int w, const char *label, const char *const *shown, int lit)
{
    const KParamDesc *d = sk_desc(a, pg, i);
    const int hot = lit && (hot_param(a, i) || touched_recent(a, i)), th = 12;
    int n = 0, v, q;
    while (d && d->names && d->names[n]) n++;
    if (n < 2) return;
    v = k_param_clamp(d, k_param_get(a, pg, i)) - d->min;
    if (sk_in_row(a, i)) { const int tw = g_text_w(GF_S, label); sk_pill(lx - 2, ly + 1, tw + 8, tw, tw + 8, label); g_text(&cv, lx + 2, ly, GF_S, label, sk_row_text()); }
    else g_text(&cv, lx + 2, ly, GF_S, label, hot ? SK_ARC : lit ? SK_INK : k_mix(SK_PANEL, SK_INK, 40));
    g_rrect(&cv, x, ty, w, th, 6, k_mix(SK_PANEL, 0x000000, 45));
    {   /* a 12 px thumb that travels the track: its places sp apart, 2 px in from the ends; the names centred under them */
        const int tw = 12, sp = (w - 4 - tw) / (n - 1), c0 = x + 2 + tw / 2;
        g_rrect_a(&cv, c0 + v * sp - tw / 2, ty + 2, tw, th - 2, 5, 0x000000, 90);
        g_rrect(&cv, c0 + v * sp - tw / 2, ty + 1, tw, th - 2, 5, hot ? SK_ARC : lit ? SK_INK : k_mix(SK_PANEL, SK_INK, 45));
        for (q = 0; q < n; q++) {   /* the names, "Off" "2nd" */
            char nm[12];
            int k2;
            snprintf(nm, sizeof nm, "%s", shown ? shown[q] : d->names[q]);
            for (k2 = 1; !shown && nm[k2]; k2++) if (nm[k2] >= 'A' && nm[k2] <= 'Z') nm[k2] = (char)(nm[k2] + 32);
            g_text_box(&cv, c0 + q * sp - 20, ty + th + 2, 40, 15, GF_S, nm,
                       q == v ? (hot ? SK_ARC : lit ? SK_INK : k_mix(SK_PANEL, SK_INK, 40)) : k_mix(SK_PANEL, SK_INK, lit ? 55 : 30), 0);
        }
    }
    {
        const int bx = lx < x ? lx : x, by = ly < ty ? ly : ty;
        k_set_bounds(a, K_NODE_PARAM, i, (KRect){bx, by, x + w - bx, ty + th + 17 - by});
    }
}
/* a sliding switch across, for a few names (ORGAN's ROTR, PERC): its label above at the left, the track, the names under it */
static void sk_switch_h(KApp *a, KPage pg, int i, int x, int ly, int w, const char *label, const char *const *shown, int lit)   /* shown: the names under the places (0: the descriptor's) */
{
    sk_switch_at(a, pg, i, x, ly, x, ly + 20, w, label, shown, lit);
}
/* ORGAN's VIB / CHO: its name in a box (V1-V3 vibrato, C1-C3 chorus); the label
 * centred over the box (lx < 0) or at (lx, ly), at its left */
static void ko_vibcho_at(KApp *a, int i, int lx, int ly, int x, int ty, int w, int th)
{
    static const char *const N[7] = {"OFF", "V1", "V2", "V3", "C1", "C2", "C3"};
    const int v = k_param_clamp(sk_desc(a, K_PAGE_SOUND, i), k_param_get(a, K_PAGE_SOUND, i)), hot = hot_param(a, i) || touched_recent(a, i);
    const uint32_t lab = hot ? SK_ARC : SK_INK;
    if (lx < 0) sk_label(a, i, x, ly, w, "Vib/Cho", lab);
    else if (sk_in_row(a, i)) { const char *nm = lx > x ? "Vib/Cho" : "Vi/Ch"; sk_pill(lx - 2, ly + 1, g_text_w(GF_S, nm) + 8, g_text_w(GF_S, nm), g_text_w(GF_S, nm) + 8, nm); g_text(&cv, lx + 2, ly, GF_S, nm, sk_row_text()); }
    else g_text(&cv, lx + 2, ly, GF_S, lx > x ? "Vib/Cho" : "Vi/Ch", lab);   /* (at its left, on 320 x 180: short) */
    g_rrect_frame(&cv, x, ty, w, th, 4, k_mix(SK_PANEL, 0x000000, 70), 0x120C08);
    g_text_box(&cv, x, ty, w, th, GF_M, N[v < 0 ? 0 : v > 6 ? 6 : v], hot ? SK_ARC : v ? 0xF2E3C2 : k_mix(0x120C08, 0xF2E3C2, 55), 0);
    {
        const int bx = lx < 0 || lx > x ? x : lx, by = ly < ty ? ly : ty;
        const int bottom = lx < 0 ? ly + 20 + 12 + 17 : ty + th + 2;   /* (over its box: as tall as a switch, whose names are under it) */
        k_set_bounds(a, K_NODE_PARAM, i, (KRect){bx, by, x + w - bx, bottom - by});
    }
}
static void ko_vibcho(KApp *a, int i, int x, int ly, int lit)
{
    (void)lit;
    ko_vibcho_at(a, i, -1, ly, x, ly + 18, 52, 22);
}
/* the wide screen's panel and its bar (wide_panel_view, and the 320 x 180 ORGAN): the engine "< NAME >" (SOUND, K1) or the
 * page, the preset at its right */
static void wide_head(KApp *a, KPage pg, int row, int mx, const KEngine *en, int t)
{
    const int wx = whole.x, wy = whole.y;
    sk_skin(a);
    g_fill_around(&cv, pic.x, pic.y, pic.w, pic.h, wx, wy + 8, whole.w, whole.h - 16, th.bg);
    g_rrect_frame(&cv, wx, wy, whole.w, whole.h, 8, SK_OUT, SK_PANEL);
    if (sk.wood == 1) {   /* the cheeks */
        g_rrect(&cv, wx + 1, wy + 1, 5, whole.h - 2, 3, SK_WOOD);
        g_rrect(&cv, wx + whole.w - 6, wy + 1, 5, whole.h - 2, 3, SK_WOOD);
    }
    {   /* the bar: the engine (SOUND, K1 on its first row) or the page, the preset at its right */
        const int bx = wx + 10, by = wy + 6, bw = whole.w - 20, bh = 20, on = pg == K_PAGE_SOUND || pg == K_PAGE_EDIT;
        const int hot = 0;
        char b[32];
        const uint32_t ink = hot ? SK_ARC : on ? 0xF5F5F7 : k_mix(sk.bar, 0xF5F5F7, 60);
        const int ew = (bw - 4) / 2, px = bx + ew + 4, pw = bw - ew - 4;   /* two boxes, half and half: the engine (or the page) and the preset */
        g_rrect_frame(&cv, bx, by, ew, bh, 3, hot ? SK_ARC : k_mix(sk.bar, 0x979797, 30), sk.bar);
        g_rrect_frame(&cv, px, by, pw, bh, 3, k_mix(sk.bar, 0x979797, 30), sk.bar);
        if (pg == K_PAGE_SOUND) snprintf(b, sizeof b, "<  %s  >", mx ? "NO PLUGIN" : en->name);
        else if (pg == K_PAGE_ENV1) snprintf(b, sizeof b, "ENV  LANE %d", a->cur_lane[t] + 1);
        else snprintf(b, sizeof b, "%s", pg == K_PAGE_LFO ? "LFO" : "EDIT");
        g_text_box(&cv, bx, by, ew, bh, GF_S, b, ink, 0);
        {   const int iw = preset_icon(a, t, px + 6, by + bh / 2, 12, k_mix(sk.bar, 0xF5F5F7, 60));
            g_text_box(&cv, px + 6 + iw, by, pw - 12 - iw, bh, GF_S, trk_preset(a, t), k_mix(sk.bar, 0xF5F5F7, 60), -1); }
        if (pg == K_PAGE_SOUND) k_set_bounds(a, K_NODE_SOUND, 0, (KRect){bx, by, ew, bh});
    }
}
static float lfo_wave(int kind, float t);
static void env1_curve(const int *E, KRect r, int lit);
/* ---- the Switch's engine panels (640 x 360, K_LAY_SYNTH_ALL): each engine drawn for this screen, not the FM-1's rows laid out
 * again; its pictures large (the waves, the filter), its controls in sections as a hardware panel's ---- */
static void sw_section(int x, int y, int w, int h, const char *title)
{
    g_rrect_frame(&cv, x, y, w, h, 6, k_mix(SK_PANEL, SK_OUT, 60), k_mix(SK_PANEL, 0x000000, 10));
    if (title && title[0]) g_text(&cv, x + 8, y + 2, GF_S, title, k_mix(SK_PANEL, SK_INK, 70));
}
static KRect sw_screen(int x, int y, int w, int h, const char *tag, const char *right)   /* a screen of the panel, its words in amber */
{
    g_rrect_frame(&cv, x, y, w, h, 4, sk.lcd_edge, sk.lcd);
    if (tag) g_text(&cv, x + 7, y + 4, GF_S, tag, SK_LCD_WAVE);
    if (right) g_text(&cv, x + w - 7 - g_text_w(GF_S, right), y + 4, GF_S, right, SK_LCD_WAVE);
    return (KRect){x, y, w, h};
}
/* ANALOG on the Switch: the whole voice on one panel, four bands: PITCH | OSC 1 | OSC 2 | SUB NOISE; the filter (its
 * response) and the output; ENV 1 (its curve), where it goes, ENV 2; the LFO (its wave), where it goes (bands of 42 px cells) */
#define SWC 42   /* a cell (fourteen across the 614 px of the panel, with the sections' gaps) */
static int sw_cell_x(int x0, int k) { return x0 + k * SWC + SWC / 2; }
static void sw_knobs(KApp *a, KPage pg, int i0, int n, int x0, int y, const char *const *L)
{
    int c;
    for (c = 0; c < n; c++) sk_control(a, pg, i0 + c, sw_cell_x(x0, c), y + 16, y + 16 + 15 + 2 + sk_kr, L[c], 1);
}
/* the Switch's two lower bands, every engine's that has them: ENV 1 (its curve) | where it goes | ENV 2; the LFO (its wave) |
 * where it goes. The controls are SOUND's items past the engine's (k_synth_all_sub: ENV 1's page paired with ENV 2, then the LFO) */
static void sw_mod_bands(KApp *a, const KEngine *en, int y, int rh)
{
    static const char *const LE[4] = {"Atk", "Dec", "Sus", "Rel"}, *const LD[3] = {"Pitch", "Filter", "Shape"};
    static const char *const L2[4] = {"Delay", "Hold", "Curve", "Amt"}, *const LL[4] = {"Rate", "Wave", "Phase", "Fade"};
    static const char *const LLD[4] = {"Pitch", "Filter", "Shape", "Amp"}, *const LV[1] = {"Level"};
    const int t = a->track, *E1 = a->params[t][K_PAGE_ENV1], *L = a->params[t][K_PAGE_LFO], wx = whole.x;
    int x = wx + 10, q;
    if (k_page_unused(a, K_PAGE_ENV1)) return;
    sk_base = en->nparams;   /* (ENV 1's: SOUND's items past the engine's, k_synth_all_sub) */
    sw_section(x, y, 6 * SWC, rh - 4, "ENV 1");
    env1_curve(E1, sw_screen(x + 6, y + 14, 2 * SWC - 12, rh - 22, 0, 0), 1);
    sw_knobs(a, K_PAGE_ENV1, 0, 4, x + 2 * SWC, y, LE);
    x += 6 * SWC + 6;
    sw_section(x, y, 3 * SWC, rh - 4, "ENV 1 TO"); sw_knobs(a, K_PAGE_ENV1, 4, 3, x, y, LD);
    x += 3 * SWC + 6;
    sk_base = en->nparams + 8;
    sw_section(x, y, 5 * SWC, rh - 4, "ENV 2"); sw_knobs(a, K_PAGE_ENV2, 0, 4, x, y, L2); sw_knobs(a, K_PAGE_ENV2, 4, 1, x + 4 * SWC, y, LV);
    if (k_page_unused(a, K_PAGE_LFO)) { sk_base = -1; return; }
    y += rh; x = wx + 10;
    sk_base = en->nparams + k_page_count(a, K_PAGE_ENV1);
    sw_section(x, y, 6 * SWC, rh - 4, "LFO");
    {   KRect r = sw_screen(x + 6, y + 14, 2 * SWC - 12, rh - 22, 0, 0);
        float xy[2 * 41], cyc = 1.f + (float)L[0] / 127.f * 3.f;
        for (q = 0; q <= 40; q++) {
            const float tt = (float)q / 40.f;
            xy[2 * q] = (float)(r.x + 5) + tt * (float)(r.w - 10);
            xy[2 * q + 1] = (float)(r.y + r.h / 2) - lfo_wave(L[1] < 0 ? 0 : L[1] > 4 ? 4 : L[1], tt * cyc + (float)L[2] / 127.f) * (float)(r.h / 2 - 5);
        }
        g_curve(&cv, xy, 41, 1.2f, SK_LCD_WAVE); }
    sw_knobs(a, K_PAGE_LFO, 0, 4, x + 2 * SWC, y, LL);
    x += 6 * SWC + 6;
    sw_section(x, y, 4 * SWC, rh - 4, "LFO TO"); sw_knobs(a, K_PAGE_LFO, 4, 4, x, y, LLD);
    sk_base = -1;
}
/* a filter's response on a screen of the panel: its type (kt), cutoff (kc), resonance (kr), the engine's items */
static void sw_filter(const KEngine *en, const int *P, int kt, int kc, int kr, int x, int y, int w, int h)
{
    const int ft = k_param_clamp(&en->edit[kt], P[kt]);
    float xy[2 * 61], fc = 30.f * powf(16000.f / 30.f, (float)P[kc] / 127.f), qq = .5f + (float)P[kr] / 127.f * 8.f;
    const KRect r = sw_screen(x, y, w, h, en->edit[kt].names ? en->edit[kt].names[ft] : "", 0);
    int q;
    for (q = 0; q <= 60; q++) {
        float tt = (float)q / 60.f, fx = 40.f * powf(400.f, tt) / fc, den = sqrtf((1.f - fx * fx) * (1.f - fx * fx) + fx * fx / (qq * qq));
        float m = (ft == 0 ? 1.f : ft == 1 ? fx / qq : ft == 2 ? fx * fx : fabsf(1.f - fx * fx)) / den;
        m = m > 2.2f ? 2.2f : m;
        xy[2 * q] = (float)(r.x + 6) + tt * (float)(r.w - 12);
        xy[2 * q + 1] = (float)(r.y + r.h - 4) - m / 2.2f * (float)(r.h - 20);
    }
    g_curve(&cv, xy, 61, 1.2f, SK_LCD_WAVE);
}
/* a wave drawn on a screen of the panel: n points of f(t) over the screen, t 0..1 */
static void sw_wave(KRect r, float (*f)(const KApp *, float), const KApp *a)
{
    float xy[2 * 121];
    int q;
    for (q = 0; q <= 120; q++) {
        const float tt = (float)q / 120.f;
        float y = f(a, tt);
        y = y > 1.f ? 1.f : y < -1.f ? -1.f : y;
        xy[2 * q] = (float)(r.x + 8) + tt * (float)(r.w - 16);
        xy[2 * q + 1] = (float)(r.y + 14 + (r.h - 18) / 2) - y * (float)((r.h - 22) / 2);
    }
    g_curve(&cv, xy, 121, 1.3f, SK_LCD_WAVE);
}
/* the panel's head and its sizes: the bar, then four bands; returns the band height */
static int sw_begin(KApp *a, const KEngine *en)
{
    wide_head(a, K_PAGE_SOUND, 0, 0, en, a->track);
    sk_cw = SWC; sk_kr = 9; sk_gap = 2;
    return (whole.h - 34) / 4;
}
static int sw_end(void) { sk_base = -1; sk_cw = 56; sk_kr = 10; sk_gap = 1; return 1; }
#define SW_X0 (whole.x + 10)
#define SW_Y0 (whole.y + 30)
#define SW_NEXT(x, cells) ((x) + (cells) * SWC + 6)
static int switch_view_kanalog(KApp *a)
{
    const int t = a->track;
    const int *P = a->params[t][K_PAGE_SOUND] + 4;
    const KEngine *en = k_engine_at(a->sound[t]);
    static const char *const LP[3] = {"Pitch", "Glide", "Detune"}, *const LS[4] = {"Sub", "Sub Oct", "Noise", "Color"};
    static const char *const LF[6] = {"Cutoff", "Reso", "Drive", "KeyTrk", "Type", "Env"}, *const LO[2] = {"Level", "Vel"};
    int y, x, rh;
    rh = sw_begin(a, en);
    y = SW_Y0; x = SW_X0;   /* PITCH | OSC 1 | OSC 2 | SUB NOISE */
    sw_section(x, y, 4 * SWC, rh - 4, "PITCH"); sw_knobs(a, K_PAGE_SOUND, 0, 3, x, y, LP); sk_switch_v(a, K_PAGE_SOUND, 3, sw_cell_x(x, 3), y + 14, "Sync");
    x = SW_NEXT(x, 4);
    sw_section(x, y, 3 * SWC, rh - 4, "OSC 1"); sk_wave_w(a, 4, x + 6, y + 16, y + 32, 2 * SWC - 10, "Wave", 1, 0, 0.f); sk_control(a, K_PAGE_SOUND, 5, sw_cell_x(x, 2), y + 16, y + 33 + sk_kr, "Level", 1);
    x = SW_NEXT(x, 3);
    sw_section(x, y, 3 * SWC, rh - 4, "OSC 2"); sk_wave_w(a, 6, x + 6, y + 16, y + 32, 2 * SWC - 10, "Wave", 1, 0, 0.f); sk_control(a, K_PAGE_SOUND, 7, sw_cell_x(x, 2), y + 16, y + 33 + sk_kr, "Level", 1);
    x = SW_NEXT(x, 3);
    sw_section(x, y, 4 * SWC, rh - 4, "SUB  NOISE"); sw_knobs(a, K_PAGE_SOUND, 8, 4, x, y, LS);
    y += rh; x = SW_X0;   /* FILTER (its response) | OUT */
    sw_section(x, y, 10 * SWC, rh - 4, "FILTER");
    sw_filter(en, P, 16, 12, 13, x + 6, y + 14, 4 * SWC - 12, rh - 22);
    sw_knobs(a, K_PAGE_SOUND, 12, 6, x + 4 * SWC, y, LF);
    x = SW_NEXT(x, 10);
    sw_section(x, y, 2 * SWC, rh - 4, "OUT"); sw_knobs(a, K_PAGE_SOUND, 18, 2, x, y, LO);
    sw_mod_bands(a, en, y + rh, rh);
    return sw_end();
}
/* PHASE: its two lines' bent waves mixed on the large screen; PITCH, LINE 1, LINE 2 above; then the rest and its output; its three
 * envelopes (DCO, DCW, DCA) and the LFO below */
static float sw_phase_mix(const KApp *a, float t)
{
    const int *P = a->params[a->track][K_PAGE_SOUND] + 4;
    const float a1 = (float)P[7] / 127.f, a2 = (float)P[11] / 127.f, tot = a1 + a2 + .001f;
    const float r2 = powf(2.f, (float)P[9] / 12.f);
    return (a1 * sk_wave_at(2, P[4], t * 2.f, (float)P[6] / 127.f) + a2 * sk_wave_at(2, P[8], t * 2.f * r2, (float)P[10] / 127.f)) / tot;
}
static int switch_view_kphase(KApp *a)
{
    const int t = a->track, *P = a->params[t][K_PAGE_SOUND] + 4, *E2 = a->params[t][K_PAGE_ENV2], *E1 = a->params[t][K_PAGE_ENV1];
    const KEngine *en = k_engine_at(a->sound[t]);
    static const char *const LP[4] = {"Pitch", "Glide", "Detune", "Line"}, *const L1[3] = {"DCO", "DCW", "DCA"};
    static const char *const LR[5] = {"Sub", "Fold", "Noise", "Drive", "KeyTrk"}, *const LO[2] = {"Level", "Vel"};
    static const char *const LE[4] = {"Atk", "Dec", "Sus", "Rel"}, *const LL[8] = {"Rate", "Wave", "Phase", "Fade", "Pitch", "Filter", "Shape", "Amp"};
    int y, x, rh, k;
    (void)P;
    rh = sw_begin(a, en);
    y = SW_Y0; x = SW_X0;   /* PITCH | LINE 1 | LINE 2 */
    sw_section(x, y, 4 * SWC, rh - 4, "PITCH"); sw_knobs(a, K_PAGE_SOUND, 0, 4, x, y, LP);
    for (k = 0; k < 2; k++) {
        x = SW_NEXT(x, k ? 5 : 4);
        sw_section(x, y, 5 * SWC, rh - 4, k ? "LINE 2" : "LINE 1");
        sk_wave_w(a, 4 + 4 * k, x + 6, y + 16, y + 32, 2 * SWC - 10, "Wave", 1, 2, (float)a->params[t][K_PAGE_SOUND][4 + 6 + 4 * k] / 127.f);
        sw_knobs(a, K_PAGE_SOUND, 5 + 4 * k, 3, x + 2 * SWC, y, L1);
    }
    y += rh; x = SW_X0;   /* the lines together | the rest | OUT */
    sw_section(x, y, 5 * SWC, rh - 4, "");
    sw_wave(sw_screen(x + 6, y + 6, 5 * SWC - 12, rh - 16, "LINE 1 + 2", 0), sw_phase_mix, a);
    x = SW_NEXT(x, 5);
    sw_section(x, y, 5 * SWC, rh - 4, "TONE"); sw_knobs(a, K_PAGE_SOUND, 12, 5, x, y, LR);
    x = SW_NEXT(x, 5);
    sw_section(x, y, 2 * SWC, rh - 4, "OUT"); sw_knobs(a, K_PAGE_SOUND, 17, 2, x, y, LO);
    /* the envelopes: DCO, DCW, DCA (ENV 1's page on PHASE: DCO 0..3, DCW 4..7, DCA 8..11), then the LFO */
    sk_base = en->nparams;
    for (k = 0; k < 3; k++) {
        const int by = y + rh + (k == 2 ? rh : 0), bx = k == 1 ? SW_NEXT(SW_X0, 6) : SW_X0;
        const int *E = k == 0 ? E2 + 4 : k == 1 ? E1 : E2;   /* (where kreisel.c keeps them: DCO in ENV 2's 4..7, DCW ENV 1, DCA ENV 2) */
        sw_section(bx, by, 6 * SWC, rh - 4, k == 0 ? "DCO  PITCH" : k == 1 ? "DCW  WAVE" : "DCA  LEVEL");
        env1_curve(E, sw_screen(bx + 6, by + 14, 2 * SWC - 12, rh - 22, 0, 0), 1);
        sw_knobs(a, K_PAGE_ENV1, 4 * k, 4, bx + 2 * SWC, by, LE);
    }
    sk_base = en->nparams + k_page_count(a, K_PAGE_ENV1);
    x = SW_NEXT(SW_X0, 6); y += 2 * rh;
    sw_section(x, y, 8 * SWC, rh - 4, "LFO"); sw_knobs(a, K_PAGE_LFO, 0, 8, x, y, LL);
    return sw_end();
}
/* TRIO: its three waves on their screens, PITCH and the levels; the filter (its response) and the output */
static int switch_view_ktrio(KApp *a)
{
    const int t = a->track, *P = a->params[t][K_PAGE_SOUND] + 4;
    const KEngine *en = k_engine_at(a->sound[t]);
    static const char *const LP[4] = {"Int 2", "Int 3", "Detune", "Mod"}, *const LV[3] = {"Level 1", "Level 2", "Level 3"};
    static const char *const LF[6] = {"Mode", "Cutoff", "Reso", "KeyTrk", "Drive", "Env"}, *const LO[2] = {"Level", "Vel"}, *const LW[1] = {"PW"};
    int y, x, rh, k;
    rh = sw_begin(a, en);
    y = SW_Y0; x = SW_X0;
    sw_section(x, y, 4 * SWC, rh - 4, "PITCH"); sw_knobs(a, K_PAGE_SOUND, 0, 4, x, y, LP);
    x = SW_NEXT(x, 4);
    sw_section(x, y, 7 * SWC, rh - 4, "WAVES");
    for (k = 0; k < 3; k++) { char l[4] = {'W', (char)('1' + k), 0}; sk_wave_w(a, 4 + k, x + 6 + k * 2 * SWC, y + 16, y + 32, 2 * SWC - 10, l, 1, 1, 0.f); }
    sw_knobs(a, K_PAGE_SOUND, 7, 1, x + 6 * SWC, y, LW);
    x = SW_NEXT(x, 7);
    sw_section(x, y, 3 * SWC, rh - 4, "LEVELS"); sw_knobs(a, K_PAGE_SOUND, 8, 3, x, y, LV);
    y += rh; x = SW_X0;
    sw_section(x, y, 10 * SWC, rh - 4, "FILTER");
    sw_filter(en, P, 11, 12, 13, x + 6, y + 14, 4 * SWC - 12, rh - 22);
    sw_knobs(a, K_PAGE_SOUND, 11, 6, x + 4 * SWC, y, LF);
    x = SW_NEXT(x, 10);
    sw_section(x, y, 2 * SWC, rh - 4, "OUT"); sw_knobs(a, K_PAGE_SOUND, 17, 2, x, y, LO);
    sw_mod_bands(a, en, y + rh, rh);
    return sw_end();
}
/* FM2: OP2 into OP1, what comes out on the large screen; PITCH and INDEX; the output */
static float sw_fm_out(const KApp *a, float t)
{
    static const float R[8] = {.5f, 1.f, 2.f, 3.f, 4.f, 6.f, 8.f, 16.f};
    const int *P = a->params[a->track][K_PAGE_SOUND] + 4;
    const float ratio = R[P[2] < 0 ? 0 : P[2] > 7 ? 7 : P[2]], ix = (float)P[4] / 127.f * 6.f, fb = (float)P[6] / 127.f;
    const float ph = t * 2.f * 6.2831853f, m = sinf(ph * ratio + fb * sinf(ph * ratio));
    return sinf(ph + ix * m);
}
static int switch_view_kfm2(KApp *a)
{
    const int t = a->track;
    const KEngine *en = k_engine_at(a->sound[t]);
    static const char *const LP[4] = {"Pitch", "Tune", "Ratio", "Glide"}, *const LI[4] = {"Index", "Env", "Feed", "KeyTrk"};
    static const char *const LO[4] = {"Mix", "Drive", "Level", "Vel"};
    int y, x, rh;
    rh = sw_begin(a, en);
    y = SW_Y0; x = SW_X0;
    sw_section(x, y, 4 * SWC, rh - 4, "PITCH"); sw_knobs(a, K_PAGE_SOUND, 0, 4, x, y, LP);
    x = SW_NEXT(x, 4);
    sw_section(x, y, 4 * SWC, rh - 4, "OP 2 > OP 1"); sw_knobs(a, K_PAGE_SOUND, 4, 4, x, y, LI);
    x = SW_NEXT(x, 4);
    sw_section(x, y, 6 * SWC - 12, 2 * rh - 4, "");
    sw_wave(sw_screen(x + 6, y + 6, 6 * SWC - 24, 2 * rh - 16, "OUT", 0), sw_fm_out, a);
    y += rh; x = SW_X0;
    sw_section(x, y, 4 * SWC, rh - 4, "OUTPUT"); sw_knobs(a, K_PAGE_SOUND, 8, 4, x, y, LO);
    sw_mod_bands(a, en, y + rh, rh);
    return sw_end();
}
/* LOFI: a console's voice: PULSE, MOTION, NOISE; its wave on a screen; STEP and the output */
static float sw_lofi_wave(const KApp *a, float t)
{
    static const float D[4] = {.125f, .25f, .5f, .75f};
    const int *P = a->params[a->track][K_PAGE_SOUND] + 4, w = P[0] < 0 ? 0 : P[0] > 3 ? 3 : P[0];
    const float ph = t * 3.f - floorf(t * 3.f), bits = (float)(16 - 2 * (P[2] < 0 ? 0 : P[2] > 7 ? 7 : P[2]));
    float y = w == 3 ? 0.f : w == 0 ? (ph < D[P[1] < 0 ? 0 : P[1] > 3 ? 3 : P[1]] ? 1.f : -1.f) : w == 1 ? (ph < .5f ? 4.f * ph - 1.f : 3.f - 4.f * ph) : 2.f * ph - 1.f;
    const float steps = bits < 2.f ? 2.f : powf(2.f, bits < 8.f ? bits : 8.f) / 2.f;
    return floorf(y * steps + .5f) / steps;
}
static int switch_view_klofi(KApp *a)
{
    const int t = a->track;
    const KEngine *en = k_engine_at(a->sound[t]);
    static const char *const LPu[4] = {"Wave", "Duty", "Crush", "Rate"}, *const LM[4] = {"Sweep", "Vib", "Arp", "Speed"};
    static const char *const LN[4] = {"Noise", "Level", "Color", "Tone"}, *const LO[3] = {"Step", "Level", "Vel"};
    int y, x, rh;
    rh = sw_begin(a, en);
    y = SW_Y0; x = SW_X0;
    sw_section(x, y, 4 * SWC, rh - 4, "PULSE"); sw_knobs(a, K_PAGE_SOUND, 0, 4, x, y, LPu);
    x = SW_NEXT(x, 4);
    sw_section(x, y, 4 * SWC, rh - 4, "MOTION"); sw_knobs(a, K_PAGE_SOUND, 4, 4, x, y, LM);
    x = SW_NEXT(x, 4);
    sw_section(x, y, 6 * SWC - 12, rh - 4, "NOISE"); sw_knobs(a, K_PAGE_SOUND, 8, 4, x, y, LN);
    y += rh; x = SW_X0;
    sw_section(x, y, 9 * SWC, rh - 4, "");
    sw_wave(sw_screen(x + 6, y + 6, 9 * SWC - 12, rh - 16, "CHIP", 0), sw_lofi_wave, a);
    x = SW_NEXT(x, 9);
    sw_section(x, y, 5 * SWC - 12, rh - 4, "OUT"); sw_knobs(a, K_PAGE_SOUND, 12, 3, x, y, LO);
    sw_mod_bands(a, en, y + rh, rh);
    return sw_end();
}
/* ENSEMBLE: its five registers as faders over the strings' screen; the ensemble; the tone and the output */
static int switch_view_kensemble(KApp *a)
{
    const int t = a->track;
    const KEngine *en = k_engine_at(a->sound[t]);
    static const char *const LR[6] = {"Bass", "Cello", "Viola", "Violin", "Brass", "Tone"}, *const LE[4] = {"Ens", "Rate", "Depth", "Detune"};
    static const char *const LO[1] = {"Level"}, *const LT[5] = {"HPF", "Drive", "Noise", "Env", "Vel"};
    int y, x, rh;
    rh = sw_begin(a, en);
    y = SW_Y0; x = SW_X0;
    sw_section(x, y, 6 * SWC, rh - 4, "STRINGS"); sw_knobs(a, K_PAGE_SOUND, 0, 6, x, y, LR);
    x = SW_NEXT(x, 6);
    sw_section(x, y, 4 * SWC, rh - 4, "ENSEMBLE"); sw_knobs(a, K_PAGE_SOUND, 6, 4, x, y, LE);
    x = SW_NEXT(x, 4);
    sw_section(x, y, 4 * SWC - 12, rh - 4, "OUT"); sw_knobs(a, K_PAGE_SOUND, 10, 1, x, y, LO);
    y += rh; x = SW_X0;
    sw_section(x, y, 5 * SWC, rh - 4, "TONE"); sw_knobs(a, K_PAGE_SOUND, 11, 5, x, y, LT);
    sw_mod_bands(a, en, y + rh, rh);
    return sw_end();
}
/* ORGAN on the Switch: its nine drawbars, long, in their well; ROTARY, VIB / CHO, PERC stacked beside it, each named over its
 * switch; under them PERC's volume and decay, the click and the drive, the output, in three sections (no ENV, no LFO: an organ) */
static int switch_view_korgan(KApp *a)
{
    static const char *const ROT[3] = {"0", "S", "F"}, *const PRC[3] = {"0", "2", "3"};
    static const char *const LP[2] = {"P Vol", "P Dcy"}, *const LC[2] = {"Click", "Drive"}, *const LO[2] = {"Level", "Vel"};
    static const char *const *const LB[3] = {LP, LC, LO}, *const TB[3] = {"PERC", "CLICK  DRIVE", "OUT"};
    const int t = a->track, rh = (whole.h - 34) / 4, sp = 46, ww = 9 * sp + 20, y0 = SW_Y0, y1 = SW_Y0 + 3 * rh - 4;
    const int wh = y1 - y0, step = (wh - 64) / 8 < 7 ? 7 : (wh - 64) / 8 > 17 ? 17 : (wh - 64) / 8, bar = 3 + 8 * step + 30;
    const KEngine *en = k_engine_at(a->sound[t]);
    int k, rx, rw;
    wide_head(a, K_PAGE_SOUND, 0, 0, en, t);
    g_rrect_frame(&cv, SW_X0, y0, ww, wh, 6, 0x0B0806, KO_WELL);
    g_hline_a(&cv, SW_X0 + 3, y0 + 1, ww - 6, 0x000000, 120);
    ko_step = step;
    for (k = 0; k < 9; k++) ko_drawbar(a, 3 + k, SW_X0 + 10 + sp / 2 + k * sp, y0 + (wh - bar) / 2, 1);
    ko_step = 7;
    rx = SW_X0 + ww + 6; rw = whole.x + whole.w - 10 - rx;
    sk_cw = 56; sk_kr = 10; sk_gap = 2;
    {   const int pitch = 52, top = y0 + (wh - 3 * pitch) / 2 + 18, tw = rw - 24;   /* the three, close together, centred in the column */
        sw_section(rx, y0, rw, wh, "VOICE");
        sk_switch_at(a, K_PAGE_SOUND, 0, rx + 10, top - 14, rx + 12, top, tw, "Rotary", ROT, 1);
        ko_vibcho_at(a, 1, rx + 10, top + pitch - 14, rx + 12, top + pitch - 2, tw, 20);
        sk_switch_at(a, K_PAGE_SOUND, 2, rx + 10, top + 2 * pitch - 14, rx + 12, top + 2 * pitch, tw, "Perc", PRC, 1); }
    sk_cw = SWC + 6; sk_kr = 10; sk_gap = 2;
    {   const int y = SW_Y0 + 3 * rh, sw3 = (whole.w - 20 - 2 * 6) / 3;
        for (k = 0; k < 3; k++) {
            const int sx = SW_X0 + k * (sw3 + 6), c0 = sx + sw3 / 2 - 34;
            sw_section(sx, y, sw3, rh - 4, TB[k]);
            sk_control(a, K_PAGE_SOUND, 12 + 2 * k, c0, y + 16, y + 16 + 17 + sk_kr, LB[k][0], 1);
            sk_control(a, K_PAGE_SOUND, 13 + 2 * k, c0 + 68, y + 16, y + 16 + 17 + sk_kr, LB[k][1], 1);
        } }
    return sw_end();
}
/* DRUM on the Switch: the eight lanes as tabs (each its piece); the lane in hand's piece on a screen, its strike, its envelope;
 * the kit's four; and the pattern, every lane's sixteen steps (the lane in hand lit, the step playing marked). A tap on a tab or
 * on a lane of the pattern takes that lane */
static int switch_view_drum(KApp *a)
{
    static const char *const LS[6] = {"Level", "Pan", "Tune", "Tone", "Decay", "Click"}, *const LA[3] = {"Atk", "P Dep", "P Time"};
    static const char *const LK[4] = {"Tune", "Decay", "Crush", "Human"};
    const int t = a->track, rh = (whole.h - 34) / 4, lw = (whole.w - 20 - (K_LANES - 1) * 4) / K_LANES, tabh = 44;
    const KEngine *en = k_engine_at(a->sound[t]);
    int l, y, x, s;
    sw_begin(a, en);
    y = SW_Y0;
    for (l = 0; l < K_LANES; l++) {   /* the lanes */
        const int lx = SW_X0 + l * (lw + 4), on = l == a->cur_lane[t], pc = a->lane_p[t][l][0];
        const char *pn = en->edit[0].names && pc >= 0 && pc < 35 ? en->edit[0].names[pc] : "";
        g_rrect_frame(&cv, lx, y, lw, tabh, 6, on ? SK_ARC : k_mix(SK_PANEL, SK_OUT, 60), on ? k_mix(SK_PANEL, SK_ARC, 25) : k_mix(SK_PANEL, 0x000000, 10));
        g_text_box(&cv, lx, y + 4, lw, 16, GF_M, en->lanes[l] ? en->lanes[l] : "", on ? SK_INK : k_mix(SK_PANEL, SK_INK, 70), 0);
        g_text_box(&cv, lx, y + 24, lw, 14, GF_S, pn, on ? SK_INK : k_mix(SK_PANEL, SK_INK, 55), 0);
        sw_lane_tabs[l] = (KRect){lx, y, lw, tabh};
    }
    y += tabh + 6; x = SW_X0;   /* the lane in hand: its piece, its strike, its envelope */
    {   char b[24];
        const int pc = a->lane_p[t][a->cur_lane[t]][0];
        sw_section(x, y, 4 * SWC, rh - 4, "PIECE");
        snprintf(b, sizeof b, "%s", en->edit[0].names && pc >= 0 && pc < 35 ? en->edit[0].names[pc] : "");
        sw_screen(x + 6, y + 14, 2 * SWC - 4, rh - 22, 0, 0);
        g_text_box(&cv, x + 6, y + 14, 2 * SWC - 4, rh - 22, GF_M, b, SK_LCD_WAVE, 0);
        sk_control(a, K_PAGE_SOUND, 0, sw_cell_x(x, 3), y + 16, y + 16 + 17 + sk_kr, "Piece", 1);
    }
    x = SW_NEXT(x, 4);
    sw_section(x, y, 6 * SWC, rh - 4, "STRIKE"); sw_knobs(a, K_PAGE_SOUND, 1, 6, x, y, LS);
    x = SW_NEXT(x, 6);
    sw_section(x, y, whole.x + whole.w - 10 - x, rh - 4, "ENV");
    {   const int ew = whole.x + whole.w - 10 - x;
        for (s = 0; s < 3; s++) sk_control(a, K_PAGE_SOUND, 7 + s, x + ew * (2 * s + 1) / 6, y + 16, y + 16 + 15 + 2 + sk_kr, LA[s], 1); }
    y += rh; x = SW_X0;
    {   const int bh = whole.y + whole.h - 6 - y, kw = 4 * SWC, gx = x + kw + 6, gw = whole.x + whole.w - 10 - gx;
        const int ky = y + (bh - 2 * (rh - 8)) / 2;
        sw_section(x, y, kw, bh, "KIT");   /* the kit's four, two by two */
        for (s = 0; s < 4; s++) sk_control(a, K_PAGE_SOUND, 10 + s, x + kw * (2 * (s & 1) + 1) / 4, ky + (s >> 1) * (rh - 8), ky + (s >> 1) * (rh - 8) + 15 + 2 + sk_kr, LK[s], 1);
        sw_section(gx, y, gw, bh, "PATTERN");
        {   const int nx = gx + 34, cw = (gw - 34 - 8) / K_STEPS, rhh = (bh - 22) / K_LANES, gy = y + 16;
            for (l = 0; l < K_LANES; l++) {
                const int on = l == a->cur_lane[t], ry = gy + l * rhh;
                const uint32_t lit = on ? SK_ARC : k_mix(SK_PANEL, SK_ARC, 55), off = k_mix(SK_PANEL, 0x000000, on ? 30 : 20);
                g_text(&cv, gx + 8, ry + (rhh - g_text_h(GF_S)) / 2, GF_S, en->lanes[l] ? en->lanes[l] : "", on ? SK_INK : k_mix(SK_PANEL, SK_INK, 55));
                for (s = 0; s < K_STEPS; s++) {
                    const int hit = (a->lane_on[t][l] >> s) & 1, cx = nx + s * cw;
                    g_rrect(&cv, cx + 1, ry + 1, cw - 3, rhh - 3, 2, hit ? lit : off);
                }
                sw_lane_rows[l] = (KRect){gx, ry, gw, rhh};
            }
            for (s = 1; s < 4; s++) g_fill(&cv, nx + 4 * s * cw - 2, gy, 1, K_LANES * rhh, k_mix(SK_PANEL, SK_INK, 25));   /* the beats */
            if (a->playing) g_fill(&cv, nx + a->step % K_STEPS * cw + 1, gy - 4, cw - 3, 2, SK_INK);   /* the step playing: a mark over its column */
        }
    }
    return sw_end();
}
/* the Switch's synth (a large screen, no knobs: K_LAY_SYNTH_ALL): the engine on one panel, as a hardware synth's: the bar (the
 * engine, the preset), then its rows of four as sections, three across: SOUND's above, EDIT's below; each control the knob,
 * switch or selector its descriptor says, and each a target for the pad and the finger */
static int switch_synth_view(KApp *a)
{
    const int t = a->track, wx = whole.x, wy = whole.y, mx = k_track_missing(a, t);
    const KEngine *en = k_engine_at(a->sound[t]);
    int r, c, rows, band;
    if (!(a->lay & K_LAY_SYNTH_ALL) || a->page != K_PAGE_SOUND) return 0;
    if (!mx) switch (en->uid) {   /* (the engines drawn for it; the rest, a plugin's: sections) */
    case K_UID('K', 'A', 'N', 'L'): return switch_view_kanalog(a);
    case K_UID('K', 'P', 'H', 'S'): return switch_view_kphase(a);
    case K_UID('K', 'T', 'R', 'I'): return switch_view_ktrio(a);
    case K_UID('K', 'F', 'M', '2'): return switch_view_kfm2(a);
    case K_UID('K', 'L', 'O', 'F'): return switch_view_klofi(a);
    case K_UID('K', 'E', 'N', 'S'): return switch_view_kensemble(a);
    case K_UID('K', 'O', 'G', 'N'): return switch_view_korgan(a);
    case K_UID('D', 'R', 'U', 'M'): return switch_view_drum(a);
    default: break;
    }
    wide_head(a, K_PAGE_SOUND, 0, mx, en, t);
    if (mx) return 1;
    rows = (en->nparams + 3) / 4;
    sk_cw = 46; sk_kr = 14; sk_gap = 3;
    for (band = 0; band < 2; band++) {   /* SOUND's rows, then EDIT's */
        const int r0 = band ? (en->page2 + 3) / 4 : 0, r1 = band ? rows : (en->page2 + 3) / 4, n = r1 - r0;
        const int by = wy + 34 + band * ((whole.h - 40) / 2), bh = (whole.h - 40) / 2 - 6;
        const int gap = 8, sw = n > 0 ? (whole.w - 20 - (n < 3 ? 2 : n - 1) * gap) / (n < 3 ? 3 : n) : 0;
        for (r = r0; r < r1; r++) {
            const int sx = wx + 10 + (r - r0) * (sw + gap);
            const char *title = band == 0 && r < 3 ? en->page_title[r] : "";
            char tb[16];
            g_rrect_frame(&cv, sx, by, sw, bh, 6, k_mix(SK_PANEL, SK_OUT, 60), k_mix(SK_PANEL, 0x000000, 10));
            if (!title || !title[0]) { snprintf(tb, sizeof tb, band ? "EDIT %d" : "%d", r - r0 + 1); title = tb; }
            g_text(&cv, sx + 8, by + 3, GF_S, title, k_mix(SK_PANEL, SK_INK, 70));
            for (c = 0; c < 4; c++) {
                const int i = r * 4 + c;
                if (i >= en->nparams || (band == 0 && i >= en->page2)) break;
                {   const int stack = 15 + 4 + 2 * sk_kr + sk_gap + 15, ly = by + 18 + (bh - 18 - stack) / 2;   /* (label, knob, value: centred) */
                    sk_control(a, K_PAGE_SOUND, i, sx + sw * (2 * c + 1) / 8, ly, ly + 19 + sk_kr, ui_item_name(a, K_PAGE_SOUND, i), 1); }
            }
        }
    }
    sk_cw = 56; sk_kr = 10; sk_gap = 1;
    return 1;
}
/* ORGAN on a 320 x 180 screen: the bars in their well at the left, ROTARY, VIB / CHO, PERC one under another at the right, each
 * label at the left of its control */
static int synth_view_korgan_wide(KApp *a)
{
    static const char *const ROT[3] = {"0", "S", "F"}, *const PRC[3] = {"0", "2", "3"};
    const int row = a->win / 4, wx = whole.x, wy = whole.y, y0 = wy + 30, y1 = whole.y + whole.h - 4, sp = 22;
    const int ww = 8 * sp + 16 + 8, rx = wx + 7 + ww + 6, rw = whole.x + whole.w - 7 - rx;   /* the well's width; the right column */
    int k;
    wide_head(a, K_PAGE_SOUND, row, 0, k_engine_at(a->sound[a->track]), a->track);
    g_rrect_frame(&cv, wx + 7, y0, ww, y1 - y0, 5, 0x0B0806, KO_WELL);
    g_hline_a(&cv, wx + 10, y0 + 1, ww - 6, 0x000000, 120);
    for (k = 0; k < 9; k++) ko_drawbar(a, 3 + k, wx + 7 + 4 + 8 + k * sp, y0 + 3 + (y1 - y0 - 90) / 2, 1);
    {   /* three rows: a switch, the box, a switch; the controls right-aligned to the panel's edge */
        const int tw = 52, t1 = y0 + 8, t2 = y0 + 46, t3 = y0 + 76;   /* (a switch: its track 12, its names under it to +29) */
        sk_switch_at(a, K_PAGE_SOUND, 0, rx, t1 - 2, rx + rw - tw, t1, tw, "Rotary", ROT, 1);
        ko_vibcho_at(a, 1, rx, t2 + 2, rx + rw - tw, t2, tw, 20);
        sk_switch_at(a, K_PAGE_SOUND, 2, rx, t3 - 2, rx + rw - tw, t3, tw, "Perc", PRC, 1);
    }
    return 1;
}
static int synth_view_korgan(KApp *a)
{
    const int row = a->win / 4, wx = whole.x, wy = whole.y;
    int k;
    if (k_track_missing(a, a->track)) return 0;
    if (cv.w == 320 && cv.h == 180) return synth_view_korgan_wide(a);
    if (cv.w != 240 || cv.h != 240) return 0;
    sk_frame(a);
    sk_engine_bar(a, row);
    static const char *const ROT[3] = {"0", "S", "F"}, *const PRC[3] = {"0", "2", "3"};   /* off, slow, fast; off, 2nd, 3rd */
    {   /* K2 ROTR, K3 VIB, K4 PERC, left to right, with the same room at the sides and between them; VIB / CHO's box in the middle */
        const int gap = (whole.w - 52 - 52 - 52) / 4;
        sk_switch_h(a, K_PAGE_SOUND, 0, wx + gap, wy + 49, 52, "Rotary", ROT, 1);
        ko_vibcho(a, 1, wx + (whole.w - 52) / 2, wy + 49, 1);
        sk_switch_h(a, K_PAGE_SOUND, 2, wx + whole.w - gap - 52, wy + 49, 52, "Perc", PRC, 1);
    }
    {   /* the bars sit in a dark well, not on the wood */
        const int y0 = wy + 104, y1 = whole.y + whole.h - 4;
        g_rrect_frame(&cv, wx + 7, y0, whole.w - 14, y1 - y0, 5, 0x0B0806, KO_WELL);
        g_hline_a(&cv, wx + 10, y0 + 1, whole.w - 20, 0x000000, 120);   /* its shadow under the wood's edge */
    }
    for (k = 0; k < 9; k++) {   /* the bars, 24 apart, evenly, the nine centred */
        int i = 3 + k, cx = wx + (whole.w - 8 * 24) / 2 + k * 24;
        ko_drawbar(a, i, cx, wy + 107, 1);
    }
    return 1;
}
/* ORGAN's EDIT: PVOL PDCY CLICK DRV | LEVEL VEL, the two rows in the middle of the panel (no screen: the bars are on SOUND) */
static int edit_view_korgan(KApp *a)
{
    static const char *const L[6] = {"PercVol", "PercDcy", "Click", "Drive", "Level", "Vel"};
    const int wx = whole.x, wy = whole.y;
    int i;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    sk_frame(a);
    for (i = 0; i < 6; i++)
        sk_control(a, K_PAGE_EDIT, i, wx + 33 + 56 * (i & 3), wy + (i < 4 ? 65 : 117), wy + (i < 4 ? 92 : 144), L[i], 1);
    return 1;
}
/* DRUM's SOUND, in ANALOG's black and white (no wood): the lane in hand. The engine's bar; its PIECE on a little screen (the
 * piece large, the lane's number), TUNE, TONE (named by what the piece's TONE moves); then DCAY, LVL, and the eight lanes as pads
 * (the lane in hand outlined, a lane lit on its step while playing) */
static const char *drum_tone_name(const char *piece)   /* what TONE moves (src/drum_kreisel.c: each piece's TK_*) */
{
    static const struct { const char *p, *n; } T[] = {
        {"T8 BD", "Tone"}, {"T9 BD", "Click"}, {"K5 BD", "Click"}, {"T8 SD", "Snappy"}, {"T9 SD", "Snappy"}, {"K7 SD", "Snappy"},
        {"T8 TOM", "Noise"}, {"T9 TOM", "Stick"}, {"K7 TOM", "Sweep"}, {"T8 CNG", "Tone"}, {"T8 CP", "Band"}, {"K7 CP", "Band"},
        {"T8 CH", "Metal"}, {"T8 OH", "Metal"}, {"K5 CH", "Metal"}, {"K5 OH", "Metal"}, {"K7 CH", "Metal"}, {"K7 OH", "Metal"},
        {"K5 CY", "Metal"}, {"K7 CY", "Metal"}};
    unsigned i;
    for (i = 0; i < sizeof T / sizeof T[0]; i++) if (!strcmp(T[i].p, piece)) return T[i].n;
    return 0;   /* (TONE does nothing for it) */
}
static int drum_view_sel(KApp *a)
{
    const int row = a->win / 4, wx = whole.x, wy = whole.y, t = a->track, ln = a->cur_lane[t];
    const KEngine *e = k_engine_at(a->sound[t]);
    const char *piece = e->edit[0].names[k_param_clamp(&e->edit[0], a->lane_p[t][ln][0])], *tn = drum_tone_name(piece);
    int k;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, t)) return 0;
    sk_frame(a);
    sk_engine_bar(a, row);
    {   /* row 1: the lane in hand (orange) over its PIECE in a box; LEVEL, PAN, TUNE */
        const int x = wx + 9, y = wy + 66, w = 48, h = 26, hot = hot_param(a, 0) || touched_recent(a, 0);
        char lane[12];
        snprintf(lane, sizeof lane, "LANE %d", ln + 1);
        g_text_box(&cv, x, wy + 49, w, g_text_h(GF_S), GF_S, lane, SK_ARC, 0);
        g_rrect_frame(&cv, x, y, w, h, 3, hot ? SK_ARC : sk.lcd_edge, sk.lcd);
        g_text_box(&cv, x, y, w, h, GF_S, piece, SK_LCD_WAVE, 0);
        k_set_bounds(a, K_NODE_PARAM, 0, (KRect){x, wy + 49, w, y + h - wy - 49});
    }
    {   /* LVL PAN TUNE | TONE DCAY CLIK ATK | PDEP PTIM, four a row as the knobs take them */
        static const char *const L[9] = {"Level", "Pan", "Tune", 0, "Decay", "Click", "Attack", "P.Depth", "P.Time"};
        int c;
        for (c = 0; c < 9; c++) {
            const int i = 1 + c, col = i & 3, rw = i / 4;
            sk_control(a, K_PAGE_SOUND, i, wx + 33 + 56 * col, wy + 49 + 52 * rw, wy + 76 + 52 * rw,
                       c == 3 ? (tn ? tn : "Tone") : L[c], c != 3 || tn != 0);
        }
    }
    (void)k;
    return 1;
}
/* DRUM's EDIT: the kit. Its eight lanes on the screen (each its piece), then the kit's TUNE DCAY CRSH HUMN */
static int drum_view_edit(KApp *a)
{
    static const char *const L[8] = {"Tune", "Decay", "Crush", "Human", 0, 0, 0, 0};
    const int row = a->win / 4, t = a->track;
    const KEngine *e = k_engine_at(a->sound[t]);
    KRect r;
    int k;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, t)) return 0;
    sk_frame(a);
    r = sk_screen("KIT", 0, 1);
    for (k = 0; k < K_LANES; k++) {   /* two columns of four: the lane, its piece */
        const int x = r.x + 8 + (k / 4) * (r.w / 2), y = r.y + 17 + (k % 4) * 13, mine = k == a->cur_lane[t];
        char b[16];
        snprintf(b, sizeof b, "%d %s", k + 1, e->edit[0].names[k_param_clamp(&e->edit[0], a->lane_p[t][k][0])]);
        g_text(&cv, x, y, GF_S, b, mine ? SK_LCD_WAVE : k_mix(sk.lcd, SK_LCD_WAVE, 55));
    }
    sk_rows(a, K_PAGE_EDIT, L, 4);
    return 1;
}
/* a drum track's ENV: the lane in hand's attack, pitch sweep (depth and time) and click. The screen draws the hit: its level (the
 * attack, then the fall) and its pitch falling to the note over it */
static int drum_env_view(KApp *a)
{
    static const char *const L[8] = {"Attack", "P.Depth", "P.Time", "Click", 0, 0, 0, 0};
    const int t = a->track, ln = a->cur_lane[t], *E = &a->lane_p[t][ln][K_LANE_ENV], lit = 1;
    const KEngine *e = k_engine_at(a->sound[t]);
    char tag[16];
    float xy[2 * 61], pd = (float)E[1] / 50.f, pt = .05f + (float)E[2] / 100.f * .3f, at = (float)E[0] / 100.f * .12f;
    KRect r;
    int q;
    if (cv.w != 240 || cv.h != 240 || !drum_track(a)) return 0;
    sk_frame(a);
    snprintf(tag, sizeof tag, "LANE %d", ln + 1);
    r = sk_screen(tag, e->edit[0].names[k_param_clamp(&e->edit[0], a->lane_p[t][ln][0])], lit);
    for (q = 0; q <= 60; q++) {   /* the level */
        const float tt = (float)q / 60.f, y = (at > 0.f && tt < at ? tt / at : 1.f) * expf(-(tt > at ? tt - at : 0.f) * 4.f);
        xy[2 * q] = (float)(r.x + 8) + tt * (float)(r.w - 16);
        xy[2 * q + 1] = (float)(r.y + r.h - 6) - y * (float)(r.h - 22);
    }
    sk_line(xy, 61, lit);
    for (q = 0; q <= 60; q++) {   /* the pitch, falling to the note (dim) */
        const float tt = (float)q / 60.f, y = .2f + .7f * pd / 2.f * expf(-tt / pt);
        xy[2 * q] = (float)(r.x + 8) + tt * (float)(r.w - 16);
        xy[2 * q + 1] = (float)(r.y + r.h - 6) - y * (float)(r.h - 22);
    }
    g_curve(&cv, xy, 61, 1.f, k_mix(sk.lcd, SK_LCD_WAVE, 45));
    if (E[3]) g_fill(&cv, r.x + 8, r.y + 16, 2, (r.h - 22) * E[3] / 100, SK_LCD_WAVE);   /* the click: a tick at the strike */
    sk_rows(a, K_PAGE_ENV1, L, 4);
    return 1;
}
/* TRIO's SOUND (240 x 240): the engine's bar, then INT2 INT3 DETUNE MOD | each oscillator's wave on a little screen,
 * and PW | each one's level: a column an oscillator in the last two rows */
static int synth_view_ktrio(KApp *a)
{
    static const char *const L1[4] = {"Int 2", "Int 3", "Detune", "Mod"}, *const W[3] = {"W1", "W2", "W3"}, *const L3[3] = {"Level 1", "Level 2", "Level 3"};
    const int row = a->win / 4, wx = whole.x, wy = whole.y;
    int c;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    sk_frame(a);
    sk_engine_bar(a, row);
    for (c = 0; c < 4; c++) sk_control(a, K_PAGE_SOUND, c, wx + 33 + 56 * c, wy + 49, wy + 76, L1[c], 1);
    for (c = 0; c < 3; c++) sk_wave_w(a, 4 + c, wx + 9 + 56 * c, wy + 101, wy + 117, 48, W[c], 1, 1, 0.f);
    sk_control(a, K_PAGE_SOUND, 7, wx + 33 + 168, wy + 101, wy + 128, "PW", 1);
    for (c = 0; c < 3; c++) sk_control(a, K_PAGE_SOUND, 8 + c, wx + 33 + 56 * c, wy + 153, wy + 180, L3[c], 1);
    if (sk.rainbow) {   /* the mark: five bands standing in the empty corner (the last row's fourth place), their tops level (not stepped) */
        static const uint32_t P[5] = {0xE0403C, 0xF08A24, 0xE8C21E, 0x3EA84A, 0x2F7FD0};
        const int bw = 5, rx = wx + 33 + 168 - (5 * bw) / 2, rb = wy + 196, rh = 34;
        int k2;
        for (k2 = 0; k2 < 5; k2++) {
            const int top = rb - rh;
            g_fill(&cv, rx + k2 * bw, top, bw, rb - top, P[k2]);
        }
    }
    return 1;
}
/* PHASE's SOUND (240 x 240), as its two lines: the engine's bar, then PITCH GLIDE DETUNE LINE | line 1: its wave on a little
 * screen (as its DCW opens it), its DCO, DCW and DCA amounts | line 2 alike */
static int synth_view_kphase(KApp *a)
{
    static const char *const L1[4] = {"Pitch", "Glide", "Detune", "Line"}, *const LL[3] = {"DCO", "DCW", "DCA"};
    const int row = a->win / 4, wx = whole.x, wy = whole.y, *P = a->params[a->track][K_PAGE_SOUND] + 4;
    int c, l;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    sk_frame(a);
    sk_engine_bar(a, row);
    for (c = 0; c < 4; c++) sk_control(a, K_PAGE_SOUND, c, wx + 33 + 56 * c, wy + 49, wy + 76, L1[c], 1);
    for (l = 0; l < 2; l++) {   /* a row a line: WAVE, DCO, DCW, DCA */
        const int base = 4 + 4 * l, ly = wy + 101 + 52 * l;
        sk_wave_w(a, base, wx + 9, ly, ly + 16, 48, l ? "L2" : "L1", 1, 2, (float)P[base + 2] / 127.f);
        for (c = 0; c < 3; c++) sk_control(a, K_PAGE_SOUND, base + 1 + c, wx + 33 + 56 * (c + 1), ly, ly + 27, LL[c], 1);
    }
    return 1;
}
/* PHASE's EDIT: line 1's wave on the screen as its DCW opens it (three traces: shut, half way, at the top), then SUB FOLD NOISE
 * DRIVE | KEYTRK LEVEL VEL */
static int edit_view_kphase(KApp *a)
{
    static const char *const L[8] = {"Sub", "Fold", "Noise", "Drive", "KeyTrk", "Level", "Vel", ""};
    const int *P = a->params[a->track][K_PAGE_SOUND] + 4;
    char rd[16];
    float xy[2 * 121], dcw = (float)P[6] / 127.f;
    KRect r;
    int q, k;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    sk_frame(a);
    dcw = dcw < 0.f ? 0.f : dcw > 1.f ? 1.f : dcw;
    snprintf(rd, sizeof rd, "%d%%", (int)(dcw * 100.f + .5f));
    r = sk_screen("DCW 1", rd, 1);
    for (k = 0; k < 3; k++) {
        float d = k == 2 ? dcw : dcw * (float)k / 3.f;
        for (q = 0; q <= 120; q++) {
            float t = (float)q / 120.f, y = sk_wave_at(2, P[4], t * 2.f, d);
            xy[2 * q] = (float)(r.x + 8) + t * (float)(r.w - 16);
            xy[2 * q + 1] = (float)(r.y + r.h / 2 + 7) - y * (float)(r.h / 2 - 14);
        }
        g_curve(&cv, xy, 121, 1.2f, k_mix(sk.lcd, SK_LCD_WAVE, k == 2 ? 100 : 35 + k * 20));
    }
    sk_rows(a, K_PAGE_EDIT, L, 7);
    return 1;
}
/* ENSEMBLE: the same 240-square control language as PHASE, with a pale
 * string-machine panel. The SOUND page has three rows of registrations and
 * chorus controls; EDIT shows the chorus motion and tone-shaping controls. */
static int synth_view_kensemble(KApp *a)
{
    static const char *const L[11] = {
        "Violin", "Brass", "Tone", "Ensemble",
        "Rate", "Depth", "Detune", "Level"
    };
    const int row = a->win / 4, wx = whole.x, wy = whole.y;
    int c;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    sk_frame(a);
    sk_engine_bar(a, row);
    sk_control(a, K_PAGE_SOUND, 0, wx + 38, wy + 49, wy + 76, "Bass", 1);
    sk_control(a, K_PAGE_SOUND, 1, wx + 112, wy + 49, wy + 76, "Cello", 1);
    sk_control(a, K_PAGE_SOUND, 2, wx + 186, wy + 49, wy + 76, "Viola", 1);
    for (c = 0; c < 8; c++)
        sk_control(a, K_PAGE_SOUND, 3 + c,
                   wx + 33 + 56 * (c & 3),
                   wy + (c < 4 ? 101 : 153),
                   wy + (c < 4 ? 128 : 180),
                   L[c], 1);
    return 1;
}
static int edit_view_kensemble(KApp *a)
{
    static const char *const L[8] = {"Highpass", "Drive", "Noise", "Env", "Velocity", "", "", ""};
    const int row = a->win / 4;
    const int depth = a->params[a->track][K_PAGE_SOUND][4 + 8];
    float xy[2 * 97];
    KRect r;
    char val[16];
    int k, q;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    sk_frame(a);
    snprintf(val, sizeof val, "%d%%", depth * 100 / 127);
    r = sk_screen("ENSEMBLE", val, 1);
    for (k = 0; k < 3; k++) {
        for (q = 0; q <= 96; q++) {
            float t = (float)q / 96.f;
            float y = sinf(t * 6.283185307f + (float)k * 2.094395102f);
            xy[2 * q] = (float)(r.x + 8) + t * (float)(r.w - 16);
            xy[2 * q + 1] = (float)(r.y + r.h / 2 + 6) - y * (float)depth / 127.f * (float)(r.h / 2 - 16);
        }
        g_curve(&cv, xy, 97, 1.2f, k_mix(sk.lcd, SK_LCD_WAVE, 95 - 23 * k));
    }
    sk_rows(a, K_PAGE_EDIT, L, 5);
    return 1;
}
/* FM2 uses PHASE's host-owned panel controls. The custom view is limited
 * to 240x240; other sizes use the same generic descriptor-driven UI. */
static void kfm2_scope(const KApp *a, KRect r, int lit)
{
    static const float ratios[8] = {.5f, 1.f, 2.f, 3.f, 4.f, 6.f, 8.f, 16.f};
    const int *p = a->params[a->track][K_PAGE_SOUND] + 4;
    const int ratio = p[2] < 0 ? 0 : p[2] > 7 ? 7 : p[2];   /* (RATIO, INDEX: the engine's 2 and 4) */
    const float index = (float)(p[4] < 0 ? 0 : p[4] > 127 ? 127 : p[4]) / 127.f * 1.5f;
    float xy[2 * 97];
    int q;
    for (q = 0; q <= 96; q++) {
        float t = (float)q / 96.f * 2.f;
        float y = sinf(6.2831853f * t + index * 6.2831853f * sinf(6.2831853f * t * ratios[ratio]));
        xy[2 * q] = (float)(r.x + 8) + (float)q / 96.f * (float)(r.w - 16);
        xy[2 * q + 1] = (float)(r.y + r.h / 2) - y * (float)(r.h / 2 - 5);
    }
    g_curve(&cv, xy, 97, 1.2f, lit ? SK_LCD_WAVE : k_mix(sk.lcd, SK_LCD_WAVE, 45));
}
/* FM2's SOUND (240 x 240): the engine's bar, then PITCH TUNE RATIO GLIDE | INDEX ENV FEEDBACK KEYTRK, the wave on a screen under them */
static int synth_view_kfm2(KApp *a)
{
    static const char *const L[8] = {"Pitch", "Tune", "Ratio", "Glide", "Index", "Env", "Feedback", "KeyTrk"};
    const int row = a->win / 4, wx = whole.x, wy = whole.y;
    KRect r;
    int i;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    sk_frame(a);
    sk_engine_bar(a, row);
    for (i = 0; i < 8; i++) sk_control(a, K_PAGE_SOUND, i, wx + 33 + 56 * (i & 3), wy + 49 + 52 * (i / 4), wy + 76 + 52 * (i / 4), L[i], 1);
    r = (KRect){wx + 11, wy + 157, whole.w - 23, 46};
    g_rrect_frame(&cv, r.x, r.y, r.w, r.h, 3, sk.lcd_edge, sk.lcd);
    kfm2_scope(a, r, 1);
    g_text(&cv, r.x + 5, r.y + 2, GF_S, "OP2 > OP1", SK_LCD_WAVE);
    return 1;
}
/* FM2's EDIT: the wave on the screen, then MIX DRIVE LEVEL VEL */
static int edit_view_kfm2(KApp *a)
{
    static const char *const L[4] = {"Mix", "Drive", "Level", "Vel"};
    KRect r;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track)) return 0;
    sk_frame(a);
    r = sk_screen(K_ENGINE_NAME_KFM2, "OP2 > OP1", 1);
    kfm2_scope(a, r, 1);
    sk_rows(a, K_PAGE_EDIT, L, 4);
    return 1;
}
/* ENV 1's line in a screen: A D S R, a square at each corner */
static void env1_curve(const int *E, KRect r, int lit)
{
    float at = (float)E[0] / 100.f + .02f, de = (float)E[1] / 100.f + .02f, su = (float)E[2] / 100.f, re = (float)E[3] / 100.f + .02f, tot = at + de + .35f + re;
    float xy[10], x0 = (float)(r.x + 8), w = (float)(r.w - 16), yb = (float)(r.y + r.h - 6), h = (float)(r.h - 22);
    int q;
    xy[0] = x0; xy[1] = yb;
    xy[2] = x0 + at / tot * w; xy[3] = yb - h;
    xy[4] = x0 + (at + de) / tot * w; xy[5] = yb - su * h;
    xy[6] = x0 + (at + de + .35f) / tot * w; xy[7] = xy[5];
    xy[8] = x0 + w; xy[9] = yb;
    sk_line(xy, 5, lit);
    for (q = 1; q <= 3; q++) sk_corner(xy[2 * q], xy[2 * q + 1], lit);
}
/* ENV 2's: a delay, then held up, then a fall along its curve */
static void env2_curve(const int *E, KRect r, int lit)
{
    float dl = (float)E[0] / 100.f * .5f + .05f, hd = (float)E[1] / 100.f * .5f + .05f, cr = (float)E[2] / 100.f, tot = dl + hd + .7f;
    float xy[2 * 24], x0 = (float)(r.x + 8), w = (float)(r.w - 16), yb = (float)(r.y + r.h - 6), h = (float)(r.h - 22);
    int q;
    xy[0] = x0; xy[1] = yb;
    xy[2] = x0 + dl / tot * w; xy[3] = yb;
    xy[4] = xy[2]; xy[5] = yb - h;
    xy[6] = x0 + (dl + hd) / tot * w; xy[7] = yb - h;
    for (q = 1; q <= 20; q++) {   /* the fall: its curve bends it */
        float t = (float)q / 20.f;
        xy[2 * (3 + q)] = xy[6] + t * .7f / tot * w;
        xy[2 * (3 + q) + 1] = yb - h + h * powf(t, .5f + cr * 2.f);
    }
    sk_line(xy, 24, lit);
    for (q = 1; q <= 3; q++) sk_corner(xy[2 * q], xy[2 * q + 1], lit);
}
/* ENV 1: its line on the screen; then A D S R, then where it goes (PIT FLT SHP) */
static void sk_row_frame(KApp *a);
/* PHASE's envelopes: DCO (pitch), DCW (wave), DCA (level), each a graph of its A D S R and no knobs drawn: SELECT
 * picks the envelope (a row), K1 .. K4 turn its A D S R. Three rows on the 240 x 240 panel, three side by side on a wide one. */
static int phase_eg_view(KApp *a)
{
    static const char *const T[3] = {"DCO", "DCW", "DCA"}, *const W[3] = {"PITCH", "WAVE", "LEVEL"};
    const int *E[3] = {a->params[a->track][K_PAGE_ENV2] + 4, a->params[a->track][K_PAGE_ENV1], a->params[a->track][K_PAGE_ENV2]};
    const int wide = cv.w >= 300 && cv.h <= 200, row = a->win / 4;
    int g, k;
    if (!phase_env_track(a) || a->page != K_PAGE_ENV1) return 0;
    sk_frame(a);
    for (g = 0; g < 3; g++) {
        KRect r;
        char v[32];
        const int on = g == row;
        const uint32_t amber = on ? SK_LCD_WAVE : k_mix(sk.lcd, SK_LCD_WAVE, 55);
        if (wide) { const int w = (whole.w - 22 - 8) / 3; r = (KRect){whole.x + 11 + g * (w + 4), whole.y + 34, w, whole.h - 44}; }
        else { const int h = (whole.h - 36) / 3; r = (KRect){whole.x + 11, whole.y + 30 + g * (h + 2), whole.w - 22, h - 2}; }
        g_rrect_frame(&cv, r.x, r.y, r.w, r.h, 3, sk.lcd_edge, sk.lcd);
        if (on && !(a->lay & K_LAY_SYNTH_ALL)) { const int lw = g_text_w(GF_S, T[g]); sk_pill(r.x + 2, r.y + 3, lw + 8, lw, lw + 8, T[g]); g_text(&cv, r.x + 6, r.y + 2, GF_S, T[g], sk_row_text()); }   /* the envelope in hand */
        else g_text(&cv, r.x + 6, r.y + 3, GF_S, T[g], amber);
        if (!wide) g_text(&cv, r.x + 6 + g_text_w(GF_S, T[g]) + 6, r.y + 3, GF_S, W[g], k_mix(sk.lcd, SK_LCD_WAVE, on ? 70 : 40));
        snprintf(v, sizeof v, "%d %d %d %d", E[g][0], E[g][1], E[g][2], E[g][3]);
        g_text(&cv, r.x + r.w - 6 - g_text_w(GF_S, v), r.y + 3, GF_S, v, amber);
        env1_curve(E[g], (KRect){r.x, r.y + 4, r.w, r.h - 4}, on);
        for (k = 0; k < 4; k++) k_set_bounds(a, K_NODE_PARAM, g * 4 + k, r);   /* (its four values: the graph) */
    }
    sk_row_frame(a);
    return 1;
}
static int env1_view(KApp *a)
{
    static const char *const L[8] = {"Attack", "Decay", "Sustain", "Release", "Pitch", "Filter", "Shape", ""};
    const int lit = a->win / 4 == 0;
    if (cv.w != 240 || cv.h != 240) return 0;
    sk_frame(a);
    if (ui_mark) ui_mark(11);
    if (phase_env_track(a)) {
        static const char *const P[8] = {"Attack", "Decay", "Sustain", "Release", "Depth", 0, 0, 0};
        env1_curve(a->params[a->track][K_PAGE_ENV1], sk_screen("DCW", "WAVE SHAPE", lit), lit);
        if (ui_mark) ui_mark(12);
        sk_rows(a, K_PAGE_ENV1, P, 5);
    } else {
        env1_curve(a->params[a->track][K_PAGE_ENV1], sk_screen("ENV 1", "AMP + MOD", lit), lit);
        if (ui_mark) ui_mark(12);
        sk_rows(a, K_PAGE_ENV1, L, 7);
    }
    if (ui_mark) ui_mark(13);
    return 1;
}
/* ENV 2: its line; then DLY HOLD CRV AMT, then where it goes (the level) */
static int env2_view(KApp *a)
{
    static const char *const L[8] = {"Delay", "Hold", "Curve", "Amount", "Level", "", "", ""};
    const int lit = a->win / 4 == 0;
    if (cv.w != 240 || cv.h != 240) return 0;
    sk_frame(a);
    if (phase_env_track(a)) {
        static const char *const P[8] = {"Attack", "Decay", "Sustain", "Release", 0, 0, 0, 0};
        env1_curve(a->params[a->track][K_PAGE_ENV2], sk_screen("DCA", "AMPLITUDE", lit), lit);
        sk_rows(a, K_PAGE_ENV2, P, 4);
    } else {
        env2_curve(a->params[a->track][K_PAGE_ENV2], sk_screen("ENV 2", 0, lit), lit);
        sk_rows(a, K_PAGE_ENV2, L, 5);
    }
    return 1;
}
/* a wide screen (K_LAY_ENV_PAIR): ENV 1 at the left, ENV 2 at the right, each its screen and its two rows; the rows in the order
 * the knobs take them (ENV 1's A D S R, its destinations, ENV 2's DLY HOLD CRV AMT, its level), the one in hand bright */
static int env_pair_view(KApp *a)
{
    static const char *const L[2][8] = {{"Atk", "Dec", "Sus", "Rel", "Pitch", "Filter", "Shape", 0}, {"Delay", "Hold", "Curve", "Amt", "Level", 0, 0, 0}};
    static const char *const PH[2][8] = {{"Atk", "Dec", "Sus", "Rel", "Depth", 0, 0, 0}, {"Atk", "Dec", "Sus", "Rel", 0, 0, 0, 0}};
    const int row = a->win / 4, wx = whole.x, wy = whole.y, half = whole.w / 2;
    int s2, c;
    if (!(a->lay & K_LAY_ENV_PAIR) || a->page != K_PAGE_ENV1 || cv.w < 300 || cv.h > 200) return 0;
    sk_skin(a);
    g_fill_around(&cv, pic.x, pic.y, pic.w, pic.h, wx, wy + 8, whole.w, whole.h - 16, th.bg);
    g_rrect_frame(&cv, wx, wy, whole.w, whole.h, 8, SK_OUT, SK_PANEL);
    if (sk.wood == 1) {   /* the cheeks */
        g_rrect(&cv, wx + 1, wy + 1, 5, whole.h - 2, 3, SK_WOOD);
        g_rrect(&cv, wx + whole.w - 6, wy + 1, 5, whole.h - 2, 3, SK_WOOD);
    }
    g_fill(&cv, wx + half, wy + 8, 1, whole.h - 16, SK_OUT);   /* ENV 1 | ENV 2 */
    sk_cw = 38; sk_kr = 7; sk_gap = 4;
    for (s2 = 0; s2 < 2; s2++) {
        const int x = wx + half * s2 + 10, w = half - 20, lit = row / 2 == s2, base = s2 * 8;
        const uint32_t amber = lit ? SK_LCD_WAVE : k_mix(sk.lcd, SK_LCD_WAVE, 55);
        const int pitch = (whole.h - 35) / 2;   /* two rows under a 26 high screen, to the panel's foot */
        KRect r = {x, wy + 5, w, 26};
        g_rrect_frame(&cv, r.x, r.y, r.w, r.h, 3, sk.lcd_edge, sk.lcd);
        const int phase = phase_env_track(a);
        g_text(&cv, r.x + 5, r.y + 2, GF_S, phase ? (s2 ? "DCA" : "DCW") : (s2 ? "ENV 2" : "ENV 1"), amber);
        if (s2 && !phase) env2_curve(a->params[a->track][K_PAGE_ENV2], r, lit);
        else env1_curve(a->params[a->track][s2 ? K_PAGE_ENV2 : K_PAGE_ENV1], r, lit);
        for (c = 0; c < 8; c++) {
            const char *label = phase ? PH[s2][c] : L[s2][c];
            if (!label) continue;
            sk_control(a, K_PAGE_ENV1, base + c, x + w / 8 + w / 4 * (c & 3), wy + 35 + pitch * (c / 4), wy + 63 + pitch * (c / 4), label, row == (base + c) / 4);
        }
    }
    sk_cw = 56; sk_kr = 10; sk_gap = 1;
    return 1;
}
/* a wide screen (320 x 180): SOUND, EDIT and LFO as the engine's panel, from its descriptor (every engine, a plugin too, in its skin).
 * A bar over it (SOUND: the engine, "< NAME >"; EDIT and LFO: the page), then two rows of four at a time, the row in hand bright
 * and the next one dim under it (the last row: the one before over it), small knobs, their labels and values apart; the row's
 * number at the left. */
static int wide_panel_view(KApp *a)
{
    const int wx = whole.x, wy = whole.y, row = a->win / 4, t = a->track, mx = k_track_missing(a, t);
    const KPage pg = a->page;
    const KEngine *en = k_engine_at(a->sound[t]);
    const int n = pg == K_PAGE_LFO || pg == K_PAGE_ENV1 ? k_page_count(a, pg) : pg == K_PAGE_EDIT ? (mx ? 0 : en->nparams - en->page2) : (mx ? 0 : en->page2);
    const int rows = (n + 3) / 4, r0 = rows > 1 && row >= rows - 1 ? rows - 2 : row, pitch = 56;
    int k, c;
    if (cv.w < 300 || cv.h > 200 || (pg != K_PAGE_SOUND && pg != K_PAGE_EDIT && pg != K_PAGE_LFO && !(pg == K_PAGE_ENV1 && drum_track(a)))) return 0;
    if ((pg == K_PAGE_SOUND || pg == K_PAGE_EDIT) && en->uid == K_UID('K', 'V', 'E', 'C'))
        return 0; /* both VECTOR pages share the larger, labelled host XY preview */
    if (pg == K_PAGE_SOUND && en->uid == K_UID('K', 'O', 'G', 'N') && !mx)
        return 0; /* ORGAN's SOUND: its bars and switches (synth_view_korgan_wide) */
    wide_head(a, pg, row, mx, en, t);
    sk_cw = 62; sk_kr = 8; sk_gap = 4;
    for (k = 0; k < 2 && r0 + k < rows; k++) {
        const int r = r0 + k, ly = wy + 32 + k * pitch, ky = ly + 25, lit = r == row || pg == K_PAGE_SOUND || pg == K_PAGE_EDIT;
        char num[4];
        snprintf(num, sizeof num, "%d", r + 1);
        g_text(&cv, wx + 12, ky - g_text_h(GF_S) / 2, GF_S, num, lit ? SK_ARC : k_mix(SK_PANEL, SK_INK, 35));
        if (k) g_fill(&cv, wx + 26, ly - 3, whole.w - 36, 1, SK_OUT);
        for (c = 0; c < 4; c++) {
            const int i = r * 4 + c, cx = wx + 62 + c * 72;
            if (i >= n) break;
            sk_control(a, pg, i, cx, ly, ky, ui_item_name(a, pg, i), lit);
        }
    }
    sk_cw = 56; sk_kr = 10; sk_gap = 1;
    return 1;
}
/* LFO: its wave over two and a half cycles, its rate at the right; then RATE WAVE PHS FADE, then where it goes */
static int lfo_view(KApp *a)
{
    static const char *const L[8] = {"Rate", "Wave", "Phase", "Fade", "Pitch", "Filter", "Shape", "Amp"};
    const int *P = a->params[a->track][K_PAGE_LFO], lit = a->win / 4 == 0;
    char rate[16], rd[24];
    const char *u;
    float xy[2 * 101];
    KRect r;
    int q, wv = P[1] < 0 ? 0 : P[1] > 4 ? 4 : P[1];
    if (cv.w != 240 || cv.h != 240) return 0;
    sk_frame(a);
    if (ui_mark) ui_mark(11);
    ui_item_value(a, K_PAGE_LFO, 0, rate, sizeof rate, &u);
    snprintf(rd, sizeof rd, "%s %s", rate, u);
    if (drum_track(a)) {   /* (the rate beside the name: the lane's box takes the right) */
        char tg[32];
        snprintf(tg, sizeof tg, "LFO  %s", rd);
        r = sk_screen(tg, 0, lit);
    } else r = sk_screen("LFO", rd, lit);
#ifdef KREISEL_NO_LIBM
    {   /* (no FPU: the wave in integers, two and a half cycles; S&H from an integer hash) */
        int p16[2 * 101], ww = r.w - (drum_track(a) ? 80 : 16);
        for (q = 0; q <= 100; q++) {
            const uint32_t ph = (uint32_t)q * 107374182u;   /* 2.5 turns over 100 points */
            int y;
            switch (wv) {
            case 0: y = g_isin(ph); break;
            case 1: y = ph < 0x80000000u ? (int)(ph >> 16) - 16384 : 49152 - (int)(ph >> 16); break;
            case 2: y = 16384 - (int)(ph >> 17); break;
            case 3: y = ph < 0x80000000u ? 16384 : -16384; break;
            default: { uint32_t h = (uint32_t)(q / 10) * 2654435761u; h ^= h >> 15; y = (int)(h & 32767u) - 16384; } break;
            }
            p16[2 * q] = (r.x + 8) * 16 + q * ww * 16 / 100;
            p16[2 * q + 1] = (r.y + r.h / 2 + 7) * 16 - y * (r.h / 2 - 14) / 1024;
        }
        if (ui_mark) ui_mark(12);
        g_curve16(&cv, p16, 101, 17, lit ? SK_LCD_WAVE : k_mix(sk.lcd, SK_LCD_WAVE, 55));   /* (sk_line's 1.2 px) */
        if (ui_mark) ui_mark(14);
    }
    if (0) {
#else
    {
#endif
    for (q = 0; q <= 100; q++) {
        float t = (float)q / 100.f, ph = t * 2.5f - floorf(t * 2.5f), y;
        switch (wv) {
        case 0: y = sinf(ph * 6.2831853f); break;
        case 1: y = ph < .5f ? 4.f * ph - 1.f : 3.f - 4.f * ph; break;
        case 2: y = 1.f - 2.f * ph; break;
        case 3: y = ph < .5f ? 1.f : -1.f; break;
        default: { float hsh = sinf(floorf(t * 10.f) * 12.9898f) * 43758.5453f; y = (hsh - floorf(hsh)) * 2.f - 1.f; } break;   /* S&H: steps */
        }
        xy[2 * q] = (float)(r.x + 8) + t * (float)(r.w - (drum_track(a) ? 80 : 16));
        xy[2 * q + 1] = (float)(r.y + r.h / 2 + 7) - y * (float)(r.h / 2 - 14);
    }
    if (ui_mark) ui_mark(12);
    sk_line(xy, 101, lit);
    }

    if (ui_mark) ui_mark(14);
    if (drum_track(a)) {   /* a drum track: the routings reach a lane's (or all lanes') pitch, TONE, DCAY, level as it is struck; which lane at
                            * the screen's right, the third row */
        static const char *const D[8] = {"Rate", "Wave", "Phase", "Fade", "Pitch", "Tone", "Decay", "Level"};
        const int row = a->win / 4;
        g_rrect_frame(&cv, r.x + r.w - 62, r.y + 14, 56, r.h - 18, 3, row == 2 ? SK_ARC : sk.lcd_edge, sk.lcd);
        sk_control(a, K_PAGE_LFO, 8, r.x + r.w - 34, r.y + 15, r.y + 40, "Lane", row == 2);
        sk_rows(a, K_PAGE_LFO, D, 8);
        return 1;
    }
    sk_rows(a, K_PAGE_LFO, L, 8);
    if (ui_mark) ui_mark(13);
    return 1;
}

static void pic_env_graph(KApp *a, int second)
{
    int *P = a->params[a->track][second ? K_PAGE_ENV2 : K_PAGE_ENV1], n, i, gx = pic.x + PIC_PAD + 4, gy = pic.y + PIC_PAD + 4, gw = pic.w - 2 * PIC_PAD - 8, gh = pic.h - 2 * PIC_PAD - 8;
    float u[40], v[40], xy[80], total;
    if (!second || phase_env_track(a)) { /* PHASE DCW and DCA each have an ADSR */
        float at = .04f + (float)P[0] / 100.f * .28f, de = .04f + (float)P[1] / 100.f * .28f, su = (float)P[2] / 100.f,
              re = .04f + (float)P[3] / 100.f * .28f, hold = .2f;
        total = at + de + hold + re;
        u[0] = 0; v[0] = 0; u[1] = at / total; v[1] = 1; u[2] = (at + de) / total; v[2] = su;
        u[3] = (at + de + hold) / total; v[3] = su; u[4] = 1; v[4] = 0;
        n = 5;
    } else {                  /* DELAY HOLD CURVE AMOUNT: waits, holds, then falls along a curve */
        float dl = .03f + (float)P[0] / 100.f * .25f, hd = .03f + (float)P[1] / 100.f * .25f, k = .4f + (float)P[2] / 100.f * 3.f,
              amt = .25f + .75f * (float)P[3] / 100.f, fall = .45f;
        total = dl + hd + fall;
        u[0] = 0; v[0] = 0; u[1] = dl / total; v[1] = 0; u[2] = u[1]; v[2] = amt; u[3] = (dl + hd) / total; v[3] = amt;
        for (i = 1; i <= 36; i++) {
            float f = (float)i / 36.f;
            u[3 + i] = (dl + hd + fall * f) / total;
            v[3 + i] = amt * powf(1.f - f, k);
        }
        n = 40;
    }
    for (i = 0; i < n; i++) { xy[2 * i] = (float)gx + u[i] * (float)gw; xy[2 * i + 1] = (float)gy + (float)gh - v[i] * (float)gh; }
    g_fill(&cv, gx, gy + gh, gw, 1, th.line);
    g_curve_fill(&cv, xy, n, gy + gh, th.tint);
    curve_glow(xy, n, 1.2f, k_mix(th.theme, 0xFFFFFF, 30));
}
/* the two envelopes one above the other, each in a box (the synth page's way): the page's own a box in full, the other a ghost, so the
 * room is used and both shapes show. ENV DEST has its own picture. */
static void pic_env(KApp *a, int second)
{
    KRect keep = pic;
    int h = (keep.h - 2) / 2, k;
    for (k = 0; k < 2; k++) {
        int top = keep.y + k * (h + 2), on = k == second;
        if (on) panel_box((KRect){keep.x, top, keep.w, h});
        else ghost_box(keep.x, top, keep.w, h);
        pic = (KRect){keep.x + 2, top + 12, keep.w - 4, h - 14};
        pic_env_graph(a, k);
        pic = keep;
        g_text(&cv, keep.x + 8, top + 2, GF_S, phase_env_track(a) ? (k ? "DCA" : "DCW") : (k ? "ENV 2" : "ENV 1"), on ? th.accent : th.dim);
    }
}

/* four values as bars, or as faders with handles */
static void pic_levels(KApp *a, int faders)
{
    int i, n = k_param_count(a->page), bw = (pic.w - 2 * PIC_PAD - (n - 1) * 10) / n, gy = pic.y + PIC_PAD + 4, gh = pic.h - 2 * PIC_PAD - 8, x0, used;
    if (bw > 30) bw = 30;
    used = n * bw + (n - 1) * 10;
    x0 = pic.x + (pic.w - used) / 2;
    for (i = 0; i < n; i++) {
        int v = a->params[a->track][a->page][i], x = x0 + i * (bw + 10), hot = hot_param(a, i);
        if (faders) {
            int cx = x + bw / 2, hy = gy + gh - gh * v / 100;
            slot(cx, gy, gh);
            g_panel(&cv, cx - 7, hy - 7, 14, 14, 4, hot ? th.accent : th.text, 40);
            g_fill(&cv, cx - 3, hy - 1, 6, 2, th.ink);
        } else {
            g_sunken(&cv, x, gy, bw, gh, 4, th.bg);
            if (v > 0) g_colored(&cv, x, gy + gh - gh * v / 100, bw, gh * v / 100 < 4 ? 4 : gh * v / 100, 4, hot ? th.accent : th.sel);
        }
    }
}

/* the mixer, after Logic's strips: for each track the two sends (a pill and a knob each), the pan as a knob, the level in dB
 * with the track's number beside it, the fader with its ticks and the level meter. The cards under are the selected track's
 * rows (LEVEL, PAN, BUS1, BUS2); the controls of that row light up on every strip, and none of the strips is the one. What does not fit the height is left out: the pan, then the sends. */
#define db_level k_db_level
/* the fill of a level meter at x, y (its top) of w x h px, lvl 0..100: green up to 70, yellow to 90, red above */
static void meter_fill(int x, int y, int w, int h, int lvl)
{
    static const int EDGE[3] = {0, 70, 90};
    uint32_t col[3] = {th.ok, 0xFFD60A, th.rec};
    int k, bottom = y + h;
    if (lvl > 100) lvl = 100;
    for (k = 0; k < 3; k++) {
        int hi = k == 2 ? lvl : (lvl < EDGE[k + 1] ? lvl : EDGE[k + 1]), lo = EDGE[k];
        int y0, y1;
        if (hi <= lo) continue;
        y0 = bottom - h * hi / 100; y1 = bottom - h * lo / 100;
        g_fill(&cv, x, y0, w, y1 - y0, col[k]);
    }
}
static void pic_mixer_strips(KApp *a)
{
    int t, n = K_TRACKS, gap = 4, sw = (pic.w - (n - 1) * gap) / n, room = pic.h - 40 - 60;   /* what is left after the footer and a fader of at least 50 */
    int show_sends = room >= 40, show_pan;
    room -= show_sends ? 40 : 0;
    show_pan = room >= 28;
    for (t = 0; t < n; t++) {
        int x0 = pic.x + t * (sw + gap), y = pic.y + 4, cx = x0 + sw / 2, v = a->params[t][K_PAGE_MIXER][0], k;
        int pan = a->params[t][K_PAGE_MIXER][1], gy, gh, hy, tr, ty0, yb = pic.y + pic.h - 3 - 13 - 1, fx = cx - 5, mx = fx + 14;   /* the fader and its meter side by side, the pair centred under the pan knob */
        int mine = t == a->track;   /* the cards are the track in hand's: its controls light when one is touched */
        int tv = mine && card_wanted(a, 0), tp = mine && card_wanted(a, 1), lvl;
        uint32_t age = now - a->hit_ms[t];
        k_set_bounds(a, K_NODE_TRACK, t, (KRect){x0, pic.y, sw, pic.h});
        if (t > 0 && t != a->track && t - 1 != a->track) g_fill(&cv, x0 - gap / 2 - 1, pic.y + 2, 1, pic.h - 4, th.line);   /* (none beside the strip in hand: its footer bar says which it is) */
        if (t == a->track) {   /* the track in hand: a 1 px outline in its colour, corners cut; nothing tinted inside */
            uint32_t hc = track_hue(t);
            g_fill(&cv, x0 + 2, pic.y, sw - 4, 1, hc); g_fill(&cv, x0 + 2, pic.y + pic.h - 1, sw - 4, 1, hc);
            g_fill(&cv, x0, pic.y + 2, 1, pic.h - 4, hc); g_fill(&cv, x0 + sw - 1, pic.y + 2, 1, pic.h - 4, hc);
            g_fill(&cv, x0 + 1, pic.y + 1, 1, 1, hc); g_fill(&cv, x0 + sw - 2, pic.y + 1, 1, 1, hc);
            g_fill(&cv, x0 + 1, pic.y + pic.h - 2, 1, 1, hc); g_fill(&cv, x0 + sw - 2, pic.y + pic.h - 2, 1, 1, hc);
        }
        if (show_sends) {   /* the two buses: a large knob each, side by side, named under it */
            int r = sw / 4 - 2;
            for (k = 0; k < 2; k++) {
                int sv = a->params[t][K_PAGE_MIXER][2 + k], on = mine && card_wanted(a, 2 + k), bx = x0 + sw * (2 * k + 1) / 4;
                knob(bx, y + r, r, sv, 0, on ? th.accent : th.ok, th.line, th.text);
                g_text_box(&cv, bx - 12, y + 2 * r + 1, 24, 10, GF_S, k ? "B2" : "B1", on ? th.accent : th.mid, 0);
            }
            y += 2 * r + 11 + 6;
        }
        if (show_pan) {   /* the pan: a larger knob, bipolar */
            knob(cx, y + 16, 12, pan, 1, tp ? th.accent : th.ok, th.line, th.text);   /* larger */
            y += 24;   /* (the fader's own inset is the gap under the pan) */
        }
        gy = y; gh = yb - gy;
        if (gh < 10) gh = 10;
        /* the fader: the rail as the strip's room allows; the handle's middle travels from half a handle (10 px) under the rail's
         * top to half a handle over its foot, so the handle never runs past either end */
        ty0 = gy + 10;   /* the top of the rail */
        tr = gh - 20 - 20;
        if (tr < 1) tr = 1;
        hy = ty0 + 10 + tr * (100 - v) / 100;
        slot(fx, ty0, gh - 20);
        g_panel(&cv, fx - 8, hy - 10, 16, 20, 4, tv ? th.accent : th.text, 45);
        g_fill(&cv, fx - 4, hy, 9, 1, th.ink);
        /* the meter: the level a track just sounded (until there is audio, its steps), green, red at the top */
        lvl = age < 450u ? (int)((float)a->hit_v[t] * (1.f - (float)age / 450.f)) : 0;
        g_sunken(&cv, mx - 3, gy + 10, 7, gh - 20, 2, th.bg);   /* (the meter keeps the full length, 70 px; the fader's travel is the 60 centred in it) */
        if (lvl > 0) meter_fill(mx - 2, gy + 10, 5, gh - 20, lvl);   /* green, yellow from 70, red from 90 */
        {   /* the strip's label, in its footer: the track's number on a bar in its colour, the width of the strip */
            char nb[2] = {(char)('1' + t), 0};
            int fy = pic.y + pic.h - 3 - 13;
            g_colored(&cv, x0 + 3, fy, sw - 6, 13, 4, t == a->track ? track_hue(t) : k_mix(th.bg, track_hue(t), 55));   /* (the others dimmer) */
            g_text_box(&cv, x0 + 3, fy - 1, sw - 6, 15, GF_S, nb, t == a->track ? th.ink : th.text, 0);
        }
    }
}

/* the inserts: the synth, the two slots, the output, as a signal chain; the slot the cards hold is in the accent */
/* text that fits maxw px: cut short with "..." where it is too long */
static void text_fit(int x, int y, GFont f, const char *str, int maxw, uint32_t col)
{
    char b[48];
    size_t n = strlen(str);
    if (g_text_w(f, str) <= maxw || n >= sizeof b - 4) { g_text(&cv, x, y, f, str, col); return; }
    while (n > 1) {
        n--;
        memcpy(b, str, n);
        strcpy(b + n, "...");
        if (g_text_w(f, b) <= maxw) break;
    }
    g_text(&cv, x, y, f, b, col);
}
/* a name in at most two lines of width maxw, centred about cy: it breaks at the space when it does not fit on one line, and each line is cut
 * short with "..." if it is still too long */
static void text_two_lines(int x, int cy, GFont f, const char *str, int maxw, uint32_t col)
{
    char l1[24], l2[24];
    const char *sp = strchr(str, ' ');
    int h = g_text_h(f);
    if (g_text_w(f, str) <= maxw || !sp) { text_fit(x, cy - h / 2, f, str, maxw, col); return; }
    snprintf(l1, sizeof l1, "%.*s", (int)(sp - str), str);
    snprintf(l2, sizeof l2, "%s", sp + 1);
    text_fit(x, cy - h - 1, f, l1, maxw, col);
    text_fit(x, cy + 1, f, l2, maxw, col);
}
/* HOME: the four tracks one above the other, as Logic Pro's track view shows them, in one box (a well). No ruler; the rows divided by lines, a line between the headers and the regions. A header: the the
 * preset name, the track in hand lit. A region: a block in the
 * track's colour filling its row, the pattern in miniature in a lighter ink (a note's height for a synth, the lanes
 * hit for a drum track). The playhead a line through the rows. SELECT or a tap picks the track; the cards are
 * the four levels. */
static void pic_home_rows(KApp *a)
{
    int t, i, ruler = 0, rh = (pic.h - ruler - 1) / K_TRACKS, hw = 70, rx = pic.x + hw, rw = pic.w - hw, px = rx + 3, pw = rw - 3 - 10, cw = pw / K_STEPS;
    for (t = 0; t < K_TRACKS; t++) {
        int y = pic.y + ruler + t * rh, x = pic.x, cur = t == a->track, drum = k_is_drum(a, t), lo = 127, hi = 0, lvl;
        int mx = rx + rw - 8, ry = y + 2, rrh = rh - 3, my = ry + 4, mh = rrh - 8, top = ry + 5, area = rrh - 9;
        uint32_t hue = track_hue(t), age = now - a->hit_ms[t], ink = k_mix(hue, 0xFFFFFF, 78);
        k_set_bounds(a, K_NODE_TRACK, t, (KRect){x, y, pic.w, rh});
        {   /* the header: the preset's name (the track is known by its colour) */
            char pn[16];
            snprintf(pn, sizeof pn, "%s", k_track_missing(a, t) ? "NO PLUGIN" : trk_preset(a, t));
            g_colored(&cv, x + 2, y + 3, 3, rh - 5, 1, cur ? hue : k_mix(hue, th.bg, 35));   /* the track's colour: a line at the left edge */
            {   const int iw = preset_icon(a, t, x + 9, y + rh / 2, 12, cur ? th.text : th.mid);
                text_two_lines(x + 9 + iw, y + rh / 2, GF_S, pn, hw - 12 - iw, cur ? th.text : th.mid); }
            /* (its preset's name, in two lines if need be) */
        }
        g_colored(&cv, rx + 1, ry, rw - 3, rrh, 4, cur ? hue : k_mix(th.bg, hue, 82));   /* the region */
        for (i = 0; i < K_STEPS; i++)
            if ((a->steps[t][a->pattern[t]] >> i) & 1) { int n = step_top(a, t, a->pattern[t], i); if (n < lo) lo = n; if (n > hi) hi = n; }
        for (i = 0; i < K_STEPS; i++) {   /* the pattern in miniature, under the name */
            int cx = px + i * cw, on = k_step_on(a, t, i), by, bh = 3;
            if (i % 4 == 0) g_fill(&cv, cx, top, 1, area, k_mix(hue, 0xFFFFFF, cur ? 22 : 14));
            if (!on) continue;
            if (drum) {   /* the lanes hit on the step: a bar as tall as their number */
                int l, hits = 0;
                for (l = 0; l < K_LANES; l++) hits += (a->lane_on[t][l] >> i) & 1;
                bh = 3 + hits * (area - 3) / K_LANES;
                by = top + area - bh;
            } else {   /* a synth: the note's height within the pattern's range */
                by = hi > lo ? top + (area - 3) * (hi - step_top(a, t, a->pattern[t], i)) / (hi - lo) : top + (area - 3) / 2;   /* (one pitch: in the middle, not along the top edge) */
            }
            g_rrect(&cv, cx + 1, by, cw - 1 < 2 ? 2 : cw - 1, bh, 1, ink);
        }
        lvl = age < 450u ? (int)((float)a->hit_v[t] * (1.f - (float)age / 450.f)) : 0;   /* the level it just sounded, at the right */
        g_sunken(&cv, mx, my, 4, mh, 2, k_mix(hue, 0x000000, 35));
        if (lvl > 0) meter_fill(mx, my, 4, mh, lvl);
    }
    if (a->playing && a->step >= 0) {   /* the playhead: a notch on the ruler and a line down through the rows */
        int lx = px + a->step * cw + cw / 2;
        g_fill(&cv, lx, pic.y, 1, pic.h, th.text);
    }
}
static void pic_tracks(KApp *a)
{
    KRect keep = pic;
    well(pic);   /* the main view in a box */
    pic = (KRect){keep.x + 2, keep.y + 2, keep.w - 4, keep.h - 4};
    pic_home_rows(a);
    pic = keep;
}
/* HOME: the four tracks 2 x 2, a tile each. A tile: the preset's name, the
 * pattern in miniature (a note's height for a synth, the lanes hit for a drum track), the level it just sounded at the right
 * (no line at the left, no fill: the track in hand has an edge in its colour).
 * The track in hand lit; the playhead a line through the pattern. SELECT or a tap picks the track; the cards are the levels. */
static void pic_home(KApp *a)
{
    /* the tracks as tiles: 2 x 2 for four (or fewer), four a row for more (eight: 4 x 2) */
    const int cols = K_TRACKS <= 4 ? 2 : 4, rows = (K_TRACKS + cols - 1) / cols;
    int t, i, gap = 4, tw0 = (pic.w - (cols - 1) * gap) / cols, th0 = (pic.h - (rows - 1) * gap) / rows;
    for (t = 0; t < K_TRACKS; t++) {
        const int col = t % cols, rw = t / cols;
        int x = pic.x + col * (tw0 + gap), y = pic.y + rw * (th0 + gap), cur = t == a->track, drum = k_is_drum(a, t);
        int tw = col == cols - 1 ? pic.w - col * (tw0 + gap) : tw0, tht = rw == rows - 1 ? pic.h - rw * (th0 + gap) : th0;   /* (the right / lower tile takes the spare pixels) */
        int lo = 127, hi = 0, lvl, ty = y + 6 + g_text_h(GF_S) + 4;
        int px = x + 7, pw = tw - 7 - 12, cw = pw / K_STEPS, top = ty + 2, area = y + tht - 6 - top;
        int mx = x + tw - 8, my = y + 6, mh = tht - 12;
        uint32_t hue = track_hue(t), age = now - a->hit_ms[t], ink = k_mix(hue, cur ? 0xFFFFFF : th.bg, cur ? 30 : 25);
        char pn[16];
        k_set_bounds(a, K_NODE_TRACK, t, (KRect){x, y, tw, tht});
        well((KRect){x, y, tw, tht});
        if (cur) { g_rrect(&cv, x, y, tw, tht, 8, hue); g_sunken(&cv, x + 1, y + 1, tw - 2, tht - 2, 7, th.bg); }   /* the track in hand: an edge in its colour, not a fill */
        snprintf(pn, sizeof pn, "%s", k_track_missing(a, t) ? "NO PLUGIN" : trk_preset(a, t));
        {   const int iw = preset_icon(a, t, px, y + 5 + (g_text_h(GF_S) + 2) / 2, 12, cur ? th.text : th.mid);
            g_text_box(&cv, px + iw, y + 5, pw - iw, g_text_h(GF_S) + 2, GF_S, pn, cur ? th.text : th.mid, -1); }
        for (i = 0; i < K_STEPS; i++)
            if ((a->steps[t][a->pattern[t]] >> i) & 1) { int n = step_top(a, t, a->pattern[t], i); if (n < lo) lo = n; if (n > hi) hi = n; }
        if (area > 6 && cw > 0)
            for (i = 0; i < K_STEPS; i++) {   /* the pattern in miniature */
                int cx = px + i * cw, by, bh = 3;
                if (i % 4 == 0) g_fill(&cv, cx, top, 1, area, k_mix(th.bg, th.text, 12));
                if (a->playing && a->step == i) g_fill(&cv, cx, top, cw, area, k_mix(th.bg, th.text, 18));
                if (!k_step_on(a, t, i)) continue;
                if (drum) {
                    int l, hits = 0;
                    for (l = 0; l < K_LANES; l++) hits += (a->lane_on[t][l] >> i) & 1;
                    bh = 3 + hits * (area - 3) / K_LANES;
                    by = top + area - bh;
                } else
                    by = hi > lo ? top + (area - 3) * (hi - step_top(a, t, a->pattern[t], i)) / (hi - lo) : top + (area - 3) / 2;
                g_rrect(&cv, cx + 1, by, cw - 1 < 2 ? 2 : cw - 1, bh, 1, cur ? k_mix(hue, 0xFFFFFF, 20) : ink);
            }
        lvl = age < 450u ? (int)((float)a->hit_v[t] * (1.f - (float)age / 450.f)) : 0;   /* the level it just sounded */
        g_sunken(&cv, mx, my, 4, mh, 2, k_mix(hue, 0x000000, 35));
        if (lvl > 0) meter_fill(mx, my, 4, mh, lvl);
    }
}

/* the whole mixer is one box, the strips inside it */
/* a fader standing up, as a console's: its dB scale left of the rail, the meter right of it */
static void mix_strip_fader(int cx, int top, int bottom, int v, int lvl, int lit, uint32_t hue, int numbers)
{
    static const int DB[6] = {6, 0, -6, -12, -24, -48};
    const int h = bottom - top, rail = cx - 4, mx = cx + 12;
    int k, hy;
    const int tr = h - 16 > 1 ? h - 16 : 1;   /* the handle's travel: half a handle (8 px) in from each end of the rail */
    for (k = 0; k < 6; k++) {
        const int y = top + 8 + tr - tr * db_level((float)DB[k]) / 100;   /* (the scale where the handle's middle stands at that level) */
        char b[4];
        g_fill(&cv, rail - 7, y, 4, 1, DB[k] ? th.dim : th.mid);
        snprintf(b, sizeof b, "%d", DB[k] < 0 ? -DB[k] : DB[k]);
        if (numbers) g_text_box(&cv, rail - 31, y - 7, 22, 14, GF_S, b, DB[k] ? th.dim : th.mid, 1);   /* (a narrow strip: the ticks alone) */
    }
    slot(rail, top, h);
    hy = top + 8 + tr - tr * v / 100;
    g_panel(&cv, rail - 9, hy - 8, 19, 16, 4, lit ? th.accent : th.text, 45);
    g_fill(&cv, rail - 5, hy, 11, 1, lit ? th.ink : hue);
    g_sunken(&cv, mx - 3, top, 7, h, 2, th.bg);
    if (lvl > 0) meter_fill(mx - 2, top + 1, 5, h - 2, lvl);
}
/* the mixer on a larger screen (the Switch's 640 x 360): channel strips standing, of a fixed width, as Logic's: the four tracks,
 * the two buses (bus 1 a reverb, bus 2 a delay) and the master, centred. A strip from the top: its two inserts, its two sends,
 * its pan, the level in dB, the fader with its scale and meter, M and S, and at its foot its name on its colour (the track's
 * number and engine; a bus its effect). (The buses and sends are drawn as they will be: no audio takes them yet.) */
static void pic_mixer_wide(KApp *a)
{
    const int n = K_TRACKS + 3, gap = 6, sw = (pic.w - (n - 1) * gap) / n > 80 ? 80 : (pic.w - (n - 1) * gap) / n;
    const int total = n * sw + (n - 1) * gap, x00 = pic.x + (pic.w - total) / 2;
    int s, k;
    for (s = 0; s < n; s++) {
        const int x0 = x00 + s * (sw + gap), cx = x0 + sw / 2, trk = s < K_TRACKS, bus = s >= K_TRACKS && s < K_TRACKS + 2;
        const int t = trk ? s : a->track, mine = trk && t == a->track, foot = pic.y + pic.h - 18;
        int y = pic.y + 5, v, lvl = 0;
        char b[24];
        g_rrect_frame(&cv, x0, pic.y, sw, pic.h, 6, mine ? track_hue(t) : k_mix(th.bg, th.text, 12), k_mix(th.bg, 0x000000, 30));
        if (trk) { k_set_bounds(a, K_NODE_TRACK, t, (KRect){x0, foot - 2, sw, 19}); mix_strips[t] = (KRect){x0, pic.y, sw, pic.h}; }
        /* (the strip's target is its name at the foot: the pad steps strip to strip there, and up into the strip in hand's controls;
         * a touch anywhere on a strip picks its track: ui_tap) */
        for (k = 0; k < 2; k++) {   /* the inserts (a track's; a bus or the master: empty slots) */
            const int ft = trk ? a->params[t][K_PAGE_FX][k * 4] : 0;
            g_rrect_frame(&cv, x0 + 5, y, sw - 10, 15, 3, ft ? fx_accent(ft) : k_mix(th.bg, th.text, 14), th.bg);
            if (trk) g_text_box(&cv, x0 + 5, y, sw - 10, 15, GF_S, ft ? fx_name(ft) : "-", ft ? fx_accent(ft) : th.dim, 0);
            y += 18;
        }
        y += 2;
        if (trk) for (k = 0; k < 2; k++) {   /* the sends */
            const int bx = x0 + sw / 4 + k * sw / 2, on = mine && (card_wanted(a, 2 + k) || hot_param(a, 2 + k));
            knob(bx, y + 9, 9, a->params[t][K_PAGE_MIXER][2 + k], 0, on ? th.accent : th.ok, th.line, th.text);
            g_text_box(&cv, bx - 12, y + 20, 24, 12, GF_S, k ? "B2" : "B1", on ? th.accent : th.mid, 0);
            if (mine) k_set_bounds(a, K_NODE_PARAM, 2 + k, (KRect){bx - 12, y - 2, 24, 34});   /* (the strip in hand: its controls are the targets) */
        }
        y += 34;
        if (trk) {   /* the pan */
            const int on = mine && (card_wanted(a, 1) || hot_param(a, 1));
            knob(cx, y + 12, 11, a->params[t][K_PAGE_MIXER][1], 1, on ? th.accent : th.ok, th.line, th.text);
            if (mine) k_set_bounds(a, K_NODE_PARAM, 1, (KRect){cx - 14, y - 1, 28, 27});
        }
        y += 28;
        v = trk ? a->params[t][K_PAGE_MIXER][0] : bus ? a->params[0][s == K_TRACKS ? K_PAGE_BUS1 : K_PAGE_BUS2][3] : a->master;
        v = v < 0 ? 0 : v > 100 ? 100 : v;
        if (trk || bus) db_text(v, b, sizeof b);
        else snprintf(b, sizeof b, "%d", a->master);
        g_text_box(&cv, x0, y, sw, 14, GF_S, b, mine ? th.text : th.mid, 0);   /* the level, over its fader */
        y += 18;
        if (trk) { const uint32_t age = now - a->hit_ms[t]; lvl = age < 450u ? (int)((float)a->hit_v[t] * (1.f - (float)age / 450.f)) : 0; }
        mix_strip_fader(sw >= 70 ? cx + 8 : cx, y + 4, foot - 26, v, lvl, mine && (card_wanted(a, 0) || hot_param(a, 0)), trk ? track_hue(t) : th.text, sw >= 70);
        if (mine) k_set_bounds(a, K_NODE_PARAM, 0, (KRect){x0 + 4, y, sw - 8, foot - 26 - y + 4});   /* the fader: the level */
        if (trk) {   /* M S */
            const int mu = (a->mute >> t) & 1, so = (a->solo >> t) & 1, by = foot - 20, bw = (sw - 14) / 2;
            g_colored(&cv, x0 + 5, by, bw, 16, 4, mu ? 0x3D8BFF : k_mix(th.bg, th.text, 12));
            g_text_box(&cv, x0 + 5, by, bw, 16, GF_S, "M", mu ? th.ink : th.mid, 0);
            g_colored(&cv, x0 + 9 + bw, by, bw, 16, 4, so ? 0xFFD60A : k_mix(th.bg, th.text, 12));
            g_text_box(&cv, x0 + 9 + bw, by, bw, 16, GF_S, "S", so ? th.ink : th.mid, 0);
        }
        {   /* the name, at the foot: on the track's colour (the master and the buses: grey) */
            const uint32_t bar = trk ? (mine ? track_hue(t) : k_mix(th.bg, track_hue(t), 60)) : k_mix(th.bg, th.text, 20);
            g_colored(&cv, x0 + 3, foot, sw - 6, 15, 4, bar);
            if (trk) snprintf(b, sizeof b, sw >= 70 ? "%d %s" : "%d", t + 1, trk_engine(a, t));   /* (a narrow strip: the number) */
            else snprintf(b, sizeof b, "%s", bus ? (sw >= 70 ? (s == K_TRACKS ? "B1 REV" : "B2 DLY") : (s == K_TRACKS ? "B1" : "B2")) : sw >= 70 ? "MASTER" : "MST");
            g_text_box(&cv, x0 + 3, foot - 1, sw - 6, 16, GF_S, b, trk && mine ? th.ink : th.text, 0);
        }
    }
}
static void pic_mixer(KApp *a)
{
    KRect keep = pic;
    if (cv.w >= 600) { pic_mixer_wide(a); return; }   /* (the Switch: strips of their own width) */
    well(pic);   /* a dark recess: the strips stand out of it */
    pic = (KRect){keep.x + 3, keep.y + 2, keep.w - 6, keep.h - 4};
    pic_mixer_strips(a);
    pic = keep;
}

/* The FX page has two insert slots, each with three rotary controls
 * (two DSP parameters + mix). Extended parameter rows show four rotaries.
 * The accent identifies the effect, while the arc/mark identifies the value. */
static void fx_rotary(int cx, int cy, int r, int v, uint32_t hue, int lit)
{
    uint32_t arc = lit ? hue : k_mix(th.bg, hue, 55);
    uint32_t ring = k_mix(th.bg, th.text, lit ? 32 : 20);
    g_knob_face(&cv, cx, cy, r - 3, k_mix(th.bg, th.text, 18));
    g_knob(&cv, cx, cy, r, v, 0, arc, ring, arc);
}
static void pic_fx(KApp *a)
{
    int selected = 0, h = (pic.h - 2) / 2, slot;
    k_fx_item(a, a->win, &selected, 0);
    for (slot = 0; slot < K_FX_SLOTS; slot++) {
        int top = pic.y + slot * (h + 2), on = slot == selected;
        int type = fx_type(a, slot * 4), gx = pic.x + 10, gy = top + 18;
        const int algo = (a->lay & K_LAY_FX_ALGO) != 0, ext = on && a->win >= 8;   /* (ALGORITHM picks the type: four a row) */
        int cols = ext || algo ? 4 : 3, tight = cols == 4 && pic.w < 280;   /* (a narrow screen: the name small, the knobs apart) */
        int xbase = pic.x + (tight ? 66 : 88), space = pic.w - (tight ? 70 : 95), radius = (h - 30) / 3, fh = g_text_h(GF_S), ly, cy;
        uint32_t hue = fx_accent(type), ink = on ? th.text : th.dim;
        char title[4] = {'F', 'X', (char)('1' + slot), 0};
        if (radius < 8) radius = 8;
        if (tight) gx = pic.x + 6;
        if (radius > (tight ? 13 : 15)) radius = tight ? 13 : 15;
        if (space < 0) space = 0;
        ly = top + (h - (2 * fh + 2 * radius + 4)) / 2;   /* label, knob and value kept together, the stack in the middle */
        if (ly < top + 2) ly = top + 2;
        cy = ly + fh + 2 + radius;
        if (on) panel_box((KRect){pic.x, top, pic.w, h});
        else ghost_box(pic.x, top, pic.w, h);
        g_text(&cv, gx, top + 2, GF_S, title, on ? hue : th.dim);
        g_text(&cv, gx, gy + 6, tight ? GF_S : GF_M, fx_name(type), type ? ink : th.dim);   /* (no icon: the colour names the effect, and the
                                                                         * longest name, TREMOLO, fits beside the knobs) */
        if (!type) continue;
        for (int i = 0; i < cols; i++) {
            int item = ext ? a->win + i : slot * 4 + (algo ? 0 : 1) + i, v, x0, x1, cx;
            int hot;
            char value[16], shown[24];
            const char *unit, *label;
            {
                int s = -1, param = -3;
                k_fx_item(a, item, &s, &param);
                if (s != slot || param == -3 || param == -1) continue;
            }
            label = ui_item_name(a, K_PAGE_FX, item);
            if (!label[0]) continue;
            v = k_param_get(a, K_PAGE_FX, item);
            v = v < 0 ? 0 : v > 100 ? 100 : v;
            ui_item_value(a, K_PAGE_FX, item, value, sizeof value, &unit);
            snprintf(shown, sizeof shown, "%s%s", value, unit);
            x0 = xbase + space * i / cols;
            x1 = xbase + space * (i + 1) / cols;
            cx = (x0 + x1) / 2;
            hot = on && hot_param(a, item);
            g_text_box(&cv, x0, ly, x1 - x0, fh + 1,
                       GF_S, label, hot ? th.text : on ? th.mid : th.dim, 0);
            fx_rotary(cx, cy, radius, v, hue, on);
            g_text_box(&cv, x0, cy + radius + 2, x1 - x0, fh + 1,
                       GF_S, shown, hot ? th.text : on ? hue : th.dim, 0);
        }
    }
}

/* the LFO: its wave over the cycles RATE gives, shifted by PHS, faded in over FADE (as Felucca 2.0's LFO page draws it) */
static float lfo_wave(int kind, float t)
{
    float f = t - floorf(t);
    switch (kind) {
    case 0: return sinf(6.2831853f * f);
    case 1: return 1.f - 4.f * fabsf(f - .5f);
    case 2: return 2.f * f - 1.f;
    case 3: return f < .5f ? 1.f : -1.f;
    default: { float h = sinf(floorf(t) * 12.9898f) * 43758.5453f; return (h - floorf(h)) * 2.f - 1.f; }   /* sample and hold: a value a cycle */
    }
}
static void pic_lfo(KApp *a)
{
    int *P = a->params[a->track][K_PAGE_LFO], i, N = 160, gx = pic.x + 4, gy = pic.y + 6, gw = pic.w - 8, gh = pic.h - 12;
    float xy[2 * 161], cycles = 1.f + (float)P[0] / 127.f * 7.f, ph = (float)P[2] / 127.f, fade = (float)P[3] / 127.f;
    g_fill(&cv, gx, gy + gh / 2, gw, 1, th.line);
    for (i = 0; i <= N; i++) {
        float t = (float)i / (float)N, amp = fade > .02f ? (t / (fade * .9f + .02f) > 1.f ? 1.f : t / (fade * .9f + .02f)) : 1.f;
        xy[2 * i] = (float)gx + t * (float)(gw - 1);
        xy[2 * i + 1] = (float)gy + (float)gh * .5f - lfo_wave(P[1], t * cycles + ph) * amp * .85f * (float)(gh / 2);
    }
    curve_glow(xy, N + 1, 1.2f, k_mix(th.theme, 0xFFFFFF, 30));
}
/* ARP. While it plays (a note in the last two seconds): what it really plays, its last eight notes as bars by their pitch, the
 * newest at the right, lit as it sounds and fading, its name over it. Quiet: the pattern its MODE makes of a triad (the same
 * selection rules as the audio's), eight notes with GATE shown by the bar's width. */
static int arp_live_view(KApp *a)
{
    static const char *const NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int t = a->track, n = a->arp_n[t] < 8 ? a->arp_n[t] : 8, gx = pic.x + 6, gy = pic.y + 8 + 16, gw = pic.w - 12, gh = pic.h - 16 - 16, bw = gw / 8;
    const uint32_t age = now - a->arp_ms[t], hue = track_hue(t);
    int i, lo = 127, hi = 0;
    char b[8];
    if (!a->arp_n[t] || age >= 2000u || k_is_drum(a, t)) return 0;
    for (i = 0; i < n; i++) { const int p = a->arp_hist[t][(a->arp_n[t] - 1 - i) & 7]; if (p < lo) lo = p; if (p > hi) hi = p; }
    if (hi - lo < 12) { lo = (lo + hi) / 2 - 6; hi = lo + 12; }   /* (at least an octave tall: a single note is not a wall) */
    for (i = 0; i < 8; i++) {
        const int bx = gx + i * bw, back = 7 - i;   /* (the newest at the right) */
        g_sunken(&cv, bx + 1, gy, bw - 2, gh, 2, th.bg);
        if (back < n) {
            const int p = a->arp_hist[t][(a->arp_n[t] - 1 - back) & 7], bh = 4 + (gh - 4) * (p - lo) / (hi - lo);
            const int glow = back == 0 ? (age < 300u ? (int)(300u - age) * 100 / 300 : 0) : 0;
            const uint32_t col = back == 0 ? k_mix(k_mix(th.text, hue, 60), 0xFFFFFF, glow * 40 / 100) : k_mix(th.bg, th.text, 70 - back * 6);
            g_colored(&cv, bx + 1, gy + gh - bh, bw - 2, bh, 2, col);
        }
    }
    {   const int p = a->arp_hist[t][(a->arp_n[t] - 1) & 7];
        snprintf(b, sizeof b, "%s%d", NN[p % 12], p / 12 - 1);
        g_text_box(&cv, pic.x, pic.y + 4, pic.w - 8, 16, GF_M, b, age < 300u ? k_mix(th.text, hue, 50) : th.mid, 1); }
    return 1;
}
static void pic_arp(KApp *a)
{
    if (arp_live_view(a)) return;
    const int *P = a->params[a->track][K_PAGE_ARP];
    const int mode = P[0] < 0 ? 0 : P[0] > 14 ? 14 : P[0];
    const int oct = P[2] < 1 ? 1 : P[2] > 4 ? 4 : P[2];
    const int span = 3 * oct, n = 8, gx = pic.x + 6, gy = pic.y + 8;
    const int gw = pic.w - 12, gh = pic.h - 16, bw = gw / n;
    const int gate = (bw - 2) * (P[3] < 1 ? 1 : P[3] > 127 ? 127 : P[3]) / 127;
    uint32_t rng = 0x9E3779B9u;
    uint32_t walk = 0;
    int i;
    for (i = 0; i < n; i++) {
        const int bx = gx + i * bw;
        unsigned extra = 0;
        int k = k_arp_pick((unsigned)mode, (uint32_t)i, (unsigned)span, &rng, &walk, &extra);
        int width = gate < 3 ? 3 : gate;
        g_sunken(&cv, bx + 1, gy, bw - 2, gh, 2, th.bg);
        if (mode == 14) {
            int p;
            /* CHORD draws simultaneous notes as horizontal stripes. */
            for (p = 0; p < span; p++) {
                int y = gy + gh - 3 - p * (gh - 7) / span;
                g_colored(&cv, bx + 1, y, width, 2, 1, th.text);
            }
        } else if (k >= 0) {
            int bh = gh * (k + 1 + (int)extra * 3) / (span + 3);
            if (bh < 3) bh = 3;
            g_colored(&cv, bx + 1, gy + gh - bh, width, bh, 2, th.text);
        } else {
            g_colored(&cv, bx + 1, gy + gh - 3, width, 3, 1, th.dim);
        }
    }
}
/* the scale: the twelve notes as bars, those of the scale tall, the root in the accent (the scales' semitones are Felucca 2.0's) */
static void pic_scl(KApp *a)
{
    static const char *const NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    int *P = a->params[a->track][K_PAGE_SCL], i, gx = pic.x + 4, gw = pic.w - 8, bw = gw / 12, gy = pic.y + 6, gh = pic.h - 30;
    for (i = 0; i < 12; i++) {
        int note = (P[0] + i) % 12, in = (MASK[P[1]] >> i) & 1, root = i == 0, bx = gx + i * bw, bh = in ? gh : gh / 3;
        g_colored(&cv, bx + 2, gy + gh - bh, bw - 4, bh, 3, root ? th.accent : in ? th.text : th.line);
        g_text_box(&cv, bx, gy + gh + 4, bw, 15, GF_S, NN[note], root ? th.accent : in ? th.mid : th.dim, 0);
    }
}
/* the clock: the tempo large, the swing under it as the two halves of a pair of steps */
static void pic_clock(KApp *a)
{
    char b[16];
    int cx = pic.x + pic.w / 2, cy = pic.y + pic.h / 2 - 14, w, sw = a->swing, bar = 64;
    snprintf(b, sizeof b, "%d.0", a->bpm);
    w = g_text_w(GF_L, b);
    g_text(&cv, cx - w / 2, cy - g_text_h(GF_L) / 2, GF_L, b, th.text);
    g_text_box(&cv, pic.x, cy + 20, pic.w, 15, GF_S, "BPM", th.mid, 0);
    {   /* the swing: the first of two steps lengthened, the second shortened */
        int l1 = bar * (50 + sw / 2) / 100, y = cy + 48;
        g_rrect(&cv, cx - bar, y, l1 * 2 - 2, 6, 2, th.text);
        g_rrect(&cv, cx - bar + l1 * 2, y, (bar - l1) * 2, 6, 2, th.dim);
    }
}

/* SONG as the track view shows the tracks, after Logic Pro's pattern regions and Felucca 2.0's timeline: one well, the four
 * tracks as lanes (no names, no line: the regions carry the track's colour), the eight scenes left to right under a thin ruler of their
 * numbers. In a lane the scenes that play the same pattern one after the other make one region: a block in the track's colour,
 * the pattern's letter at its top left, the pattern in miniature inside it, repeated a scene at a time with a notch between
 * (a note's height for a synth, the lanes hit for a drum track). A silent scene ("-") is the empty lane with a faint line. The
 * scenes' boundaries are faint lines across the lanes. The cell in hand: its region lit, the others of the track in hand a
 * little less dimmed. */
static void song_mini(const KApp *a, int t, int pat, int x, int y, int w, int h, uint32_t ink)
{
    int i, lo = 127, hi = 0, drum = k_is_drum(a, t);
    uint16_t on = a->steps[t][pat];
    if (w < 4 || h < 3) return;
    for (i = 0; i < K_STEPS; i++)
        if ((on >> i) & 1) { int n = step_top(a, t, pat, i); if (n < lo) lo = n; if (n > hi) hi = n; }
    for (i = 0; i < K_STEPS; i++) {
        int cx = x + i * w / K_STEPS, cw = x + (i + 1) * w / K_STEPS - cx, by, bh = 2;
        if (drum) {
            int l, hits = 0;
            for (l = 0; l < K_LANES; l++) hits += (a->lane_on[t][l] >> i) & 1;   /* (the lanes are the track's, not a pattern's) */
            if (!hits) continue;
            bh = 2 + hits * (h - 2) / K_LANES;
            by = y + h - bh;
        } else {
            if (!((on >> i) & 1)) continue;
            by = hi > lo ? y + (h - 2) * (hi - step_top(a, t, pat, i)) / (hi - lo) : y + (h - 2) / 2;
        }
        g_fill(&cv, cx, by, cw > 1 ? cw - 1 : 1, bh, ink);
    }
}
static void page_song(KApp *a)
{
    int r, c, hw = 4, ruler = g_text_h(GF_S) + 2;   /* (no names, no line: the regions are in the track's colour) */
    KRect w = pic;
    int rx = w.x + hw, rw = w.w - hw - 4, top = w.y + 2 + ruler, lh = (w.y + w.h - 3 - top) / K_TRACKS;
    int foc = a->focused < a->focus_count && a->focus[a->focused].kind == K_NODE_SCENE ? a->focus[a->focused].index : -1;
    char b[8];
    well(w);
    for (c = 0; c < K_SCENES; c++) {   /* the ruler: the scenes' numbers; their boundaries faint across the lanes */
        int x0 = rx + c * rw / K_SCENES, x1 = rx + (c + 1) * rw / K_SCENES;
        snprintf(b, sizeof b, "%d", c + 1);
        g_text_box(&cv, x0, w.y + 2, x1 - x0, ruler, GF_S, b, foc >= 0 && foc % K_SCENES == c ? th.text : th.dim, 0);
        if (c) g_fill(&cv, x0, top, 1, K_TRACKS * lh, k_mix(th.bg, th.text, 10));
    }
    g_fill(&cv, w.x + 4, top - 1, w.w - 8, 1, k_mix(th.bg, th.text, 14));
    for (r = 0; r < K_TRACKS; r++) {
        int y = top + r * lh, cur = r == a->track;
        uint32_t hue = track_hue(r);
        if (r) g_fill(&cv, rx, y, rw, 1, k_mix(th.bg, th.text, 8));
        for (c = 0; c < K_SCENES; c++) {   /* each cell is a focus node; a run of one pattern is one region */
            int x0 = rx + c * rw / K_SCENES, x1 = rx + (c + 1) * rw / K_SCENES, pat = a->song[c][r];
            k_set_bounds(a, K_NODE_SCENE, r * K_SCENES + c, (KRect){x0, y, x1 - x0, lh});
            if (pat >= 4) g_fill(&cv, x0 + 3, y + lh / 2, x1 - x0 - 6, 1, k_mix(th.bg, th.text, 14));   /* silent: the empty lane */
        }
        for (c = 0; c < K_SCENES;) {
            int pat = a->song[c][r], e = c, k, lit = 0, x0, x1;
            uint32_t face, ink;
            if (pat >= 4) { c++; continue; }
            while (e + 1 < K_SCENES && a->song[e + 1][r] == pat) e++;
            for (k = c; k <= e; k++) lit |= foc == r * K_SCENES + k;
            x0 = rx + c * rw / K_SCENES + 1; x1 = rx + (e + 1) * rw / K_SCENES - 1;
            face = lit ? hue : cur ? k_mix(hue, th.bg, 30) : k_mix(hue, th.bg, 55);
            ink = lit ? th.ink : k_mix(hue, 0xFFFFFF, cur ? 55 : 35);
            g_colored(&cv, x0, y + 2, x1 - x0, lh - 4, 3, face);   /* the region */
            b[0] = (char)('A' + pat); b[1] = 0;
            g_text(&cv, x0 + 3, y + 2, GF_S, b, lit ? th.ink : k_mix(hue, 0xFFFFFF, 70));
            for (k = c; k <= e; k++) {   /* the pattern again each scene; a notch between the passes */
                int sx = rx + k * rw / K_SCENES + 3, sw = rx + (k + 1) * rw / K_SCENES - 3 - sx, my = y + 2 + g_text_h(GF_S) + 1;
                if (k > c) g_fill(&cv, rx + k * rw / K_SCENES, y + lh - 7, 1, 4, k_mix(face, 0x000000, 45));
                song_mini(a, r, pat, sx, my, sw, y + lh - 5 - my, ink);
            }
            c = e + 1;
        }
    }
}

/* the settings (HOME held), after Felucca's MENU > SYSTEM: a box of rows, the name left and its value right, the row in hand lit.
 * ALGORITHM (or a cursor) picks the row, a knob or SELECT turns it, HOME closes. */
/* SAVE (kreisel_save.h): the SONG or SOUND side's slots, a window of them around the one in hand; under them the four actions
 * the knobs arm (K1 LOAD, K2 SAVE, K3 NAME, K4 ERASE) and, armed, what OCT+ will do. Over it, while naming, the NAME screen. */
static KRect save_target;   /* where the cursor goes on SAVE: the slot in hand, or the NAME screen's letter */
static void page_save(const KApp *a)
{
    const int kind = a->save_open - 1, n = kind ? K_USER_PRESETS : K_SONG_SLOTS, sel = a->save_sel[kind];
    const int ix = whole.x + PAD, iy = whole.y + PAD, iw = whole.w - 2 * PAD, bottom = whole.y + whole.h - PAD;
    const int wide = whole.w * 2 > whole.h * 3;   /* a wide screen: the actions in a column at the right, the slots beside them */
    const int colw = wide ? 74 : 0, lw = wide ? iw - colw - 6 : iw, cardh = 30, rh = 18, top = iy + 23, prompt = 16;
    const int list_end = wide ? bottom - prompt : bottom - cardh - prompt - 2;
    const int rows = (list_end - top) / (rh + 1) < n ? (list_end - top) / (rh + 1) : n;
    int first = sel - rows / 2, i, k;
    char b[48];
    panel_box(whole);
    for (k = 0; k < 2; k++) {   /* the two sides, as tabs */
        const int tw = 64, tx = ix + 4 + k * (tw + 4);
        if (k == kind) g_colored(&cv, tx, iy, tw, 18, 5, th.sel);
        g_text_box(&cv, tx, iy, tw, 18, GF_S, k ? "SOUND" : "SONG", k == kind ? th.ink : th.mid, 0);
        save_tabs[k] = (KRect){tx, iy, tw, 18};
    }
    if (kind) snprintf(b, sizeof b, "T%d %s", a->track + 1, k_engine_at(a->sound[a->track])->name);   /* where LOAD puts a sound */
    else snprintf(b, sizeof b, "%s", a->song_name[0] ? a->song_name : "");
    g_text_box(&cv, ix + iw / 2, iy, iw / 2 - 6, 18, GF_S, b, th.mid, 1);
    if (first > n - rows) first = n - rows;
    if (first < 0) first = 0;
    menu_rows_n = 0;
    save_rows_n = 0;
    for (i = 0; i < rows; i++) {
        const int s2 = first + i, on = s2 == sel, used = k_save_used(kind, s2);
        const KRect r = {ix, top + i * (rh + 1), lw, rh};
        save_rows[save_rows_n] = r; save_row_slot[save_rows_n++] = s2;
        const uint32_t ink = on ? th.ink : used ? th.text : th.dim;
        if (on) { g_colored(&cv, r.x, r.y, r.w, r.h, 5, th.sel); save_target = r; }
        snprintf(b, sizeof b, "%d", s2 + 1);
        g_text_box(&cv, r.x + 4, r.y, 22, r.h, GF_S, b, on ? th.ink : th.mid, 1);
        g_text_box(&cv, r.x + 34, r.y, r.w - 100, r.h, GF_M, used ? (k_save_name(kind, s2)[0] ? k_save_name(kind, s2) : "(no name)") : "-", ink, -1);
        if (kind && used) {   /* a preset's engine at the right */
            const int e = k_engine_find(k_save_engine(s2));
            g_text_box(&cv, r.x + r.w - 70, r.y, 64, r.h, GF_S, e >= 0 ? k_engine_at(e)->name : "?", on ? th.ink : th.mid, 1);
        } else if (!kind && a->song_from == s2 + 1)   /* the song in hand came from here */
            g_rrect(&cv, r.x + r.w - 14, r.y + r.h / 2 - 3, 6, 6, 3, on ? th.ink : th.accent);
    }
    {   /* the actions: a card a knob, the armed one lit */
        const int used = k_save_used(kind, sel);
        const int cw = wide ? colw : (iw - 3 * 4) / 4, ch = wide ? (bottom - iy - 3 * 4) / 4 : cardh;
        for (k = 0; k < 4; k++) {
            const int act = k + 1, can = act == K_SAVE_SAVE || used, armed = a->save_act == act;
            const int cx = wide ? ix + iw - colw : ix + k * (cw + 4), cy = wide ? iy + k * (ch + 4) : bottom - cardh;
            save_cards[k] = (KRect){cx, cy, cw, ch};
            if (armed) g_colored(&cv, cx, cy, cw, ch, 5, th.theme);
            else g_rrect_frame(&cv, cx, cy, cw, ch, 5, th.edge, th.surf);
            snprintf(b, sizeof b, "K%d", k + 1);
            g_text_box(&cv, cx, cy + ch / 2 - 14, cw, 12, GF_S, b, armed ? th.ink : th.dim, 0);
            g_text_box(&cv, cx, cy + ch / 2 - 3, cw, 16, GF_S, k_save_act_name(act), armed ? th.ink : can ? th.text : th.dim, 0);
        }
        if (a->save_act) snprintf(b, sizeof b, "OCT+ %s %d   OCT- no", k_save_act_name(a->save_act), sel + 1);
        else snprintf(b, sizeof b, kind ? "a sound for track %d" : "ALGORITHM picks, a knob arms", a->track + 1);
        g_text_box(&cv, ix, list_end + 1, lw, prompt, GF_S, b, a->save_act ? th.accent : th.dim, 0);
    }
    if (a->name_open) {   /* NAME: the letters in boxes, the cursor's lit */
        const int bw = 18, gx = 2, tw = K_NAME_LEN * bw + (K_NAME_LEN - 1) * gx, px = whole.x + 8, pw = whole.w - 16, ph = 96, py = whole.y + (whole.h - ph) / 2;
        const int x0 = px + (pw - tw) / 2, y0 = py + 30;
        g_rrect_frame(&cv, px, py, pw, ph, 8, th.edge, th.bg);
        g_text_box(&cv, px, py + 6, pw, 16, GF_S, a->name_open == 1 ? "NAME, THEN SAVE" : "RENAME", th.mid, 0);
        for (i = 0; i < K_NAME_LEN; i++) {
            char c[2] = {a->name_buf[i] ? a->name_buf[i] : ' ', 0};
            const int bx = x0 + i * (bw + gx), on = i == a->name_pos;
            if (on) { g_colored(&cv, bx, y0, bw, 26, 4, th.theme); save_target = (KRect){bx, y0, bw, 26}; }
            else g_rrect_frame(&cv, bx, y0, bw, 26, 4, th.edge, th.surf);
            g_text_box(&cv, bx, y0, bw, 26, GF_M, c, on ? th.ink : th.text, 0);
        }
        g_text_box(&cv, px, y0 + 32, pw, 14, GF_S, "K1 move  K2 letter", th.dim, 0);
        g_text_box(&cv, px, y0 + 46, pw, 14, GF_S, "OCT+ write  OCT- cancel", th.accent, 0);
    }
}
/* the settings (HOME held): a modal over the page in hand, the page dimmed behind; its tabs as SAVE's, the rows of the tab in hand
 * (the name left, the value right), how to move at the foot. CLEAR ALL armed: its value in red */
static void page_settings(const KApp *a)
{
    const int bx = MARGIN + 6, by = HEAD_H + 10, bw = cv.w - 2 * (MARGIN + 6), bh = cv.h - by - 8;
    const int tab = k_setting_tab(a->settings_sel), ix = bx + 8, iw = bw - 16, top = by + 8 + 18 + 6, foot = 14;
    const uint32_t fill = 0x0A0A0C, rim = k_mix(fill, th.text, 16), hi = k_mix(fill, th.text, 14);   /* black: the box, a faint rim, the row in hand a grey */
    int i, k, n = 0, rh;
    for (i = 0; i < K_SETTINGS; i++) n += k_setting_tab(i) == tab;
    rh = (by + bh - 6 - foot - top) / (n > 4 ? n : 4) - 2;
    if (rh > 24) rh = 24;
    g_rrect_a(&cv, 0, 0, cv.w, cv.h, 0, 0x000000, 170);
    g_drop(&cv, bx, by, bw, bh, 8, 4, 90);
    g_rrect_frame(&cv, bx, by, bw, bh, 10, rim, fill);
    set_box = (KRect){bx, by, bw, bh};
    for (k = 0; k < K_SETTING_TABS; k++) {   /* the tabs */
        const int tw = 70, tx = ix + k * (tw + 4);
        set_tabs[k] = (KRect){tx, by + 8, tw, 18};
        if (k == tab) g_rrect(&cv, tx, by + 8, tw, 18, 5, hi);
        g_text_box(&cv, tx, by + 8, tw, 18, GF_S, k_setting_tab_name(k), k == tab ? th.text : th.dim, 0);
    }
    menu_rows_n = 0;
    for (i = 0; i < K_SETTINGS && i < (int)(sizeof menu_rows / sizeof menu_rows[0]); i++) menu_rows[i] = (KRect){0, 0, 0, 0};   /* (the other tab's rows: no target) */
    for (i = 0, k = 0; i < K_SETTINGS; i++) {
        KRect r;
        int sel = i == a->settings_sel;
        const char *v = k_setting_value(a, i);
        if (k_setting_tab(i) != tab) continue;
        r = (KRect){ix, top + k * (rh + 2), iw, rh};
        k++;
        if (i < (int)(sizeof menu_rows / sizeof menu_rows[0])) { menu_rows[i] = r; if (i + 1 > menu_rows_n) menu_rows_n = i + 1; }
        if (sel) g_rrect(&cv, r.x, r.y, r.w, r.h, 5, hi);
        g_text_box(&cv, r.x + 8, r.y, r.w - 16, r.h, GF_M, k_setting_name(i), sel ? th.text : th.mid, -1);   /* (the longest pair, CLEAR ALL */
        g_text_box(&cv, r.x + 8, r.y, r.w - 16, r.h, i == K_SET_ABOUT ? GF_S : GF_M, v,                       /* and AGAIN: CLEAR, fits 190 px) */
                   i == K_SET_CLEAR && a->set_ask ? th.rec : i == K_SET_ABOUT ? th.dim : sel ? th.accent : k_mix(fill, th.accent, 70), 1);
    }
    g_text_box(&cv, bx, by + bh - 6 - foot, bw, foot, GF_S, "SELECT row  ALGO tab  K turn", th.dim, 0);
}
/* the page menu on a touch screen: tiles, four across (a row of them each up / down: KApp.menu_cols), the page's icon over its name */
static void page_tiles(KApp *a)
{
    int ix = whole.x + PAD, iy = whole.y + PAD, iw = whole.w - 2 * PAD, ih = whole.h - 2 * PAD;
    const int n = k_menu_count(a), cols = n < 4 ? n : 4, rows = (n + cols - 1) / cols, gap = 4, top = iy + g_text_h(GF_S) + 8;
    const int tw = (iw - (cols - 1) * gap) / cols, big = cv.h >= 300;
    int i, th_ = (iy + ih - top - (rows - 1) * gap) / rows, isz = big ? 24 : ICON;
    const GFont f = big ? GF_M : GF_S;
    panel_box(whole);
    if (th_ > 96) th_ = 96;
    if (th_ < isz + g_text_h(f) + 10) isz = ICON;
    a->menu_cols = cols;
    g_text(&cv, ix + 8, iy + 2, GF_S, a->menu_is_hold ? "HOLD, TURN, RELEASE" : k_group_name(a->menu_group), th.mid);
    menu_rows_n = n;
    for (i = 0; i < n; i++) {
        const KRect r = {ix + (i % cols) * (tw + gap), top + (i / cols) * (th_ + gap), tw, th_};
        const int sel = i == a->menu_selected, ch = isz + 4 + g_text_h(f), cy = r.y + (r.h - ch) / 2;
        menu_rows[i] = r;
        if (sel) g_colored(&cv, r.x, r.y, r.w, r.h, 6, th.sel);
        else g_rrect_frame(&cv, r.x, r.y, r.w, r.h, 6, k_mix(th.surf, th.text, 14), k_mix(th.surf, th.text, 5));
        g_icon2(&cv, r.x + (r.w - isz) / 2, cy, isz, page_icon(k_menu_page(a, i)), k_mix(sel ? th.accent : th.surf, sel ? th.ink : th.text, 25), sel ? th.ink : th.mid);
        g_text_box(&cv, r.x + 3, cy + isz + 4, r.w - 6, g_text_h(f), f, track_page_name(a, k_menu_page(a, i)), sel ? th.ink : th.text, 0);
    }
}
static void page_menu(KApp *a)
{
    int ix = whole.x + PAD, iy = whole.y + PAD, iw = whole.w - 2 * PAD, ih = whole.h - 2 * PAD;
    int i, n = k_menu_count(a), top = iy + g_text_h(GF_S) + 8, rh = (iy + ih - top - (n - 1) * 2) / n;
    if (prof->input & K_IN_TOUCH) { page_tiles(a); return; }
    a->menu_cols = 1;
    panel_box(whole);
    if (rh > 26) rh = 26;
    g_text(&cv, ix + 8, iy + 2, GF_S,
           a->menu_is_hold ? "HOLD, TURN, RELEASE" : k_group_name(a->menu_group), th.mid);
    menu_rows_n = n;
    for (i = 0; i < n; i++) {
        KRect r = {ix, top + i * (rh + 2), iw, rh};
        int sel = i == a->menu_selected;
        menu_rows[i] = r;
        if (sel) g_colored(&cv, r.x, r.y, r.w, r.h, 5, th.sel);
        g_icon2(&cv, r.x + 10, r.y + (r.h - ICON) / 2, ICON, page_icon(k_menu_page(a, i)), k_mix(sel ? th.accent : th.surf, sel ? th.ink : th.text, 25), sel ? th.ink : th.mid);
        g_text_box(&cv, r.x + 10 + ICON + 8, r.y, r.w - 20 - ICON - 8, r.h, GF_M, track_page_name(a, k_menu_page(a, i)), sel ? th.ink : th.text, -1);
    }
}

/* -------------------------------------------------------------- cursor --- */
/* The row in hand on an engine's page: a thin frame round its four parts (the union of their bounds), quieter than the cursor's
 * corners, which still mark the one part in hand. Nothing else is dimmed. */
/* the rows of a panel: the row in hand is told by its labels' colour (sk_in_row); nothing over the panel */
static int sk_row_pulsing;
static void sk_row_frame(KApp *a) { (void)a; sk_row_pulsing = 0; }
/* Four corners that glide to the focused item. */
static int draw_cursor(const KApp *a, KCursorVisual *c)   /* 1 while it is still gliding */
{
    KRect t = a->save_open ? save_target : a->settings_open && a->settings_sel < menu_rows_n ? menu_rows[a->settings_sel] :
              a->menu_open && a->menu_selected < menu_rows_n ? menu_rows[a->menu_selected] : k_focus_rect(a);
    const float k = .28f;
    int x, y, w, h, s = 5, al = 255, fading = 0;
    if (t.w <= 0) return 0;
    if (!c->initialized) { c->x = (float)t.x; c->y = (float)t.y; c->w = (float)t.w; c->h = (float)t.h; c->initialized = 1; }
    c->x += (t.x - c->x) * k; c->y += (t.y - c->y) * k;
    c->w += (t.w - c->w) * k; c->h += (t.h - c->h) * k;
    if (cur_touch.hide && a->act_n != cur_touch.seen) cur_touch.hide = 0;   /* an input not the finger's: back at once */
    if (cur_touch.hide) {   /* touched: out in 250 ms (it still follows the focus, unseen: back where it belongs) */
        const uint32_t d = now - cur_touch.ms;
        al = d >= 250u ? 0 : 255 - (int)(d * 255u / 250u);
        fading = al > 0;
        if (!al) return 0;
    }
    x = (int)(c->x + .5f) - 1; y = (int)(c->y + .5f) - 1; w = (int)(c->w + .5f) + 2; h = (int)(c->h + .5f) + 2;
    if (al == 255) {   /* (at rest, as ever: plain fills, the FM-1's cost) */
        g_fill(&cv, x, y, s, 1, th.accent);           g_fill(&cv, x, y, 1, s, th.accent);
        g_fill(&cv, x + w - s, y, s, 1, th.accent);   g_fill(&cv, x + w - 1, y, 1, s, th.accent);
        g_fill(&cv, x, y + h - 1, s, 1, th.accent);   g_fill(&cv, x, y + h - s, 1, s, th.accent);
        g_fill(&cv, x + w - s, y + h - 1, s, 1, th.accent); g_fill(&cv, x + w - 1, y + h - s, 1, s, th.accent);
    } else {
        g_rrect_a(&cv, x, y, s, 1, 0, th.accent, al);           g_rrect_a(&cv, x, y, 1, s, 0, th.accent, al);
        g_rrect_a(&cv, x + w - s, y, s, 1, 0, th.accent, al);   g_rrect_a(&cv, x + w - 1, y, 1, s, 0, th.accent, al);
        g_rrect_a(&cv, x, y + h - 1, s, 1, 0, th.accent, al);   g_rrect_a(&cv, x, y + h - s, 1, s, 0, th.accent, al);
        g_rrect_a(&cv, x + w - s, y + h - 1, s, 1, 0, th.accent, al); g_rrect_a(&cv, x + w - 1, y + h - s, 1, s, 0, th.accent, al);
    }
    return fading || fabsf(t.x - c->x) > .3f || fabsf(t.y - c->y) > .3f || fabsf(t.w - c->w) > .3f || fabsf(t.h - c->h) > .3f;
}

/* Kreisel's primary colour is blue: the identity colour (values, gauges, selections, the surfaces' tint) is that blue on every
 * page, whatever the engine; everything derived from it follows. (The drum lanes keep their own colours.) */
static void tint_theme(const KApp *a)
{
    uint32_t hue;
    k_theme(&th, theme_id);
    hue = 0x4C8DFF;
    switch (a->page) {   /* the pages that are about the track in hand (SYNTH, the envelopes, the LFO, the song) take its colour as their tint */
    case K_PAGE_ENV1: case K_PAGE_ENV2: case K_PAGE_ENV_DEST: case K_PAGE_LFO: case K_PAGE_SONG:   /* (not SYNTH: one instrument's panel, not the track's colour) */
        hue = track_hue(a->track);
        break;
    default: break;
    }
    th.bg = 0x1C1D1F;   /* Logic's charcoal (ink stays black: it is the text on colour) */
    th.theme = hue;
    th.sel = k_mix(th.bg, hue, 80);
    th.tint = k_mix(th.bg, hue, 12);
    th.surf = k_mix(th.bg, hue, 8);
    th.raise = k_mix(th.surf, th.text, 12);
}
static int engine_panel(const KApp *a)   /* SOUND or EDIT is an engine's own panel (as ui_draw's dispatch below): it covers the picture */
{
    uint32_t u;
    if (cv.w != 240 || cv.h != 240 || k_track_missing(a, a->track) || (a->page != K_PAGE_SOUND && a->page != K_PAGE_EDIT)) return 0;
    u = k_engine_uid(a->sound[a->track]);
    return u == K_UID('K', 'A', 'N', 'L') || u == K_UID('K', 'L', 'O', 'F') || u == K_UID('K', 'T', 'R', 'I') || u == K_UID('K', 'P', 'H', 'S') ||
           u == K_UID('K', 'O', 'G', 'N') || u == K_UID('K', 'E', 'N', 'S') || u == K_UID('D', 'R', 'U', 'M');
}
static int ground_well(const KApp *a)   /* the page sits in a well over its picture (as ui_draw's switch below) */
{
    switch (a->page) {
    case K_PAGE_SOUND: case K_PAGE_EDIT: case K_PAGE_FX: case K_PAGE_MIXER: case K_PAGE_HOME: case K_PAGE_TRACKS: case K_PAGE_SONG: return 0;
    default: return !panel_page(a);
    }
}
/* a page the engine does without (k_page_unused: ORGAN's ENV and LFO): the well, and why it is empty */
static void pic_unused(KApp *a)
{
    char l1[32];
    const char *what = a->page == K_PAGE_LFO ? "LFO" : "ENV";
    snprintf(l1, sizeof l1, "This engine has no %s", what);
    g_fill(&cv, pic.x, pic.y, pic.w, pic.h, th.bg);   /* (the ground is not painted under a panel page: the last page would show) */
    if (cv.w == 240 && cv.h == 240 && !k_track_missing(a, a->track)) {   /* the FM-1: the engine's panel, as its other pages, the little screen saying so */
        KRect r;
        sk_frame(a);
        r = sk_screen(a->page == K_PAGE_LFO ? "LFO" : a->page == K_PAGE_ENV2 ? "ENV 2" : "ENV 1", 0, 0);
        g_text_box(&cv, r.x, r.y + 8, r.w, r.h - 8, GF_S, l1, k_mix(sk.lcd, SK_LCD_WAVE, 55), 0);
        return;
    }
    if (panel_page(a)) well(pic);
    g_text_box(&cv, pic.x, pic.y, pic.w, pic.h, GF_M, l1, th.text, 0);
}
void (*ui_mark)(int section);
int ui_draw(KApp *a, KCursorVisual *c, uint32_t now_ms)
{
    int busy;
    sk_row_pulsing = 0;
    now = now_ms;
    hue_app = a;
    tint_theme(a);
    busy = cards_step(a) | (a->playing != 0);   /* the beat dots move while playing */
    layout_for(a);
    {   /* the ground: charcoal, a little lighter at the top (flat: the gradients are off). Not under the picture where the page
         * covers it opaquely (a panel; a well, but for its rounded corners, which blend over the ground): a full-screen fill saved */
        const uint32_t g0 = k_mix(th.bg, 0xFFFFFF, 3), g1 = k_mix(th.bg, 0x000000, 22);
        const int panel = panel_page(a) || engine_panel(a), covered = !a->save_open && !a->settings_open && !a->menu_open && (panel || ground_well(a)), in = panel ? 0 : 8;
        if (covered) g_fill_around(&cv, 0, 0, cv.w, cv.h, pic.x + in, pic.y + in, pic.w - 2 * in, pic.h - 2 * in, g_mid(g0, g1));
        else g_vgrad(&cv, 0, 0, cv.w, cv.h, g0, g1);
    }
    if (ui_mark) ui_mark(1);
    draw_header(a);
    if (ui_mark) ui_mark(2);
    if (has_head2(a)) draw_header2(a);
    if (has_head2(a)) g_fill(&cv, MARGIN, line_y, cv.w - 2 * MARGIN, 1, th.line);   /* and one under the second header (the synth's boxes need no line) */
    menu_rows_n = 0;
    if (a->save_open) {
        page_save(a);
    } else if (a->menu_open) {
        page_menu(a);
    } else {
        if (!panel_page(a)) switch (a->page) {   /* the pictures with data in them sit in a well (not a panel page) */
        case K_PAGE_SOUND: case K_PAGE_EDIT: case K_PAGE_FX: case K_PAGE_MIXER: case K_PAGE_HOME: case K_PAGE_TRACKS: case K_PAGE_SONG: break;
        default: well(pic); break;
        }
        if (k_page_unused(a, a->page)) pic_unused(a); else
        switch (a->page) {
        case K_PAGE_HOME: pic_home(a); break;
        case K_PAGE_SONG: page_song(a); break;
        case K_PAGE_TRACKS: pic_tracks(a); break;
        case K_PAGE_STEP: pic_step(a); break;
        case K_PAGE_DRUM: pic_drum(a); break;
        case K_PAGE_ROLL: pic_roll(a); busy |= roll_moving; break;
        case K_PAGE_SOUND:   /* an engine's own view, by its id (the UI's, never the engine's code); else the vanilla one */
            {   uint32_t u = k_engine_uid(a->sound[a->track]);
                if (!switch_synth_view(a) && !wide_panel_view(a) && !(u == K_UID('K', 'A', 'N', 'L') && synth_view_kanalog(a)) && !(u == K_UID('K', 'L', 'O', 'F') && lofi_view_sel(a)) &&
                    !(u == K_UID('K', 'T', 'R', 'I') && synth_view_ktrio(a)) && !(u == K_UID('K', 'P', 'H', 'S') && synth_view_kphase(a)) &&
                    !(u == K_UID('K', 'O', 'G', 'N') && synth_view_korgan(a)) && !(u == K_UID('K', 'E', 'N', 'S') && synth_view_kensemble(a)) &&
                    !(u == K_UID('K', 'F', 'M', '2') && synth_view_kfm2(a)) &&
                    !(u == K_UID('D', 'R', 'U', 'M') && drum_view_sel(a))) pic_synth_vanilla(a);
                else sk_row_frame(a); }
            break;
        case K_PAGE_EDIT: {   /* EDIT: each engine's own view, else the vanilla one */
            uint32_t u = k_engine_uid(a->sound[a->track]);
            if (!wide_panel_view(a) && !(u == K_UID('K', 'A', 'N', 'L') && edit_view_kanalog(a)) && !(u == K_UID('K', 'L', 'O', 'F') && lofi_view_edit(a)) &&
                !(u == K_UID('K', 'T', 'R', 'I') && edit_view_ktrio(a)) && !(u == K_UID('K', 'P', 'H', 'S') && edit_view_kphase(a)) &&
                !(u == K_UID('K', 'O', 'G', 'N') && edit_view_korgan(a)) && !(u == K_UID('K', 'E', 'N', 'S') && edit_view_kensemble(a)) &&
                !(u == K_UID('K', 'F', 'M', '2') && edit_view_kfm2(a)) &&
                !(u == K_UID('D', 'R', 'U', 'M') && drum_view_edit(a))) pic_synth_vanilla(a);
            else sk_row_frame(a);
            break; }
        case K_PAGE_ENV1: if (!phase_eg_view(a) && !wide_panel_view(a) && !env_pair_view(a) && !drum_env_view(a) && !env1_view(a)) pic_env(a, 0); break;
        case K_PAGE_ENV2: if (!env2_view(a)) pic_env(a, 1); break;
        case K_PAGE_ENV_DEST: pic_levels(a, 0); break;
        case K_PAGE_MIXER: pic_mixer(a); break;
        case K_PAGE_BUS1: case K_PAGE_BUS2: pic_levels(a, 0); break;
        case K_PAGE_FX: pic_fx(a); break;
        case K_PAGE_LFO: if (!wide_panel_view(a) && !lfo_view(a)) pic_lfo(a); break;
        case K_PAGE_ARP: pic_arp(a); busy |= a->arp_n[a->track] && now - a->arp_ms[a->track] < 2100u; break;   /* (the arp playing: drawn as it plays) */
        case K_PAGE_SCL: pic_scl(a); break;
        case K_PAGE_CLOCK: pic_clock(a); break;
        default: pic_levels(a, 1); break;
        }
        if (ui_mark) ui_mark(3);
        if (a->page != K_PAGE_SOUND && a->page != K_PAGE_EDIT && !panel_page(a) && !k_page_unused(a, a->page) && !no_cards(a)) cards(a);   /* (the mixer's cards are the selected track's LEVEL, PAN and sends; SYNTH's are its rows) */
    }
    if (ui_mark) ui_mark(4);
    if (k_profile_cursor(prof)) busy |= draw_cursor(a, c);
    if (a->settings_open) page_settings(a);   /* a modal over the page */
    draw_hint(a);   /* over everything, the cursor too */
    draw_balloon(a);   /* (the others: from the top, the same box) */
    draw_save_ask(a);   /* (a menu fills its selected row, cursor or not) */
    busy |= a->group_held >= 0 || k_balloon_active(&a->balloon, now);   /* a hold waits on the clock; a popup fades, and one frame more draws it gone */
    if (!busy && (sk_row_pulsing || a->out_lv[0] || a->out_lv[1])) return 2;   /* only the row in hand breathing, or the meter falling: a slow
                                                 * animation (a frame every 100 ms will do) */
    return busy;
}
