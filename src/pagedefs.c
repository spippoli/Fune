/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The parameters of the pages that have no engine behind them: LFO, ARP, SCL and CLOCK, as Felucca 2.0 names them (its
 * params.c: the labels, the ranges, the value names; the author's own). Only the first page of each family, and none of the
 * finer pages (LFO 2, the matrix, ARP 2, the chord keys) for now. */
#include "kreisel.h"
#include <string.h>
#include "kreisel_plugin.h"
#include "kreisel_fx.h"

static const char *const N_LWAVE[] = {"SIN", "TRI", "SAW", "SQR", "S&H", 0};
static const char *const N_AMODE[] = {"OFF", "UP", "DN", "UPDN", "RND", "ORD", "REPEAT", "DNUP", "UP+8", "CONV", "DIVG", "PINKY",
                                      "THUMB", "WALK", "CHORD", 0};
static const char *const N_DIV[] = {"1/4", "1/8", "1/16", "1/32", "8T", "16T", "1/2", "1/1", "2BAR", "4BAR", 0};
static const char *const N_SCALE[] = {"CHR", "MAJ", "MIN", "DOR", "MIX", "PEN", "MPEN", "HARM", "PHRY", "LYD", "LOC", "MEL", "BLUES",
                                      "WHOLE", "DIMHW", "DIMWH", 0};
static const char *const N_QUANT[] = {"OFF", "SNAP", "WHITE", "SEQ", "SEQ+T", 0};
#if defined(KREISEL_RTPMIDI) && KREISEL_RTPMIDI   /* (the Switch: its clock comes over the network, RTP-MIDI, as source 1) */
static const char *const N_CLOCK[] = {"INT", "NET", "TRS", 0};
#else
static const char *const N_CLOCK[] = {"INT", "USB", "TRS", 0};
#endif

static const KParamDesc ROLL[4] = {   /* the step in hand, and its note, length and velocity */
    {"STEP", KF_STEPS, 0, 15, 0, 0, 0}, {"NOTE", KF_MNOTE, 24, 96, 60, 0, 0}, {"LEN", KF_INT, 1, 16, 1, 0, 0}, {"VEL", KF_INT, 1, 127, 100, 0, 0},
};
static const char *const N_LLANE[] = {"ALL", "1", "2", "3", "4", "5", "6", "7", "8", 0};
static const KParamDesc LFO[9] = {   /* the LFO, then (the second row) where it goes: Felucca's LFO DEST, 0 = none; a drum track's: which lane */
    {"RATE", KF_LFOHZ, 0, 127, 60, 0, 0}, {"WAVE", KF_ENUM, 0, 4, 0, N_LWAVE, 0}, {"PHS", KF_INT, 0, 127, 0, 0, 0}, {"FADE", KF_TIME, 0, 127, 0, 0, 0},
    {"PIT", KF_BIPCT, -64, 63, 0, 0, 0}, {"FLT", KF_BIPCT, -64, 63, 0, 0, 0}, {"SHP", KF_BIPCT, -64, 63, 0, 0, 0}, {"AMP", KF_BIPCT, -64, 63, 0, 0, 0},
    {"LANE", KF_ENUM, 0, 8, 0, N_LLANE, 0},
};
static const KParamDesc ARP[4] = {
    {"MODE", KF_ENUM, 0, 14, 0, N_AMODE, 0}, {"RATE", KF_ENUM, 0, 9, 2, N_DIV, 0}, {"OCT", KF_INT, 1, 4, 1, 0, 0}, {"GATE", KF_PCT, 1, 127, 64, 0, 0},
};
static const KParamDesc SCL[4] = {
    {"ROOT", KF_NOTE, 0, 11, 0, 0, 0}, {"SCL", KF_ENUM, 0, 15, 0, N_SCALE, 0}, {"QNT", KF_ENUM, 0, 4, 0, N_QUANT, 0}, {"TRN", KF_SEMI, -24, 24, 0, 0, 0},
};
static const KParamDesc CLOCK[4] = {   /* global: the tempo, the swing, where the clock comes from */
    {"BPM", KF_BPM, 40, 240, 120, 0, 0}, {"SWG", KF_PCT, 0, 100, 0, 0, 0}, {"CLK", KF_ENUM, 0, 2, 0, N_CLOCK, 0}, {"", KF_INT, 0, 0, 0, 0, 0},
};

const KParamDesc *k_page_desc(KPage page)
{
    switch (page) {
    case K_PAGE_ROLL: return ROLL;
    case K_PAGE_STEP: case K_PAGE_DRUM: case K_PAGE_SONG: return CLOCK;   /* SEQ's and SONG's cards are the tempo and the swing */
    case K_PAGE_LFO: return LFO;
    case K_PAGE_ARP: return ARP;
    case K_PAGE_SCL: return SCL;
    case K_PAGE_CLOCK: return CLOCK;
    default: return 0;
    }
}

/* ----------------------------------------------------------------- the plugin registry --- */
/* The built-in engines are plugins like any other (kreisel_plugin.h), first and in a fixed order; registered ones follow.
 * Every lookup is checked: an index from a song or a knob can never reach past the table. */
#define BUILTIN(i, k) {sizeof(KPlugin), K_PLUGIN_ABI, 1, k, &K_ENGINE[i], 0, 0, 0, 0, 0, 0}   /* (built in: its DSP and state are in the firmware, nothing to check) */
static const KPlugin BUILTIN_PLUGINS[K_ENGINE_COUNT] = {
    BUILTIN(0, K_PLUG_SYNTH), BUILTIN(1, K_PLUG_SYNTH), BUILTIN(2, K_PLUG_SYNTH), BUILTIN(3, K_PLUG_SYNTH),
    BUILTIN(4, K_PLUG_SYNTH), BUILTIN(5, K_PLUG_SYNTH),
#if K_WITH_ENSEMBLE
    BUILTIN(6, K_PLUG_SYNTH),
#endif
#if K_WITH_VECTOR
    BUILTIN(6 + K_WITH_ENSEMBLE, K_PLUG_SYNTH),
#endif
    BUILTIN(K_ENGINE_COUNT - 1, K_PLUG_DRUM)};   /* (tests: each kind as its descriptor says) */
_Static_assert(K_ENGINE_COUNT == 7 + K_WITH_ENSEMBLE + K_WITH_VECTOR, "BUILTIN_PLUGINS lists every built-in engine");
static KPlugin slot[K_PLUGIN_SLOTS];   /* copies: a registered record need not outlive the call (its descriptor and DSP must) */
static int nslot;
static KPlugin effect_slot[K_EFFECT_PLUGIN_SLOTS];
static int neffect;

int k_plugin_count(void) { return K_ENGINE_COUNT + nslot; }
const KPlugin *k_plugin_at(int i)
{
    if ((unsigned)i < K_ENGINE_COUNT) return &BUILTIN_PLUGINS[i];
    if (i >= K_ENGINE_COUNT && i < K_ENGINE_COUNT + nslot) return &slot[i - K_ENGINE_COUNT];
    return &BUILTIN_PLUGINS[0];
}
int k_effect_count(void) { return (int)K_FX_BUILTINS + neffect; }
const KPlugin *k_effect_at(int type)
{
    if (type <= 0 || type > k_effect_count()) return 0;
    if (type <= (int)K_FX_BUILTINS) return k_fx_builtin_at((unsigned)(type - 1));
    return &effect_slot[type - (int)K_FX_BUILTINS - 1];
}
int k_effect_find(uint32_t uid)
{
    for (int i = 1; uid && i <= k_effect_count(); i++)
        if (k_effect_at(i)->desc->uid == uid) return i;
    return 0;
}
void k_plugin_reset(void) { nslot = 0; neffect = 0; }
static KDeviceCaps caps;
static int caps_set;
const KDeviceCaps *k_plugin_caps(void) { return caps_set ? &caps : 0; }
void k_plugin_set_caps(const KDeviceCaps *c) { caps_set = c != 0; if (c) caps = *c; }
int k_plugin_fits(const KPlugin *p, const KDeviceCaps *c, uint32_t used)
{
    if (!p || !c) return 0;
    if (p->fs && c->fs && p->fs != c->fs) return K_PLUG_E_RATE;
    if (p->needs & ~c->has) return K_PLUG_E_NEED;
    if (p->ram && (p->ram > c->ram || used > c->ram - p->ram)) return K_PLUG_E_RAM;
    if (p->cost && (uint32_t)p->cost * (p->kind == K_PLUG_EFFECT ? 1u : (c->voices ? c->voices : 1u)) > c->cost) return K_PLUG_E_CPU;
    return 0;
}
static int uid_ok(uint32_t uid)   /* four printable characters, at least one lower case (Hügelton's own: upper case and digits) */
{
    int k, lower = 0;
    for (k = 0; k < 4; k++) {
        unsigned ch = (uid >> (24 - 8 * k)) & 255u;
        if (ch < 0x21u || ch > 0x7Eu) return 0;
        lower |= ch >= 'a' && ch <= 'z';
    }
    return lower;
}
int k_plugin_lane_note(int index, int lane)
{
    static const uint8_t GM[K_LANES] = {36, 38, 42, 46, 39, 45, 50, 37};   /* BD SD CH OH CP LT HT RS */
    const KPlugin *p = k_plugin_at(index);
    if (lane < 0 || lane >= K_LANES) return 36;
    return p->lane_notes && p->lane_notes[lane] && p->lane_notes[lane] < 128 ? p->lane_notes[lane] : GM[lane];
}
int k_plugin_register(const KPlugin *p)
{
    const KEngine *d;
    int i;
    KPlugin rec = {0};
    uint32_t used = 0;
    if (!p) return K_PLUG_E_NULL;
    if (p->size < K_PLUGIN_SIZE_1 || p->abi != K_PLUGIN_ABI) return K_PLUG_E_ABI;
    memcpy(&rec, p, p->size < sizeof rec ? p->size : sizeof rec);   /* what it knows; the rest 0 */
    p = &rec;
    if (!p->desc) return K_PLUG_E_NULL;
    d = p->desc;
    if (!uid_ok(d->uid)) return K_PLUG_E_UID;
    if (k_engine_find(d->uid) >= 0 || k_effect_find(d->uid)) return K_PLUG_E_TAKEN;
    if (p->kind == K_PLUG_SYNTH ? !p->dsp || (d->drum && !d->lanes[0]) : p->kind == K_PLUG_DRUM ? !d->drum || !d->lanes[0] : p->kind == K_PLUG_EFFECT ? !p->dsp || d->drum : 1) return K_PLUG_E_KIND;
    if (!d->name || !d->name[0]) return K_PLUG_E_DESC;
    if (d->nparams < 1 || d->nparams > K_ENGINE_PARAMS ||
        (p->kind == K_PLUG_EFFECT && d->nparams > 2 + K_FX_EXTRA_PER_SLOT)) return K_PLUG_E_DESC;
    for (i = 0; i < d->nparams; i++) {
        const KParamDesc *e = &d->edit[i];
        if (!e->label || e->min > e->max || e->def < e->min || e->def > e->max) return K_PLUG_E_DESC;
    }
    for (i = 0; i < 4; i++) if (d->macro[i] >= d->nparams) return K_PLUG_E_DESC;
    if (d->page2 > d->nparams) return K_PLUG_E_DESC;   /* (EDIT starts within its parameters) */
    if (p->kind == K_PLUG_EFFECT ? neffect >= K_EFFECT_PLUGIN_SLOTS : nslot >= K_PLUGIN_SLOTS) return K_PLUG_E_FULL;
    for (i = 0; i < nslot; i++) used += slot[i].ram;
    for (i = 0; i < neffect; i++) used += effect_slot[i].ram;
    if (caps_set && (i = k_plugin_fits(p, &caps, used)) != 0) return i;
    if (p->kind == K_PLUG_EFFECT) {
        effect_slot[neffect] = *p;
        effect_slot[neffect].size = sizeof(KPlugin);
        return (int)K_FX_BUILTINS + ++neffect;
    }
    slot[nslot] = *p;
    slot[nslot].size = sizeof(KPlugin);
    return K_ENGINE_COUNT + nslot++;
}

/* the engines by the registry: a track's sound is an index into it */
int k_engine_count(void) { return k_plugin_count(); }
const KEngine *k_engine_at(int index) { return k_plugin_at(index)->desc; }
uint32_t k_engine_uid(int index) { return index >= 0 && index < k_plugin_count() ? k_plugin_at(index)->desc->uid : 0; }
int k_engine_find(uint32_t uid)
{
    int i, n = k_plugin_count();
    for (i = 0; uid && i < n; i++)
        if (k_plugin_at(i)->desc->uid == uid) return i;
    return -1;
}
int k_param_clamp(const KParamDesc *d, int v)
{
    int hi = d->max;
    if (d->fmt == KF_ENUM && d->names) {   /* an enum stays inside its names, whatever the descriptor says */
        int n = 0;
        while (d->names[n]) n++;
        if (n && hi > n - 1) hi = n - 1;
    }
    return v < d->min ? d->min : v > hi ? hi : v;
}
