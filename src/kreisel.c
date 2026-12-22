/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#include "kreisel_mul.h"
#include "kreisel.h"
#include "kreisel_save.h"
#include "kreisel_engine.h"
#include "kreisel_level.h"
#include "kreisel_clock.h"
#include "kreisel_plugin.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static const KPage groups[K_GROUP_COUNT][K_PAGE_COUNT] = {
    { K_PAGE_ROLL, K_PAGE_STEP, K_PAGE_MOTION },   /* SEQ: the piano roll (DRUM for a drum track: group_page), the step view, then the motion list */
    { K_PAGE_SONG, K_PAGE_BUS1, K_PAGE_BUS2 },   /* GLO: the song's own, SONG BUS 1 BUS 2 (the mixer is HOME's now) */
    { K_PAGE_SOUND, K_PAGE_SOUND, K_PAGE_SOUND },
    { K_PAGE_ENV1, K_PAGE_ENV2 },   /* ENV: each envelope with where it goes (ENV DEST's values, on the two pages) */
    { K_PAGE_FX },
    { K_PAGE_EDIT, K_PAGE_VOICE },   /* EDIT: the engine's second half, then the voice */
    { K_PAGE_LFO, K_PAGE_LFO2, K_PAGE_MOD },
    { K_PAGE_ARP, K_PAGE_SCL, K_PAGE_CHORD },
    { K_PAGE_HOME, K_PAGE_ROLL, K_PAGE_STEP, K_PAGE_MOTION, K_PAGE_SONG, K_PAGE_SOUND, K_PAGE_ENV1, K_PAGE_ENV2, K_PAGE_FX, K_PAGE_MIXER, K_PAGE_BUS1, K_PAGE_BUS2, K_PAGE_LFO, K_PAGE_ARP, K_PAGE_SCL, K_PAGE_TRACKS, K_PAGE_EDIT, K_PAGE_LFO2, K_PAGE_MOD, K_PAGE_VOICE, K_PAGE_CHORD }
};
static const int group_sizes[K_GROUP_COUNT] = {3, 3, 1, 2, 1, 2, 3, 3, 21};
static const char *page_names[K_PAGE_COUNT] = {
    "HOME", "STEP", "DRUM", "ROLL", "SONG", "SYNTH", "ENV 1", "ENV 2", "ENV DEST", "FX", "MIXER", "BUS 1", "BUS 2", "LFO", "ARP", "SCL", "CLOCK", "TRACKS", "EDIT",
    "LFO 2", "MOD", "VOICE", "CHORD", "MOTION"
};
static const char *group_names[K_GROUP_COUNT] = {"SEQ", "GLO", "SYNTH", "ENV", "FX", "EDIT", "LFO", "ARP", "PAGES"};

void k_balloon_show(KBalloon *b,KBalloonKind kind,uint32_t now) {
    int showing=b->kind==(int)kind && (int32_t)(now-b->held_ms)>=0 && (now-b->held_ms)<K_BALLOON_HOLD_MS+K_BALLOON_OUT_MS;
    if(!showing)b->in_ms=now;
    b->kind=(int)kind;b->held_ms=now;b->dir=0;   /* (from the top: only PRESETS' turn sets a side, after this) */
}
int k_balloon_alpha(const KBalloon *b,uint32_t now) {
    int32_t held=(int32_t)(now-b->held_ms),shown=(int32_t)(now-b->in_ms);   /* (a frame a little before the action's own clock: not negative) */
    if(!b->kind)return 0;
    if(now-b->held_ms>0x40000000u && b->held_ms-now>1000u)return 0;   /* (long gone: past 2^31 ms the difference would read as "a moment
                                                * ago" again; a frame a moment before the action's clock is not that) */
    if(held<0)held=0;
    if(shown<0)shown=0;
    if(held>=(int32_t)(K_BALLOON_HOLD_MS+K_BALLOON_OUT_MS))return 0;
    if(held>=(int32_t)K_BALLOON_HOLD_MS)return (int)(255-(held-(int32_t)K_BALLOON_HOLD_MS)*255/(int32_t)K_BALLOON_OUT_MS);
    (void)shown;   /* (it shows at once: no dissolve in, so nothing to blink while a knob turns) */
    return 255;
}
int k_balloon_active(const KBalloon *b,uint32_t now) { return b->kind && (now-b->held_ms<K_BALLOON_HOLD_MS+K_BALLOON_OUT_MS+50u || b->held_ms-now<1000u); }
                                                /* (unsigned: one shown 24 days ago is not showing; a frame a moment before the action's clock is) */
static int clamp(int n, int lo, int hi) { return n < lo ? lo : n > hi ? hi : n; }
static int wrap(int n, int size) { n %= size; return n < 0 ? n + size : n; }
const char *k_page_name(KPage page) { return (unsigned)page < K_PAGE_COUNT ? page_names[page] : "?"; }
const char *k_group_name(KPageGroup group) { return (unsigned)group < K_GROUP_COUNT ? group_names[group] : "?"; }
static int k_is_drum_sel(const KApp *a);
/* a page folded into another on this screen (K_LAY_SYNTH_ALL: SOUND shows the engine whole, its EDIT half, ENV and LFO): not a page
 * of its own there, so not in the list of all pages, and opening it opens SOUND */
int k_page_folded(const KApp *a, KPage p) {
    return (a->lay & K_LAY_SYNTH_ALL) && (p == K_PAGE_EDIT || p == K_PAGE_ENV1 || p == K_PAGE_ENV2 || p == K_PAGE_LFO);
}
static int all_count(const KApp *a);
static int group_count(const KApp *a, int g);
int k_menu_count(const KApp *a) {
    if (a->menu_group == K_GROUP_PATTERN) return (k_is_drum_sel(a) ? 2 : 3) + 1;   /* a drum track has no piano roll and no separate step view; the Tracker view is the last */
    if (a->menu_group == K_GROUP_ALL) return all_count(a) + ((a->lay & K_LAY_MENU_TRACKER) != 0);
    return group_count(a, a->menu_group);
}
int k_is_drum(const KApp *a, int t) { return k_engine_at(a->sound[t])->drum; }
static int k_is_drum_sel(const KApp *a) { return k_is_drum(a, a->track); }
KPage k_seq_page(const KApp *a) { return k_is_drum(a, a->track) ? K_PAGE_DRUM : K_PAGE_ROLL; }   /* a synth track: the piano roll; a drum track: its lanes */
/* the first page of SEQ (the second of the list of all pages) is the view of the track in hand: the piano roll, or DRUM for a drum engine; the
 * step view (STEP) is the second page of SEQ for a synth track */
static KPage group_page_raw(const KApp *a, int g, int i) { return (g == K_GROUP_PATTERN && i == 0) || (g == K_GROUP_ALL && i == 1) ? k_seq_page(a) : (g == K_GROUP_ALL && i == 2) ? K_PAGE_STEP : (g == K_GROUP_ALL && i == 3) ? K_PAGE_MOTION : groups[g][i]; }
static int all_listed(const KApp *a, KPage p) {   /* (the list of all pages: the folded ones, the hidden ones, the mixer for a K_LAY_PAGE_WORDS screen left out) */
    return !k_page_folded(a, p) && !k_page_hidden(a, p) && !((a->lay & K_LAY_PAGE_WORDS) && p == K_PAGE_MIXER);
}
static int all_count(const KApp *a) { int i, n = 0; for (i = 0; i < group_sizes[K_GROUP_ALL]; i++) n += all_listed(a, group_page_raw(a, K_GROUP_ALL, i)); return n; }
static int group_count(const KApp *a, int g) {   /* the pages the group has for this engine (a page it does without left out: ENV 1) */
    int k, n = 0;
    for (k = 0; k < group_sizes[g]; k++) n += !k_page_hidden(a, group_page_raw(a, g, k));
    return n;
}
static KPage group_page(const KApp *a, int g, int i) {
    int k, n = 0;
    KPage first = K_PAGE_HOME;
    if (g == K_GROUP_PATTERN && k_is_drum_sel(a)) return i <= 0 ? K_PAGE_DRUM : K_PAGE_MOTION;
    if (g != K_GROUP_ALL) {
        for (k = 0; k < group_sizes[g]; k++) {   /* (a page the engine does without is left out: the key opens the next) */
            const KPage p = group_page_raw(a, g, k);
            if (k_page_hidden(a, p)) continue;
            if (!n) first = p;
            if (n++ == i) return p;
        }
        return n ? first : group_page_raw(a, g, i);
    }
    for (k = 0; k < group_sizes[g]; k++) {   /* (the list of all pages: the folded ones left out) */
        const KPage p = group_page_raw(a, g, k);
        if (!all_listed(a, p)) continue;
        if (n++ == i) return p;
    }
    return K_PAGE_HOME;
}
int k_menu_tracker(const KApp *a, int i) {
    if (a->menu_group == K_GROUP_PATTERN) return i == (k_is_drum_sel(a) ? 2 : 3);   /* SEQ's picker: its last cell */
    return a->menu_group == K_GROUP_ALL && (a->lay & K_LAY_MENU_TRACKER) && i == all_count(a);
}
KPage k_menu_page(const KApp *a, int i) { return k_menu_tracker(a, i) ? (k_is_drum(a, a->track) ? K_PAGE_DRUM : K_PAGE_STEP) : group_page(a, a->menu_group, clamp(i, 0, k_menu_count(a)-1)); }
/* a cell of the list of pages opened: its page, and for the Tracker cell the table view of that page (rows_view) */
void k_open_tracker(KApp *a) { k_open_page(a, k_is_drum(a, a->track) ? K_PAGE_DRUM : K_PAGE_STEP); a->rows_view = 1; }
static void menu_goto(KApp *a, int i) { if (k_menu_tracker(a, i)) k_open_tracker(a); else { if (a->menu_group == K_GROUP_PATTERN) a->rows_view = 0; k_open_page(a, k_menu_page(a, i)); } }   /* (SEQ's picker: a page, not the tracker view) */
/* ---- the piano roll's notes (KApp.roll): a pool for the track's four patterns; steps[t][p] follows them ---- */
static void roll_bits(KApp *a, int t, int p) {
    int i; uint16_t b = 0;
    for (i = 0; i < K_ROLL_NOTES; i++) { const KNote *n = &a->roll[t][i]; if (n->len && (n->at >> 4) == p) b |= (uint16_t)(1u << (n->at & 15)); }
    a->steps[t][p] = b;
}
int k_roll_count(const KApp *a, int t, int p, int step) {
    int i, c = 0;
    if (t < 0 || t >= K_TRACKS) return 0;
    for (i = 0; i < K_ROLL_NOTES; i++) if (a->roll[t][i].len && a->roll[t][i].at == (uint8_t)(p << 4 | (step & 15))) c++;
    return c;
}
/* the steps a note from `step` may last: to the pattern's end, or to the next note on its row (lengthened, it stops at
 * the note it meets); in the tracker view, the next note of the track at any pitch (its column's next entry). self: the note itself */
static int len_room(const KApp *a, int t, int p, int step, int note, int self) {
    int i, room = K_STEPS - step;
    for (i = 0; i < K_ROLL_NOTES; i++) {
        const KNote *n = &a->roll[t][i];
        const int s = n->at & 15;
        if (i == self || !n->len || (n->at >> 4) != p || s <= step || (n->note != note && !a->rows_view)) continue;
        if (s - step < room) room = s - step;
    }
    return room;
}
int k_roll_add(KApp *a, int t, int p, int step, int note, int len, int vel) {
    int i, free_ = -1;
    if (t < 0 || t >= K_TRACKS || p < 0 || p > 3 || step < 0 || step >= K_STEPS || note < 0 || note > 127) return -1;
    len = clamp(len, 1, len_room(a, t, p, step, note, -1)); vel = clamp(vel, 1, 127);
    for (i = 0; i < K_ROLL_NOTES; i++) {
        KNote *n = &a->roll[t][i];
        if (n->len && n->at == (uint8_t)(p << 4 | step) && n->note == note) { n->len = (uint8_t)len; n->vel = (uint8_t)vel; return i; }
        if (!n->len && free_ < 0) free_ = i;
    }
    if (free_ < 0) {   /* K8: full: said, not silent (the balloon shakes, each refusal anew) */
        k_balloon_show(&a->balloon, K_BALLOON_FULL, a->clock_ms);
        a->balloon.in_ms = a->clock_ms;
        return -1;
    }
    a->roll[t][free_] = (KNote){(uint8_t)(p << 4 | step), (uint8_t)len, (uint8_t)note, (uint8_t)vel, 0};
    roll_bits(a, t, p);
    return free_;
}
int k_roll_left(const KApp *a, int t) {
    int i, n = 0;
    if (t < 0 || t >= K_TRACKS) return 0;
    for (i = 0; i < K_ROLL_NOTES; i++) n += !a->roll[t][i].len;
    return n;
}
int k_roll_at(const KApp *a, int t, int p, int step, int note) {
    int i, best = -1;
    if (t < 0 || t >= K_TRACKS) return -1;
    for (i = 0; i < K_ROLL_NOTES; i++) {
        const KNote *n = &a->roll[t][i];
        const int s0 = n->at & 15;
        if (!n->len || (n->at >> 4) != p || n->note != note || step < s0 || step >= s0 + n->len) continue;
        if (best < 0 || s0 > (a->roll[t][best].at & 15)) best = i;   /* (two over it: the later one, the one on top) */
    }
    return best;
}
void k_roll_set(KApp *a, int t, int slot, int step, int note, int len) {
    KNote *n;
    if (t < 0 || t >= K_TRACKS || slot < 0 || slot >= K_ROLL_NOTES || !a->roll[t][slot].len) return;
    n = &a->roll[t][slot];
    step = clamp(step, 0, K_STEPS - 1); note = clamp(note, 0, 127);
    {   /* a move onto another note (the same step and pitch): refused, the note stays (2026-11-12: two made one) */
        int o;
        for (o = 0; o < K_ROLL_NOTES; o++)
            if (o != slot && a->roll[t][o].len && a->roll[t][o].at == (uint8_t)((n->at & 0xF0) | step) && a->roll[t][o].note == note) return;
    }
    n->at = (uint8_t)((n->at & 0xF0) | step); n->note = (uint8_t)note;
    n->len = (uint8_t)clamp(len, 1, len_room(a, t, n->at >> 4, step, n->note, slot));   /* (it stops at the next note it meets) */
    roll_bits(a, t, n->at >> 4);
}
/* ROLL's Time: the note in hand (rsel) moved d twelfths of a step. Its nudge takes the twelfths; past +6 it goes on as -5 of the next step,
 * past -5 as +6 of the previous (the notes' own step, nudge -5 .. +6, is the one place a note's time lives). Its length and the chord's other
 * notes stay; a step that cannot take it (the end of the pattern, the length not fitting, the same pitch there) stops the note at the
 * edge of the step it is on. The cursor follows. The first turn of a touch keeps the track for UNDO. 1 if it moved */
int k_roll_time_value(const KApp *a, int t) {
    const int sl = a->rsel[t];
    if (sl >= 0 && sl < K_ROLL_NOTES && a->roll[t][sl].len) return (a->roll[t][sl].at & 15) * 12 + K_FX_NUDGE(a->roll[t][sl].fx);
    return (a->cur[t] & 15) * 12;
}
int k_roll_time(KApp *a, int t, int d) {
    KNote *n;
    int s0, v, s1, o, to;
    if (t < 0 || t >= K_TRACKS || !d || k_is_drum(a, t)) return 0;
    if (a->rsel[t] < 0 || a->rsel[t] >= K_ROLL_NOTES || !a->roll[t][a->rsel[t]].len) return 0;
    n = &a->roll[t][a->rsel[t]];
    s0 = n->at & 15;
    v = clamp(s0 * 12 + K_FX_NUDGE(n->fx) + d, K_NUDGE_MIN, (K_STEPS - 1) * 12 + K_NUDGE_MAX);
    s1 = (v + 5) / 12;
    if (s1 != s0) {   /* another step: it must take the note (its length in the pattern, no same pitch there) */
        int ok = s1 + n->len <= K_STEPS && len_room(a, t, n->at >> 4, s1, n->note, a->rsel[t]) >= n->len;
        for (o = 0; ok && o < K_ROLL_NOTES; o++)
            if (o != a->rsel[t] && a->roll[t][o].len && a->roll[t][o].at == (uint8_t)((n->at & 0xF0) | s1) && a->roll[t][o].note == n->note) ok = 0;
        if (!ok) { s1 = s0; v = s0 * 12 + (d > 0 ? K_NUDGE_MAX : K_NUDGE_MIN); }
    }
    to = v - s1 * 12;
    if (s1 == s0 && to == K_FX_NUDGE(n->fx)) return 0;
    if (!a->time_kept || a->clock_ms - a->time_ms >= K_GHOST_MS) k_undo_keep_roll(a, t);
    a->time_kept = 1; a->time_ms = a->clock_ms;
    n->fx = K_FX_MAKE(to, K_FX_RATCHET(n->fx));
    if (s1 != s0) {
        n->at = (uint8_t)((n->at & 0xF0) | s1);
        roll_bits(a, t, n->at >> 4);
        a->cur[t] = (KVal)s1;
    }
    return 1;
}
int k_roll_shift(KApp *a, int t, uint64_t sel, int ds, int dn, int keep) {
    int i, o, any = 0;
    if (t < 0 || t >= K_TRACKS || (!ds && !dn)) return 0;
    for (i = 0; i < K_ROLL_NOTES; i++) {   /* every one must fit: in the pattern, on no note that stays */
        const KNote *n = &a->roll[t][i];
        int s1, n1;
        if (!(sel >> i & 1u) || !n->len) continue;
        s1 = (n->at & 15) + ds; n1 = n->note + dn;
        if (s1 < 0 || s1 + n->len > K_STEPS || n1 < 0 || n1 > 127) return 0;
        for (o = 0; o < K_ROLL_NOTES; o++)
            if (!(sel >> o & 1u) && a->roll[t][o].len && a->roll[t][o].at == (uint8_t)((n->at & 0xF0) | s1) && a->roll[t][o].note == n1) return 0;
        any = 1;
    }
    if (!any) return 0;
    if (keep) k_undo_keep_roll(a, t);
    for (i = 0; i < K_ROLL_NOTES; i++) {
        KNote *n = &a->roll[t][i];
        if (!(sel >> i & 1u) || !n->len) continue;
        n->at = (uint8_t)((n->at & 0xF0) | ((n->at & 15) + ds)); n->note = (uint8_t)(n->note + dn);
    }
    for (i = 0; i < 4; i++) roll_bits(a, t, i);
    return 1;
}
uint64_t k_roll_dup(KApp *a, int t, uint64_t sel, int ds) {
    uint64_t out = 0;
    int i, need = 0;
    if (t < 0 || t >= K_TRACKS) return 0;
    for (i = 0; i < K_ROLL_NOTES; i++) {
        const KNote *n = &a->roll[t][i];
        if (!(sel >> i & 1u) || !n->len) continue;
        if ((n->at & 15) + ds < 0 || (n->at & 15) + ds + n->len > K_STEPS) return 0;   /* (past the pattern: none) */
        need++;
    }
    if (!need || need > k_roll_left(a, t)) { if (need) { k_balloon_show(&a->balloon, K_BALLOON_FULL, a->clock_ms); a->balloon.in_ms = a->clock_ms; } return 0; }
    k_undo_keep_roll(a, t);
    for (i = 0; i < K_ROLL_NOTES; i++) {
        const KNote n = a->roll[t][i];
        int s;
        if (!(sel >> i & 1u) || !n.len) continue;
        s = k_roll_add(a, t, n.at >> 4, (n.at & 15) + ds, n.note, n.len, n.vel);
        if (s >= 0) { a->roll[t][s].fx = n.fx; out |= (uint64_t)1 << s; }
    }
    return out;
}
int k_roll_remove_sel(KApp *a, int t, uint64_t sel) {
    int i, any = 0;
    if (t < 0 || t >= K_TRACKS) return 0;
    for (i = 0; i < K_ROLL_NOTES; i++) if ((sel >> i & 1u) && a->roll[t][i].len) any = 1;
    if (!any) return 0;
    k_undo_keep_roll(a, t);
    for (i = 0; i < K_ROLL_NOTES; i++) if ((sel >> i & 1u) && a->roll[t][i].len) k_roll_remove(a, t, i);
    return 1;
}
void k_roll_remove(KApp *a, int t, int slot) {
    int p;
    if (t < 0 || t >= K_TRACKS || slot < 0 || slot >= K_ROLL_NOTES || !a->roll[t][slot].len) return;
    p = a->roll[t][slot].at >> 4;
    a->roll[t][slot].len = 0;
    if (a->rsel[t] == slot) a->rsel[t] = -1;
    roll_bits(a, t, p);
}
void k_roll_clear(KApp *a, int t, int p, int step) {
    int i;
    if (t < 0 || t >= K_TRACKS) return;
    for (i = 0; i < K_ROLL_NOTES; i++) if (a->roll[t][i].len && a->roll[t][i].at == (uint8_t)(p << 4 | (step & 15))) { a->roll[t][i].len = 0; if (a->rsel[t] == i) a->rsel[t] = -1; }
    roll_bits(a, t, p);
}
void k_roll_fill(KApp *a, int t, int p, unsigned bits, int note) {
    int i;
    if (t < 0 || t >= K_TRACKS || p < 0 || p > 3) return;
    for (i = 0; i < K_ROLL_NOTES; i++) if (a->roll[t][i].len && (a->roll[t][i].at >> 4) == p) a->roll[t][i].len = 0;
    for (i = 0; i < K_STEPS; i++) if (bits >> i & 1u) k_roll_add(a, t, p, i, note, 1, 100);
    roll_bits(a, t, p);
    a->rsel[t] = -1;
}
/* ROLL's note in hand: the step in hand's lowest (its knobs then turn it), none when the step is empty (they set the next one's) */
static void roll_pick(KApp *a, int t) {
    int i, best = -1;
    const uint8_t at = (uint8_t)(a->pattern[t] << 4 | (a->cur[t] & 15));
    for (i = 0; i < K_ROLL_NOTES; i++) if (a->roll[t][i].len && a->roll[t][i].at == at && (best < 0 || a->roll[t][i].note < a->roll[t][best].note)) best = i;
    if (a->rsel[t] >= 0 && a->rsel[t] < K_ROLL_NOTES && a->roll[t][a->rsel[t]].len && a->roll[t][a->rsel[t]].at == at) best = a->rsel[t];   /* (the one picked, kept) */
    a->rsel[t] = best;
    if (best >= 0) { a->rnote[t] = a->roll[t][best].note; a->rlen[t] = a->roll[t][best].len; a->rvel[t] = a->roll[t][best].vel; }
}
/* the roll as cells (K_LAY_ROLL_CELLS, the Zero), on arriving at it or another track: its window follows the note in hand, so when
 * that is far from every note of the pattern (a fresh track's C4 over a bass line in A1) it goes to them: the step in hand's note,
 * else the middle of the pattern's (2026-11-19, the demo's track 1 on the device showed an empty grid). The FM-1's roll centres on
 * the notes itself: untouched there */
