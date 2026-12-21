/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The browser's side of the UI: the core and the canvas as WebAssembly. The page (index.html) owns the clock, the
 * panel and the pointer; this file turns them into actions and hands back the picture as RGBA. */
#include <emscripten.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "draw.h"
#include "kreisel.h"
#include "kreisel_plugin.h"
#include "kreisel_fx.h"
#include "kreisel_audio.h"
#include "kreisel_save.h"
#include "web_plugins.h"
#include "kreisel_song.h"
#include "kreisel_io.h"
#include "kreisel_link.h"
#include <string.h>

static KApp app;
static KCursorVisual cursor;
static const KProfile *prof;
static KThemeId theme = K_THEME_DARK;
static uint32_t *rgba;
static int cw, ch;

static int rgba_px;   /* (the pixels rgba holds: the canvas may be drawn at a scale, ui_draw_set_scale) */
static int start(const KProfile *p)
{
    int w, h;
    if (prof) ui_draw_shutdown();
    free(rgba);
    prof = p;
    k_profile_size(p, &w, &h);
    cw = w; ch = h;
    rgba_px = w * h;
    rgba = malloc((size_t)w * h * 4);
    cursor = (KCursorVisual){0};
    k_set_shown(&app, p->shown);
    k_set_layout(&app, k_profile_layout(p));
    {   /* a browser: room for any plugin built at 44.1 kHz */
        static const KDeviceCaps caps = {44100u, 1u << 20, 2000u, K_AUDIO_VOICES, K_NEED_FLOAT};
        k_plugin_set_caps(&caps);
        kw_official_plugins();   /* (once: the official plugins built in, web_plugins.c) */
    }
    return rgba && ui_draw_init(p, theme);
}

EMSCRIPTEN_KEEPALIVE int kw_init(int profile, int th)
{
    (void)th; theme = K_THEME_DARK;
    k_init(&app);
    k_io_midi_map(k_io_map_desk, k_io_map_desk_n);
    prof = NULL;
    return start(k_profile_at(profile < 0 || profile >= k_profile_count() ? 0 : profile));
}
/* a touch screen of any size (app.html: a phone, a tablet): w x h units, drawn at s pixels a unit (the device's pixel ratio) */
/* app.html: the whole screen is the surface's canvas (draw_surface.c), the page drawn in its box */
static int surface_on;
static const GCanvas *shown(void) { return surface_on ? ui_surface_canvas() : ui_draw_canvas(); }
static int tw, th_, ts;   /* (the touch screen as last laid out) */
static unsigned in_kinds = K_IN_TOUCH;   /* (a desktop browser, a fine pointer: also the mouse's and the keyboard's, as the Mac app) */
static int touch_screen(int w, int h, int s)
{
    int pw, ph;
    tw = w; th_ = h; ts = s;
    ui_surface_layout(w, h, &pw, &ph);
    if (!start(k_profile_custom_like("web", pw, ph, in_kinds))) return 0;
    if (s > 1) ui_draw_set_scale(s);
    surface_on = ui_surface_init(s);
    return surface_on;
}
/* app.html, before kw_init_touch: a desktop browser (a mouse, a keyboard) or not */
EMSCRIPTEN_KEEPALIVE void kw_desktop(int on)
{
    in_kinds = on ? (K_IN_TOUCH | K_IN_MOUSE | K_IN_KEYBOARD | K_IN_PAD) : K_IN_TOUCH;
    ui_surface_set_desktop(on);
}
EMSCRIPTEN_KEEPALIVE int kw_init_touch(int w, int h, int s)
{
    theme = K_THEME_DARK;
    k_init(&app);
    k_io_midi_map(k_io_map_desk, k_io_map_desk_n);   /* (Web MIDI: notes, the clock, the core's CCs, as a computer's) */
    prof = NULL;
    return touch_screen(w, h, s);
}
EMSCRIPTEN_KEEPALIVE int kw_resize_touch(int w, int h, int s) { return touch_screen(w, h, s); }   /* the window turned or resized */
/* a finger: id, phase 0 down 1 moved 2 up, in the screen's units (the surface hands the page's first one to ui_touch) */
EMSCRIPTEN_KEEPALIVE void kw_finger(int id, int phase, int x, int y, uint32_t now) { k_link_watch(&app); ui_finger(&app, id, phase, x, y, now); k_link_watch_end(&app, now); }
/* a finger on the screen, in units: phase 0 down, 1 moved, 2 up (ui_touch: a tap, a value slid) */
EMSCRIPTEN_KEEPALIVE void kw_touch(int phase, int x, int y, uint32_t now) { k_link_watch(&app); ui_touch(&app, phase, x, y, now); k_link_watch_end(&app, now); }
EMSCRIPTEN_KEEPALIVE void kw_wheel(int x, int y, int d, uint32_t now) { k_link_watch(&app); ui_wheel(&app, x, y, d, now); k_link_watch_end(&app, now); }
EMSCRIPTEN_KEEPALIVE int kw_canvas_w(void) { return shown()->pw; }   /* the canvas in pixels (the scale applied) */
EMSCRIPTEN_KEEPALIVE int kw_canvas_h(void) { return shown()->ph; }
EMSCRIPTEN_KEEPALIVE int kw_profile_count(void) { return k_profile_count(); }
EMSCRIPTEN_KEEPALIVE const char *kw_profile_name(int i) { return k_profile_at(i)->name; }
EMSCRIPTEN_KEEPALIVE int kw_profile_knobs(int i) { return k_profile_at(i)->knobs; }
EMSCRIPTEN_KEEPALIVE int kw_profile_input(int i) { return k_profile_at(i)->input; }   /* K_IN_* */
EMSCRIPTEN_KEEPALIVE int kw_set_profile(int i) { return start(k_profile_at(i)); }
EMSCRIPTEN_KEEPALIVE void kw_set_theme(int th) { (void)th; theme = K_THEME_DARK; ui_draw_set_theme(theme); }   /* (Dark only) */
EMSCRIPTEN_KEEPALIVE void kw_battery(int level, int charging) { k_set_battery(&app, level, charging); }   /* -1: none */
EMSCRIPTEN_KEEPALIVE int kw_w(void) { return cw; }
EMSCRIPTEN_KEEPALIVE int kw_h(void) { return ch; }

/* draws a frame at the page's clock; 1 while something moves or waits on the clock */
EMSCRIPTEN_KEEPALIVE int kw_frame(uint32_t now)
{
    int busy = ui_draw(&app, &cursor, now);
    if (surface_on) {
        if (ui_surface_relayout()) { touch_screen(tw, th_, ts); busy = ui_draw(&app, &cursor, now); }   /* (the drawer moved: the page's room) */
        ui_surface_frame(&app, now); busy |= 1;   /* (held buttons repeat on the clock: drawn every frame) */
    }
    k_tick(&app, now);
    return busy;
}
/* the last frame as RGBA bytes (ImageData order) */
EMSCRIPTEN_KEEPALIVE uint32_t *kw_rgba(void)
{
    const GCanvas *c = shown();
    int i, n = c->pw * c->ph;   /* (its pixels: units x the scale) */
    if (n > rgba_px) {   /* (a scaled canvas: more pixels than the units) */
        uint32_t *q = realloc(rgba, (size_t)n * 4);
        if (!q) return rgba;
        rgba = q; rgba_px = n;
    }
    for (i = 0; i < n; i++) {
        uint32_t p = c->px[i];   /* 0xAARRGGBB */
        rgba[i] = 0xff000000u | ((p & 0xff) << 16) | (p & 0xff00) | ((p >> 16) & 0xff);   /* little-endian bytes R G B A */
    }
    return rgba;
}

