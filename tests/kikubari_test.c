/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The considerate touches (K2..K13): what each shows, when, and how it can be undone, through the
 * core's own inputs and k_tick, on a store in memory. */
#include "kreisel.h"
#include "kreisel_engine.h"
#include "kreisel_save.h"
#include "kreisel_song.h"
#include "kreisel_plugin_ui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t mem[2][K_USER_PRESETS][K_SAVE_BUF];
static long len[2][K_USER_PRESETS];
static int writes;
static long m_read(void *c, int k, int s, uint8_t *b, size_t cap) { (void)c; if (len[k][s] > (long)cap) return -1; memcpy(b, mem[k][s], (size_t)len[k][s]); return len[k][s]; }
static int m_write(void *c, int k, int s, const uint8_t *b, size_t n) { (void)c; memcpy(mem[k][s], b, n); len[k][s] = (long)n; writes++; return 0; }
static int m_erase(void *c, int k, int s) { (void)c; len[k][s] = 0; return 0; }
static const KStore STORE = {m_read, m_write, m_erase, 0, 0, 0, 0};

static uint32_t now = 1000;
static void act(KApp *a, KActionType t, int x, int y) { k_dispatch(a, (KAction){t, x, y, now += 10}); }
static void tick(KApp *a, uint32_t ms) { now += ms; k_tick(a, now); }
static KApp app;

/* K2: SAVE's Save while playing waits for the stop (nothing written while it plays), is written once stopped, says Saved; SAVE
 * again before the stop lets it go. K3: the song's dot: off when loaded or saved, on after a change, off again when the change is
 * undone by hand (the fingerprint is the song's bytes) */
static void k2_k3(void)
{
    KApp *a = &app;
    int w0, oldbpm;
    k_init(a);
    tick(a, 10);
    assert(!a->song_changed);
    oldbpm = a->bpm;
    a->bpm = oldbpm + 1;   /* (any change to the song: its bytes differ) */
    tick(a, 600);
    assert(a->song_changed);
    a->bpm = oldbpm;
    tick(a, 600);
    assert(!a->song_changed);   /* (changed back: nothing to lose) */
    a->bpm = oldbpm + 2; tick(a, 600); assert(a->song_changed);
    /* SAVE while playing: queued */
    act(a, K_ACT_PLAY, 0, 0); assert(a->playing);
    act(a, K_ACT_SAVE, 0, 0); assert(a->save_open == 1);
    a->save_sel[0] = 4;
    act(a, K_ACT_SAVE, 0, 0);   /* (SAVE: the menu on Save) */
    assert(a->save_act == K_SAVE_SAVE);
    w0 = writes;
    act(a, K_ACT_SAVE, 0, 0);
    assert(a->save_wait == 1 + K_STORE_SONG && a->save_wait_slot == 4 && !a->save_open);
    assert(a->balloon.kind == K_BALLOON_SAVE_WAIT);
    tick(a, 2000); assert(writes == w0 && a->save_wait);   /* (playing: not yet) */
    act(a, K_ACT_PLAY, 0, 0); assert(!a->playing);
    tick(a, 100); assert(writes == w0 && a->save_wait);   /* (just stopped: the tails heard out first) */
    tick(a, 300);
    assert(writes == w0 + 1 && !a->save_wait && len[K_STORE_SONG][4] > 0);
    assert(a->balloon.kind == K_BALLOON_SAVED && a->song_from == 5);
    tick(a, 10); assert(!a->song_changed);   /* (saved: the dot gone) */
    /* queued, then SAVE again: let go, nothing written at the stop */
    a->bpm++;
    act(a, K_ACT_PLAY, 0, 0);
    act(a, K_ACT_SAVE, 0, 0); act(a, K_ACT_SAVE, 0, 0);   /* (slot 5 in hand: the menu on Save) */
    while (a->save_act != K_SAVE_SAVE) act(a, K_ACT_FOCUS_NEXT, 0, 0);
    act(a, K_ACT_SAVE, 0, 0); assert(a->save_wait);
    act(a, K_ACT_SAVE, 0, 0); assert(!a->save_wait && !a->save_open && a->balloon.kind == K_BALLOON_SAVE_OFF);
    w0 = writes;
    act(a, K_ACT_PLAY, 0, 0); tick(a, 1000); assert(writes == w0);
    tick(a, 600); assert(a->song_changed);
    /* a load: the dot gone (what was loaded is what is kept) */
    assert(k_save_load(a, 4) == 0); tick(a, 10); assert(!a->song_changed);
    /* the quick preset save on a synth page while playing: queued for the stop, written over the slot under its name */
    k_open_page(a, K_PAGE_SOUND);
    act(a, K_ACT_SAVE, 0, 0); act(a, K_ACT_SAVE, 0, 0); assert(a->save_open == 2);   /* (no preset in hand: the overlay's SOUND side) */
    act(a, K_ACT_SAVE, 0, 0);
    assert(len[K_STORE_PRESET][0] > 0 && a->preset_slot[0] == 0);
    a->params[0][K_PAGE_SOUND][4] ^= 7; a->preset_dirty[0] = 1;
    act(a, K_ACT_PLAY, 0, 0);
    act(a, K_ACT_SAVE, 0, 0); assert(a->save_ask);
    w0 = writes;
    act(a, K_ACT_SAVE, 0, 0); assert(a->save_wait == 1 + K_STORE_PRESET && writes == w0);
    act(a, K_ACT_PLAY, 0, 0); tick(a, 400);
    assert(writes == w0 + 1 && !a->preset_dirty[0] && a->balloon.kind == K_BALLOON_SAVED);
}

