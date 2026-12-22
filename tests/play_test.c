/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* How the keys and knobs play (kreisel_play.c; the gap list's A, 2026-11-21) */
#include "kreisel.h"
#include "kreisel_audio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void act(KApp *a, KActionType t, int x, int y, unsigned ms) { k_dispatch(a, (KAction){t, x, y, ms}); }
static int synth_track(const KApp *a) { int t; for (t = 0; t < K_TRACKS; t++) if (!k_is_drum(a, t)) return t; return -1; }
static void to_track(KApp *a, int t) { a->track = t; }
/* key id down: the note it sends (-1: none) */
static int key_note(KApp *a, int id, unsigned ms)
{
    KNoteEv n;
    while (k_take_note(a, &n)) {}
    act(a, K_ACT_KEY, id, 1, ms);
    if (!k_take_note(a, &n)) return -1;
    assert(n.vel > 0);
    act(a, K_ACT_KEY, id, 0, ms + 1);
    while (k_take_note(a, &n)) {}
    return n.note;
}

static void test_scale(void)
{
    static KApp a;
    static KAudio au;
    KNoteEv n;
    int t, i;
    k_init(&a);
    t = synth_track(&a);
    assert(t >= 0);
    to_track(&a, t);
    a.page = K_PAGE_HOME;
    /* the pure map: C major, root C */
    assert(k_scale_snap(61, 0, k_scale_masks[1]) == 60);   /* C#: a tie, down */
    assert(k_scale_snap(64, 0, k_scale_masks[1]) == 64);
    assert(k_scale_snap(66, 0, k_scale_masks[1]) == 65);
    assert(k_scale_snap(63, 0, k_scale_masks[5]) == 62);   /* Pen (C D E G A): D# to D (a tie, down) */
    assert(k_scale_snap(66, 0, k_scale_masks[5]) == 67);   /* F#: G is nearer than E */
    assert(k_scale_map(K_QNT_OFF, 0, 1, 0, 61, 0) == 61 && k_scale_map(K_QNT_OFF, 0, 1, 2, 61, 12) == 75);   /* Off: as is, TRN moves it */
    assert(k_scale_map(K_QNT_WHITE, 0, 1, 0, 60, 0) == 60 && k_scale_map(K_QNT_WHITE, 0, 1, 0, 61, 0) == -1);
    assert(k_scale_map(K_QNT_WHITE, 2, 2, 0, 62, 0) == 64 && k_scale_map(K_QNT_WHITE, 2, 2, 0, 64, 0) == 65);   /* D minor: D E F */
    assert(k_scale_map(K_QNT_WHITE, 0, 5, 0, 72, 0) == 76);   /* Pen: C5 is the 7th white from C4, the 3rd degree an octave up */
    assert(k_scale_map(K_QNT_WHITE, 0, 5, 0, 59, 0) == 57);   /* below C4: B3 is the scale's last degree, A3 */
    /* the keys: Off plays as before */
    for (i = 0; i < 27; i++) assert(key_note(&a, i, 10u * (unsigned)i + 1) == k_key_pitch(&a, i));
    assert(!k_key_scale(&a, 0));
    /* Snap, C major: key 1 (G3, 55) on the scale, F#3 (54: the first black key) to F3 */
    a.params[t][K_PAGE_SCL][1] = 1; a.params[t][K_PAGE_SCL][2] = K_QNT_SNAP;
    assert(k_key_pitch(&a, 16) == 54 && key_note(&a, 16, 500) == 53);
    assert(key_note(&a, 1, 520) == 55);
    assert(k_key_scale(&a, 1) == 1 && !k_key_scale(&a, 16));
    assert(k_key_scale(&a, 4) == 2);   /* C4 (key 4: 53 + 7), the root */
    a.params[t][K_PAGE_SCL][3] = 1;    /* TRN +1: F#3 + 1 = G3 */
    assert(key_note(&a, 16, 540) == 55 && !k_key_scale(&a, 4) && k_key_scale(&a, 3) == 2);   /* (B3 + 1 is the root) */
    a.params[t][K_PAGE_SCL][3] = 0;
    /* White: the black keys silent, the white keys the degrees */
    a.params[t][K_PAGE_SCL][2] = K_QNT_WHITE;
    assert(key_note(&a, 16, 600) == -1 && !(a.keys_down >> 16 & 1));
    act(&a, K_ACT_KEY, 16, 0, 601);   /* (its release: nothing) */
    assert(!k_take_note(&a, &n));
    assert(key_note(&a, 4, 620) == 60);
    assert(k_key_scale(&a, 4) == 2 && k_key_scale(&a, 5) == 1 && !k_key_scale(&a, 16));
    /* the octave buttons move the played note, not the degree */
    a.octave = 1; assert(key_note(&a, 4, 640) == 72); a.octave = 0;
    /* MIDI in: the same map */
    a.params[t][K_PAGE_SCL][2] = K_QNT_SNAP;
    while (k_take_note(&a, &n)) {}
    k_note_in(&a, 61, 90);
    assert(k_take_note(&a, &n) && n.note == 60 && n.vel == 90);
    k_note_in(&a, 61, 0);
    assert(k_take_note(&a, &n) && n.note == 60 && n.vel == 0);   /* (its off: the note it played) */
    /* recording keeps the played note */
    memset(a.roll[t], 0, sizeof a.roll[t]);
    a.playing = 1; a.recording = 1; a.step = 0; a.count_in = 0;
    act(&a, K_ACT_KEY, 16, 1, 700); act(&a, K_ACT_KEY, 16, 0, 760);
    for (i = 0; i < K_ROLL_NOTES && a.roll[t][i].len; i++) {}
    assert(i == 1 && a.roll[t][0].note == 53);
    a.playing = 0; a.recording = 0;
    /* Seq: the steps snap as they play; Seq+T moves them by TRN first */
    {
        int qnt, got;
        for (qnt = K_QNT_SNAP; qnt <= K_QNT_SEQT; qnt++) {
            uint8_t m[3];
            static int32_t buf[2 * 4096];
            if (qnt == K_QNT_WHITE) continue;
            memset(a.roll[t], 0, sizeof a.roll[t]);
            a.steps[t][a.pattern[t]] = 0;
            k_roll_fill(&a, t, a.pattern[t], 1u, 61);
            a.params[t][K_PAGE_SCL][2] = qnt; a.params[t][K_PAGE_SCL][3] = 2;
            a.playing = 1; a.bpm = 120;
            k_audio_init(&au, 48000); k_audio_sync(&au, &a); au.mo_on = 1;
            k_audio_render_s32(&au, buf, 4096);
            got = -1;
            while (k_audio_midi_pop(&au, m)) if ((m[0] & 0xF0) == 0x90 && m[2]) got = m[1];
            printf("QNT %d: the step's C#4 plays %d\n", qnt, got);
            assert(got == (qnt == K_QNT_SNAP ? 61 : qnt == K_QNT_SEQ ? 60 : 62));
        }
        a.playing = 0;
    }
}

/* the knobs' speed: a slow turn one a detent, a fast one more; enums one a detent; the centre still stops a turn */
static void test_knob_speed(void)
{
    static KApp a;
    int t, i, v;
    assert(k_knob_speed(500) == 1 && k_knob_speed(70) == 1 && k_knob_speed(69) == 2 && k_knob_speed(40) == 2 &&
           k_knob_speed(39) == 4 && k_knob_speed(22) == 4 && k_knob_speed(21) == 8 && k_knob_speed(0) == 8);
    k_init(&a);
    t = synth_track(&a); to_track(&a, t);
    k_open_page(&a, K_PAGE_STEP);
    assert(a.win == 0 && a.bpm == 120);
    for (i = 0; i < 5; i++) act(&a, K_ACT_KNOB_TURN, 0, 1, 1000u + 200u * (unsigned)i);   /* slow: 1 BPM a detent */
    assert(a.bpm == 125);
    act(&a, K_ACT_KNOB_TURN, 0, -1, 3000);   /* the other way: one, from the start again */
    assert(a.bpm == 124);
    for (i = 1; i <= 4; i++) act(&a, K_ACT_KNOB_TURN, 0, -1, 3000u + 10u * (unsigned)i);   /* fast: eight a detent */
    assert(a.bpm == 124 - 32);
    act(&a, K_ACT_KNOB_TURN, 0, 1, 3050);   /* turned back: one */
    assert(a.bpm == 93);
    act(&a, K_ACT_KNOB_TURN, 0, 1, 3100); assert(a.bpm == 95);   /* 50 ms: two */
    act(&a, K_ACT_KNOB_TURN, 0, 1, 3130); assert(a.bpm == 99);   /* 30 ms: four */
    act(&a, K_ACT_KNOB_TURN, 0, 2, 3150); assert(a.bpm == 115);  /* two detents in 20 ms: each 10 ms, eight */
    act(&a, K_ACT_PARAM_DELTA, 0, 3, 3160); assert(a.bpm == 118); /* (PARAM_DELTA stays as it comes: a desktop's slider, a test) */
    /* an enum stays one a detent however fast: the arp's mode */
    k_open_page(&a, K_PAGE_ARP);
    v = a.params[t][K_PAGE_ARP][0];
    for (i = 0; i < 4; i++) act(&a, K_ACT_KNOB_TURN, 0, 1, 5000u + 5u * (unsigned)i);
    assert(a.params[t][K_PAGE_ARP][0] == v + 4);
    a.params[t][K_PAGE_ARP][0] = 0;
    /* a bipolar value (the LFO's PIT): a fast turn across its 0 stops there, the next goes on */
    k_open_page(&a, K_PAGE_LFO);
    for (i = 0; i < 8 && a.win != 4; i++) act(&a, K_ACT_FOCUS_NEXT, 0, 0, 6000);
    assert(a.win == 4 && k_ref_center(&a, k_param_ref(&a, K_PAGE_LFO, 4)) == 0);
    a.params[t][K_PAGE_LFO][4] = -20;
    for (i = 0; i < 4; i++) act(&a, K_ACT_KNOB_TURN, 0, 1, 7000u + 10u * (unsigned)i);
    assert(a.params[t][K_PAGE_LFO][4] == 0);
    act(&a, K_ACT_KNOB_TURN, 0, 1, 7300);
    assert(a.params[t][K_PAGE_LFO][4] == 1);
}

/* HOME held + a knob: that value back at its default; HOME's release then does nothing; the settings the hold opened give way */
static void test_reset(void)
{
    static KApp a;
    KParamProps pr;
    int t, v0, page;
    k_init(&a);
    t = synth_track(&a); to_track(&a, t);
    k_open_page(&a, K_PAGE_SOUND);
    assert(k_param_props(&a, k_param_ref(&a, K_PAGE_SOUND, a.win), &pr));
    v0 = *k_param(&a, K_PAGE_SOUND, a.win);
    act(&a, K_ACT_PARAM_DELTA, 0, v0 > pr.lo + 10 ? -10 : 10, 100);
    assert(*k_param(&a, K_PAGE_SOUND, a.win) != pr.reset || pr.reset != v0);
    page = a.page;
    a.touched = 0;
    act(&a, K_ACT_HOME_DOWN, 0, 0, 1000);
    act(&a, K_ACT_KNOB_TURN, 0, 1, 1100);
    assert(*k_param(&a, K_PAGE_SOUND, a.win) == pr.reset);
    assert(a.touched & 1u);   /* (its card, as a turn's) */
    act(&a, K_ACT_HOME_UP, 0, 0, 1200);
    assert(a.page == page && !a.settings_open);   /* (no HOME press) */
    /* held a long while: no settings, a knob still resets */
    act(&a, K_ACT_PARAM_DELTA, 1, 10, 1300);
    assert(k_param_props(&a, k_param_ref(&a, K_PAGE_SOUND, a.win + 1), &pr));
    act(&a, K_ACT_HOME_DOWN, 0, 0, 1400);
    k_tick(&a, 2600);
    assert(!a.settings_open);
    act(&a, K_ACT_KNOB_TURN, 1, -1, 2700);
    assert(!a.settings_open && *k_param(&a, K_PAGE_SOUND, a.win + 1) == pr.reset);
    act(&a, K_ACT_HOME_UP, 0, 0, 2800);
    assert(a.page == page && !a.settings_open);
    /* HOME held + SELECT still turns the track, + PRESETS the octave */
    act(&a, K_ACT_HOME_DOWN, 0, 0, 3000);
    act(&a, K_ACT_SELECT_DELTA, 1, 0, 3010);
    assert(a.track == (t + 1) % K_TRACKS);
    act(&a, K_ACT_SOUND_DELTA, 1, 0, 3020);
    assert(a.octave == 1);
    act(&a, K_ACT_HOME_UP, 0, 0, 3030);
    /* the mixer: a track's level back at its default */
    k_open_page(&a, K_PAGE_MIXER);
    assert(k_param_props(&a, k_param_ref(&a, K_PAGE_MIXER, a.win), &pr));
    act(&a, K_ACT_PARAM_DELTA, 0, -30, 4000);
    act(&a, K_ACT_HOME_DOWN, 0, 0, 4100);
    act(&a, K_ACT_KNOB_TURN, 0, 1, 4110);
    act(&a, K_ACT_HOME_UP, 0, 0, 4120);
    assert(*k_param(&a, K_PAGE_MIXER, a.win) == pr.reset);
}

/* the keys' strength: the map from a reading, a key's note and its recording with it, the setting's row */
static void test_velocity(void)
{
    static KApp a;
    KNoteEv n;
    int t, r, last, i;
    assert(k_key_velocity(0, 600) == 100 && k_key_velocity(1, -1) == 100);   /* Fixed, or nothing read: 100 */
    assert(k_key_velocity(1, 1023) == 1 && k_key_velocity(1, 896) == 1 && k_key_velocity(1, 530) == 127 && k_key_velocity(1, 0) == 127);
    for (last = 0, r = 1023; r >= 0; r--) { const int v = k_key_velocity(1, r); assert(v >= last && v >= 1 && v <= 127); last = v; }   /* harder, louder */
    for (r = 540; r < 890; r += 10) assert(k_key_velocity(2, r) >= k_key_velocity(1, r));   /* Soft: never less */
    printf("velocity at 850 / 713 / 600: normal %d %d %d, soft %d %d %d\n", k_key_velocity(1, 850), k_key_velocity(1, 713), k_key_velocity(1, 600),
           k_key_velocity(2, 850), k_key_velocity(2, 713), k_key_velocity(2, 600));
    k_init(&a);
    assert(a.set_v[K_SET_VELOCITY] == 0 && !strcmp(k_setting_value(&a, K_SET_VELOCITY), "Fixed"));
    assert(!k_setting_visible(&a, K_SET_VELOCITY));
    a.lay |= K_LAY_VEL_KEYS;
    assert(k_setting_visible(&a, K_SET_VELOCITY) && k_setting_tab(K_SET_VELOCITY) == 1);
    {   /* the settings' cursor walks a tab's rows together (Velocity, last in the list, is reached inside System, before Metro's rows) */
        int i, seen = 0, tab = 0, back = 0, shown = 0;
        for (i = 0; i < K_SETTINGS; i++) shown += k_setting_visible(&a, i);
        act(&a, K_ACT_SETTINGS, 0, 0, 1);
        for (i = 0; i < shown; i++) {
            const int t0 = k_setting_tab(a.settings_sel);
            if (a.settings_sel == K_SET_VELOCITY) seen = 1;
            if (t0 < tab) back++;
            tab = t0;
            act(&a, K_ACT_FOCUS_NEXT, 0, 0, 2);
        }
        assert(seen && back == 0);
        act(&a, K_ACT_SETTINGS, 0, 0, 3);
    }
    t = synth_track(&a); to_track(&a, t);
    a.page = K_PAGE_HOME;
    while (k_take_note(&a, &n)) {}
    act(&a, K_ACT_KEY, 3, 1 | 37 << 8, 10);
    assert(k_take_note(&a, &n) && n.vel == 37);
    act(&a, K_ACT_KEY, 3, 0, 20);
    while (k_take_note(&a, &n)) {}
    act(&a, K_ACT_KEY, 3, 1, 30);   /* (1: as before, 100) */
    assert(k_take_note(&a, &n) && n.vel == 100);
    act(&a, K_ACT_KEY, 3, 0, 40);
    memset(a.roll[t], 0, sizeof a.roll[t]);
    a.playing = 1; a.recording = 1; a.step = 0; a.count_in = 0;
    act(&a, K_ACT_KEY, 5, 1 | 64 << 8, 100); act(&a, K_ACT_KEY, 5, 0, 160);
    for (i = 0; i < K_ROLL_NOTES && a.roll[t][i].len; i++) {}
    assert(i == 1 && a.roll[t][0].vel == 64);
    a.playing = 0; a.recording = 0;
    for (t = 0; t < K_TRACKS && !k_is_drum(&a, t); t++) {}
    if (t < K_TRACKS) {   /* a drum track's black keys: the lane hit with it */
        to_track(&a, t);
        while (k_take_note(&a, &n)) {}
        act(&a, K_ACT_KEY, 16, 1 | 90 << 8, 300);
        assert(k_take_note(&a, &n) && n.vel == 90);
        act(&a, K_ACT_KEY, 16, 0, 310);
    }
}

/* tap tempo: SEQ held + PLAY tapped; the transport untouched, SEQ's release turns no page, the tools the hold opened close */
static void test_tap(void)
{
    static KApp a;
    KPage pg;
    k_init(&a);
    k_open_page(&a, K_PAGE_STEP);
    pg = a.page;
    assert(a.bpm == 120 && !a.playing);
    act(&a, K_ACT_PAGE_GROUP_DOWN, K_GROUP_PATTERN, 0, 1000);
    act(&a, K_ACT_PLAY, 0, 0, 1100);
    assert(!a.playing && a.bpm == 120 && a.balloon.kind == K_BALLOON_TEMPO);   /* one tap: nothing yet */
    act(&a, K_ACT_PLAY, 0, 0, 1600);
    assert(!a.playing && a.bpm == 120);   /* 500 ms: 120 */
    act(&a, K_ACT_PLAY, 0, 0, 2050);      /* 450 ms: the mean of 500 and 450, 126 */
    assert(a.bpm == 126);
    act(&a, K_ACT_PLAY, 0, 0, 2500);
    act(&a, K_ACT_PLAY, 0, 0, 2950);      /* five taps: the last four, gaps 450 450 450: 133 */
    assert(a.bpm == 133 && a.tap_n == 5);
    k_tick(&a, 3000);
    assert(!a.tools_open && !a.menu_open);   /* (tapped: the hold raises no picker) */
    act(&a, K_ACT_PAGE_GROUP_UP, K_GROUP_PATTERN, 0, 3100);
    assert(a.page == pg && !a.playing && !a.rows_view);
    /* a pause starts again; held long first (the picker rises), the first tap shuts it */
    act(&a, K_ACT_PAGE_GROUP_DOWN, K_GROUP_PATTERN, 0, 6000);
    k_tick(&a, 6600);
    assert(a.menu_open && a.menu_is_hold);
    act(&a, K_ACT_PLAY, 0, 0, 6700);
    assert(!a.menu_open && !a.menu_is_hold && a.tap_n == 1 && a.bpm == 133);
    act(&a, K_ACT_PLAY, 0, 0, 7700);      /* 1 s: 60 */
    assert(a.bpm == 60);
    act(&a, K_ACT_PAGE_GROUP_UP, K_GROUP_PATTERN, 0, 7800);
    assert(!a.tools_open && !a.playing);
    /* the ends: 40 .. 240 */
    a.tap_n = 0;
    k_tap_tempo(&a, 10000); k_tap_tempo(&a, 10100);
    assert(a.bpm == 240);
    a.tap_n = 0;
    k_tap_tempo(&a, 20000); k_tap_tempo(&a, 21900);
    assert(a.bpm == 40);
    /* an outside clock leads: taps counted, the tempo left */
    a.clock_src = 1; a.tap_n = 0; a.bpm = 100;
    k_tap_tempo(&a, 30000); k_tap_tempo(&a, 30500);
    assert(a.bpm == 100);
    a.clock_src = 0;
    /* PLAY alone still plays */
    act(&a, K_ACT_PLAY, 0, 0, 40000);
    assert(a.playing);
}

/* ARP's Hold: keys let go keep the arp going; a key after all were let go starts a new set; Hold off or a stop lets them go */
static int live_n(const KAudio *au, int t) { int i, n = 0; for (i = 0; i < K_ARP_LIVE_MAX; i++) n += au->arp_live[t][i].vel != 0; return n; }
static void test_arp_hold(void)
{
    static KApp a;
    static KAudio au;
    static int32_t buf[2 * 2048];
    int t, i;
    uint64_t was;
    k_init(&a);
    t = synth_track(&a); to_track(&a, t);
    for (i = 0; i < 4; i++) a.steps[t][i] = 0;
    assert(a.params[t][K_PAGE_ARP][4] == 0 && k_param_count(K_PAGE_ARP) == 5);
    a.params[t][K_PAGE_ARP][0] = 1; a.params[t][K_PAGE_ARP][4] = 1;   /* Up, Hold */
    k_audio_init(&au, 48000); k_audio_sync(&au, &a);
    assert(au.arp_hold[t]);
    k_audio_note(&au, t, 60, 100, 1); k_audio_note(&au, t, 64, 100, 1);
    k_audio_render_s32(&au, buf, 2048);
    k_audio_note(&au, t, 60, 0, 0); k_audio_note(&au, t, 64, 0, 0);
    assert(live_n(&au, t) == 2);   /* let go: kept */
    was = au.triggers[t];
    for (i = 0; i < 12; i++) k_audio_render_s32(&au, buf, 2048);
    assert(au.triggers[t] > was);  /* and still playing */
    k_audio_note(&au, t, 67, 100, 1);   /* a key after all were let go: the set is new */
    { int k, only = 1; for (k = 0; k < K_ARP_LIVE_MAX; k++) if (au.arp_live[t][k].vel && au.arp_live[t][k].note != 67) only = 0; assert(only && live_n(&au, t) == 1); }
    k_audio_note(&au, t, 69, 100, 1);   /* a second while the first is down: added */
    assert(live_n(&au, t) == 2);
    k_audio_note(&au, t, 67, 0, 0); k_audio_note(&au, t, 69, 0, 0);
    assert(live_n(&au, t) == 2);
    a.params[t][K_PAGE_ARP][4] = 0; k_audio_sync(&au, &a);   /* Hold off: let go */
    assert(live_n(&au, t) == 0);
    /* the transport stopped: what Hold kept goes */
    a.params[t][K_PAGE_ARP][4] = 1; a.playing = 1; k_audio_sync(&au, &a);
    k_audio_render_s32(&au, buf, 256);
    k_audio_note(&au, t, 60, 100, 1); k_audio_note(&au, t, 60, 0, 0);
    assert(live_n(&au, t) == 1);
    a.playing = 0; k_audio_sync(&au, &a);
    assert(live_n(&au, t) == 0);
    /* the arp turned off: kept keys do not hang on as held notes */
    k_audio_note(&au, t, 62, 100, 1); k_audio_note(&au, t, 62, 0, 0);
    a.params[t][K_PAGE_ARP][0] = 0; k_audio_sync(&au, &a);
    assert(live_n(&au, t) == 0);
}

/* a drum track's lane muted: SEQ held + its black key; its steps silent, the grid dims it; GLO + a black key still mutes the track */
static void test_lane_mute(void)
{
    static KApp a;
    static KAudio au;
    static int32_t buf[2 * 4096];
    int t, got[128], i;
    uint8_t m[3];
    KPage pg;
    k_init(&a);
    for (t = 0; t < K_TRACKS && !k_is_drum(&a, t); t++) {}
    if (t == K_TRACKS) { a.sound[1] = K_ENGINE_COUNT - 1; t = 1; }   /* (the drum engine last) */
    assert(k_is_drum(&a, t));
    to_track(&a, t);
    k_open_page(&a, K_PAGE_DRUM);
    pg = a.page;
    for (i = 0; i < 4; i++) a.steps[0][i] = 0;
    for (i = 0; i < K_LANES; i++) k_lane_step_set(&a, t, i, 0, i == 0 || i == 2);   /* lanes 1 and 3 on the first step, alone */
    act(&a, K_ACT_PAGE_GROUP_DOWN, K_GROUP_PATTERN, 0, 100);
    act(&a, K_ACT_KEY, K_STEPS + 2, 1, 120);
    assert(a.lane_mute[t] == 4 && k_key_lit(&a, K_STEPS + 0) && !k_key_lit(&a, K_STEPS + 2));   /* (SEQ held: the lanes sounding lit) */
    act(&a, K_ACT_KEY, K_STEPS + 2, 0, 140);
    act(&a, K_ACT_PAGE_GROUP_UP, K_GROUP_PATTERN, 0, 160);
    assert(a.page == pg && !a.rows_view && a.cur_lane[t] == 0);   /* (no page turned, the lane in hand kept) */
    act(&a, K_ACT_PAGE_GROUP_DOWN, K_GROUP_GLO, 0, 200);   /* GLO + a black key: still the track's mute */
    act(&a, K_ACT_KEY, K_STEPS + t, 1, 210); act(&a, K_ACT_KEY, K_STEPS + t, 0, 220);
    act(&a, K_ACT_PAGE_GROUP_UP, K_GROUP_GLO, 0, 230);
    assert((a.mute >> t) & 1);
    a.mute = 0;
    memset(got, 0, sizeof got);
    a.playing = 1; a.bpm = 120;
    k_audio_init(&au, 48000); k_audio_sync(&au, &a); au.mo_on = 1;
    k_audio_render_s32(&au, buf, 4096);
    while (k_audio_midi_pop(&au, m)) if ((m[0] & 0xF0) == 0x90 && m[2]) got[m[1]]++;
    assert(got[k_audio_gm_drum[0]] == 1 && got[k_audio_gm_drum[2]] == 0);   /* lane 3 muted: not played */
    a.playing = 0;
    act(&a, K_ACT_PAGE_GROUP_DOWN, K_GROUP_PATTERN, 0, 300);
    act(&a, K_ACT_KEY, K_STEPS + 2, 1, 310); act(&a, K_ACT_KEY, K_STEPS + 2, 0, 320);
    act(&a, K_ACT_PAGE_GROUP_UP, K_GROUP_PATTERN, 0, 330);
    assert(a.lane_mute[t] == 0);
}

/* Continue: HOME held + PLAY starts from the step after the last one played, MIDI Continue out; PLAY alone from the bar's first */
static void test_continue(void)
{
    static KApp a;
    static KAudio au;
    static int32_t buf[2 * 256];
    uint8_t m[3];
    int start, cont;
    KPage pg;
    k_init(&a);
    a.bpm = 120;
    k_open_page(&a, K_PAGE_MIXER);
    pg = a.page;
    act(&a, K_ACT_PLAY, 0, 0, 1000);
    k_tick(&a, 1000 + 5 * 125 + 10);   /* the sixth step (125 ms a step at 120) */
    assert(a.step == 5);
    act(&a, K_ACT_PLAY, 0, 0, 1700);
    assert(!a.playing && a.stop_step == 6);
    act(&a, K_ACT_HOME_DOWN, 0, 0, 2000);
    act(&a, K_ACT_PLAY, 0, 0, 2050);
    act(&a, K_ACT_HOME_UP, 0, 0, 2100);
    assert(a.playing && a.play_cont && a.play_from == 6 && a.page == pg);   /* (HOME's release: no page) */
    k_tick(&a, 2051);
    assert(a.step == 6);
    k_tick(&a, 2050 + 125 + 1);
    assert(a.step == 7);
    k_audio_init(&au, 48000); k_audio_sync(&au, &a); au.mo_on = 1;
    k_audio_render_s32(&au, buf, 64);
    assert(au.current_step == 6);
    start = cont = 0;
    while (k_audio_midi_pop(&au, m)) { start |= m[0] == 0xFA; cont |= m[0] == 0xFB; }
    assert(cont && !start);
    act(&a, K_ACT_PLAY, 0, 0, 3000);   /* stopped (the sixth again: the app's own clock said 7) */
    assert(!a.playing);
    k_audio_sync(&au, &a); k_audio_render_s32(&au, buf, 64);
    while (k_audio_midi_pop(&au, m)) {}
    act(&a, K_ACT_PLAY, 0, 0, 4000);   /* PLAY alone: from the first, Start */
    assert(a.playing && !a.play_cont && a.play_from == 0);
    k_tick(&a, 4001); assert(a.step == 0);
    k_audio_sync(&au, &a); au.mo_on = 1; k_audio_render_s32(&au, buf, 64);
    assert(au.current_step == 0);
    start = cont = 0;
    while (k_audio_midi_pop(&au, m)) { start |= m[0] == 0xFA; cont |= m[0] == 0xFB; }
    assert(start && !cont);
    /* playing, HOME held + PLAY stops, as PLAY */
    act(&a, K_ACT_HOME_DOWN, 0, 0, 5000);
    act(&a, K_ACT_PLAY, 0, 0, 5010);
    act(&a, K_ACT_HOME_UP, 0, 0, 5020);
    assert(!a.playing);
}

/* Dynamite's All on a synth track: every pattern emptied (their chances too); UNDO puts them back, again empties them */
static int notes_in(const KApp *a, int t, int p) { int i, n = 0; for (i = 0; i < K_ROLL_NOTES; i++) n += a->roll[t][i].len && (a->roll[t][i].at >> 4) == p; return n; }
static void test_clear_all(void)
{
    static KApp a;
    int t, p, before[4];
    k_init(&a);
    t = synth_track(&a); to_track(&a, t);
    for (p = 0; p < 4; p++) { k_roll_fill(&a, t, p, 0x1111u << (p & 1), 60 + p); a.chance[t][p] = 0x5u << (2 * p); before[p] = notes_in(&a, t, p); assert(before[p] == 4); }
    assert(!strcmp(k_tool_val_name(K_TOOL_CLEAR, 0, 0), "PATTERNS") && !strcmp(k_tool_val_name(K_TOOL_CLEAR, 0, 1), "LANES"));
    a.tool_x[K_TOOL_CLEAR] = 1;
    { char b[16]; k_tool_val_text(&a, K_TOOL_CLEAR, 0, b, sizeof b); assert(!strcmp(b, "All")); }
    k_seq_tool(&a, K_TOOL_CLEAR, 1, 0);
    for (p = 0; p < 4; p++) assert(notes_in(&a, t, p) == 0 && a.steps[t][p] == 0 && a.chance[t][p] == 0);
    assert(k_seq_tool(&a, K_TOOL_UNDO, 0, 0));
    for (p = 0; p < 4; p++) assert(notes_in(&a, t, p) == before[p] && a.steps[t][p] && a.chance[t][p] == 0x5u << (2 * p));
    assert(k_hist_redo(&a));   /* (forward: done again; D7) */
    for (p = 0; p < 4; p++) assert(notes_in(&a, t, p) == 0 && a.chance[t][p] == 0);
    k_seq_tool(&a, K_TOOL_UNDO, 0, 0);
    /* One: the pattern in hand only, as before */
    a.pattern[t] = 2;
    k_seq_tool(&a, K_TOOL_CLEAR, 0, 0);
    assert(notes_in(&a, t, 2) == 0 && notes_in(&a, t, 1) == 4 && a.chance[t][1] == 0x5u << 2);
    k_seq_tool(&a, K_TOOL_UNDO, 0, 0);
    assert(notes_in(&a, t, 2) == 4 && a.chance[t][2] == 0x5u << 4);
}

static void test_chord(void)
{
    KApp a; uint8_t out[4]; int n, t;
    k_init(&a);
    t = synth_track(&a);
    a.track = t;
    a.params[t][K_PAGE_SCL][1] = 1;   /* C major */
    a.params[t][K_PAGE_CHORD][0] = 1; /* Dia3 */
    n = k_chord_notes(&a, t, 60, out, 4);
    assert(n == 3 && out[0] == 60 && out[1] == 64 && out[2] == 67);
    a.params[t][K_PAGE_VOICE][0] = 1;   /* Mono: the root alone */
    assert(k_chord_notes(&a, t, 60, out, 4) == 1 && out[0] == 60);
    a.params[t][K_PAGE_VOICE][0] = 0;
    a.params[t][K_PAGE_CHORD][0] = 0;
    assert(k_chord_notes(&a, t, 62, out, 4) == 1 && out[0] == 62);
}

int main(void)
{
    test_clear_all();
    test_continue();
    test_lane_mute();
    test_arp_hold();
    test_tap();
    test_velocity();
    test_reset();
    test_scale();
    test_chord();
    {   /* REC while playing writes motion at the step, and stop puts the sound's own value back */
        static KApp a; int was;
        k_init(&a); k_open_page(&a, K_PAGE_SOUND); a.track = 0;
        was = a.params[0][K_PAGE_SOUND][4];
        a.recording = 1; a.playing = 1; a.step = 3;
        k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 0, 8, 10});
        assert(a.n_motion == 1 && a.params[0][K_PAGE_SOUND][4] != was);
        k_dispatch(&a, (KAction){K_ACT_PLAY, 0, 0, 20});
        assert(!a.playing && a.params[0][K_PAGE_SOUND][4] == was && a.n_motion == 1);
        k_open_page(&a, K_PAGE_STEP);
        k_dispatch(&a, (KAction){K_ACT_PAGE_GROUP_DOWN, K_GROUP_PATTERN, 0, 100});
        k_dispatch(&a, (KAction){K_ACT_PAGE_GROUP_UP, K_GROUP_PATTERN, 0, 140});
        assert(a.page == K_PAGE_MOTION);
        k_dispatch(&a, (KAction){K_ACT_ACCEPT, 0, 0, 150});
        assert(a.n_motion == 0);
        assert(k_motion_set(&a, 0, 2, 0, 12, 30) && k_motion_set(&a, 0, 6, 0, 12, 80));
        k_dispatch(&a, (KAction){K_ACT_TYPE_DELTA, 1, 0, 160});
        assert(a.n_motion == 0);
    }
    {   /* automation: a point in its three modes, moved between the pools (hold and smooth: motion; step: a lock) */
        static KApp a; KAutoRow row[K_MOTIONS + K_LOCKS]; int n, v, locks;
        k_init(&a);
        locks = a.n_locks;
        assert(k_motion_set(&a, 0, 2, 0, 12, 30));
        n = k_auto_rows(&a, 0, 0, row, K_MOTIONS + K_LOCKS);
        assert(n == 1 && row[0].mode == K_AUTO_HOLD);
        assert(k_auto_mode(&a, 0, &row[0], K_AUTO_SMOOTH));
        n = k_auto_rows(&a, 0, 0, row, K_MOTIONS + K_LOCKS);
        assert(n == 1 && row[0].mode == K_AUTO_SMOOTH && row[0].lane == 0 && a.n_motion == 1);
        assert(k_motion_find(&a, 0, 2, 0, 12) == 0);                   /* the flag does not hide it */
        assert(k_motion_set(&a, 0, 2, 0, 12, 40) && (a.motion[0].lane & K_MOTION_SMOOTH));   /* a new value keeps it smooth */
        v = a.motion[0].v;
        n = k_auto_rows(&a, 0, 0, row, K_MOTIONS + K_LOCKS);
        assert(k_auto_mode(&a, 0, &row[0], K_AUTO_LOCK));
        assert(a.n_motion == 0 && a.n_locks == locks + 1 && k_lock_find(&a, 0, 2, 0, 12) >= 0);
        n = k_auto_rows(&a, 0, 0, row, K_MOTIONS + K_LOCKS);
        assert(n == 1 && row[0].mode == K_AUTO_LOCK && row[0].v == v);
        assert(k_auto_mode(&a, 0, &row[0], K_AUTO_HOLD));
        assert(a.n_locks == locks && a.n_motion == 1 && a.motion[0].v == v && !(a.motion[0].lane & K_MOTION_SMOOTH));
    }
    test_knob_speed();
    printf("play_test ok\n");
    return 0;
}
