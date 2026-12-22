/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The audio host. A sample-clock sequencer, and the host the engines need (kreisel_engine_types.h, kreisel_voice_dsp.c): the
 * types and the parameter numbers (kreisel_engine_types.h lists them), a voice allocator, the amplitude envelope, the block loop
 * and a small mixer, with Kreisel's own drum voices beside them. Everything in the sample loops is integer.
 *
 * The voice handling (voice_alloc, voice_start, env_tick, the per-voice modulation in track_block) and the engine switch's
 * short fade are ported from felucca-2.0-snap/firmware/src/voice.c, the author's own code (relicensed MPL-2.0 for Kreisel): reduced to what Kreisel has (no unison / glide / matrix / sends).
 * The track LFO (lfo_wave, lfo_tick: wave shapes, S&H on each cycle, the FADE, a restart at PHS on a fresh phrase, and its four
 * routings to pitch / cutoff / shape / amplitude) is ported from felucca-2.0-snap/firmware/src/voice.c (lfo_wave, lfo_rand,
 * track_lfo_tick, track_render: the LFO DEST terms), the author's own (relicensed MPL-2.0). ENV 2 is
 * Kreisel's own (Felucca 2.0 has one envelope): it reuses Felucca's exponential decay table (ENV_EXP) and the destination terms. */
#include "kreisel_audio.h"
#include "kreisel_plugin.h"
#include "kreisel_arp.h"
#include "kreisel_fx.h"
#include <math.h>
#include "kreisel_math.h"
#include "kreisel_level.h"      /* the faders' dB scale */
#include <stdlib.h>
#include <string.h>

#define K_PI_2 1.57079632679f
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"

/* ------------------------------------------------------------ the engines' host --- */
#include "kreisel_dsp.h"         /* NVOICE NPART, the parameter slots P_* (shared with the plugins: sdk/kreisel_sdk.h) */
_Static_assert(NVOICE == K_AUDIO_VOICES && NPART == K_TRACKS, "kreisel_dsp.h's voices and parts");
/* the engines' SINE is Pendel's PD_SINE: the same 1025 points (tests/audio_quality_test.c checks), one copy in the image instead of
 * three (fe_tables.h's, pd_effects.c's and pd_osc.c's) */
#define SINE FE_SINE_UNUSED
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-const-variable"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "fe_tables.h"          /* FS, CTL, SINE, PITCH_OCT, SVF_G, TANH_Q15, ENV_LIN, ENV_EXP (tools/gen_audio_tables.py) */
#pragma GCC diagnostic pop
#undef SINE
extern const int16_t PD_SINE[1025];
#define SINE PD_SINE
#include "kreisel_engine_types.h"
#include <stddef.h>
_Static_assert(offsetof(voice_t, legato) == 6 && offsetof(voice_t, env) == 8, "voice_t: legato sits in what was padding (no layout moved)");
#include "kreisel_engine_names.h"   /* the engines' names as shown (eng_*.c .name) */

_Static_assert(P_COUNT == K_AUDIO_NP, "K_AUDIO_NP");
_Static_assert(CTL == K_AUDIO_BLOCK && FS == K_AUDIO_FS, "tables");

typedef struct { int32_t lvl; uint16_t cnt; uint8_t stage; } e2_t;   /* ENV 2 of a voice: 0 delay, 1 hold, 2 fall, 3 done; lvl Q24 */

typedef struct track {
    K_TRACK_PREFIX;              /* (first: what an outside engine sees, kreisel_dsp.h) */
    voice_t v[NVOICE];
    e2_t e2[NVOICE];
    uint32_t lfo_ph, lfo_rnd;    /* the track LFO: phase, and the S&H value of the cycle (xorshift) */
    int32_t lfo_val, lfo_fade;   /* its value (Q15, bipolar) and the FADE's gain (Q15) */
    int16_t pe_old[K_ENGINE_PARAMS];   /* the engine's own values, for the fade of a switch */
    uint8_t lane[NVOICE];        /* an outside drum: the lane each voice plays (its values: KAudio.lane_p, lane_vals) */
    uint8_t engine, xf_on, xf, rr;
    uint8_t post_live;           /* the engine's post stage still sounds (its last return; 1 as the track takes an engine with one) */
    uint8_t tail_eng, tail_left; /* a post stage ringing out after the track left its engine: that engine, blocks left (engine_tail) */
    int16_t tail_p[K_ENGINE_PARAMS];   /* (its values as the track left it: its post reads them) */
    int32_t glide_last;          /* Kreisel's ANALOG: the pitch its last voice reached (1/16 st << 8), where a glide starts; 0 none */
    int32_t lfo_amp;             /* the LFO as AMP takes it: a saw's, square's or S&H's step eased over a few blocks (Q15) */
    uint32_t lfo2_ph, lfo2_rnd;
    int32_t lfo2_val, lfo2_fade;
    uint8_t held_n;              /* keys down on a mono or legato voice */
} track_t;
static track_t trk[NPART];

#include "kreisel_voice_dsp.c"
#include "kreisel_mul.h"         /* the 64-bit products, out of line on the FM-1 (its CPU erratum) */
#include "eng_kanalog.c"        /* Kreisel's own ANALOG */
#include "eng_klofi.c"          /* Kreisel's own LOFI (NOISE folded in) */
#include "eng_kphase.c"         /* Kreisel's own PHASE */
#include "eng_ktrio.c"          /* Kreisel's own TRIO */
#include "eng_korgan.c"         /* Kreisel's own ORGAN */
#include "eng_kfm2.c"           /* Kreisel's own 2-operator FM */
#include "eng_kfm6.c"           /* six-operator FM */
#include "k_formant.h"
#include "eng_kformant.c"       /* Kreisel's own Formant: a sung vowel (every device, the FM-1 too: 2026-11-21) */
#if K_WITH_SAMPLES
#include "sample/k_smp.h"       /* (its values' places, k_smp_span) */
#include "sample/k_slice.h"     /* (its slices) */
#include "k_interp.h"           /* (reading between points) */
#include "eng_ksampler.c"       /* Kreisel's own Sampler (Linux and macOS only) */
#include "eng_kgranular.c"      /* Kreisel's own Granular, on the Sampler's files (Linux and macOS only) */
#include "eng_ksf2.c"           /* Kreisel's own SoundFont player (Linux and macOS only) */
#endif

/* A track's engine is a plugin (kreisel_plugin.h, kreisel_engine_api.h): what kind it is says how it plays, its DSP how it sounds.
 * The built-in engines are records like any outside plugin's, with their DSP in them (here, where the engines are built); the
 * registry (pagedefs.c) puts them first, in K_ENGINE's order (tests/plugin_test.c checks each record's DSP is its engine's). */
#define K_BUILTIN_SYNTH(i, dsp, ver) {sizeof(KPlugin), K_PLUGIN_ABI, ver, K_PLUG_SYNTH, &K_ENGINE[i], dsp, FS, 0, 0, 0, 0, 0}
/* (version 2, 2026-11-26: Retro's and Trio's RES and KTR, Phase's DCW, Lofi's SRATE took new curves; a song's version-1 values are
 * moved on load to sound as they did: kreisel_song.c trak_v1) */
const KPlugin K_BUILTIN_PLUGINS[K_ENGINE_COUNT] = {
    K_BUILTIN_SYNTH(0, &ENG_KANALOG, 2), K_BUILTIN_SYNTH(1, &ENG_KPHASE, 2), K_BUILTIN_SYNTH(2, &ENG_KTRIO, 2), K_BUILTIN_SYNTH(3, &ENG_KLOFI, 2),
    K_BUILTIN_SYNTH(4, &ENG_KORGAN, 1),
    K_BUILTIN_SYNTH(K_ENGINE_COUNT - 4, &ENG_KFM2, 1), K_BUILTIN_SYNTH(K_ENGINE_COUNT - 3, &ENG_KFORMANT, 1),
    K_BUILTIN_SYNTH(K_ENGINE_COUNT - 2, &ENG_KFM6, 1),
    {sizeof(KPlugin), K_PLUGIN_ABI, 1, K_PLUG_DRUM, &K_ENGINE[K_ENGINE_COUNT - 1], 0, FS, 0, 0, 0, 0, 0}};   /* DRUM: its pieces are the host's (drum_kreisel.c) */
_Static_assert(K_ENGINE_COUNT == 9, "K_BUILTIN_PLUGINS lists every built-in engine");
#if K_WITH_SAMPLES
/* the Sampler's record: not among the built-in engines (their table is the FM-1's too), registered by the platform as the host's
 * own (k_plugin_register_host): its id is Hügelton's */
static const char *const KSMP_N_LOOP[] = {"OFF", "FWD", "PING", 0};
static const char *const KSMP_N_DIR[] = {"FWD", "REV", 0};
static const char *const KSMP_N_TYPE[] = {"LP", "BP", "HP", 0};
static const char *const KSMP_N_MODE[] = {"KEYS", "SLICE", "AUTO", 0};
static const KEngine KSMP_DESC = {"Sampler", K_SAMPLER_UID, {"PLAY", "PITCH", ""}, {
        {"STRT", KF_PCT, 0, 127, 0, 0, 0},
        {"END", KF_PCT, 0, 127, 127, 0, 0},
        {"LOOP", KF_ENUM, 0, 2, 0, KSMP_N_LOOP, 0},
        {"LPST", KF_PCT, 0, 127, 0, 0, 0},
        {"SFIN", KF_INT, -64, 63, 0, 0, 0},
        {"EFIN", KF_INT, -64, 63, 0, 0, 0},
        {"MODE", KF_ENUM, 0, 2, 0, KSMP_N_MODE, 0},
        {"SLCS", KF_INT, 2, 64, 16, 0, 0},
        {"ROOT", KF_MNOTE, 0, 127, 60, 0, 0},
        {"TUNE", KF_INT, -99, 99, 0, 0, "ct"},
        {"DIR", KF_ENUM, 0, 1, 0, KSMP_N_DIR, 0},
        {"KEY", KF_ONOFF, 0, 1, 1, 0, 0},
        {"CUT", KF_CUTOFF, 0, 127, 127, 0, 0},
        {"RES", KF_PCT, 0, 127, 0, 0, 0},
        {"TYPE", KF_ENUM, 0, 2, 0, KSMP_N_TYPE, 0},
        {"ENV", KF_LINK_FENV, 0, 100, 50, 0, 0},
        {"LEVEL", KF_PCT, 0, 127, 110, 0, 0},
        {"VEL", KF_PCT, 0, 127, 64, 0, 0},
    }, 0, {0}, {KSMP_STRT, KSMP_END, KSMP_CUT, KSMP_RES}, KSMP_NPARAMS, 8, K_NOMOD_SHAPE, 0, 0};   /* (no face yet: K13, the notes) */
_Static_assert(KSMP_NPARAMS == 18 && KSMP_NPARAMS <= K_ENGINE_PARAMS, "the Sampler's values (k_smp.h)");
static const KEngine KGRN_DESC = {"Granular", K_GRANULAR_UID, {"GRAIN", "MOVE", ""}, {
        {"POS", KF_PCT, 0, 127, 0, 0, 0},
        {"SIZE", KF_INT, 5, 500, 80, 0, "ms"},
        {"DENS", KF_PCT, 0, 127, 50, 0, 0},
        {"SPRY", KF_PCT, 0, 127, 10, 0, 0},
        {"SPD", KF_INT, -100, 100, 0, 0, "%"},
        {"JIT", KF_INT, 0, 100, 0, 0, "ct"},
        {"ROOT", KF_MNOTE, 0, 127, 60, 0, 0},
        {"TUNE", KF_INT, -99, 99, 0, 0, "ct"},
        {"STRT", KF_PCT, 0, 127, 0, 0, 0},
        {"END", KF_PCT, 0, 127, 127, 0, 0},
        {"KEY", KF_ONOFF, 0, 1, 1, 0, 0},
        {"REV", KF_PCT, 0, 127, 0, 0, 0},
        {"CUT", KF_CUTOFF, 0, 127, 127, 0, 0},
        {"RES", KF_PCT, 0, 127, 0, 0, 0},
        {"TYPE", KF_ENUM, 0, 2, 0, KSMP_N_TYPE, 0},
        {"ENV", KF_LINK_FENV, 0, 100, 50, 0, 0},
        {"LEVEL", KF_PCT, 0, 127, 110, 0, 0},
        {"VEL", KF_PCT, 0, 127, 64, 0, 0},
    }, 0, {0}, {KGRN_POS, KGRN_SIZE, KGRN_DENS, KGRN_SPRY}, KGRN_NPARAMS, 8, K_NOMOD_SHAPE, 0, 0};
_Static_assert(KGRN_NPARAMS == 18 && KGRN_NPARAMS <= K_ENGINE_PARAMS, "the Granular's values (k_smp.h)");
static const KEngine KSF2_DESC = {"SoundFont", K_SF2_UID, {"PLAY", "TONE", ""}, {
        {"PRST", KF_INT, 0, 1023, 0, 0, 0},
        {"TUNE", KF_INT, -99, 99, 0, 0, "ct"},
        {"CUT", KF_CUTOFF, 0, 127, 127, 0, 0},
        {"RES", KF_PCT, 0, 127, 0, 0, 0},
        {"TYPE", KF_ENUM, 0, 2, 0, KSMP_N_TYPE, 0},
        {"ENV", KF_LINK_FENV, 0, 100, 50, 0, 0},
        {"LEVEL", KF_PCT, 0, 127, 110, 0, 0},
        {"VEL", KF_PCT, 0, 127, 64, 0, 0},
    }, 0, {0}, {KSF2_PRST, KSF2_TUNE, KSF2_CUT, KSF2_RES}, KSF2_NPARAMS, 8, K_NOMOD_SHAPE, 0, 0};
const KPlugin K_SF2_PLUGIN = {sizeof(KPlugin), K_PLUGIN_ABI, 1, K_PLUG_SYNTH, &KSF2_DESC, &ENG_KSF2, FS, 0, 0, 0, 0, 0};
const KPlugin K_GRANULAR_PLUGIN = {sizeof(KPlugin), K_PLUGIN_ABI, 1, K_PLUG_SYNTH, &KGRN_DESC, &ENG_KGRANULAR, FS, 0, 0, 0, 0, 0};
const KPlugin K_SAMPLER_PLUGIN = {sizeof(KPlugin), K_PLUGIN_ABI, 1, K_PLUG_SYNTH, &KSMP_DESC, &ENG_KSAMPLER, FS, 0, 0, 0, 0, 0};
static uint32_t ksmp_gen = ~0u;
static void ksmp_sync(void)   /* (k_audio_sync, the lock held) the tracks' samples to the parts, then the old ones may go */
{
    int t;
    if (k_smp_gen() == ksmp_gen) return;
    ksmp_gen = k_smp_gen();
    for (t = 0; t < NPART; t++) {
        const KSample *s = t < K_SMP_TRACKS ? k_smp_sample(t) : 0;
        ksmp_b[t] = s ? (ksmp_bind_t){s->frames, s->nframes, s->rate, s->channels, s->onset, s->onset_str, s->nonset, 0} : (ksmp_bind_t){0, 0, 0, 0, 0, 0, 0, 0};
        if (t < K_SMP_TRACKS) ksmp_b[t].sf = k_smp_sf2(t);   /* (a .sf2: the SoundFont's) */
    }
    k_smp_collect();
}
int k_audio_sampler_heads(int t, uint32_t *at, int max)
{
    int k, n = 0;
    if (t < 0 || t >= NPART || !ksmp_b[t].f) return 0;
    for (k = 0; k < NVOICE && n < max; k++) {
        const voice_t *v = &trk[t].v[k];
        if (v->active && !v->s[4] && v->s[0] >= 0 && (uint32_t)v->s[0] < ksmp_b[t].n) at[n++] = (uint32_t)v->s[0];
    }
    return n;
}
#endif
/* The fallback: a track whose engine is not here (a plugin missing, or a synth with no DSP on this device) plays a plain sine, so
 * its notes are still heard (as a DAW plays a missing instrument's part with a default one); its own values are kept untouched. */
static void ksine_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    uint32_t ph = v->ph[0], i;
    (void)t;
    for(i = 0; i < n; i++) { out[i] += voice_amp(mulq15(sine_i(ph), 14000), m, i); ph += m->inc; }
    v->ph[0] = ph;
}
static const engine_t ENG_KSINE = {.name = "SINE", .render = ksine_render};
#define K_SOUND_FALLBACK 255   /* (a track's sound in the audio: the sine, not an index of the registry) */
static int is_drum(int sound) { return sound != K_SOUND_FALLBACK && k_plugin_at(sound)->kind == K_PLUG_DRUM; }   /* plays lanes, not notes */
static int is_synth_drum(int sound) { return sound != K_SOUND_FALLBACK && k_plugin_at(sound)->kind == K_PLUG_SYNTH && k_plugin_at(sound)->desc->drum; }   /* a synth that says it is a drum: its lanes are notes */
static const engine_t *dsp_of(int sound)   /* a synth's DSP; the sine when there is none here */
{
    const KPlugin *p;
    if(sound == K_SOUND_FALLBACK) return &ENG_KSINE;
    p = k_plugin_at(sound);
    if(p->kind != K_PLUG_SYNTH) return 0;
    return p->dsp ? (const engine_t *)p->dsp : &ENG_KSINE;
}

static int bound(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }

/* (interface 1.5) the parts' memory: K_PART_MEM bytes a part for the engine the track has (engine_t.mem; KHostApi.part_mem). One
 * region a part, as a part plays one engine at a time; zeroed when an engine that asks for memory takes the track */
static uint64_t part_mem[NPART][K_PART_MEM / 8];
static const track_t *tail_now;   /* (engine_tail's track while the old engine's post runs: its memory is the old engine's) */
void *k_audio_part_mem(const void *part)
{
    const track_t *t = (const track_t *)part;
    const engine_t *e;
    if(t < trk || t >= trk + NPART) return 0;
    e = dsp_of(t == tail_now ? t->tail_eng : t->engine);
    return e && e->mem && e->mem <= K_PART_MEM ? part_mem[t - trk] : 0;   /* (more than a part has: none) */
}
#define K_POST_TAIL 16u   /* blocks a post stage rings out after the track left its engine (512 samples), faded to nothing */

/* the track takes engine `want` (the switch's end, or at once with no voice): the part's memory zeroed for an engine that asks for
 * some; the old engine's post stage, if it still sounds, rings out from its memory unless the new engine needs that memory */