#ifndef KREISEL_BITMAP_FONT   /* (not in the FM-1's build: it has no cells layout) */
static void roll_aim(KApp *a) {
    const int t = a->track;
    int i, lo = 128, hi = -1;
    const int pat = a->pattern[t];
    if (!(a->lay & K_LAY_ROLL_CELLS) || a->page != K_PAGE_ROLL || k_is_drum(a, t)) return;
    for (i = 0; i < K_ROLL_NOTES; i++) if (a->roll[t][i].len && (a->roll[t][i].at >> 4) == pat) {
        if (a->roll[t][i].note < lo) lo = a->roll[t][i].note;
        if (a->roll[t][i].note > hi) hi = a->roll[t][i].note;
    }
    if (hi < 0 || (a->rnote[t] >= lo - 4 && a->rnote[t] <= hi + 4)) return;
    a->rnote[t] = (lo + hi) / 2;
    roll_pick(a, t);   /* (a note on the step in hand: that one) */
}
#else
#define roll_aim(a) ((void)(a))
#endif
void k_roll_select(KApp *a, int t, int slot) {
    if (t < 0 || t >= K_TRACKS) return;
    if (slot < 0 || slot >= K_ROLL_NOTES || !a->roll[t][slot].len) { a->rsel[t] = -1; return; }
    a->rsel[t] = slot; a->cur[t] = a->roll[t][slot].at & 15;
    a->rnote[t] = a->roll[t][slot].note; a->rlen[t] = a->roll[t][slot].len; a->rvel[t] = a->roll[t][slot].vel;
}
/* ROLL's knobs turned: the note in hand takes them (its step stays; a note onto another's pitch there takes that one's place) */
static void roll_commit(KApp *a, int t) {
    KNote *n;
    int o;
    if (a->rsel[t] < 0 || a->rsel[t] >= K_ROLL_NOTES || !a->roll[t][a->rsel[t]].len) return;
    n = &a->roll[t][a->rsel[t]];
    a->rnote[t] = clamp(a->rnote[t], 0, 127); a->rvel[t] = clamp(a->rvel[t], 1, 127);
    {   /* a pitch another note of the step holds is passed over, the way NOTE turns (2026-11-12: it took that note away: a chord lost
         * a note as NOTE went through it); none free that way: it stays */
        const int d = a->rnote[t] > n->note ? 1 : -1;
        int q = a->rnote[t], busy = 1;
        while (busy && q >= 0 && q <= 127) {
            busy = 0;
            for (o = 0; o < K_ROLL_NOTES; o++) if (o != a->rsel[t] && a->roll[t][o].len && a->roll[t][o].at == n->at && a->roll[t][o].note == q) { busy = 1; break; }
            if (busy) q += d;
        }
        a->rnote[t] = q >= 0 && q <= 127 ? q : n->note;
    }
    a->rlen[t] = clamp(a->rlen[t], 1, len_room(a, t, n->at >> 4, n->at & 15, a->rnote[t], a->rsel[t]));   /* (it stops at the next note it meets) */
    if (n->note == a->rnote[t] && n->len == a->rlen[t] && n->vel == a->rvel[t]) return;
    n->note = (uint8_t)a->rnote[t]; n->len = (uint8_t)a->rlen[t]; n->vel = (uint8_t)a->rvel[t];
}
/* a step switched (STEP, ROLL's cell): its notes gone, or the note in hand's pitch, length and velocity put there */
static void step_toggle(KApp *a, int t, int s) {
    const int p = a->pattern[t];
    a->cur[t] = s;
    if (k_roll_count(a, t, p, s)) {   /* (D7: each note taken an entry, together one undo) */
        int i, first = 1;
        for (i = 0; i < K_ROLL_NOTES; i++) if (a->roll[t][i].len && a->roll[t][i].at == (uint8_t)(p << 4 | (s & 15))) { a->hist_chain = (uint8_t)!first; k_hist_note(a, t, i, 0); first = 0; }
        k_roll_clear(a, t, p, s); k_step_forget(a, t, (p & 3) << 4 | s, 0);
    }
    else { a->rsel[t] = k_roll_add(a, t, p, s, a->rnote[t], a->rlen[t], a->rvel[t]); k_hist_note(a, t, a->rsel[t], 1); }
    roll_pick(a, t);
}
int k_lane_step_set(KApp *a, int t, int l, int s, int on) {
    uint16_t m;
    if ((unsigned)t >= K_TRACKS || (unsigned)l >= K_LANES || (unsigned)s >= K_STEPS) return 0;
    m = (uint16_t)(1u << s);
    if (!!(a->lane_on[t][l] & m) == !!on) return 0;
    a->lane_on[t][l] ^= m;
    k_hist_lane(a, t, l, s);   /* (D7) */
    if (!on) k_step_forget(a, t, (a->pattern[t] & 3) << 4 | s, l);   /* (its locks, timing and strength go with it) */
    return 1;
}
int k_lane_step_toggle(KApp *a, int t, int l, int s) {
    if ((unsigned)t >= K_TRACKS || (unsigned)l >= K_LANES || (unsigned)s >= K_STEPS) return 0;
    a->cur[t] = (KVal)s;   /* (the step in hand: a tool's, CHANCE) */
    return k_lane_step_set(a, t, l, s, !((a->lane_on[t][l] >> s) & 1));
}
int k_chance(const KApp *a, int t, int p, int s) {
    if ((unsigned)t >= K_TRACKS || (unsigned)p >= 4 || (unsigned)s >= K_STEPS) return 0;
    return (int)(a->chance[t][p] >> (4 * s) & 15u);
}
int k_chance_set(KApp *a, int t, int p, int s, int c) {
    uint64_t w;
    if ((unsigned)t >= K_TRACKS || (unsigned)p >= 4 || (unsigned)s >= K_STEPS) return 0;
    c = c < 0 ? 0 : c > K_CONDS - 1 ? K_CONDS - 1 : c;
    w = (a->chance[t][p] & ~((uint64_t)15u << (4 * s))) | (uint64_t)c << (4 * s);
    if (w == a->chance[t][p]) return 0;
    a->chance[t][p] = w;
    return 1;
}
int k_step_on(const KApp *a, int t, int s) {
    int l;
    if (!k_is_drum(a, t)) return (a->steps[t][a->pattern[t]] >> s) & 1;
    for (l = 0; l < K_LANES; l++) if ((a->lane_on[t][l] >> s) & 1) return 1;
    return 0;
}
/* the keys of the bed in the order of pitch: 16 white and 11 black make 27 semitones from F: a white key's place is its index, a
 * black key follows the white key given in BLACK_AFTER (the FM-1's bed, as Felucca's: key k plays 53 + k) */