/* K4: REC armed with Count-in: the balloon is the count's (the ring) for the bar counted in, its steps and beats counting down by
 * the clock; gone when the bar starts, or at once on a stop. Without Count-in: no ring */
static void k4(void)
{
    KApp *a = &app;
    int bt, left;
    k_init(a); now = 50000; tick(a, 0);
    a->set_v[K_SET_COUNT] = 1; a->recording = 1; a->bpm = 120;   /* (a bar: 2000 ms, a 16th 125 ms) */
    act(a, K_ACT_PLAY, 0, 0); assert(a->count_in);
    tick(a, 10);
    assert(a->balloon.kind == K_BALLOON_COUNT);
    left = k_bar_left(a, &bt); assert(left == 16 && bt == 4);
    tick(a, 1000); left = k_bar_left(a, &bt); assert(a->balloon.kind == K_BALLOON_COUNT && left == 8 && bt == 2);
    tick(a, 900); left = k_bar_left(a, &bt); assert(left == 1 && bt == 1);
    tick(a, 200); assert(!a->count_in && a->balloon.kind != K_BALLOON_COUNT);   /* (the bar began: no ring) */
    act(a, K_ACT_PLAY, 0, 0); act(a, K_ACT_PLAY, 0, 0); tick(a, 10); assert(a->balloon.kind == K_BALLOON_COUNT);
    act(a, K_ACT_PLAY, 0, 0); tick(a, 10); assert(a->balloon.kind != K_BALLOON_COUNT);   /* (stopped in the count: gone at once) */
    a->set_v[K_SET_COUNT] = 0;
    act(a, K_ACT_PLAY, 0, 0); tick(a, 10); assert(!a->count_in && a->balloon.kind != K_BALLOON_COUNT);
}

/* K5: a live recording pass is one undo step: HOME + REC puts the track's notes (and a drum track's lanes) back as they were
 * before the pass; REC's LED is dim while it can be undone, dark after; a tool after it takes the undo (the LED dark) */