EMSCRIPTEN_KEEPALIVE void kw_action(int type, int a, int b, uint32_t now) { k_dispatch(&app, (KAction){(KActionType)type, a, b, now}); }
/* a touch or click on the screen, as the SDL build sends it */
EMSCRIPTEN_KEEPALIVE void kw_pointer(int x, int y, uint32_t now)
{
    ui_tap(&app, x, y, now);   /* (draw.c: the overlays, the header, a target) */
}

/* what the panel shows of the state */
EMSCRIPTEN_KEEPALIVE int kw_page(void) { return app.page; }
uint32_t track_hue(int t);   /* (draw.c) */
EMSCRIPTEN_KEEPALIVE uint32_t kw_track_hue(void) { return track_hue(app.track); }   /* the track in hand's colour, 0xRRGGBB (the page tab lit) */
EMSCRIPTEN_KEEPALIVE int kw_page_group(void)
{
    KPage p = app.page;
    return K_IS_HOME(p) ? -1 : p == K_PAGE_STEP || p == K_PAGE_DRUM || p == K_PAGE_ROLL ? K_GROUP_PATTERN : p == K_PAGE_EDIT ? K_GROUP_EDIT : p == K_PAGE_MIXER || p == K_PAGE_SONG || p == K_PAGE_BUS1 || p == K_PAGE_BUS2 ? K_GROUP_GLO : p == K_PAGE_LFO ? K_GROUP_LFO : p == K_PAGE_ARP || p == K_PAGE_SCL ? K_GROUP_ARP : p == K_PAGE_SOUND ? K_GROUP_SOUND :
           p == K_PAGE_FX ? K_GROUP_FX : K_GROUP_ENV;
}
EMSCRIPTEN_KEEPALIVE const char *kw_page_name(void) { return k_page_name(app.page); }
EMSCRIPTEN_KEEPALIVE const char *kw_label(int i) { return ui_item_name(&app, app.page, i); }   /* what card i of the page says */
EMSCRIPTEN_KEEPALIVE int kw_playing(void) { return app.playing; }
EMSCRIPTEN_KEEPALIVE int kw_recording(void) { return app.recording; }
EMSCRIPTEN_KEEPALIVE int kw_step(int i) { return k_key_lit(&app, i); }
EMSCRIPTEN_KEEPALIVE int kw_action_id(int which)   /* the action numbers, so the page does not repeat the enum */
{
    switch (which) {
    case 0: return K_ACT_FOCUS_NEXT; case 1: return K_ACT_FOCUS_PREV; case 2: return K_ACT_UP; case 3: return K_ACT_DOWN;
    case 4: return K_ACT_LEFT; case 5: return K_ACT_RIGHT; case 6: return K_ACT_ACCEPT; case 7: return K_ACT_BACK;
    case 8: return K_ACT_PLAY; case 9: return K_ACT_TRACK_DELTA; case 10: return K_ACT_VALUE_DELTA;
    case 11: return K_ACT_PARAM_DELTA; case 12: return K_ACT_PAGE_GROUP_DOWN; case 13: return K_ACT_PAGE_GROUP_UP;
    case 14: return K_ACT_PAGE_MENU; case 15: return K_ACT_SOUND_DELTA; case 16: return K_ACT_MASTER_DELTA;
    case 17: return K_ACT_OCTAVE_DELTA; case 18: return K_ACT_STEP_TOGGLE; case 19: return K_ACT_SAVE;
    case 20: return K_ACT_REC; case 21: return K_ACT_LANE_SELECT; case 22: return K_ACT_KEY;
    case 23: return K_ACT_HOME_DOWN; case 24: return K_ACT_HOME_UP; case 25: return K_ACT_SETTINGS;
    case 26: return K_ACT_SELECT_DELTA; case 27: return K_ACT_TYPE_DELTA; case 28: return K_ACT_TOOLS;
    case 29: return K_ACT_UNDO; case 30: return K_ACT_SCENE; case 31: return K_ACT_STEP_HOLD; case 32: return K_ACT_GRAB; case 33: return K_ACT_POINTER;
    default: return -1;
    }
}
EMSCRIPTEN_KEEPALIVE int kw_group_id(int which)
{
    switch (which) {
    case 0: return K_GROUP_PATTERN; case 1: return K_GROUP_GLO; case 2: return K_GROUP_SOUND;
    case 3: return K_GROUP_ENV; case 4: return K_GROUP_FX; case 5: return K_GROUP_EDIT; case 6: return K_GROUP_LFO; case 7: return K_GROUP_ARP; default: return -1;
    }
}
/* the theme's colours as 0xRRGGBB, for the page's panel: bg surf text accent mid dim line raise key edge ink */
EMSCRIPTEN_KEEPALIVE uint32_t kw_color(int i)
{
    KTheme t;
    k_theme(&t, theme);
    switch (i) {
    case 0: return t.bg; case 1: return t.surf; case 2: return t.text; case 3: return t.accent; case 4: return t.mid;
    case 5: return t.dim; case 6: return t.line; case 7: return t.raise; case 8: return t.key; case 9: return t.edge;
    case 10: return t.ink; default: return 0;
    }
}
/* the feel: 0 card open ms, 1 card close ms, 2 hold ms */
EMSCRIPTEN_KEEPALIVE void kw_feel(int which, float v)
{
    KFeel *f = ui_feel();
    if (which == 0) f->open_ms = v; else if (which == 1) f->close_ms = v; else if (which == 2) f->hold_ms = (unsigned)v;
}

/* sound: the page hands the KApp's bytes and the live notes to the audio module (kreisel_audio_web.c, in the worklet) */
EMSCRIPTEN_KEEPALIVE const uint8_t *kw_app_ptr(void) { return (const uint8_t *)&app; }
EMSCRIPTEN_KEEPALIVE int kw_app_size(void) { return (int)sizeof app; }
/* the next live note packed track << 16 | note << 8 | vel (vel 0: off), or -1 */
EMSCRIPTEN_KEEPALIVE int kw_take_note(void)
{
    KNoteEv e;
    return k_take_note(&app, &e) ? (e.track << 16) | (e.note << 8) | e.vel : -1;
}
/* the sample clock's step while playing, as the SDL build does: it is the playhead the picture shows */
EMSCRIPTEN_KEEPALIVE void kw_playhead(int step)
{
    if (app.playing && step >= 0) { app.step = step; app.beat = (step / 4) & 3; }
}