static void engine_take(track_t *t, int ti, int want)
{
    const engine_t *old = dsp_of(t->engine), *e = dsp_of(want);
    if(t->engine == want) return;
    if(e && e->mem && e->mem <= K_PART_MEM) { memset(part_mem[ti], 0, sizeof part_mem[ti]); t->tail_left = 0; }
    else if(old && old->post && t->post_live) {
        t->tail_eng = t->engine; t->tail_left = K_POST_TAIL;
        memcpy(t->tail_p, t->pe_old, sizeof t->tail_p);
    }
    t->engine = (uint8_t)want;
    t->post_live = e && e->post;
}
/* the old engine's post stage on silence, with its own values, faded linearly to nothing over K_POST_TAIL blocks, added to out */
static void engine_tail(track_t *t, int32_t *out)
{
    const engine_t *e = dsp_of(t->tail_eng);
    int32_t tail[CTL];
    int16_t keep[K_ENGINE_PARAMS];
    uint32_t i, live;
    if(!e || !e->post || t->tail_eng == t->engine) { t->tail_left = 0; return; }
    for(i = 0; i < CTL; i++) tail[i] = 0;
    for(i = 0; i < K_ENGINE_PARAMS; i++) { keep[i] = t->p[P_E0 + i]; t->p[P_E0 + i] = t->tail_p[i]; }
    tail_now = t;
    live = e->post(t, tail, CTL);
    tail_now = 0;
    for(i = 0; i < K_ENGINE_PARAMS; i++) t->p[P_E0 + i] = keep[i];
    for(i = 0; i < CTL; i++) {
        const int32_t g = (int32_t)(t->tail_left * CTL - i) * (int32_t)(32768u / (K_POST_TAIL * CTL));   /* 32768 .. 0 */
        out[i] += mulsh_32(tail[i], (uint32_t)(g > 32767 ? 32767 : g), 15);
    }
    t->tail_left = live ? (uint8_t)(t->tail_left - 1u) : 0;
}

/* one KAudio plays at a time (the engines' state is file-level): another one starts from silence */
static KAudio *g_owner;
static uint32_t vage;                                   /* voice ages */

static void bind(KAudio *a)
{
    if (g_owner == a) return;
    memset(trk, 0, sizeof trk);
    memset(ko_t, 0, sizeof ko_t);                       /* ORGAN's own state */
    memset(ko_v, 0, sizeof ko_v);
    memset(part_mem, 0, sizeof part_mem);           /* the parts' memory (interface 1.5) */
    memset(a->drum, 0, sizeof a->drum);
    memset(a->voices, 0, sizeof a->voices);
    for(int t = 0; t < NPART; t++) trk[t].lfo_rnd = 0x9E3779B9u * (uint32_t)(t + 1);
    a->bpos = K_AUDIO_BLOCK;
    vage = 0;
    k_fx_bind(a);
    g_owner = a;
}

void k_audio_init(KAudio *a, uint32_t rate)
{
    int t;
    memset(a, 0, sizeof(*a));
    a->rate = rate ? rate : 48000u;
    a->bpm = 120;
    a->current_step = -1;
    a->bpos = K_AUDIO_BLOCK;
    a->rng = 0x9E3779B9u;
    a->dith = 0x2545F491u;
    for(t = 0; t < K_TRACKS; ++t) {
        a->tp[t][P_SUS] = 64;
        a->tp[t][P_REL] = 60;
        a->ov_at[t] = a->loop_pat[t] = a->early_at[t] = 0xFF;
        a->gcur_l[t] = a->gcur_r[t] = -1;
    }
    for(t = 0; t <= 100; ++t) {   /* the locked level's and pan's gains (the step data): made once, as k_audio_sync makes the track's */
        a->lv_q12[t] = (uint16_t)(t ? powf(10.f, k_level_db(t) / 20.f) * 4096.f : 0.f);
        a->pan_c[t] = (uint16_t)(cosf((K_PI_2) * (float)t / 100.f) * 4096.f);
        a->pan_s[t] = (uint16_t)(sinf((K_PI_2) * (float)t / 100.f) * 4096.f);
    }
    a->mcur = -1;
    k_live_sound_init(&a->lv);
    if(a->rate != FS && (a->rate > FS ? a->rate - FS : FS - a->rate) * 500u > FS) {
        /* the tables are for 44100: the pitch is moved by the ratio (1/16 semitone, and the rest as the engines' "fine") */
        float s16 = 192.f * k_log2f((float)FS / (float)a->rate), fl = k_floorf(s16);
        a->tune16 = (int32_t)fl;
        a->tune_fine = (int32_t)((s16 - fl) * 14.81f + .5f);     /* 2^(1/192) - 1 = 14.81 / 4096 */
    }
    if(g_owner == a) g_owner = 0;
    k_fx_forget();
}

/* ------------------------------------------------------------ the sequencer --- */
/* ENV 1 (0..100) as the tables' 0..127: the attack on a squared curve (the default 50 is ~10 ms), the others linear */
static int16_t env_quad(int v) { v = bound(v, 0, 100); return (int16_t)((v * v * 127 + 5000) / 10000); }
static int16_t env_lin(int v) { return (int16_t)((bound(v, 0, 100) * 127 + 50) / 100); }
static int16_t bipolar(int v) { return (int16_t)bound((bound(v, 0, 100) - 50) * 64 / 50, -64, 63); }   /* 50 = none */

/* every voice of a track lets go (a stop, a change of sound): they ring out through their releases */
static void release_track(KAudio *a, int t)
{
    uint32_t k;
    bind(a);
    for(k = 0; k < NVOICE; k++) {
        voice_t *v = &trk[t].v[k];
        if(v->active && v->gate) { v->gate = 0; v->stage = 3; }
    }
}

static void arp_mode_switch(KAudio *a, int t, int old_mode, int new_mode);
static void arp_hold_drop(KAudio *a, int t);
static void arp_release(KAudio *a, int t);
/* Caller holds the audio-device lock. Nothing in the callback reads mutable KApp. */
/* The scope (a plugin's K_W_SCOPE): the track in hand as the host hears it, after its engine and inserts, before its fader;
 * every 4th sample, 8 bits. The render writes, the UI reads (a torn read is a glitch on the screen, nothing more). */
#define SCOPE_N 128
static int8_t scope_buf[SCOPE_N];
static volatile uint8_t scope_w;
static uint8_t scope_t, scope_d;
/* HOME's scopes: a ring a track, every 8th sample (64 points are about 12 ms, a few cycles of a bass) */
static int8_t home_buf[K_TRACKS][SCOPE_N];
static volatile uint8_t home_w[K_TRACKS];
static uint8_t home_d[K_TRACKS];
static void home_take(int t, const int32_t *b, uint32_t n)
{
    uint32_t i;
    uint8_t w = home_w[t], d = home_d[t];
    for(i = 0; i < n; i++) {
        if(++d < 8) continue;
        d = 0;
        {
            const int32_t x = b[i] >> 7;   /* (more headroom than the plugin's: HOME scales the picture up itself) */
            home_buf[t][w] = (int8_t)(x > 127 ? 127 : x < -127 ? -127 : x);
        }
        w = (uint8_t)((w + 1) & (SCOPE_N - 1));
    }
    home_d[t] = d;
    home_w[t] = w;
}
static void scope_take(const int32_t *b, uint32_t n)
{
    uint32_t i;
    uint8_t w = scope_w, d = scope_d;
    for(i = 0; i < n; i++) {
        if(++d < 4) continue;
        d = 0;
        {
            const int32_t x = b[i] >> 5;   /* (a loud track flattens at the top: the picture, not the sound) */
            scope_buf[w] = (int8_t)(x > 127 ? 127 : x < -127 ? -127 : x);
        }
        w = (uint8_t)((w + 1) & (SCOPE_N - 1));
    }
    scope_d = d;
    scope_w = w;
}
static int ring_read(const int8_t *buf, int w, int8_t *dst, int n)
{
    int k, start = 0, got;
    if(!dst || n <= 0) return 0;
    if(n > SCOPE_N / 2) n = SCOPE_N / 2;
    /* the oldest points it may start at: a rising zero crossing among them holds the picture still */
    for(k = 1; k < SCOPE_N - n; k++) {
        const int at = (w + k) & (SCOPE_N - 1);
        if(buf[(at - 1) & (SCOPE_N - 1)] < 0 && buf[at] >= 0) { start = k; break; }
    }
    if(!start) start = SCOPE_N - n;
    for(got = 0; got < n; got++) dst[got] = buf[(w + start + got) & (SCOPE_N - 1)];
    return got;
}
int k_audio_scope(int8_t *dst, int n) { return ring_read(scope_buf, scope_w, dst, n); }
int k_audio_scope_track(int t, int8_t *dst, int n) { return t >= 0 && t < K_TRACKS ? ring_read(home_buf[t], home_w[t], dst, n) : 0; }