static int notes_of(const KApp *a, int t) { int i, n = 0; for (i = 0; i < K_ROLL_NOTES; i++) n += a->roll[t][i].len != 0; return n; }
static void undo_keys(KApp *a) { act(a, K_ACT_HOME_DOWN, 0, 0); act(a, K_ACT_REC, 0, 0); act(a, K_ACT_HOME_UP, 0, 0); }
static void k5(void)
{
    KApp *a = &app;
    int n0, d;
    uint16_t lanes0[K_LANES];
    k_init(a); now = 90000; tick(a, 0);
    k_roll_add(a, 0, 0, 0, 60, 1, 100); n0 = notes_of(a, 0);
    assert(k_rec_led_level(a, now) < 0);
    act(a, K_ACT_REC, 0, 0); act(a, K_ACT_PLAY, 0, 0);
    tick(a, 130); k_note_in(a, 64, 100); k_note_in(a, 64, 0);
    tick(a, 260); k_note_in(a, 67, 100); k_note_in(a, 67, 0);
    tick(a, 300);
    assert(notes_of(a, 0) > n0);
    assert(k_rec_led_level(a, now) < 0);   /* (armed: the panel's own light) */
    act(a, K_ACT_REC, 0, 0); tick(a, 10);
    assert(a->undo_rec && !a->rec_pass && k_rec_led_level(a, now) == 16);   /* (the take over: dim) */
    undo_keys(a);
    assert(notes_of(a, 0) == n0 && k_rec_led_level(a, now) < 0);   /* (the whole pass, back) */
    act(a, K_ACT_REDO, 0, 0); assert(notes_of(a, 0) > n0);   /* (forward: redone; D7) */
    undo_keys(a); assert(notes_of(a, 0) == n0);
    /* a drum track's lanes: the hits of a pass go too */
    for (d = 0; d < k_engine_count() && !k_engine_at(d)->drum; d++) ;
    k_track_engine(a, 1, d); a->track = 1;
    memcpy(lanes0, a->lane_on[1], sizeof lanes0);
    act(a, K_ACT_REC, 0, 0); tick(a, 130);
    k_lane_hit(a, 0, 100); tick(a, 250); k_lane_hit(a, 2, 100); tick(a, 10);
    assert(memcmp(lanes0, a->lane_on[1], sizeof lanes0) != 0);
    act(a, K_ACT_PLAY, 0, 0); tick(a, 10);   /* (stopped: the pass over too) */
    assert(!a->rec_pass && k_rec_led_level(a, now) < 0);   /* (still armed) */
    act(a, K_ACT_REC, 0, 0); assert(k_rec_led_level(a, now) == 16);
    undo_keys(a); assert(memcmp(lanes0, a->lane_on[1], sizeof lanes0) == 0);
    /* a second pass: only it goes */
    act(a, K_ACT_REC, 0, 0); act(a, K_ACT_PLAY, 0, 0); tick(a, 130); k_lane_hit(a, 5, 100); tick(a, 10);
    act(a, K_ACT_REC, 0, 0); act(a, K_ACT_PLAY, 0, 0); tick(a, 10);
    undo_keys(a); assert(memcmp(lanes0, a->lane_on[1], sizeof lanes0) == 0);
    /* a tool after the take: the undo is the tool's (the LED dark) */
    act(a, K_ACT_REC, 0, 0); act(a, K_ACT_PLAY, 0, 0); tick(a, 130); k_lane_hit(a, 5, 100); tick(a, 10);
    act(a, K_ACT_REC, 0, 0); act(a, K_ACT_PLAY, 0, 0); tick(a, 10);
    assert(k_rec_led_level(a, now) == 16);
    k_seq_tool(a, K_TOOL_SHIFT, 1, 0);
    assert(k_rec_led_level(a, now) < 0);
}

/* K6: the ghost mark: a knob turned keeps where it stood before the touch (not the preset's value) while the turns go on within
 * K_GHOST_MS; it goes after that, or when the value is back there; a later touch begins from where it then stands; another page
 * or track: none */