/* SAVE's store: the slots in memory here, kept by the page in localStorage (index.html). The page fills the slots it kept
 * (kw_store_slot, kw_store_put), then kw_store_start sets the store and loads the song saved last. Every write or erase is
 * told to the page (Module.kreiselStored) so it keeps the bytes. */
static uint8_t sbytes[2][K_USER_PRESETS][K_SAVE_BUF];
static int slen[2][K_USER_PRESETS], slatest = -1;
EM_JS(void, kw_js_stored, (int kind, int slot, const uint8_t *p, int n, int latest), {
    if (Module.kreiselStored) Module.kreiselStored(kind, slot, n > 0 ? HEAPU8.slice(p, p + n) : null, latest);
});
static int ws_ok(int k, int s) { return k == K_STORE_SONG ? s >= 0 && s < K_SONG_SLOTS : k == K_STORE_PRESET && s >= 0 && s < K_USER_PRESETS; }
static long ws_read(void *c, int k, int s, uint8_t *b, size_t cap)
{
    (void)c;
    if (!ws_ok(k, s)) return -1;
    if ((size_t)slen[k][s] > cap) return -1;
    memcpy(b, sbytes[k][s], (size_t)slen[k][s]);
    return slen[k][s];
}
static int ws_write(void *c, int k, int s, const uint8_t *b, size_t n)
{
    (void)c;
    if (!ws_ok(k, s) || n > K_SAVE_BUF) return -1;
    memcpy(sbytes[k][s], b, n); slen[k][s] = (int)n;
    if (k == K_STORE_SONG) slatest = s;
    kw_js_stored(k, s, sbytes[k][s], (int)n, slatest);
    return 0;
}
static int ws_erase(void *c, int k, int s)
{
    (void)c;
    if (!ws_ok(k, s)) return -1;
    slen[k][s] = 0;
    if (k == K_STORE_SONG && slatest == s) slatest = -1;
    kw_js_stored(k, s, sbytes[k][s], 0, slatest);
    return 0;
}
static int ws_latest(void *c) { (void)c; return slatest; }
static const KStore WEB_STORE = {ws_read, ws_write, ws_erase, ws_latest, 0};
EMSCRIPTEN_KEEPALIVE uint8_t *kw_store_slot(int kind, int slot) { return ws_ok(kind, slot) ? sbytes[kind][slot] : NULL; }   /* K_SAVE_BUF bytes */
EMSCRIPTEN_KEEPALIVE int kw_store_cap(void) { return K_SAVE_BUF; }
EMSCRIPTEN_KEEPALIVE void kw_store_put(int kind, int slot, int n) { if (ws_ok(kind, slot)) slen[kind][slot] = n < 0 ? 0 : n > K_SAVE_BUF ? K_SAVE_BUF : n; }
EMSCRIPTEN_KEEPALIVE int kw_store_start(int latest)   /* 0: the song saved last loaded; 1: none saved (the empty song); else why the
                                                       * one saved last was not taken (K_SONG_ERR_*: VERSION, a newer Fune's), kept */
{
    int rc;
    slatest = latest >= 0 && latest < K_SONG_SLOTS ? latest : -1;
    k_store_set(&WEB_STORE);
    rc = k_save_boot(&app);
    if (rc == 0) return 0;
    if (slatest < 0 || slen[K_STORE_SONG][slatest] <= 0) return 1;
    rc = k_song_check(sbytes[K_STORE_SONG][slatest], (size_t)slen[K_STORE_SONG][slatest]);
    return rc < 0 ? rc : K_SONG_ERR_ARG;   /* (checked whole but not taken) */
}

/* ---- plugins (plugins.html): what the running Kreisel has, and swapping a track's engine or an insert's effect ----
 * The engines are the registry's (built-ins first, then registered plugins: k_engine_count); the effects are a registry of
 * their own (type 0 NONE, 1..K_FX_BUILTINS built in, then installed ones). A slot changes only through the core's own paths,
 * so a swap here is what ALGORITHM does on the device. The audio worklet is a module of its own built with the same built-in
 * tables, so the indices in the KApp bytes mean the same there; a plugin registered here would not be registered there yet
 *. */
EMSCRIPTEN_KEEPALIVE int kw_tracks(void) { return K_TRACKS; }
EMSCRIPTEN_KEEPALIVE int kw_fx_slots(void) { return K_FX_SLOTS; }
EMSCRIPTEN_KEEPALIVE int kw_engine_count(void) { return k_engine_count(); }
EMSCRIPTEN_KEEPALIVE int kw_engine_builtin_count(void) { return K_ENGINE_COUNT; }
EMSCRIPTEN_KEEPALIVE const char *kw_engine_name(int i) { return k_engine_at(i)->name; }
EMSCRIPTEN_KEEPALIVE uint32_t kw_engine_uid(int i) { return k_engine_uid(i); }
EMSCRIPTEN_KEEPALIVE int kw_engine_kind(int i) { return i >= 0 && i < k_engine_count() ? k_plugin_at(i)->kind : -1; }   /* KPluginKind */
EMSCRIPTEN_KEEPALIVE int kw_engine_version(int i) { return i >= 0 && i < k_engine_count() ? k_plugin_at(i)->version : 0; }
EMSCRIPTEN_KEEPALIVE int kw_engine_nparams(int i) { return k_engine_at(i)->nparams; }
EMSCRIPTEN_KEEPALIVE int kw_effect_count(void) { return k_effect_count(); }   /* types 1..count (0: NONE) */
EMSCRIPTEN_KEEPALIVE int kw_effect_builtin_count(void) { return (int)K_FX_BUILTINS; }
static const KEngine *fx_desc(int type) { const KPlugin *p = k_effect_at(type); return p ? p->desc : 0; }
EMSCRIPTEN_KEEPALIVE const char *kw_effect_name(int type) { return fx_desc(type) ? fx_desc(type)->name : "NONE"; }
EMSCRIPTEN_KEEPALIVE uint32_t kw_effect_uid(int type) { return fx_desc(type) ? fx_desc(type)->uid : 0; }
EMSCRIPTEN_KEEPALIVE int kw_effect_version(int type) { return k_effect_at(type) ? k_effect_at(type)->version : 0; }
EMSCRIPTEN_KEEPALIVE int kw_effect_nparams(int type) { return fx_desc(type) ? fx_desc(type)->nparams : 0; }
EMSCRIPTEN_KEEPALIVE int kw_effect_ram(int type) { return k_effect_at(type) ? (int)k_effect_at(type)->ram : 0; }   /* bytes */
EMSCRIPTEN_KEEPALIVE int kw_effect_cost(int type) { return k_effect_at(type) ? k_effect_at(type)->cost : 0; }      /* us a block */