/* the chain's entry in hand sounds: its scene's patterns (an unused scene: every track rests), its bars counted */
static void chain_cells(KAudio *a)
{
    const KChainEntry *e = &a->chain[a->chain_pos];
    int t;
    for(t = 0; t < K_TRACKS; ++t) { const int c = e->scene < K_SCENES ? a->scenes[e->scene][t] : 4; a->play_pat[t] = (uint8_t)(c > 3 ? 4 : c); }
    a->chain_left = e->bars;
}
void k_audio_sync(KAudio *a, const KApp *p)
{
    int t, s, i, lane, held;
    int want = p->playing != 0;
    bind(a);
#if K_WITH_SAMPLES
    ksmp_sync();
#endif
    for(t = 0; t < K_TRACKS; t++) a->bend[t] = p->bend[t];
    {   /* Live FX: what plays (the app's; never saved), the tracks acted on, the drums, the bass (the lowest notes: Kick keeps it) */
        KLiveSound *l = &a->lv;
        int lo = 128;
        l->on = p->live.on; l->rate = p->live.rate; l->spec_req = p->live.page;
        memcpy(l->depth, p->live.depth, sizeof l->depth); memcpy(l->color, p->live.color, sizeof l->color); memcpy(l->mix, p->live.mix, sizeof l->mix);
        l->tmask = k_live_tracks(p); l->drums = 0; l->bass = -1;
        for(t = 0; t < K_TRACKS; t++) {
            int k;
            if(k_is_drum(p, t)) { l->drums |= (uint16_t)(1u << t); continue; }
            for(k = 0; k < K_ROLL_NOTES; k++) if(p->roll[t][k].len && (p->roll[t][k].at >> 4) == (p->pattern[t] & 3) && p->roll[t][k].note < lo) { lo = p->roll[t][k].note; l->bass = (int8_t)t; }
        }
    }
    scope_t = (uint8_t)(p->track >= 0 && p->track < K_TRACKS ? p->track : 0); /* effect instances and synth voices share the same single-audio-owner rule */
    for(i = 0; i < 2; i++) {   /* the buses' TONE and RTN (BUS 1 / BUS 2's third and fourth: one pair for the song) */
        const KVal *bp = p->params[0][i ? K_PAGE_BUS2 : K_PAGE_BUS1];
        a->bus_tone_q15[i] = 1500 + bound(bp[2], 0, 100) * 312;   /* 0: dark (~350 Hz) .. 100: open */
        if (!(a->bus_set >> i & 1u) || bound(bp[3], 0, 100) != a->bus_ret_v[i]) {   /* RTN: a fader on the dB scale (only when it moves: powf) */
            const int v = bound(bp[3], 0, 100);
            a->bus_ret_q12[i] = v ? (int32_t)(powf(10.f, k_level_db(v) / 20.f) * 4096.f) : 0;
            a->bus_ret_v[i] = (uint8_t)v;
            a->bus_set |= (uint8_t)(1u << i);
        }
    }
    held = a->scene_gen != p->scene_seen;   /* a scene begun at a bar the app has not followed yet */
    if(held || a->chain_on || p->scene_next < 0 || p->scene_next >= K_SCENES) a->scene_wait = 0;   /* (taken, not again) */
    else { memcpy(a->scene_cells, p->scene[p->scene_next], sizeof a->scene_cells); a->scene_wait = (uint8_t)(p->scene_next + 1); }
    for(t = 0; t < K_TRACKS; ++t) {
        int old_sound = a->sound[t];
        int sound = k_track_missing(p, t) ? K_SOUND_FALLBACK : bound(p->sound[t], 0, k_engine_count() - 1);   /* a missing plugin: the sine */
        int16_t *tp = a->tp[t];
        int f;
        if(old_sound != sound) {
            release_track(a, t);
            memset(a->arp_live[t], 0, sizeof a->arp_live[t]);
            memset(a->arp_seq[t], 0, sizeof a->arp_seq[t]);
        }
        a->sound[t] = sound;
        { int q; for(q = 0; q < 4; ++q) { a->steps[t][q] = p->steps[t][q]; a->chance[t][q] = p->chance[t][q]; } }
        memcpy(a->lane_lv[t], p->lane_lv[t], sizeof a->lane_lv[t]);
        a->aud[t] = (uint8_t)k_track_audible(p, t);
        if(a->pat_done[t] && p->pattern[t] == a->pat_done[t] - 1 && !(p->rest >> t & 1)) a->pat_done[t] = 0;   /* (the app has the bar's pattern: k_audio_song_follow) */
        a->pat_next[t] = (a->chain_on || held || p->pat_next[t] == a->pat_done[t]) ? 0 : p->pat_next[t];   /* (the one just taken, not yet cleared on the screen: not again) */
        if(!a->chain_on && !held && !a->pat_done[t])   /* (the chain: its entry's scene, set at the bar; a scene or pattern taken at the bar and not yet
                                                 * the app's: as it was taken) */
            a->play_pat[t] = (uint8_t)((p->rest >> t & 1) ? 4 : bound(p->pattern[t], 0, 3));
        f = k_track_audible(p, t) ? bound(p->params[t][K_PAGE_MIXER][0], 0, 100) : 0;   /* muted, or not soloed: silent */
        if (f != a->fader[t] || bound(p->params[t][K_PAGE_MIXER][1], 0, 100) != a->pan[t] || !(a->gains_set >> t & 1u)) {   /* (only when they move: soft
                                         * float powf / cosf / sinf on the FM-1, with its audio interrupt held off meanwhile) */
            const int pan = bound(p->params[t][K_PAGE_MIXER][1], 0, 100);
            const float db = k_level_db(f);   /* the fader in dB, as the mixer draws it (kreisel_level.h) */
            const float g = f ? powf(10.f, db / 20.f) * 4096.f : 0.f;
            a->gain_l[t] = (uint16_t)(cosf((K_PI_2) * (float)pan / 100.f) * g);
            a->gain_r[t] = (uint16_t)(sinf((K_PI_2) * (float)pan / 100.f) * g);
            a->gain_m[t] = (uint16_t)g;   /* (the sends: after the fader, not panned) */
            a->fader[t] = f;
            a->pan[t] = pan;
            a->gains_set |= 1u << t;
        }
        a->send_q12[t][0] = (uint16_t)(bound(p->params[t][K_PAGE_MIXER][2], 0, 100) * 4096 / 100);   /* B1, B2: 0 .. unity */
        a->send_q12[t][1] = (uint16_t)(bound(p->params[t][K_PAGE_MIXER][3], 0, 100) * 4096 / 100);
        {   /* the track's notes, every pattern's, packed (a zero length after the last): a song changes pattern at the bar, in here */
            int n = 0;
            for(s = 0; s < K_ROLL_NOTES; ++s) {
                const KNote *k = &p->roll[t][s];
                if(k->len && (k->at >> 4) < 4) a->roll[t][n++] = (KNote){k->at, (uint8_t)bound(k->len, 1, 16), (uint8_t)(k->note & 127), (uint8_t)bound(k->vel, 1, 127), k->fx};
            }
            if(n < K_ROLL_NOTES) a->roll[t][n].len = 0;
        }
        {
            const int m = sound == K_SOUND_FALLBACK ? 0 : k_plugin_lane_params(sound);   /* an outside drum: its values each lane */
            for(lane = 0; lane < K_LANES; ++lane) {
                for(s = 0; s < 4; ++s) a->lane_on[t][s][lane] = k_lanes(p, t, s)[lane];
                for(s = 0; s < K_LANE_VALS; ++s)
                    a->lane_p[t][lane][s] = (int16_t)(s < m ? k_lane_val(p, t, lane, s) : bound(p->lane_p[t][lane][s], 0, !s ? K_DRUM_PIECES - 1 : s >= K_LANE_ENV ? 100 : 127));
            }
        }
        /* PHASE has two dedicated ADSRs: ENV1 is DCW, ENV2 is DCA.
         * Every other engine keeps its existing ENV1 amplitude and ENV2 auxiliary mapping. */
        const int phase = sound != K_SOUND_FALLBACK && k_plugin_at(sound)->desc->uid == K_UID('K','P','H','S');
        /* an organ (KEngine.gate) has no ENV or LFO pages: it plays as a gate, whatever the track's ENV and LFO pages hold */
        const int organ = sound != K_SOUND_FALLBACK && sound < K_ENGINE_COUNT && k_engine_at(sound)->gate;
        const int nomod = organ || is_drum(sound);   /* ORGAN, DRUM: no ENV or LFO page, so none of theirs reaches the sound */
        static const KVal GATE[4] = {0, 50, 100, 10};
        const int fixed = sound != K_SOUND_FALLBACK && sound < K_ENGINE_COUNT && (k_engine_at(sound)->nomod & K_NO_AMP_PAGE);   /* (no ENV 1: its last value, FADE, sets attack and release together) */
        KVal FIXED[4] = {0, 50, 100, 10};
        if (fixed) {
            const int fp = bound(p->params[t][K_PAGE_SOUND][4 + k_engine_at(sound)->nparams - 1], 0, 127) * 100 / 127;   /* 0 .. 100 */
            FIXED[0] = (KVal)fp; FIXED[3] = (KVal)(10 + fp * 9 / 10);
        }
        const KVal *amp_env = organ ? GATE : fixed ? FIXED : p->params[t][phase ? K_PAGE_ENV2 : K_PAGE_ENV1];
        tp[P_ATK] = env_quad(amp_env[0]);
        tp[P_DEC] = env_lin(amp_env[1]);
        tp[P_SUS] = env_lin(amp_env[2]);
        tp[P_REL] = env_lin(amp_env[3]);
        tp[P_ED_PIT] = bipolar(p->params[t][K_PAGE_ENV_DEST][0]);   /* ENV DEST: how far the envelope moves pitch, filter, shape */
        tp[P_ED_FLT] = bipolar(p->params[t][K_PAGE_ENV_DEST][1]);
        tp[P_ED_SHP] = bipolar(p->params[t][K_PAGE_ENV_DEST][2]);
        tp[P_FTYPE] = 0;
        tp[P_LRATE] = (int16_t)bound(p->params[t][K_PAGE_LFO][0], 0, 127);        /* LFO: RATE WAVE PHS FADE */
        tp[P_LWAVE] = (int16_t)bound(p->params[t][K_PAGE_LFO][1], 0, 4);
        tp[P_LPHASE] = (int16_t)bound(p->params[t][K_PAGE_LFO][2], 0, 127);
        tp[P_LFADE] = (int16_t)bound(p->params[t][K_PAGE_LFO][3], 0, 127);
        a->vmode[t] = (uint8_t)bound(p->params[t][K_PAGE_VOICE][0], 0, 3);
        a->vglide[t] = (uint8_t)bound(p->params[t][K_PAGE_VOICE][1], 0, 127);
        for (i = 0; i < 8; i++) a->lfo2[t][i] = (int16_t)bound(p->params[t][K_PAGE_LFO2][i], i >= 4 ? -64 : 0, i == 1 ? 4 : i == 2 ? 10 : i >= 4 ? 63 : 127);
        for (i = 0; i < 12; i++) a->mxslot[t][i] = (int16_t)bound(p->params[t][K_PAGE_MOD][i], i % 3 == 2 ? -64 : 0, i % 3 == 0 ? 6 : i % 3 == 1 ? 4 : 63);
        tp[P_LD_PIT] = (int16_t)bound(p->params[t][K_PAGE_LFO][4], -64, 63);                       /* its routings (Felucca's LFO DEST): items 4..7, -64..63, 0 = none */
        tp[P_LD_FLT] = (int16_t)bound(p->params[t][K_PAGE_LFO][5], -64, 63);
        tp[P_LD_SHP] = (int16_t)bound(p->params[t][K_PAGE_LFO][6], -64, 63);
        tp[P_LD_AMP] = (int16_t)bound(p->params[t][K_PAGE_LFO][7], -64, 63);
        if (sound != K_SOUND_FALLBACK && sound < K_ENGINE_COUNT && (k_engine_at(sound)->nomod & K_LFO_OWN)) {   /* the engine's own LFO targets (the LFO page's items 4 .. 10, kept at slots 9 ..): Vowel is the host's shape,
                                                 * Pitch its pitch, Level its amplitude; the rest go to the engine as its values past its own */
            const KVal *L = p->params[t][K_PAGE_LFO] + K_LFO_OWN_SLOT;
            tp[P_LD_SHP] = (int16_t)bound(L[0], -64, 63);
            tp[P_LD_PIT] = (int16_t)bound(L[5], -64, 63);
            tp[P_LD_AMP] = (int16_t)bound(L[6], -64, 63);
            tp[P_LD_FLT] = 0;
        }
        if (fixed) tp[P_ED_PIT] = tp[P_ED_FLT] = tp[P_ED_SHP] = 0;   /* (ENV 1's routings went with its page) */
        if (nomod) tp[P_ED_PIT] = tp[P_ED_FLT] = tp[P_ED_SHP] = tp[P_LD_PIT] = tp[P_LD_FLT] = tp[P_LD_SHP] = tp[P_LD_AMP] = 0;
        if (phase) {
            /* These four control slots are repurposed by the PHASE DSP as
             * DCW A/D/S/R. Never run generic ENV2's delay/hold/decay or amp route. */
            const KVal *dcw = p->params[t][K_PAGE_ENV1];
            tp[P_E2_DLY] = env_quad(dcw[0]);
            tp[P_E2_HOLD] = env_lin(dcw[1]);
            tp[P_E2_CRV] = env_lin(dcw[2]);
            tp[P_E2_AMT] = env_lin(dcw[3]);
            tp[P_ED2_AMP] = 0;
            {   /* the DCO envelope, ENV 2's items 4 .. 7 (ENV 2's A D S R are the DCA's: the amplitude above) */
                const KVal *dco = p->params[t][K_PAGE_ENV2] + 4;
                tp[P_X_A] = env_quad(dco[0]); tp[P_X_D] = env_lin(dco[1]); tp[P_X_S] = env_lin(dco[2]); tp[P_X_R] = env_lin(dco[3]);
            }
        } else {
            tp[P_E2_DLY] = (int16_t)bound(p->params[t][K_PAGE_ENV2][0], 0, 100);       /* ENV 2: DLY HOLD CRV AMT */
            tp[P_E2_HOLD] = (int16_t)bound(p->params[t][K_PAGE_ENV2][1], 0, 100);
            tp[P_E2_CRV] = env_lin(p->params[t][K_PAGE_ENV2][2]);
            tp[P_E2_AMT] = bipolar(p->params[t][K_PAGE_ENV2][3]);
            tp[P_ED2_AMP] = organ ? 0 : bipolar(p->params[t][K_PAGE_ENV_DEST][3]);
            if (organ) tp[P_E2_AMT] = 0;
        }
        if(!is_drum(sound)) {
            a->eng_req[t] = (uint8_t)sound;
            for(i = 0; i < K_ENGINE_PARAMS; ++i) tp[P_E0 + i] = (int16_t)p->params[t][K_PAGE_SOUND][4 + i];
            memcpy(a->fm6[t], p->fm6[t], sizeof a->fm6[t]);
            memcpy(fm6_opv[t], p->fm6[t], sizeof fm6_opv[t]);
            if (k_engine_uid(sound) == K_UID('K', 'F', 'M', '6')) {
                int op, any = 0;
                for (op = 0; op < 6; op++) any |= fm6_opv[t][op][0] | fm6_opv[t][op][1] | fm6_opv[t][op][2] | fm6_opv[t][op][3];
                if (!any) for (op = 0; op < 6; op++) {   /* a track switched without the defaults: the init patch. Levels alone at 0 stay silent */
                    fm6_opv[t][op][0] = (int16_t)(op ? 2 : 1);
                    fm6_opv[t][op][1] = (int16_t)(op == 0 || op == 2 ? 90 : 70);
                    fm6_opv[t][op][2] = 80; fm6_opv[t][op][3] = 40;
                }
            }
            if (k_engine_uid(sound) == K_UID('K', 'F', 'M', '6')) {
                const int op = bound(p->params[t][K_PAGE_SOUND][4 + 3], 1, 6) - 1;
                for (i = 0; i < 4; i++) tp[P_E0 + 4 + i] = p->fm6[t][op][i];
            }
            if(sound != K_SOUND_FALLBACK && sound < K_ENGINE_COUNT && (k_engine_at(sound)->nomod & K_LFO_OWN)) {   /* its LFO depths 1 .. 4, as its values past its own (K_LFO_OWN) */
                const int n0 = k_engine_at(sound)->nparams;
                for(i = 1; i < K_LFO_OWN_N && n0 + i - 1 < K_ENGINE_PARAMS; ++i) tp[P_E0 + n0 + i - 1] = (int16_t)bound(p->params[t][K_PAGE_LFO][K_LFO_OWN_SLOT + i], -64, 63);
            }
            for(i = 0; i < K_LANE_VALS && sound != K_SOUND_FALLBACK && i < k_plugin_lane_params(sound); ++i) tp[P_E0 + i] = a->lane_p[t][0][i];   /* (an outside
                                         * drum: lane 1's outside its voices, in its block and post hooks; a voice has its lane's) */
        } else {
            for(i = 0; i < 4; ++i) a->dp[t][i] = (uint8_t)bound(p->params[t][K_PAGE_SOUND][4 + 10 + i], 0, 127);   /* the kit: TUNE DCAY CRSH HUMN (its first ten are the lanes') */
            a->dp[t][4] = (uint8_t)bound(p->params[t][K_PAGE_LFO][8], 0, 8);   /* the LFO's lane: 0 all */
        }
        {
            int mode = is_drum(sound) || is_synth_drum(sound) ? 0 : bound(p->params[t][K_PAGE_ARP][0], 0, 14);
            if (old_sound != sound || a->arp_mode[t] != mode)
                arp_mode_switch(a, t, a->arp_mode[t], mode);
            a->arp_mode[t] = (uint8_t)mode;
            a->arp_rate[t] = (uint8_t)bound(p->params[t][K_PAGE_ARP][1], 0, 9);
            a->arp_oct[t] = (uint8_t)bound(p->params[t][K_PAGE_ARP][2], 1, 4);
            a->arp_gate[t] = (uint8_t)bound(p->params[t][K_PAGE_ARP][3], 1, 127);
            a->lane_mute[t] = p->lane_mute[t];
            {   /* Hold: turned off, the keys it kept let go */
                const uint8_t hold = (uint8_t)(mode && p->params[t][K_PAGE_ARP][4] != 0);
                if (a->arp_hold[t] && !hold) arp_hold_drop(a, t);
                a->arp_hold[t] = hold;
            }
        }
        {   /* SCL's QNT Seq, Seq+T: the steps' notes snap to the scale as they play (kreisel_play.c) */
            const KVal *sc = p->params[t][K_PAGE_SCL];
            const int seq = !is_drum(sound) && !is_synth_drum(sound) && sc[2] >= K_QNT_SEQ;
            a->scl_mask[t] = (uint16_t)(seq ? k_scale_masks[sc[1] & 15] : 0);
            a->scl_root[t] = (int8_t)bound(sc[0], 0, 11);
            a->scl_trn[t] = (int8_t)(seq && sc[2] == K_QNT_SEQT ? bound(sc[3], -24, 24) : 0);
        }
    }
    {   /* the step data: the locks and the drum hits' timing, and which steps have them */
        a->lk_n = (uint8_t)(p->n_locks > K_LOCKS ? K_LOCKS : p->n_locks);
        a->hx_n = (uint8_t)(p->n_hitx > K_HITX ? K_HITX : p->n_hitx);
        a->mo_n = (uint8_t)(p->n_motion > K_MOTIONS ? K_MOTIONS : p->n_motion);
        a->motion_on = p->motion_on;
        memcpy(a->lk, p->locks, sizeof a->lk[0] * a->lk_n);
        memcpy(a->hx, p->hitx, sizeof a->hx[0] * a->hx_n);
        memcpy(a->mo, p->motion, sizeof a->mo[0] * a->mo_n);
        memset(a->lk_steps, 0, sizeof a->lk_steps); memset(a->fx_steps, 0, sizeof a->fx_steps); memset(a->early_steps, 0, sizeof a->early_steps);
        for(i = 0; i < a->lk_n; ++i) if(a->lk[i].track < K_TRACKS) a->lk_steps[a->lk[i].track][(a->lk[i].at >> 4) & 3] |= (uint16_t)(1u << (a->lk[i].at & 15));
        for(i = 0; i < a->hx_n; ++i) if(a->hx[i].track < K_TRACKS) {
            const KHitX *h = &a->hx[i];
            a->fx_steps[h->track][(h->at >> 4) & 3] |= (uint16_t)(1u << (h->at & 15));
            if(K_FX_NUDGE(h->fx) < 0) a->early_steps[h->track][(h->at >> 4) & 3] |= (uint16_t)(1u << (h->at & 15));
        }
        for(t = 0; t < K_TRACKS; ++t) for(s = 0; s < K_ROLL_NOTES && a->roll[t][s].len; ++s) if(a->roll[t][s].fx) {
            const KNote *k = &a->roll[t][s];
            a->fx_steps[t][(k->at >> 4) & 3] |= (uint16_t)(1u << (k->at & 15));
            if(K_FX_NUDGE(k->fx) < 0) a->early_steps[t][(k->at >> 4) & 3] |= (uint16_t)(1u << (k->at & 15));
        }
    }
    a->bpm = bound(p->bpm, 40, 240);
    a->swing = bound(p->swing, 0, 100);
    a->metro = (uint8_t)(p->set_v[K_SET_METRO] && p->recording);   /* (the settings' Metronome: only while REC) */
    a->click_kind = (uint8_t)(p->set_v[K_SET_CLICK] < 3 ? p->set_v[K_SET_CLICK] : 0);
    a->master = bound(p->master, 0, 100);
    a->master_q12 = (uint16_t)((uint32_t)(a->master * a->master * a->master) * 4096u / 1000000u);   /* an audio taper: the cube of
                                                 * its 0..1 (50 is -18 dB, 20 is -42 dB), so it comes up from silence gently, as a
                                                 * volume pot does, not as a straight line, loud at once */
    {
        const int ext = p->clock_src > 0;
        const int restart = p->clk.gen != a->clk_gen;   /* an external Start or Continue, even while playing */
        if(ext != a->ext) {
            a->ext = ext; a->frames_to_step = 0; a->clk_acc = 0;
            for (t = 0; t < K_TRACKS; t++) {
                a->arp_ext_acc[t] = a->arp_pending[t] = 0;
                a->arp_next_q16[t] = 0;
            }
        }
        a->clk_gen = p->clk.gen;
        if(!p->chain_play || !want) { a->chain_on = 0; a->chain_end = 0; }
        else if(!a->chain_on && (want != a->playing || !a->playing)) {   /* the chain started with PLAY: from its entry in hand */
            memcpy(a->chain, p->chain, sizeof a->chain);
            memcpy(a->scenes, p->scene, sizeof a->scenes);
            a->chain_pos = bound(p->chain_pos, 0, K_CHAIN - 1);
            a->chain_on = a->chain[a->chain_pos].bars != 0;
            a->chain_end = 0; a->chain_first = 1;
            if(a->chain_on) chain_cells(a);
        }
        if(a->chain_on) { memcpy(a->chain, p->chain, sizeof a->chain); memcpy(a->scenes, p->scene, sizeof a->scenes); }   /* (edited while it plays:
                                                 * heard from the next entry) */
        a->chain_loop = p->chain_loop;
        if(want && !a->playing) a->bar_n = 0;
        if(want != a->playing || (want && ext && restart)) {
            a->playing = want;
            a->current_step = -1;
            a->hq_n = 0;   /* (the hits to come within a step: gone; the passes counted again, the locks let go) */
            for(t = 0; t < K_TRACKS; ++t) { a->loop_pat[t] = a->early_at[t] = a->ov_at[t] = 0xFF; a->cond_next[t] = 0; a->ov_mask[t] = 0; a->ov_gain[t] = 0; memset(a->ov_lmask[t], 0, sizeof a->ov_lmask[t]); }
            if(want) {
                /* PLAY always starts from step zero, at the next rendered audio sample. A Continue keeps the step. */
                if(!(ext && p->clk.cont)) a->next_step = ext ? 0 : bound(p->play_from, 0, K_STEPS - 1);   /* (HOME + PLAY: Continue, from its step) */
                a->mo_cont = (uint8_t)(p->play_cont && !ext);
                a->frames_to_step = 0;
                a->count_left = (uint8_t)(p->count_in && !ext ? K_STEPS : 0);   /* (MET COUNT, armed: a bar of clicks first) */
                a->clk_acc = 5;          /* external: the first clock fires the step */
                if (!(ext && p->clk.cont)) for (t = 0; t < K_TRACKS; t++) {
                    arp_release(a, t);
                    a->arp_step[t] = a->arp_walk[t] = 0;
                    a->arp_ext_acc[t] = a->arp_pending[t] = 0;
                    a->arp_next_q16[t] = 0;
                }
            } else {
                a->count_left = 0;
                for(t = 0; t < K_TRACKS; ++t) {
                    release_track(a, t);
                    arp_hold_drop(a, t);   /* (stopped: what Hold kept, let go) */
                    memset(a->arp_seq[t], 0, sizeof a->arp_seq[t]);
                    a->arp_pending[t] = 0;
                    a->arp_next_q16[t] = 0;
                }
            }
        }
    }
    k_fx_sync(p);
}

void k_audio_clock_tick(KAudio *a, uint32_t n)
{
    if(!a->ext || !a->playing) return;
    a->clk_acc = n >= 24u - a->clk_acc ? 24u : a->clk_acc + n; /* no burst after a stalled consumer */
    for (int t = 0; t < K_TRACKS; t++) if (a->arp_mode[t]) {
        uint32_t pulses = (uint32_t)a->arp_ext_acc[t] + n;   /* (32 bits: no 64-bit arithmetic here, kreisel_mul.h) */
        unsigned div = K_ARP_CLOCKS[a->arp_rate[t]];
        if (pulses >= div) a->arp_pending[t] = 1;
        a->arp_ext_acc[t] = (uint16_t)(pulses % div);
    }
}

/* where step k begins in the bar, in 16ths, Q16: an odd step later by the swing (duration_q16's even step is that much longer) */
static int64_t step_at_q16(const KAudio *a, int k)
{
    return ((int64_t)k << 16) + ((k & 1) ? (int64_t)a->swing * 4 * 65536 / 1000 : 0);
}

void k_audio_phase_lock(KAudio *a, int64_t pos_q16, int64_t frames16_q16)
{
    const int64_t bar = (int64_t)K_STEPS << 16;
    int64_t d;
    if(!a->playing || a->ext || frames16_q16 <= 0) return;
    pos_q16 %= bar; if(pos_q16 < 0) pos_q16 += bar;
    a->count_left = 0;   /* (no bar counted in: the session's bar is the one to start on) */
    d = step_at_q16(a, a->next_step) - pos_q16;
    if(a->current_step < 0) {   /* started, no step yet: the step waits for its place in the session's bar (just past it: now) */
        d %= bar; if(d < 0) d += bar;
        if(d > bar - 8192) d = 0;   /* (late by under an eighth of a 16th: at once) */
    } else {
        d %= bar; if(d >= bar / 2) d -= bar; else if(d < -bar / 2) d += bar;
        if(d < -32768 || d > (3 << 15)) {   /* far from where the session is (a jump, a tempo leap): on to the session's next step */
            int k = 0;
            while(k < K_STEPS && step_at_q16(a, k) < pos_q16) k++;
            d = step_at_q16(a, k) - pos_q16;
            a->next_step = k & (K_STEPS - 1);
        }
    }
    a->frames_to_step = d * frames16_q16 >> 16;
}

/* the length of a step in frames, Q16. Swing stretches the even 16th and shortens the following odd 16th; the pair is unchanged. */
static int64_t duration_q16(const KAudio *a, int step)
{
    const int64_t sw = 1000 + ((step & 1) ? -(int64_t)a->swing * 4 : (int64_t)a->swing * 4);   /* up to +/- 40 % */
    return (int64_t)(k_umul(a->rate * 15u, (uint32_t)(65536 * sw)) / (uint32_t)(a->bpm * 1000));   /* (sw 600..1400) */
}

/* ------------------------------------------------------------ synth voices --- */
/* the voices a track may take (1 .. NVOICE): the platform lowers it when the sound does not keep up (the FM-1's load guard),
 * so the work is thinned before the sound has to stop; the voices past it end as released ones, new notes do not take them */
