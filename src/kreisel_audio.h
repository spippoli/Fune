/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#ifndef KREISEL_AUDIO_H
#define KREISEL_AUDIO_H

#include "kreisel.h"
#include <stddef.h>
#include <stdint.h>

/* The audio host: a sample-clock sequencer (frames, sample accurate) and the engines' DSP (kreisel_voice_dsp.c,
 * the author's own, from Felucca-Engines) behind it, all integer in the sample loops (no float, no divide: the FM-1 has neither). Tracks whose sound is ANALOG,
 * LOFI, NOISE, PHASE, TRIO or WHEEL play through that engine with the SOUND page's parameters and the ENV pages; a DRUM track
 * plays Kreisel's own drum voices (8 lanes, a piece each: drum_kreisel.c).
 *
 * Time. The engines work in blocks of 32 samples (CTL). A step or a note that falls inside a block starts at the next block
 * (at most 0.7 ms later); steps themselves are counted to the frame (triggers, last_trigger_frame). Output does not depend on
 * how the caller chops the stream into buffers.
 *
 * Rate. The tables are made for 44100 Hz (K_AUDIO_FS). Any other rate works: the pitch is corrected (not the filters and
 * times, which then scale with the rate). 44117 (the FM-1's I2S) needs no correction.
 *
 * One KAudio plays at a time: the engines keep their state in file-level arrays (WHEEL's rotors, the parts' voices). A
 * render or note on another KAudio than the last one starts that one from silence (voices sounding on the first end). */
#define K_AUDIO_FS 44100u
#define K_AUDIO_VOICES 6         /* voices per synth track (Felucca has 8) */
#ifndef K_SYS_VOICES
#define K_SYS_VOICES (K_AUDIO_VOICES * K_TRACKS)   /* the system's, every track's together (a platform may set fewer: platforms.toml) */
#endif
#define K_ARP_LIVE_MAX 16       /* simultaneously held keys per track; no allocation */
typedef struct { uint32_t order; uint8_t note, vel; } KArpKey;
typedef struct { uint64_t until; uint32_t order; uint8_t note, vel; } KArpSeqNote;
#define K_AUDIO_BLOCK 32         /* CTL: the engines' control block, in frames */

#define K_AUDIO_NP 45            /* a track's engine, LFO, ENV 2 and third-envelope parameters (kreisel_audio.c: P_*) */
#define K_DRUM_LANES K_LANES

/* A drum voice (drum_kreisel.c): a lane's piece. A pool is shared by the drum tracks; a lane that is hit again restarts its voice. */
#define K_DRUM_POOL 12
typedef struct { int32_t a1, a2, a3, k; } KDrumSvf;
typedef struct { int32_t v; uint32_t t, dly, hold, cut, k1, k2, ka; } KDrumEnv;   /* Q30 value, blocks, per-block Q16 decays */
typedef struct {
    uint8_t active, track, lane, piece, age, choked, teeth, tooth, crush;
    uint32_t rng;
    int32_t gain;                    /* Q15 */
    KDrumEnv e[6];                   /* the oscillators' three, the noise paths' two, the metal's */
    uint32_t ph[3], inc[3];
    int16_t lvl[3];
    int32_t pe[3];                   /* the pitch above the note, Q12, falling */
    uint32_t kp[3];
    int16_t nlvl[2];
    uint8_t nm[2][2];
    KDrumSvf nf[2][2];
    int32_t ns[2][2][2];
    int16_t mlvl;
    uint8_t mn, msine, mxor, mdrive, mm[2];
    uint32_t minc[8], mph[8], mduty;
    KDrumSvf mf[2];
    int32_t ms[2][2];
    int32_t lpk, hpk, lp, hp;        /* the output one-poles */
    int32_t clk;                     /* the lane's CLIK: a noise burst at the strike, Q15, falling ~1 ms */
    int16_t pan_l, pan_r;            /* the lane's PAN as two gains, Q12 (4096 both at the centre: as loud as before) */
} KDrumVoice;