static const int WHITE_SEMI[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const int BLACK_AFTER[11] = {0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14};
static int key_chroma(int id) { return id < 16 ? WHITE_SEMI[id] : WHITE_SEMI[BLACK_AFTER[id - 16]] + 1; }
int k_track_missing(const KApp *a, int t) { return (unsigned)t < K_TRACKS && a->missing[t].uid != 0; }
int k_track_newer(const KApp *a, int t) { return k_track_missing(a, t) && a->missing[t].newer; }
int k_page_unused(const KApp *a, KPage page)
{
    const int t = a->track;
    if (page != K_PAGE_ENV1 && page != K_PAGE_ENV2 && page != K_PAGE_LFO && page != K_PAGE_LFO2 && page != K_PAGE_MOD && page != K_PAGE_VOICE && page != K_PAGE_CHORD) return 0;
    return !k_track_missing(a, t) && a->sound[t] >= 0 && a->sound[t] < K_ENGINE_COUNT &&
           (k_engine_at(a->sound[t])->gate || k_engine_at(a->sound[t])->uid == K_UID('D', 'R', 'U', 'M'));   /* (DRUM: its lanes' are on SOUND) */
}
int k_page_hidden(const KApp *a, KPage page)
{
    const int t = a->track;
    if (a->lay & (K_LAY_ENV_PAIR | K_LAY_SYNTH_ALL)) return 0;   /* (a wide screen has ENV 1 and ENV 2 on one page, the Switch all in SOUND: nothing to skip; the page shows the amp's four still) */
    return page == K_PAGE_ENV1 && !k_track_missing(a, t) && a->sound[t] >= 0 && a->sound[t] < K_ENGINE_COUNT && (k_engine_at(a->sound[t])->nomod & K_NO_AMP_PAGE);
}
int k_lfo_own(const KApp *a)
{
    const int t = a->track;
    return !k_track_missing(a, t) && a->sound[t] >= 0 && a->sound[t] < K_ENGINE_COUNT && (k_engine_at(a->sound[t])->nomod & K_LFO_OWN);
}
int k_lfo_slot(const KApp *a, int i)
{
    return i >= 4 && k_lfo_own(a) ? K_LFO_OWN_SLOT + (i - 4 < K_LFO_OWN_N ? i - 4 : K_LFO_OWN_N - 1) : i;
}
int k_track_audible(const KApp *a, int t) { return a->solo ? (a->solo >> t) & 1 : !((a->mute >> t) & 1); }
void k_mute_toggle(KApp *a, int t) { if ((unsigned)t < K_TRACKS) a->mute ^= (uint8_t)(1u << t); }
void k_solo_toggle(KApp *a, int t) { if ((unsigned)t < K_TRACKS) a->solo ^= (uint8_t)(1u << t); }
int k_key_pitch(const KApp *a, int id) { return clamp(53 + key_chroma(clamp(id, 0, 26)) + 12 * a->octave, 0, 127); }
int k_key_playing(const KApp *a, int i) {
    return a->playing && k_is_drum(a, a->track) && i >= 0 && i < K_STEPS && a->step >= 0 && a->step % K_STEPS == i;
}
int k_key_lit(const KApp *a, int i) {
    int t = a->track;
    if (i < 0 || i > 26) return 0;
    if (!k_is_drum(a, t) && (a->page == K_PAGE_ARP || a->params[t][K_PAGE_ARP][0])) {   /* the arp on (or its page): the key of the note it is
                                                 * playing, on every page (outside the bed: folded in by octaves), lit until the next one */
        int n, lo = k_key_pitch(a, 0);
        if (!a->arp_n[t] || a->clock_ms - a->arp_ms[t] >= 400u) return 0;
        n = a->arp_hist[t][(a->arp_n[t] - 1) & 7];
        while (n < lo) n += 12;
        while (n > lo + 26) n -= 12;
        return k_key_pitch(a, i) == n;
    }
    if (a->page == K_PAGE_ROLL) {   /* the keys that play the note of the step in hand (while stopped) */
        int c = a->cur[t];
        if (a->playing) return 0;
        { int k; for (k = 0; k < K_ROLL_NOTES; k++) if (a->roll[t][k].len && a->roll[t][k].at == (uint8_t)(a->pattern[t] << 4 | c) && k_key_pitch(a, i) == a->roll[t][k].note) return 1; }
        return 0;
    }
    if (k_is_drum(a, t) && i >= K_STEPS && a->group_held == K_GROUP_PATTERN)   /* SEQ held: the lanes sounding lit, the muted dark */
        return i - K_STEPS < K_LANES && !((a->lane_mute[t] >> (i - K_STEPS)) & 1);
    if (k_is_drum(a, t)) return i < K_STEPS ? (a->lane_on[t][a->cur_lane[t]] >> i) & 1 : i - K_STEPS == a->cur_lane[t];   /* a drum track: the lane in hand's steps, and its black key */
    if (i >= K_STEPS) return 0;
    if (a->page == K_PAGE_STEP) return (a->steps[t][a->pattern[t]] >> i) & 1;
    if (a->page == K_PAGE_DRUM) return (a->lane_on[t][a->cur_lane[t]] >> i) & 1;
    return 0;
}
/* the track or its engine changed: SEQ goes to the view that suits the track (a drum track has lanes, not notes) */
static void layout(KApp *a);
static void engine_step(KApp *a,int d,uint32_t ms);
static void seq_follow(KApp *a) {
    if ((a->page == K_PAGE_ROLL || a->page == K_PAGE_STEP) && !k_is_drum(a, a->track)) return;   /* a synth track: the roll and the steps both fit */
    if ((a->page == K_PAGE_STEP || a->page == K_PAGE_DRUM || a->page == K_PAGE_ROLL) && a->page != k_seq_page(a)) {
        a->page = k_seq_page(a); a->focused = 0; a->win = 0; a->touched = 0; layout(a);
    }
}

static void node(KApp *a, KNodeKind kind, int index) {
    if (a->focus_count >= K_MAX_FOCUS) return;
    a->focus[a->focus_count++] = (KFocusNode){kind, index, {0,0,0,0}};
}
/* The FX page: two insert slots after the synth, four items each: the effect (0 NONE .. 4 REV: a knob steps it), two
 * parameters (what they are depends on the effect) and the mix. Item i is slot i / 4, field i % 4.
 * Every page has four parameters for the selected track, but the mixer: its items run across the tracks, a row for each of
 * LEVEL, PAN, BUS1, BUS2 (item i is parameter i / 4 of track i % 4), so four knobs reach four tracks and SELECT steps down. */
/* a track's synth parameters at the defaults of its engine */
static void engine_defaults(KApp *a,int t);
/* a switch of a track's engine from `old`: what the old one had is kept, and the new one comes back as the track last had it
 * (its defaults the first time). Nothing is lost by turning past an engine: turning back finds the sound as it was. */
static void engine_switch(KApp *a,int t,int old) {
    int i,e=a->sound[t];
    a->preset_slot[t]=-1;a->factory[t]=-1;a->preset_name[t][0]=0;   /* (another engine: no preset's sound any more) */
    a->preset_dirty[t]=0;
    if(old>=0 && old<K_ENGINE_MAX && !a->missing[t].uid){
        for(i=0;i<K_ENGINE_PARAMS;i++)a->eng_mem[t][old][i]=(int16_t)a->params[t][K_PAGE_SOUND][4+i];
        a->eng_mem_set[t]|=1u<<old;
    }
    if(e>=0 && e<K_ENGINE_MAX && (a->eng_mem_set[t]>>e&1u)){
        a->missing[t].uid=0;
        for(i=0;i<k_engine_at(e)->nparams;i++)a->params[t][K_PAGE_SOUND][4+i]=k_param_clamp(&k_engine_at(e)->edit[i],a->eng_mem[t][e][i]);
    } else engine_defaults(a,t);
}
static void engine_defaults(KApp *a,int t) {
    int i;
    a->missing[t].uid=0;   /* another engine chosen: what the missing plugin held is let go, as a DAW does on a replace */
    for(i=0;i<K_ENGINE_PARAMS;i++)a->params[t][K_PAGE_SOUND][4+i]=i<k_engine_at(a->sound[t])->nparams?k_engine_at(a->sound[t])->edit[i].def:0;   /* items 4..: its rows */
    if(k_engine_uid(a->sound[t])==K_UID('K','F','M','6')){int op;for(op=0;op<6;op++){a->fm6[t][op][0]=op?2:1;a->fm6[t][op][1]=(uint8_t)(op==0||op==2?90:70);a->fm6[t][op][2]=80;a->fm6[t][op][3]=40;}}
    if(a->plug_lane_uid[t]==k_engine_uid(a->sound[t]))a->plug_lane_uid[t]=0;   /* (an outside drum's lanes: at the defaults too) */
    /* an organ (KEngine.gate) plays its own gate (kreisel_audio.c): the track's ENV 1 is left as it was, for the next engine */
}
#include "presets_factory.c"   /* the factory presets */
int k_factory_apply(KApp *a, int t, int n) {
    const char *name = "", *set = factory_line(k_engine_uid(a->sound[t]), n, &name);
    int k;
    if (!set || k_track_missing(a, t)) return -1;
    for (k = 0; k < K_MAX_PARAMS; k++) a->params[t][K_PAGE_ENV_DEST][k] = 50;   /* (where ENV 1 goes: none, as the last sound's must not
                                                * stay; then the engine's own defaults, its ENV link among them) */
    engine_defaults(a, t);
    for (k = 0; k < 8; k++) a->params[t][K_PAGE_ENV1][k] = 50;
    for (k = 0; k < 8; k++) a->params[t][K_PAGE_ENV2][k] = 50;
    for (k = 0; k < 8; k++) a->params[t][K_PAGE_LFO][k] = k_page_desc(K_PAGE_LFO)[k].def;
    for (k = K_LFO_OWN_SLOT; k < K_LFO_OWN_SLOT + K_LFO_OWN_N; k++) a->params[t][K_PAGE_LFO][k] = k_page_desc(K_PAGE_LFO)[k].def;
    for (k = 0; k < K_MAX_PARAMS; k++) a->params[t][K_PAGE_FX][k] = k == 0 || k == 4 ? 0 : 50;   /* the inserts empty: a preset holds them
                                                * (a user preset brings its own), so a factory one does not keep the last sound's */
    factory_set(a, t, set);
    a->preset_slot[t] = -1; a->factory[t] = (int8_t)n; a->preset_dirty[t] = 0;
    snprintf(a->preset_name[t], sizeof a->preset_name[t], "%s", name);
    return 0;
}
int k_engine_macro(int index, int k) {   /* an engine's macros are its own declaration (KEngine.macro) */
    int m = k_engine_at(index)->macro[k < 0 ? 0 : k > 3 ? 3 : k];
    return m < k_engine_at(index)->nparams ? m : 0;
}
int k_page_rowed(KPage page) { return K_IS_HOME(page) || page == K_PAGE_SOUND || page == K_PAGE_EDIT || page == K_PAGE_ENV1 || page == K_PAGE_ENV2 || page == K_PAGE_FX || page == K_PAGE_LFO || page == K_PAGE_LFO2 || page == K_PAGE_MOD; }
int k_param_count(KPage page) { return page == K_PAGE_HOME ? 4 : K_IS_HOME(page) ? K_HOME_ITEMS :   /* (HOME: the macros alone; TRACKS: the levels, pans, colours too) */ page == K_PAGE_SONG ? 0 : page == K_PAGE_CLOCK ? 3 : page == K_PAGE_STEP || page == K_PAGE_DRUM ? 4 :   /* (SONG: no cards, its knobs are its tracks) */ page == K_PAGE_SOUND ? K_ENGINE_PARAMS : page == K_PAGE_EDIT || page == K_PAGE_ENV1 || page == K_PAGE_ENV2 ? 8 : page == K_PAGE_FX ? K_FX_ITEMS : page == K_PAGE_LFO ? 8 : page == K_PAGE_ARP ? 5 : page == K_PAGE_LFO2 ? 8 : page == K_PAGE_MOD ? 12 : page == K_PAGE_VOICE || page == K_PAGE_CHORD ? 2 : page == K_PAGE_MOTION ? 4 : 4; }
static int drum_kit(const KApp *a) { return k_engine_uid(a->sound[a->track]) == K_UID('D', 'R', 'U', 'M') && !k_track_missing(a, a->track); }   /* Kreisel's DRUM */
/* PHASE has three envelopes, as phase-distortion synths have them: DCO (pitch), DCW (wave), DCA (level), on one ENV page of three rows. They are kept where
 * the songs had them: DCW ENV 1's A D S R, DCA ENV 2's, DCO ENV 2's items 4 .. 7 (saved with ENV 2 since 2026-11-06). */
static int phase_envelopes(const KApp *a) {
    return !k_track_missing(a, a->track) && k_engine_uid(a->sound[a->track]) == K_UID('K','P','H','S');
}
static int env_pair(const KApp *a, KPage page) { return (a->lay & K_LAY_ENV_PAIR) && page == K_PAGE_ENV1 && !drum_kit(a) && !phase_envelopes(a); }
/* Keep the original FX storage indexes 0..7 for legacy songs, but show only
 * the rows with parameters of the selected effects. The two added storage
 * ranges 8..15 and 16..23 provide up to ten parameters per slot. */
static int fx_extra_rows(const KApp *a, int slot)
{
    const KPlugin *plug = k_effect_at(a->params[a->track][K_PAGE_FX][slot * 4]);
    int n = plug && plug->desc ? (int)plug->desc->nparams - ((a->lay & K_LAY_FX_ALGO) ? 3 : 2) : 0;
    return n > 0 ? (n + 3) / 4 : 0;
}
int k_fx_item(const KApp *a, int item, int *slot, int *param)
{
    int s, k, store;
    if (item < 0 || item >= 8 + 4 * (fx_extra_rows(a, 0) + fx_extra_rows(a, 1))) {
        if (slot) *slot = 1;
        if (param) *param = -3;
        return K_FX_ITEMS - 1; /* invalid/unused virtual item: never index past stored values */
    }
    if (item < 8 && (a->lay & K_LAY_FX_ALGO)) {   /* ALGORITHM picks the type: P1 P2 P3 MIX (P3 kept with the extras) */
        s = item < 4 ? 0 : 1;
        k = item % 4 == 3 ? -2 : item % 4;
        store = k >= 0 ? k_fx_store_param(s, k) : s * 4 + 3;
    } else if (item < 8) {
        s = item < 4 ? 0 : 1;
        k = item % 4 == 0 ? -1 : item % 4 == 3 ? -2 : item % 4 - 1;
        store = item;
    } else {
        int first = fx_extra_rows(a, 0) * 4;
        s = item - 8 < first ? 0 : 1;
        k = ((a->lay & K_LAY_FX_ALGO) ? 3 : 2) + item - 8 - (s ? first : 0);
        store = k_fx_store_param(s, k);
    }
    if (k >= 0) {
        const KPlugin *plug = k_effect_at(a->params[a->track][K_PAGE_FX][s * 4]);
        if (!plug || !plug->desc || k >= plug->desc->nparams) k = -3;
    }
    if (slot) *slot = s;
    if (param) *param = k;
    return store;
}
int k_fx_type_set(KApp *a, int slot, int type)
{
    KVal *v;
    if (slot < 0 || slot >= K_FX_SLOTS) return 0;
    v = &a->params[a->track][K_PAGE_FX][slot * 4];
    type = clamp(type, 0, k_effect_count());
    if (*v == type) return 0;
    *v = type;
    a->preset_dirty[a->track] = 1;
    return 1;
}
int k_fx_type_step(KApp *a, int slot, int d, int wrap)
{
    const int top = k_effect_count();
    int nv;
    if (slot < 0 || slot >= K_FX_SLOTS || !d) return 0;
    nv = a->params[a->track][K_PAGE_FX][slot * 4] + (d > 0 ? 1 : -1);
    if (wrap) nv = nv < 0 ? top : nv > top ? 0 : nv;
    return k_fx_type_set(a, slot, nv);
}
uint16_t *k_lanes_mut(KApp *a, int t, int p) { p &= 3; return p == (a->pattern[t] & 3) ? a->lane_on[t] : a->lane_pat[t][p]; }
const uint16_t *k_lanes(const KApp *a, int t, int p) { return k_lanes_mut((KApp *)a, t, p); }
int k_pattern_ask(KApp *a, int t, int p)
{
    if ((unsigned)t >= K_TRACKS) return 0;
    p = clamp(p, 0, 3);
    if (!a->playing || a->count_in) {   /* stopped: at once (a hand's change: the track's rest lifted) */
        const int rested = a->rest >> t & 1, ch = k_pattern_set(a, t, p);
        a->pat_next[t] = 0;
        k_scene_hand(a, t);
        return ch || rested;
    }
    a->chain_play = 0;   /* (playing the chain: it is left, what sounds loops) */
    if (a->rest >> t & 1) { a->pat_next[t] = (uint8_t)(p + 1); return 1; }   /* (a rested track: even its own pattern, to sound again) */
    if ((a->pat_next[t] ? a->pat_next[t] - 1 : a->pattern[t]) == p) return 0;
    a->pat_next[t] = p == a->pattern[t] ? 0 : (uint8_t)(p + 1);
    return 1;
}
int k_pattern_set(KApp *a, int t, int p)
{
    if ((unsigned)t >= K_TRACKS) return 0;
    p = clamp(p, 0, 3);
    if (a->pattern[t] == p) return 0;
    memcpy(a->lane_pat[t][a->pattern[t] & 3], a->lane_on[t], sizeof a->lane_on[t]);   /* (the drum lanes: the one in hand's put back, */
    memcpy(a->lane_on[t], a->lane_pat[t][p], sizeof a->lane_on[t]);                    /* the new one's taken) */
    a->pattern[t] = p;
    return 1;
}
/* the items a page has on this screen and track */
int k_page_count(const KApp *a, KPage page)
{
    if (page == K_PAGE_FX) return 8 + 4 * (fx_extra_rows(a, 0) + fx_extra_rows(a, 1));
    if (phase_envelopes(a) && (page == K_PAGE_ENV1 || page == K_PAGE_ENV2)) return 12;   /* DCO | DCW | DCA, A D S R each */
    return env_pair(a, page) ? 16 : drum_kit(a) && page == K_PAGE_ENV1 ? 4 :
           drum_kit(a) && page == K_PAGE_LFO ? 9 : page == K_PAGE_LFO && k_lfo_own(a) ? 4 + K_LFO_OWN_N : k_param_count(page);   /* (an engine's own LFO targets: the four, then its seven) */
}
KPage k_item_page(const KApp *a, KPage page, int *i) { if (env_pair(a, page) && *i >= 8) { *i -= 8; return K_PAGE_ENV2; } return page; }
/* the Switch's SOUND (K_LAY_SYNTH_ALL): its items past the engine's are ENV 1's eight, ENV 2's five, the LFO's eight, as those pages
 * number them; 1 and *pg, *j that page and item, when i is one */
int k_synth_all_sub(const KApp *a, KPage page, int i, KPage *pg, int *j) {
    int k;
    if (!(a->lay & K_LAY_SYNTH_ALL) || page != K_PAGE_SOUND || k_track_missing(a, a->track)) return 0;
    k = i - k_engine_at(a->sound[a->track])->nparams;
    if (k < 0 || k >= K_SYNTH_ALL_MOD) return 0;
    {   /* ENV 1's page as it numbers its items on this screen (paired with ENV 2: 16; PHASE: DCO DCW DCA, 12; a kit: 4), then the LFO's */
        const int n1 = k_page_count(a, K_PAGE_ENV1);
        if (k < n1) { *pg = K_PAGE_ENV1; *j = k; return 1; }
        if (k - n1 < k_page_count(a, K_PAGE_LFO)) { *pg = K_PAGE_LFO; *j = k - n1; return 1; }
    }
    return 0;
}
/* a page's item: a lookup into the values' table (src/kreisel_param.c), which says where it lives, its range and its default */
KVal *k_param(KApp *a, KPage page, int i) { return k_param_at(a, k_param_ref(a, page, i)); }
int k_param_get(const KApp *a, KPage page, int i) { return *k_param((KApp *)a, page, i); }
/* a value set outright (a desktop's paste), within what it can be; an insert's effect and ROLL's step not. 1: set */
static void ghost_mark(KApp *a,KPage page,int i,int old);
int k_param_set(KApp *a, KPage page, int i, int v) {
    const int old = k_param_get(a, page, i), r = k_ref_set(a, k_param_ref(a, page, i), v);
    if (k_param_get(a, page, i) != old) ghost_mark(a, page, i, old);   /* (K6: a pointer's drag too) */
    k_hist_value(a, page, i, old);   /* (D7) */
    return r;
}
/* a value back where it starts (a desktop's option-click): its default in the table. An insert's effect and ROLL's step stay. 1: done */
/* K_ACT_NAME: the letter ch at pos of the song's name (what 0) or track t's preset's (1); ch 0 ends the name there. A name keeps its
 * letters (A-Z 0-9 space - .: K_NAME_LEN), no gap (a letter past its end goes at its end). 1 when it changed */
int k_name_char(KApp *a, int what, int t, int pos, int ch) {
    char *s = what == 0 ? a->song_name : what == 1 && t >= 0 && t < K_TRACKS ? a->preset_name[t] : 0;
    int n;
    if (!s || pos < 0 || pos > K_NAME_LEN) return 0;
    n = (int)strlen(s);
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (!ch) { if (pos >= n) return 0; s[pos] = 0; return 1; }
    if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ' || ch == '-' || ch == '.') || pos >= K_NAME_LEN) return 0;
    if (pos > n) pos = n;
    if (s[pos] == ch) return 0;
    if (pos == n) s[pos + 1] = 0;
    s[pos] = (char)ch;
    return 1;
}
int k_param_reset(KApp *a, KPage page, int i) { const int old = k_param_get(a, page, i), r = k_ref_reset(a, k_param_ref(a, page, i)); k_hist_value(a, page, i, old); return r; }
int k_params_visible(const KApp *a) {
    int n = k_page_count(a, a->page);
    if ((a->lay & K_LAY_SYNTH_ALL) && a->page == K_PAGE_SOUND) {   /* (all of it, and its ENV and LFO: as many as k_synth_all_sub maps) */
        int m;
        if (k_track_missing(a, a->track)) return 1;
        m = k_page_count(a, K_PAGE_ENV1) + k_page_count(a, K_PAGE_LFO);
        return k_engine_at(a->sound[a->track])->nparams + (m < K_SYNTH_ALL_MOD ? m : K_SYNTH_ALL_MOD);
    }
    if ((a->lay & K_LAY_SYNTH_ALL) && a->page == K_PAGE_FX) return n;   /* (a big screen's inserts: every control of both, at once) */
    return a->shown < n ? a->shown : n;
}
/* Nodes only say what can be focused; the platform's UI places them (k_set_bounds). The parameters are the window. */
static void layout(KApp *a);
/* SONG: the cursor onto the chain's entry e (its end's column: k_chain_len), the window moved to show it */
static void song_focus(KApp *a, int e) {
    e = clamp(e, 0, k_chain_len(a));
    if (e < a->song_off) a->song_off = (uint8_t)e;
    else if (e >= a->song_off + K_SONG_VIS) a->song_off = (uint8_t)(e - K_SONG_VIS + 1);
    layout(a);
    a->focused = e - a->song_off;
}
static void layout(KApp *a) {
    int i, n, vis;
    if (k_page_hidden(a, a->page)) a->page = K_PAGE_ENV2;   /* (the engine was changed while on a page it does without) */
    vis = k_params_visible(a);
    a->win = clamp(a->win, 0, k_page_rowed(a->page) && vis > 0 ? (k_page_count(a, a->page) - 1) / vis * vis : k_page_count(a, a->page) - vis);   /* (a rowed page: the last row may be short) */
    a->focus_count = 0;
    if (K_IS_HOME(a->page)) {
        for (i=0; i<K_TRACKS; ++i) node(a,K_NODE_TRACK,i);
        for (i=0; i<vis; ++i) node(a,K_NODE_PARAM,a->win+i);
    } else if (a->page == K_PAGE_STEP || a->page == K_PAGE_ROLL) {
        for (i=0; i<K_STEPS; ++i) node(a,K_NODE_STEP,i);
        for (i=0; i<vis; ++i) node(a,K_NODE_PARAM,a->win+i);
    } else if (a->page == K_PAGE_DRUM) {   /* a cell is lane * 16 + step */
        for (i=0; i<K_LANES*K_STEPS; ++i) node(a,K_NODE_STEP,i);
        for (i=0; i<vis; ++i) node(a,K_NODE_PARAM,a->win+i);
    } else if (a->page == K_PAGE_SONG) {
        const int len = k_chain_len(a);   /* the chain's entries and its end, a column each; a node's index is the entry */
        a->song_off = (uint8_t)clamp(a->song_off, 0, len + 1 > K_SONG_VIS ? len + 1 - K_SONG_VIS : 0);
        for (n=a->song_off; n<=len && n<a->song_off+K_SONG_VIS; ++n) node(a,K_NODE_SCENE,n);
        for (i=0; i<vis; ++i) node(a,K_NODE_PARAM,a->win+i);   /* the sequencer's cards: tempo, swing, clock, the step's chance */
    } else if (a->page == K_PAGE_MIXER) {
        for (i=0; i<vis; ++i) node(a,K_NODE_PARAM,a->win+i);
        for (i=0; i<K_TRACKS; ++i) node(a,K_NODE_TRACK,i);   /* the strips (after the controls: a tap on the strip in hand's finds those first) */
    } else {
        for (i=0; i<vis; ++i) node(a,K_NODE_PARAM,a->win+i);
        if (a->page == K_PAGE_SOUND) node(a,K_NODE_SOUND,0);   /* the engine's bar, last (the row's first knob is in hand first) */
    }
    a->focused = clamp(a->focused,0,a->focus_count-1);
}
void k_set_bounds(KApp *a, KNodeKind kind, int index, KRect r) {
    int i;
    for (i=0; i<a->focus_count; ++i)
        if (a->focus[i].kind==kind && a->focus[i].index==index) { a->focus[i].bounds=r; return; }
}
void k_init(KApp *a) {
    int t,s,p,j;
    memset(a,0,sizeof(*a));
    {static const int TC[8]={7,1,4,6,3,2,5,0};for(t=0;t<K_TRACKS;t++)a->tcolor[t]=TC[t];}   /* Pink, Orange, Cyan, Purple, then the other four */
    a->bpm=120;
    k_live_init(a);
    for(t=0;t<K_TRACKS;t++){a->preset_slot[t]=-1;a->factory[t]=-1;}
    a->shown=K_DEFAULT_SHOWN;
    a->touched=0;
    a->beat=-1;
    a->step=-1;a->last_idx=-1;a->step_seen=-1;
    a->battery=-1;
    a->master=80;
#if K_WITH_CONNECT
    a->link_peers=-1;
#endif
    a->group_held=-1;
    memset(a->scene,K_SCENE_FREE,sizeof a->scene);a->scene_now=a->scene_next=-1;   /* no scene, an empty chain (memset: its end at 0) */
#if K_TRACKS < K_PARK_TRACKS
    memset(a->park_scene,K_SCENE_FREE,sizeof a->park_scene);   /* (memset above left them 0, a pattern) */
#endif
    a->undo_t=-1;a->tool_rng=0x2545F491u;k_tools_init(a);
    a->hold_step=-1;a->hold_to=-1;a->lock_page=K_PAGE_SOUND;   /* (no step held; the held cards: SOUND's first row) */
    a->motion_on=(uint8_t)((1u<<K_TRACKS)-1u);a->motion_sel=0;
    for(t=0;t<K_TRACKS;t++) {
        memset(a->roll[t],0,sizeof a->roll[t]);a->steps[t][0]=a->steps[t][1]=a->steps[t][2]=a->steps[t][3]=0;
        a->rsel[t]=-1;a->rnote[t]=60;a->rlen[t]=1;a->rvel[t]=100;
        if(t==0)k_roll_fill(a,0,0,0x1111,60);   /* a pulse to start from */
        a->lane_on[t][0]=0x1111;a->lane_on[t][1]=0x1010;a->lane_on[t][2]=0x5555;   /* a beat to start a drum track from */
        for(s=0;s<K_LANES;s++){   /* a kit: BD SD CH OH CP, a low and a high tom, a rim (drum_kreisel.c's pieces) */
            static const int8_t PC[K_LANES]={0,3,21,22,15,6,6,10},TU[K_LANES]={64,64,64,64,64,40,90,64};
            a->lane_p[t][s][0]=PC[s];a->lane_p[t][s][1]=TU[s];a->lane_p[t][s][2]=64;a->lane_p[t][s][3]=64;a->lane_p[t][s][4]=100;
            a->lane_p[t][s][5]=0;a->lane_p[t][s][6]=50;a->lane_p[t][s][7]=50;a->lane_p[t][s][8]=0;a->lane_p[t][s][K_LANE_PAN]=50;}   /* ENV: no attack, the piece's sweep, no click; centred */
        for(p=0;p<K_PAGE_COUNT;p++)
            for(j=0;j<K_MAX_PARAMS;j++)a->params[t][p][j]=50;
        a->params[t][K_PAGE_FX][0]=0;a->params[t][K_PAGE_FX][4]=0;   /* both inserts start empty */
        a->params[t][K_PAGE_MIXER][0]=K_LEVEL_0DB;   /* the level at 0 dB (kreisel_level.h) */
        a->params[t][K_PAGE_BUS1][3]=a->params[t][K_PAGE_BUS2][3]=K_LEVEL_0DB;   /* the buses' RTN: 0 dB */
        a->params[t][K_PAGE_MIXER][2]=a->params[t][K_PAGE_MIXER][3]=0;   /* B1, B2: sending nothing (a bus runs only while sent to) */
        engine_defaults(a,t);
        {int pg,k;for(pg=0;pg<K_PAGE_COUNT;pg++){const KParamDesc *d=k_page_desc((KPage)pg);if(d&&pg!=K_PAGE_CLOCK&&pg!=K_PAGE_SONG)for(k=0;k<(pg==K_PAGE_LFO?16:k_param_count((KPage)pg));k++)a->params[t][pg][k]=d[k].def;}}   /* LFO, ARP, SCL and the pages after them start at their defaults */
    }
    a->page=K_PAGE_MIXER;   /* HOME is the mixer */
    layout(a);
}
void k_open_page(KApp *a,KPage p) {
    int env2_half;
    if ((unsigned)p>=K_PAGE_COUNT) return;
    if (k_page_folded(a,p)) p=K_PAGE_SOUND;   /* (folded into SOUND on this screen) */
    if (k_page_hidden(a,p)) p=K_PAGE_ENV2;   /* (the engine has no ENV 1) */
    a->tools_open=0;a->tools_try=-1;a->tools_stage=0;   /* (another page: the tools' list closes, what was tried kept) */
    if (a->page==K_PAGE_SOUND||a->page==K_PAGE_EDIT) {a->lock_page=a->page;a->lock_win=(int8_t)a->win;}   /* (the row a held step's cards show: the
                                                 * last of SOUND's and EDIT's seen; the mixer's after a knob turned there, below) */
    if (p!=a->page) {a->hold_step=-1;a->hold_grab=0;a->hold_to=-1;}   /* (a step held is let go as it is) */
    /* Paired ENV pages are one canvas, but choosing ENV2 must focus its
     * right-hand DCA/ENV2 controls. The old redirect always reset to row 0
     * (ENV1), making the ENV2 menu choice appear broken on wide screens. */
    env2_half = p==K_PAGE_ENV2 && (a->lay&K_LAY_ENV_PAIR) && !drum_kit(a);
    if (p==K_PAGE_ENV2 && phase_envelopes(a)) {p=K_PAGE_ENV1;env2_half=1;}   /* PHASE: one page; ENV 2 opens its DCA row */
    if (p==K_PAGE_ENV2 && ((a->lay&K_LAY_ENV_PAIR) || drum_kit(a))) p=K_PAGE_ENV1;
    if (p==K_PAGE_ROLL && k_is_drum(a,a->track)) p=K_PAGE_DRUM;   /* a drum track has lanes, not a roll */
    if (p!=a->page && p==K_PAGE_SOUND && !a->set_v[K_SET_HELP]) k_balloon_show(&a->balloon,K_BALLOON_HINT,a->clock_ms);   /* (SYNTH: how to move its rows; HELP OFF: none) */
    else if (p!=a->page && K_PAGE_BALLOON) k_balloon_show(&a->balloon,K_BALLOON_PAGE,a->clock_ms);   /* a new page names itself for a moment */
    a->page=p;a->focused=0;a->win=env2_half?8:0;a->touched=0;a->menu_open=0;a->menu_is_hold=0;a->menu_changed=0;roll_aim(a);layout(a);
}
/* the settings: a row each, its value turned or pressed */
#include "kreisel_version.h"
#include "kreisel_io.h"
static const char *const SV_ONOFF[2]={"On","Off"}, *const SV_LEDS[3]={"On","Dim","Off"};   /* (words as words, not in capitals) */
static const char *const SV_SCREEN[5]={"Never","5 min","15 min","30 min","60 min"};
static const char *const SV_USB[2]={"Fixed","Volume"};
static const char *const SV_VEL[3]={"Fixed","Keys","Soft"};   /* (the keys' strength: 100 always; read, a normal or a soft curve: A1) */   /* (the USB audio: at full level, or as the volume knob) */
static const char *const SV_OFFON[2]={"Off","On"}, *const SV_CLICK[3]={"Beep","Click","Wood"};
#if K_WITH_CONNECT
static const char *const SV_MIDI_IN[3]={"All","None","Named"}, *const SV_MIDI_CH[17]={"All","1","2","3","4","5","6","7","8","9","10","11","12","13","14","15","16"};
#endif
static const struct { const char *name; uint8_t tab, n; const char *const *v; } SETS[K_SETTINGS]={
    {"LEDs",0,3,SV_LEDS},{"Animation",0,2,SV_ONOFF},{"Screen off",0,5,SV_SCREEN},{"Help",0,2,SV_ONOFF},
    {"Restore last",1,2,SV_ONOFF},{"Clear all",1,0,0},{"About",1,0,0},
    {"Metronome",2,2,SV_OFFON},{"Sound",2,3,SV_CLICK},{"Count-in",2,2,SV_OFFON},
#if K_WITH_CONNECT
    {"MIDI in",3,3,SV_MIDI_IN},{"Channel",3,17,SV_MIDI_CH},{"Clock",3,0,0},   /* (the clock: KApp.clock_src itself, as SEQ's Clk card) */
    {"Learn",3,0,0},   /* (an action: OK starts MIDI learn, k_learn_start) */
#endif
    {"USB level",1,2,SV_USB},
#if K_WITH_CONNECT
    {"Link",3,2,SV_OFFON},
#endif
    {"Velocity",1,3,SV_VEL},
#if K_WITH_PLUG_LIST
    {"Plugins",1,0,0},
#endif
};
#if K_WITH_PLUG_LIST
#define PLUGS_SHUT(a) ((a)->plugs_open=0,(a)->plugs_act=K_PLUGS_LIST)
#define PLUGS_ASKS(a) ((a)->settings_open&&(a)->plugs_open&&(a)->plugs_act)   /* a row's menu or erase asked: SAVE yes, HOME no */
static const KPlugHost *plug_host;
void k_plug_host_set(const KPlugHost *h) { plug_host=h; }
const KPlugHost *k_plug_host(void) { return plug_host; }
static int plug_count(void) { int n=plug_host&&plug_host->count?plug_host->count(plug_host->ctx):0; return n<0?0:n>K_PLUGS_MAX?K_PLUGS_MAX:n; }
static int plug_row(int i,KPlugRow *r) { memset(r,0,sizeof *r); return i>=0&&i<plug_count()&&plug_host->row&&plug_host->row(plug_host->ctx,i,r)==0; }
/* the list's keys (the dialogs' rule: SAVE yes, HOME no; OCT only the octave): SELECT the row, SAVE its menu (switch
 * on / off, erase), HOME back to the settings. In the menu SELECT (or ALGORITHM) its row, SAVE does it, HOME shuts it. Erase is asked
 * (a dialog: SAVE erases, HOME or anything else not) and is there only for an image that is not live. Nothing is written while it
 * plays (flash): the refusal is shown on the row until the next key */
static void plugs_key(KApp *a,KAction e) {
    const int n=plug_count();
    const int yes=e.type==K_ACT_ACCEPT||e.type==K_ACT_SAVE;
    int sel=a->plugs_sel;
    KPlugRow r;
    a->plugs_no_ms=0;
    if(a->plugs_act==K_PLUGS_SURE){
        if(yes&&plug_row(sel,&r)&&(a->playing||r.live||!plug_host->erase||plug_host->erase(plug_host->ctx,sel)!=0))a->plugs_no_ms=e.time_ms|1u;
        a->plugs_act=K_PLUGS_LIST;
    }else if(a->plugs_act==K_PLUGS_MENU){
        switch(e.type){
            case K_ACT_FOCUS_NEXT:case K_ACT_DOWN:case K_ACT_RIGHT:a->plugs_mrow=K_PLUGS_M_ROWS-1;break;
            case K_ACT_FOCUS_PREV:case K_ACT_UP:case K_ACT_LEFT:a->plugs_mrow=0;break;
            case K_ACT_TYPE_DELTA:if(e.a)a->plugs_mrow=e.a>0?K_PLUGS_M_ROWS-1:0;break;
            case K_ACT_ACCEPT:case K_ACT_SAVE:
                if(!plug_row(sel,&r)){a->plugs_act=K_PLUGS_LIST;break;}
                if(a->plugs_mrow==K_PLUGS_M_ERASE){if(!r.live)a->plugs_act=a->playing?K_PLUGS_LIST:K_PLUGS_SURE;if(a->playing)a->plugs_no_ms=e.time_ms|1u;break;}   /* (live: the row dim, nothing) */
                if(a->playing||!plug_host->set_on||plug_host->set_on(plug_host->ctx,sel,!r.on)!=0)a->plugs_no_ms=e.time_ms|1u;
                a->plugs_act=K_PLUGS_LIST;break;
            default:a->plugs_act=K_PLUGS_LIST;break;   /* HOME, a tap: shut */
        }
    }else{switch(e.type){
        case K_ACT_FOCUS_NEXT:case K_ACT_DOWN:case K_ACT_RIGHT:if(sel<n-1)sel++;break;
        case K_ACT_FOCUS_PREV:case K_ACT_UP:case K_ACT_LEFT:if(sel>0)sel--;break;
        case K_ACT_POINTER:if(e.b<0||e.b>=n)break;if(e.b!=sel){sel=e.b;break;}/* fall through: the row in hand tapped again */
        case K_ACT_ACCEPT:case K_ACT_SAVE:if(sel>=0&&sel<n){a->plugs_act=K_PLUGS_MENU;a->plugs_mrow=K_PLUGS_M_SWITCH;}break;
        case K_ACT_BACK:a->plugs_open=0;break;
        default:break;
    }}
    {const int m=plug_count();a->plugs_sel=(int8_t)(sel>=m?m-1:sel);if(a->plugs_sel<0)a->plugs_sel=0;}   /* (an erase: the rows after it move up) */
}
#else
#define PLUGS_SHUT(a) ((void)0)
#define PLUGS_ASKS(a) 0
#endif
static const char *const SET_TABS[K_SETTING_TABS]={"Display","System","Metro",
#if K_WITH_CONNECT
    "Connect",
#endif
};
static int k_link_on(const KApp *a) {   /* Ableton Link on (the steps keep the session's bar: no bar counted in) */
#if K_WITH_CONNECT
    return a->link_peers>=0&&a->set_v[K_SET_LINK];
#else
    (void)a;return 0;
#endif
}
const char *k_setting_name(int i) { return i>=0&&i<K_SETTINGS?SETS[i].name:""; }
int k_setting_tab(int i) { return i>=0&&i<K_SETTINGS?SETS[i].tab:0; }
const char *k_setting_tab_name(int t) { return t>=0&&t<K_SETTING_TABS?SET_TABS[t]:""; }
int k_setting_tabs(const KApp *a) { return K_WITH_CONNECT&&!(a->lay&K_LAY_CONNECT)?K_SETTING_TABS-1:K_SETTING_TABS; }
int k_setting_visible(const KApp *a,int i) {
    if(i<0||i>=K_SETTINGS)return 0;
    if(i==K_SET_LEDS)return (a->lay&K_LAY_LEDS)!=0;
    if(i==K_SET_ANIM)return 0;
    if(i==K_SET_SCREEN_OFF)return (a->lay&K_LAY_NO_SLEEP)==0;
    if(i==K_SET_USB_LEVEL)return (a->lay&K_LAY_USB_AUDIO)!=0;
    if(i==K_SET_VELOCITY)return (a->lay&K_LAY_VEL_KEYS)!=0;   /* (the animations stay; the row, which nothing read, is gone; its value kept in the files) */
#if K_WITH_CONNECT
    if(i==K_SET_MIDI_LEARN&&(a->lay&K_LAY_NO_LEARN))return 0;
    if(i>=K_SET_MIDI_IN&&i<=K_SET_MIDI_LEARN)return (a->lay&K_LAY_CONNECT)!=0;
    if(i==K_SET_LINK)return (a->lay&K_LAY_CONNECT)!=0&&a->link_peers>=0;
#endif
    return 1;
}
int k_setting_first(const KApp *a) { int i; for(i=0;i<K_SETTINGS;i++)if(k_setting_visible(a,i))return i; return 0; }
static int setting_next(const KApp *a,int i,int d) {   /* the next row shown, round the ends: a tab's rows together, then the next tab's
                                                * (a row's place in the list is its place in the files, not on the screen: Velocity is last, in System) */
    int k,t=k_setting_tab(i),j,n;
    for(j=i+d;j>=0&&j<K_SETTINGS;j+=d)if(k_setting_visible(a,j)&&k_setting_tab(j)==t)return j;
    for(n=0;n<K_SETTING_TABS;n++){
        t=wrap(t+d,K_SETTING_TABS);
        for(k=0;k<K_SETTINGS;k++){j=d>0?k:K_SETTINGS-1-k;if(k_setting_visible(a,j)&&k_setting_tab(j)==t)return j;}
    }
    return i;
}
const char *k_setting_value(const KApp *a,int i) {
    if(i==K_SET_CLEAR)return a->set_ask?"Again: clear":"Turn";
    if(i==K_SET_ABOUT)return "Fune " KREISEL_VERSION;
#if K_WITH_PLUG_LIST
    if(i==K_SET_PLUGINS){static char pn[4];int n=plug_count();if(!n)return "None";pn[0]=(char)('0'+n);pn[1]=0;return pn;}
#endif   /* (the name shown: Fune, 2026-11-13; the code keeps Kreisel's) */
#if K_WITH_CONNECT
    if(i==K_SET_MIDI_CLOCK)return a->clock_src?"Follow":"Internal";
    if(i==K_SET_MIDI_IN&&a->set_v[i]==2)return k_io_in_name()[0]?k_io_in_name():"Named";   /* (a part of a port's name, from io.conf) */
    if(i==K_SET_MIDI_LEARN)return "Start";
    if(i==K_SET_LINK&&a->set_v[i]&&a->link_peers>0){   /* on, with others in the session: how many */
        static char peers[12];
        snprintf(peers,sizeof peers,"%d peer%s",a->link_peers,a->link_peers==1?"":"s");
        return peers;
    }
#endif
    if(i<0||i>=K_SETTINGS||!SETS[i].n)return "";
    return SETS[i].v[a->set_v[i]<SETS[i].n?a->set_v[i]:0];
}
static void song_clear(KApp *a);
static void setting_turn_at(KApp *a,int i,int d,int wrap);
static void setting_turn(KApp *a,int i,int d) { setting_turn_at(a,i,d,0); }   /* a knob: it stops at the ends */
static void setting_turn_at(KApp *a,int i,int d,int wrap) {   /* wrap: a tap or ACCEPT steps on, round the end (OFF back to ON) */
    if(!d||i<0||i>=K_SETTINGS)return;
    if(i==K_SET_CLEAR){   /* asked twice: the first turn arms it, the second makes a new song (the device's own state kept) */
        if(!a->set_ask){a->set_ask=1;return;}
        a->set_ask=0;song_clear(a);a->settings_open=0;return;
    }
#if K_WITH_PLUG_LIST
    if(i==K_SET_PLUGINS){if(wrap){a->plugs_open=1;a->plugs_sel=0;a->plugs_no_ms=0;a->plugs_act=K_PLUGS_LIST;}return;}   /* (OK or a tap opens it; a knob turns nothing) */
#endif
#if K_WITH_CONNECT
    if(i==K_SET_MIDI_CLOCK){a->clock_src=a->clock_src?0:1;return;}   /* Internal / Follow (the MIDI clock in on port 1: a computer's) */
    if(i==K_SET_MIDI_LEARN){if(d>0)k_learn_start(a);return;}   /* (the settings close: the page's controls are pointed at) */
    if(i==K_SET_MIDI_IN&&!k_io_in_name()[0]){int v=a->set_v[i]?0:1;a->set_v[i]=(uint8_t)v;a->set_pending=1;return;}   /* (no name in io.conf: All, None) */
#endif
    if(SETS[i].n){int v=wrap?((int)a->set_v[i]+1)%SETS[i].n:clamp((int)a->set_v[i]+(d>0?1:-1),0,SETS[i].n-1);if(v!=a->set_v[i]){a->set_v[i]=(uint8_t)v;a->set_pending=1;}}
}
/* CLEAR ALL: a new song, as at the first power-on; what the device owns (its screen, battery, level, octave, settings) kept */
static void song_clear(KApp *a) {
    const unsigned lay=a->lay;const int shown=a->shown,battery=a->battery,charging=a->charging,master=a->master,octave=a->octave;
    const uint32_t clock_ms=a->clock_ms;const uint8_t pending=a->set_pending,link_mark=a->link_mark;uint8_t set_v[K_SETTINGS];
#if K_WITH_CONNECT
    const int8_t link_peers=a->link_peers;
#endif
    memcpy(set_v,a->set_v,sizeof set_v);
    k_init_released(a);
    a->lay=lay;a->clock_ms=clock_ms;memcpy(a->set_v,set_v,sizeof set_v);a->set_pending=pending;a->link_mark=link_mark;   /* (a setting changed before: still to keep; linked: the link goes on) */
#if K_WITH_CONNECT
    a->link_peers=link_peers;
#endif   /* (a setting changed before: still to keep) */
    k_set_battery(a,battery,charging);k_set_shown(a,shown);a->master=master;a->octave=octave;
    memset(a->steps,0,sizeof a->steps);memset(a->lane_on,0,sizeof a->lane_on);memset(a->lane_pat,0,sizeof a->lane_pat);   /* (no first pattern either: all clear) */
    k_balloon_show(&a->balloon,K_BALLOON_ERASED,clock_ms);
}
void k_set_battery(KApp *a,int level,int charging) { a->battery=clamp(level,-1,4);a->charging=charging!=0; }
/* a peak 0..32767 as the meter's 0..100: its dB over -48 (6.02 dB a bit: the top bit and the next six as a fraction, Q8) */
static int peak_level(int p) {
    int b=0,f,l2;
    if(p<=0)return 0;
    if(p>32767)p=32767;
    while((p>>(b+1))>0)b++;
    f=b>=6?(p>>(b-6))&63:(p<<(6-b))&63;
    l2=(b<<8)+(f<<2)-(15<<8);   /* log2(p / 32768), Q8: -15*256 .. 0 */
    l2=100+l2*602/(256*48);     /* (6.02 dB a bit) over 48 dB */
    return clamp(l2,0,100);
}
void k_arp_note(KApp *a,int t,int note,uint32_t ms) {
    if((unsigned)t>=K_TRACKS||note<0||note>127)return;
    a->arp_hist[t][a->arp_n[t]&7]=(uint8_t)note;a->arp_n[t]=(uint8_t)(a->arp_n[t]==255?248:a->arp_n[t]+1);   /* (never back to 0, "none yet": 248 is 256 mod 8) */a->arp_ms[t]=ms;
}
void k_set_track_peaks(KApp *a,const uint16_t *pk,uint32_t ms) {   /* (up at once, down ~77 dB a second: a hit gone in ~0.6 s; at ~30 dB
                                                 * a second, as the output's, it seemed to hold) */
    const uint32_t dt=ms-a->trk_ms;
    const int fall=dt>1000u?100:(int)(dt*160u/1000u);
    int t;
    for(t=0;t<K_TRACKS;t++){const int n=peak_level(pk[t]),o=a->trk_lv[t]-fall;a->trk_lv[t]=(uint8_t)(n>o?n:o<0?0:o);}
    a->trk_ms=ms;a->trk_live=1;
}
void k_set_out_peak(KApp *a,int l,int r,uint32_t ms) {
    const uint32_t dt=ms-a->out_ms;
    const int fall=dt>1000u?100:(int)(dt*63u/1000u);   /* ~30 dB a second (63 of the 100 over 48 dB) */
    const int nl=peak_level(l),nr=peak_level(r);
    int ol=a->out_lv[0]-fall,or_=a->out_lv[1]-fall;
    a->out_lv[0]=(uint8_t)(nl>ol?nl:ol<0?0:ol);
    a->out_lv[1]=(uint8_t)(nr>or_?nr:or_<0?0:or_);
    a->out_ms=ms;
}
void k_set_shown(KApp *a,int n) { a->shown=clamp(n,1,K_MAX_PARAMS); layout(a); }
void k_set_layout(KApp *a,unsigned lay) {
    unsigned prior=a->lay;
    /* Preserve which envelope the user was editing on a layout change. */
    if (a->page==K_PAGE_ENV2 && (lay&K_LAY_ENV_PAIR)) {
        a->page=K_PAGE_ENV1;a->win=drum_kit(a)?0:8;
    } else if (a->page==K_PAGE_ENV1 && (prior&K_LAY_ENV_PAIR) &&
               !(lay&K_LAY_ENV_PAIR) && a->win>=8 && !drum_kit(a) && !phase_envelopes(a)) {   /* (PHASE: one page either way) */
        a->page=K_PAGE_ENV2;a->win=0;
    }
    a->lay=lay;
    layout(a);
}
/* Moving past the edge card of the window slides it, when parameters lie beyond: the focus goes on to the next one.
 * Returns 1 if it slid. The other nodes keep their places until the UI places them again. */
/* On a rowed page (the mixer: LEVEL, PAN, BUS1, BUS2 of the four tracks; the synth: the oscillator, the filter) SELECT steps
 * a whole row, round the end: the four knobs always hold one row, so there is no one card to be on. (A cursor, left or
 * right, still goes card to card.) */
/* DRUM: SELECT picks the lane (round the end), and the focus goes to that lane's first cell */
static void select_lane(KApp *a,int lane) {
    int i,t=a->track;
    a->cur_lane[t]=wrap(lane,K_LANES);
    for(i=0;i<a->focus_count;i++)
        if(a->focus[i].kind==K_NODE_STEP && a->focus[i].index==a->cur_lane[t]*K_STEPS){a->focused=i;break;}
}
/* ROLL: SELECT moves along the time, a step at a time (round the end) */
static void select_step(KApp *a,int s) {
    int i,t=a->track;
    a->cur[t]=wrap(s,K_STEPS);
    for(i=0;i<a->focus_count;i++)
        if(a->focus[i].kind==K_NODE_STEP && a->focus[i].index==a->cur[t]){a->focused=i;break;}
}
/* ROLL with the cursor a column (the FM-1's): SELECT walks the notes of a chord, low to high, before the next step; back, high to low
 * before the step before, which it enters at its top (a note of a chord picked, not only the lowest) */
static void roll_walk(KApp *a,int dir) {
    const int t=a->track;
    int i,n=0,idx=-1,list[K_ROLL_NOTES];
    uint8_t at=(uint8_t)(a->pattern[t]<<4|(a->cur[t]&15));
    for(i=0;i<K_ROLL_NOTES;i++)if(a->roll[t][i].len&&a->roll[t][i].at==at){   /* the step's notes, by pitch (insertion) */
        int k=n++;
        while(k>0&&a->roll[t][list[k-1]].note>a->roll[t][i].note){list[k]=list[k-1];k--;}
        list[k]=i;
    }
    if(a->rsel[t]<0||a->rsel[t]>=K_ROLL_NOTES||a->roll[t][a->rsel[t]].at!=at)roll_pick(a,t);
    for(i=0;i<n;i++)if(list[i]==a->rsel[t])idx=i;
    if(idx>=0&&idx+dir>=0&&idx+dir<n){k_roll_select(a,t,list[idx+dir]);return;}
    select_step(a,a->cur[t]+dir);
    a->rsel[t]=-1;roll_pick(a,t);   /* (the lowest of the next) */
    if(dir<0){   /* back: the step before at its highest */
        int best=-1;
        at=(uint8_t)(a->pattern[t]<<4|(a->cur[t]&15));
        for(i=0;i<K_ROLL_NOTES;i++)if(a->roll[t][i].len&&a->roll[t][i].at==at&&(best<0||a->roll[t][i].note>a->roll[t][best].note))best=i;
        if(best>=0)k_roll_select(a,t,best);
    }
}
static int page_rows(const KApp *a,KPage pg) {   /* the rows (of the knobs' count) a page has, the knobs as many as now */
    int vis=k_params_visible(a),cnt=k_page_count(a,pg);
    if(pg==K_PAGE_SOUND)cnt=k_engine_at(a->sound[a->track])->page2;   /* SOUND: the engine's first half */
    if(pg==K_PAGE_EDIT)cnt=k_engine_at(a->sound[a->track])->nparams-k_engine_at(a->sound[a->track])->page2;   /* EDIT: the rest */
    if(pg==K_PAGE_ENV1)cnt=drum_kit(a)?4:phase_envelopes(a)?12:(a->lay&K_LAY_ENV_PAIR)?8+5:7; /* PHASE: DCO DCW DCA, a row each */
    if(pg==K_PAGE_LFO&&drum_kit(a))cnt=9;   /* (LANE on a third row) */
    if(pg==K_PAGE_ENV2)cnt=phase_envelopes(a)?12:5;   /* (PHASE opens ENV 1); others: DLY HOLD CRV AMT, LVL */
    if(cnt<1)cnt=1;
    return vis>0?(cnt+vis-1)/vis:1;
}
static void mixer_row(KApp *a,int dir) {
    int vis=k_params_visible(a),rows=page_rows(a,a->page);
    if(vis<1)vis=1;
    a->win=clamp(a->win/vis+dir,0,rows-1)*vis;   /* SELECT: a cursor over the rows, stopping at the first and the last (no wrap) */
    layout(a);
    a->focused=0;
}
/* a page key pressed again on its own page turns to the group's next page (ENV: ENV 1, ENV 2), round to the first; the tabs
 * beside the preset are those pages (k_page_tabs). (A page's rows are all on its screen: SELECT picks them, not this key.) Where
 * the group has one page, or the page is not the key's, the key opens the group's first page, as ever. */
static int flip_pages(const KApp *a,int g,KPage *list,int every) {   /* the group's synth pages, each once, in order (every: the key's turns, any page of the group: VOICE, LFO 2, MOD, SCL, CHORD too; the tabs: the synth's) */
    int j,k,n=0;
    for(j=0;j<group_sizes[g];j++){
        KPage q=group_page(a,g,j);
        if(!every&&q!=K_PAGE_SOUND&&q!=K_PAGE_EDIT&&q!=K_PAGE_ENV1&&q!=K_PAGE_ENV2&&q!=K_PAGE_LFO&&q!=K_PAGE_ARP&&q!=K_PAGE_SCL&&q!=K_PAGE_FX&&
           q!=K_PAGE_MIXER&&q!=K_PAGE_BUS1&&q!=K_PAGE_BUS2&&q!=K_PAGE_SONG)return 0;
        if(k_page_unused(a,q)||k_page_hidden(a,q))continue;
        if(q==K_PAGE_ENV2&&((a->lay&K_LAY_ENV_PAIR)||phase_envelopes(a)||drum_kit(a)))continue;   /* (ENV 2 is on ENV 1's page there) */
        for(k=0;k<n&&list[k]!=q;k++){}
        if(k==n)list[n++]=q;
    }
    return n;
}
static int flip_at(const KApp *a,int g,KPage *list,int *n,int every) {   /* the page in hand's place among them, or -1 */
    int j;
    *n=flip_pages(a,g,list,every);
    for(j=0;j<*n&&list[j]!=a->page;j++){}
    return j<*n?j:-1;
}
int k_page_tabs(const KApp *a,int *at) {   /* the tabs beside the preset (0: none) */
    KPage list[8];
    int g,n,j;
    *at=0;
    for(g=0;g<K_GROUP_ALL;g++)if((j=flip_at(a,g,list,&n,0))>=0){*at=j;return n>1?n:0;}
    return 0;
}
static int flip_page(KApp *a,int g) {
    KPage list[8];
    int n,j=flip_at(a,g,list,&n,1);
    if(j<0||n<2)return 0;
    k_open_page(a,list[(j+1)%n]);
    return 1;
}
static int slide(KApp *a,int dir) {
    KFocusNode old[K_MAX_FOCUS],n;
    int oc=a->focus_count,i,j,vis=k_params_visible(a);
    if(!a->focus_count) return 0;
    n=a->focus[a->focused];
    if(n.kind!=K_NODE_PARAM) return 0;
    int step=k_page_rowed(a->page)?vis:1;   /* a rowed page's window moves a whole row at a time */
    const int cnt=(a->lay&K_LAY_MIX_KEYS)&&vis>0?page_rows(a,a->page)*vis:k_page_count(a,a->page);   /* (the Zero: as far as its panel draws) */
    if(dir>0 && n.index==a->win+vis-1 && a->win+vis<cnt) a->win+=step;
    else if(dir<0 && n.index==a->win && a->win>0) a->win-=step;
    else return 0;
    memcpy(old,a->focus,sizeof old);
    layout(a);
    for(i=0;i<a->focus_count;i++) {
        for(j=0;j<oc;j++)
            if(old[j].kind==a->focus[i].kind && old[j].index==a->focus[i].index){a->focus[i].bounds=old[j].bounds;break;}
        if(a->focus[i].kind==K_NODE_PARAM && a->focus[i].index==n.index+dir)a->focused=i;
    }
    return 1;
}
KRect k_focus_rect(const KApp *a) {
    if (!a->focus_count) return (KRect){0,0,0,0};
    return a->focus[a->focused].bounds;
}
int k_hit_focus(const KApp *a,int x,int y) {
    int i;
    for(i=0;i<a->focus_count;i++){
        KRect r=a->focus[i].bounds;
        if(x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h) return i;
    }
    return -1;
}
static int overlaps(int a0, int a1, int b0, int b1) { return a0 < b1 && b0 < a1; }
/* A direction goes first to what lies in line with the focus (a row for left and right, a column for up and down),
 * the nearest of it; with nothing in line, to the nearest by distance (the off-axis counted four times). */
/* The cursor on a grid: the targets in rows by where they stand (two are of a row when their heights overlap by half
 * the smaller one). Left and right: the next of the row that way, none past its end (it stays). Up and down: the nearest row that
 * way, and in it the target nearest across (its middle nearest the cursor's). */
static int same_row(KRect p,KRect q){
    const int lo=p.y>q.y?p.y:q.y,hi=p.y+p.h<q.y+q.h?p.y+p.h:q.y+q.h,mh=p.h<q.h?p.h:q.h;
    return hi-lo>=(mh+1)/2;
}
static int move_grid(KApp *a,int dx,int dy) {
    const KRect here=k_focus_rect(a);
    const int hx=here.x+here.w/2,hy=here.y+here.h/2;
    int i,best=-1,bd=INT_MAX;
    if(here.w<=0||here.h<=0)return 0;
    if(dx){
        for(i=0;i<a->focus_count;i++){
            const KRect r=a->focus[i].bounds;
            const int x=r.x+r.w/2-hx;
            if(i==a->focused||r.w<=0||r.h<=0||x*dx<=0||!same_row(here,r))continue;
            if(abs(x)<bd){bd=abs(x);best=i;}
        }
    }else{
        int row_y=INT_MAX;   /* the nearest row that way: the smallest step to a target's middle */
        for(i=0;i<a->focus_count;i++){
            const KRect r=a->focus[i].bounds;
            const int y=r.y+r.h/2-hy;
            if(i==a->focused||r.w<=0||r.h<=0||y*dy<=0||same_row(here,r))continue;
            if(abs(y)<row_y)row_y=abs(y);
        }
        if(row_y==INT_MAX)return 1;   /* (the last row: it stays) */
        {   KRect ref={0,0,0,0};   /* the row: those of a row with the nearest one */
            for(i=0;i<a->focus_count;i++){const KRect r=a->focus[i].bounds;const int y=r.y+r.h/2-hy;if(i!=a->focused&&r.w>0&&r.h>0&&y*dy>0&&abs(y)==row_y){ref=r;break;}}
            for(i=0;i<a->focus_count;i++){
                const KRect r=a->focus[i].bounds;
                const int y=r.y+r.h/2-hy,x=abs(r.x+r.w/2-hx);
                if(i==a->focused||r.w<=0||r.h<=0||y*dy<=0||!same_row(ref,r))continue;
                if(x<bd){bd=x;best=i;}
            }
        }
    }
    if(best>=0)a->focused=best;
    return 1;
}
static void move_spatial(KApp *a,int dx,int dy) {
    int i,best=-1,score=INT_MAX;
    KRect here=k_focus_rect(a);
    int hx=here.x+here.w/2,hy=here.y+here.h/2;
    for(i=0;i<a->focus_count;i++) {
        KRect r=a->focus[i].bounds;
        int x=r.x+r.w/2-hx,y=r.y+r.h/2-hy;
        if(i==a->focused || r.w<=0 || r.h<=0 || (dx && x*dx<=0) || (dy && y*dy<=0)) continue;   /* (a node not drawn: no place to go) */
        int primary=dx?abs(x):abs(y), secondary=dx?abs(y):abs(x);
        int inline_=dx?overlaps(here.y,here.y+here.h,r.y,r.y+r.h):overlaps(here.x,here.x+here.w,r.x,r.x+r.w);
        int s=inline_?primary*1000+secondary:1000000+primary*primary+secondary*secondary*4;
        if(s<score) {score=s;best=i;}
    }
    if(best>=0)a->focused=best;
}
/* a big screen's mixer (the strips side by side, only the track in hand's controls targets): left and right go on across the strips,
 * B1 B2 then the next track's B1 B2, a pan or a fader to the next track's; 1 when it moved (0: the move is the usual one) */
static int mixer_across(KApp *a,int d) {
    int idx,to,t,i;
    if(a->page!=K_PAGE_MIXER||!(a->lay&K_LAY_SYNTH_ALL)||!a->focus_count||a->focus[a->focused].kind!=K_NODE_PARAM)return 0;
    idx=a->focus[a->focused].index;
    if(idx<0||idx>3)return 0;
    if(idx==2&&d>0){to=3;t=a->track;}          /* B1 -> B2 */
    else if(idx==3&&d<0){to=2;t=a->track;}     /* B2 -> B1 */
    else{to=idx==2?3:idx==3?2:idx;t=a->track+d;}   /* (past the strip's edge: the next one's, from its near side) */
    if(t<0||t>=K_TRACKS)return 1;               /* (the first, the last strip: it stays) */
    if(t!=a->track){a->track=t;seq_follow(a);}
    for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_PARAM&&a->focus[i].index==to){a->focused=i;break;}
    return 1;
}
static void open_menu(KApp *a,KPageGroup group,int by_hold) {
    if((unsigned)group>=K_GROUP_COUNT)return;
    a->menu_open=1;a->menu_is_hold=by_hold;a->menu_changed=0;a->menu_group=group;a->menu_selected=0;
    int i;
    for(i=0;i<group_sizes[group];i++)
        if(group_page(a,group,i)==a->page){a->menu_selected=i;break;}
    if(group==K_GROUP_PATTERN&&a->rows_view)a->menu_selected=k_menu_count(a)-1;   /* (the tracker view in hand: its cell) */
    /* In paired mode ENV1 and ENV2 map to one displayed page. The current
     * window tells us which half was active, both in ENV's group menu and
     * the global PAGES menu (which also contains both entries). */
    if ((a->lay&K_LAY_ENV_PAIR) && a->page==K_PAGE_ENV1 &&
        a->win>=8 && !drum_kit(a)) {
        for (i=0;i<k_menu_count(a);i++)
            if (group_page(a,group,i)==K_PAGE_ENV2) {a->menu_selected=i;break;}
    }
}
/* a page key held opens its group's pages as a list (the page picker; SELECT picks, its release goes there) where the group has more
 * than one page of its own: not SEL (SYNTH alone), not FX (Live FX's keys), not the list of all pages */