static volatile uint32_t g_vcap = NVOICE;
void k_audio_song_follow(const KAudio *a, KApp *p)
{
    int t;
    if(a->scene_gen != p->scene_seen) {   /* a scene begun at a bar (launched, or the chain's entry): the app's too, and what has sounded */
        const int s = a->scene_on;
        p->scene_seen = a->scene_gen;
        if(s >= 0 && s < K_SCENES) {
            k_scene_apply(p, s);   /* (k_pattern_set: a drum track's lanes swap with it) */
            if(p->playing) k_hist_begin(p, s, a->scene_from ? a->scene_from - 1u : 0u);
            k_balloon_show(&p->balloon, K_BALLOON_SCENE, p->clock_ms);
        }
        if(a->chain_on) { p->chain_pos = a->chain_pos; p->chain_bar0 = (uint16_t)(a->scene_from ? a->scene_from - 1u : 0u); }
    }
    for(t = 0; t < K_TRACKS; ++t) {   /* a pattern taken at the bar (after the scene, as the bar took them): the screen's too, what waited let go */
        const uint8_t d = a->pat_done[t];
        if(!d) continue;
        if(p->pat_next[t] == d) p->pat_next[t] = 0;
        if(k_pattern_set(p, t, d - 1) && t == p->track) k_balloon_show(&p->balloon, K_BALLOON_PATTERN, p->clock_ms);
        if(p->rest >> t & 1 || p->scene_now >= 0) {   /* (by hand: its rest lifted; what sounds no longer the scene: what has sounded ends there) */
            k_scene_hand(p, t);
            if(p->scene_now < 0 && p->hist_open) { k_hist_bars(p, a->bar_n ? a->bar_n - 1u : 0u); p->hist_open = 0; }
        }
    }
    if(p->playing) { p->bars_played = a->bar_n; k_hist_bars(p, a->bar_n); }
    if(!p->chain_play) return;
    if(a->chain_end || (!a->chain_on && p->playing && a->playing)) {   /* the chain's end (Stop), or nothing there to play: stopped */
        p->playing = 0; p->chain_play = 0; p->step = -1; p->beat = -1;
        return;
    }
    if(a->chain_on) p->chain_pos = a->chain_pos;
}
static uint32_t g_syscap = K_SYS_VOICES;
void k_audio_sys_voices(int n) { g_syscap = n < 1 ? 1u : n > (int)(NVOICE * NPART) ? NVOICE * NPART : (uint32_t)n; }
int k_audio_voices_on(void) { uint32_t q, j; int on = 0; for(q = 0; q < NPART; q++) for(j = 0; j < NVOICE; j++) on += trk[q].v[j].active && trk[q].v[j].stage != 4; return on; }
void k_audio_voice_cap(int n) { g_vcap = n < 1 ? 1u : n > (int)NVOICE ? NVOICE : (uint32_t)n; }
int k_audio_voice_cap_now(void) { return (int)g_vcap; }
static uint32_t trk_nvoice(void) { return NVOICE; }

/* the voices a part plays now: the device's (g_vcap, the load guard's), an engine's own cap (poly; 1 is a mono engine), and what
 * the engine asks for its values now (interface 1.9, KPluginExt.voices: a heavy model on a device with little time) */
static uint32_t part_cap(const track_t *t)
{
    const engine_t *e = t->engine == K_SOUND_FALLBACK ? 0 : dsp_of(t->engine);
    uint32_t cap = e && e->poly && e->poly < g_vcap ? e->poly : g_vcap;
    if(e) { const int n = k_plugin_part_voices(t->engine, t); if(n > 0 && (uint32_t)n < cap) cap = (uint32_t)n; }
    return cap;
}

/* a free voice (round robin), else the oldest released, else the oldest held one but the lowest note (the bass);
 * a voice already playing the note is restarted. Only the first g_vcap: a voice past the cap is let go (released) as it is met */
static voice_t *voice_alloc(track_t *t, uint32_t note)
{
    const uint32_t cap = part_cap(t);
    uint32_t i, k, best = NVOICE, low = NVOICE;
    for(i = cap; i < NVOICE; i++) if(t->v[i].active && t->v[i].gate) { t->v[i].gate = 0; t->v[i].stage = 3; }   /* (over the cap: into their release) */
    for(i = 0; i < cap; i++)
        if(t->v[i].active && t->v[i].note == note) return &t->v[i];
    for(i = 0; i < cap && best == NVOICE; i++) {
        k = (t->rr + i) % cap;   /* (rr may stand past a cap just lowered) */
        if(!t->v[k].active) best = k;
    }
    if(best < NVOICE) {
        t->rr = (uint8_t)(best + 1u >= cap ? 0u : best + 1u);
        if(g_syscap < NVOICE * NPART) {   /* the system's voices all sounding (K_SYS_VOICES, every track's together): the oldest gives way, a released one first */
            uint32_t q, j, on = 0;
            voice_t *old = 0;
            int old_gate = 1;
            for(q = 0; q < NPART; q++)
                for(j = 0; j < NVOICE; j++) {
                    voice_t *v = &trk[q].v[j];
                    if(!v->active || v->stage == 4) continue;   /* (one given way already: fading out this block) */
                    on++;
                    if(!old || (old_gate && !v->gate) || (old_gate == (v->gate != 0) && v->age < old->age)) { old = v; old_gate = v->gate != 0; }
                }
            if(on >= g_syscap && old) { old->gate = 0; old->stage = 4; }   /* faded out over a few blocks (env_tick's 4), not cut: no click */
        }
        return &t->v[best];
    }
    for(i = 0; i < cap; i++)
        if(t->v[i].gate && (low == NVOICE || t->v[i].note < t->v[low].note)) low = i;
    for(i = 0; i < cap; i++)
        if(!t->v[i].gate && (best == NVOICE || t->v[i].age < t->v[best].age)) best = i;
    if(best == NVOICE)
        for(i = 0; i < cap; i++)
            if((i != low || cap == 1u) && (best == NVOICE || t->v[i].age < t->v[best].age)) best = i;
    return &t->v[best == NVOICE ? 0 : best];
}

/* ENV 2's delay and hold: 0..100 -> 0 .. 2 s on a cubic curve (50 is 0.25 s), in blocks; (v^3 * 2889) >> 20 = v^3 * 2755 / 1e6 */
static uint16_t e2_blocks(int v) { return (uint16_t)(((uint32_t)(v * v * v) * 2889u) >> 20); }

static void voice_start(track_t *t, voice_t *v, uint32_t note, uint32_t vel)
{
    const engine_t *e = dsp_of(t->engine);
    int sounding = v->active && v->stage != 0;
    const int held = sounding && v->gate && v->stage < 3;   /* (its last note still held: this one is legato) */
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2], k;
    int32_t s[8];
    if(!e) return;                                      /* (tone_on keeps a track with no DSP from here) */
    memcpy(s, v->s, sizeof s);
    v->note = (uint8_t)note;
    v->vel = (uint8_t)vel;
    v->legato = (uint8_t)held;
    v->gate = 1;
    v->active = 1;
    v->stage = 1;
    v->age = ++vage;
    v->pitch16 = (int32_t)note * 16;
    if (!held) v->pitch_cur = v->pitch16;   /* a new voice starts on its note; a held one keeps pitch_cur for the glide */
    v->mvel = (uint8_t)vel;
    { uint32_t s = t->lfo2_rnd ? t->lfo2_rnd : 0xA341316Cu; s ^= s << 13; s ^= s >> 17; s ^= s << 5; t->lfo2_rnd = s; v->mrnd = (int16_t)((int32_t)(s >> 16) - 32768); }
    v->fine = 0;
    t->e2[v - t->v] = (e2_t){0, e2_blocks(t->p[P_E2_DLY]), 0};
    if(!sounding) v->env = v->env_out = 0;            /* sounding: the attack starts from the current level */
    if(e->note_on) e->note_on(t, v);
    if(sounding && !e->sampled) {                     /* retrigger / steal: keep phases and filter states (resetting clicks) */
        v->ph[0] = ph0; v->ph[1] = ph1; v->ph[2] = ph2;
        for(k = 0; k < 8u; k++)
            if(k != 2u && k != 3u && (e->keep >> k & 1u)) v->s[k] = s[k];
    }
}

static void load_params(KAudio *a, int ti)
{
    track_t *t = &trk[ti];
    uint32_t i;
    for(i = 0; i < P_COUNT; i++) t->p[i] = a->tp[ti][i];
    if(a->ov_mask[ti]) for(i = 0; i < K_ENGINE_PARAMS; i++) if(a->ov_mask[ti] >> i & 1u) t->p[P_E0 + i] = a->ov_val[ti][i];   /* (a step's locks) */
    for(i = 0; i < K_ENGINE_PARAMS; i++) t->pe_old[i] = t->p[P_E0 + i];
}
/* the track's engine value i as it plays now: a step's lock over the track's own */
static inline int16_t tpe(const KAudio *a, int ti, uint32_t i) { return (a->ov_mask[ti] >> i & 1u) ? a->ov_val[ti][i] : a->tp[ti][P_E0 + i]; }

/* an outside drum's voice: its lane's values in the part's p, for the engine's calls on that voice (n of them; 0: not a drum's) */
static void lane_vals(const KAudio *a, track_t *tr, int t, int lane, int n)
{
    int k;
    for(k = 0; k < n; k++) tr->p[P_E0 + k] = (a->ov_lmask[t][lane] >> k & 1u) ? a->ov_lval[t][lane][k] : a->lane_p[t][lane][k];
}
/* a note on a synth track: voice index, or -1 when the track is changing its engine (the note is dropped). lane: an outside drum's
 * lane the note plays (its values), -1 none */
static int tone_on_lane(KAudio *a, int t, int note, int vel, int lane)
{
    track_t *tr = &trk[t];
    voice_t *v;
    if(is_drum(a->sound[t]) || tr->xf_on || !dsp_of(a->eng_req[t])) return -1;   /* (a synth with no DSP here: silent) */
    if(tr->engine != a->eng_req[t]) {                  /* a new engine takes a silent track at once, else the note is dropped */
        uint32_t i, any = 0;
        for(i = 0; i < NVOICE; i++) any |= tr->v[i].active;
        if(any) return -1;
        tr->engine = a->eng_req[t];
    }
    load_params(a, t);                                 /* (note_on may read them: the block has not run yet) */
    {   /* a fresh phrase (no key held): the LFO restarts at PHS (voice.c track_note_on, TRIG NOTE). The FADE starts again on every
         * note, held keys or not: a sequence's notes come before the last one's off, and never faded */
        uint32_t i, held = 0;
        for(i = 0; i < NVOICE; i++) held |= tr->v[i].gate;
        if(!held) tr->lfo_ph = (uint32_t)tr->p[P_LPHASE] << 25;
        tr->lfo_fade = 0;
    }
    {   /* Mono and Legato: the one voice. Legato, and Mono with Glide, keep the pitch moving from the note before */
        const int mode = a->vmode[t];
        if ((mode == 1 || mode == 2) && lane < 0) {
            uint32_t i, held = 0;
            for (i = 0; i < NVOICE; i++) held |= tr->v[i].gate;
            v = &tr->v[0];
            if (held && (mode == 2 || a->vglide[t])) {
                const int32_t from = v->pitch_cur;
                voice_start(tr, v, (uint32_t)note, (uint32_t)vel);
                v->legato = 1;
                if (a->vglide[t]) v->pitch_cur = from;
            } else voice_start(tr, v, (uint32_t)note, (uint32_t)vel);
            tr->held_n = (uint8_t)(tr->held_n < 255 ? tr->held_n + 1 : 255);
            return 0;
        }
    }
    v = voice_alloc(tr, (uint32_t)note);
    {
        const int m = lane >= 0 && lane < K_LANES ? k_plugin_lane_params(tr->engine) : 0;
        const int32_t from = tr->glide_last;
        tr->lane[v - tr->v] = (uint8_t)(m ? lane : 0);
        if(m) lane_vals(a, tr, t, lane, m);            /* (its note_on reads its lane's) */
        voice_start(tr, v, (uint32_t)note, (uint32_t)vel);
        if (a->vglide[t] && from) v->pitch_cur = from;
        tr->glide_last = (int32_t)note * 16;
        if(m) load_params(a, t);
        if (a->vmode[t] == 3 && lane < 0) {   /* Unison: two more voices, a little apart */
            int u;
            for (u = 0; u < 2; u++) {
                voice_t *w = voice_alloc(tr, (uint32_t)note + 64u + (uint32_t)u);   /* a note no key plays, so the allocator does not restart the first voice */
                if (w == v) break;
                voice_start(tr, w, (uint32_t)note, (uint32_t)vel);
                w->fine = u ? 18 : -18;
                if (a->vglide[t] && from) w->pitch_cur = from;
            }
        }
    }
    return (int)(v - tr->v);
}
static int tone_on(KAudio *a, int t, int note, int vel) { return tone_on_lane(a, t, note, vel, -1); }

static void mo_arp_on(KAudio *a, int t, int k, int note, int vel);   /* (MIDI out: below) */
static void mo_arp_off(KAudio *a, int t, int k);
#include "kreisel_arp.c"  /* live and sequenced ARP, after tone_on */

/* len12: the note's length in twelfths of a step (a ratchet's hits are shorter) */
static void start_tone(KAudio *a, int t, int note, int velocity, int len12, int64_t step_q16, int lane)
{
    int k;
    if(!velocity) return;
    k = tone_on_lane(a, t, note, velocity, lane);
    a->triggers[t]++;
    a->last_trigger_frame[t] = a->frame;
    if(k >= 0) {
        /* released 0.08 of a step before the next one starts: (length - .08) steps */
        const uint64_t steps16 = (uint64_t)((int64_t)len12 * 32 / 3 - 10);
        a->rel_at[t][k] = a->frame + (k_umul((uint32_t)((uint64_t)step_q16 >> 16), (uint32_t)steps16) >> 7);
    }
}

static void drum_on(KAudio *a, int t, int lane);
int k_audio_arp_last(const KAudio *a, int t, uint32_t *count)
{
    if (t < 0 || t >= K_TRACKS) return -1;
    if (count) *count = (uint32_t)a->triggers[t];
    return a->arp_mode[t] ? a->arp_last[t] : -1;
}
void k_audio_note(KAudio *a, int t, int note, int velocity, int on)
{
    int k, lane = -1;
    if(t < 0 || t >= K_TRACKS || note < 0 || note > 127) return;
    bind(a);
    if(is_drum(a->sound[t])) {                               /* a drum track: the note is the lane to hit */
        if(on && note < K_LANES) drum_on(a, t, note);
        return;
    }
    if(is_synth_drum(a->sound[t])) {                         /* a synth that is a drum: the lane's note, with its values */
        if(note >= K_LANES) return;
        lane = note;
        note = k_plugin_lane_note(a->sound[t], note);
    }
    if(!on) {
        track_t *tr = &trk[t];
        if (a->arp_mode[t] && a->arp_hold[t]) {   /* Hold: the key let go keeps sounding */
            for (k = 0; k < (int)K_ARP_LIVE_MAX; k++) if (a->arp_live[t][k].vel && a->arp_live[t][k].note == note) a->arp_live[t][k].up = 1;
            return;
        }
        arp_live_off(a, t, note);
        if (a->arp_mode[t]) {
            if (!arp_has(a, t)) {
                arp_release(a, t);
                a->arp_next_q16[t] = 0;
            }
            return;
        }
        if ((a->vmode[t] == 1 || a->vmode[t] == 2) && tr->held_n) {
            tr->held_n--;
            if (tr->held_n) return;   /* another key still down: the voice stays */
        }
        for(k = 0; k < NVOICE; ++k) {
            voice_t *v = &tr->v[k];
            if(v->active && v->gate && v->note == (uint8_t)note && a->rel_at[t][k] == ~(uint64_t)0) { v->gate = 0; v->stage = 3; }
        }
        return;
    }
    if(is_drum(a->sound[t])) return;                         /* the drum track has no pitch */
    if (a->arp_mode[t] && a->arp_hold[t] && !arp_any_down(a, t))   /* Hold: a key after all were let go starts a new set */
        for (k = 0; k < (int)K_ARP_LIVE_MAX; k++) if (a->arp_live[t][k].up) a->arp_live[t][k].vel = a->arp_live[t][k].up = 0;
    arp_live_note(a, t, note, velocity > 0 ? bound(velocity, 1, 127) : 100);
    if (a->arp_mode[t]) return;                     /* the arp owns voice starts */
    k = tone_on_lane(a, t, note, velocity > 0 ? velocity : 100, lane);
    if(k >= 0) a->rel_at[t][k] = ~(uint64_t)0;               /* held until its off */
}

/* one control tick of the amplitude envelope; returns Q15. Ported from voice.c env_tick (Felucca's ADSR tables, no ENV SYNC). */
static int32_t env_tick(track_t *t, voice_t *v)
{
    const int16_t *p = t->p;
    int32_t sus = (int32_t)p[P_SUS] << 17;              /* Q24 */
    switch(v->stage) {
    case 1:
        v->env += (int32_t)ENV_LIN[p[P_ATK] & 127];
        if(v->env >= (1 << 24)) { v->env = 1 << 24; v->stage = 2; }
        break;
    case 2:
        v->env += mulq16(sus - v->env, ENV_EXP[p[P_DEC] & 127]);
        break;
    case 3:
        v->env -= mulq16(v->env, ENV_EXP[p[P_REL] & 127]);
        if(v->env < (1 << 12)) { v->env = 0; v->stage = 0; v->active = 0; }
        break;
    default:                                            /* 4: given up (the system's voices all taken): halved a block, out under -36 dB,
                                                         * about 4 ms (one block, 0.7 ms, could click on a low note; 2026-11-12) */
        v->env -= v->env >> 1;
        if(v->env < (1 << 18)) { v->env = 0; v->stage = 0; v->active = 0; }
        break;
    }
    return v->env >> 9;
}

/* one control tick of ENV 2 of voice i: 0 for DLY, 1.0 for HOLD (at 100: as long as the key is held), then an exponential fall
 * at the rate CRV picks from the decay table (as a DEC would). Returns Q15 (0..32767). */
static int32_t env2_tick(track_t *t, uint32_t i, const voice_t *v)
{
    e2_t *e = &t->e2[i];
    const int16_t *p = t->p;
    if(e->stage == 0) {
        if(e->cnt) { e->cnt--; return 0; }
        e->stage = 1;
        e->cnt = e2_blocks(p[P_E2_HOLD]);
    }
    if(e->stage == 1) {
        if(p[P_E2_HOLD] >= 100 ? v->gate : e->cnt) {
            if(p[P_E2_HOLD] < 100) e->cnt--;
            return 32767;
        }
        e->stage = 2;
        e->lvl = 1 << 24;
    }
    if(e->stage == 2) {
        e->lvl -= mulq16(e->lvl, ENV_EXP[p[P_E2_CRV] & 127]);
        if(e->lvl < (1 << 12)) { e->lvl = 0; e->stage = 3; }
        return e->lvl >> 9;
    }
    return 0;
}