static void k6(void)
{
    KApp *a = &app;
    int v0, v1;
    k_init(a); now = 120000; tick(a, 0);
    k_open_page(a, K_PAGE_MIXER);
    v0 = k_param_get(a, K_PAGE_MIXER, 0);
    assert(k_ghost(a, 0, now) < 0);
    k_knob_turn(a, 0, -3); tick(a, 200); k_knob_turn(a, 0, -3); tick(a, 200);
    v1 = k_param_get(a, K_PAGE_MIXER, 0);
    assert(v1 != v0 && k_ghost(a, 0, now) == v0);   /* (the start of the touch, not the value one turn ago) */
    tick(a, K_GHOST_MS - 300); assert(k_ghost(a, 0, now) == v0);
    tick(a, 200); assert(k_ghost(a, 0, now) < 0);   /* (let go a while: gone) */
    k_knob_turn(a, 0, 4); tick(a, 10);
    assert(k_ghost(a, 0, now) == v1);   /* (a new touch: from where it stood then) */
    k_param_set(a, K_PAGE_MIXER, 0, v1); a->touched |= 1u; a->touch_ms[0] = now;   /* (put back by hand: a pointer's drag, as the knobs speed up) */
    assert(k_ghost(a, 0, now) < 0);   /* (back where it was: nothing to show) */
    k_knob_turn(a, 0, 4); tick(a, 10); assert(k_ghost(a, 0, now) == v1);
    a->track = 1; assert(k_ghost(a, 0, now) < 0); a->track = 0;   /* (another track's fader: none) */
    k_open_page(a, K_PAGE_SOUND); assert(k_ghost(a, 0, now) < 0);
}

/* K8: the notes left counted over the track's four patterns; the last one taken, the next refused: -1 and the balloon FULL, each
 * refusal shaking anew; a note on a place already held is no new note (it fits) */
static void k8(void)
{
    KApp *a = &app;
    int q, n;
    k_init(a); now = 150000; tick(a, 0);
    n = k_roll_left(a, 0);
    assert(n == K_ROLL_NOTES - 4);   /* (k_init's pulse: four notes) */
    for (q = 0; q < n; q++) assert(k_roll_add(a, 0, q / 16 % 4, q % 16, 61, 1, 90) >= 0);
    assert(k_roll_left(a, 0) == 0 && k_roll_left(a, 1) == K_ROLL_NOTES);
    assert(a->balloon.kind != K_BALLOON_FULL);
    assert(k_roll_add(a, 0, 0, 0, 61, 2, 100) >= 0 && a->balloon.kind != K_BALLOON_FULL);   /* (the same place: changed, no new note) */
    tick(a, 10);
    assert(k_roll_add(a, 0, 0, 0, 62, 1, 90) == -1 && a->balloon.kind == K_BALLOON_FULL && a->balloon.in_ms == now);
    tick(a, 100); n = (int)now;
    assert(k_roll_add(a, 0, 0, 1, 62, 1, 90) == -1 && a->balloon.in_ms == (uint32_t)n);   /* (again: the shake begins again) */
    k_roll_remove(a, 0, 5); assert(k_roll_left(a, 0) == 1);
}

/* K9: the battery low as the header has it: known, 1 or 0 of 4, not on USB power */
static void k9(void)
{
    KApp *a = &app;
    k_init(a);
    assert(!k_battery_low(a));   /* (unknown: a desktop) */
    k_set_battery(a, 4, 0); assert(!k_battery_low(a));
    k_set_battery(a, 1, 0); assert(k_battery_low(a));
    k_set_battery(a, 0, 1); assert(!k_battery_low(a));   /* (on USB: not) */
    k_set_battery(a, 0, 0); assert(k_battery_low(a));
}

/* K10: PRESETS over a changed preset still refuses once (it shakes); the second detent lets the changes go, and one UNDO (HOME +
 * REC) brings the whole sound back with its '*' and which preset it was; UNDO again: the preset it turned to */