static int track_ok(int t) { return t >= 0 && t < K_TRACKS; }
EMSCRIPTEN_KEEPALIVE int kw_track(void) { return app.track; }
EMSCRIPTEN_KEEPALIVE int kw_track_engine(int t) { return track_ok(t) ? app.sound[t] : -1; }
EMSCRIPTEN_KEEPALIVE uint32_t kw_track_missing(int t) { return track_ok(t) ? app.missing[t].uid : 0; }   /* a saved plugin not here */
EMSCRIPTEN_KEEPALIVE const char *kw_track_preset(int t) { return track_ok(t) ? app.preset_name[t] : ""; }
EMSCRIPTEN_KEEPALIVE int kw_track_drum(int t) { return track_ok(t) ? k_is_drum(&app, t) : 0; }
/* track t onto engine e, as ALGORITHM does (k_track_engine: the engine's kept values come back); the engine it has now */
EMSCRIPTEN_KEEPALIVE int kw_set_track_engine(int t, int e)
{
    if (!track_ok(t) || e < 0 || e >= k_engine_count()) return -1;
    k_track_engine(&app, t, e);
    return app.sound[t];
}
EMSCRIPTEN_KEEPALIVE int kw_track_fx(int t, int s) { return track_ok(t) && s >= 0 && s < K_FX_SLOTS ? app.params[t][K_PAGE_FX][s * 4] : -1; }
EMSCRIPTEN_KEEPALIVE int kw_track_fx_mix(int t, int s) { return track_ok(t) && s >= 0 && s < K_FX_SLOTS ? app.params[t][K_PAGE_FX][s * 4 + 3] : 0; }
/* insert s of track t onto effect type (0: NONE), as ALGORITHM sets it on FX; the type it has now */
EMSCRIPTEN_KEEPALIVE int kw_set_track_fx(int t, int s, int type)
{
    KVal *ty;
    if (!track_ok(t) || s < 0 || s >= K_FX_SLOTS || type < 0 || type > k_effect_count()) return -1;
    ty = &app.params[t][K_PAGE_FX][s * 4];
    if (*ty != type) { *ty = type; app.preset_dirty[t] = 1; }
    return *ty;
}
/* The seam for an uploaded plugin. The browser has no loader yet (to come: a wasm side module whose kreisel_plugin() record is
 * registered here and in the worklet's module alike). Until then it says what k_plugin_register says of a kind it cannot
 * play: K_PLUG_E_KIND. */
EMSCRIPTEN_KEEPALIVE int kw_plugin_install(const uint8_t *bytes, int n) { (void)bytes; (void)n; return K_PLUG_E_KIND; }

/* ---- a desktop browser: the mouse and the keyboard, as the Mac app (platforms/sdl/input.c) ---- */
static int reset_click;   /* (the button went down with option: its drag and release do nothing) */
EMSCRIPTEN_KEEPALIVE void kw_hover(int x, int y, int down) { ui_hover(&app, x, y, down); }
/* a left button down on the page: 1 when it was taken here (the popup's row, option's reset), else the surface's finger */
static int last_click_x = -100, last_click_y = -100;
static uint32_t last_click_ms;
EMSCRIPTEN_KEEPALIVE int kw_click(int x, int y, int alt, uint32_t ms)
{
    const int dbl = (uint32_t)(ms - last_click_ms) < 400u && abs(x - last_click_x) <= 6 && abs(y - last_click_y) <= 6;
    reset_click = 0;
    last_click_x = dbl ? -100 : x; last_click_y = y; last_click_ms = ms;   /* (a third click is a first again) */
    if (app.live.page) return 0;   /* (the Live page: its pad and buttons are fingers, a mouse's too) */
    if (dbl && ui_rename_at(&app, x, y)) { reset_click = 1; return 1; }   /* (D2: a name written in place; the first click's list closes) */
    if (ui_popup_open()) { reset_click = 1; ui_popup_click(&app, x, y, ms); return 1; }
    if (dbl && ui_double(&app, x, y, ms)) { reset_click = 1; return 1; }   /* (D1, D3: a track's Sound, a value's default) */
    if (alt) { reset_click = 1; ui_reset_at(&app, x, y, ms); return 1; }
    return 0;
}
EMSCRIPTEN_KEEPALIVE int kw_click_held(void) { return reset_click; }
EMSCRIPTEN_KEEPALIVE void kw_fine(int on) { ui_set_fine(on); }   /* Shift held: drags and the wheel turn finely (D3) */
EMSCRIPTEN_KEEPALIVE int kw_hover_wheel(void) { return ui_hover_wheel(&app); }   /* (for the tests: 1 a value's edge lit, 2 a knob's ring) */
EMSCRIPTEN_KEEPALIVE int kw_track_now(void) { return app.track; }
EMSCRIPTEN_KEEPALIVE int kw_roll_selected(void) { return ui_roll_selected(&app); }   /* (the tests: ROLL's notes selected) */
EMSCRIPTEN_KEEPALIVE int kw_roll_notes(int what)   /* (the tests: the pattern in hand's notes: 0 how many, 1 the sum of their steps, 2 of their pitches, 3 of their lengths) */
{
    int i, r = 0;
    for (i = 0; i < K_ROLL_NOTES; i++) {
        const KNote *n = &app.roll[app.track][i];
        if (!n->len || (n->at >> 4) != app.pattern[app.track]) continue;
        r += what == 0 ? 1 : what == 1 ? (n->at & 15) : what == 2 ? n->note : n->len;
    }
    return r;
}
EMSCRIPTEN_KEEPALIVE int kw_roll_cell_at(int step, int note, int axis)   /* (the tests: where ROLL's cell is, -1 not in view) */
{
    extern int ui_roll_cell_xy(int step, int note, int *x, int *y);
    int x, y;
    return ui_roll_cell_xy(step, note, &x, &y) ? (axis ? y : x) : -1;
}
/* a name written in place (D2): the core's ask taken once (1), where (kw_rename_box: x y w h in units), the name now; the name given back */
static KRect ren_r;
EMSCRIPTEN_KEEPALIVE int kw_rename_take(void) { return ui_rename_take(&ren_r); }
EMSCRIPTEN_KEEPALIVE int kw_rename_box(int i) { return i == 0 ? ren_r.x : i == 1 ? ren_r.y : i == 2 ? ren_r.w : ren_r.h; }
EMSCRIPTEN_KEEPALIVE const char *kw_rename_text(void) { return ui_rename_text(&app); }
EMSCRIPTEN_KEEPALIVE void kw_rename_set(const char *name, int keep) { k_link_watch(&app); ui_rename_set(&app, name, keep, (uint32_t)emscripten_get_now()); k_link_watch_end(&app, (uint32_t)emscripten_get_now()); }
EMSCRIPTEN_KEEPALIVE const char *kw_popup_label(int i) { return ui_popup_label(i); }
EMSCRIPTEN_KEEPALIVE int kw_track_muted(int t) { return t >= 0 && t < K_TRACKS ? (app.mute >> t) & 1 : 0; }
EMSCRIPTEN_KEEPALIVE int kw_step_on(int s) { return s >= 0 && s < K_STEPS ? (app.steps[app.track][app.pattern[app.track] & 3] >> s) & 1 : 0; }   /* (the tests: STEP's step s) */
EMSCRIPTEN_KEEPALIVE void kw_clear_steps(void) { k_seq_tool(&app, K_TOOL_CLEAR, 0, 0); }   /* (the tests: the pattern in hand emptied) */
extern KRect header_preset, save_name_r;   /* (draw_header.c, draw_sheets.c: as last drawn) */
EMSCRIPTEN_KEEPALIVE int kw_name_at(int which, int axis) { const KRect r = which ? save_name_r : header_preset; return !r.w ? -1 : axis ? r.y + r.h / 2 : r.x + r.w / 2; }
/* (for the tests: where things were drawn, the centre's x (axis 0) or y (1); -1 none) */
EMSCRIPTEN_KEEPALIVE int kw_node_at(int kind, int index, int axis)   /* a focus node of the page: its kind (KNodeKind) and index */
{
    int i;
    for (i = 0; i < app.focus_count; i++) if ((int)app.focus[i].kind == kind && app.focus[i].index == index) { const KRect r = app.focus[i].bounds; return axis ? r.y + r.h / 2 : r.x + r.w / 2; }
    return -1;
}
EMSCRIPTEN_KEEPALIVE int kw_node_wide(int kind, int index)   /* 1: a card that slides sideways (wide and low) */
{
    int i;
    for (i = 0; i < app.focus_count; i++) if ((int)app.focus[i].kind == kind && app.focus[i].index == index) return app.focus[i].bounds.w >= 2 * app.focus[i].bounds.h;
    return 0;
}
EMSCRIPTEN_KEEPALIVE int kw_node_kind(int which) { return which == 0 ? K_NODE_PARAM : which == 1 ? K_NODE_TRACK : which == 2 ? K_NODE_STEP : which == 3 ? K_NODE_SOUND : -1; }
extern KRect mix_ctl[K_TRACKS][6], rows_head[K_TRACKS];   /* (draw.c, draw_seq.c: as last drawn) */
EMSCRIPTEN_KEEPALIVE int kw_mix_ctl_at(int t, int c, int axis) { if (t < 0 || t >= K_TRACKS || c < 0 || c > 5 || !mix_ctl[t][c].w) return -1; return axis ? mix_ctl[t][c].y + mix_ctl[t][c].h / 2 : mix_ctl[t][c].x + mix_ctl[t][c].w / 2; }
EMSCRIPTEN_KEEPALIVE int kw_rows_head_at(int t, int axis) { if (t < 0 || t >= K_TRACKS || !rows_head[t].w) return -1; return axis ? rows_head[t].y + rows_head[t].h / 2 : rows_head[t].x + rows_head[t].w / 2; }
EMSCRIPTEN_KEEPALIVE int kw_page_id(int which) { return which == 0 ? K_PAGE_SOUND : which == 1 ? K_PAGE_MIXER : which == 2 ? K_PAGE_TRACKS : which == 3 ? K_PAGE_SONG : -1; }
/* the Live page (Live FX): up 1, down 0, -1 as it is; the page draws what the sound shows of itself
 * (the worklet posts its KLiveScope's bytes: they are copied to kw_live_scope_ptr) */