/* the track LFO, one tick a block: SIN TRI SAW SQR S&H (a new random value as each cycle begins), FADE as a ramp in */
static int32_t lfo_wave(const track_t *t, uint32_t ph)
{
    switch(t->p[P_LWAVE]) {
    case 1: return osc_tri(ph);
    case 2: return (int32_t)(ph >> 16) - 32768;
    case 3: return ph < 0x80000000u ? 32767 : -32767;
    case 4: return (int32_t)(t->lfo_rnd >> 16) - 32768;
    default: return osc_sine(ph);
    }
}
static void lfo_tick(track_t *t)
{
    uint32_t old = t->lfo_ph;
    t->lfo_ph += LFO_INC[t->p[P_LRATE] & 127];
    if(t->lfo_ph < old) {                               /* a cycle ends: the next S&H value */
        uint32_t s = t->lfo_rnd ? t->lfo_rnd : 0x9E3779B9u;
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        t->lfo_rnd = s;
    }
    t->lfo_val = lfo_wave(t, t->lfo_ph);
    if(t->lfo_fade < 32767) {
        int32_t step = (int32_t)(ENV_LIN[t->p[P_LFADE] & 127] >> 9);
        t->lfo_fade = t->p[P_LFADE] ? clamp(t->lfo_fade + (step ? step : 1), 0, 32767) : 32767;
    }
}

#define XF_BLOCKS 4u                                    /* an engine switch fades the old voices over 4 blocks */

/* one block of a synth track into out (cleared here): the voices of its engine. Returns the voices rendered. */
static uint32_t track_block(KAudio *a, int ti, int32_t *out)
{
    track_t *t = &trk[ti];
    const int16_t *tp = a->tp[ti];
    const uint32_t want = a->eng_req[ti];
    uint32_t i, nr = 0, fade, any = 0, posted = 0;
    int16_t pe_new[K_ENGINE_PARAMS];
    for(i = 0; i < CTL; i++) out[i] = 0;
    for(i = 0; i < NVOICE; i++) any |= t->v[i].active;
    /* the engine switch (voice.c engine_block): sounding voices fade out on the old engine, then the new one starts */
    if(t->xf_on && !t->xf) {
        for(i = 0; i < NVOICE; i++) { voice_t *v = &t->v[i]; v->active = v->gate = 0; v->stage = 0; v->env = v->env_out = 0; }
        engine_take(t, ti, (int)want);
        t->xf_on = 0;
        any = 0;
    } else if(!t->xf_on && t->engine != want) {
        if(any) { t->xf_on = 1; t->xf = XF_BLOCKS; }
        else engine_take(t, ti, (int)want);
    }
    fade = t->xf_on;
    for(i = 0; i < P_E0; i++) t->p[i] = tp[i];
    for(i = P_E19 + 1u; i < P_COUNT; i++) t->p[i] = tp[i];
    if(fade) {                                          /* the old engine reads its own values (an index into its tables) */
        for(i = 0; i < K_ENGINE_PARAMS; i++) { pe_new[i] = tpe(a, ti, i); t->p[P_E0 + i] = t->pe_old[i]; }
    } else if(a->ov_mask[ti]) {                         /* (a step's locks over the track's values) */
        for(i = 0; i < K_ENGINE_PARAMS; i++) t->p[P_E0 + i] = t->pe_old[i] = tpe(a, ti, i);
        if (k_engine_uid(a->sound[ti]) == K_UID('K', 'F', 'M', '6')) {   /* the operator OP selects: RATIO LEVL ATK REL */
            const int op = bound(t->p[P_E3], 1, 6) - 1;
            for (i = 0; i < 4; i++) if (a->ov_mask[ti] >> (4 + i) & 1u) fm6_opv[ti][op][i] = t->p[P_E0 + 4 + i];
        }
    } else {
        for(i = 0; i < K_ENGINE_PARAMS; i++) t->p[P_E0 + i] = t->pe_old[i] = tp[P_E0 + i];
    }
    lfo_tick(t);                                        /* (also with no voice: its phase runs on, as Felucca's) */
    {   /* LFO 2: SYNC Off uses RATE; else one cycle a note value of the tempo */
        const int sync = a->lfo2[ti][2];
        uint32_t inc, old = t->lfo2_ph;
        if (sync <= 0) inc = LFO_INC[a->lfo2[ti][0] & 127];
        else {
            static const uint8_t BEAT16[10] = {16, 8, 4, 2, 3, 1, 32, 64, 128, 255};   /* sixteenths of a beat, roughly: 1/4 .. 4 bars; 16T is under a sixteenth */
            const uint32_t bpm = (uint32_t)bound(a->bpm, 40, 240);
            const uint32_t six = BEAT16[sync - 1 < 10 ? sync - 1 : 0];
            inc = six ? (uint32_t)(((uint64_t)bpm * six * 65536ull) / (60u * 4u * (K_AUDIO_FS / CTL))) : LFO_INC[60];
            if (sync == 6) inc = inc / 2u ? inc / 2u : 1u;   /* 16T */
        }
        t->lfo2_ph += inc;
        if (t->lfo2_ph < old) { uint32_t s = t->lfo2_rnd ? t->lfo2_rnd : 0xA341316Cu; s ^= s << 13; s ^= s >> 17; s ^= s << 5; t->lfo2_rnd = s; }
        { const uint32_t ph = t->lfo2_ph; const int w = a->lfo2[ti][1];
          t->lfo2_val = w == 1 ? osc_tri(ph) : w == 2 ? (int32_t)(ph >> 16) - 32768 : w == 3 ? (ph < 0x80000000u ? 32767 : -32767) : w == 4 ? (int32_t)(t->lfo2_rnd >> 16) - 32768 : osc_sine(ph); }
        if (t->lfo2_fade < 32767) { int32_t step = (int32_t)(ENV_LIN[a->lfo2[ti][3] & 127] >> 9); t->lfo2_fade = a->lfo2[ti][3] ? clamp(t->lfo2_fade + (step ? step : 1), 0, 32767) : 32767; }
    }
    if(any && dsp_of(t->engine)) {
        const engine_t *e = dsp_of(t->engine);
        const int phase = e == &ENG_KPHASE;
        const int16_t *p = t->p;
        const int32_t lfo = mulq15(t->lfo_val, t->lfo_fade);
        int32_t lamp = lfo;   /* (AMP's: a step of the saw, the square or S&H eased, a quarter of the way a block, ~6 ms to 90 %: in one
                               * block it clicked, -30 dB over 3 kHz of a sine at full depth, now -40; the sine and triangle as they are) */
        const int lanes = fade ? 0 : k_plugin_lane_params(t->engine);   /* an outside drum: each voice its lane's values */
        if(e->block) e->block(t);
        if(p[P_LD_AMP] && p[P_LWAVE] >= 2) { t->lfo_amp += (lfo - t->lfo_amp) >> 2; lamp = t->lfo_amp; } else t->lfo_amp = lfo;
        for(i = 0; i < NVOICE; i++) {
            voice_t *v = &t->v[i];
            vmod_t m;
            int32_t env, pitch, e2, e2raw;
            if(!v->active) continue;
            if(lanes) lane_vals(a, t, ti, t->lane[i] % K_LANES, lanes);
            env = env_tick(t, v);
            e2raw = phase ? 0 : env2_tick(t, i, v);
            e2 = phase ? 0 : (e2raw * p[P_E2_AMT]) >> 6; /* PHASE uses those fields for DCW ADSR */
            if(e->amp) env = e->amp(t, v, env);          /* the engine's own amplitude curve (LOFI's steps) */
            m.envq15 = env;
            m.amp1 = mulq15(env, (int32_t)v->vel * 258);
            if(p[P_LD_AMP])                              /* LFO to the amplitude: a tremolo, unipolar; the sign flips its phase */
                m.amp1 = mulq15(m.amp1, 32767 - mulq15(bound(abs(p[P_LD_AMP]) * 512, 0, 32767),
                                                      p[P_LD_AMP] > 0 ? (lamp + 32768) >> 1 : 32767 - ((lamp + 32768) >> 1)));
            if(p[P_ED2_AMP] && p[P_E2_AMT])              /* ENV 2 to the amplitude: it opens it (+) or ducks it (-); AMT sets how far */
                m.amp1 = mulq15(m.amp1, 32767 - mulq15(mulq15(bound(abs(p[P_E2_AMT]) * 512, 0, 32767), bound(abs(p[P_ED2_AMP]) * 512, 0, 32767)),
                                                      p[P_ED2_AMP] > 0 ? 32767 - e2raw : e2raw));
            if(fade) m.amp1 = (m.amp1 * (int32_t)(t->xf - 1u)) >> 2;      /* linear to 0 over the fade (XF_BLOCKS 4) */
            m.amp0 = v->env_out;
            v->env_out = m.amp1;
            if(!env && !m.amp0 && v->stage == 2 && !e->sampled) continue;   /* held at a silent sustain */
            if (a->vglide[ti] && v->pitch_cur != v->pitch16) {   /* Glide: toward the note, faster when Glide is low */
                const int32_t d = v->pitch16 - v->pitch_cur, step = 1 + (127 - a->vglide[ti]) / 8;
                v->pitch_cur += d > step ? step : d < -step ? -step : d;
            } else v->pitch_cur = v->pitch16;
            pitch = v->pitch_cur + a->tune16 + (a->bend[ti] >> 8) + ((a->lv.tmask >> ti & 1u) ? a->lv.bend16 : 0) + ((lfo * p[P_LD_PIT] * 3) >> 15) + ((m.envq15 * p[P_ED_PIT] * 3) >> 15)
                    + ((e2 * p[P_ED_PIT] * 3) >> 15);
            m.pitch16 = clamp(pitch, 0, 2047);
            m.inc = pitch_inc((uint32_t)m.pitch16);
            m.fine = v->fine + a->tune_fine + (((a->bend[ti] & 255) * 15) >> 8);   /* (the bend under 1/16 semitone: 14.81 a 1/16) */
            if(m.fine) m.inc += (uint32_t)((int32_t)(m.inc >> 12) * m.fine);
            m.cutoff = ((lfo * p[P_LD_FLT]) >> 7) +
                       (phase ? 0 : ((m.envq15 * p[P_ED_FLT]) >> 7) + ((e2 * p[P_ED_FLT]) >> 7));
            /* PHASE's DCW ADSR is evaluated separately in eng_kphase.c,
             * so the DCA envelope does not accidentally bend the waveform. */
            if(v->vel > 100) m.cutoff += (m.envq15 * (((int32_t)v->vel - 100) * 8 / 9)) >> 7;   /* the accent opens the filter with the env, more
                                                 * the harder over 100 (127: 24, as it was; one step at 111 was a jump in brightness) */
            m.shape = (64 << 8) + ((lfo * p[P_LD_SHP]) >> 7) + ((m.envq15 * p[P_ED_SHP]) >> 7) + ((e2 * p[P_ED_SHP]) >> 7);
            {   /* LFO 2 and the matrix, added to the fixed routings */
                const int32_t l2 = mulq15(t->lfo2_val, t->lfo2_fade);
                int slot, pit = (l2 * a->lfo2[ti][4] * 3) >> 15;
                m.cutoff += (l2 * a->lfo2[ti][5]) >> 7; m.shape += (l2 * a->lfo2[ti][6]) >> 7;
                if (a->lfo2[ti][7]) m.amp1 = mulq15(m.amp1, 32767 - mulq15(bound(abs(a->lfo2[ti][7]) * 512, 0, 32767), a->lfo2[ti][7] > 0 ? (l2 + 32768) >> 1 : 32767 - ((l2 + 32768) >> 1)));
                for (slot = 0; slot < 4; slot++) {
                    const int src = a->mxslot[ti][slot * 3], dst = a->mxslot[ti][slot * 3 + 1], amt = a->mxslot[ti][slot * 3 + 2];
                    int32_t sv = 0;
                    if (!src || !dst || !amt) continue;
                    if (src == 1) sv = lfo; else if (src == 2) sv = l2; else if (src == 3) sv = m.envq15;
                    else if (src == 4) sv = (int32_t)v->mvel * 258; else if (src == 5) sv = ((int)v->note - 60) * 512;
                    else sv = v->mrnd;
                    if (sv > 32767) sv = 32767; if (sv < -32768) sv = -32768;
                    if (dst == 1) pit += (sv * amt * 3) >> 15;
                    else if (dst == 2) m.cutoff += (sv * amt) >> 7;
                    else if (dst == 3) m.shape += (sv * amt) >> 7;
                    else if (dst == 4) m.amp1 = mulq15(m.amp1, 32767 - mulq15(bound(abs(amt) * 512, 0, 32767), amt > 0 ? 32767 - ((sv + 32768) >> 1) : (sv + 32768) >> 1));
                }
                if (pit) { m.pitch16 = clamp(m.pitch16 + pit, 0, 2047); m.inc = pitch_inc((uint32_t)m.pitch16); }
            }
            e->render(t, v, out, CTL, &m);
            nr++;
        }
        for(i = 0; i < (uint32_t)lanes; i++) t->p[P_E0 + i] = tpe(a, ti, i);   /* (lane 1's again: the post hook's) */
    }
    /* the engine's post stage (interface 1.5): once a block on the sum of its voices, never per voice; also with no voice while
     * it still sounds (its tail; a chorus that keeps its phase), so the track is not quiet meanwhile (track_quiet) */
    {
        const engine_t *pe = dsp_of(t->engine);
        if(pe && pe->post && (nr || t->post_live)) { t->post_live = pe->post(t, out, CTL) != 0; posted = 1; }
    }
    if(nr || posted) {   /* the engines brought to one loudness: a three-note chord at their defaults, ~-16 dB RMS as ANALOG, PHASE, ORGAN
                * (measured 2026-11-06: TRIO -20.8, LOFI -23.3, FM2 -12.5; FM2 cut only 1 dB; FORMANT 2026-11-26: a C4 -27.6 dB RMS against
                * the others' -17.4 .. -21.0, +7 dB; RETRO and TRIO 2026-11-26: a voice's peak at the defaults -5.4 and -5.5 dBFS at MASTER
                * unity, brought to -8, -2.6 and -2.5 dB, for headroom; ORGAN -2.5 dB with them, its sustain's peak -5.5 -> -8, its RMS
                * with theirs: its attack, the percussion and the click, stays 3 dB over). A plugin sets its own loudness */
        const uint32_t u = k_engine_uid(t->engine);
        const int32_t g = u == K_UID('K','A','N','L') ? 3035 : u == K_UID('K','T','R','I') ? 5174 : u == K_UID('K','O','G','N') ? 3072 :
                          u == K_UID('K','L','O','F') ? 9200 :
                          u == K_UID('K','F','M','2') ? 3600 : u == K_UID('K','F','M','T') ? 9180 : 4096;   /* Q12 (FM2: its presets, their index falling, are darker than its defaults) */
        if(g != 4096) for(i = 0; i < CTL; i++) out[i] = mulsh_32(out[i], (uint32_t)g, 12);   /* (g < 2^14, |out| < 2^28: exact) */
    }
    if(t->tail_left) engine_tail(t, out);   /* (the engine the track left: its post stage rings out, faded) */
    if(fade) {
        for(i = 0; i < K_ENGINE_PARAMS; i++) t->p[P_E0 + i] = pe_new[i];
        t->xf--;
    }
    return nr;
}

#include "drum_kreisel.c"   /* the drum voices: a lane's piece */

/* ------------------------------------------------------------ the mix --- */
/* the master's DC blocker: the DC is followed as a sum (4096 x the DC, in 64 bits: nothing lost to rounding), moving 1/4096 of
 * the way to the sample each sample: a one-pole high-pass at ~1.7 Hz. Adds and shifts only (no multiply: the FM-1's erratum). */
static inline int32_t dc_block(int32_t x, int64_t *acc)
{
    *acc += x - (int32_t)(*acc >> 12);
    return x - (int32_t)(*acc >> 12);
}

/* the metronome (2026-11-12): a click on each beat, the bar's first higher and louder; a sine that falls in ~20 ms, mixed in before
 * the master (its level follows MASTER), never sent to MIDI out */
static void click_on(KAudio *a, int accent)   /* (the settings' Sound: Beep a sine G6 / C6 ~20 ms; Click a noise burst ~3 ms; Wood a sine
                                              * two octaves up, ~6 ms) */
{
    static const uint16_t HZ[3][2] = {{1047, 1568}, {0, 0}, {2093, 3136}};
    const int k = a->click_kind < 3 ? a->click_kind : 0;
    a->click_ph = 0;
    a->click_inc = HZ[k][0] ? (uint32_t)(((uint64_t)HZ[k][accent ? 1 : 0] << 32) / a->rate) : 0;
    a->click_env = (k == 1 ? (accent ? 16000 : 10000) : accent ? 12000 : 7000);
}
static void click_mix(KAudio *a, int32_t *l, int32_t *r)
{
    uint32_t i;
    for(i = 0; i < CTL && a->click_env; i++) {
        int32_t s;
        if(a->click_kind == 1) { a->click_ph = a->click_ph * 1664525u + 1013904223u; s = ((int32_t)(a->click_ph >> 16) - 32768) * a->click_env >> 15; }   /* (Click: noise) */
        else { s = (sine_i(a->click_ph) * a->click_env) >> 15; a->click_ph += a->click_inc; }
        a->click_env -= (a->click_env >> (a->click_kind == 0 ? 8 : a->click_kind == 1 ? 5 : 6)) + 1;   /* (Beep ~20 ms, Click ~3, Wood ~6) */
        if(a->click_env < 64) a->click_env = 0;
        l[i] += s * (1 << 9); r[i] += s * (1 << 9);   /* (Q24) */
    }
}

/* the master limiter (2026-11-12), on the block as it leaves (Q24: full scale 32767 << 9), both sides by one gain. Below its ceiling
 * (-1 dBFS) it does nothing: the samples go through as they are. A block that would pass it takes the gain that brings its peak
 * to the ceiling (one divide a block, none a sample): the gain glides there from where it was (over 8 samples), and a sample that
 * the glide leaves over the ceiling is held at the ceiling (a few samples, by a little): fast, no delay. (It once took the block's
 * gain at once there: a step in the whole wave's level, heard as a click when a chord came in loud.) Then it
 * comes back up, 1/128 of the way a block (~90 ms). Its reduction is kept (0: none, as k_audio_init leaves it). */