static void k10(void)
{
    KApp *a = &app;
    int v, f1;
    char nm[K_NAME_LEN + 1];
    assert(k_preset_max_size() <= sizeof a->undo_preset);
    k_init(a); now = 180000; tick(a, 0);
    k_open_page(a, K_PAGE_SOUND);
    assert(k_factory_apply(a, 0, 0) == 0 && a->factory[0] == 0);
    memcpy(nm, a->preset_name[0], sizeof nm);
    a->win = 4; k_knob_turn(a, 1, -20); tick(a, 10);
    v = k_param_get(a, K_PAGE_SOUND, 5);
    a->params[0][K_PAGE_ENV1][1] = 77;   /* (an envelope's value too: the whole sound) */
    assert(a->preset_dirty[0]);
    act(a, K_ACT_SOUND_DELTA, 1, 0); assert(a->balloon.kind == K_BALLOON_DIRTY && a->factory[0] == 0);   /* (refused: it shakes) */
    tick(a, 400);
    act(a, K_ACT_SOUND_DELTA, 1, 0); assert(a->factory[0] != 0 || a->preset_slot[0] >= 0);   /* (let go: the next one) */
    f1 = a->factory[0];
    assert(!a->preset_dirty[0] && a->undo_kind == 6);
    undo_keys(a);
    assert(a->factory[0] == 0 && a->preset_dirty[0] && !strcmp(a->preset_name[0], nm));
    assert(k_param_get(a, K_PAGE_SOUND, 5) == v && a->params[0][K_PAGE_ENV1][1] == 77);
    act(a, K_ACT_REDO, 0, 0);   /* (forward: the preset it had turned to; D7) */
    assert(a->factory[0] == f1 && !a->preset_dirty[0]);
    undo_keys(a); assert(a->factory[0] == 0 && k_param_get(a, K_PAGE_SOUND, 5) == v);
}

/* K11: HOME held with an undo there: REC blinks (on, then off 0.3 s later); without one, or HOME let go: not */
static void k11(void)
{
    KApp *a = &app;
    k_init(a); now = 210000; tick(a, 0);
    act(a, K_ACT_HOME_DOWN, 0, 0); assert(k_rec_led_level(a, 600) < 0);   /* (nothing to undo) */
    act(a, K_ACT_HOME_UP, 0, 0);
    k_seq_tool(a, K_TOOL_SHIFT, 1, 0); assert(k_undo_ready(a));
    assert(k_rec_led_level(a, 600) < 0);   /* (HOME not held) */
    act(a, K_ACT_HOME_DOWN, 0, 0);
    assert(k_rec_led_level(a, 600) == 64 && k_rec_led_level(a, 900) == 0 && k_rec_led_level(a, 1200) == 64);
    act(a, K_ACT_REC, 0, 0); assert(k_rec_led_level(a, 600) < 0);   /* (undone, nothing older: dark; D7) */
    act(a, K_ACT_REDO, 0, 0); assert(k_rec_led_level(a, 600) == 64);   /* (forward again: something to undo, it blinks) */
    act(a, K_ACT_HOME_UP, 0, 0); assert(k_rec_led_level(a, 600) < 0);
}

/* K12: a page key held K_STRIP_MS: GLO its strip (as before), FX Live FX's; the others raise no strip (a held key's SELECT raises its
 * group's picker, k_dispatch; SEL has one page: nothing to pick) */