typedef struct {
    uint32_t rate;
    uint64_t frame;                    /* total rendered sample frames */
    int64_t frames_to_step;            /* frames to the next step, Q16 (sample accurate across callback sizes) */
    int playing, bpm, swing, master;
    int ext;                           /* the steps follow an external clock (clock_src USB or TRS), not the sample clock */
    uint32_t clk_acc, clk_gen;         /* external: clocks toward the next step (6 a step); the follower's start counter */
    int current_step, next_step;
    int sound[K_TRACKS];
    int fader[K_TRACKS], pan[K_TRACKS];
    uint16_t steps[K_TRACKS];
    uint16_t lane_on[K_TRACKS][K_LANES];
    uint8_t lane_p[K_TRACKS][K_LANES][K_LANE_VALS];  /* a drum lane: piece, tune, tone, decay, level; attack, pitch depth, pitch time, click; pan */
    KNote roll[K_TRACKS][K_ROLL_NOTES];   /* the notes of the pattern playing (KApp.roll's, that pattern's first; KNote.len 0 ends them) */
    uint64_t triggers[K_TRACKS];      /* useful for deterministic transport tests */
    uint64_t last_trigger_frame[K_TRACKS];
    uint8_t arp_last[K_TRACKS];       /* the arp's last note on each track (its pitch), for the screen: k_audio_arp_last */
    uint8_t voices[K_TRACKS];         /* voices sounding on a track, as of the last block (a drum track: lanes) */
    /* Arpeggio playback: per-track keyed notes, the sequencer's held steps, clocks
     * and note release masks. Pages/songs already store MODE RATE OCT GATE. */
    KArpKey arp_live[K_TRACKS][K_ARP_LIVE_MAX];
    KArpSeqNote arp_seq[K_TRACKS][K_STEPS];
    uint64_t arp_next_q16[K_TRACKS];
    uint32_t arp_step[K_TRACKS], arp_rng[K_TRACKS], arp_walk[K_TRACKS], arp_order;
    uint16_t arp_ext_acc[K_TRACKS];
    uint8_t arp_mode[K_TRACKS], arp_rate[K_TRACKS], arp_oct[K_TRACKS], arp_gate[K_TRACKS];
    uint8_t arp_pending[K_TRACKS], arp_voice_mask[K_TRACKS];

    /* --- the host (kreisel_audio.c) --- */
    int16_t tp[K_TRACKS][K_AUDIO_NP]; /* the track's engine parameters, as the engines index them */
    uint8_t dp[K_TRACKS][8];          /* a drum track's kit: [0] TUNE [1] DCAY [2] CRSH [3] HUMN, [4] the LFO's lane (0 all, 1..8) */
    uint8_t eng_req[K_TRACKS];        /* the synth engine asked for (0..K_ENGINE_COUNT-2) */
    uint16_t gain_l[K_TRACKS], gain_r[K_TRACKS];   /* level * pan, Q12 */
    uint16_t gain_m[K_TRACKS];                      /* the fader alone (Q12): the sends take it */
    uint16_t send_q12[K_TRACKS][2];                 /* B1, B2 a track (Q12, 0 .. unity) */
    int32_t bus_ret_q12[2], bus_tone_q15[2], bus_lp[2];   /* the buses' RTN (Q12, 4096 unity: the fader's dB, kreisel_level.h), TONE, its low-pass */
    uint8_t bus_ret_v[2], bus_set;   /* the RTN faders the returns were made from, and which are made */
    uint8_t gains_set;   /* the tracks whose gain_l / gain_r are made (k_audio_sync makes them again only when the fader or pan moves) */
    uint16_t master_q12;
    uint64_t rel_at[K_TRACKS][K_AUDIO_VOICES];     /* frame at which a sequenced note is released (~0: a held key) */
    KDrumVoice drum[K_DRUM_POOL];
    int32_t tune16, tune_fine;        /* the rate's pitch correction (1/16 semitone, 1/4096) */
    int64_t dc[2];                    /* the output DC blocker: 4096 x the DC of each side (dc_block) */
    uint32_t bpos;                    /* next sample of the block buffer (K_AUDIO_BLOCK: empty) */
    int16_t bl[K_AUDIO_BLOCK], br[K_AUDIO_BLOCK];  /* the rendered block, Q15 */
} KAudio;

void k_audio_init(KAudio *audio, uint32_t sample_rate);
const char *k_audio_drum_piece(int piece);   /* a drum piece's name as the DSP has it (the DRUM engine's PIECE names must match) */
/* Copy project changes and transport. Call with the platform audio callback locked. */
void k_audio_sync(KAudio *audio, const KApp *app);
/* n external MIDI clocks (k_clock_take) under the same lock as k_audio_sync, called after it. Every 6 the sequencer steps (at the
 * next render); ignored unless the app's clock is external. */
void k_audio_clock_tick(KAudio *audio, uint32_t n);
/* A live note (a key, MIDI in) on a track: on sounds until its off. Call with the platform audio callback locked. */
void k_audio_note(KAudio *audio, int track, int note, int velocity, int on);
/* Fill interleaved stereo float32 (-1..1), independent of SDL and independent of buffer length. */
void k_audio_sys_voices(int n);   /* the voices of all the tracks together (K_SYS_VOICES at the start): past it the oldest gives way */
int k_audio_voices_on(void);      /* the voices sounding now, every track's */
void k_audio_render(KAudio *audio, float *stereo, size_t frames);
/* The same without float: interleaved stereo int32, 24-bit LEFT-justified as the FM-1's I2S wants it: the 16-bit sample
 * << 7, so full scale is 2^22 (-6 dBFS, as Felucca's OUT_SCALE) and the sample is the output word as it is. Use this one on a
 * device with no FPU. */
void k_audio_render_s32(KAudio *audio, int32_t *stereo, size_t frames);

/* the voices a track may take, 1 .. 6 (all at start): the platform lowers it when its sound does not keep up (the FM-1's load
 * guard: thinned before it has to stop), and raises it again once there is room */
void k_audio_voice_cap(int n);
int k_audio_voice_cap_now(void);
/* the arp's last note on track t (its pitch, -1: no arp) and how many notes it has played: the platform hands them to the screen
 * (k_arp_note) */
int k_audio_arp_last(const KAudio *a, int t, uint32_t *count);
#endif
