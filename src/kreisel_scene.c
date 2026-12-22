/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Scenes and the chain: sixteen scenes, each what every track plays (a pattern or a rest), launched
 * from GLO + a white key; the chain (the song) of scenes and their bars, played by PLAY on SONG; what has sounded since PLAY, which SONG's
 * tool Take makes the chain. Launching while playing waits for the next bar (KApp.scene_next, taken by the audio: kreisel_audio.c). */
#include "kreisel.h"
#include <string.h>

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int k_scene_used(const KApp *a, int s)
{
    int t;
    if ((unsigned)s >= K_SCENES) return 0;
    for (t = 0; t < K_TRACKS; t++) if (a->scene[s][t] != K_SCENE_FREE) return 1;
    return 0;
}
int k_scene_store(KApp *a, int s)
{
    int t;
    if ((unsigned)s >= K_SCENES) return 0;
    for (t = 0; t < K_TRACKS; t++) a->scene[s][t] = (uint8_t)((a->rest >> t & 1) ? K_SCENE_REST : a->pattern[t] & 3);
    return 1;
}
void k_scene_apply(KApp *a, int s)
{
    int t;
    if ((unsigned)s >= K_SCENES) return;
    for (t = 0; t < K_TRACKS; t++) {   /* (an unused scene, as a chain may name one: every track rests) */
        const int c = a->scene[s][t];
        a->pat_next[t] = 0;
        if (c < 4) { k_pattern_set(a, t, c); a->rest &= (uint8_t)~(1u << t); }
        else a->rest |= (uint8_t)(1u << t);
    }
    a->scene_now = (int8_t)s;
    if (a->scene_next == s) a->scene_next = -1;
}
static int scene_matches(const KApp *a, int s)   /* what sounds is scene s */
{
    int t;
    if (!k_scene_used(a, s)) return 0;
    for (t = 0; t < K_TRACKS; t++) {
        const int c = a->scene[s][t], r = a->rest >> t & 1;
        if (c >= 4 ? !r : (r || (a->pattern[t] & 3) != c)) return 0;
    }
    return 1;
}
void k_scene_find(KApp *a)
{
    int s;
    a->scene_now = -1;
    for (s = 0; s < K_SCENES && a->scene_now < 0; s++) if (scene_matches(a, s)) a->scene_now = (int8_t)s;
}
void k_scene_hand(KApp *a, int t)
{
    if ((unsigned)t < K_TRACKS) a->rest &= (uint8_t)~(1u << t);
    if (a->scene_now >= 0 && !scene_matches(a, a->scene_now)) a->scene_now = -1;
}
int k_scene_launch(KApp *a, int s, uint32_t ms)
{
    int t, waits = 0;
    if ((unsigned)s >= K_SCENES) return 0;
    if (!k_scene_used(a, s)) {   /* an empty scene: what sounds now kept in it (never over a used one: SONG's Store does that) */
        k_scene_store(a, s);
        a->scene_now = (int8_t)s;
        if (a->playing && !a->count_in && a->bars_played) k_hist_begin(a, s, a->bars_played - 1u);   /* (sounding since this bar, for Take) */
        k_balloon_show(&a->balloon, K_BALLOON_SCENE, ms);
        return 1;
    }
    if (a->playing && !a->count_in) {   /* playing: at the next bar, every track together (the audio takes scene_next) */
        if (a->scene_next == s) { a->scene_next = -1; k_balloon_show(&a->balloon, K_BALLOON_SCENE, ms); return 1; }   /* again: let go */
        a->chain_play = 0;   /* (the chain left: this scene loops) */
        for (t = 0; t < K_TRACKS; t++) waits |= a->pat_next[t];
        if (a->scene_now == s && a->scene_next < 0 && !waits) return 0;   /* (it sounds already) */
        a->scene_next = (int8_t)(a->scene_now == s && !waits ? -1 : s);
        memset(a->pat_next, 0, sizeof a->pat_next);   /* (a scene over the patterns asked for one by one) */
        k_balloon_show(&a->balloon, K_BALLOON_SCENE, ms);
        return 1;
    }
    k_scene_apply(a, s);   /* stopped (or counting in): at once */
    k_balloon_show(&a->balloon, K_BALLOON_SCENE, ms);
    return 1;
}