static int picker_ok(const KApp *a,int g){
    int i,n;
    if(g<0||g>=K_GROUP_ALL||g==K_GROUP_FX)return 0;
    if(g==K_GROUP_PATTERN)return 1;
    n=group_count(a,g);
    for(i=1;i<n;i++)if(group_page(a,g,i)!=group_page(a,g,0))return 1;
    return 0;
}
/* the page key held in hand: its picker raised (by the hold's time or SELECT), nothing chosen yet */
static void picker_open(KApp *a){open_menu(a,(KPageGroup)a->group_held,1);}
/* the page switcher's Config (the settings): one more place for the cursor, after the pages (a keyboard could not
 * reach it) */
static int menu_config(const KApp *a) { return a->menu_group==K_GROUP_ALL&&K_SETTINGS>0; }
static void menu_step(KApp *a,int delta) {
    a->menu_selected=wrap(a->menu_selected+delta,k_menu_count(a)+menu_config(a));
    a->menu_changed=1;
}
static void menu_row(KApp *a,int d) {   /* the tiles: a row up or down (none past the first or the last: it stays); up from the first row: Config */
    const int n=a->menu_selected+d*a->menu_cols,cfg=k_menu_count(a);
    if(menu_config(a)&&a->menu_selected==cfg){if(d>0){a->menu_selected=0;a->menu_changed=1;}return;}
    if(n>=0&&n<cfg){a->menu_selected=n;a->menu_changed=1;}
    else if(n<0&&menu_config(a)){a->menu_selected=cfg;a->menu_changed=1;}
}
static void activate(KApp *a) {
    const KFocusNode *n;
    int t=a->track;
    if(!a->focus_count)return;
    n=&a->focus[a->focused];
    switch(n->kind){
        case K_NODE_TRACK:a->track=n->index;break;
        case K_NODE_STEP:
            if(a->page==K_PAGE_DRUM){a->cur_lane[t]=n->index/K_STEPS;k_lane_step_toggle(a,t,a->cur_lane[t],n->index%K_STEPS);}
            else step_toggle(a,t,n->index);   /* a step is taken as it is switched */
            break;
        case K_NODE_SCENE:   /* the chain's entry pressed (OK, a tap): its scene launched; the end's column: Stop / Loop */
            if(n->index<k_chain_len(a))k_scene_launch(a,a->chain[n->index].scene,a->clock_ms);
            else a->chain_loop=!a->chain_loop;
            break;
        case K_NODE_SOUND:engine_step(a,1,a->clock_ms);break;   /* the engine's bar: the next engine */
        case K_NODE_PARAM:break;
    }
}
/* a turn of a parameter: a percentage, but an insert's effect steps one way or the other */
static void add_param_raw(KApp *a,KPage page,int i,int delta);
/* the value a turn stops at on its way across (a bipolar's 0, a pan's centre, a fader's 0 dB), or K_NO_CENTER: none. A turn that would
 * pass over it lands on it (the FM-1's knobs step 2 a detent: from an odd value 0 would be stepped over), the next goes on. */