EMSCRIPTEN_KEEPALIVE int kw_live(int on) { if (on >= 0) app.live.page = (uint8_t)(on != 0); return app.live.page; }
EMSCRIPTEN_KEEPALIVE uint8_t *kw_live_scope_ptr(void) { return (uint8_t *)&app.live.scope; }
EMSCRIPTEN_KEEPALIVE int kw_live_scope_size(void) { return (int)sizeof app.live.scope; }
EMSCRIPTEN_KEEPALIVE int kw_live_on(void) { return app.live.on; }   /* the effects playing (a bit each, LFX_*) */
/* a right click: closes what is open, else the menu for what is under the pointer (DESIGN.md 8, 9: never the tools) */
EMSCRIPTEN_KEEPALIVE void kw_right(int x, int y, uint32_t ms)
{
    if (ui_popup_open()) ui_popup_close();
    else if (app.menu_open || app.settings_open || app.tools_open || app.save_open || app.save_ask || app.name_open)
        k_dispatch(&app, (KAction){K_ACT_BACK, 0, 0, ms});
    else ui_context(&app, x, y, ms);
}

static int track_ok_(int t) { return t >= 0 && t < K_TRACKS; }
/* a page button held by a finger (GLO: the scenes' strip, SEQ: with PLAY tapped, the tap tempo; HOME: with PLAY from where it stopped, with REC the undo) */
EMSCRIPTEN_KEEPALIVE void kw_hold(int group, int down, uint32_t ms)   /* group: K_GROUP_*; -1 HOME */
{
    if (group < 0) k_dispatch(&app, (KAction){down ? K_ACT_HOME_DOWN : K_ACT_HOME_UP, 0, 0, ms});
    else k_dispatch(&app, (KAction){down ? K_ACT_PAGE_GROUP_DOWN : K_ACT_PAGE_GROUP_UP, group, 0, ms});
}
static void kw_tap(uint32_t ms)   /* one tap of the tempo: SEQ held, PLAY, SEQ let go (its page is not turned: the combo) */
{
    k_dispatch(&app, (KAction){K_ACT_PAGE_GROUP_DOWN, K_GROUP_PATTERN, 0, ms});
    k_dispatch(&app, (KAction){K_ACT_PLAY, 0, 0, ms});
    k_dispatch(&app, (KAction){K_ACT_PAGE_GROUP_UP, K_GROUP_PATTERN, 0, ms});
}
EMSCRIPTEN_KEEPALIVE int kw_group_held(void) { return app.group_held; }   /* K_GROUP_*, or -1 */
EMSCRIPTEN_KEEPALIVE int kw_locks(int step) { return step >= 0 && step < K_STEPS ? (int)k_locks_at(&app, app.track, ((app.pattern[app.track] & 3) << 4) | step, 0) : 0; }   /* (the locks a step has, for the tests) */
EMSCRIPTEN_KEEPALIVE int kw_lane_mute(int t) { return t >= 0 && t < K_TRACKS ? app.lane_mute[t] : 0; }
EMSCRIPTEN_KEEPALIVE int kw_hold_step(void) { return app.hold_step; }
EMSCRIPTEN_KEEPALIVE int kw_home_held(void) { return app.home_held; }
EMSCRIPTEN_KEEPALIVE int kw_scene_now(void) { return app.scene_now; }
EMSCRIPTEN_KEEPALIVE int kw_scene_next(void) { return app.scene_next; }
EMSCRIPTEN_KEEPALIVE int kw_song_changed(void) { return app.song_changed; }
EMSCRIPTEN_KEEPALIVE void kw_open_page(int p) { if (p >= 0 && p < K_PAGE_COUNT) k_open_page(&app, (KPage)p); }
EMSCRIPTEN_KEEPALIVE int kw_value(int page, int i) { return page >= 0 && page < K_PAGE_COUNT ? k_param_get(&app, (KPage)page, i) : 0; }   /* (a value of the track in hand, for the tests) */
EMSCRIPTEN_KEEPALIVE void kw_select_track(int t) { if (track_ok_(t)) app.track = (uint8_t)t; }
EMSCRIPTEN_KEEPALIVE int kw_tempo(void) { return app.bpm; }