#define LIM_CEIL15 29204   /* -1 dBFS, Q15 */
#define LIM_CEIL (LIM_CEIL15 << 9)   /* the same, Q24 */
static void limit_block(KAudio *a, int32_t *l, int32_t *r)
{
    const int32_t g0 = 65536 - (int32_t)a->lim_red;
    int32_t g1, peak = 0;
    uint32_t i;
    for(i = 0; i < CTL; i++) {
        const int32_t x = l[i] < 0 ? -l[i] : l[i], y = r[i] < 0 ? -r[i] : r[i];
        if(x > peak) peak = x;
        if(y > peak) peak = y;
    }
    {   /* two followers of the gain the peaks need (2026-11-26: a held six-note chord swung 6 dB, riding its beats): a fast one
         * (each block's need at once, back in ~90 ms, as before) and a slow one that follows the fast (down in ~90 ms, back up in
         * ~1.5 s); the gain is the lower. A hit takes the fast one alone (back as before, the slow one hardly moved); a held
         * chord sits near the slow one, its beats' peaks caught by the fast */
        int32_t gf = (65536 - (int32_t)a->lim_fast), gs = 65536 - (int32_t)a->lim_slow;
        gf += (65536 - gf + 127) >> 7;
        if(peak > LIM_CEIL) {
            const int32_t gt = (int32_t)(((uint32_t)LIM_CEIL15 << 16) / (uint32_t)((peak >> 9) + 1));   /* (peak gt <= the ceiling << 16: a 32-bit divide) */
            if(gt < gf) gf = gt;
        }
        gs += gf < gs ? -((gs - gf + 127) >> 7) : (gf - gs + 2047) >> 11;
        a->lim_fast = (uint32_t)(65536 - gf); a->lim_slow = (uint32_t)(65536 - gs);
        g1 = gf < gs ? gf : gs;
    }
    if(g0 == 65536 && g1 == 65536) return;   /* (no reduction: untouched) */
    for(i = 0; i < CTL; i++) {
        const int32_t g = g1 >= g0 ? g0 + (((g1 - g0) * (int32_t)(i + 1)) >> 5)   /* (CTL 32: coming back, over the block) */
                        : i < 8 ? g0 + (((g1 - g0) * (int32_t)(i + 1)) >> 3) : g1;   /* (going down: over 8 samples) */
        const int32_t yl = mulsh_32(l[i], (uint32_t)g, 16), yr = mulsh_32(r[i], (uint32_t)g, 16);   /* (g <= 2^16, |l| <= 2^30: exact) */
        l[i] = yl > LIM_CEIL ? LIM_CEIL : yl < -LIM_CEIL ? -LIM_CEIL : yl;
        r[i] = yr > LIM_CEIL ? LIM_CEIL : yr < -LIM_CEIL ? -LIM_CEIL : yr;
    }
    a->lim_red = (uint32_t)(65536 - g1);
}
_Static_assert(CTL == 32, "limit_block's glide: >> 5");

/* a track's sample (Q15 scale, a loud chord to ~2^18) times its gain (Q12, to ~2^13), in Q24 (full scale 32767 << 9) without
 * 64 bits: the top in one product, the two low bits (once dropped: 14-bit steps at unity) in another */
static inline int32_t gain_q24(int32_t x, int32_t g)
{
    return (((x >> 2) * g) >> 1) + (((x & 3) * g) >> 3);
}

/* the block to the output's Q22 word, TPDF dither (two 2-bit uniform values, their difference: -3/4 .. 3/4 of the output's step)
 * and rounding; deterministic (KAudio.dith). A side whose block stays under one output step takes none: it rounds to silence (a
 * tail's last residue, the DC blocker's, ends in digital silence, as before) */
static void out_q22(KAudio *a, const int32_t *l, const int32_t *r)
{
    uint32_t i, al = 0, ar = 0, s = a->dith;
    for(i = 0; i < CTL; i++) { al |= (uint32_t)(l[i] + 3) > 6u; ar |= (uint32_t)(r[i] + 3) > 6u; }   /* (a side under one output step: none) */
    for(i = 0; i < CTL; i++) {
        int32_t dl = 0, dr = 0, yl, yr;
        if(al | ar) {   /* (each side only when it sounds: a side panned away stays silent) */
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            if(al) dl = (int32_t)(s & 3u) - (int32_t)(s >> 2 & 3u);
            if(ar) dr = (int32_t)(s >> 4 & 3u) - (int32_t)(s >> 6 & 3u);
        }
        yl = (l[i] + dl + 2) >> 2;
        yr = (r[i] + dr + 2) >> 2;
        a->bl[i] = clamp(yl, -(LIM_CEIL15 << 7), LIM_CEIL15 << 7);   /* (the limiter's ceiling, kept past the rounding and dither) */
        a->br[i] = clamp(yr, -(LIM_CEIL15 << 7), LIM_CEIL15 << 7);
    }
    a->dith = s;
}

/* a track with nothing to render this block: no voice, no engine switch fading, no drum hit or tail of its own, no insert (whose
 * tail could ring), no post stage still sounding (an engine's chorus, its tail). mix_block then only keeps its values and its LFO running, as the full path
 * would leave them: the same state, bit for bit, without clearing and scanning its silent buffers (the idle cost). Its inserts may
 * sound on: only when they are all asleep (k_fx_track_asleep) is it quiet, and they take their idle step */
static int track_quiet(const KAudio *a, int t, uint32_t any)
{
    int k;
    if(any || trk[t].xf_on || trk[t].post_live || trk[t].tail_left || (k_fx_track_active((unsigned)t) && !k_fx_track_asleep((unsigned)t))) return 0;
    for(k = 0; k < K_DRUM_POOL; k++) if(a->drum[k].active && a->drum[k].track == t) return 0;
    if(d_pool == a->drum) for(k = 0; k < K_DRUM_POOL; k++) if(d_tn[k] && d_tt[k] == t) return 0;
    return 1;
}
static void track_idle(KAudio *a, int t)   /* (track_quiet's track: what track_block, or the drum path, leaves) */
{
    track_t *tr = &trk[t];
    const int16_t *tp = a->tp[t];
    uint32_t i;
    if(is_drum(a->sound[t])) {
        tr->p[P_LRATE] = tp[P_LRATE]; tr->p[P_LWAVE] = tp[P_LWAVE]; tr->p[P_LFADE] = tp[P_LFADE];
    } else {
        if(tr->engine != a->eng_req[t]) engine_take(tr, t, (int)a->eng_req[t]);   /* (no voice: the switch is at once) */
        for(i = 0; i < P_E0; i++) tr->p[i] = tp[i];
        for(i = P_E19 + 1u; i < P_COUNT; i++) tr->p[i] = tp[i];
        for(i = 0; i < K_ENGINE_PARAMS; i++) tr->p[P_E0 + i] = tr->pe_old[i] = tp[P_E0 + i];
    }
    lfo_tick(tr);
    if(k_fx_track_active((unsigned)t)) k_fx_idle_track((unsigned)t, CTL);   /* (asleep: their LFOs and write places on) */
    a->voices[t] = 0;
    { static const int32_t Z[CTL]; home_take(t, Z, CTL); if(t == scope_t) scope_take(Z, CTL); }
}

static void smooth_tick(KAudio *a);
static void mix_block(KAudio *a)
{
    int32_t sl[CTL], sr[CTL], b[CTL], bus[2][CTL], ll[CTL], lr[CTL];
    uint32_t i;
    int t, k, mixed = 0;
    const int bus_on[2] = {k_fx_bus_active(0), k_fx_bus_active(1)};
    for(i = 0; i < CTL; i++) sl[i] = sr[i] = bus[0][i] = bus[1][i] = 0;
    smooth_tick(a);
    k_live_begin(&a->lv);   /* Live FX: the tracks it acts on summed apart this block (ll, lr), or not at all (as before) */
    if(a->lv.routed) for(i = 0; i < CTL; i++) ll[i] = lr[i] = 0;
    k_live_tick(&a->lv, a->frame, a->playing && !a->chain_end, CTL);
    if((a->lv.on >> LFX_STOP & 1u) && !a->lv.stop_on) a->lv.stop_frame = a->frame;   /* (Stop begun: its beat from here) */
    a->lv.stop_on = (uint8_t)(a->lv.on >> LFX_STOP & 1u);
    if(a->lv.on >> LFX_STOP & 1u) {   /* Stop: the pitch falls two octaves over a beat (the tracks acted on) */
        const uint64_t beat = (uint64_t)(a->lv.step_dur > 0 ? a->lv.step_dur : 5512) * 4u, e = a->frame - a->lv.stop_frame;
        const int32_t p16 = e >= beat ? 65536 : (int32_t)((e << 16) / beat);
        a->lv.bend16 = -(k_mulsh(p16, p16, 16) * 384 >> 16);
    } else a->lv.bend16 = 0;
    /* releases: sequenced notes at their time */
    for(t = 0; t < K_TRACKS; t++) {
        track_t *tr = &trk[t];
        for(k = 0; k < NVOICE; k++) {
            voice_t *v = &tr->v[k];
            if(v->active && v->gate && a->frame >= a->rel_at[t][k]) { v->gate = 0; v->stage = 3; mo_arp_off(a, t, (int)k); }
        }
    }
    for(t = 0; t < K_TRACKS; t++) {
        uint32_t nr = 0, any = 0;
        int32_t dl[CTL], dr[CTL];
        for(k = 0; k < NVOICE; k++) any |= trk[t].v[k].active;
        if(track_quiet(a, t, any)) { track_idle(a, t); continue; }
        /* a synth track renders (and switches engines) always; a drum track only the synth voices left from before it was one */
        if(any || !is_drum(a->sound[t])) nr = track_block(a, t, b);
        else {   /* a drum track: its LFO runs on (a hit takes its value, drum_on) */
            for(i = 0; i < CTL; i++) b[i] = 0;
            trk[t].p[P_LRATE] = a->tp[t][P_LRATE]; trk[t].p[P_LWAVE] = a->tp[t][P_LWAVE]; trk[t].p[P_LFADE] = a->tp[t][P_LFADE];
            lfo_tick(&trk[t]);
        }
        {   /* its drum lanes (also left from before a switch to a synth). With no insert on the track each lane is panned on its
             * own (PAN); an insert takes the track as one mono signal, so then the lanes are summed and only the track's pan holds */
            const int split = !k_fx_track_active((unsigned)t);
            for(i = 0; i < CTL; i++) dl[i] = dr[i] = 0;
            for(k = 0; k < K_DRUM_POOL; k++) {
                KDrumVoice *v = &a->drum[k];
                if(!v->active || v->track != t) continue;
                if(!split || (v->pan_l == 4096 && v->pan_r == 4096)) { nr += (uint32_t)drum_block(v, b); continue; }
                {
                    int32_t one[CTL];
                    const int32_t pl = v->pan_l, pr = v->pan_r;
                    for(i = 0; i < CTL; i++) one[i] = 0;
                    nr += (uint32_t)drum_block(v, one);
                    for(i = 0; i < CTL; i++) { dl[i] += (one[i] * pl) >> 12; dr[i] += (one[i] * pr) >> 12; }
                }
            }
            nr += (uint32_t)drum_tails(a, t, b);   /* (a stolen hit's last bit falling away, on its own track) */
        }
        a->voices[t] = (uint8_t)(nr > 255 ? 255 : nr);
        k_fx_process_track((unsigned)t, b, CTL); /* per-track inserts, before fader/pan */
        if(t == scope_t) scope_take(b, CTL);
        home_take(t, b, CTL);
        if(!nr) {
            for(i = 0; i < CTL; i++) if(b[i]) { nr = 1; break; } /* FX tails may outlive notes */
        }
        if(!nr) continue;
        mixed = 1;
        {
            int32_t *ol = (a->lv.routed && (a->lv.tmask >> t & 1u)) ? ll : sl, *orr = ol == ll ? lr : sr;   /* (Live FX's tracks: apart) */
            int32_t gl = a->ov_gain[t] ? a->ov_gl[t] : a->gain_l[t], gr = a->ov_gain[t] ? a->ov_gr[t] : a->gain_r[t], bl, br;   /* (a step's level or pan: its own) */
            if(k_fx_track_balance((unsigned)t, &bl, &br)) { gl = (gl * bl) >> 12; gr = (gr * br) >> 12; }   /* GAIN's PAN (after the inserts, before the track's own) */
            {   int32_t pk = a->pk_trk[t];   /* (the track's peak after its fader, for the mixer's meter: two compares a sample) */
                const int32_t cl = a->gcur_l[t] < 0 ? gl : a->gcur_l[t], cr = a->gcur_r[t] < 0 ? gr : a->gcur_r[t];
                pk <<= 9;   /* (Q24 while it is followed) */
                if(cl == gl && cr == gr) {
                    for(i = 0; i < CTL; i++) {   /* (dl, dr: the panned lanes, 0 but on a drum track) */
                        const int32_t yl = gain_q24(b[i] + dl[i], gl), yr = gain_q24(b[i] + dr[i], gr);
                        ol[i] += yl; orr[i] += yr;
                        if(yl > pk) pk = yl; else if(-yl > pk) pk = -yl;
                        if(yr > pk) pk = yr; else if(-yr > pk) pk = -yr;
                    }
                } else {   /* the fader or the pan moved: the gains ramp from the last block's across this one (CTL 32), no step */
                    for(i = 0; i < CTL; i++) {
                        const int32_t g_l = cl + (((gl - cl) * (int32_t)(i + 1)) >> 5), g_r = cr + (((gr - cr) * (int32_t)(i + 1)) >> 5);
                        const int32_t yl = gain_q24(b[i] + dl[i], g_l), yr = gain_q24(b[i] + dr[i], g_r);
                        ol[i] += yl; orr[i] += yr;
                        if(yl > pk) pk = yl; else if(-yl > pk) pk = -yl;
                        if(yr > pk) pk = yr; else if(-yr > pk) pk = -yr;
                    }
                }
                a->gcur_l[t] = gl; a->gcur_r[t] = gr;
                pk >>= 9;
                a->pk_trk[t] = (uint16_t)(pk > 32767 ? 32767 : pk);
                if(t < 4 && a->lv.pk[t] < a->pk_trk[t]) a->lv.pk[t] = a->pk_trk[t];   /* (Live FX's waveform) */
            }
            for(k = 0; k < 2; k++) if(bus_on[k] && a->send_q12[t][k]) {   /* the sends: after the fader, before the pan */
                const int32_t gs = k_mulsh(a->ov_gain[t] ? a->ov_gm[t] : a->gain_m[t], a->send_q12[t][k], 12);
                for(i = 0; i < CTL; i++) bus[k][i] += k_mulsh(b[i] + ((dl[i] + dr[i]) >> 1), gs, 12);
            }
        }
    }
    if(a->lv.routed || a->lv.busy) k_live_block(&a->lv, ll, lr, sl, sr, bus[0], bus_on[0], a->frame, a->playing && !a->chain_end, CTL);
    for(k = 0; k < 2; k++) if(bus_on[k]) {   /* the buses (bus 1 a reverb, bus 2 a delay: kreisel_fx.c): the effect, its TONE (a
                                              * one-pole low-pass), its RTN into both sides (the reverb: a side each) */
        int32_t lp = a->bus_lp[k], rb[CTL];
        uint32_t in_any = 0;
        const int32_t kt = a->bus_tone_q15[k], rt = a->bus_ret_q12[k];
        for(i = 0; i < CTL; i++) in_any |= (uint32_t)bus[k][i];
        if(k_fx_bus_stereo((unsigned)k)) {   /* the reverb: its TONE before it (a linear room: the same sound as after, on one
                                              * side instead of two), RTN on each side (|y| <= 2^18, rt <= 2^13: in pieces) */
            for(i = 0; i < CTL; i++) { lp += k_mulsh(bus[k][i] * (1 << 9) - lp, kt, 15); bus[k][i] = (lp + 256) >> 9; }
            if(k_fx_process_bus((unsigned)k, bus[k], rb, CTL))
                for(i = 0; i < CTL; i++) { sl[i] += ((bus[k][i] >> 1) * rt) >> 2; sr[i] += ((rb[i] >> 1) * rt) >> 2; }
        } else {
            k_fx_process_bus((unsigned)k, bus[k], 0, CTL);
            in_any = 0;
            for(i = 0; i < CTL; i++) {   /* (the low-pass in Q24: its fraction kept) */
                int32_t y;
                in_any |= (uint32_t)bus[k][i];   /* (what the low-pass is given: the effect's output) */
                lp += k_mulsh(bus[k][i] * (1 << 9) - lp, kt, 15);
                y = k_mulsh(lp, rt, 12);
                sl[i] += y; sr[i] += y;
            }
        }
        if(!in_any && lp > -512 && lp < 512) lp = 0;   /* (under one step and nothing coming: rest, not a -1 held for ever,
                                                        * which kept the reverb fed and the master awake) */
        a->bus_lp[k] = lp;
    }
    if(!mixed && !a->lv.busy && (!bus_on[0] || (k_fx_bus_asleep(0) && !a->bus_lp[0])) && (!bus_on[1] || (k_fx_bus_asleep(1) && !a->bus_lp[1])) && !a->click_env && !a->lim_red && a->dc[0] >= 0 && a->dc[0] < 4096 && a->dc[1] >= 0 && a->dc[1] < 4096) {
        /* nothing mixed, the DC blocker's sum under a step (its output 0, the sum kept) and the limiter at rest: the master
         * section would give zeros and change nothing (no dither on silence, the meters at 0). A bus asleep with its TONE's
         * low-pass at 0 gives zeros too: its effect takes its idle step. The block is silence */
        for(k = 0; k < 2; k++) if(bus_on[k]) k_fx_idle_bus((unsigned)k, CTL);
        a->mcur = a->master_out ? 4096 : a->master_q12;
        memset(a->bl, 0, sizeof a->bl);
        memset(a->br, 0, sizeof a->br);
        return;
    }
    click_mix(a, sl, sr);
    {
        const int32_t mg = a->master_out ? 4096 : a->master_q12;   /* (MASTER outside: the platform's, k_audio_master_outside) */
        const int32_t mc = a->mcur < 0 ? mg : a->mcur;   /* (MASTER moved: it ramps across the block, as the faders) */
        a->mcur = mg;
        for(i = 0; i < CTL; i++) {
            const int32_t g = mc == mg ? mg : mc + (((mg - mc) * (int32_t)(i + 1)) >> 5);
            /* (as the 64-bit product, exact: g < 4096 in pieces, 4096 itself the sum as it is, which may pass 2^30) */
            int32_t l = g == 4096 ? sl[i] : mulsh_32(sl[i], (uint32_t)g, 12), r = g == 4096 ? sr[i] : mulsh_32(sr[i], (uint32_t)g, 12);
            l = l > (1 << 30) ? (1 << 30) : l < -(1 << 30) ? -(1 << 30) : l;   /* (a bound for the DC sum and the limiter, which */
            r = r > (1 << 30) ? (1 << 30) : r < -(1 << 30) ? -(1 << 30) : r;   /*  takes it from there: 64 x full scale, Q24) */
            sl[i] = dc_block(l, &a->dc[0]);
            sr[i] = dc_block(r, &a->dc[1]);
        }
        limit_block(a, sl, sr);
        out_q22(a, sl, sr);
        if(a->lv.spec_req) k_live_spectrum(&a->lv, a->bl, a->br, CTL);   /* (a Live page up: its spectrum) */
        for(i = 0; i < CTL; i++) {   /* (the meters in Q15, as they were) */
            const int32_t ml = (a->bl[i] < 0 ? -a->bl[i] : a->bl[i]) >> 7, mr = (a->br[i] < 0 ? -a->br[i] : a->br[i]) >> 7;
            if(ml > (int)a->pk_out[0]) a->pk_out[0] = (uint16_t)ml;
            if(mr > (int)a->pk_out[1]) a->pk_out[1] = (uint16_t)mr;
        }
    }
}