static int param_center(const KApp *a,KPage page,int i) {
    if(k_page_unused(a,page))return K_NO_CENTER;
    { KPage pg; int j; if(k_synth_all_sub(a,page,i,&pg,&j))return param_center(a,pg,j); }   /* (the Switch's SOUND: its ENV and LFO items) */
    return k_ref_center(a,k_param_ref(a,page,i));
}
/* a turn marks the preset changed where the value is part of a sound (the engine, ENV, ENV DEST, LFO, FX, HOME's macros) */
static int preset_part(const KApp *a,KPage page,int i) { KParamProps p; k_param_props(a,k_param_ref(a,page,i),&p); return (p.flags&K_PF_PRESET)!=0; }
/* K6: an item of the page in hand turned from old: where it stood is kept if this begins a touch (not turned within K_GHOST_MS) */
static void ghost_mark(KApp *a,KPage page,int i,int old) {
    if(page!=a->page||i<0||i>=K_ITEM_SLOTS)return;
    if(a->ghost_page!=(uint8_t)page||a->ghost_track!=(uint8_t)a->track){a->ghost=0;a->ghost_page=(uint8_t)page;a->ghost_track=(uint8_t)a->track;}
    if((a->ghost>>i&1u)&&(a->touched>>i&1u)&&a->clock_ms-a->touch_ms[i]<K_GHOST_MS)return;   /* (the same touch: its start stays) */
    a->ghost|=(uint64_t)1<<i;a->ghost_v[i]=(int16_t)old;
}
int k_ghost(const KApp *a,int i,uint32_t now) {
    if(i<0||i>=K_ITEM_SLOTS||!(a->ghost>>i&1u)||!(a->touched>>i&1u)||now-a->touch_ms[i]>=K_GHOST_MS)return -1;
    if(a->ghost_page!=(uint8_t)a->page||a->ghost_track!=(uint8_t)a->track)return -1;
    return a->ghost_v[i]==k_param_get(a,a->page,i)?-1:a->ghost_v[i];
}
static void add_param(KApp *a,KPage page,int i,int delta) {
    int old,c;
    const KPage page0=page;const int i0=i,old0=k_param_get(a,page,i);
    KVal *p;
    { KPage pg; int j; if (k_synth_all_sub(a, page, i, &pg, &j)) { page = pg; i = j; } }   /* (the Switch's SOUND: its ENV and LFO items) */
    if(a->recording&&a->playing&&a->step>=0){int lane,k;if(k_motion_key(a,page,i,&lane,&k))k_motion_snap(a);}
    p=k_param(a,page,i);
    old=*p;
    add_param_raw(a,page,i,delta);
    c=param_center(a,page,i);
    if(c!=K_NO_CENTER&&((old<c&&*p>c)||(old>c&&*p<c)))*p=c;   /* across the centre: it stops there */
    if(*k_param(a,page,i)!=old && preset_part(a,page,i))a->preset_dirty[a->track]=1;
    if(*k_param(a,page,i)!=old)ghost_mark(a,page0,i0,old0);
    k_hist_value(a,page0,i0,old0);   /* (D7: the history; one entry a turn) */
    if(*k_param(a,page,i)!=old)k_motion_record(a,page,i);
}
static void add_param_raw(KApp *a,KPage page,int i,int delta);
/* a MIDI control change (any channel): CC 7 the level of the track in hand, CC 10 its pan, CC 16..19 its four macros (HOME's first
 * row), set where the controller is (0..127 over the parameter's range); the rest are not heard */
void k_cc_in(KApp *a,int cc,int v) {
    KPage page;int i,lo,hi,old;
    KVal *p;
    k_link_emit(a,K_LINK_CC,cc,v);
    v=clamp(v,0,127);
    if(cc==7||cc==10){page=K_PAGE_MIXER;i=cc==7?0:1;}
    else if(cc>=16&&cc<=19){page=K_PAGE_HOME;i=cc-16;}
    else return;
    { KParamProps pr; if(!k_param_props(a,k_param_ref(a,page,i),&pr))return; lo=pr.lo;hi=pr.hi; }   /* (no plugin: its macros are not turned) */
    p=k_param(a,page,i);old=*p;
    if(a->recording&&a->playing&&a->step>=0){int lane,k;if(k_motion_key(a,page,i,&lane,&k))k_motion_snap(a);}
    add_param_raw(a,page,i,lo+((hi-lo)*v+63)/127-old);
    if(*p!=old&&preset_part(a,page,i))a->preset_dirty[a->track]=1;
    k_hist_value(a,page,i,old);
    if(*p!=old)k_motion_record(a,page,i);
}
void k_knob_in(KApp *a,int slot,int v) {   /* (as k_cc_in, the page in hand's slot-th knob; the knob shown in use) */
    const int i=a->win+slot;
    int lo,hi,old;
    KVal *p;
    if(slot<0||slot>=(k_params_visible(a)?k_params_visible(a):K_DEFAULT_SHOWN)||i>=k_param_count(a->page)||k_page_unused(a,a->page))return;   /* (a device with
                                                 * no knobs of its own, the Zero: the window's first four) */
    { KParamProps pr; if(!k_param_props(a,k_param_ref(a,a->page,i),&pr)||pr.hi<=pr.lo)return; lo=pr.lo;hi=pr.hi; }
    v=clamp(v,0,127);
    p=k_param(a,a->page,i);old=*p;
    if(a->recording&&a->playing&&a->step>=0){int lane,k;if(k_motion_key(a,a->page,i,&lane,&k))k_motion_snap(a);}
    add_param_raw(a,a->page,i,lo+((hi-lo)*v+63)/127-old);
    if(*p!=old&&preset_part(a,a->page,i))a->preset_dirty[a->track]=1;
    k_hist_value(a,a->page,i,old);
    if(*p!=old)ghost_mark(a,a->page,i,old);
    if(*p!=old)k_motion_record(a,a->page,i);
    if(i<64){a->touched|=(uint64_t)1<<i;a->touch_ms[i]=a->clock_ms;}
}
void k_knob_turn(KApp *a,int slot,int d) {   /* an endless encoder's turn */
    const int i=a->win+slot;
    if(!d||slot<0||slot>=(k_params_visible(a)?k_params_visible(a):K_DEFAULT_SHOWN)||i>=k_param_count(a->page))return;
    add_param(a,a->page,i,k_knob_accel(a,slot,d,a->clock_ms));   /* (a fast turn moves more, as the device's knobs) */
    if(i<64){a->touched|=(uint64_t)1<<i;a->touch_ms[i]=a->clock_ms;}
}
void k_level_in(KApp *a,int t,int v) {
    const int t0=a->track;
    if(t>=K_TRACKS)return;
    if(t>=0)a->track=t;
    k_cc_in(a,7,v);
    a->track=t0;
}
static void add_param_raw(KApp *a,KPage page,int i,int delta) {
    if(k_page_unused(a,page))return;   /* (ORGAN's ENV and LFO: none) */
    k_ref_turn(a,k_param_ref(a,page,i),delta);   /* within its range in the table, one at a time where there are few values */
}
/* SONG: entry e's scene (k 0, K1) or bars (k 1, K2) turned by d; on the end's column K1 adds an entry (the scene sounding, else the last
 * entry's; 4 bars), K2 is the end: Stop or Loop */
static void song_turn(KApp *a,int e,int k,int d) {
    const int len=k_chain_len(a);
    if(!d||k<0||k>1)return;
    if(e>=len){
        if(k==1){a->chain_loop=d>0;return;}
        if(d>0&&k_chain_insert(a,len,a->scene_now>=0?a->scene_now:len?a->chain[len-1].scene:0,4))song_focus(a,len);
        return;
    }
    if(k==0)a->chain[e].scene=(uint8_t)clamp(a->chain[e].scene+(d>0?1:-1),0,K_SCENES-1);
    else a->chain[e].bars=(uint8_t)clamp(a->chain[e].bars+(d>0?1:-1),1,K_CHAIN_BARS);
    song_focus(a,e);
}
static void value_delta(KApp *a,int delta,uint32_t ms) {
    KFocusNode n=a->focus[a->focused];
    int t=a->track;
    if(n.kind==K_NODE_PARAM){
        add_param(a,a->page,n.index,delta);(void)t;
        a->touched|=(uint64_t)1<<n.index;a->touch_ms[n.index]=ms;
    } else if(n.kind==K_NODE_SCENE){song_turn(a,n.index,0,delta);}   /* (the value keys: the entry's scene, as K1) */ else if(n.kind==K_NODE_SOUND){engine_step(a,delta,ms);}   /* the engine's bar (a D-pad, a touch): the engine */
    else if(n.kind==K_NODE_TRACK&&K_IS_HOME(a->page)&&n.index>=0&&n.index<K_TRACKS){   /* a track's tile (the Zero's K L): its level, as
                                                 * the mixer's fader (TODO 2026-11-12: they did nothing there) */
        a->track=n.index;add_param(a,K_PAGE_MIXER,0,delta);a->track=t;
    }
}
#define K_TOOLS_HOLD_MS 500u   /* a page key held this long: its picker (as HOME held: the settings) */
static void rec_flush(KApp *a);
static int dialog_up(const KApp *a){return a->menu_open||a->save_open||a->name_open||a->tools_open||a->save_ask||a->set_ask||PLUGS_ASKS(a);}   /* (SAVE yes, HOME no) */
void k_tick(KApp *a,uint32_t time_ms) {
    a->clock_ms=time_ms;
    if(a->page==K_PAGE_SONG&&a->chain_play&&a->playing&&a->chain_pos>=0&&
       (a->chain_pos<a->song_off||a->chain_pos>=a->song_off+K_SONG_VIS)){   /* SONG playing past its window: the window follows it */
        const int col=a->focused<a->focus_count&&a->focus[a->focused].kind==K_NODE_SCENE?a->focused:0,len=k_chain_len(a);
        a->song_off=(uint8_t)clamp(a->chain_pos,0,len+1>K_SONG_VIS?len+1-K_SONG_VIS:0);layout(a);a->focused=clamp(col,0,a->focus_count-1);
    }
    if(a->boom){   /* Dynamite's fuse: lit at this tick, off K_BOOM_MS later (on its track, whichever is in hand by then) */
        if(!a->boom_ms)a->boom_ms=time_ms?time_ms:1;
        else if(time_ms-a->boom_ms>=K_BOOM_MS){
            const int t=a->track;
            a->boom=0;a->track=a->boom_track;
            k_seq_tool(a,(KTool)a->boom_tool,a->boom_x,a->boom_y);
            a->track=t;
        }
    }
    if(a->pat_next[a->track]&&a->playing&&(a->balloon.kind==K_BALLOON_PATTERN||a->balloon.kind==K_BALLOON_NONE))
        k_balloon_show(&a->balloon,K_BALLOON_PATTERN,time_ms);   /* a pattern waiting for the bar: it stays up (the ring, A -> B) */
    if(a->scene_next>=0&&a->playing&&(a->balloon.kind==K_BALLOON_SCENE||a->balloon.kind==K_BALLOON_NONE))
        k_balloon_show(&a->balloon,K_BALLOON_SCENE,time_ms);   /* a scene waiting: it stays up (the ring, 1 -> 5) */
#if K_WITH_CONNECT
    if(a->learn==1||a->learn==2)k_balloon_show(&a->balloon,K_BALLOON_LEARN,time_ms);   /* (waiting: it stays up) */
#endif
    k_clock_poll(a,time_ms);
    if(a->playing&&a->count_in&&(int32_t)(time_ms-a->play_ms)<0&&a->balloon.kind!=K_BALLOON_PATTERN&&a->balloon.kind!=K_BALLOON_SCENE)
        k_balloon_show(&a->balloon,K_BALLOON_COUNT,time_ms);   /* K4: counted in, the ring up (in the record colour) until the bar starts */
    else if(a->balloon.kind==K_BALLOON_COUNT)a->balloon.kind=K_BALLOON_NONE;   /* (started, or stopped: gone at once) */
    if(a->playing&&a->count_in&&(int32_t)(time_ms-a->play_ms)<0){   /* a bar counted in: no step yet, the beats counted down */
        const uint32_t left=a->play_ms-time_ms;
        const int b=3-(int)(k_umul(left,(uint32_t)a->bpm)/60000u);
        a->step=-1;a->beat=b<0?0:b;
    } else if(a->playing) {
        uint64_t idx;
        a->count_in=0;
        idx=k_umul((uint32_t)(time_ms-a->play_ms),(uint32_t)a->bpm)/15000u;   /* (k_umul: the FM-1's erratum, a->bpm a 16-bit load) */   /* a 16th is 15000 / bpm ms */
        if(a->clock_src>0) idx=a->clk.pulses?(a->clk.pulses-1u)/6u:0u;   /* an external clock: 6 clocks a 16th, the first clock after Start is step 0 */
        a->beat=(int)((idx/4u)%4u);
        a->step=(int)(idx%16u);
        if((int)idx!=a->last_idx) {   /* a new 16th: the tracks with a step on it sound (here only the meter knows) */
            int t;
            a->last_idx=(int)idx;
            for(t=0;t<K_TRACKS;t++)
                if(k_step_on(a,t,a->step)) {
                    a->hit_ms[t]=time_ms;a->hit_v[t]=(uint8_t)(a->params[t][K_PAGE_MIXER][0]*9/10);   /* as hard as its fader is up */
                }
        }
    }
    if(a->playing&&a->step>=0){if(a->step!=a->step_seen){a->step_seen=a->step;a->step_ms=time_ms;}}else a->step_seen=-1;
    if(a->rec_wait_n&&(!a->playing||a->step!=a->rec_wait_from))rec_flush(a);   /* (the playhead on the next step, or stopped) */
    if(a->rec_pass&&(!a->recording||!a->playing))a->rec_pass=0;   /* (K5: the pass over; its undo stays) */
    k_save_tick(a,time_ms);   /* (K2 a save waiting for the stop, K3 the song changed) */
    if(a->set_pending && !a->settings_open && !a->playing && (uint32_t)(time_ms-a->set_try_ms)>=2000u){   /* (a flash erase: not while playing) */
        a->set_try_ms=time_ms;
        if(k_settings_save(a)==0)a->set_pending=0;   /* (a failed write is tried again, every 2 s) */
    }
    if(a->home_held && !a->home_fired && dialog_up(a))a->home_since=time_ms;   /* (a dialog up: HOME held is its cancel, on the release, however long) */
    /* a page key held a while opens its group's pages (the picker), SELECT turning it does at once (k_dispatch); its release goes to the
     * one picked, or stays where it is if nothing was turned. GLO held alone is the strip of scenes and mutes, FX held Live FX's keys */
    if(a->group_held>=0 && a->group_held!=K_GROUP_GLO && !a->group_combo && !a->tools_open && !a->menu_open && !a->settings_open && !a->save_open &&
       !a->save_ask && !a->name_open && picker_ok(a,a->group_held) && (uint32_t)(time_ms-a->held_since_ms)>=K_TOOLS_HOLD_MS)
        picker_open(a);
}
/* a key of the bed. A drum track, on every page: a black key picks its lane and plays it, a white key switches a step of that lane. STEP: a white key switches a step. ROLL, after Felucca's step
 * entry: with the track armed (REC) and stopped, the keys pressed together write the step in hand and the cursor moves on when
 * they are all up; playing and armed, a key writes the step the playhead is on (live recording). Not armed, a key does nothing yet. */
/* a bar still counted in before recording (MET COUNT): the keys sound, nothing is written (the playhead, once the audio's, ends it) */
static int counting_in(const KApp *a){return a->playing&&a->count_in&&a->step<0;}
static void note_push(KApp *a,int t,int note,int vel){
    uint8_t w=(uint8_t)((a->note_w+1)&(K_NOTE_Q-1));
    if(w==a->note_r){   /* full: a note-on is dropped, a note-off never. It cancels its own note-on still queued (that note then not
                         * heard at all), else takes the newest note-on's place (that one not heard); only a queue of offs alone loses it */
        int i,on=-1;
        if(vel>0)return;
        for(i=(a->note_w-1)&(K_NOTE_Q-1);;i=(i-1)&(K_NOTE_Q-1)){
            if(a->note_q[i].vel>0){if(on<0)on=i;if(a->note_q[i].track==t&&a->note_q[i].note==note){a->note_q[i].vel=0;return;}}
            if(i==a->note_r)break;
        }
        if(on>=0)a->note_q[on]=(KNoteEv){(uint8_t)t,(uint8_t)note,0};
        return;
    }
    a->note_q[a->note_w]=(KNoteEv){(uint8_t)t,(uint8_t)note,(uint8_t)vel};
    a->note_w=w;
}
/* k_init, the notes still sounding let go: a key or a MIDI note held through a song's load or CLEAR ALL rang on, its release
 * lost with the reset. Their note-offs (and what the platform had not taken yet) are queued again after it. */
void k_init_released(KApp *a){
    KNoteEv keep[K_NOTE_Q];
    int n=0,i;
    for(i=a->note_r;i!=a->note_w&&n<K_NOTE_Q-1;i=(i+1)&(K_NOTE_Q-1))if(a->note_q[i].vel==0)keep[n++]=a->note_q[i];
    for(i=0;i<27&&n<K_NOTE_Q-1;i++)if(a->keys_down>>i&1)keep[n++]=(KNoteEv){a->key_track[i],a->key_note[i],0};
    for(i=0;i<128&&n<K_NOTE_Q-1;i++)if(a->midi_on[i])keep[n++]=(KNoteEv){(uint8_t)(a->midi_on[i]-1),a->midi_lane[i],0};
    k_init(a);
    for(i=0;i<n;i++)note_push(a,keep[i].track,keep[i].note,0);
}
void k_preview(KApp *a,int note,int on){if(note>=0&&note<128&&!k_is_drum(a,a->track))note_push(a,a->track,note,on?100:0);}
int k_take_note(KApp *a,KNoteEv *out){
    if(a->note_r==a->note_w)return 0;
    *out=a->note_q[a->note_r];
    a->note_r=(uint8_t)((a->note_r+1)&(K_NOTE_Q-1));
    return 1;
}
/* armed (REC), a synth track: a note played is written. Playing: at the step the playhead is on, beside what is there (live, a
 * chord as it is played). Stopped, after Felucca's step entry: at the step in hand, the notes held together a chord there (the
 * first of them clears it), the length the last one had; all of them up, the cursor moves on (key_event, k_note_in) */
/* live REC: the step a note played now goes to, the nearer one: a key in the second half of a step lands on
 * the next, so a key a little early is on the beat. The half from when k_tick saw the step begin (the playhead is the audio's on
 * most platforms) and the action's time (a->clock_ms); -1 not playing */
