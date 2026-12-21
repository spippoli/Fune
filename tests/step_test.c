/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The step data: locks, conditions, nudge, ratchet, drum strength, step copy, the held step, the
 * song format 2 and its size. Playback is checked as events (the frame each hit starts at), not as audio. */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_song.h"
#include "kreisel_save.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define RATE 48000u
#define STEP_FR 6000   /* a 16th at 120 BPM, 48 kHz */
#define TW (STEP_FR / 12)

static KApp app, b;
static KAudio au;
static uint8_t buf[8192];

static void act(KApp *a, KActionType t, int x, int y) { k_dispatch(a, (KAction){t, x, y, 0}); }
static void clear_track(KApp *a, int t)
{
    int p, l;
    memset(a->roll[t], 0, sizeof a->roll[t]);
    for (p = 0; p < 4; p++) { a->steps[t][p] = 0; a->chance[t][p] = 0; for (l = 0; l < K_LANES; l++) a->lane_pat[t][p][l] = 0; }
    memset(a->lane_on[t], 0, sizeof a->lane_on[t]);
}
static void fresh(void)
{
    int t;
    k_init(&app);
    app.sound[0] = k_engine_find(K_UID('K', 'A', 'N', 'L'));
    app.sound[1] = k_engine_find(K_UID('D', 'R', 'U', 'M'));
    for (t = 0; t < K_TRACKS; t++) clear_track(&app, t);
    for (t = 2; t < K_TRACKS; t++) app.sound[t] = app.sound[0];
    app.bpm = 120;
}
/* events: the frame each hit (a note, a drum hit) starts, and its track */
typedef struct { long fr; int t; } Ev;
static Ev ev[512];
static int nev;
static void play(long frames, int sync_steps)
{
    int32_t out[2];
    uint64_t trig[K_TRACKS];
    long f;
    int t;
    k_audio_init(&au, RATE);
    app.playing = 1;
    k_audio_sync(&au, &app);
    nev = 0;
    for (t = 0; t < K_TRACKS; t++) trig[t] = au.triggers[t];
    for (f = 0; f < frames; f++) {
        if (sync_steps && f && f % STEP_FR == 0) { k_audio_song_follow(&au, &app); k_audio_sync(&au, &app); }
        k_audio_render_s32(&au, out, 1);
        for (t = 0; t < K_TRACKS; t++) while (au.triggers[t] > trig[t]) { trig[t]++; if (nev < 512) ev[nev++] = (Ev){f, t}; }
    }
}
static int count_t(int t) { int i, n = 0; for (i = 0; i < nev; i++) n += ev[i].t == t; return n; }
static long nth(int t, int k) { int i; for (i = 0; i < nev; i++) if (ev[i].t == t && !k--) return ev[i].fr; return -1; }