/* ---- files in and out: a .fune is the bytes a slot keeps (a "KRSG" song, or a "KRSP" preset: kreisel_song.h), as the desktop's ---- */
static uint8_t xbuf[K_SAVE_BUF + 4];
EMSCRIPTEN_KEEPALIVE uint8_t *kw_xbuf(void) { return xbuf; }
EMSCRIPTEN_KEEPALIVE int kw_xcap(void) { return K_SAVE_BUF; }
EMSCRIPTEN_KEEPALIVE int kw_export(void) { return (int)k_song_save(&app, xbuf, K_SAVE_BUF); }   /* the song into xbuf: its length, 0 failed */
EMSCRIPTEN_KEEPALIVE int kw_import(int n)   /* the n bytes the page put in xbuf, opened as the desktop does (a song replaces the song, a preset goes on the track in hand): 0, else K_SONG_ERR_* and nothing changed */
{
    return n > 0 && n <= K_SAVE_BUF ? k_save_open_file(&app, xbuf, (size_t)n) : K_SONG_ERR_TRUNC;
}
/* a file dropped at (x, y) of the page (D10): a preset ("KRSP") dropped on a track goes into that track (it is taken in hand first, as a
 * click takes it); the rest as kw_import. The track it went to, -1 none (a song, or not on a track), else K_SONG_ERR_* - 100 */
EMSCRIPTEN_KEEPALIVE int kw_import_at(int n, int x, int y)
{
    const int t = n >= 4 && !memcmp(xbuf, "KRSP", 4) ? ui_track_under(&app, x, y) : -1;
    const uint32_t ms = (uint32_t)emscripten_get_now();
    int rc;
    if (t >= 0 && t < K_TRACKS && t != app.track) k_dispatch(&app, (KAction){K_ACT_TRACK_DELTA, t - app.track, 0, ms});
    rc = kw_import(n);
    return rc ? rc - 100 : t;
}
EMSCRIPTEN_KEEPALIVE int kw_preset_export(void) { return (int)k_preset_save(&app, app.track, app.preset_name[app.track], xbuf, K_SAVE_BUF); }   /* (the tests: the track in hand's sound as a preset file) */
static char xname[K_NAME_LEN + 2];
EMSCRIPTEN_KEEPALIVE int kw_parked(void) { return k_park_count(&app); }   /* tracks kept that this build does not play */
EMSCRIPTEN_KEEPALIVE const char *kw_file_name(void)   /* the song's name for a file ("" none) */
{
    snprintf(xname, sizeof xname, "%s", app.song_name);
    return xname;
}

/* ---- Web MIDI in: the page's bytes of one message (or several) to the input layer, as a computer's port (1: USB) ---- */
static uint8_t mbuf[64];
EMSCRIPTEN_KEEPALIVE uint8_t *kw_midi_buf(void) { return mbuf; }
EMSCRIPTEN_KEEPALIVE void kw_midi(int n, uint32_t ms)
{
    if (n == 3 && (mbuf[0] & 0xF0) == 0xB0 && mbuf[1] == 1) { k_mod_in(&app, mbuf[2]); return; }   /* the mod wheel (CC 1) is Mod, as the surface's strip */
    if (n > 0 && n <= (int)sizeof mbuf) k_io_midi(&app, 1, mbuf, n, ms);
}
/* the keys app.html names: a letter or a digit as itself, these for the rest */
enum { WK_UP = 1000, WK_DOWN, WK_LEFT, WK_RIGHT, WK_ENTER, WK_ESC, WK_TAB, WK_SPACE, WK_DEL, WK_PGUP, WK_PGDN, WK_PLUS, WK_MINUS, WK_MENU };
EMSCRIPTEN_KEEPALIVE void kw_hold(int group, int down, uint32_t ms);
/* the page tabs of the rail (app.html's TABS, in its order): Home Seq Sound Edit Env LFO FX Glo, each a page button (K_GROUP_*; -1 HOME) */
static int tab_group(int i)
{
    static const int8_t G[8] = {-1, K_GROUP_PATTERN, K_GROUP_SOUND, K_GROUP_EDIT, K_GROUP_ENV, K_GROUP_LFO, K_GROUP_FX, K_GROUP_GLO};
    return G[i & 7];
}
static int tab_of(KPage p)   /* the tab lit for a page; -1 none (Arp, Scale: in the list) */
{
    if (K_IS_HOME(p) || p == K_PAGE_MIXER) return 0;
    if (p == K_PAGE_STEP || p == K_PAGE_DRUM || p == K_PAGE_ROLL) return 1;
    if (p == K_PAGE_SOUND) return 2;
    if (p == K_PAGE_EDIT) return 3;
    if (p == K_PAGE_ENV1 || p == K_PAGE_ENV2 || p == K_PAGE_ENV_DEST) return 4;
    if (p == K_PAGE_LFO) return 5;
    if (p == K_PAGE_FX) return 6;
    if (p == K_PAGE_SONG || p == K_PAGE_BUS1 || p == K_PAGE_BUS2) return 7;
    return -1;
}
/* Tab / Shift+Tab (D8): the next or the previous tab, pressed as its button is (a press opens its page) */
static void tab_step(int d, uint32_t ms)
{
    const int cur = tab_of(app.page), i = cur < 0 ? (d > 0 ? 0 : 7) : (cur + d + 8) % 8, g = tab_group(i);
    kw_hold(g, 1, ms); kw_hold(g, 0, ms);
}
/* the computer's keys as a keyboard, as Logic Pro's: A W S E D F T G Y H U J K O L P ; ' (C3 to the F above at octave 0); Z X the
 * octave, C V the velocity */