static int rec_step(const KApp *a){
    int s;
    if(!a->playing||a->step<0)return -1;
    s=a->step%K_STEPS;
    if(a->step_seen==a->step&&a->bpm>0&&k_umul((uint32_t)(a->clock_ms-a->step_ms),(uint32_t)a->bpm)*2u>=15000u)s=(s+1)%K_STEPS;   /* (a 16th: 15000 / bpm ms) */
    return s;
}
static int midi_held(const KApp *a){int i;for(i=0;i<128;i++)if(a->midi_on[i])return 1;return 0;}
/* a note or a hit for the next step, kept back until the playhead is on it (0: the queue is full, write it now) */
static int rec_wait(KApp *a,int t,int at,int note,int vel,int lane){
    const int n=a->rec_wait_n;
    if(n>=8)return 0;
    a->rec_wait[n].t=(uint8_t)t;a->rec_wait[n].at=(uint8_t)at;a->rec_wait[n].note=(uint8_t)note;a->rec_wait[n].vel=(uint8_t)vel;a->rec_wait[n].lane=(uint8_t)lane;
    a->rec_wait_n=(uint8_t)(n+1);a->rec_wait_from=(int8_t)a->step;
    return 1;
}
static void rec_flush(KApp *a){
    int i;
    for(i=0;i<a->rec_wait_n;i++){
        const int t=a->rec_wait[i].t,at=a->rec_wait[i].at;
        if(a->rec_wait[i].lane!=0xFF){k_lane_step_set(a,t,a->rec_wait[i].lane,at&15,1);if(a->rec_wait[i].vel)k_lane_strength_set(a,t,a->pattern[t]&3,a->rec_wait[i].lane,at&15,2);continue;}
        a->rsel[t]=k_roll_add(a,t,at>>4,at&15,a->rec_wait[i].note,1,a->rec_wait[i].vel);a->cur[t]=at&15;
        if(t==a->track)roll_pick(a,t);
    }
    a->rec_wait_n=0;
}
/* live REC, a drum track: the lane's hit at the nearer step (the next one kept back: rec_wait); stopped, at the step in hand */
/* a hit recorded: hard (strong: a key's strength read, Velocity Keys, or a MIDI note's or a pad's) it goes in strong (the step data) */
#define K_STRONG_VEL 112
static void rec_lane(KApp *a,int t,int lane,int strong){
    const int s=rec_step(a);
    if(a->playing)k_rec_pass(a,t);   /* (K5: a live pass, one undo step) */
    if(s<0){k_lane_step_set(a,t,lane,a->cur[t],1);if(strong)k_lane_strength_set(a,t,a->pattern[t]&3,lane,a->cur[t]&15,2);return;}
    if(s!=a->step%K_STEPS&&rec_wait(a,t,s,0,strong,lane))return;
    k_lane_step_set(a,t,lane,s,1);
    if(strong)k_lane_strength_set(a,t,a->pattern[t]&3,lane,s,2);
}
static void rec_note(KApp *a,int t,int note,int vel){
    const int p=a->pattern[t];
    if(a->playing)k_rec_pass(a,t);   /* (K5) */
    if(a->playing&&a->step>=0){
        const int s=rec_step(a);int i,later=0;
        if(s!=a->step%K_STEPS&&rec_wait(a,t,p<<4|s,note,vel,0xFF))later=1;   /* (the next step: written as the playhead gets there) */
        else{a->rsel[t]=k_roll_add(a,t,p,s,note,1,vel);a->cur[t]=s;}
        for(i=0;i<8&&a->rec_held[i].on;i++){}
        if(i<8&&(later||a->rsel[t]>=0)){a->rec_held[i].t=(uint8_t)t;a->rec_held[i].at=(uint8_t)(p<<4|s);a->rec_held[i].note=(uint8_t)note;a->rec_held[i].on=1;}   /* (a step long until let go) */
    }
    else{
        const int s=a->cur[t];
        if(!a->entry_open)k_roll_clear(a,t,p,s);
        a->rsel[t]=k_roll_add(a,t,p,s,note,a->rlen[t],vel);
        a->entry_open=1;
    }
    roll_pick(a,t);
}
/* live REC: a held note let go, its length the steps it was held (1 at least, to the pattern's end at most); */
static void rec_release(KApp *a,int t,int note){
    int i,k;
    for(i=0;i<8;i++)if(a->rec_held[i].on&&a->rec_held[i].t==t&&a->rec_held[i].note==note){
        const int s0=a->rec_held[i].at&15,now=a->playing&&a->step>=0?rec_step(a):s0;
        int len=(now-s0+K_STEPS)%K_STEPS;
        a->rec_held[i].on=0;
        if(len<1)len=1;
        if(len>K_STEPS-s0)len=K_STEPS-s0;
        for(k=0;k<K_ROLL_NOTES;k++)if(a->roll[t][k].len&&a->roll[t][k].at==a->rec_held[i].at&&a->roll[t][k].note==note){a->roll[t][k].len=(uint8_t)len;if(a->rsel[t]==k)a->rlen[t]=len;break;}   /* (the note in hand: ROLL's LEN knob too, or it puts it back) */
    }
}
static void entry_done(KApp *a,int t){   /* stopped, armed: every key and MIDI note of the chord up, on to the next step */
    if(a->entry_open&&!a->keys_down&&!midi_held(a)){a->cur[t]=wrap(a->cur[t]+1,K_STEPS);a->entry_open=0;roll_pick(a,t);}
}
static uint8_t lane_hit_t[K_LANES];   /* (the track each struck lane sounds on, + 1: its release goes there) */
void k_lane_hit(KApp *a,int lane,int vel){
    const int t=a->track;
    if(lane<0||lane>=K_LANES)return;
    k_link_emit(a,K_LINK_LANE,lane,vel<0?0:vel);
    if(vel<=0){if(lane_hit_t[lane]){note_push(a,lane_hit_t[lane]-1,lane,0);lane_hit_t[lane]=0;}return;}
    if(!k_is_drum(a,t))return;
    if(lane_hit_t[lane])note_push(a,lane_hit_t[lane]-1,lane,0);
    note_push(a,t,lane,clamp(vel,1,127));lane_hit_t[lane]=(uint8_t)(t+1);
    a->cur_lane[t]=lane;
    if(a->recording&&!counting_in(a))rec_lane(a,t,lane,vel>=K_STRONG_VEL);
}
void k_mod_in(KApp *a,int v127){
    k_link_emit(a,K_LINK_MOD,v127,0);
    const KParamRef r=k_param_ref(a,K_PAGE_HOME,0);
    KParamProps p;
    if(!k_param_props(a,r,&p))return;
    v127=clamp(v127,0,127);
    k_ref_set(a,r,p.lo+((int)p.hi-p.lo)*v127/127);
}
void k_bend_in(KApp *a,int v14){k_link_emit(a,K_LINK_BEND,v14,0);a->bend[a->track]=(int16_t)(clamp(v14,0,16383)-8192);}
void k_note_in(KApp *a,int note,int vel){
    int t=a->track;
    if(note<0||note>127)return;
    k_link_emit(a,K_LINK_NOTE,note,vel<0?0:vel);   /* (the link: the other screen plays it too) */
    if(vel<=0){   /* a release: to the track (and the lane) its note went to, whatever track is in hand now */
        if(a->midi_on[note]){const int t0=a->midi_on[note]-1;int c,cn=a->midi_chn[note]?a->midi_chn[note]:1;
            for(c=0;c<cn;c++){const int nn=a->midi_chn[note]?a->midi_chord[note][c]:a->midi_lane[note];note_push(a,t0,nn,0);if(!k_is_drum(a,t0))rec_release(a,t0,nn);}
            a->midi_on[note]=0;a->midi_chn[note]=0;if(!k_is_drum(a,t0))entry_done(a,t0);}
        return;
    }
    if(k_is_drum(a,t)){   /* a drum track: the GM drum notes hit the lanes */
        static const int8_t GM[12]={0,-1,1,4,1,5,2,5,2,6,3,7};   /* 36 BD .. 47: BD - SD CP SD LT CH LT CH MT OH MT */
        int l=note>=36&&note<48?GM[note-36]:note==48||note==50?7:note==49||note==57?9:note==51||note==59?8:-1;
        if(l>=K_LANES)l=-1;   /* (the cymbals: no lane of the eight) */
        if(l>=0){if(a->midi_on[note])note_push(a,a->midi_on[note]-1,a->midi_lane[note],0);   /* (that note held before, maybe on a synth track: let go first) */
            note_push(a,t,l,clamp(vel,1,127));a->midi_on[note]=(uint8_t)(t+1);a->midi_lane[note]=(uint8_t)l;
            if(a->recording&&!counting_in(a))rec_lane(a,t,l,vel>=K_STRONG_VEL);}
        return;
    }
    if(a->midi_on[note])note_push(a,a->midi_on[note]-1,a->midi_lane[note],0);   /* (the same note again: the one before let go first) */
    {const int n=k_play_note(a,t,note,0);   /* (SCL's QNT and TRN, as the keys) */
    if(n<0){a->midi_on[note]=0;return;}
    a->midi_chn[note]=(uint8_t)k_chord_notes(a,t,n,a->midi_chord[note],4);
    {int c; for(c=0;c<a->midi_chn[note];c++){note_push(a,t,a->midi_chord[note][c],clamp(vel,1,127));
        if(a->recording&&!counting_in(a))rec_note(a,t,a->midi_chord[note][c],clamp(vel,1,127));}}
    a->midi_on[note]=(uint8_t)(t+1);a->midi_lane[note]=(uint8_t)n;}
}
/* a step can be held: STEP and DRUM, nothing open over them, not the tracker */
static int hold_ok(const KApp *a) {
    return (a->page==K_PAGE_STEP?!k_is_drum(a,a->track):a->page==K_PAGE_DRUM&&k_is_drum(a,a->track))&&!a->menu_open&&!a->settings_open&&!a->save_open&&!a->save_ask&&
           !a->tools_open&&!a->name_open&&!a->rows_view;
}
static void key_event(KApp *a,int id,int down,uint32_t ms) {
    int t=a->track;
    const int vel=(down>>8)&127?(down>>8)&127:100;   /* (b's bits 8..14: the key's strength, A1; 0: 100) */
    (void)ms;
    if(id<0||id>26)return;
    if(!down&&id<K_STEPS&&a->hold_step==id&&!a->hold_grab){   /* the step held let go: switched if nothing was turned (k_hold) */
        k_hold(a,-1);layout(a);
        {int i;const int f=k_is_drum(a,t)?a->cur_lane[t]*K_STEPS+id:id;for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_STEP&&a->focus[i].index==f){a->focused=i;break;}}
        return;}
    if(!down&&id<K_STEPS&&(a->hold_copied>>id&1)){a->hold_copied&=~(1u<<id);return;}   /* (a copy's target: its release does nothing) */
    if(down&&id<K_STEPS&&hold_ok(a)){   /* STEP and DRUM: a step key held, the knobs on that step alone; another step key: copied there */
        if(a->hold_step<0)k_hold(a,id);
        else if(id!=a->hold_step){k_hold_copy(a,id);a->hold_copied|=1u<<id;}
        return;}
    if(!down && !(a->keys_down>>id&1))return;   /* not a sounding key (it switched a step) */
    if(!down){   /* a release: to the track the key played, whatever track is in hand now (a synth key let go on a drum track rang on) */
        const int t0=a->key_track[id];
        a->keys_down&=~(1u<<id);
        {int c, cn = a->key_chn[id] ? a->key_chn[id] : 1;
         for(c=0;c<cn;c++){const int nn=a->key_chn[id]?a->key_chord[id][c]:a->key_note[id];
            note_push(a,t0,nn,0);
            k_link_played(a,k_is_drum(a,t0)?K_LINK_LANE:K_LINK_NOTE,nn,0,t0);
            k_io_note_out(t0,k_is_drum(a,t0)?k_audio_gm_drum[nn&7]:nn,0);
            if(!k_is_drum(a,t0))rec_release(a,t0,nn);}}
        a->key_chn[id]=0;
        if(k_is_drum(a,t0))return;
        entry_done(a,t0);   /* all up: on to the next step */
        layout(a);
        {int i;for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_STEP&&a->focus[i].index==a->cur[a->track]){a->focused=i;break;}}
        return;
    }
    a->key_track[id]=(uint8_t)t;
    if(k_is_drum(a,t)){   /* a drum track, on every page (the FM-1's bed): a black key picks its lane and plays it, a white key is a step of the lane in hand */
        if(id<K_STEPS){
            int i;
            k_lane_step_toggle(a,t,a->cur_lane[t],id);
            for(i=0;i<a->focus_count;i++)
                if(a->focus[i].kind==K_NODE_STEP && a->focus[i].index==a->cur_lane[t]*K_STEPS+id){a->focused=i;break;}
            return;
        }
        if(id-K_STEPS>=K_LANES)return;   /* (the last three black keys: no lane) */
        select_lane(a,id-K_STEPS);
        a->keys_down|=1u<<id;a->key_note[id]=(uint8_t)(id-K_STEPS);
        note_push(a,t,id-K_STEPS,vel);
        k_link_played(a,K_LINK_LANE,id-K_STEPS,vel,t);
        k_io_note_out(t,k_audio_gm_drum[id-K_STEPS],vel);   /* (MIDI out: the lane's General MIDI drum) */
        if(a->recording&&!counting_in(a))rec_lane(a,t,id-K_STEPS,a->set_v[K_SET_VELOCITY]==1&&vel>=K_STRONG_VEL);   /* (Velocity Keys: a hard hit strong) */
        return;
    }
    if(down && (a->page==K_PAGE_STEP||a->page==K_PAGE_DRUM)){   /* the step pages: the keys are the steps */
        if(id<K_STEPS)k_dispatch(a,(KAction){K_ACT_STEP_TOGGLE,id,0,ms});
        else if(a->page==K_PAGE_DRUM)k_dispatch(a,(KAction){K_ACT_LANE_SELECT,id-16,0,ms});
        return;
    }
    if(down){
        const int n=k_play_note(a,t,k_key_pitch(a,id)-12*a->octave,12*a->octave);   /* (SCL's QNT and TRN: kreisel_play.c) */
        if(n<0)return;   /* (White: a black key is silent) */
        a->keys_down|=1u<<id;
        a->key_note[id]=(uint8_t)n;
        a->key_chn[id]=(uint8_t)k_chord_notes(a,t,n,a->key_chord[id],4);
        {int c; for(c=0;c<a->key_chn[id];c++){
            note_push(a,t,a->key_chord[id][c],vel);
            k_link_played(a,K_LINK_NOTE,a->key_chord[id][c],vel,t);
            if(!a->params[t][K_PAGE_ARP][0])k_io_note_out(t,a->key_chord[id][c],vel);   /* MIDI out: the notes the key plays. An arp's track sends the notes it plays */
            if(a->recording&&!counting_in(a))rec_note(a,t,a->key_chord[id][c],vel);}}
    }
    layout(a);
    {int i;for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_STEP&&a->focus[i].index==a->cur[t]){a->focused=i;break;}}
}
/* the engine of the track in hand, a step (ALGORITHM; PRESETS did it before there were presets): a new one starts at its defaults */
/* track t onto engine e, as ALGORITHM turns it (what the old one had kept, the new one as the track last had it), the SEQ page
 * following when it is the track in hand (PRESETS: a preset of another engine) */
void k_track_engine(KApp *a,int t,int e) {
    const int old=a->sound[t];
    if(t<0||t>=K_TRACKS||e<0||e>=k_engine_count()||e==old)return;
    k_hist_forget_sound(a,t);   /* (D7: the old engine's values are not this one's) */
    a->sound[t]=e;engine_switch(a,t,old);
    if(t==a->track)seq_follow(a);
}
static void engine_step(KApp *a,int d,uint32_t ms) {
    int old=a->sound[a->track];
    a->sound[a->track]=clamp(old+(d>0)-(d<0),0,k_engine_count()-1);
    if(a->sound[a->track]!=old){engine_switch(a,a->track,old);seq_follow(a);}
    k_balloon_show(&a->balloon,K_BALLOON_PRESET,ms);
}
static void dispatch(KApp *a,KAction e);
/* the tools' list over STEP, DRUM and ROLL (kreisel_seqtool.c): SELECT (or up / down) the row, a knob its
 * values; a tool with values is tried on the track as they turn (heard and seen at once), SAVE / ACCEPT keeps it, HOME / BACK
 * lets it go.
 * One without values does its work on SAVE / ACCEPT. Either closes the list after. The keys, PLAY and the level still work
 * under it; anything else does nothing there. */
static int tools_page(const KApp *a){return k_tools_page(a);}
int k_asks(const KApp *a){
    if(a->save_ask||a->tools_open||a->name_open||(a->save_open&&a->save_act)||(a->settings_open&&a->set_ask)||PLUGS_ASKS(a))return K_ASK_DIALOG;
    return K_ASK_NONE;
}
static void tools_let_go(KApp *a){if(a->tools_try>=0)k_seq_tool_revert(a);a->tools_try=-1;}
static void tools_close(KApp *a,int keep){if(!keep)tools_let_go(a);a->tools_open=0;a->tools_try=-1;a->tools_stage=0;}
static void tools_try_it(KApp *a){
    const KTool t=k_tools_item(a,a->tools_sel);
    if(a->tools_try==a->tools_sel)k_seq_tool_revert(a);
    else tools_let_go(a);
    k_seq_tool(a,t,a->tool_x[t],a->tool_y[t]);
    a->tools_try=(int8_t)a->tools_sel;
}
static void tools_turn(KApp *a,int which,int d){
    const KTool t=k_tools_item(a,a->tools_sel);
    if(which&&k_tool_vals(t,k_is_drum(a,a->track))<2)which=0;   /* (one value: every knob turns it) */
    if(k_tool_turn(a,t,which,d))tools_try_it(a);
}
static void tools_do(KApp *a){   /* SAVE / ACCEPT: the row's tool kept (tried already) or done now */
    const KTool t=k_tools_item(a,a->tools_sel);
    if(t==K_TOOL_CLEAR||t==K_TOOL_SC_CLEAR){   /* Dynamite: lit (the pattern as it was meanwhile); it goes off in k_tick */
        tools_let_go(a);
        a->boom=1;a->boom_ms=0;a->boom_tool=(uint8_t)t;a->boom_track=(int8_t)a->track;a->boom_x=a->tool_x[t];a->boom_y=a->tool_y[t];
        tools_close(a,1);
        return;
    }
    if(a->tools_try!=a->tools_sel){tools_let_go(a);k_seq_tool(a,t,a->tool_x[t],a->tool_y[t]);}
    tools_close(a,1);
}
void k_tools_value(KApp *a,int which,int v){   /* (a desktop's slider) */
    const KTool t=k_tools_item(a,a->tools_sel);
    if(!a->tools_open)return;
    if(k_tool_set(a,t,which,v))tools_try_it(a);
}
static int tools_dispatch(KApp *a,KAction e);
/* a step held (k_hold): the knobs, SELECT and ALGORITHM work on it alone; a cursor's OK held (hold_grab): up / down the card in hand,
 * the value keys turn it, Del takes its lock off, the octave keys nudge, left / right where it is copied when OK is let go. 1 taken */
static int hold_dispatch(KApp *a,KAction e){
    const int cards=k_hold_cards(a);
    switch(e.type){
        case K_ACT_PARAM_DELTA:
            if(!e.b||e.a<0||e.a>=cards)return 1;
            if(a->home_held){a->home_fired=1;k_hold_reset(a,e.a);}   /* HOME + K: its lock off */
            else k_hold_turn(a,e.a,a->turn_steps?a->turn_steps:e.b);
            a->hold_row=(int8_t)e.a;
            return 1;
        case K_ACT_SELECT_DELTA:if(a->home_held||a->group_held>=0)return 0;k_hold_nudge(a,e.a);return 1;
        case K_ACT_TYPE_DELTA:k_hold_ratchet(a,e.a);return 1;
        default:break;
    }
    if(!a->hold_grab)return 0;
    switch(e.type){
        case K_ACT_VALUE_DELTA:k_hold_turn(a,a->hold_row,e.a);return 1;
        case K_ACT_UP:case K_ACT_DOWN:a->hold_row=(int8_t)clamp(a->hold_row+(e.type==K_ACT_DOWN?1:-1),0,cards-1);return 1;
        case K_ACT_LEFT:case K_ACT_RIGHT:{
            const int t=a->track,to=clamp(a->hold_to+(e.type==K_ACT_RIGHT?1:-1),0,K_STEPS-1),f=k_is_drum(a,t)?a->cur_lane[t]*K_STEPS+to:to;
            int i;
            a->hold_to=(int8_t)to;
            for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_STEP&&a->focus[i].index==f){a->focused=i;break;}
            return 1;}
        case K_ACT_OCTAVE_DELTA:k_hold_nudge(a,e.a);return 1;
        case K_ACT_BACK:k_hold_reset(a,a->hold_row);return 1;
        default:return 0;
    }
}
static int tools_dispatch(KApp *a,KAction e){
    const int n=k_tools_count(a);
    if(e.type==K_ACT_TOOLS){
        if(a->tools_open){tools_close(a,0);return 1;}
        if(!tools_page(a)||a->menu_open||a->settings_open||a->save_open||a->save_ask||a->name_open)return 1;
        a->tools_open=1;a->tools_try=-1;a->tools_stage=0;a->tools_sel=(int8_t)clamp(a->tools_sel,0,n-1);a->group_held=-1;
        return 1;
    }
    if(!a->tools_open)return 0;
    if(!tools_page(a)){tools_close(a,1);return 0;}
    if(a->lay&K_LAY_SHEET_CURSOR){   /* a cursor's sheet: the names, OK opens the tool's values; there up /
                                     * down a value, left / right (K L) turn it, OK does it, BACK returns to the names */
        const KTool t=k_tools_item(a,a->tools_sel);
        const int nv=k_tool_vals(t,k_is_drum(a,a->track));
        if(!a->tools_stage)switch(e.type){
            case K_ACT_FOCUS_NEXT:case K_ACT_DOWN:tools_let_go(a);a->tools_sel=(int8_t)wrap(a->tools_sel+1,n);return 1;
            case K_ACT_FOCUS_PREV:case K_ACT_UP:tools_let_go(a);a->tools_sel=(int8_t)wrap(a->tools_sel-1,n);return 1;
            case K_ACT_ACCEPT:case K_ACT_SAVE:
                if(nv){a->tools_stage=1;a->tools_which=0;tools_try_it(a);}else tools_do(a);   /* (its values tried at once: seen on the pattern) */
                return 1;
            case K_ACT_LEFT:case K_ACT_RIGHT:case K_ACT_VALUE_DELTA:case K_ACT_TYPE_DELTA:case K_ACT_PARAM_DELTA:return 1;   /* (no values here) */
            case K_ACT_BACK:tools_close(a,0);return 1;
            default:break;
        }else switch(e.type){
            case K_ACT_FOCUS_NEXT:case K_ACT_DOWN:a->tools_which=(uint8_t)clamp(a->tools_which+1,0,nv-1);return 1;
            case K_ACT_FOCUS_PREV:case K_ACT_UP:a->tools_which=(uint8_t)clamp(a->tools_which-1,0,nv-1);return 1;
            case K_ACT_LEFT:case K_ACT_RIGHT:tools_turn(a,a->tools_which,e.type==K_ACT_RIGHT?1:-1);return 1;
            case K_ACT_VALUE_DELTA:tools_turn(a,a->tools_which,e.a);return 1;
            case K_ACT_ACCEPT:case K_ACT_SAVE:tools_do(a);return 1;
            case K_ACT_BACK:tools_let_go(a);a->tools_stage=0;return 1;   /* (the names again, the pattern as it was) */
            default:break;
        }
    }
    switch(e.type){
        case K_ACT_OCTAVE_DELTA:return 0;   /* (the octave: 2026-11-22, SAVE does it and HOME lets it go) */
        case K_ACT_KEY:case K_ACT_PLAY:case K_ACT_MASTER_DELTA:case K_ACT_HOME_DOWN:case K_ACT_HOME_UP:
        case K_ACT_PAGE_GROUP_DOWN:case K_ACT_PAGE_GROUP_UP:return 0;   /* (a page button: another page closes it, SEQ held again too) */
        case K_ACT_FOCUS_NEXT:case K_ACT_DOWN:tools_let_go(a);a->tools_sel=(int8_t)wrap(a->tools_sel+1,n);break;
        case K_ACT_FOCUS_PREV:case K_ACT_UP:tools_let_go(a);a->tools_sel=(int8_t)wrap(a->tools_sel-1,n);break;
        case K_ACT_PARAM_DELTA:tools_turn(a,e.a==1,(e.b+(e.b>0)-(e.b<0))/2);break;   /* K2 the second value, the others the first (a detent 2) */
        case K_ACT_VALUE_DELTA:tools_turn(a,0,e.a);break;
        case K_ACT_TYPE_DELTA:tools_turn(a,1,e.a);break;   /* ALGORITHM: the second */
        case K_ACT_LEFT:case K_ACT_RIGHT:tools_turn(a,1,e.type==K_ACT_RIGHT?1:-1);break;
        case K_ACT_ACCEPT:case K_ACT_SAVE:tools_do(a);break;
        case K_ACT_POINTER:if(e.b>=0&&e.b<n){if(e.b==a->tools_sel)tools_do(a);else{tools_let_go(a);a->tools_sel=(int8_t)e.b;}}else if(e.b<0&&e.a==-1)tools_close(a,0);break;
        case K_ACT_BACK:tools_close(a,0);break;
        default:break;
    }
    return 1;
}
/* an action; then, arrived at a drum track (another track, or this one's engine now DRUM), the hint: its black keys pick the lane
 * (HELP ON; the UI shows it where keys are) */