/* ---- the chain ---- */
int k_chain_len(const KApp *a)
{
    int n = 0;
    while (n < K_CHAIN && a->chain[n].bars) n++;
    return n;
}
int k_chain_entry(const KApp *a)
{
    if (a->page == K_PAGE_SONG && a->focused < a->focus_count && a->focus[a->focused].kind == K_NODE_SCENE) return a->focus[a->focused].index;
    return clampi(a->chain_pos, 0, k_chain_len(a));
}
int k_chain_insert(KApp *a, int at, int scene, int bars)
{
    const int n = k_chain_len(a);
    if (n >= K_CHAIN) return 0;
    at = clampi(at, 0, n);
    memmove(&a->chain[at + 1], &a->chain[at], (size_t)(n - at) * sizeof a->chain[0]);
    a->chain[at].scene = (uint8_t)clampi(scene, 0, K_SCENES - 1);
    a->chain[at].bars = (uint8_t)clampi(bars, 1, K_CHAIN_BARS);
    return 1;
}
int k_chain_delete(KApp *a, int at)
{
    const int n = k_chain_len(a);
    if (at < 0 || at >= n) return 0;
    memmove(&a->chain[at], &a->chain[at + 1], (size_t)(n - 1 - at) * sizeof a->chain[0]);
    a->chain[n - 1].scene = 0; a->chain[n - 1].bars = 0;
    return 1;
}

/* ---- what has sounded since PLAY (Take) ---- */
static void hist_close(KApp *a, unsigned bar0)   /* the last entry ends after bar0 bars (none of its own: it goes) */
{
    if (!a->hist_open || !a->hist_n) { a->hist_open = 0; return; }
    {
        KChainEntry *e = &a->hist[a->hist_n - 1];
        const int b = (int)bar0 - (int)a->hist_bar0;
        if (b <= 0) a->hist_n--;
        else e->bars = (uint8_t)(b > K_CHAIN_BARS ? K_CHAIN_BARS : b);
    }
    a->hist_open = 0;
}
void k_hist_begin(KApp *a, int s, unsigned bar0)
{
    k_hist_bars(a, bar0);   /* (the one before counted to here) */
    hist_close(a, bar0);
    if ((unsigned)s >= K_SCENES || a->hist_n >= K_HIST) return;   /* (none, or full: the first K_HIST kept) */
    a->hist[a->hist_n].scene = (uint8_t)s; a->hist[a->hist_n].bars = 0;
    a->hist_n++; a->hist_open = 1; a->hist_bar0 = (uint16_t)bar0;
}
void k_hist_bars(KApp *a, unsigned bars)
{
    while (a->hist_open && a->hist_n) {
        KChainEntry *e = &a->hist[a->hist_n - 1];
        const int b = (int)bars - (int)a->hist_bar0;
        if (b <= K_CHAIN_BARS) { e->bars = (uint8_t)(b < 0 ? 0 : b); return; }
        e->bars = K_CHAIN_BARS;   /* (longer than an entry holds: on in another of the same scene) */
        if (a->hist_n >= K_HIST) { a->hist_open = 0; return; }
        a->hist[a->hist_n].scene = e->scene; a->hist[a->hist_n].bars = 0;
        a->hist_n++; a->hist_bar0 = (uint16_t)(a->hist_bar0 + K_CHAIN_BARS);
    }
}
int k_chain_take(KApp *a)
{
    int i, n = 0;
    for (i = 0; i < a->hist_n; i++) if (a->hist[i].bars || (a->hist_open && i == a->hist_n - 1)) n++;
    if (!n) return 0;
    memset(a->chain, 0, sizeof a->chain);
    n = 0;
    for (i = 0; i < a->hist_n && n < K_CHAIN; i++) {
        const int b = a->hist[i].bars;
        if (!b && !(a->hist_open && i == a->hist_n - 1)) continue;
        a->chain[n].scene = a->hist[i].scene;
        a->chain[n].bars = (uint8_t)(b < 1 ? 1 : b);   /* (the one still in its first bar: a bar) */
        n++;
    }
    return 1;
}