static const char NOTE_KEYS[] = "awsedftgyhujkolp;'";
static int note_of(int k) { const char *p = k > 0 && k < 128 ? strchr(NOTE_KEYS, k) : NULL; return p ? 48 + (int)(p - NOTE_KEYS) + app.octave * 12 : -1; }
static int held_note[128];
/* a key down (1) or up (0); mods: 1 Cmd/Ctrl, 2 Shift, 4 Alt. 1 when it was taken (the page keeps its default otherwise) */
EMSCRIPTEN_KEEPALIVE int kw_key(int k, int down, int repeat, int mods, uint32_t ms)
{
    const int cmd = mods & 1;
    int pb = k == WK_UP ? KP_UP : k == WK_DOWN ? KP_DOWN : k == WK_LEFT ? KP_LEFT : k == WK_RIGHT ? KP_RIGHT : k == WK_ENTER ? KP_A :
             k == WK_ESC ? KP_B : k == WK_MENU ? KP_SELECT : -1;   /* (the menu key: SELECT, a tap the page list, held the menu of what is in hand) */
    if (k == WK_ESC && down && !repeat) {   /* Esc (D8): what is open closes, the topmost first */
        if (ui_tempo_open()) { ui_tempo_close(); return 1; }
        if (app.live.page) { app.live.page = 0; return 1; }
    }
    if (down && !ui_popup_open()) {   /* ROLL's selection (D6): Delete, Cmd+A, Cmd+D, the arrows (Shift: an octave), Esc (taken only where it is ROLL's) */
        const int w = k == WK_DEL && !cmd ? 0 : cmd && k == 'a' ? 1 : cmd && k == 'd' ? 2 : !cmd && k == WK_LEFT ? 3 : !cmd && k == WK_RIGHT ? 4 :
                      !cmd && k == WK_UP ? 5 : !cmd && k == WK_DOWN ? 6 : !cmd && k == WK_ESC && !repeat ? 7 : -1;
        if (w >= 0 && (repeat ? w >= 3 && w <= 6 : 1) && ui_roll_key(&app, w, (mods & 2) != 0, ms)) return 1;
    }
    if (k == WK_TAB && !cmd) {   /* Tab, Shift+Tab: the page tabs (D8); in a sheet or a list, nothing (Esc closes it first) */
        if (down && !repeat && !ui_popup_open() && !app.menu_open && !app.settings_open && !app.tools_open && !app.save_open && !app.save_ask && !app.name_open && !app.live.page)
            tab_step(mods & 2 ? -1 : 1, ms);
        return 1;
    }
    if (cmd && !(mods & 6) && k >= '1' && k <= '9') {   /* Cmd+1..9: that track (D8) */
        const int t = k - '1';
        if (down && !repeat && t < K_TRACKS && t != app.track && !ui_popup_open() && !app.menu_open && !app.settings_open && !app.tools_open && !app.save_open && !app.save_ask && !app.name_open) k_dispatch(&app, (KAction){K_ACT_TRACK_DELTA, t - app.track, 0, ms});
        return t < K_TRACKS;
    }
    if (!cmd && pb >= 0) { if (!repeat || pb <= KP_RIGHT) ui_pad(&app, pb, down, ms); return 1; }   /* (as a pad: a held arrow repeats) */
    if (!cmd && !(mods & 4) && k > 0 && k < 128 && note_of(k) >= 0 && !ui_popup_open()) {   /* a note: down, up (where it went down) */
        if (repeat) return 1;
        if (down) { const int n = note_of(k); if (n >= 0 && n < 128) { held_note[k] = n + 1; k_note_in(&app, n, ui_surface_velocity()); ui_surface_key_held(n, 1); } }
        else if (held_note[k]) { k_note_in(&app, held_note[k] - 1, 0); ui_surface_key_held(held_note[k] - 1, 0); held_note[k] = 0; }
        return 1;
    }
    if (k == '`' && !cmd) {   /* ` held: GLO held (the scenes on the letters, the strip), as the Mac app */
        if (repeat) return 1;
        k_dispatch(&app, (KAction){down ? K_ACT_PAGE_GROUP_DOWN : K_ACT_PAGE_GROUP_UP, K_GROUP_GLO, 0, ms});
        return 1;
    }
    if (!ui_popup_open() && k_io_glo_key(&app, k, down, repeat, ms)) return 1;   /* GLO held: the scenes, mutes, solos (kreisel_io.c) */
    if (!cmd && !(mods & 4) && !ui_popup_open() && !app.name_open && k_io_page_key(&app, k, down, repeat, ms)) return 1;   /* 1 .. 0 the pages, as the Mac app (the Zero's table) */
    if (!down || repeat) return 0;
    if (ui_popup_open()) { if (k == WK_ESC) ui_popup_close(); return 1; }
    if (cmd && (k == 'c' || k == 'v')) { ui_edit(&app, k == 'c' ? 0 : 1, ms); return 1; }
    if (cmd && k == 'z') { k_dispatch(&app, (KAction){mods & 2 ? K_ACT_REDO : K_ACT_UNDO, 0, 0, ms}); return 1; }   /* (D7: Cmd+Shift+Z again) */
    if (cmd && k == 's') { k_dispatch(&app, (KAction){K_ACT_SAVE, 0, 0, ms}); return 1; }
    if (cmd) return 0;
    switch (k) {
    case WK_DEL: ui_edit(&app, 2, ms); return 1;
    case WK_SPACE:
        if (mods & 2) { kw_tap(ms); return 1; }   /* Shift+Space: tap tempo (SEQ held and PLAY tapped, as the FM-1) */
        k_dispatch(&app, (KAction){K_ACT_PLAY, 0, 0, ms}); return 1;
    case '\\': k_dispatch(&app, (KAction){K_ACT_TOOLS, 0, 0, ms}); return 1;   /* (T plays a note here: the tools on the backslash) */
    case 'z': k_dispatch(&app, (KAction){K_ACT_OCTAVE_DELTA, -1, 0, ms}); return 1;
    case 'x': k_dispatch(&app, (KAction){K_ACT_OCTAVE_DELTA, 1, 0, ms}); return 1;
    case 'c': ui_surface_velocity_delta(-10); return 1;
    case 'v': ui_surface_velocity_delta(10); return 1;
    case WK_PGUP: k_dispatch(&app, (KAction){K_ACT_TRACK_DELTA, -1, 0, ms}); return 1;
    case WK_PGDN: k_dispatch(&app, (KAction){K_ACT_TRACK_DELTA, 1, 0, ms}); return 1;
    case WK_PLUS: k_dispatch(&app, (KAction){K_ACT_VALUE_DELTA, 5, 0, ms}); return 1;
    case WK_MINUS: k_dispatch(&app, (KAction){K_ACT_VALUE_DELTA, -5, 0, ms}); return 1;
    case '[': k_dispatch(&app, (KAction){K_ACT_OCTAVE_DELTA, -1, 0, ms}); return 1;   /* (the octave, as the Zero's [ ]) */
    case ']': k_dispatch(&app, (KAction){K_ACT_OCTAVE_DELTA, 1, 0, ms}); return 1;
    default: return 0;
    }
}