#if K_WITH_SAMPLES
int (*k_action_hook)(KApp *a,const KAction *e);
#endif
void k_dispatch_local(KApp *a,KAction e) {   /* (k_dispatch, kreisel_link.c, is this and, with the link on, a copy of it to the other screen) */
    const int t0=a->track,d0=k_is_drum(a,t0),c0=a->cur[t0],p0=a->pattern[t0];
    a->turn_steps=0;
    if(e.type==K_ACT_KNOB_TURN){a->turn_steps=(int16_t)k_knob_accel(a,e.a,e.b,e.time_ms);e.type=K_ACT_PARAM_DELTA;e.b*=2;}   /* (kreisel_play.c) */
#if K_WITH_SAMPLES
    if(k_action_hook&&!a->boom&&k_action_hook(a,&e))return;   /* (the Sampler's page: REC records the input, PRESETS step the files) */
#endif
    if(a->boom&&(e.type==K_ACT_TOOLS||e.type==K_ACT_ACCEPT||e.type==K_ACT_BACK||e.type==K_ACT_SAVE||(e.type==K_ACT_OCTAVE_DELTA&&e.a)||
                 (e.type==K_ACT_POINTER&&e.a==-1))){a->boom=0;return;}   /* Dynamite lit: pressed again, put out (nothing cleared) */
    a->act_n++;
    dispatch(a,e);
    if(a->page==K_PAGE_ROLL&&(a->lay&K_LAY_ROLL_CELLS)&&!a->rows_view){}   /* (the roll as cells: its cursor is a pitch too; nothing picked or carried) */
    else if(a->track!=t0||a->cur[a->track]!=c0||a->pattern[a->track]!=p0)roll_pick(a,a->track);   /* another step in hand: its note */
    else roll_commit(a,a->track);   /* (ROLL's knobs: the note in hand follows them) */
    if(k_is_drum(a,a->track)&&(a->track!=t0||!d0)&&!a->set_v[K_SET_HELP])k_balloon_show(&a->hint,K_BALLOON_HINT,e.time_ms);
}
static void dispatch(KApp *a,KAction e) {
    KPageGroup group;
    int cont=0;   /* (HOME held + PLAY: Continue) */
    a->clock_ms=e.time_ms;
#if K_WITH_CONNECT
    if(a->learn&&k_learn_action(a,e))return;   /* MIDI learn: the control pointed at, not turned (kreisel_io.c) */
#endif
    if(e.type==K_ACT_UNDO||e.type==K_ACT_REDO){   /* the history (D7); a menu, the settings, SAVE, a name or the tools up: nothing */
        if(!a->menu_open&&!a->settings_open&&!a->save_open&&!a->save_ask&&!a->name_open&&!a->tools_open&&(e.type==K_ACT_UNDO?k_hist_undo(a):k_hist_redo(a)))
            k_balloon_show(&a->balloon,K_BALLOON_UNDO,e.time_ms);
        return;
    }
    if(e.type==K_ACT_NAME){k_name_char(a,e.a&15,(e.a>>4)&255,(e.b>>8)&255,e.b&255);return;}   /* (a desktop's name written in place: any page) */
    if(e.type==K_ACT_GRAB&&hold_ok(a)){   /* a cursor's OK held on a step of STEP or DRUM: that step held (let go elsewhere: copied there) */
        if(e.a&&a->hold_step<0&&a->focused<a->focus_count&&a->focus[a->focused].kind==K_NODE_STEP){
            const int ix=a->focus[a->focused].index;
            if(a->page==K_PAGE_DRUM)a->cur_lane[a->track]=ix/K_STEPS;
            k_hold(a,ix%K_STEPS);a->hold_grab=1;
            return;}
        if(!e.a&&a->hold_grab&&a->hold_step>=0){
            if(a->hold_to>=0&&a->hold_to!=a->hold_step)k_hold_copy(a,a->hold_to);
            k_hold(a,-1);layout(a);
            return;}
    }
    if(e.type==K_ACT_GRAB&&!(a->page==K_PAGE_ROLL&&(a->lay&K_LAY_ROLL_CELLS)&&!a->rows_view&&!k_is_drum(a,a->track)&&!a->menu_open&&!a->settings_open&&
                             !a->save_open&&!a->save_ask&&!a->tools_open&&!a->name_open)){   /* (not the cells' grip: OK as ever, on its press) */
        a->grab=0;
        if(!e.a)return;
        e.type=K_ACT_ACCEPT;e.a=0;
    }
    if(e.type==K_ACT_HOME_DOWN){a->home_held=1;a->home_fired=0;a->home_since=e.time_ms;return;}
    if(e.type==K_ACT_HOME_UP){
        int was=a->home_held&&!a->home_fired&&(uint32_t)(e.time_ms-a->home_since)<K_HOME_TAP_MS;
        a->home_held=0;a->home_fired=0;
        if(!was)return;   /* a combo, or held to read its strip: the release does nothing */
        e.type=K_ACT_BACK;   /* a short press: HOME */
    }
    if(a->home_held && !a->home_fired && e.type!=K_ACT_PARAM_SET && e.type!=K_ACT_PAGE_GROUP_UP && e.type!=K_ACT_SETTINGS &&
       !((e.type==K_ACT_KEY||e.type==K_ACT_STEP_HOLD||e.type==K_ACT_GRAB)&&!(e.type==K_ACT_GRAB?e.a:e.b)) &&
       !((e.type==K_ACT_PARAM_DELTA||e.type==K_ACT_MASTER_DELTA||e.type==K_ACT_SOUND_DELTA||e.type==K_ACT_TYPE_DELTA||e.type==K_ACT_SELECT_DELTA||
          e.type==K_ACT_OCTAVE_DELTA)&&!e.a&&!e.b))
        a->home_fired=1;   /* HOME held + any other control (2026-11-22, controls review F1): a combo, not HOME on the release.
                            * (Releases, the link's copies: not a press) */
    if(a->home_held && e.type==K_ACT_PAGE_GROUP_DOWN && e.a==K_GROUP_GLO){   /* HOME held + GLO: the settings (again: shut); GLO is not
                                                 * held by it, so its release and HOME's do nothing */
        if(!dialog_up(a))k_dispatch(a,(KAction){K_ACT_SETTINGS,0,0,e.time_ms});
        return;
    }
    if(a->home_held && e.type==K_ACT_SAVE && !dialog_up(a)){   /* HOME held + SAVE: the page's tools (the pages without any: nothing); HOME's
                                                 * release then does nothing, the list stays open */
        a->home_fired=1;
        k_dispatch(a,(KAction){K_ACT_TOOLS,0,0,e.time_ms});
        return;
    }
    if(a->home_held && (e.type==K_ACT_REC||e.type==K_ACT_SOUND_DELTA||e.type==K_ACT_OCTAVE_DELTA)){   /* HOME held: REC undoes the last tool
                                                 * (again: redoes), PRESETS turns the octave, as OCT does everywhere (2026-11-22) */
        a->home_fired=1;
        if(e.type==K_ACT_REC){if(k_hist_undo(a))k_balloon_show(&a->balloon,K_BALLOON_UNDO,e.time_ms);}   /* (D7: a step back a press) */
        else if((e.type==K_ACT_SOUND_DELTA||e.type==K_ACT_OCTAVE_DELTA)&&e.a){a->octave=clamp(a->octave+(e.a>0?1:-1),-3,3);k_balloon_show(&a->balloon,K_BALLOON_OCTAVE,e.time_ms);}
        return;
    }
    if(a->home_held && e.type==K_ACT_PLAY){   /* HOME held + PLAY: from where it stopped (stopped; playing: a stop as PLAY's), MIDI Continue */
        a->home_fired=1;
        cont=!a->playing;
    }
    if(e.type==K_ACT_PLAY && a->group_held==K_GROUP_PATTERN && (!a->menu_open||a->menu_is_hold) && !a->settings_open && !a->save_open && !a->save_ask && !a->name_open){
        /* SEQ held + PLAY tapped: the tempo from the taps (2026-11-21; the transport left as it is; the picker the hold raised gives way) */
        if(a->tools_open)tools_close(a,0);
        a->menu_open=0;a->menu_is_hold=0;
        a->group_combo=1;
        k_tap_tempo(a,e.time_ms);
        k_balloon_show(&a->balloon,K_BALLOON_TEMPO,e.time_ms);
        return;
    }
    if(a->hold_step>=0 && hold_ok(a) && hold_dispatch(a,e))return;   /* a step held: the knobs on it alone (kreisel_step.c) */
    if(a->home_held && e.type==K_ACT_PARAM_DELTA && e.b && a->page!=K_PAGE_SONG && !a->tools_open && !a->menu_open && !a->save_open &&
       !a->save_ask && !a->name_open && !a->settings_open){   /* HOME held + K1..K4: that value back at its default (2026-11-21), its
                                                 * card shown as a turn's */
        a->home_fired=1;
        if(e.a>=0 && e.a<k_params_visible(a) && !k_page_unused(a,a->page)){
            int i,p=a->win+e.a,j=p;
            KPage pg=a->page;
            k_synth_all_sub(a,a->page,p,&pg,&j);   /* (the Switch's SOUND: its ENV and LFO items) */
            k_param_reset(a,pg,j);
            a->touched|=(uint64_t)1<<p;a->touch_ms[p]=e.time_ms;
            for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_PARAM && a->focus[i].index==p){a->focused=i;break;}
        }
        return;
    }
    if(e.type==K_ACT_SELECT_DELTA){   /* SELECT: with HOME held the track (and HOME's release does nothing), with a page key held the picker of
                                                 * its group's pages (the first detent raises it, its release goes to the one picked), else the cursor,
                                                 * a detent a step */
        int n;
        if(a->group_held>=0 && !a->home_held && !a->settings_open && !a->save_open && !a->save_ask && !a->name_open && !a->tools_open && (!a->menu_open||a->menu_is_hold)){
            if(!a->menu_open){
                if(!picker_ok(a,a->group_held)){a->group_combo=1;return;}   /* (SEL, FX: one page, nothing to pick) */
                picker_open(a);
            }
            for(n=e.a;n;n+=n>0?-1:1)menu_step(a,n>0?1:-1);
            return;
        }
        if(a->home_held){a->home_fired=1;e.type=K_ACT_TRACK_DELTA;}
        else if((a->page==K_PAGE_MIXER||a->page==K_PAGE_HOME) && !a->save_open && !a->menu_open && !a->settings_open && !a->save_ask && !a->tools_open){   /* the mixer: the strip; HOME: the
                                                 * track (its macros on the knobs): a cursor, stopping at the first and the last (no wrap) */
            e.a=clamp(a->track+e.a,0,K_TRACKS-1)-a->track;
            if(!e.a)return;
            e.type=K_ACT_TRACK_DELTA;
        }
        else{for(n=e.a;n;n+=n>0?-1:1)k_dispatch(a,(KAction){n>0?K_ACT_FOCUS_NEXT:K_ACT_FOCUS_PREV,0,0,e.time_ms});return;}
    }
    if(tools_dispatch(a,e))return;   /* the tools' list (a long press on a SEQ page) */
    if(k_save_quick(a,e))return;   /* SAVE on a synth page: overwrite the preset in hand? (kreisel_save.c) */
    if(!a->menu_open && !a->settings_open){   /* SAVE: the song slots and the user presets (kreisel_save.c); inside the settings
                                                 * SAVE is theirs (it turns the row, confirms CLEAR ALL) */
        if(a->save_open){if(k_save_dispatch(a,e))return;}
        else if(e.type==K_ACT_SAVE){k_save_open(a);return;}
    }
    if(e.type==K_ACT_OCTAVE_DELTA){   /* OCT+ / OCT- the octave, everywhere, also while something asks (yes is SAVE, no
                                                 * is HOME; before, they were yes / no there). HOME held + PRESETS turns the octave too */
        if(e.a){a->octave=clamp(a->octave+(e.a>0?1:-1),-3,3);k_balloon_show(&a->balloon,K_BALLOON_OCTAVE,e.time_ms);}
        return;
    }
    if(e.type==K_ACT_SETTINGS){if(K_SETTINGS==0)return;a->settings_open=!a->settings_open;a->settings_sel=k_setting_first(a);PLUGS_SHUT(a);a->menu_open=0;a->set_ask=0;return;}
    if(a->settings_open && e.type!=K_ACT_KEY && e.type!=K_ACT_MASTER_DELTA && e.type!=K_ACT_PLAY){
        if(a->set_ask && !(a->settings_sel==K_SET_CLEAR && (e.type==K_ACT_ACCEPT||e.type==K_ACT_SAVE||(e.type==K_ACT_POINTER&&e.b==K_SET_CLEAR))))
            {a->set_ask=0;return;}   /* CLEAR ALL armed (a dialog): SAVE (OK, a tap on its row) clears; HOME or anything else says no, the settings stay */
#if K_WITH_PLUG_LIST
        if(a->plugs_open){plugs_key(a,e);return;}
#endif
        switch(e.type){
            case K_ACT_TYPE_DELTA:{int tb=wrap(k_setting_tab(a->settings_sel)+(e.a>0?1:-1),k_setting_tabs(a)),i;   /* ALGORITHM: the tab, at its first row */
                for(i=0;i<K_SETTINGS;i++)if(k_setting_visible(a,i)&&k_setting_tab(i)==tb){a->settings_sel=i;break;}}break;
            case K_ACT_LEFT:case K_ACT_RIGHT:
                if(a->lay&K_LAY_SHEET_CURSOR){setting_turn(a,a->settings_sel,e.type==K_ACT_RIGHT?1:-1);break;}   /* a cursor's sheet: left / right the value,
                                                 * as a tool's second box; the tabs: ALGORITHM's , . (L R) */
                a->settings_sel=setting_next(a,a->settings_sel,e.type==K_ACT_RIGHT?1:-1);break;
            case K_ACT_FOCUS_NEXT:case K_ACT_DOWN:a->settings_sel=setting_next(a,a->settings_sel,1);break;
            case K_ACT_FOCUS_PREV:case K_ACT_UP:a->settings_sel=setting_next(a,a->settings_sel,-1);break;
            case K_ACT_PARAM_DELTA:setting_turn(a,a->settings_sel,e.b);break;   /* any knob turns the row's value */
            case K_ACT_VALUE_DELTA:setting_turn(a,a->settings_sel,e.a);break;
            case K_ACT_ACCEPT:case K_ACT_SAVE:setting_turn_at(a,a->settings_sel,1,1);break;
            case K_ACT_POINTER:if(k_setting_visible(a,e.b)){if(e.b==a->settings_sel)setting_turn_at(a,e.b,1,1);else a->settings_sel=e.b;}break;
            case K_ACT_BACK:a->settings_open=0;break;
            default:break;
        }
        return;
    }
    if(e.type==K_ACT_PAGE_GROUP_DOWN){
        if((unsigned)e.a<K_GROUP_COUNT && a->group_held<0){a->group_held=e.a;a->held_since_ms=e.time_ms;a->group_combo=0;}
        return;
    }
    if(e.type==K_ACT_PAGE_GROUP_UP){
        if(e.a==K_GROUP_FX)k_live_fx_up(a);   /* FX let go: the effects held stop (the locked play on) */
        if(a->group_held!=e.a)return;
        group=(KPageGroup)e.a;a->group_held=-1;
        if(a->menu_open && a->menu_is_hold){   /* the picker: let go, the page it is on opens (nothing turned, or a modifier used: it shuts, the page stays) */
            const int go=a->menu_changed&&!a->group_combo;
            a->group_combo=0;
            if(go)menu_goto(a,a->menu_selected);
            a->menu_open=0;a->menu_is_hold=0;
            return;
        }
        if(a->group_combo){a->group_combo=0;return;}   /* GLO was a modifier: stay */
        if((uint32_t)(e.time_ms-a->held_since_ms)>=500u && !a->menu_open)return;   /* held a while and let go: nothing */
        if(group==K_GROUP_PATTERN&&(a->page==K_PAGE_ROLL||a->page==K_PAGE_STEP||a->page==K_PAGE_DRUM||a->page==K_PAGE_MOTION)){
            /* SEQ again: ROLL, STEP, MOTION, the tracker, ROLL again. A drum track: DRUM, MOTION, the tracker, DRUM. */
            if(a->rows_view){a->rows_view=0;k_open_page(a,group_page(a,group,0));}
            else if(a->page==K_PAGE_MOTION)a->rows_view=1;
            else if(a->page==K_PAGE_ROLL&&!k_is_drum(a,a->track))k_open_page(a,K_PAGE_STEP);
            else k_open_page(a,K_PAGE_MOTION);
        }
        else if(!flip_page(a,group))k_open_page(a,group_page(a,group,0));
        return;
    }
    if(e.type==K_ACT_PAGE_MENU){
        /* A universal menu supersedes a page-key hold. Ignore its later release. */
        a->group_held=-1;
        if(a->menu_open){a->menu_open=0;a->menu_is_hold=0;}
        else open_menu(a,K_GROUP_ALL,0);
        return;
    }
    if(e.type==K_ACT_MASTER_DELTA){a->master=clamp(a->master+e.a,0,100);k_balloon_show(&a->balloon,K_BALLOON_MASTER,e.time_ms);return;}
    if(e.type==K_ACT_SCENE){k_scene_launch(a,e.a,e.time_ms);if(a->group_held==K_GROUP_GLO)a->group_combo=1;return;}   /* (a scene's key, a tap on the strip: under a held page key too) */
    if(e.type==K_ACT_KEY){   /* the bed plays on every page but STEP and DRUM; GLO held + a black key: mute (1st four) / solo (next four);
                              * + a white key: a scene */
        if(e.b && a->group_held==K_GROUP_FX && !a->menu_open && !a->tools_open && !a->settings_open && !a->save_open && !a->save_ask && !a->name_open){
            k_live_key(a,e.a,1,(e.b>>8)&127,e.time_ms);a->group_combo=1;return;}   /* FX held: the keys are Live FX (kreisel_live.c) */
        if(!e.b && k_live_key(a,e.a,0,0,e.time_ms))return;   /* (the release of a key that went down as an effect) */
        if(e.b && a->group_held==K_GROUP_GLO && e.a>=0 && e.a<24){
            if(e.a<16)k_scene_launch(a,e.a,e.time_ms);
            else if(e.a<20)k_mute_toggle(a,e.a-16);else k_solo_toggle(a,e.a-20);
            a->group_combo=1;return;
        }
        if(e.b && a->group_held==K_GROUP_PATTERN && k_is_drum(a,a->track) && e.a>=K_STEPS && e.a-K_STEPS<K_LANES && (!a->menu_open||a->menu_is_hold)){
            /* SEQ held + a black key on a drum track: that lane muted / back (2026-11-21; as GLO + a black key mutes a track; the picker the hold raised gives way) */
            if(a->tools_open)tools_close(a,0);
            a->menu_open=0;a->menu_is_hold=0;
            a->lane_mute[a->track]^=(uint8_t)(1u<<(e.a-K_STEPS));
            a->group_combo=1;return;
        }
        if(e.b && (a->menu_open||a->group_held>=0))return;   /* no new note under a menu or a held page key; a release always goes through */
        if(a->rows_view&&k_is_drum(a,a->track)&&(a->page==K_PAGE_DRUM||a->page==K_PAGE_ROLL||a->page==K_PAGE_STEP)&&e.a>=0&&e.a<K_LANES){
            /* the tracker on a drum track (its keys were the lane's steps, not a row's): the first eight white keys
             * are the lanes, a press puts that lane's hit on the row in hand (again: takes it away), heard */
            if(e.b){const int t=a->track;k_lane_step_toggle(a,t,e.a,a->cur[t]&15);a->cur_lane[t]=e.a;note_push(a,t,e.a,100);note_push(a,t,e.a,0);}
            return;
        }
        key_event(a,e.a,e.b,e.time_ms);return;
    }
    if(a->menu_open){
        switch(e.type){
            case K_ACT_DOWN:case K_ACT_UP:if(a->menu_cols>1){menu_row(a,e.type==K_ACT_DOWN?1:-1);break;}menu_step(a,e.type==K_ACT_DOWN?1:-1);break;
            case K_ACT_FOCUS_NEXT:case K_ACT_RIGHT:menu_step(a,1);break;
            case K_ACT_FOCUS_PREV:case K_ACT_LEFT:menu_step(a,-1);break;
            case K_ACT_ACCEPT:case K_ACT_SAVE:
                if(menu_config(a)&&a->menu_selected==k_menu_count(a)){a->menu_open=0;a->settings_open=1;a->settings_sel=k_setting_first(a);PLUGS_SHUT(a);a->set_ask=0;break;}   /* Config: the settings */
                menu_goto(a,a->menu_selected);break;
            case K_ACT_BACK:
                /* HOME cancels both the menu and the pending held-key navigation. */
                if(a->menu_is_hold)a->group_held=-1;
                a->menu_open=0;a->menu_is_hold=0;break;
            case K_ACT_POINTER:{
                int index=e.b; /* UI supplies a selected menu row when a>=0. */
                if(index>=0 && index<k_menu_count(a))menu_goto(a,index);
                break;
            }
            default:break;
        }
        return;
    }
    if(a->group_held==K_GROUP_FX && e.type==K_ACT_PARAM_DELTA){if(e.b){k_live_knob(a,e.a,e.b);a->group_combo=1;}return;}   /* FX held: K1 .. K4 Live FX's */
    if(a->group_held>=0)return;   /* (a page key held: SELECT opens its tools, above; nothing else moves) */
    if(a->rows_view && (a->page==K_PAGE_ROLL||a->page==K_PAGE_DRUM||a->page==K_PAGE_STEP) &&
       (e.type==K_ACT_FOCUS_NEXT||e.type==K_ACT_FOCUS_PREV||(e.type==K_ACT_PARAM_DELTA&&e.a==0))){
        /* the tracker as ROLL (2026-11-22): SELECT the row (the step), as down / up; K1 the
         * column (the track), as right / left, a column a detent (K2..K4 as before) */
        if(e.type==K_ACT_PARAM_DELTA){if(!e.b)return;e.type=e.b>0?K_ACT_RIGHT:K_ACT_LEFT;}
        else e.type=e.type==K_ACT_FOCUS_NEXT?K_ACT_DOWN:K_ACT_UP;
    }
    if(a->rows_view && (a->page==K_PAGE_ROLL||a->page==K_PAGE_DRUM||a->page==K_PAGE_STEP) &&
       (e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT||e.type==K_ACT_UP||e.type==K_ACT_DOWN||e.type==K_ACT_ACCEPT)){
        /* the tracker view: up / down the row (the step), left / right the column (the track, on the same row); OK
         * a note there (the note in hand's pitch, length, velocity) or the step emptied; a drum track: the lane in hand's step */
        const int t=a->track,st=a->cur[t],p=a->pattern[t];
        if(e.type==K_ACT_UP||e.type==K_ACT_DOWN)select_step(a,st+(e.type==K_ACT_DOWN?1:-1));
        else if(e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT){
            const int n=clamp(t+(e.type==K_ACT_RIGHT?1:-1),0,K_TRACKS-1);
            a->cur[n]=st;a->track=n;seq_follow(a);select_step(a,st);
        }else if(k_is_drum(a,t))k_lane_step_toggle(a,t,a->cur_lane[t],st);
        else if(k_roll_count(a,t,p,st))k_roll_clear(a,t,p,st);
        else k_roll_add(a,t,p,st,a->rnote[t]<0||a->rnote[t]>127?60:a->rnote[t],a->rlen[t]?a->rlen[t]:1,a->rvel[t]?a->rvel[t]:100);
        return;
    }
    if(a->page==K_PAGE_ROLL && (a->lay&K_LAY_ROLL_CELLS) && !k_is_drum(a,a->track) &&
       (e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT||e.type==K_ACT_UP||e.type==K_ACT_DOWN||e.type==K_ACT_ACCEPT||e.type==K_ACT_VALUE_DELTA||e.type==K_ACT_GRAB)){
        /* the roll as cells: the cursor a step and a pitch (cur, rnote); OK puts a note there or takes it away, the
         * value keys its length (an empty cell: the next note's) */
        const int t=a->track,p=a->pattern[t];
        int sl=k_roll_at(a,t,p,a->cur[t],a->rnote[t]);
        if(e.type==K_ACT_GRAB&&e.a){a->grab=1;a->grab_moved=0;return;}   /* OK down: a grip */
        if(e.type==K_ACT_GRAB){const int moved=a->grab_moved;a->grab=a->grab_moved=0;if(moved)return;e.type=K_ACT_ACCEPT;}   /* let go unmoved: OK */
        if(a->grab&&(e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT||e.type==K_ACT_UP||e.type==K_ACT_DOWN)){
            /* OK held: the note under the cursor edited where the cursor is on it. Its head: left / right its start
             * (the length with it); its tail: its end (the length); its middle: the whole note in time; up / down: its pitch. On an
             * empty cell: notes drawn along the way, as A + a direction */
            const int d=e.type==K_ACT_RIGHT||e.type==K_ACT_UP?1:-1,hz=e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT;
            a->grab_moved=1;
            if(sl<0){   /* draw: here, then the next cell */
                if(!k_roll_count(a,t,p,a->cur[t])||k_roll_at(a,t,p,a->cur[t],a->rnote[t])<0)k_roll_add(a,t,p,a->cur[t],a->rnote[t],1,a->rvel[t]?a->rvel[t]:100);
                if(hz)a->cur[t]=clamp(a->cur[t]+d,0,K_STEPS-1);else a->rnote[t]=clamp(a->rnote[t]+d,0,127);
                if(k_roll_at(a,t,p,a->cur[t],a->rnote[t])<0)k_roll_add(a,t,p,a->cur[t],a->rnote[t],1,a->rvel[t]?a->rvel[t]:100);
            }else{
                const KNote n=a->roll[t][sl];
                const int s0=n.at&15,s1=s0+n.len-1,c=a->cur[t];
                if(!hz){   /* the pitch */
                    const int to=clamp(n.note+d,0,127);
                    k_roll_set(a,t,sl,s0,to,n.len);a->rnote[t]=to;
                }else if(c==s0&&(d<0||n.len>1)&&!(c==s1&&d>0)){   /* the head: the start */
                    if(s0+d>=0&&s0+d<=s1){k_roll_set(a,t,sl,s0+d,n.note,n.len-d);a->cur[t]=s0+d;}
                }else if(c==s1){   /* the tail: the end */
                    if(s1+d<K_STEPS&&s1+d>=s0){k_roll_set(a,t,sl,s0,n.note,n.len+d);a->cur[t]=s1+d;}
                }else if(s0+d>=0&&s1+d<K_STEPS){k_roll_set(a,t,sl,s0+d,n.note,n.len);a->cur[t]=c+d;}   /* the middle: the whole */
            }
            sl=k_roll_at(a,t,p,a->cur[t],a->rnote[t]);a->rsel[t]=sl;
            if(sl>=0){a->rlen[t]=a->roll[t][sl].len;a->rvel[t]=a->roll[t][sl].vel;}
            {int i;for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_STEP&&a->focus[i].index==a->cur[t]){a->focused=i;break;}}
            return;
        }
        switch(e.type){
            case K_ACT_LEFT:case K_ACT_RIGHT:a->cur[t]=clamp(a->cur[t]+(e.type==K_ACT_RIGHT?1:-1),0,K_STEPS-1);break;
            case K_ACT_UP:case K_ACT_DOWN:a->rnote[t]=clamp(a->rnote[t]+(e.type==K_ACT_UP?1:-1),0,127);break;
            case K_ACT_ACCEPT:
                if(sl>=0)k_roll_remove(a,t,sl);
                else{k_roll_add(a,t,p,a->cur[t],a->rnote[t],clamp(a->rlen[t],1,K_STEPS-a->cur[t]),a->rvel[t]?a->rvel[t]:100);k_preview(a,a->rnote[t],1);k_preview(a,a->rnote[t],0);}
                break;
            default:{const int d=e.a>0?1:e.a<0?-1:0;
                if(sl>=0){KNote *n=&a->roll[t][sl];n->len=(uint8_t)clamp(n->len+d,1,K_STEPS-(n->at&15));a->rlen[t]=n->len;}
                else a->rlen[t]=clamp(a->rlen[t]+d,1,K_STEPS);
                break;}
        }
        sl=k_roll_at(a,t,p,a->cur[t],a->rnote[t]);   /* the note under the cursor is the one in hand (its length, its velocity shown) */
        a->rsel[t]=sl;
        if(sl>=0){a->rlen[t]=a->roll[t][sl].len;a->rvel[t]=a->roll[t][sl].vel;}
        {int i;for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_STEP&&a->focus[i].index==a->cur[t]){a->focused=i;break;}}   /* (the cursor: the cell) */
        return;
    }
    if((a->lay&K_LAY_MIX_KEYS) && a->page!=K_PAGE_MIXER && (e.type==K_ACT_UP||e.type==K_ACT_DOWN) && !a->menu_open && !a->settings_open && !a->save_open
       && a->focus_count && a->focused<a->focus_count && a->focus[a->focused].kind==K_NODE_PARAM){   /* a keyboard alone (the Zero): on the
                                                 * knob pages up / down a row, the same column (its right walked the row's end only) */
        const int vis=k_params_visible(a),col=vis>0?a->focus[a->focused].index%vis:0,row=vis>0?a->win/vis:0,rows=page_rows(a,a->page);
        int i;
        if(e.type==K_ACT_UP&&row==0)goto as_before;   /* (up from the first row: as before) */
        if(vis>0&&row+(e.type==K_ACT_DOWN?1:-1)<rows){
            mixer_row(a,e.type==K_ACT_DOWN?1:-1);   /* (the FM-1's SELECT over the rows: stops at the last) */
            for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_PARAM&&a->focus[i].index==a->win+col){a->focused=i;break;}
        }
        return;
    }
    as_before:
    if(a->page==K_PAGE_MIXER && (a->lay&K_LAY_MIX_KEYS)){   /* a keyboard alone (the Zero): left / right the strip (the track),
                                                 * up / down the control in it (Level Pan B1 B2); its value is the value keys' (K L) */
        int i,cur=a->focus[a->focused].kind==K_NODE_PARAM?a->focus[a->focused].index:0;
        if(e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT){int t=clamp(a->track+(e.type==K_ACT_RIGHT?1:-1),0,K_TRACKS-1);if(t!=a->track){a->track=t;seq_follow(a);}return;}
        if(e.type==K_ACT_UP||e.type==K_ACT_DOWN){
            static const int8_t ORDER[4]={2,3,1,0};   /* top to bottom as the strip draws them: B1, B2, Pan, the fader (up is up) */
            int at=0,to;
            while(at<3&&ORDER[at]!=cur)at++;
            to=ORDER[clamp(at+(e.type==K_ACT_DOWN?1:-1),0,3)];
            for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_PARAM&&a->focus[i].index==to){a->focused=i;break;}
            return;
        }
        if(e.type==K_ACT_VALUE_DELTA&&a->focus[a->focused].kind!=K_NODE_PARAM)for(i=0;i<a->focus_count;i++)if(a->focus[i].kind==K_NODE_PARAM){a->focused=i;break;}
    }
    if(a->page==K_PAGE_MOTION && (e.type==K_ACT_FOCUS_NEXT||e.type==K_ACT_FOCUS_PREV||e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT||e.type==K_ACT_PARAM_DELTA||e.type==K_ACT_ACCEPT||e.type==K_ACT_UP||e.type==K_ACT_DOWN||e.type==K_ACT_TYPE_DELTA)){
        KAutoRow row[K_MOTIONS+K_LOCKS];
        const int t=a->track,pat=a->pattern[t]&3,n=k_auto_rows(a,t,pat,row,K_MOTIONS+K_LOCKS);
        int sel=a->motion_sel;
        if(sel<0)sel=0;
        if(sel>n)sel=n;
        if(e.type==K_ACT_TYPE_DELTA)k_motion_clear(a,t,pat);
        else if(e.type==K_ACT_FOCUS_NEXT||e.type==K_ACT_RIGHT||e.type==K_ACT_DOWN)sel=sel<n?sel+1:0;
        else if(e.type==K_ACT_FOCUS_PREV||e.type==K_ACT_LEFT||e.type==K_ACT_UP)sel=sel>0?sel-1:n;
        else if(e.type==K_ACT_ACCEPT){
            if(sel==n){int lane=0,k=0,at=(pat<<4)|(a->step>=0?a->step&15:a->cur[t]&15);if(k_motion_target(a,t,0,&lane,&k))k_motion_set(a,t,at,lane,k,k_motion_base(a,t,lane,k));}
            else if(row[sel].mode==K_AUTO_LOCK)k_lock_clear(a,t,row[sel].at,row[sel].lane,row[sel].k);
            else k_motion_del(a,row[sel].idx);
        }else if(e.type==K_ACT_PARAM_DELTA&&e.b){
            const int d=a->turn_steps?a->turn_steps:e.b;
            if(e.a==3)a->motion_on^=(uint8_t)(1u<<t);
            else if(sel<n&&row[sel].mode!=K_AUTO_LOCK){
                KMotion *m=&a->motion[row[sel].idx];
                if(e.a==0){int st=clamp((m->at&15)+(d>0?1:-1),0,K_STEPS-1),dup;m->at=(uint8_t)((m->at&0xF0)|st);a->motion_gen++;dup=k_motion_find(a,t,m->at,m->lane,m->k);if(dup>=0&&dup!=row[sel].idx)k_motion_del(a,dup);}
                else if(e.a==1){int lane=m->lane,k=m->k,ni,nt=k_motion_targets(a,t),dup;for(ni=0;ni<nt;ni++){int ln,kk;if(k_motion_target(a,t,ni,&ln,&kk)&&kk==k&&ln==(m->lane&(K_LANES-1)))break;}ni=clamp(ni+(d>0?1:-1),0,nt-1);if(k_motion_target(a,t,ni,&lane,&k)){m->k=(uint8_t)k;m->lane=(uint8_t)(lane|(m->lane&K_MOTION_SMOOTH));a->motion_gen++;dup=k_motion_find(a,t,m->at,m->lane,m->k);if(dup>=0&&dup!=row[sel].idx)k_motion_del(a,dup);}}
                else if(e.a==2)k_motion_set(a,t,m->at,m->lane,m->k,m->v+d);
            }else if(sel<n&&row[sel].mode==K_AUTO_LOCK&&e.a==2)k_lock_set(a,t,row[sel].at,row[sel].lane,row[sel].k,row[sel].v+d);
            else if(sel==n&&(e.a==0||e.a==2)){int lane=0,k=0,at=(pat<<4)|(a->cur[t]&15);if(k_motion_target(a,t,0,&lane,&k))k_motion_set(a,t,at,lane,k,k_motion_base(a,t,lane,k));}
        }
        a->motion_sel=(int8_t)sel;
        if(a->motion_sel<a->motion_off)a->motion_off=(uint8_t)a->motion_sel;
        if(a->motion_sel>=a->motion_off+6)a->motion_off=(uint8_t)(a->motion_sel-5);
        return;
    }
    if(a->page==K_PAGE_SONG && (e.type==K_ACT_FOCUS_NEXT||e.type==K_ACT_FOCUS_PREV||e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT||e.type==K_ACT_PARAM_DELTA)){
        /* SONG, the chain: SELECT (left / right) the entry, its end's column last (stops at the
         * ends); K1 its scene, K2 its bars (on the end's column: K1 adds an entry, K2 Stop / Loop); K3 K4 nothing */
        const int f=k_chain_entry(a);
        if(e.type==K_ACT_PARAM_DELTA)song_turn(a,f,e.a,e.b);
        else song_focus(a,f+(e.type==K_ACT_FOCUS_NEXT||e.type==K_ACT_RIGHT?1:-1));
        return;
    }
    switch(e.type){
        case K_ACT_FOCUS_NEXT:if(a->page==K_PAGE_ROLL)roll_walk(a,1);else if(a->page==K_PAGE_DRUM)select_lane(a,a->cur_lane[a->track]+1);else if(k_page_rowed(a->page))mixer_row(a,1);else if(!slide(a,1))a->focused=wrap(a->focused+1,a->focus_count);break;
        case K_ACT_FOCUS_PREV:if(a->page==K_PAGE_ROLL)roll_walk(a,-1);else if(a->page==K_PAGE_DRUM)select_lane(a,a->cur_lane[a->track]-1);else if(k_page_rowed(a->page))mixer_row(a,-1);else if(!slide(a,-1))a->focused=wrap(a->focused-1,a->focus_count);break;
        case K_ACT_UP:if(!move_grid(a,0,-1))move_spatial(a,0,-1);break;
        case K_ACT_DOWN:if(!move_grid(a,0,1))move_spatial(a,0,1);break;
        case K_ACT_LEFT:if(mixer_across(a,-1))break;if(!slide(a,-1)&&!move_grid(a,-1,0))move_spatial(a,-1,0);break;
        case K_ACT_RIGHT:if(mixer_across(a,1))break;if(!slide(a,1)&&!move_grid(a,1,0))move_spatial(a,1,0);break;
        case K_ACT_ACCEPT:activate(a);break;
        default:break;
    }
    if((e.type==K_ACT_UP||e.type==K_ACT_DOWN||e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT)&&a->page==K_PAGE_DRUM&&a->focused<a->focus_count&&
       a->focus[a->focused].kind==K_NODE_STEP)a->cur[a->track]=(KVal)(a->focus[a->focused].index%K_STEPS);   /* (the cursor's cell: the step in hand, CHANCE's) */
    switch(e.type){
        case K_ACT_BACK:   /* HOME: the mixer; on the mixer, the track's macros; on them, the mixer again. OCT- (e.b): the mixer */
#ifndef KREISEL_BITMAP_FONT   /* (a keyboard's: not in the FM-1's build, its image as it was) */
            if(e.a==2&&a->page==K_PAGE_SOUND&&a->focused<a->focus_count&&a->focus[a->focused].kind==K_NODE_SOUND){   /* a keyboard's Del on the
                                                 * engine's bar: the engine before (OK there: the one after) */
                engine_step(a,-1,e.time_ms);break;}
#endif
            if(a->page==K_PAGE_MIXER){if(!e.b)k_open_page(a,K_PAGE_HOME);}
            else k_open_page(a,K_PAGE_MIXER);
            break;
        case K_ACT_REC:a->recording=!a->recording;if(!a->recording)k_motion_restore(a);break;
        case K_ACT_PLAY:a->playing=!a->playing;a->count_in=0;if(!a->playing)k_motion_restore(a);
            if(a->playing){a->play_ms=e.time_ms;a->last_idx=-1;a->clk.pulses=a->clk.pend=0;a->clk.seen=a->clk.cont=0;
                a->play_cont=(uint8_t)cont;a->play_from=(uint8_t)(cont&&a->stop_step>0?a->stop_step:0);
                if(a->play_from)a->play_ms=e.time_ms-(uint32_t)(a->play_from*15000u+(uint32_t)a->bpm-1u)/(uint32_t)a->bpm;   /* (the clock as if that step were reached now) */
                if(!cont&&a->recording&&a->set_v[K_SET_COUNT]&&a->clock_src<=0&&!k_link_on(a)){   /* armed, Count-in: a bar of clicks first, the steps after it */
                    a->count_in=1;a->play_ms=e.time_ms+240000u/(uint32_t)(a->bpm>0?a->bpm:120);a->step=-1;a->beat=0;}
                /* on SONG: the chain, from the entry in hand (its column; the end's: the first), each its bars, then it stops or
                 * loops; elsewhere what sounds loops. What sounds is kept from here (Take) */
                {const int len=k_chain_len(a),e=k_chain_entry(a);
                a->chain_play=a->page==K_PAGE_SONG&&len>0&&!cont;   /* (Continue: what sounded, not the chain from its entry) */
                a->chain_pos=e<len?e:0;}
                a->hist_n=0;a->hist_open=0;a->hist_bar0=0;a->bars_played=0;a->chain_bar0=0;
                if(!a->chain_play&&a->scene_now>=0)k_hist_begin(a,a->scene_now,0);}
            else{int t;uint8_t w[K_TRACKS];a->stop_step=(int8_t)(a->step>=0?(a->step+1)%K_STEPS:0);a->beat=-1;a->step=-1;a->chain_play=0;
                memcpy(w,a->pat_next,sizeof w);   /* stopped: what waited is taken now, the scene first (as the bar takes them) */
                if(a->scene_next>=0)k_scene_apply(a,a->scene_next);
                for(t=0;t<K_TRACKS;t++)if(w[t]){k_pattern_set(a,t,w[t]-1);a->pat_next[t]=0;k_scene_hand(a,t);}}
            if(a->chain_play){memset(a->pat_next,0,sizeof a->pat_next);a->scene_next=-1;}
            break;
        case K_ACT_TRACK_DELTA:a->track=wrap(a->track+e.a,K_TRACKS);seq_follow(a);roll_aim(a);break;
        case K_ACT_PARAM_DELTA:
            if(e.a>=0 && e.a<k_params_visible(a)) {   /* e.a is the knob's place in the window */
                int i,p=a->win+e.a;
                add_param(a,a->page,p,a->turn_steps?a->turn_steps:e.b);   /* (a device's knob: slow one a detent, fast more) */
                if(a->page==K_PAGE_MIXER){a->lock_page=K_PAGE_MIXER;a->lock_win=0;}   /* (a held step's cards: the level and the pan next) */
                a->touched|=(uint64_t)1<<p;a->touch_ms[p]=e.time_ms;
                for(i=0;i<a->focus_count;i++)   /* focus follows the knob last turned */
                    if(a->focus[i].kind==K_NODE_PARAM && a->focus[i].index==p){a->focused=i;break;}
            }
            break;
        case K_ACT_SOUND_DELTA:   /* PRESETS: the user presets, one a detent (kreisel_save.c); only where the preset's name is on the screen
                                 * the synth's pages and HOME's macros, or (e.b) from where a screen shows it (a desktop's header) */
            if(e.b||a->page==K_PAGE_SOUND||a->page==K_PAGE_EDIT||a->page==K_PAGE_ENV1||a->page==K_PAGE_ENV2||a->page==K_PAGE_LFO||a->page==K_PAGE_HOME||
               a->page==K_PAGE_MIXER)   /* (the mixer: its strips name the presets) */
                k_save_preset_step(a,e.a);
            break;
        case K_ACT_TYPE_DELTA:   /* ALGORITHM: the engine on its pages, the effect in hand on FX, the pattern on SEQ; nothing elsewhere */
            if(a->page==K_PAGE_SOUND||a->page==K_PAGE_EDIT||a->page==K_PAGE_ENV1||a->page==K_PAGE_ENV2||a->page==K_PAGE_LFO)engine_step(a,e.a,e.time_ms);
            else if(a->page==K_PAGE_ROLL||a->page==K_PAGE_STEP||a->page==K_PAGE_DRUM){   /* SEQ: the pattern, A .. D (stops at the ends) */
                const int t=a->track,cur=a->pat_next[t]?a->pat_next[t]-1:a->pattern[t];   /* (playing: it waits for the bar; turned on from what waits) */
                if(k_pattern_ask(a,t,cur+(e.a>0?1:-1)))k_balloon_show(&a->balloon,K_BALLOON_PATTERN,e.time_ms);}
            else if(a->page==K_PAGE_FX){int slot=0;k_fx_item(a,a->win,&slot,0);   /* the effect of the row's slot (stops at the ends) */
                k_fx_type_step(a,slot,e.a,0);a->touched|=(uint64_t)1<<(slot*4);a->touch_ms[slot*4]=e.time_ms;}
            break;
        case K_ACT_STEP_TOGGLE:
            if((a->page==K_PAGE_STEP||a->page==K_PAGE_ROLL||a->page==K_PAGE_DRUM) && e.a>=0 && e.a<K_STEPS){
                int i,t=a->track;
                if(a->page==K_PAGE_DRUM){a->lane_on[t][a->cur_lane[t]]^=(uint16_t)(1u<<e.a);k_hist_lane(a,t,a->cur_lane[t],e.a);}   /* the lane in hand */
                else step_toggle(a,t,e.a);
                for(i=0;i<a->focus_count;i++)
                    if(a->focus[i].kind==K_NODE_STEP && a->focus[i].index==(a->page==K_PAGE_DRUM?a->cur_lane[t]*K_STEPS+e.a:e.a)){a->focused=i;break;}
            }
            break;
        case K_ACT_KEY:key_event(a,e.a,e.b,e.time_ms);break;
        case K_ACT_STEP_HOLD:if(e.b&&hold_ok(a))k_hold(a,e.a);else if(!e.b&&a->hold_step==e.a)k_hold(a,-1);break;
        case K_ACT_LANE_SELECT:if(k_is_drum(a,a->track) && e.a>=0 && e.a<K_LANES)select_lane(a,e.a);break;
        case K_ACT_VALUE_DELTA:value_delta(a,e.a,e.time_ms);break;
        case K_ACT_POINTER:{int n=k_hit_focus(a,e.a,e.b);
            if(n>=0){a->focused=n;activate(a);
                if(a->focus[n].kind==K_NODE_PARAM){int k=a->focus[n].index;a->touched|=(uint64_t)1<<k;a->touch_ms[k]=e.time_ms;}}   /* a touched card opens */
            break;}
        default:break;
    }
}