/* ---- GLO held: the keys' lights, the strip ---- */
int k_glo_key_level(const KApp *a, int id)
{
    if (a->group_held == K_GROUP_FX && !a->tools_open && !a->menu_open) return id < 0 ? 0 : k_live_led(a, id, a->clock_ms) ? 64 : 0;   /* FX held: Live FX's (kreisel_live.c) */
    if (a->group_held != K_GROUP_GLO) return -1;
    if (id < 0) return 0;
    if (id < 16) {   /* the white keys: the scenes */
        if (id >= K_SCENES) return 0;
        if (a->scene_next == id) return (a->clock_ms / 300u) & 1u ? 0 : 64;   /* (as a yes or no blinks) */
        if (!k_scene_used(a, id)) return 0;
        return a->scene_now == id ? 64 : 16;
    }
    if (id < 20) {   /* the first four black keys: mutes */
        const int t = id - 16;
        if (t >= K_TRACKS || (a->mute >> t & 1)) return 0;
        return k_track_audible(a, t) && !(a->rest >> t & 1) ? 64 : 16;
    }
    if (id < 24) { const int t = id - 20; return t < K_TRACKS && (a->solo >> t & 1) ? 64 : 0; }   /* the next four: solos */
    return 0;
}
int k_strip_rise(const KApp *a, uint32_t now)
{
    uint32_t dt;
    if ((a->group_held != K_GROUP_GLO && a->group_held != K_GROUP_FX) || a->menu_open || a->settings_open || a->save_open || a->tools_open || a->name_open) return 0;
    dt = now - a->held_since_ms;
    if (dt < K_STRIP_MS) return 0;
    if (a->set_v[K_SET_ANIM]) return 256;   /* (Animation off: at once) */
    dt -= K_STRIP_MS;
    return dt >= 120u ? 256 : (int)(dt * 256u / 120u);
}
int k_home_strip_rise(const KApp *a, uint32_t now)   /* HOME held alone (no combo yet): its strip, as GLO's rises */
{
    uint32_t dt;
    if (!a->home_held || a->home_fired || a->menu_open || a->settings_open || a->save_open || a->tools_open || a->name_open || a->save_ask) return 0;
    dt = now - a->home_since;
    if (dt < K_STRIP_MS) return 0;
    if (a->set_v[K_SET_ANIM]) return 256;
    dt -= K_STRIP_MS;
    return dt >= 120u ? 256 : (int)(dt * 256u / 120u);
}

/* the steps left to the next bar (16 right after its start .. 1 in its last step), and the beats (4 .. 1); 0: not playing (a bar
 * counted in: the whole bar). The playhead is the sequencer's (KApp.step: the tempo's, or an external clock's) */
int k_bar_left(const KApp *a, int *beats)
{
    int left = 0;
    if (a->playing) left = a->step < 0 ? K_STEPS : K_STEPS - (a->step % K_STEPS);
    if (a->playing && a->count_in && a->step < 0) {   /* K4: the bar counted in, by the clock (its steps start at play_ms) */
        const int32_t ms = (int32_t)(a->play_ms - a->clock_ms);
        left = ms <= 0 ? 1 : (int)(((uint32_t)ms * (uint32_t)(a->bpm > 0 ? a->bpm : 120) + 14999u) / 15000u);   /* (a 16th: 15000 / bpm ms; up) */
        if (left > K_STEPS) left = K_STEPS;
    }
    if (beats) *beats = (left + 3) / 4;
    return left;
}