/* ---- the link to an FM-1 (kreisel_link.h): the page speaks its console over Web Serial; here the core's side ---- */
EM_JS(void, kw_js_link_tx, (int type, int a, int b, int track, int page), {
    if (Module.linkTx) Module.linkTx(type, a, b, track, page);
});
static void web_link_tx(KAction e, int track, int page) { kw_js_link_tx((int)e.type, e.a, e.b, track, page); }
EM_JS(void, kw_js_link_ev, (int kind, int a, int b, int track), {
    if (Module.linkEv) Module.linkEv(kind, a, b, track);
});
static void web_link_ev(int kind, int a, int b, int track) { kw_js_link_ev(kind, a, b, track); }
EMSCRIPTEN_KEEPALIVE void kw_link_on(int on) { k_link_set_tx(on ? web_link_tx : 0); k_link_set_ev_tx(on ? web_link_ev : 0); k_link_drop_notes(on); k_link_show_clear(); }
/* what was played on the FM-1 (its e lines): lit on the surface only, no sound, nothing sent (k_link_show); cleared when unlinked or resynced */
EMSCRIPTEN_KEEPALIVE void kw_link_show(int kind, int a, int b, int track) { k_link_show(kind, a, b, track); }
EMSCRIPTEN_KEEPALIVE void kw_link_show_clear(void) { k_link_show_clear(); }
EMSCRIPTEN_KEEPALIVE int kw_step_now(void) { return app.step; }
EMSCRIPTEN_KEEPALIVE int kw_link_is_on(void) { return k_link_on(); }
/* an action that came from the FM-1, in its track and page */
EMSCRIPTEN_KEEPALIVE void kw_link_apply(int type, int a, int b, int track, int page, uint32_t ms) { k_link_apply(&app, (KAction){(KActionType)type, a, b, ms}, track, page, ms); }
EMSCRIPTEN_KEEPALIVE void kw_link_event(int kind, int a, int b, int track, uint32_t ms) { k_link_event(&app, kind, a, b, track, ms); }
EMSCRIPTEN_KEEPALIVE void kw_link_release_all(uint32_t ms) { k_link_release_all(&app, ms); }
EMSCRIPTEN_KEEPALIVE int kw_link_held(void) { return k_link_held(); }
EMSCRIPTEN_KEEPALIVE int kw_midi_on(int note) { return note >= 0 && note < 128 ? app.midi_on[note] : 0; }   /* (the track + 1 a note sounds on, 0 off: for the tests) */
/* a track's sequence data alone (k_track_seq_save): its CRC (changes when it changes), the bytes, and a set loaded */
static uint8_t sqbuf[K_SEQ_BUF];
EMSCRIPTEN_KEEPALIVE uint8_t *kw_seq_buf(void) { return sqbuf; }
EMSCRIPTEN_KEEPALIVE int kw_seq_export(int t) { return (int)k_track_seq_save(&app, t, sqbuf, sizeof sqbuf); }   /* its length; 0: did not fit */
EMSCRIPTEN_KEEPALIVE int kw_seq_hash(int t)
{
    const size_t n = k_track_seq_save(&app, t, sqbuf, sizeof sqbuf);
    return n >= 2 ? (sqbuf[n - 2] | sqbuf[n - 1] << 8) : -1;
}
EMSCRIPTEN_KEEPALIVE int kw_seq_import(int t, int n) { return k_track_seq_load(&app, t, sqbuf, (size_t)n); }
/* (for the tests: edits no one-line command makes) */
EMSCRIPTEN_KEEPALIVE int kw_test_roll_add(int t, int p, int step, int note) { return k_roll_add(&app, t, p, step, note, 2, 90); }
EMSCRIPTEN_KEEPALIVE int kw_test_lane_step(int t, int lane, int step, int on) { return k_lane_step_set(&app, t, lane, step, on); }
EM_JS(void, kw_js_link_played, (int kind, int a, int b, int track), {
    if (Module.linkShow) Module.linkShow(kind, a, b, track);
});
static void web_link_played(int kind, int a, int b, int track) { kw_js_link_played(kind, a, b, track); }
EMSCRIPTEN_KEEPALIVE void kw_test_show_tx(int on) { k_link_set_show_tx(on ? web_link_played : 0); }   /* (a pretend FM-1: what it plays goes out as its e lines) */
EMSCRIPTEN_KEEPALIVE int kw_link_shown_note(int n) { return k_link_shown_note(n); }   /* (the tests: lit by the FM-1) */
EMSCRIPTEN_KEEPALIVE int kw_link_shown_lane(int l) { return k_link_shown_lane(l); }
extern KRect engine_name_r;   /* (draw_synth.c: where the engine selector's name was drawn) */
EMSCRIPTEN_KEEPALIVE int kw_sel_x(void) { return engine_name_r.x + engine_name_r.w / 2; }
EMSCRIPTEN_KEEPALIVE int kw_sel_y(void) { return engine_name_r.y + engine_name_r.h / 2; }
EMSCRIPTEN_KEEPALIVE int kw_popup_open(void) { return ui_popup_open(); }
EMSCRIPTEN_KEEPALIVE int kw_popup_row(int i, int axis) { KRect r[40]; const int n = ui_popup_rows(r, 40); return i >= 0 && i < n ? (axis ? r[i].y + r[i].h / 2 : r[i].x + r[i].w / 2) : -1; }
EMSCRIPTEN_KEEPALIVE const char *kw_tip(int x, int y) { return ui_surface_tip(&app, x, y); }   /* the tooltip under a pointer ("" none) */
EMSCRIPTEN_KEEPALIVE const char *kw_tip_named(const char *key) { const char *t = k_tip_named(key); return t ? t : ""; }
EMSCRIPTEN_KEEPALIVE void kw_open_tracker(void) { k_open_tracker(&app); }
EMSCRIPTEN_KEEPALIVE int kw_menu_count(void) { return k_menu_count(&app); }
EMSCRIPTEN_KEEPALIVE int kw_menu_is_open(void) { return app.menu_open; }   /* (for the tests) */
EMSCRIPTEN_KEEPALIVE int kw_rows_view(void) { return app.rows_view; }
EMSCRIPTEN_KEEPALIVE int kw_bend(int t) { return t >= 0 && t < K_TRACKS ? app.bend[t] : 0; }   /* (for the tests) */
EMSCRIPTEN_KEEPALIVE int kw_link_crc(void) { return (int)k_link_crc(&app); }
EMSCRIPTEN_KEEPALIVE int kw_link_proto(void) { return K_LINK_PROTO; }
EMSCRIPTEN_KEEPALIVE int kw_link_acts(void) { return (int)K_ACT_COUNT; }
EMSCRIPTEN_KEEPALIVE int kw_link_format(void) { return K_SONG_FORMAT; }
EMSCRIPTEN_KEEPALIVE int kw_link_tracks(void) { return K_TRACKS; }
/* the FM-1's song (n bytes in xbuf) as this screen's: the page, the track in hand and whether it plays stay as they were (a song loaded
 * resets them), the step comes from the device (kw_link_beat). 0, else K_SONG_ERR_* and nothing changed */
EMSCRIPTEN_KEEPALIVE int kw_link_songload(int n)
{
    const int t = app.track, pg = app.page, playing = app.playing;
    int rc;
    if (n <= 0 || n > K_SAVE_BUF) return K_SONG_ERR_TRUNC;
    rc = k_song_load(&app, xbuf, (size_t)n);
    if (rc == K_SONG_OK) {
        app.track = t;
        k_open_page(&app, (KPage)pg);
        app.playing = playing;
    }
    return rc;
}
/* the FM-1's step and transport: the playhead the picture shows */
EMSCRIPTEN_KEEPALIVE void kw_link_beat(int step, int playing, uint32_t ms)
{
    if (playing != app.playing) k_link_apply(&app, (KAction){K_ACT_PLAY, 0, 0, ms}, app.track, app.page, ms);
    if (app.playing && step >= 0) { app.step = step; app.beat = (step / 4) & 3; }
}