void k_audio_master_outside(KAudio *a, int on) { a->master_out = (uint8_t)(on != 0); }
int k_audio_master_q12(const KAudio *a) { return a->master_q12; }

/* a bar begins: the chain's next entry (its first bar: the one it starts on), each its bars; past its end, again from the first
 * (Loop) or the end (nothing more is played; k_audio_song_follow stops the transport). Else a scene launched, every track together */
static void song_bar(KAudio *a)
{
    int t;
    a->bar_n++;
    if(a->chain_on && !a->chain_end) {
        if(a->chain_first) a->chain_first = 0;
        else if(a->chain_left > 1) { a->chain_left--; return; }
        else if(++a->chain_pos >= K_CHAIN || !a->chain[a->chain_pos].bars) {
            if(!a->chain_loop) { a->chain_end = 1; a->chain_pos--; return; }
            a->chain_pos = 0;
        }
        chain_cells(a);
        a->scene_on = (int8_t)a->chain[a->chain_pos].scene; a->scene_from = a->bar_n; a->scene_gen++;
        return;
    }
    if(a->scene_wait && !a->chain_on) {   /* (read once: the main loop sets it) */
        const int s = a->scene_wait - 1;
        for(t = 0; t < K_TRACKS; ++t) a->play_pat[t] = a->scene_cells[t] > 3 ? 4 : a->scene_cells[t];
        a->scene_wait = 0;
        a->scene_on = (int8_t)s; a->scene_from = a->bar_n; a->scene_gen++;
    }
}
/* MIDI out of the sequencer: the render's ring, read by the main loop */
const uint8_t k_audio_gm_drum[K_LANES] = {36, 38, 42, 46, 39, 45, 50, 37};
static void mo_put(KAudio *a, int st, int d1, int d2)
{
    const uint8_t w = (uint8_t)((a->mo_w + 1) & 31);
    if(w == a->mo_r) return;   /* (full: dropped) */
    a->mo_q[a->mo_w] = (uint32_t)st | (uint32_t)d1 << 8 | (uint32_t)d2 << 16;
    a->mo_w = w;
}
static void mo_note(KAudio *a, int t, int note, int vel, int steps)   /* on now, off `steps` steps on */
{
    int i;
    if(!a->mo_on || note < 0 || note > 127) return;
    for(i = 0; i < 16; i++) if(a->mo_hold[i].left && a->mo_hold[i].t == t && a->mo_hold[i].note == note) {   /* (sounding: off first) */
        mo_put(a, 0x80 | t, note, 0); a->mo_hold[i].left = 0;
    }
    for(i = 0; i < 16 && a->mo_hold[i].left; i++) {}
    if(i == 16) return;   /* (no room for its off: not sent) */
    mo_put(a, 0x90 | t, note, vel > 127 ? 127 : vel < 1 ? 1 : vel);
    a->mo_hold[i].t = (uint8_t)t; a->mo_hold[i].note = (uint8_t)note; a->mo_hold[i].left = (uint8_t)(steps < 1 ? 1 : steps > 255 ? 255 : steps);
}
static void mo_arp_off(KAudio *a, int t, int k)   /* the arp's note of voice k, off (if one was sent) */
{
    if(a->mo_arp[t][k]) { mo_put(a, 0x80 | t, a->mo_arp[t][k] - 1, 0); a->mo_arp[t][k] = 0; }
}
static void mo_arp_on(KAudio *a, int t, int k, int note, int vel)   /* the arp played voice k: its note out */
{
    if(!a->mo_on || k < 0 || k >= (int)NVOICE || note < 0 || note > 127) return;
    mo_arp_off(a, t, k);
    mo_put(a, 0x90 | t, note, vel > 127 ? 127 : vel < 1 ? 1 : vel);
    a->mo_arp[t][k] = (uint8_t)(note + 1);
}
static void mo_steps(KAudio *a, int all)   /* a step passes (all: the transport stopped): the notes whose time is up, off */
{
    int i;
    if(all) { int t; for(t = 0; t < K_TRACKS; t++) for(i = 0; i < (int)NVOICE; i++) mo_arp_off(a, t, i); }
    for(i = 0; i < 16; i++) if(a->mo_hold[i].left && (all || !--a->mo_hold[i].left)) {
        mo_put(a, 0x80 | a->mo_hold[i].t, a->mo_hold[i].note, 0); a->mo_hold[i].left = 0;
    }
}
int k_audio_midi_pop(KAudio *a, uint8_t m[3])
{
    uint32_t v;
    if(a->mo_r == a->mo_w) return 0;
    v = a->mo_q[a->mo_r];
    a->mo_r = (uint8_t)((a->mo_r + 1) & 31);
    m[0] = (uint8_t)v; m[1] = (uint8_t)(v >> 8); m[2] = (uint8_t)(v >> 16);
    return m[0] >= 0xF8 ? 1 : 3;   /* (the clock, Start, Stop: a byte) */
}
/* the clock out: Start as the transport starts on its own tempo, a clock every 1/24 quarter from the first step (not swung: a
 * receiver swings its own), Stop as it stops, or as an external clock takes over */
static int64_t clock_q16(const KAudio *a) { return (int64_t)(k_umul(a->rate * 15u, 65536u) / (uint32_t)(a->bpm * 6)); }
static void mo_transport(KAudio *a)
{
    const int run = a->mo_on && a->playing && !a->ext && !a->chain_end && !a->count_left;
    if(run == a->mo_run) return;
    a->mo_run = (uint8_t)run;
    mo_put(a, run ? (a->mo_cont ? 0xFB : 0xFA) : 0xFC, 0, 0);   /* (Start, Continue after HOME + PLAY, Stop) */
    a->mo_clk_q16 = 0;   /* (the first clock with the first step) */
}
static void mo_clock(KAudio *a)   /* the clocks due by now */
{
    while(a->mo_run && a->mo_clk_q16 <= 0) { mo_put(a, 0xF8, 0, 0); a->mo_clk_q16 += clock_q16(a); }
}
/* ---- the step data: a step's locks in force, its hits put out on their twelfths ---- */
static const uint8_t DRUM_LANE[10] = {0, 4, K_LANE_PAN, 1, 2, 3, K_LANE_ENV + 3, K_LANE_ENV, K_LANE_ENV + 1, K_LANE_ENV + 2};   /* (kreisel_param.c) */
enum { HIT_DRUM, HIT_SDRUM, HIT_NOTE };
static void lock_off(KAudio *a, int t)
{
    a->ov_at[t] = 0xFF; a->ov_mask[t] = 0; a->ov_gain[t] = 0; a->sm_mask[t] = 0;
    memset(a->ov_lmask[t], 0, sizeof a->ov_lmask[t]);
}
/* the level, the pan: the gains from the tables (the track's own where not locked) */
static void ov_gains(KAudio *a, int t)
{
    const int f = !a->aud[t] ? 0 : (a->ov_mask[t] >> K_LOCK_LEVEL & 1u) ? a->ov_val[t][K_LOCK_LEVEL] : a->fader[t];
    const int pn = (a->ov_mask[t] >> K_LOCK_PAN & 1u) ? a->ov_val[t][K_LOCK_PAN] : a->pan[t];
    a->ov_gm[t] = a->lv_q12[bound(f, 0, 100)];
    a->ov_gl[t] = (uint16_t)(((uint32_t)a->ov_gm[t] * a->pan_c[bound(pn, 0, 100)]) >> 12);
    a->ov_gr[t] = (uint16_t)(((uint32_t)a->ov_gm[t] * a->pan_s[bound(pn, 0, 100)]) >> 12);
    a->ov_gain[t] = 1;
}
/* the motion held at step at: the latest event of each value at or before this step in this pattern. A smooth one glides to the
 * next event of its value in the pattern: this step takes the line's value at its start, and (sm_mask) slides to the next step's */
static void motion_apply(KAudio *a, int t, int at)
{
    const int sound = a->sound[t], drum = is_drum(sound), lm = sound == K_SOUND_FALLBACK ? 0 : k_plugin_lane_params(sound);
    const int pat = (at >> 4) & 3, step = at & 15;
    int i, k;
    a->sm_mask[t] = 0;
    if(!(a->motion_on >> t & 1u)) return;
    for(k = 0; k < K_LOCK_KS; ++k) {
        int best = -1, bi = -1, next = K_STEPS, ni = -1;
        for(i = 0; i < a->mo_n; ++i) {
            const KMotion *m = &a->mo[i];
            int s;
            if(m->track != t || m->k != k || ((m->at >> 4) & 3) != pat) continue;
            s = m->at & 15;
            if(s <= step) { if(s > best) { best = s; bi = i; } }
            else if(s < next) { next = s; ni = i; }
        }
        if(bi < 0) continue;
        {
            const KMotion *m = &a->mo[bi];
            const int ln = m->lane & (K_LANES - 1);
            int v = m->v, v1 = m->v;
            if((m->lane & K_MOTION_SMOOTH) && ni >= 0) {
                const int d = a->mo[ni].v - m->v, span = next - best;
                v = m->v + d * (step - best) / span;
                v1 = m->v + d * (step + 1 - best) / span;
            }
            if(k == K_LOCK_LEVEL || k == K_LOCK_PAN) { v = bound(v, 0, 100); v1 = bound(v1, 0, 100); a->ov_mask[t] |= 1u << k; a->ov_val[t][k] = (int16_t)v; }
            else if(drum && k < 10) { a->ov_lmask[t][ln] |= (uint16_t)(1u << DRUM_LANE[k]); a->ov_lval[t][ln][DRUM_LANE[k]] = (int16_t)bound(v, 0, DRUM_LANE[k] ? (DRUM_LANE[k] >= K_LANE_ENV ? 100 : 127) : K_DRUM_PIECES - 1); continue; }
            else if(drum && k < 14) { a->ov_lmask[t][ln] |= (uint16_t)(1u << k); a->ov_lval[t][ln][k] = (int16_t)bound(v, 0, 127); continue; }
            else if(drum) continue;
            else if(k < lm) { a->ov_lmask[t][ln] |= (uint16_t)(1u << k); a->ov_lval[t][ln][k] = (int16_t)v; continue; }   /* (a lane's: read at the strike) */
            else if(k < K_ENGINE_PARAMS) { a->ov_mask[t] |= 1u << k; a->ov_val[t][k] = (int16_t)v; }
            else continue;
            if(v1 != v) { a->sm_mask[t] |= 1u << k; a->sm_from[t][k] = (int16_t)v; a->sm_to[t][k] = (int16_t)v1; }
        }
    }
    if(a->ov_mask[t]) a->ov_at[t] = (uint8_t)at;
}
/* the glides of this step, a block at a time: how far into the step the block starts (the sample clock's frames to the next
 * step, or an external clock's ticks of its six) */
static void smooth_tick(KAudio *a)
{
    int t, k;
    int32_t f12;
    if(!a->playing) return;
    if(a->ext) f12 = (int32_t)(a->clk_acc >= 6 ? 4096u : a->clk_acc * 4096u / 6u);
    else if(a->step_dur_q16 <= 0) return;
    else {
        int64_t left = a->frames_to_step;
        if(left < 0) left = 0;
        if(left > a->step_dur_q16) left = a->step_dur_q16;
        f12 = 4096 - (int32_t)((left << 12) / a->step_dur_q16);
    }
    for(t = 0; t < K_TRACKS; ++t) {
        const uint32_t m = a->sm_mask[t];
        if(!m) continue;
        for(k = 0; k < K_LOCK_KS; ++k)
            if(m >> k & 1u) a->ov_val[t][k] = (int16_t)(a->sm_from[t][k] + ((a->sm_to[t][k] - a->sm_from[t][k]) * f12 >> 12));
        if(m >> K_LOCK_LEVEL & 3u) ov_gains(a, t);
    }
}
/* the locks of step at of track t in force from now (those of the step before let go). Motion is applied first; a lock wins for its step */
static void lock_apply(KAudio *a, int t, int at)
{
    const int sound = a->sound[t], drum = is_drum(sound), lm = sound == K_SOUND_FALLBACK ? 0 : k_plugin_lane_params(sound);
    int i;
    if(a->ov_at[t] != 0xFF) lock_off(a, t);
    motion_apply(a, t, at);
    if(!(a->lk_steps[t][(at >> 4) & 3] >> (at & 15) & 1u)) {
        if(a->ov_mask[t] >> K_LOCK_LEVEL & 3u) {
            const int f = !a->aud[t] ? 0 : (a->ov_mask[t] >> K_LOCK_LEVEL & 1u) ? a->ov_val[t][K_LOCK_LEVEL] : a->fader[t];
            const int pn = (a->ov_mask[t] >> K_LOCK_PAN & 1u) ? a->ov_val[t][K_LOCK_PAN] : a->pan[t];
            a->ov_gm[t] = a->lv_q12[bound(f, 0, 100)];
            a->ov_gl[t] = (uint16_t)(((uint32_t)a->ov_gm[t] * a->pan_c[bound(pn, 0, 100)]) >> 12);
            a->ov_gr[t] = (uint16_t)(((uint32_t)a->ov_gm[t] * a->pan_s[bound(pn, 0, 100)]) >> 12);
            a->ov_gain[t] = 1;
        }
        return;
    }
    a->ov_at[t] = (uint8_t)at;
    for(i = 0; i < a->lk_n; ++i) {
        const KLock *l = &a->lk[i];
        const int k = l->k, ln = l->lane & (K_LANES - 1);
        if(l->track != t || l->at != at) continue;
        if(k < K_LOCK_KS) a->sm_mask[t] &= ~(1u << k);   /* (a lock wins over a glide for its step) */
        if(k == K_LOCK_LEVEL || k == K_LOCK_PAN) { a->ov_mask[t] |= 1u << k; a->ov_val[t][k] = (int16_t)bound(l->v, 0, 100); }
        else if(drum && k < 10) { a->ov_lmask[t][ln] |= (uint16_t)(1u << DRUM_LANE[k]); a->ov_lval[t][ln][DRUM_LANE[k]] = (int16_t)bound(l->v, 0, DRUM_LANE[k] ? (DRUM_LANE[k] >= K_LANE_ENV ? 100 : 127) : K_DRUM_PIECES - 1); }
        else if(drum && k < 14) { a->ov_lmask[t][ln] |= (uint16_t)(1u << k); a->ov_lval[t][ln][k] = (int16_t)bound(l->v, 0, 127); }   /* (the kit's TUNE DCAY CRSH HUMN) */
        else if(drum) continue;
        else if(k < lm) { a->ov_lmask[t][ln] |= (uint16_t)(1u << k); a->ov_lval[t][ln][k] = l->v; }   /* (an outside drum: the lane's) */
        else if(k < K_ENGINE_PARAMS) { a->ov_mask[t] |= 1u << k; a->ov_val[t][k] = l->v; }
    }
    if(a->ov_mask[t] >> K_LOCK_LEVEL & 3u) {   /* the level, the pan: the gains from the tables (the track's own where not locked) */
        const int f = !a->aud[t] ? 0 : (a->ov_mask[t] >> K_LOCK_LEVEL & 1u) ? a->ov_val[t][K_LOCK_LEVEL] : a->fader[t];
        const int pn = (a->ov_mask[t] >> K_LOCK_PAN & 1u) ? a->ov_val[t][K_LOCK_PAN] : a->pan[t];
        a->ov_gm[t] = a->lv_q12[bound(f, 0, 100)];
        a->ov_gl[t] = (uint16_t)(((uint32_t)a->ov_gm[t] * a->pan_c[bound(pn, 0, 100)]) >> 12);
        a->ov_gr[t] = (uint16_t)(((uint32_t)a->ov_gm[t] * a->pan_s[bound(pn, 0, 100)]) >> 12);
        a->ov_gain[t] = 1;
    }
}
/* a built-in drum's hit: the lane's locks over its values for the strike, its strength (0 weak, 1 normal, 2 strong) */
static void drum_hit(KAudio *a, int t, int lane, int strength)
{
    const uint16_t m = a->ov_lmask[t][lane];
    int16_t keep[K_LANE_VALS];
    uint8_t kit[4];
    int k;
    if(m) {
        memcpy(keep, a->lane_p[t][lane], sizeof keep); memcpy(kit, a->dp[t], sizeof kit);
        for(k = 0; k < K_LANE_VALS; ++k) if(m >> k & 1u) a->lane_p[t][lane][k] = a->ov_lval[t][lane][k];
        for(k = 0; k < 4; ++k) if(m >> (10 + k) & 1u) a->dp[t][k] = (uint8_t)a->ov_lval[t][lane][10 + k];
    }
    d_gain_q12 = strength == 0 ? 2458 : strength == 2 ? 5325 : 4096;   /* weak -4.4 dB, strong +2.3 dB */
    drum_on(a, t, lane);
    d_gain_q12 = 4096;
    if(m) { memcpy(a->lane_p[t][lane], keep, sizeof keep); memcpy(a->dp[t], kit, sizeof kit); }
}
typedef struct { int64_t dur; int32_t left; uint8_t t, kind, lane, note, vel, len12, at, first; } hit_t;
_Static_assert(sizeof(hit_t) == sizeof(((KAudio *)0)->hq[0]), "KAudio.hq holds hit_t");
static void hit_fire(KAudio *a, const hit_t *h)
{
    const int t = h->t;
    if(h->at != a->ov_at[t]) lock_apply(a, t, h->at);
    switch(h->kind) {
    case HIT_DRUM:
        drum_hit(a, t, h->lane, h->vel);
        if(h->first) mo_note(a, t, k_audio_gm_drum[h->lane], h->vel == 0 ? 64 : h->vel == 2 ? 127 : 100, 1);
        break;
    case HIT_SDRUM:
        start_tone(a, t, k_plugin_lane_note(a->sound[t], h->lane), h->note, h->len12, h->dur, h->lane);
        if(h->first) mo_note(a, t, k_plugin_lane_note(a->sound[t], h->lane), h->note, 1);
        break;
    default:
        if(h->first) mo_note(a, t, h->note, h->vel, (h->len12 + 11) / 12);
        start_tone(a, t, h->note, h->vel, h->len12, h->dur, -1);
        break;
    }
}
static void hit_put(KAudio *a, hit_t h, int32_t off)
{
    if(off <= 0 || a->hq_n >= (uint8_t)(sizeof a->hq / sizeof a->hq[0])) { hit_fire(a, &h); return; }   /* (now; the queue full: now too) */
    h.left = off;
    memcpy(&a->hq[a->hq_n++], &h, sizeof h);
}
/* the hits due by now, in the order they were put (several at one frame: as a step's were) */
static void hits_due(KAudio *a)
{
    int i = 0;
    while(i < a->hq_n) {
        if(a->hq[i].left > 0) { i++; continue; }
        {
            hit_t h;
            int j;
            memcpy(&h, &a->hq[i], sizeof h);
            for(j = i + 1; j < a->hq_n; ++j) a->hq[j - 1] = a->hq[j];
            a->hq_n--;
            hit_fire(a, &h);
        }
    }
}
static size_t hits_limit(const KAudio *a, size_t run)
{
    int i;
    for(i = 0; i < a->hq_n; ++i) if(a->hq[i].left > 0 && (size_t)a->hq[i].left < run) run = (size_t)a->hq[i].left;
    return run;
}
static void hits_pass(KAudio *a, size_t n) { int i; for(i = 0; i < a->hq_n; ++i) a->hq[i].left -= (int32_t)n; }
/* a drum hit's timing (KHitX), 0 on time */
static int hx_fx(const KAudio *a, int t, int at, int lane)
{
    int i;
    if(!(a->fx_steps[t][(at >> 4) & 3] >> (at & 15) & 1u)) return 0;
    for(i = 0; i < a->hx_n; ++i) if(a->hx[i].track == t && a->hx[i].at == at && a->hx[i].lane == lane) return a->hx[i].fx;
    return 0;
}
/* the hits of step `step` of pattern pat on track t put out: base the frames from now to the step's start, df its length (frames).
 * early: those before their step alone (a negative nudge), else the others (and the early ones, not put out before, at once).
 * A hit's twelfths: its nudge, then a ratchet's again every 12 / hits */
