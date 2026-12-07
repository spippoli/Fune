/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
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
    { K_PAGE_ROLL, K_PAGE_STEP },   /* SEQ: the piano roll (DRUM for a drum track: group_page), then the step view (not for a drum track) */
    { K_PAGE_MIXER, K_PAGE_BUS1, K_PAGE_BUS2, K_PAGE_SONG },   /* GLO: pressed again and again, MIXER BUS 1 BUS 2 SONG */
    { K_PAGE_SOUND, K_PAGE_SOUND, K_PAGE_SOUND },
    { K_PAGE_ENV1, K_PAGE_ENV2 },   /* ENV: each envelope with where it goes (ENV DEST's values, on the two pages) */
    { K_PAGE_FX },
    { K_PAGE_EDIT },   /* EDIT: the engine's second half */
    { K_PAGE_LFO },
    { K_PAGE_ARP, K_PAGE_SCL },
    { K_PAGE_HOME, K_PAGE_ROLL, K_PAGE_STEP, K_PAGE_SONG, K_PAGE_SOUND, K_PAGE_ENV1, K_PAGE_ENV2, K_PAGE_FX, K_PAGE_MIXER, K_PAGE_BUS1, K_PAGE_BUS2, K_PAGE_LFO, K_PAGE_ARP, K_PAGE_SCL, K_PAGE_TRACKS, K_PAGE_EDIT }
};
static const int group_sizes[K_GROUP_COUNT] = {2, 4, 1, 2, 1, 1, 1, 2, 16};
static const char *page_names[K_PAGE_COUNT] = {
    "HOME", "STEP", "DRUM", "ROLL", "SONG", "SYNTH", "ENV 1", "ENV 2", "ENV DEST", "FX", "MIXER", "BUS 1", "BUS 2", "LFO", "ARP", "SCL", "CLOCK", "TRACKS", "EDIT"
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
int k_menu_count(const KApp *a) {
    if (a->menu_group == K_GROUP_PATTERN) return k_is_drum_sel(a) ? 1 : 2;   /* a drum track has no piano roll */
    return group_sizes[a->menu_group];
}
int k_is_drum(const KApp *a, int t) { return k_engine_at(a->sound[t])->drum; }
static int k_is_drum_sel(const KApp *a) { return k_is_drum(a, a->track); }
KPage k_seq_page(const KApp *a) { return k_is_drum(a, a->track) ? K_PAGE_DRUM : K_PAGE_ROLL; }   /* a synth track: the piano roll; a drum track: its lanes */
/* the first page of SEQ (the second of the list of all pages) is the view of the track in hand: the piano roll, or DRUM for a drum engine; the
 * step view (STEP) is the second page of SEQ for a synth track */
static KPage group_page(const KApp *a, int g, int i) { return (g == K_GROUP_PATTERN && i == 0) || (g == K_GROUP_ALL && i == 1) ? k_seq_page(a) : (g == K_GROUP_ALL && i == 2) ? K_PAGE_STEP : groups[g][i]; }
KPage k_menu_page(const KApp *a, int i) { return group_page(a, a->menu_group, clamp(i, 0, k_menu_count(a)-1)); }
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
int k_roll_add(KApp *a, int t, int p, int step, int note, int len, int vel) {
    int i, free_ = -1;
    if (t < 0 || t >= K_TRACKS || p < 0 || p > 3 || step < 0 || step >= K_STEPS || note < 0 || note > 127) return -1;
    len = clamp(len, 1, K_STEPS - step); vel = clamp(vel, 1, 127);
    for (i = 0; i < K_ROLL_NOTES; i++) {
        KNote *n = &a->roll[t][i];
        if (n->len && n->at == (uint8_t)(p << 4 | step) && n->note == note) { n->len = (uint8_t)len; n->vel = (uint8_t)vel; return i; }
        if (!n->len && free_ < 0) free_ = i;
    }
    if (free_ < 0) return -1;
    a->roll[t][free_] = (KNote){(uint8_t)(p << 4 | step), (uint8_t)len, (uint8_t)note, (uint8_t)vel};
    roll_bits(a, t, p);
    return free_;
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
    step = clamp(step, 0, K_STEPS - 1);
    n->at = (uint8_t)((n->at & 0xF0) | step); n->note = (uint8_t)clamp(note, 0, 127); n->len = (uint8_t)clamp(len, 1, K_STEPS - step);
    roll_bits(a, t, n->at >> 4);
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
    a->rnote[t] = clamp(a->rnote[t], 0, 127); a->rlen[t] = clamp(a->rlen[t], 1, K_STEPS - (n->at & 15)); a->rvel[t] = clamp(a->rvel[t], 1, 127);
    if (n->note == a->rnote[t] && n->len == a->rlen[t] && n->vel == a->rvel[t]) return;
    for (o = 0; o < K_ROLL_NOTES; o++) if (o != a->rsel[t] && a->roll[t][o].len && a->roll[t][o].at == n->at && a->roll[t][o].note == a->rnote[t]) a->roll[t][o].len = 0;
    n->note = (uint8_t)a->rnote[t]; n->len = (uint8_t)a->rlen[t]; n->vel = (uint8_t)a->rvel[t];
}
/* a step switched (STEP, ROLL's cell): its notes gone, or the note in hand's pitch, length and velocity put there */
static void step_toggle(KApp *a, int t, int s) {
    const int p = a->pattern[t];
    a->cur[t] = s;
    if (k_roll_count(a, t, p, s)) k_roll_clear(a, t, p, s);
    else a->rsel[t] = k_roll_add(a, t, p, s, a->rnote[t], a->rlen[t], a->rvel[t]);
    roll_pick(a, t);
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
int k_page_unused(const KApp *a, KPage page)
{
    const int t = a->track;
    if (page != K_PAGE_ENV1 && page != K_PAGE_ENV2 && page != K_PAGE_ENV_DEST && page != K_PAGE_LFO) return 0;
    return !k_track_missing(a, t) && a->sound[t] >= 0 && a->sound[t] < K_ENGINE_COUNT &&
           (k_engine_at(a->sound[t])->gate || k_engine_at(a->sound[t])->uid == K_UID('D', 'R', 'U', 'M'));   /* (DRUM: its lanes' are on SOUND) */
}
int k_track_audible(const KApp *a, int t) { return a->solo ? (a->solo >> t) & 1 : !((a->mute >> t) & 1); }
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
    if(old>=0 && old<K_ENGINE_COUNT+8 && !a->missing[t].uid){
        for(i=0;i<K_ENGINE_PARAMS;i++)a->eng_mem[t][old][i]=(int16_t)a->params[t][K_PAGE_SOUND][4+i];
        a->eng_mem_set[t]|=1u<<old;
    }
    if(e>=0 && e<K_ENGINE_COUNT+8 && (a->eng_mem_set[t]>>e&1u)){
        a->missing[t].uid=0;
        for(i=0;i<k_engine_at(e)->nparams;i++)a->params[t][K_PAGE_SOUND][4+i]=k_param_clamp(&k_engine_at(e)->edit[i],a->eng_mem[t][e][i]);
    } else engine_defaults(a,t);
}
static void engine_defaults(KApp *a,int t) {
    int i;
    a->missing[t].uid=0;   /* another engine chosen: what the missing plugin held is let go, as a DAW does on a replace */
    for(i=0;i<K_ENGINE_PARAMS;i++)a->params[t][K_PAGE_SOUND][4+i]=i<k_engine_at(a->sound[t])->nparams?k_engine_at(a->sound[t])->edit[i].def:0;   /* items 4..: its rows */
    if(k_engine_at(a->sound[t])->gate){   /* an organ: ENV 1 a gate (A 0, S full, a short release) */
        int *e=a->params[t][K_PAGE_ENV1];
        e[0]=0;e[1]=50;e[2]=100;e[3]=10;
    }
}
#include "presets_factory.c"   /* the factory presets */
int k_factory_apply(KApp *a, int t, int n) {
    const int i = factory_at(k_engine_uid(a->sound[t]), n);
    int k;
    if (i < 0 || k_track_missing(a, t)) return -1;
    for (k = 0; k < K_MAX_PARAMS; k++) a->params[t][K_PAGE_ENV_DEST][k] = 50;   /* (where ENV 1 goes: none, as the last sound's must not
                                                * stay; then the engine's own defaults, its ENV link among them) */
    engine_defaults(a, t);
    if (!k_engine_at(a->sound[t])->gate)   /* (an organ keeps its gate) */
        for (k = 0; k < 8; k++) a->params[t][K_PAGE_ENV1][k] = 50;
    for (k = 0; k < 8; k++) a->params[t][K_PAGE_ENV2][k] = 50;
    for (k = 0; k < 8; k++) a->params[t][K_PAGE_LFO][k] = k_page_desc(K_PAGE_LFO)[k].def;
    for (k = 0; k < K_MAX_PARAMS; k++) a->params[t][K_PAGE_FX][k] = k == 0 || k == 4 ? 0 : 50;   /* the inserts empty: a preset holds them
                                                * (a user preset brings its own), so a factory one does not keep the last sound's */
    factory_set(a, t, i);
    a->preset_slot[t] = -1; a->factory[t] = (int8_t)n; a->preset_dirty[t] = 0;
    snprintf(a->preset_name[t], sizeof a->preset_name[t], "%s", FACTORY[i].name);
    return 0;
}
int k_engine_macro(int index, int k) {   /* an engine's macros are its own declaration (KEngine.macro) */
    int m = k_engine_at(index)->macro[k < 0 ? 0 : k > 3 ? 3 : k];
    return m < k_engine_at(index)->nparams ? m : 0;
}
int k_page_rowed(KPage page) { return K_IS_HOME(page) || page == K_PAGE_SOUND || page == K_PAGE_EDIT || page == K_PAGE_ENV1 || page == K_PAGE_ENV2 || page == K_PAGE_FX || page == K_PAGE_LFO; }
int k_param_count(KPage page) { return page == K_PAGE_HOME ? 4 : K_IS_HOME(page) ? K_HOME_ITEMS :   /* (HOME: the macros alone; TRACKS: the levels, pans, colours too) */ page == K_PAGE_CLOCK || page == K_PAGE_STEP || page == K_PAGE_DRUM || page == K_PAGE_SONG ? 3 : page == K_PAGE_SOUND ? K_ENGINE_PARAMS : page == K_PAGE_EDIT || page == K_PAGE_ENV1 || page == K_PAGE_ENV2 ? 8 : page == K_PAGE_FX ? K_FX_ITEMS : page == K_PAGE_LFO ? 8 : 4; }
/* the engine's k-th parameter of the track in hand: its slot, or, for a slot that stands for the host's (KF_LINK_FENV), the host's */
static int *eng_slot(KApp *a, int k) {
    const KEngine *e = k_engine_at(a->sound[a->track]);
    if (k < 0) k = 0;
    if (k >= K_ENGINE_PARAMS) k = K_ENGINE_PARAMS - 1;
    if (k < e->nparams && e->edit[k].fmt == KF_LINK_FENV) return &a->params[a->track][K_PAGE_ENV_DEST][1];
    if (k < 10 && e->uid == K_UID('D', 'R', 'U', 'M')) {   /* the lane in hand's: PIECE LVL PAN | TUNE TONE DCAY CLIK | ATK PDEP PTIM */
        static const uint8_t DRUM_LANE[10] = {0, 4, K_LANE_PAN, 1, 2, 3, K_LANE_ENV + 3, K_LANE_ENV, K_LANE_ENV + 1, K_LANE_ENV + 2};
        return &a->lane_p[a->track][a->cur_lane[a->track]][DRUM_LANE[k]];
    }
    return &a->params[a->track][K_PAGE_SOUND][4 + k];
}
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
/* the items a page has on this screen and track */
int k_page_count(const KApp *a, KPage page)
{
    if (page == K_PAGE_FX) return 8 + 4 * (fx_extra_rows(a, 0) + fx_extra_rows(a, 1));
    if (phase_envelopes(a) && (page == K_PAGE_ENV1 || page == K_PAGE_ENV2)) return 12;   /* DCO | DCW | DCA, A D S R each */
    return env_pair(a, page) ? 16 : drum_kit(a) && page == K_PAGE_ENV1 ? 4 :
           drum_kit(a) && page == K_PAGE_LFO ? 9 : k_param_count(page);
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
int *k_param(KApp *a, KPage page, int i) {
    { KPage pg; int j; if (k_synth_all_sub(a, page, i, &pg, &j)) return k_param(a, pg, j); }   /* (the Switch's SOUND: ENV, LFO) */
    page = k_item_page(a, page, &i);   /* a pair's second page */
    if (page == K_PAGE_ENV1 && drum_kit(a)) return &a->lane_p[a->track][a->cur_lane[a->track]][K_LANE_ENV + (i & 3)];   /* the lane's ATK PDEP PTIM CLIK */
    if (page == K_PAGE_FX) return &a->params[a->track][page][k_fx_item(a, i, 0, 0)];
    if (page == K_PAGE_CLOCK || page == K_PAGE_STEP || page == K_PAGE_DRUM || page == K_PAGE_SONG) return i == 0 ? &a->bpm : i == 1 ? &a->swing : &a->clock_src;   /* global: not a track's */
    if (page == K_PAGE_SOUND && i >= 0 && i < K_ENGINE_PARAMS) return eng_slot(a, i);   /* the engine's own, in its order, from K1 (the engine: ALGORITHM) */
    if ((page == K_PAGE_ENV1 || page == K_PAGE_ENV2) && phase_envelopes(a)) {   /* DCO, DCW, DCA */
        const int k = i < 0 ? 0 : i > 11 ? 11 : i;
        return k < 4 ? &a->params[a->track][K_PAGE_ENV2][4 + k] : k < 8 ? &a->params[a->track][K_PAGE_ENV1][k - 4] : &a->params[a->track][K_PAGE_ENV2][k - 8];
    }
    if (page == K_PAGE_ENV1 && i >= 4) return &a->params[a->track][K_PAGE_ENV_DEST][i - 4 < 3 ? i - 4 : 2];   /* ENV 1's destinations: PIT FLT SHP */
    if (page == K_PAGE_ENV2 && i >= 4) return &a->params[a->track][K_PAGE_ENV_DEST][3];   /* ENV 2's: the level */
    if (page == K_PAGE_EDIT) return eng_slot(a, k_engine_at(a->sound[a->track])->page2 + i);   /* the engine's from page2 on */
    if (page == K_PAGE_ROLL) {   /* the step in hand and what it holds */
        int t = a->track, c = a->cur[t];
        (void)c; return i == 0 ? &a->cur[t] : i == 1 ? &a->rnote[t] : i == 2 ? &a->rlen[t] : &a->rvel[t];   /* (the note in hand's: roll_commit) */
    }
    if (K_IS_HOME(page)) {   /* rows: MACRO (the track in hand's four), then LEVEL, PAN, TRACK COLOR (the four knobs the four tracks) */
        if (i < 4) return eng_slot(a, k_engine_macro(a->sound[a->track], i));   /* the first row: the macros of the track in hand (where its engine keeps them: a drum's, its lane's) */
        return i < K_HOME_COLOR0 ? &a->params[K_HOME_TRACK(i)][K_PAGE_MIXER][(i - 4) / K_TRACKS] : &a->tcolor[K_HOME_TRACK(i)];
    }
    if (page == K_PAGE_BUS1 || page == K_PAGE_BUS2) return &a->params[0][page][i];   /* the buses: one pair for the song (kept with track 1) */
    if (page == K_PAGE_MIXER) return &a->params[a->track][page][i];   /* the track in hand: its level, pan and two sends (ALGORITHM picks the track) */
    return &a->params[a->track][page][i < 0 ? 0 : i >= K_MAX_PARAMS ? K_MAX_PARAMS - 1 : i];   /* (never past the page's slots) */
}
int k_param_get(const KApp *a, KPage page, int i) { return *k_param((KApp *)a, page, i); }
int k_params_visible(const KApp *a) {
    int n = k_page_count(a, a->page);
    if ((a->lay & K_LAY_SYNTH_ALL) && a->page == K_PAGE_SOUND) {   /* (all of it, and its ENV and LFO: as many as k_synth_all_sub maps) */
        int m;
        if (k_track_missing(a, a->track)) return 1;
        m = k_page_count(a, K_PAGE_ENV1) + k_page_count(a, K_PAGE_LFO);
        return k_engine_at(a->sound[a->track])->nparams + (m < K_SYNTH_ALL_MOD ? m : K_SYNTH_ALL_MOD);
    }
    return a->shown < n ? a->shown : n;
}
/* Nodes only say what can be focused; the platform's UI places them (k_set_bounds). The parameters are the window. */
static void layout(KApp *a) {
    int i, n, vis = k_params_visible(a);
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
        for (n=0; n<K_TRACKS*K_SCENES; ++n) node(a,K_NODE_SCENE,n);
        for (i=0; i<vis; ++i) node(a,K_NODE_PARAM,a->win+i);   /* the sequencer's cards: tempo, swing, clock */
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
    for(t=0;t<K_TRACKS;t++){a->preset_slot[t]=-1;a->factory[t]=-1;}
    a->shown=K_DEFAULT_SHOWN;
    a->touched=0;
    a->beat=-1;
    a->step=-1;a->last_idx=-1;
    a->battery=-1;
    a->master=80;
    a->group_held=-1;
    for(t=0;t<K_TRACKS;t++) {
        memset(a->roll[t],0,sizeof a->roll[t]);a->steps[t][0]=a->steps[t][1]=a->steps[t][2]=a->steps[t][3]=0;
        a->rsel[t]=-1;a->rnote[t]=60;a->rlen[t]=1;a->rvel[t]=100;
        if(t==0)k_roll_fill(a,0,0,0x1111,60);   /* a pulse to start from */
        a->lane_on[t][0]=0x1111;a->lane_on[t][1]=0x1010;a->lane_on[t][2]=0x5555;   /* a beat to start a drum track from */
        for(s=0;s<K_LANES;s++){   /* a kit: BD SD CH OH CP, a low and a high tom, a rim (drum_kreisel.c's pieces) */
            static const int8_t PC[K_LANES]={0,3,21,22,15,6,6,10},TU[K_LANES]={64,64,64,64,64,40,90,64};
            a->lane_p[t][s][0]=PC[s];a->lane_p[t][s][1]=TU[s];a->lane_p[t][s][2]=64;a->lane_p[t][s][3]=64;a->lane_p[t][s][4]=100;
            a->lane_p[t][s][5]=0;a->lane_p[t][s][6]=50;a->lane_p[t][s][7]=50;a->lane_p[t][s][8]=0;a->lane_p[t][s][K_LANE_PAN]=50;}   /* ENV: no attack, the piece's sweep, no click; centred */
        for(s=0;s<K_SCENES;s++)a->song[s][t]=(uint8_t)((s/2+t)%4);
        for(p=0;p<K_PAGE_COUNT;p++)
            for(j=0;j<K_MAX_PARAMS;j++)a->params[t][p][j]=50;
        a->params[t][K_PAGE_FX][0]=0;a->params[t][K_PAGE_FX][4]=0;   /* both inserts start empty */
        a->params[t][K_PAGE_MIXER][0]=K_LEVEL_0DB;   /* the level at 0 dB (kreisel_level.h) */
        a->params[t][K_PAGE_BUS1][3]=a->params[t][K_PAGE_BUS2][3]=K_LEVEL_0DB;   /* the buses' RTN: 0 dB */
        a->params[t][K_PAGE_MIXER][2]=a->params[t][K_PAGE_MIXER][3]=0;   /* B1, B2: sending nothing (a bus runs only while sent to) */
        engine_defaults(a,t);
        {int pg,k;for(pg=0;pg<K_PAGE_COUNT;pg++){const KParamDesc *d=k_page_desc((KPage)pg);if(d&&pg!=K_PAGE_CLOCK)for(k=0;k<(pg==K_PAGE_LFO?9:4);k++)a->params[t][pg][k]=d[k].def;}}   /* LFO, ARP, SCL start at their defaults */
    }
    layout(a);
}
void k_open_page(KApp *a,KPage p) {
    int env2_half;
    if ((unsigned)p>=K_PAGE_COUNT) return;
    /* Paired ENV pages are one canvas, but choosing ENV2 must focus its
     * right-hand DCA/ENV2 controls. The old redirect always reset to row 0
     * (ENV1), making the ENV2 menu choice appear broken on wide screens. */
    env2_half = p==K_PAGE_ENV2 && (a->lay&K_LAY_ENV_PAIR) && !drum_kit(a);
    if (p==K_PAGE_ENV2 && phase_envelopes(a)) {p=K_PAGE_ENV1;env2_half=1;}   /* PHASE: one page; ENV 2 opens its DCA row */
    if (p==K_PAGE_ENV2 && ((a->lay&K_LAY_ENV_PAIR) || drum_kit(a))) p=K_PAGE_ENV1;
    if (p==K_PAGE_ROLL && k_is_drum(a,a->track)) p=K_PAGE_DRUM;   /* a drum track has lanes, not a roll */
    if (p!=a->page) k_balloon_show(&a->balloon,p==K_PAGE_SOUND&&!a->set_v[K_SET_HELP]?K_BALLOON_HINT:K_BALLOON_PAGE,a->clock_ms);   /* (HELP OFF: no hint) */   /* a new page names itself for a moment (SYNTH: says how to move its rows) */
    a->page=p;a->focused=0;a->win=env2_half?8:0;a->touched=0;a->menu_open=0;a->menu_is_hold=0;a->menu_changed=0;layout(a);
}
/* the settings: a row each, its value turned or pressed */
#include "kreisel_version.h"
static const char *const SV_ONOFF[2]={"ON","OFF"}, *const SV_LEDS[3]={"ON","DIM","OFF"};
static const char *const SV_SCREEN[5]={"NEVER","5 MIN","15 MIN","30 MIN","60 MIN"};
static const struct { const char *name; uint8_t tab, n; const char *const *v; } SETS[K_SETTINGS]={
    {"LEDS",0,3,SV_LEDS},{"ANIM",0,2,SV_ONOFF},{"SCREEN OFF",0,5,SV_SCREEN},{"HELP",0,2,SV_ONOFF},
    {"RESTORE LAST",1,2,SV_ONOFF},{"CLEAR ALL",1,0,0},{"ABOUT",1,0,0}};
static const char *const SET_TABS[K_SETTING_TABS]={"DISPLAY","SYSTEM"};
const char *k_setting_name(int i) { return i>=0&&i<K_SETTINGS?SETS[i].name:""; }
int k_setting_tab(int i) { return i>=0&&i<K_SETTINGS?SETS[i].tab:0; }
const char *k_setting_tab_name(int t) { return t>=0&&t<K_SETTING_TABS?SET_TABS[t]:""; }
const char *k_setting_value(const KApp *a,int i) {
    if(i==K_SET_CLEAR)return a->set_ask?"AGAIN: CLEAR":"TURN";
    if(i==K_SET_ABOUT)return "KREISEL " KREISEL_VERSION;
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
    if(SETS[i].n){int v=wrap?((int)a->set_v[i]+1)%SETS[i].n:clamp((int)a->set_v[i]+(d>0?1:-1),0,SETS[i].n-1);if(v!=a->set_v[i]){a->set_v[i]=(uint8_t)v;a->set_pending=1;}}
}
/* CLEAR ALL: a new song, as at the first power-on; what the device owns (its screen, battery, level, octave, settings) kept */
static void song_clear(KApp *a) {
    const unsigned lay=a->lay;const int shown=a->shown,battery=a->battery,charging=a->charging,master=a->master,octave=a->octave;
    const uint32_t clock_ms=a->clock_ms;const uint8_t pending=a->set_pending;uint8_t set_v[K_SETTINGS];
    memcpy(set_v,a->set_v,sizeof set_v);
    k_init_released(a);
    a->lay=lay;a->clock_ms=clock_ms;memcpy(a->set_v,set_v,sizeof set_v);a->set_pending=pending;   /* (a setting changed before: still to keep) */
    k_set_battery(a,battery,charging);k_set_shown(a,shown);a->master=master;a->octave=octave;
    memset(a->steps,0,sizeof a->steps);memset(a->lane_on,0,sizeof a->lane_on);   /* (no first pattern either: all clear) */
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
static int flip_pages(const KApp *a,int g,KPage *list) {   /* the group's synth pages, each once, in order */
    int j,k,n=0;
    for(j=0;j<group_sizes[g];j++){
        KPage q=group_page(a,g,j);
        if(q!=K_PAGE_SOUND&&q!=K_PAGE_EDIT&&q!=K_PAGE_ENV1&&q!=K_PAGE_ENV2&&q!=K_PAGE_LFO&&q!=K_PAGE_ARP&&q!=K_PAGE_SCL&&q!=K_PAGE_FX&&
           q!=K_PAGE_MIXER&&q!=K_PAGE_BUS1&&q!=K_PAGE_BUS2&&q!=K_PAGE_SONG)return 0;
        if(k_page_unused(a,q))continue;
        if(q==K_PAGE_ENV2&&((a->lay&K_LAY_ENV_PAIR)||phase_envelopes(a)||drum_kit(a)))continue;   /* (ENV 2 is on ENV 1's page there) */
        for(k=0;k<n&&list[k]!=q;k++){}
        if(k==n)list[n++]=q;
    }
    return n;
}
static int flip_at(const KApp *a,int g,KPage *list,int *n) {   /* the page in hand's place among them, or -1 */
    int j;
    *n=flip_pages(a,g,list);
    for(j=0;j<*n&&list[j]!=a->page;j++){}
    return j<*n?j:-1;
}
int k_page_tabs(const KApp *a,int *at) {   /* the tabs beside the preset (0: none) */
    KPage list[8];
    int g,n,j;
    *at=0;
    for(g=0;g<K_GROUP_ALL;g++)if((j=flip_at(a,g,list,&n))>=0){*at=j;return n>1?n:0;}
    return 0;
}
static int flip_page(KApp *a,int g) {
    KPage list[8];
    int n,j=flip_at(a,g,list,&n);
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
    if(dir>0 && n.index==a->win+vis-1 && a->win+vis<k_page_count(a,a->page)) a->win+=step;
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
static void open_menu(KApp *a,KPageGroup group,int by_hold) {
    if((unsigned)group>=K_GROUP_COUNT)return;
    a->menu_open=1;a->menu_is_hold=by_hold;a->menu_changed=0;a->menu_group=group;a->menu_selected=0;
    int i;
    for(i=0;i<group_sizes[group];i++)
        if(group_page(a,group,i)==a->page){a->menu_selected=i;break;}
    /* In paired mode ENV1 and ENV2 map to one displayed page. The current
     * window tells us which half was active, both in ENV's group menu and
     * the global PAGES menu (which also contains both entries). */
    if ((a->lay&K_LAY_ENV_PAIR) && a->page==K_PAGE_ENV1 &&
        a->win>=8 && !drum_kit(a)) {
        for (i=0;i<k_menu_count(a);i++)
            if (group_page(a,group,i)==K_PAGE_ENV2) {a->menu_selected=i;break;}
    }
}
static void menu_step(KApp *a,int delta) {
    a->menu_selected=wrap(a->menu_selected+delta,k_menu_count(a));
    a->menu_changed=1;
}
static void menu_row(KApp *a,int d) {   /* the tiles: a row up or down (none past the first or the last: it stays) */
    const int n=a->menu_selected+d*a->menu_cols;
    if(n>=0&&n<k_menu_count(a)){a->menu_selected=n;a->menu_changed=1;}
}
static void activate(KApp *a) {
    const KFocusNode *n;
    int t=a->track;
    if(!a->focus_count)return;
    n=&a->focus[a->focused];
    switch(n->kind){
        case K_NODE_TRACK:a->track=n->index;break;
        case K_NODE_STEP:
            if(a->page==K_PAGE_DRUM){a->cur_lane[t]=n->index/K_STEPS;a->lane_on[t][a->cur_lane[t]]^=(uint16_t)(1u<<(n->index%K_STEPS));}
            else step_toggle(a,t,n->index);   /* a step is taken as it is switched */
            break;
        case K_NODE_SCENE:{int tr=n->index/K_SCENES,scene=n->index%K_SCENES;
            a->song[scene][tr]=(uint8_t)((a->song[scene][tr]+1)%5);break;}
        case K_NODE_SOUND:engine_step(a,1,a->clock_ms);break;   /* the engine's bar: the next engine */
        case K_NODE_PARAM:break;
    }
}
/* a turn of a parameter: a percentage, but an insert's effect steps one way or the other */
static void add_param_raw(KApp *a,KPage page,int i,int delta);
/* what a preset holds: the engine, ENV, ENV DEST, LFO, FX, and HOME's macros (the engine's) */
static int preset_part(KPage page,int i) { return page==K_PAGE_SOUND||page==K_PAGE_EDIT||page==K_PAGE_ENV1||page==K_PAGE_ENV2||page==K_PAGE_ENV_DEST||page==K_PAGE_LFO||page==K_PAGE_FX||(K_IS_HOME(page)&&i<4); }
/* the value a turn stops at on its way across (a bipolar's 0, a pan's centre, a fader's 0 dB), or -999: none. A turn that would
 * pass over it lands on it (the FM-1's knobs step 2 a detent: from an odd value 0 would be stepped over), the next goes on. */
static int param_center(const KApp *a,KPage page,int i) {
    const KParamDesc *d=0;
    if(k_page_unused(a,page))return -999;
    { KPage pg; int j; if(k_synth_all_sub(a,page,i,&pg,&j))return param_center(a,pg,j); }   /* (the Switch's SOUND: its ENV and LFO items) */
    page=k_item_page(a,page,&i);
    if(page==K_PAGE_MIXER)return i==0?K_LEVEL_0DB:i==1?50:-999;
    if(page==K_PAGE_BUS1||page==K_PAGE_BUS2)return i==3?K_LEVEL_0DB:-999;
    if(K_IS_HOME(page)&&i>=4&&i<K_HOME_COLOR0)return (i-4)/K_TRACKS==0?K_LEVEL_0DB:50;   /* HOME's LEVEL and PAN rows */
    if((page==K_PAGE_ENV1&&i>=4)||(page==K_PAGE_ENV2&&i==4))return 50;   /* a destination: 50 none */
    if(k_track_missing(a,a->track))return -999;
    if(k_page_desc(page)&&i>=0&&i<(page==K_PAGE_LFO?9:k_param_count(page)))d=&k_page_desc(page)[i];
    else if(page==K_PAGE_SOUND){const KEngine *en=k_engine_at(a->sound[a->track]);if(i<en->nparams)d=&en->edit[i];}
    else if(page==K_PAGE_EDIT){const KEngine *en=k_engine_at(a->sound[a->track]);if(en->page2+i<en->nparams)d=&en->edit[en->page2+i];}
    else if(K_IS_HOME(page)&&i<4)d=&k_engine_at(a->sound[a->track])->edit[k_engine_macro(a->sound[a->track],i)];
    return d&&d->fmt!=KF_ENUM&&d->min<0&&d->max>0?0:-999;
}
static void add_param(KApp *a,KPage page,int i,int delta) {
    int old,c,*p;
    { KPage pg; int j; if (k_synth_all_sub(a, page, i, &pg, &j)) { page = pg; i = j; } }   /* (the Switch's SOUND: its ENV and LFO items) */
    p=k_param(a,page,i);
    old=*p;
    add_param_raw(a,page,i,delta);
    c=param_center(a,page,i);
    if(c!=-999&&((old<c&&*p>c)||(old>c&&*p<c)))*p=c;   /* across the centre: it stops there */
    if(*k_param(a,page,i)!=old && preset_part(page,i))a->preset_dirty[a->track]=1;
}
static void add_param_raw(KApp *a,KPage page,int i,int delta);
/* a MIDI control change (any channel): CC 7 the level of the track in hand, CC 10 its pan, CC 16..19 its four macros (HOME's first
 * row), set where the controller is (0..127 over the parameter's range); the rest are not heard */
void k_cc_in(KApp *a,int cc,int v) {
    KPage page;int i,lo,hi,*p,old;
    v=clamp(v,0,127);
    if(cc==7||cc==10){page=K_PAGE_MIXER;i=cc==7?0:1;lo=0;hi=100;}
    else if(cc>=16&&cc<=19){
        const KParamDesc *d;
        if(k_track_missing(a,a->track))return;
        page=K_PAGE_HOME;i=cc-16;d=&k_engine_at(a->sound[a->track])->edit[k_engine_macro(a->sound[a->track],i)];lo=d->min;hi=d->max;
    } else return;
    p=k_param(a,page,i);old=*p;
    add_param_raw(a,page,i,lo+((hi-lo)*v+63)/127-old);
    if(*p!=old&&preset_part(page,i))a->preset_dirty[a->track]=1;
}
static void add_param_raw(KApp *a,KPage page,int i,int delta) {
    if(k_page_unused(a,page))return;   /* (ORGAN's ENV and LFO: none) */
    int *p;
    page=k_item_page(a,page,&i);   /* a pair's second page: its own item */
    p=k_param(a,page,i);
    if(k_track_missing(a,a->track) && (page==K_PAGE_SOUND || page==K_PAGE_EDIT || (K_IS_HOME(page) && i<4))) {}   /* no plugin: its values are kept, not turned */
    else if(page==K_PAGE_SOUND && i>=k_engine_at(a->sound[a->track])->page2 && !(a->lay & K_LAY_SYNTH_ALL)) {}   /* past its SOUND half: nothing (but on one page for all) */
    else if(page==K_PAGE_EDIT) {   /* the engine's second half */
        const KEngine *en=k_engine_at(a->sound[a->track]);
        int k=en->page2+i;
        if(k<en->nparams){const KParamDesc *d=&en->edit[k];if(d->fmt==KF_ENUM||d->max-d->min<=60)delta=(delta>0)-(delta<0);*p=clamp(*p+delta,d->min,d->max);}
    }
    else if(page==K_PAGE_SOUND) {   /* the engine's own parameter (item i is its ith): its range, one at a time where there are few values */
        const KParamDesc *d=&k_engine_at(a->sound[a->track])->edit[i];
        if(d->fmt==KF_ENUM||d->max-d->min<=60) delta=(delta>0)-(delta<0);
        *p=clamp(*p+delta,d->min,d->max);
    }
    else if(k_page_desc(page)) {   /* STEP, DRUM, LFO, ARP, SCL, CLOCK: the descriptor's range; one at a time where there are few values */
        const KParamDesc *d=&k_page_desc(page)[i];
        if(d->max<=d->min) return;
        if(d->fmt==KF_ENUM||d->fmt==KF_MNOTE||d->max-d->min<=60) delta=(delta>0)-(delta<0);   /* (a note: a semitone a detent) */
        *p=clamp(*p+delta,d->min,d->max);
    }
    else if(K_IS_HOME(page) && i<4) {   /* a macro of the track in hand: its engine's range */
        const KParamDesc *d=&k_engine_at(a->sound[a->track])->edit[k_engine_macro(a->sound[a->track],i)];
        if(d->fmt==KF_ENUM||d->max-d->min<=60) delta=(delta>0)-(delta<0);
        *p=clamp(*p+delta,d->min,d->max);
    }
    else if(K_IS_HOME(page) && i>=K_HOME_COLOR0) *p=clamp(*p+(delta>0)-(delta<0),0,K_PALETTE-1);   /* a colour of the palette, one at a time */
    else if(page==K_PAGE_SOUND) {}   /* the other cards of the engine row are for what comes (the preset): nothing to turn yet */
    else if(page==K_PAGE_FX) {
        int slot, param;
        k_fx_item(a, i, &slot, &param);
        if(param == -1) *p=clamp(*p+(delta>0)-(delta<0),0,k_effect_count());
        else if(param != -3) *p=clamp(*p+delta,0,100);
        (void)slot;
    }
    else *p=clamp(*p+delta,0,100);
}
static void value_delta(KApp *a,int delta,uint32_t ms) {
    KFocusNode n=a->focus[a->focused];
    int t=a->track;
    if(n.kind==K_NODE_PARAM){
        add_param(a,a->page,n.index,delta);(void)t;
        a->touched|=(uint64_t)1<<n.index;a->touch_ms[n.index]=ms;
    } else if(n.kind==K_NODE_SCENE){
        int tr=n.index/K_SCENES,s=n.index%K_SCENES;
        a->song[s][tr]=(uint8_t)clamp((int)a->song[s][tr]+delta,0,4);
    } else if(n.kind==K_NODE_SOUND){engine_step(a,delta,ms);}   /* the engine's bar (a D-pad, a touch): the engine */
}
void k_tick(KApp *a,uint32_t time_ms) {
    a->clock_ms=time_ms;
    k_clock_poll(a,time_ms);
    if(a->playing) {
        uint64_t idx=(uint64_t)(uint32_t)(time_ms-a->play_ms)*(uint64_t)a->bpm/15000u;   /* a 16th is 15000 / bpm ms */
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
    if(a->set_pending && !a->settings_open && !a->playing && (uint32_t)(time_ms-a->set_try_ms)>=2000u){   /* (a flash erase: not while playing) */
        a->set_try_ms=time_ms;
        if(k_settings_save(a)==0)a->set_pending=0;   /* (a failed write is tried again, every 2 s) */
    }
    if(a->home_held && !a->home_fired && (uint32_t)(time_ms-a->home_since)>=500){   /* HOME held: the settings (their release does nothing) */
        a->home_fired=1;
        if(K_SETTINGS>0){a->settings_open=1;a->settings_sel=0;a->menu_open=0;a->save_open=0;a->save_ask=0;a->set_ask=0;}
    }
    if(a->group_held>=0 && !a->group_combo && !a->menu_open && !a->save_open && !a->settings_open && (uint32_t)(time_ms-a->held_since_ms)>=350)
        open_menu(a,(KPageGroup)a->group_held,1);
}
/* a key of the bed. A drum track, on every page: a black key picks its lane and plays it, a white key switches a step of that lane. STEP: a white key switches a step. ROLL, after Felucca's step
 * entry: with the track armed (REC) and stopped, the keys pressed together write the step in hand and the cursor moves on when
 * they are all up; playing and armed, a key writes the step the playhead is on (live recording). Not armed, a key does nothing yet. */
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
static int midi_held(const KApp *a){int i;for(i=0;i<128;i++)if(a->midi_on[i])return 1;return 0;}
static void rec_note(KApp *a,int t,int note,int vel){
    const int p=a->pattern[t];
    if(a->playing&&a->step>=0){const int s=a->step%K_STEPS;a->rsel[t]=k_roll_add(a,t,p,s,note,1,vel);a->cur[t]=s;}
    else{
        const int s=a->cur[t];
        if(!a->entry_open)k_roll_clear(a,t,p,s);
        a->rsel[t]=k_roll_add(a,t,p,s,note,a->rlen[t],vel);
        a->entry_open=1;
    }
    roll_pick(a,t);
}
static void entry_done(KApp *a,int t){   /* stopped, armed: every key and MIDI note of the chord up, on to the next step */
    if(a->entry_open&&!a->keys_down&&!midi_held(a)){a->cur[t]=wrap(a->cur[t]+1,K_STEPS);a->entry_open=0;roll_pick(a,t);}
}
void k_note_in(KApp *a,int note,int vel){
    int t=a->track;
    if(note<0||note>127)return;
    if(vel<=0){   /* a release: to the track (and the lane) its note went to, whatever track is in hand now */
        if(a->midi_on[note]){const int t0=a->midi_on[note]-1;note_push(a,t0,a->midi_lane[note],0);a->midi_on[note]=0;if(!k_is_drum(a,t0))entry_done(a,t0);}
        return;
    }
    if(k_is_drum(a,t)){   /* a drum track: the GM drum notes hit the lanes */
        static const int8_t GM[12]={0,-1,1,4,1,5,2,5,2,6,3,7};   /* 36 BD .. 47: BD - SD CP SD LT CH LT CH MT OH MT */
        int l=note>=36&&note<48?GM[note-36]:note==48||note==50?7:note==49||note==57?9:note==51||note==59?8:-1;
        if(l>=K_LANES)l=-1;   /* (the cymbals: no lane of the eight) */
        if(l>=0){if(a->midi_on[note])note_push(a,a->midi_on[note]-1,a->midi_lane[note],0);   /* (that note held before, maybe on a synth track: let go first) */
            note_push(a,t,l,clamp(vel,1,127));a->midi_on[note]=(uint8_t)(t+1);a->midi_lane[note]=(uint8_t)l;
            if(a->recording){int s=a->playing&&a->step>=0?a->step:a->cur[t];a->lane_on[t][l]|=(uint16_t)(1u<<s);}}
        return;
    }
    if(a->midi_on[note])note_push(a,a->midi_on[note]-1,a->midi_lane[note],0);   /* (the same note again: the one before let go first) */
    note_push(a,t,note,clamp(vel,1,127));a->midi_on[note]=(uint8_t)(t+1);a->midi_lane[note]=(uint8_t)note;
    if(a->recording)rec_note(a,t,note,clamp(vel,1,127));
}
static void key_event(KApp *a,int id,int down,uint32_t ms) {
    int t=a->track;
    (void)ms;
    if(id<0||id>26)return;
    if(!down && !(a->keys_down>>id&1))return;   /* not a sounding key (it switched a step) */
    if(!down){   /* a release: to the track the key played, whatever track is in hand now (a synth key let go on a drum track rang on) */
        const int t0=a->key_track[id];
        a->keys_down&=~(1u<<id);
        note_push(a,t0,a->key_note[id],0);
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
            a->lane_on[t][a->cur_lane[t]]^=(uint16_t)(1u<<id);
            for(i=0;i<a->focus_count;i++)
                if(a->focus[i].kind==K_NODE_STEP && a->focus[i].index==a->cur_lane[t]*K_STEPS+id){a->focused=i;break;}
            return;
        }
        if(id-K_STEPS>=K_LANES)return;   /* (the last three black keys: no lane) */
        select_lane(a,id-K_STEPS);
        a->keys_down|=1u<<id;a->key_note[id]=(uint8_t)(id-K_STEPS);
        note_push(a,t,id-K_STEPS,100);
        if(a->recording){int s=a->playing&&a->step>=0?a->step:a->cur[t];a->lane_on[t][id-K_STEPS]|=(uint16_t)(1u<<s);}
        return;
    }
    if(down && (a->page==K_PAGE_STEP||a->page==K_PAGE_DRUM)){   /* the step pages: the keys are the steps */
        if(id<K_STEPS)k_dispatch(a,(KAction){K_ACT_STEP_TOGGLE,id,0,ms});
        else if(a->page==K_PAGE_DRUM)k_dispatch(a,(KAction){K_ACT_LANE_SELECT,id-16,0,ms});
        return;
    }
    if(down){
        a->keys_down|=1u<<id;
        a->key_note[id]=(uint8_t)k_key_pitch(a,id);
        note_push(a,t,a->key_note[id],100);
        if(a->recording)rec_note(a,t,a->key_note[id],100);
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
/* an action; then, arrived at a drum track (another track, or this one's engine now DRUM), the hint: its black keys pick the lane
 * (HELP ON; the UI shows it where keys are) */
void k_dispatch(KApp *a,KAction e) {
    const int t0=a->track,d0=k_is_drum(a,t0),c0=a->cur[t0],p0=a->pattern[t0];
    a->act_n++;
    dispatch(a,e);
    if(a->track!=t0||a->cur[a->track]!=c0||a->pattern[a->track]!=p0)roll_pick(a,a->track);   /* another step in hand: its note */
    else roll_commit(a,a->track);   /* (ROLL's knobs: the note in hand follows them) */
    if(k_is_drum(a,a->track)&&(a->track!=t0||!d0)&&!a->set_v[K_SET_HELP])k_balloon_show(&a->hint,K_BALLOON_HINT,e.time_ms);
}
static void dispatch(KApp *a,KAction e) {
    KPageGroup group;
    a->clock_ms=e.time_ms;
    if(e.type==K_ACT_HOME_DOWN){a->home_held=1;a->home_fired=0;a->home_since=e.time_ms;return;}
    if(e.type==K_ACT_HOME_UP){
        int was=a->home_held&&!a->home_fired;
        a->home_held=0;a->home_fired=0;
        if(!was)return;   /* the hold opened the settings: the release does nothing */
        e.type=K_ACT_BACK;   /* a short press: HOME */
    }
    if(e.type==K_ACT_SELECT_DELTA){   /* SELECT: with HOME held the track (and HOME's release does nothing), else the cursor, a detent a step */
        int n;
        if(a->home_held){a->home_fired=1;e.type=K_ACT_TRACK_DELTA;}
        else if((a->page==K_PAGE_MIXER||a->page==K_PAGE_HOME) && !a->save_open && !a->menu_open && !a->settings_open && !a->save_ask){   /* the mixer: the strip; HOME: the
                                                 * track (its macros on the knobs): a cursor, stopping at the first and the last (no wrap) */
            e.a=clamp(a->track+e.a,0,K_TRACKS-1)-a->track;
            if(!e.a)return;
            e.type=K_ACT_TRACK_DELTA;
        }
        else{for(n=e.a;n;n+=n>0?-1:1)k_dispatch(a,(KAction){n>0?K_ACT_FOCUS_NEXT:K_ACT_FOCUS_PREV,0,0,e.time_ms});return;}
    }
    if(k_save_quick(a,e))return;   /* SAVE on a synth page: overwrite the preset in hand? (kreisel_save.c) */
    if(!a->menu_open && !a->settings_open){   /* SAVE: the song slots and the user presets (kreisel_save.c); inside the settings
                                                 * SAVE is theirs (it turns the row, confirms CLEAR ALL) */
        if(a->save_open){if(k_save_dispatch(a,e))return;}
        else if(e.type==K_ACT_SAVE){k_save_open(a);return;}
    }
    if(e.type==K_ACT_SETTINGS){if(K_SETTINGS==0)return;a->settings_open=!a->settings_open;a->settings_sel=0;a->menu_open=0;a->set_ask=0;return;}
    if(a->settings_open && e.type!=K_ACT_KEY && e.type!=K_ACT_MASTER_DELTA && e.type!=K_ACT_OCTAVE_DELTA && e.type!=K_ACT_PLAY){
        if(a->set_ask && !(a->settings_sel==K_SET_CLEAR && (e.type==K_ACT_PARAM_DELTA||e.type==K_ACT_VALUE_DELTA||e.type==K_ACT_ACCEPT||e.type==K_ACT_SAVE||(e.type==K_ACT_POINTER&&e.b==K_SET_CLEAR))))
            {a->set_ask=0;if(e.type!=K_ACT_BACK)return;}   /* CLEAR ALL armed: anything else says no (and does nothing more) */
        switch(e.type){
            case K_ACT_TYPE_DELTA:{int tb=wrap(k_setting_tab(a->settings_sel)+(e.a>0?1:-1),K_SETTING_TABS),i;   /* ALGORITHM: the tab, at its first row */
                for(i=0;i<K_SETTINGS;i++)if(k_setting_tab(i)==tb){a->settings_sel=i;break;}}break;
            case K_ACT_FOCUS_NEXT:case K_ACT_DOWN:case K_ACT_RIGHT:a->settings_sel=wrap(a->settings_sel+1,K_SETTINGS);break;
            case K_ACT_FOCUS_PREV:case K_ACT_UP:case K_ACT_LEFT:a->settings_sel=wrap(a->settings_sel-1,K_SETTINGS);break;
            case K_ACT_PARAM_DELTA:setting_turn(a,a->settings_sel,e.b);break;   /* any knob turns the row's value */
            case K_ACT_VALUE_DELTA:setting_turn(a,a->settings_sel,e.a);break;
            case K_ACT_ACCEPT:case K_ACT_SAVE:setting_turn_at(a,a->settings_sel,1,1);break;
            case K_ACT_POINTER:if(e.b>=0&&e.b<K_SETTINGS){if(e.b==a->settings_sel)setting_turn_at(a,e.b,1,1);else a->settings_sel=e.b;}break;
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
        if(a->group_held!=e.a)return;
        group=(KPageGroup)e.a;a->group_held=-1;
        if(a->group_combo){a->group_combo=0;return;}   /* GLO was a modifier: stay */
        if(a->menu_open && a->menu_is_hold){
            if(a->menu_changed)k_open_page(a,k_menu_page(a,a->menu_selected));
            else {a->menu_open=0;a->menu_is_hold=0;}
        }else if(!flip_page(a,group))k_open_page(a,group_page(a,group,0));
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
    if(e.type==K_ACT_OCTAVE_DELTA){a->octave=clamp(a->octave+e.a,-3,3);k_balloon_show(&a->balloon,K_BALLOON_OCTAVE,e.time_ms);return;}
    if(e.type==K_ACT_KEY){   /* the bed plays on every page but STEP and DRUM; GLO held + a black key: mute (1st four) / solo (next four) */
        if(e.b && a->group_held==K_GROUP_GLO && e.a>=16 && e.a<24){
            if(e.a<20)a->mute^=(uint8_t)(1u<<(e.a-16));else a->solo^=(uint8_t)(1u<<(e.a-20));
            a->group_combo=1;return;
        }
        if(e.b && (a->menu_open||a->group_held>=0))return;   /* no new note under a menu or a held page key; a release always goes through */
        key_event(a,e.a,e.b,e.time_ms);return;
    }
    if(a->menu_open){
        switch(e.type){
            case K_ACT_DOWN:case K_ACT_UP:if(a->menu_cols>1){menu_row(a,e.type==K_ACT_DOWN?1:-1);break;}menu_step(a,e.type==K_ACT_DOWN?1:-1);break;
            case K_ACT_FOCUS_NEXT:case K_ACT_RIGHT:menu_step(a,1);break;
            case K_ACT_FOCUS_PREV:case K_ACT_LEFT:menu_step(a,-1);break;
            case K_ACT_ACCEPT:case K_ACT_SAVE:k_open_page(a,k_menu_page(a,a->menu_selected));break;
            case K_ACT_BACK:
                /* HOME cancels both the menu and the pending held-key navigation. */
                if(a->menu_is_hold)a->group_held=-1;
                a->menu_open=0;a->menu_is_hold=0;break;
            case K_ACT_POINTER:{
                int index=e.b; /* UI supplies a selected menu row when a>=0. */
                if(index>=0 && index<k_menu_count(a))k_open_page(a,k_menu_page(a,index));
                break;
            }
            default:break;
        }
        return;
    }
    if(a->group_held>=0){
        if(e.type==K_ACT_FOCUS_NEXT||e.type==K_ACT_FOCUS_PREV ||
           e.type==K_ACT_UP||e.type==K_ACT_DOWN||e.type==K_ACT_LEFT||e.type==K_ACT_RIGHT) {
            open_menu(a,(KPageGroup)a->group_held,1);
            menu_step(a,(e.type==K_ACT_FOCUS_PREV||e.type==K_ACT_UP||e.type==K_ACT_LEFT)?-1:1);
        }
        return;
    }
    switch(e.type){
        case K_ACT_FOCUS_NEXT:if(a->page==K_PAGE_ROLL)select_step(a,a->cur[a->track]+1);else if(a->page==K_PAGE_DRUM)select_lane(a,a->cur_lane[a->track]+1);else if(k_page_rowed(a->page))mixer_row(a,1);else if(!slide(a,1))a->focused=wrap(a->focused+1,a->focus_count);break;
        case K_ACT_FOCUS_PREV:if(a->page==K_PAGE_ROLL)select_step(a,a->cur[a->track]-1);else if(a->page==K_PAGE_DRUM)select_lane(a,a->cur_lane[a->track]-1);else if(k_page_rowed(a->page))mixer_row(a,-1);else if(!slide(a,-1))a->focused=wrap(a->focused-1,a->focus_count);break;
        case K_ACT_UP:move_spatial(a,0,-1);break;
        case K_ACT_DOWN:move_spatial(a,0,1);break;
        case K_ACT_LEFT:if(!slide(a,-1))move_spatial(a,-1,0);break;
        case K_ACT_RIGHT:if(!slide(a,1))move_spatial(a,1,0);break;
        case K_ACT_ACCEPT:activate(a);break;
        case K_ACT_BACK:if(a->page!=K_PAGE_HOME)k_open_page(a,K_PAGE_HOME);break;   /* HOME: the tracks (on HOME it stays: SEQ has its own button) */
        case K_ACT_REC:a->recording=!a->recording;break;
        case K_ACT_PLAY:a->playing=!a->playing;if(a->playing){a->play_ms=e.time_ms;a->last_idx=-1;a->clk.pulses=a->clk.pend=0;a->clk.seen=a->clk.cont=0;}else{a->beat=-1;a->step=-1;}break;
        case K_ACT_TRACK_DELTA:a->track=wrap(a->track+e.a,K_TRACKS);seq_follow(a);break;
        case K_ACT_PARAM_DELTA:
            if(e.a>=0 && e.a<k_params_visible(a)) {   /* e.a is the knob's place in the window */
                int i,p=a->win+e.a;
                add_param(a,a->page,p,e.b);
                a->touched|=(uint64_t)1<<p;a->touch_ms[p]=e.time_ms;
                for(i=0;i<a->focus_count;i++)   /* focus follows the knob last turned */
                    if(a->focus[i].kind==K_NODE_PARAM && a->focus[i].index==p){a->focused=i;break;}
            }
            break;
        case K_ACT_SOUND_DELTA:k_save_preset_step(a,e.a);break;   /* PRESETS: the user presets, one a detent (kreisel_save.c) */
        case K_ACT_TYPE_DELTA:   /* ALGORITHM: the engine on its pages, the effect in hand on FX; nothing elsewhere */
            if(a->page==K_PAGE_SOUND||a->page==K_PAGE_EDIT||a->page==K_PAGE_ENV1||a->page==K_PAGE_ENV2||a->page==K_PAGE_ENV_DEST||a->page==K_PAGE_LFO)engine_step(a,e.a,e.time_ms);
            else if(a->page==K_PAGE_FX){int slot=0,*ty;k_fx_item(a,a->win,&slot,0);   /* the slot's type itself (stored at slot*4; under K_LAY_FX_ALGO item slot*4 is P1) */
                ty=&a->params[a->track][K_PAGE_FX][slot*4];{int was=*ty;*ty=clamp(*ty+(e.a>0)-(e.a<0),0,k_effect_count());if(*ty!=was)a->preset_dirty[a->track]=1;}a->touched|=(uint64_t)1<<(slot*4);a->touch_ms[slot*4]=e.time_ms;}
            break;
        case K_ACT_STEP_TOGGLE:
            if((a->page==K_PAGE_STEP||a->page==K_PAGE_ROLL||a->page==K_PAGE_DRUM) && e.a>=0 && e.a<K_STEPS){
                int i,t=a->track;
                if(a->page==K_PAGE_DRUM)a->lane_on[t][a->cur_lane[t]]^=(uint16_t)(1u<<e.a);   /* the lane in hand */
                else step_toggle(a,t,e.a);
                for(i=0;i<a->focus_count;i++)
                    if(a->focus[i].kind==K_NODE_STEP && a->focus[i].index==(a->page==K_PAGE_DRUM?a->cur_lane[t]*K_STEPS+e.a:e.a)){a->focused=i;break;}
            }
            break;
        case K_ACT_KEY:key_event(a,e.a,e.b,e.time_ms);break;
        case K_ACT_LANE_SELECT:if(k_is_drum(a,a->track) && e.a>=0 && e.a<K_LANES)select_lane(a,e.a);break;
        case K_ACT_VALUE_DELTA:value_delta(a,e.a,e.time_ms);break;
        case K_ACT_POINTER:{int n=k_hit_focus(a,e.a,e.b);
            if(n>=0){a->focused=n;activate(a);
                if(a->focus[n].kind==K_NODE_PARAM){int k=a->focus[n].index;a->touched|=(uint64_t)1<<k;a->touch_ms[k]=e.time_ms;}}   /* a touched card opens */
            break;}
        default:break;
    }
}