static void k12(void)
{
    KApp *a = &app;
    k_init(a); now = 240000; tick(a, 0);
    k_open_page(a, K_PAGE_HOME);
    act(a, K_ACT_PAGE_GROUP_DOWN, K_GROUP_FX, 0);
    assert(k_strip_rise(a, now + 100) == 0 && k_strip_rise(a, now + K_STRIP_MS + 200) == 256);
    act(a, K_ACT_PAGE_GROUP_UP, K_GROUP_FX, 0);
    act(a, K_ACT_PAGE_GROUP_DOWN, K_GROUP_SOUND, 0); assert(k_strip_rise(a, now + 1000) == 0);
    act(a, K_ACT_SELECT_DELTA, 1, 0); assert(!a->tools_open && !a->menu_open);   /* (SEL: one page: no picker, no tools) */
    act(a, K_ACT_PAGE_GROUP_UP, K_GROUP_SOUND, 0);
    act(a, K_ACT_PAGE_GROUP_DOWN, K_GROUP_ENV, 0); assert(k_strip_rise(a, now + 1000) == 0);
    act(a, K_ACT_SELECT_DELTA, 1, 0); assert(a->menu_open && a->menu_is_hold && !a->tools_open && k_strip_rise(a, now + 1000) == 0);   /* (ENV: its picker) */
    act(a, K_ACT_PAGE_GROUP_UP, K_GROUP_ENV, 0);
    act(a, K_ACT_PAGE_GROUP_DOWN, K_GROUP_GLO, 0); assert(k_strip_rise(a, now + 1000) == 256);
}

/* K13: every built-in engine but DRUM has a face (Formant too), read only through k_engine_tile; each draws inside its frame, a few
 * dozen calls, whatever its values (their ends, the middle) and the level; DRUM keeps its notes */
static int calls, outside;
static void t_fill(const KDraw *g, int x, int y, int w, int h, int c) { calls++; (void)c; if (x < 0 || y < 0 || x + w > g->w || y + h > g->h || w < 0 || h < 0) outside++; }
static void t_line(const KDraw *g, int x0, int y0, int x1, int y1, int c) { calls++; (void)c; if (x0 < 0 || y0 < 0 || x1 < 0 || y1 < 0 || x0 >= g->w || x1 >= g->w || y0 >= g->h || y1 >= g->h) outside++; }
static void k13(void)
{
    static const int SZ[3][2] = {{164, 47}, {128, 21}, {40, 12}};   /* (the FM-1's region, the Zero's, a small one) */
    int e, faces = 0, k, lv, z;
    for (e = 0; e < K_ENGINE_COUNT; e++) {
        void (*face)(const KDraw *, const int16_t *, int, int) = k_engine_tile(e);
        const KEngine *d = &K_ENGINE[e];
        if (d->drum) { assert(!face); continue; }
        assert(face);   /* (Retro Phase Trio Lofi Organ Digital Formant) */
        faces++;
        for (z = 0; z < 3; z++) for (k = 0; k < 3; k++) for (lv = 0; lv <= 100; lv += 50) {
            int16_t v[K_ENGINE_PARAMS];
            KDraw g = {sizeof(KDraw), 1, (int16_t)SZ[z][0], (int16_t)SZ[z][1], 0, 1, 10, t_fill, t_line, 0, 0, 0, 0};
            int i;
            for (i = 0; i < d->nparams; i++) v[i] = (int16_t)(k == 0 ? d->edit[i].min : k == 1 ? d->edit[i].max : (d->edit[i].min + d->edit[i].max) / 2);
            calls = 0; outside = 0;
            face(&g, v, d->nparams, lv);
            assert(outside == 0 && calls < 400 && (calls > 0 || z == 2));   /* (too small: a face may draw nothing) */   /* (too small: a face may draw nothing) */
        }
    }
    assert(faces == K_ENGINE_COUNT - 1);
    assert(k_engine_tile(-1) == 0 && k_engine_tile(K_ENGINE_COUNT + 5) == 0 || k_engine_tile(K_ENGINE_COUNT + 5) == k_engine_tile(0));   /* (out of range: the first engine's, as k_engine_at) */
}

int main(void)
{
    assert(k_store_set(&STORE) == 0);
    k2_k3();
    k4();
    k5();
    k6();
    k8();
    k9();
    k10();
    k11();
    k12();
    k13();
    printf("kikubari ok\n");
    return 0;
}