static void put_one(KAudio *a, hit_t h, int fx, int len12, int32_t base, int32_t df)
{
    const int nud = K_FX_NUDGE(fx), r = K_FX_RATCHET(fx), gap = 12 / r;
    int j;
    for(j = 0; j < r; ++j) {
        const int sub = nud + j * gap;
        h.first = (uint8_t)(j == 0);
        h.len12 = (uint8_t)(r == 1 ? len12 : j < r - 1 ? gap : len12 - (r - 1) * gap);
        hit_put(a, h, base + sub * df / 12);
    }
}
static void put_step(KAudio *a, int t, int pat, int step, int64_t frames, int32_t base, int early)
{
    const uint8_t at = (uint8_t)(pat << 4 | step);
    const int32_t df = (int32_t)(frames >> 16);
    const int done = !early && a->early_at[t] == at;   /* (its early hits went out in the step before) */
    hit_t h;
    int lane;
    h.dur = frames; h.left = 0; h.t = (uint8_t)t; h.at = at; h.first = 1;
    if(is_drum(a->sound[t]) || is_synth_drum(a->sound[t])) {
        const int sd = !is_drum(a->sound[t]);
        for(lane = 0; lane < K_LANES; ++lane)
            if((a->lane_on[t][pat][lane] & (uint16_t)(1u << step)) && !(a->lane_mute[t] >> lane & 1) && (lane == 0 || !(a->lv.on >> LFX_KICK & 1u))) {
                const int fx = hx_fx(a, t, at, lane), st = (a->lane_lv[t][pat][lane][0] >> step & 1u) ? 0 : (a->lane_lv[t][pat][lane][1] >> step & 1u) ? 2 : 1;
                if(early ? K_FX_NUDGE(fx) >= 0 : (done && K_FX_NUDGE(fx) < 0)) continue;
                h.kind = (uint8_t)(sd ? HIT_SDRUM : HIT_DRUM); h.lane = (uint8_t)lane;
                h.vel = (uint8_t)st; h.note = (uint8_t)(st == 0 ? 64 : st == 2 ? 127 : 100);   /* (a synth's drum: the strength as its velocity) */
                put_one(a, h, early || K_FX_NUDGE(fx) >= 0 ? fx : K_FX_MAKE(0, K_FX_RATCHET(fx)), 12, base, df);
            }
    } else if(a->steps[t][pat] & (uint16_t)(1u << step)) {   /* every note starting at the step (a chord: all of them) */
        int k;
        for(k = 0; k < K_ROLL_NOTES && a->roll[t][k].len; ++k) {
            const KNote *n = &a->roll[t][k];
            const int note = a->scl_mask[t] ? bound(k_scale_snap(n->note + a->scl_trn[t], a->scl_root[t], a->scl_mask[t]), 0, 127) : n->note;
            if(n->at != at) continue;
            if (a->arp_mode[t]) { if(!early) arp_seq_on(a, t, note, n->vel, n->len, (uint64_t)frames); continue; }   /* (an arp's track: the arp plays them, on time) */
            if(early ? K_FX_NUDGE(n->fx) >= 0 : (done && K_FX_NUDGE(n->fx) < 0)) continue;
            h.kind = HIT_NOTE; h.lane = 0; h.note = (uint8_t)note; h.vel = n->vel;
            put_one(a, h, early || K_FX_NUDGE(n->fx) >= 0 ? n->fx : K_FX_MAKE(0, K_FX_RATCHET(n->fx)), n->len * 12, base, df);
        }
    }
}
/* the step's condition: it sounds (1) or not (0). The dice are thrown only for a chance (a pattern without one draws nothing) */
static int cond_now(KAudio *a, int t, int pat, int step, unsigned pass)
{
    const uint32_t c = (uint32_t)(a->chance[t][pat] >> (4 * step) & 15u);
    if(!c) return 1;
    if(c == K_COND_FILL || c == K_COND_NOT_FILL) return (c == K_COND_FILL) == (int)(a->lv.on >> LFX_FILL & 1u);   /* (Live FX's Fill) */
    if(c < 4) {
        uint32_t x = a->rng;
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        a->rng = x;
        return (x >> 30) >= c;   /* (two bits, 0..3: under c, c in 4 times, silent) */
    }
    (void)t;
    return k_cond_pass((int)c, pass);
}
/* Live FX's sequence (kreisel_live.h): before the step's tracks, Repeat, Roll and Half note where they began and the steps since;
 * Drop and Kick let go of the tracks they silence; Stop marks its beat. The waveform takes a slice */
static void live_step(KAudio *a, int step, int64_t frames)
{
    KLiveSound *l = &a->lv;
    static const uint8_t BIT[3] = {LFX_REPEAT, LFX_ROLL, LFX_HALF};
    const uint16_t seq = (uint16_t)(l->on & LFX_SEQ_MASK), began = (uint16_t)(seq & ~l->seq_was);
    int k, t;
    for(k = 0; k < 3; k++) {
        if(began >> BIT[k] & 1u) { l->s0[k] = (uint8_t)step; l->n[k] = 0; }
        else if(seq >> BIT[k] & 1u) l->n[k]++;
    }
    if(began & ((1u << LFX_DROP) | (1u << LFX_KICK)))
        for(t = 0; t < K_TRACKS; t++) if(!(l->drums >> t & 1u) && ((l->on >> LFX_DROP & 1u) || t != l->bass)) release_track(a, t);
    l->seq_was = seq;
    k_live_slice(l); l->half_due = 1;
    l->steps_n++; l->step_frame = a->frame; l->step_dur = (int32_t)(frames >> 16);
}
/* a track acted on while Repeat, Roll or Half plays: the steps they play instead of this one (1: taken; the track's own step not played) */
static void put_step(KAudio *a, int t, int pat, int step, int64_t frames, int32_t base, int early);
static int live_put(KAudio *a, int t, int pat, int64_t frames)
{
    const KLiveSound *l = &a->lv;
    const int32_t df = (int32_t)(frames >> 16);
    int k;
    if(!(l->tmask >> t & 1u)) return 0;
    if(l->on >> LFX_ROLL & 1u) {   /* Roll: the step it began on, faster the longer it is held: 1/8, 1/16, 1/32, 1/64 */
        const int n = l->n[1], every = n < 4 ? 2 : 1, hits = n < 8 ? 1 : n < 12 ? 2 : 4;
        if(n % every) return 1;
        for(k = 0; k < hits; k++) put_step(a, t, pat, l->s0[1], frames / hits, df * k / hits, 0);
        return 1;
    }
    if(l->on >> LFX_REPEAT & 1u) {   /* Repeat: the rate's span from the step it began on, again and again */
        const int n = l->n[0], s0 = l->s0[0];
        switch(l->rate) {
        case LFX_R4: put_step(a, t, pat, (s0 + n % 4) & 15, frames, 0, 0); break;
        case LFX_R8: put_step(a, t, pat, (s0 + n % 2) & 15, frames, 0, 0); break;
        case LFX_R32: put_step(a, t, pat, s0, frames / 2, 0, 0); put_step(a, t, pat, s0, frames / 2, df / 2, 0); break;
        case LFX_R3:   /* (three in two steps: on 0, 2/3 and 4/3 of a step) */
            if(n % 2 == 0) { put_step(a, t, pat, s0, frames * 2 / 3, 0, 0); put_step(a, t, pat, s0, frames * 2 / 3, df * 2 / 3, 0); }
            else put_step(a, t, pat, s0, frames * 2 / 3, df / 3, 0);
            break;
        default: put_step(a, t, pat, s0, frames, 0, 0); break;
        }
        return 1;
    }
    if(l->on >> LFX_HALF & 1u) {   /* Half: the steps from where it began at half the speed */
        if(l->n[2] % 2 == 0) put_step(a, t, pat, (l->s0[2] + l->n[2] / 2) & 15, frames * 2, 0, 0);
        return 1;
    }
    return 0;
}
static void fire_step(KAudio *a, int step)
{
    if(a->mo_on) mo_steps(a, 0);
    int t;
    const int64_t frames = duration_q16(a, step);
    if(step == 0) song_bar(a);
    if(step == 0 && !a->chain_on) for(t = 0; t < K_TRACKS; ++t) {   /* the patterns asked for: at the bar (read once), after a scene */
        const uint8_t w = a->pat_next[t];
        if(w) { a->play_pat[t] = (uint8_t)((w - 1) & 3); a->pat_done[t] = w; a->pat_next[t] = 0; }
    }
    if(a->chain_end) return;
    a->step_dur_q16 = frames;
    live_step(a, step, frames);
    if(a->metro && !(step & 3)) click_on(a, step == 0);   /* MET: the beats, the bar's first accented */
    for(t = 0; t < K_TRACKS; ++t) {
        const int pat = a->play_pat[t];
        const uint8_t at = (uint8_t)(pat << 4 | step);
        int go;
        if(pat > 3) { if(a->ov_at[t] != 0xFF) lock_off(a, t); a->loop_pat[t] = 0xFF; continue; }   /* (silent in the song's scene) */
        if(pat != a->loop_pat[t]) { a->loop_pat[t] = (uint8_t)pat; a->loop_n[t] = 0; }   /* the passes: from its first (begun, switched to) */
        else if(step == 0) a->loop_n[t]++;
        if(a->ov_at[t] != 0xFF && a->ov_at[t] != at) lock_off(a, t);   /* the step before's locks let go */
        lock_apply(a, t, at);   /* motion held from its step, then this step's locks */
        if(a->cond_next[t] && a->early_at[t] == at) go = a->cond_next[t] == 1;   /* (thrown in the step before, for its early hits) */
        else go = cond_now(a, t, pat, step, a->loop_n[t]);
        a->cond_next[t] = 0;
        if(a->lv.on & LFX_SEQ_MASK) {   /* Live FX: Drop and Kick silence the tracks but the drums (Kick: and the bass); Repeat, Roll, Half
                                          * play other steps */
            if(((a->lv.on >> LFX_DROP & 1u) || ((a->lv.on >> LFX_KICK & 1u) && t != a->lv.bass)) && !(a->lv.drums >> t & 1u)) { a->early_at[t] = 0xFF; continue; }
            if(live_put(a, t, pat, frames)) { a->early_at[t] = 0xFF; continue; }
        }
        if(go) put_step(a, t, pat, step, frames, 0, 0);
        a->early_at[t] = 0xFF;
        {   /* the next step's early hits (a negative nudge): put out now, before their step; not over a bar where the pattern may change */
            const int nx = (step + 1) & (K_STEPS - 1);
            if((a->early_steps[t][pat] >> nx & 1u) && (nx || (!a->pat_next[t] && !a->chain_on && !a->scene_wait))) {
                const int ok = cond_now(a, t, pat, nx, nx ? a->loop_n[t] : a->loop_n[t] + 1u);   /* (the first step: the next pass's) */
                const int32_t base = (int32_t)(frames >> 16);
                a->early_at[t] = (uint8_t)(pat << 4 | nx); a->cond_next[t] = (uint8_t)(ok ? 1 : 2);
                if(ok) put_step(a, t, pat, nx, duration_q16(a, nx), base, 1);
            }
        }
    }
}

/* the output's Q22 words into out (interleaved int32: full scale 32767 << 7) */
static void fill(KAudio *a, int32_t *out, size_t frames)
{
    bind(a);
    if(!a->playing || a->chain_end) { mo_steps(a, 1); a->hq_n = 0; }   /* (stopped: what was sent, off; the hits to come, gone) */
    mo_transport(a);
    {   /* the voices over a lowered cap let go now, not at the next note (a held chord kept the load up; a heavier model chosen) */
        uint32_t t, i;
        for(t = 0; t < NPART; t++) {
            const uint32_t cap = part_cap(&trk[t]);
            for(i = cap; i < NVOICE; i++) if(trk[t].v[i].active && trk[t].v[i].gate) { trk[t].v[i].gate = 0; trk[t].v[i].stage = 3; }
        }
    }
    while(frames) {
        size_t run = frames;
        if(a->playing && a->ext) {
            if(a->clk_acc >= 6) {            /* external clock: a step every 6 clocks (one a render, the rest catch up) */
                const int step = a->next_step;
                a->clk_acc -= 6;
                fire_step(a, step);
                a->current_step = step;
                a->next_step = (step + 1) & 15;
            }
        } else if(a->playing) {
            mo_transport(a);   /* (Start as a bar counted in ends) */
            mo_clock(a);   /* (before the step's notes: a receiver counts the clock first) */
            if(a->frames_to_step <= 0 && a->count_left) {   /* a bar counted in: its beats clicked, no step played */
                const int k = K_STEPS - a->count_left;
                if(!(k & 3)) click_on(a, k == 0);
                a->count_left--;
                a->frames_to_step += duration_q16(a, k);
            } else if(a->frames_to_step <= 0) {
                const int step = a->next_step;
                fire_step(a, step);
                a->current_step = step;
                a->next_step = (step + 1) & 15;
                a->frames_to_step += duration_q16(a, step);
            }
            if(a->frames_to_step > 0) {
                const uint64_t need = ((uint64_t)a->frames_to_step + 65535u) >> 16;   /* frames until it is <= 0 */
                if(need < run) run = (size_t)need;
            } else {
                run = 1;
            }
        }
        if(a->hq_n) { hits_due(a); run = hits_limit(a, run); }   /* a step's hits on their twelfths (a nudge, a ratchet) */
        arp_process(a);   /* run new notes after any sequencer step at this frame */
        run = arp_limit_run(a, run); /* respect the ARP's next sample-clock edge */
        while(run) {
            size_t n;
            if(a->bpos >= K_AUDIO_BLOCK) { mix_block(a); a->bpos = 0; }
            n = K_AUDIO_BLOCK - a->bpos;
            if(n > run) n = run;
            {
                size_t i;
                for(i = 0; i < n; i++) {
                    out[2u * i] = a->bl[a->bpos + i];
                    out[2u * i + 1u] = a->br[a->bpos + i];
                }
            }
            out += 2u * n;
            a->bpos += (uint32_t)n;
            if(a->mo_run) a->mo_clk_q16 -= (int64_t)n << 16;
            a->frame += n;
            if(a->hq_n) hits_pass(a, n);
            if(a->playing && !a->ext) a->frames_to_step -= (int64_t)n << 16;
            run -= n;
            frames -= n;
        }
    }
}

void k_audio_render_s32(KAudio *a, int32_t *out, size_t frames)
{
    if(!out || !a->rate) return;
    fill(a, out, frames);
}

void k_audio_render(KAudio *a, float *out, size_t frames)
{
    int32_t tmp[2 * 128];
    if(!out || !a->rate) return;
    while(frames) {
        const size_t n = frames > 128 ? 128 : frames;
        size_t i;
        fill(a, tmp, n);
        for(i = 0; i < 2u * n; i++) out[i] = (float)tmp[i] * (1.f / 4194304.f);
        out += 2u * n;
        frames -= n;
    }
}

/* the meters' peaks since the last call, to the app (the platform's main loop, each frame), then cleared. (Another thread renders:
 * a block between the read and the clear is lost to the meter, no more.) out: also the header's meter (a platform with its own, the
 * FM-1's, passes 0) */
void k_audio_take_peaks(KAudio *a, KApp *p, uint32_t ms, int out)
{
    uint16_t pk[K_TRACKS];
    int t;
    for(t = 0; t < K_TRACKS; t++) { pk[t] = a->pk_trk[t]; a->pk_trk[t] = 0; }
    memcpy(&p->live.scope, &a->lv.scope, sizeof p->live.scope);   /* (Live FX's waveform and spectrum, for the screens) */
    k_set_track_peaks(p, pk, ms);
    if(out) { k_set_out_peak(p, a->pk_out[0], a->pk_out[1], ms); a->pk_out[0] = a->pk_out[1] = 0; }
}