static void test_timing(void)
{
    fresh();
    k_roll_add(&app, 0, 0, 0, 60, 1, 100);
    k_roll_add(&app, 0, 0, 4, 62, 1, 100);
    k_roll_add(&app, 0, 0, 8, 64, 1, 100);
    play(STEP_FR * 16, 0);
    assert(count_t(0) == 3 && nth(0, 0) == 0 && nth(0, 1) == 4 * STEP_FR && nth(0, 2) == 8 * STEP_FR);   /* (as before: on the steps) */
    fresh();
    k_roll_add(&app, 0, 0, 4, 62, 1, 100);
    assert(k_step_fx_set(&app, 0, 4, 0, K_FX_MAKE(3, 1)));                   /* +3 twelfths */
    k_roll_add(&app, 0, 0, 8, 64, 1, 100);
    assert(k_step_fx_set(&app, 0, 8, 0, K_FX_MAKE(-2, 1)));                  /* -2: in the step before */
    k_roll_add(&app, 0, 0, 12, 65, 1, 100);
    assert(k_step_fx_set(&app, 0, 12, 0, K_FX_MAKE(0, 3)));                  /* three hits */
    k_roll_add(&app, 0, 0, 0, 60, 1, 100);
    assert(k_step_fx_set(&app, 0, 0, 0, K_FX_MAKE(-1, 1)));                  /* early on the first step: on time the first bar */
    assert(!k_step_fx_set(&app, 0, 5, 0, K_FX_MAKE(1, 1)));                  /* (no note there: refused) */
    play(STEP_FR * 32, 0);
    printf("timing:"); { int i; for (i = 0; i < nev; i++) printf(" %ld", ev[i].fr); } printf("\n");
    assert(nth(0, 0) == 0);
    assert(nth(0, 1) == 4 * STEP_FR + 3 * TW);
    assert(nth(0, 2) == 8 * STEP_FR - 2 * TW);
    assert(nth(0, 3) == 12 * STEP_FR && nth(0, 4) == 12 * STEP_FR + 4 * TW && nth(0, 5) == 12 * STEP_FR + 8 * TW);
    assert(nth(0, 6) == 16 * STEP_FR - TW);                                    /* the second bar's first: early */
    assert(count_t(0) == 13);   /* (the 13th: bar 3's first, early, still in the 32 steps) */
}
static void test_drum(void)
{
    int i;
    int32_t g[3];
    fresh();
    app.track = 1;
    for (i = 0; i < 3; i++) { k_lane_step_set(&app, 1, 0, i * 4, 1); k_lane_strength_set(&app, 1, 0, 0, i * 4, i); }   /* weak, normal, strong */
    assert(k_lane_strength(&app, 1, 0, 0, 0) == 0 && k_lane_strength(&app, 1, 0, 0, 4) == 1 && k_lane_strength(&app, 1, 0, 0, 8) == 2);
    k_audio_init(&au, RATE);
    app.playing = 1;
    k_audio_sync(&au, &app);
    for (i = 0; i < 3; i++) {   /* each hit's gain: the newest voice on the lane */
        static int32_t out[2 * 4 * STEP_FR];
        int v, best = -1;
        k_audio_render_s32(&au, out, i ? 4 * STEP_FR : 1);
        for (v = 0; v < K_DRUM_POOL; v++) if (au.drum[v].active && au.drum[v].track == 1 && (best < 0 || au.drum[v].age < au.drum[best].age)) best = v;
        assert(best >= 0);
        g[i] = au.drum[best].gain;
    }
    printf("drum strengths: weak %d normal %d strong %d\n", (int)g[0], (int)g[1], (int)g[2]);
    assert(g[0] < g[1] && g[1] < g[2]);
    /* a hit's timing (HITX) */
    fresh();
    k_lane_step_set(&app, 1, 2, 4, 1);
    assert(k_step_fx_set(&app, 1, 4, 2, K_FX_MAKE(2, 2)));
    assert(app.n_hitx == 1 && k_step_fx(&app, 1, 4, 2) == K_FX_MAKE(2, 2));
    play(STEP_FR * 8, 0);
    assert(count_t(1) == 2 && nth(1, 0) == 4 * STEP_FR + 2 * TW && nth(1, 1) == 4 * STEP_FR + 8 * TW);
    assert(k_step_fx_set(&app, 1, 4, 2, 0) && app.n_hitx == 0);   /* (on time again: not kept) */
    /* a step switched off: its timing, strength and locks go with it */
    assert(k_step_fx_set(&app, 1, 4, 2, K_FX_MAKE(1, 1)) && k_lane_strength_set(&app, 1, 0, 2, 4, 2) && k_lock_set(&app, 1, 4, 2, 1, 90));
    k_lane_step_set(&app, 1, 2, 4, 0);
    assert(app.n_hitx == 0 && app.n_locks == 0 && k_lane_strength(&app, 1, 0, 2, 4) == 1);
}
static void test_locks_play(void)
{
    const int k = 3;
    int base;
    fresh();
    k_roll_add(&app, 0, 0, 0, 60, 1, 100);
    k_roll_add(&app, 0, 0, 1, 60, 1, 100);
    base = app.params[0][K_PAGE_SOUND][4 + k];
    assert(k_lock_set(&app, 0, 0, 0, k, base + 7) && k_locks_at(&app, 0, 0, 0) == 1 && k_lock_find(&app, 0, 0, 0, k) == 0);
    assert(k_lock_set(&app, 0, 0, 0, K_LOCK_LEVEL, 20));
    assert(!k_lock_set(&app, 0, 0, 0, k, base + 7));   /* (the same: nothing changed) */
    k_audio_init(&au, RATE);
    app.playing = 1;
    k_audio_sync(&au, &app);
    {
        int32_t out[2 * 100];
        const uint16_t gl = au.gain_l[0];
        k_audio_render_s32(&au, out, 10);
        assert(au.ov_at[0] == 0 && (au.ov_mask[0] >> k & 1u) && au.ov_val[0][k] == base + 7);   /* step 0: the lock */
        assert(au.ov_gain[0] && au.ov_gl[0] < gl);                                              /* its level */
        assert(app.params[0][K_PAGE_SOUND][4 + k] == base);                                     /* the knob's own: as it was */
        while (au.current_step != 1) k_audio_render_s32(&au, out, 100);
        assert(au.ov_at[0] == 0xFF && !au.ov_mask[0] && !au.ov_gain[0]);                         /* step 1: undone */
    }
    /* a drum lane's lock: the hit's own piece (k 0 PIECE of the lane, DRUM's) */
    fresh();
    k_lane_step_set(&app, 1, 0, 0, 1);
    assert(k_lock_set(&app, 1, 0, 0, 0, 5) && app.locks[0].lane == 0);
    k_audio_init(&au, RATE); app.playing = 1; k_audio_sync(&au, &app);
    { int32_t out[2]; int v, found = 0; k_audio_render_s32(&au, out, 1);
      for (v = 0; v < K_DRUM_POOL; v++) if (au.drum[v].active && au.drum[v].track == 1) { found = 1; assert(au.drum[v].piece == 5); }
      assert(found && au.lane_p[1][0][0] == app.lane_p[1][0][0]); }   /* (the lane's own, back after the strike) */
}
static void test_conditions(void)
{
    static const struct { int c; unsigned bars; } C[] = {{K_COND_1_2, 0x5}, {K_COND_2_2, 0xA}, {K_COND_1_4, 0x1}, {K_COND_3_4, 0x4}, {K_COND_FIRST, 0x1}, {K_COND_NOT_FIRST, 0xE}};
    unsigned i;
    for (i = 0; i < sizeof C / sizeof C[0]; i++) {
        unsigned got = 0;
        int e;
        fresh();
        k_roll_add(&app, 0, 0, 0, 60, 1, 100);
        assert(k_chance_set(&app, 0, 0, 0, C[i].c) && k_chance(&app, 0, 0, 0) == C[i].c);
        play(STEP_FR * 16 * 4, 0);
        for (e = 0; e < nev; e++) got |= 1u << (ev[e].fr / (STEP_FR * 16));
        printf("cond %d: bars %x\n", C[i].c, got);
        assert(got == C[i].bars);
    }
    {   /* the passes counted again from a pattern switched to: First on A's step 0 and on B's */
        unsigned got = 0;
        int e;
        fresh();
        k_roll_add(&app, 0, 0, 0, 60, 1, 100); k_roll_add(&app, 0, 1, 0, 61, 1, 100);
        k_chance_set(&app, 0, 0, 0, K_COND_FIRST); k_chance_set(&app, 0, 1, 0, K_COND_FIRST);
        k_audio_init(&au, RATE); app.playing = 1; k_audio_sync(&au, &app);
        nev = 0;
        {
            long f; int32_t out[2]; uint64_t tr = au.triggers[0];
            for (f = 0; f < STEP_FR * 16 * 4; f++) {
                if (f == STEP_FR * 16 * 2 - 100) { app.pat_next[0] = 2; k_audio_sync(&au, &app); }   /* B asked for in bar 2: from bar 3 */
                k_audio_render_s32(&au, out, 1);
                if (au.triggers[0] > tr) { tr = au.triggers[0]; got |= 1u << (f / (STEP_FR * 16)); }
            }
        }
        (void)e;
        printf("first, switched: bars %x\n", got);
        assert(got == 0x5);   /* bar 1 (A's first), bar 3 (B's first) */
    }
}
static void test_pools(void)
{
    int i, s;
    fresh();
    for (s = 0; s < K_STEPS; s++) k_roll_add(&app, 0, 0, s, 60, 1, 100);
    for (i = 0; i < K_LOCKS; i++) assert(k_lock_set(&app, 0, i % 16, 0, i / 16, 10 + (i & 7)));
    assert(k_locks_free(&app) == 0);
    assert(!k_lock_set(&app, 0, 1, 0, 19, 5) && app.balloon.kind == K_BALLOON_LOCKS_FULL);   /* full: refused, and said (K8) */
    assert(app.n_locks == K_LOCKS);
    for (i = 0; i < K_LOCKS; i++) assert(k_lock_find(&app, 0, i % 16, 0, i / 16) >= 0);   /* nothing lost */
    assert(k_lock_set(&app, 0, 3, 0, 0, 77));                  /* one already there: still turned */
    k_roll_clear(&app, 0, 0, 15);                              /* a step gone silent (not by its key): its locks are let go when room is needed */
    assert(k_lock_set(&app, 0, 1, 0, 19, 5) && app.n_locks == K_LOCKS - 8 + 1);
    /* hits' extras */
    fresh();
    for (s = 0; s < K_STEPS; s++) for (i = 0; i < 2; i++) k_lane_step_set(&app, 1, i, s, 1);
    for (i = 0; i < K_HITX; i++) assert(k_step_fx_set(&app, 1, i % 16, i / 16, K_FX_MAKE(1, 2)));
    k_lane_step_set(&app, 1, 3, 0, 1); assert(k_hitx_free(&app) == 0 && !k_step_fx_set(&app, 1, 0, 3, K_FX_MAKE(1, 1)));   /* (full: refused) */
}
static void test_save(void)
{
    size_t n;
    int i, s, t;
    fresh();
    k_roll_add(&app, 0, 1, 3, 64, 2, 90);
    assert(k_step_fx_set(&app, 0, 1 << 4 | 3, 0, K_FX_MAKE(-4, 4)));
    assert(k_lock_set(&app, 0, 1 << 4 | 3, 0, 2, 33) && k_lock_set(&app, 0, 1 << 4 | 3, 0, K_LOCK_PAN, 80));
    k_lane_step_set(&app, 1, 5, 7, 1);
    k_lane_strength_set(&app, 1, 0, 5, 7, 0);
    assert(k_step_fx_set(&app, 1, 7, 5, K_FX_MAKE(6, 1)));
    assert(k_lock_set(&app, 1, 7, 5, 3, 99));
    k_chance_set(&app, 0, 1, 3, K_COND_3_4); k_chance_set(&app, 1, 0, 7, K_COND_NOT_FIRST); k_chance_set(&app, 1, 0, 9, K_COND_50);
    assert(k_lock_set(&app, 0, 9, 0, 1, 50) == 1);             /* (a lock on a step that does not sound: not written) */
    n = k_song_save(&app, buf, sizeof buf);
    assert(n > 0);
    k_init(&b);
    assert(k_song_load(&b, buf, n) == K_SONG_OK);
    assert(b.n_locks == 3 && b.n_hitx == 1);
    i = k_lock_find(&b, 0, 1 << 4 | 3, 0, 2); assert(i >= 0 && b.locks[i].v == 33);
    i = k_lock_find(&b, 0, 1 << 4 | 3, 0, K_LOCK_PAN); assert(i >= 0 && b.locks[i].v == 80);
    i = k_lock_find(&b, 1, 7, 5, 3); assert(i >= 0 && b.locks[i].v == 99);
    assert(k_step_fx(&b, 0, 1 << 4 | 3, 0) == K_FX_MAKE(-4, 4) && k_step_fx(&b, 1, 7, 5) == K_FX_MAKE(6, 1));
    assert(k_lane_strength(&b, 1, 0, 5, 7) == 0 && k_chance(&b, 0, 1, 3) == K_COND_3_4 && k_chance(&b, 1, 0, 7) == K_COND_NOT_FIRST && k_chance(&b, 1, 0, 9) == K_COND_50);
    /* the largest: every synth track full of notes with timing, a drum track's strengths everywhere, both pools full */
    fresh();
    for (t = 0; t < K_TRACKS; t++) if (t != 1) for (i = 0; i < K_ROLL_NOTES; i++) { const int sl = k_roll_add(&app, t, i / 16, i % 16, 60 + (i & 7), 1, 100); app.roll[t][sl].fx = K_FX_MAKE(-3, 3); }
    for (i = 0; i < 4; i++) for (s = 0; s < K_LANES; s++) { app.lane_pat[1][i][s] = 0xFFFF; app.lane_lv[1][i][s][0] = 0x00FF; app.lane_lv[1][i][s][1] = 0xFF00; }
    memcpy(app.lane_on[1], app.lane_pat[1][0], sizeof app.lane_on[1]);
    for (t = 0; t < K_TRACKS; t++) for (i = 0; i < 4; i++) app.chance[t][i] = 0x9999999999999999u;
    for (i = 0; i < K_LOCKS; i++) assert(k_lock_set(&app, 0, i % 64, 0, i / 64, 1));
    for (i = 0; i < K_HITX; i++) assert(k_step_fx_set(&app, 1, i % 16, i / 16, K_FX_MAKE(2, 2)));
    n = k_song_save(&app, buf, sizeof buf);
    printf("a full song (pools at their caps): %zu bytes, largest possible %zu\n", n, k_song_max_size());
    assert(n > 0 && n <= k_song_max_size());
#if !K_WITH_SAMPLES
    if (K_TRACKS == 4) assert(n <= 3584);   /* the full song above has no motion: it still fits the FM-1 slot */
#endif
    k_init(&b); assert(k_song_load(&b, buf, n) == K_SONG_OK && b.n_locks == K_LOCKS && b.n_hitx == K_HITX);
}
static void test_hold(void)
{
    const int k = 1;
    int i;
    fresh();
    app.track = 0; k_open_page(&app, K_PAGE_STEP);
    /* a hold with no turn switches the step on release, not on press */
    act(&app, K_ACT_KEY, 3, 1); assert(!(app.steps[0][0] >> 3 & 1) && app.hold_step == 3);
    act(&app, K_ACT_KEY, 3, 0); assert((app.steps[0][0] >> 3 & 1) && app.hold_step == -1);
    /* held and turned: a lock, the step left on */
    act(&app, K_ACT_KEY, 3, 1);
    act(&app, K_ACT_PARAM_DELTA, k, 4);
    assert(k_locks_at(&app, 0, 3, 0) == 1 && app.locks[0].k == k && app.locks[0].v == app.params[0][K_PAGE_SOUND][4 + k] + 4);
    act(&app, K_ACT_SELECT_DELTA, -2, 0);   /* SELECT: earlier */
    act(&app, K_ACT_TYPE_DELTA, 1, 0);      /* ALGORITHM: two hits */
    assert(k_step_fx(&app, 0, 3, 0) == K_FX_MAKE(-2, 2));
    act(&app, K_ACT_KEY, 9, 1);             /* another step: copied there */
    act(&app, K_ACT_KEY, 9, 0);             /* (its release does nothing) */
    assert((app.steps[0][0] >> 9 & 1) && k_step_fx(&app, 0, 9, 0) == K_FX_MAKE(-2, 2) && k_locks_at(&app, 0, 9, 0) == 1);
    act(&app, K_ACT_HOME_DOWN, 0, 0); act(&app, K_ACT_PARAM_DELTA, k, 1); act(&app, K_ACT_HOME_UP, 0, 0);   /* HOME + K: the lock off */
    assert(k_locks_at(&app, 0, 3, 0) == 0);
    act(&app, K_ACT_KEY, 3, 0);
    assert((app.steps[0][0] >> 3 & 1) && app.hold_step == -1 && app.page == K_PAGE_STEP);   /* (turned: left on; HOME's release no page) */
    /* the condition copied with the step */
    k_chance_set(&app, 0, 0, 3, K_COND_2_4);
    act(&app, K_ACT_KEY, 3, 1); act(&app, K_ACT_KEY, 12, 1); act(&app, K_ACT_KEY, 12, 0); act(&app, K_ACT_KEY, 3, 0);
    assert(k_chance(&app, 0, 0, 12) == K_COND_2_4 && (app.steps[0][0] >> 12 & 1));
    /* released with no turn on a step that has a lock: it goes off, the lock with it */
    act(&app, K_ACT_KEY, 9, 1); act(&app, K_ACT_KEY, 9, 0);
    assert(!(app.steps[0][0] >> 9 & 1) && k_locks_at(&app, 0, 9, 0) == 0);
    /* the held cards: the last SOUND row seen; locked white, the others the track's */
    {
        KParamRef r; int locked, v, base;
        act(&app, K_ACT_KEY, 3, 1);
        assert(k_hold_card(&app, k, &r, &locked, &v, &base) && !locked && v == base);
        act(&app, K_ACT_PARAM_DELTA, k, 2);
        assert(k_hold_card(&app, k, &r, &locked, &v, &base) && locked && v == base + 2 && r.id == K_P_ENG + k);
        act(&app, K_ACT_KEY, 3, 0);
    }
    /* a drum track: K1 the strength */
    fresh();
    app.track = 1; k_open_page(&app, K_PAGE_DRUM);
    app.cur_lane[1] = 2;
    act(&app, K_ACT_KEY, 5, 1); act(&app, K_ACT_KEY, 5, 0);
    assert(app.lane_on[1][2] >> 5 & 1);
    act(&app, K_ACT_KEY, 5, 1); act(&app, K_ACT_PARAM_DELTA, 0, 2); act(&app, K_ACT_KEY, 5, 0);
    assert((app.lane_on[1][2] >> 5 & 1) && k_lane_strength(&app, 1, 0, 2, 5) == 2);
    act(&app, K_ACT_KEY, 5, 1); act(&app, K_ACT_PARAM_DELTA, 0, -2); act(&app, K_ACT_PARAM_DELTA, 0, -2); act(&app, K_ACT_KEY, 5, 0);
    assert(k_lane_strength(&app, 1, 0, 2, 5) == 0);
    /* recorded hard (Velocity Keys): strong */
    fresh();
    app.track = 1; k_open_page(&app, K_PAGE_DRUM); app.set_v[K_SET_VELOCITY] = 1; app.recording = 1;
    act(&app, K_ACT_KEY, 16 + 3, 1 | 120 << 8); act(&app, K_ACT_KEY, 16 + 3, 0);
    i = app.cur[1] & 15;
    assert((app.lane_on[1][3] >> i & 1) && k_lane_strength(&app, 1, 0, 3, i) == 2);
    /* a cursor's way (the Zero, a desktop): OK held on a step, the value keys, the octave keys, along and let go: a copy */
    fresh();
    app.track = 0; k_open_page(&app, K_PAGE_STEP);
    k_roll_add(&app, 0, 0, 2, 60, 1, 100);
    for (i = 0; i < app.focus_count; i++) if (app.focus[i].kind == K_NODE_STEP && app.focus[i].index == 2) app.focused = i;
    act(&app, K_ACT_GRAB, 1, 0); assert(app.hold_step == 2 && app.hold_grab);
    act(&app, K_ACT_DOWN, 0, 0); act(&app, K_ACT_VALUE_DELTA, 3, 0);
    assert(k_locks_at(&app, 0, 2, 0) == 1 && app.locks[0].k == 1);
    act(&app, K_ACT_OCTAVE_DELTA, 1, 0); assert(K_FX_NUDGE(k_step_fx(&app, 0, 2, 0)) == 1);
    act(&app, K_ACT_RIGHT, 0, 0); act(&app, K_ACT_RIGHT, 0, 0);
    act(&app, K_ACT_GRAB, 0, 0);
    assert(app.hold_step == -1 && (app.steps[0][0] >> 4 & 1) && k_locks_at(&app, 0, 4, 0) == 1 && (app.steps[0][0] >> 2 & 1));
    for (i = 0; i < app.focus_count; i++) if (app.focus[i].kind == K_NODE_STEP && app.focus[i].index == 7) app.focused = i;
    act(&app, K_ACT_GRAB, 1, 0); act(&app, K_ACT_GRAB, 0, 0);   /* let go unmoved: switched, as OK */
    assert(app.steps[0][0] >> 7 & 1);
    /* the same as a command (K_ACT_STEP_HOLD), and a page changed lets a hold go */
    act(&app, K_ACT_STEP_HOLD, 11, 1); assert(app.hold_step == 11);
    k_open_page(&app, K_PAGE_MIXER); assert(app.hold_step == -1 && !(app.steps[0][0] >> 11 & 1));
}

