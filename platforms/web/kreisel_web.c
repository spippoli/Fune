/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The browser's side of the UI: the core and the canvas as WebAssembly. The page (index.html) owns the clock, the
 * panel and the pointer; this file turns them into actions and hands back the picture as RGBA. */
#include <emscripten.h>
#include <stdint.h>
#include <stdlib.h>
#include "draw.h"
#include "kreisel.h"
#include "kreisel_plugin.h"
#include "kreisel_audio.h"
#include "kreisel_save.h"
#include <string.h>

static KApp app;
static KCursorVisual cursor;
static const KProfile *prof;
static KThemeId theme = K_THEME_DARK;
static uint32_t *rgba;
static int cw, ch;

static int start(const KProfile *p)
{
    int w, h;
    if (prof) ui_draw_shutdown();
    free(rgba);
    prof = p;
    k_profile_size(p, &w, &h);
    cw = w; ch = h;
    rgba = malloc((size_t)w * h * 4);
    cursor = (KCursorVisual){0};
    k_set_shown(&app, p->shown);
    k_set_layout(&app, k_profile_layout(p));
    {   /* a browser: room for any plugin built at 44.1 kHz */
        static const KDeviceCaps caps = {44100u, 1u << 20, 2000u, K_AUDIO_VOICES, K_NEED_FLOAT};
        k_plugin_set_caps(&caps);
    }
    return rgba && ui_draw_init(p, theme);
}

EMSCRIPTEN_KEEPALIVE int kw_init(int profile, int th)
{
    (void)th; theme = K_THEME_DARK;
    k_init(&app);
    prof = NULL;
    return start(k_profile_at(profile < 0 || profile >= k_profile_count() ? 0 : profile));
}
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
    k_tick(&app, now);
    return busy;
}
/* the last frame as RGBA bytes (ImageData order) */
EMSCRIPTEN_KEEPALIVE uint32_t *kw_rgba(void)
{
    const GCanvas *c = ui_draw_canvas();
    int i, n = c->w * c->h;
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
EMSCRIPTEN_KEEPALIVE int kw_page_group(void)
{
    KPage p = app.page;
    return K_IS_HOME(p) ? -1 : p == K_PAGE_STEP || p == K_PAGE_DRUM || p == K_PAGE_ROLL || p == K_PAGE_CLOCK ? K_GROUP_PATTERN : p == K_PAGE_EDIT ? K_GROUP_EDIT : p == K_PAGE_MIXER || p == K_PAGE_SONG || p == K_PAGE_BUS1 || p == K_PAGE_BUS2 ? K_GROUP_GLO : p == K_PAGE_LFO ? K_GROUP_LFO : p == K_PAGE_ARP || p == K_PAGE_SCL ? K_GROUP_ARP : p == K_PAGE_SOUND ? K_GROUP_SOUND :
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
    case 26: return K_ACT_SELECT_DELTA; case 27: return K_ACT_TYPE_DELTA;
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
EMSCRIPTEN_KEEPALIVE int kw_store_start(int latest)   /* 0: the song saved last loaded */
{
    slatest = latest >= 0 && latest < K_SONG_SLOTS ? latest : -1;
    k_store_set(&WEB_STORE);
    return k_save_boot(&app);
}