/* ROLL's K1 is Time: the note in hand's nudge, a twelfth a detent, carrying into the neighbouring step */
static void turn1(int n, uint32_t ms) { k_dispatch(&app, (KAction){K_ACT_PARAM_DELTA, 0, n, ms}); }
static void test_roll_time(void)
{
    int sl, i;
    fresh();
    app.track = 0; k_open_page(&app, K_PAGE_ROLL);
    sl = k_roll_add(&app, 0, 0, 5, 60, 2, 90);
    k_roll_add(&app, 0, 0, 5, 64, 1, 100);                 /* a chord: its other note stays */
    k_roll_select(&app, 0, sl); app.cur[0] = 5;
    assert(k_roll_time_value(&app, 0) == 60);
    turn1(1, 1000); assert(K_FX_NUDGE(app.roll[0][sl].fx) == 1 && (app.roll[0][sl].at & 15) == 5);   /* a detent, a twelfth */
    turn1(1, 1100); turn1(1, 1200); assert(K_FX_NUDGE(app.roll[0][sl].fx) == 3);
    assert(k_roll_time_value(&app, 0) == 63);
    turn1(-5, 1300); assert(K_FX_NUDGE(app.roll[0][sl].fx) == -2);                                  /* (5 detents back) */
    for (i = 0; i < 3; i++) turn1(1, 1400 + i * 10);
    assert(K_FX_NUDGE(app.roll[0][sl].fx) == 1);
    for (i = 0; i < 5; i++) turn1(1, 2000 + i);                                                    /* +6 */
    assert(K_FX_NUDGE(app.roll[0][sl].fx) == 6 && (app.roll[0][sl].at & 15) == 5);
    turn1(1, 2100);                                                                                /* carry: step 6, -5 */
    assert((app.roll[0][sl].at & 15) == 6 && K_FX_NUDGE(app.roll[0][sl].fx) == -5 && app.cur[0] == 6 && app.rsel[0] == sl);
    assert(app.roll[0][sl].len == 2 && app.roll[0][sl].vel == 90 && app.steps[0][0] >> 6 & 1 && app.steps[0][0] >> 5 & 1);   /* length kept; the chord's 64 still on 5 */
    turn1(-1, 2200);                                                                               /* back: step 5, +6 */
    assert((app.roll[0][sl].at & 15) == 5 && K_FX_NUDGE(app.roll[0][sl].fx) == 6 && app.cur[0] == 5);
    for (i = 0; i < 12; i++) assert(k_roll_time(&app, 0, -1) == 1);   /* (twelve more: one whole step earlier) */
    assert((app.roll[0][sl].at & 15) == 4 && K_FX_NUDGE(app.roll[0][sl].fx) == 6);
    for (i = 0; i < 1; i++) assert(K_FX_NUDGE(app.roll[0][sl ^ 1].fx) == 0 && (app.roll[0][sl ^ 1].at & 15) == 5);   /* the other chord note: untouched */
    /* a fast turn crosses several twelfths */
    k_dispatch(&app, (KAction){K_ACT_KNOB_TURN, 0, 1, 5000}); k_dispatch(&app, (KAction){K_ACT_KNOB_TURN, 0, 1, 5002});
    assert(k_roll_time_value(&app, 0) > 4 * 12 + 6 + 1);
    /* the ends: step 1's -5 and step 16's +6 */
    fresh(); app.track = 0; k_open_page(&app, K_PAGE_ROLL);
    sl = k_roll_add(&app, 0, 0, 0, 60, 1, 100); k_roll_select(&app, 0, sl);
    turn1(-1, 100); turn1(-1, 1000); for (i = 0; i < 9; i++) turn1(-1, 2000 + i);
    assert((app.roll[0][sl].at & 15) == 0 && K_FX_NUDGE(app.roll[0][sl].fx) == -5 && k_roll_time_value(&app, 0) == -5);
    k_roll_remove(&app, 0, sl);
    sl = k_roll_add(&app, 0, 0, 15, 60, 1, 100); k_roll_select(&app, 0, sl);
    for (i = 0; i < 20; i++) turn1(1, 3000 + i * 5);
    assert((app.roll[0][sl].at & 15) == 15 && K_FX_NUDGE(app.roll[0][sl].fx) == 6 && k_roll_time_value(&app, 0) == 186);
    /* undo: one touch, one step back (K_ACT_UNDO) */
    fresh(); app.track = 0; k_open_page(&app, K_PAGE_ROLL);
    sl = k_roll_add(&app, 0, 0, 3, 60, 1, 100); k_roll_select(&app, 0, sl);
    turn1(1, 10000); turn1(1, 10100); turn1(1, 10200);
    assert(K_FX_NUDGE(app.roll[0][sl].fx) == 3 && k_undo_ready(&app));
    k_dispatch(&app, (KAction){K_ACT_UNDO, 0, 0, 11000});
    assert(K_FX_NUDGE(app.roll[0][sl].fx) == 0);
    /* playback: the moved note sounds where its time says (events) */
    fresh(); app.track = 0; k_open_page(&app, K_PAGE_ROLL);
    sl = k_roll_add(&app, 0, 0, 4, 62, 1, 100); k_roll_select(&app, 0, sl);
    for (i = 0; i < 17; i++) assert(k_roll_time(&app, 0, 1));   /* 4*12+17 = step 5, +5 */
    assert((app.roll[0][sl].at & 15) == 5 && K_FX_NUDGE(app.roll[0][sl].fx) == 5);
    play(STEP_FR * 16, 0);
    assert(count_t(0) == 1 && nth(0, 0) == 5 * STEP_FR + 5 * TW);
    k_roll_time(&app, 0, 2);                                       /* step 6, -5: carried */
    play(STEP_FR * 16, 0);
    assert(count_t(0) == 1 && nth(0, 0) == 6 * STEP_FR - 5 * TW);
}

int main(void)
{
    test_roll_time();
    test_timing();
    test_drum();
    test_locks_play();
    test_conditions();
    test_pools();
    test_save();
    test_hold();
    printf("step_test: ok\n");
    return 0;
}
