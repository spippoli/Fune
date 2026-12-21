/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* How the keys play (2026-11-21, the gap list's A): the SCL page on the keys, MIDI in and the steps.
 *
 * SCL's QNT, as Felucca 1.5 played it (its seq.c kb_pitch, scale_snap; the owner's own code, rewritten here):
 *   Off    the key's own note, moved by TRN
 *   Snap   the key's note moved by TRN, then onto the scale (the nearest scale note; a tie goes down)
 *   White  the white keys walk the scale's degrees, C4 the root; the black keys are silent; then TRN
 *   Seq    Snap, and the sequenced notes snap too as they play (not TRN: the steps keep their pitch otherwise)
 *   Seq+T  Seq, and TRN moves the sequenced notes as well
 * Felucca rounded down; Fune takes the nearest (it is the same on the scales whose gaps are two semitones). */
#include "kreisel.h"

static int clampn(int n) { return n < 0 ? 0 : n > 127 ? 127 : n; }

int k_scale_snap(int n, int root, unsigned mask)
{
    int d;
    mask &= 0xFFFu;
    if (!mask) return n;
    for (d = 0; d < 12; d++) {
        if ((mask >> ((n - d - root + 1200) % 12)) & 1u) return n - d;
        if ((mask >> ((n + d - root + 1200) % 12)) & 1u) return n + d;
    }
    return n;
}

int k_scale_map(int qnt, int root, int scl, int trn, int n, int oct)
{
    static const signed char DEGREE[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6};
    const unsigned mask = k_scale_masks[scl & 15];
    if (qnt == K_QNT_SNAP || qnt >= K_QNT_SEQ) return clampn(k_scale_snap(n + oct + trn, root, mask));
    if (qnt == K_QNT_WHITE) {
        int count = 0, degree, wo, i;
        if (n < 0 || DEGREE[n % 12] < 0) return -1;
        degree = DEGREE[n % 12] + (n / 12 - 5) * 7;
        for (i = 0; i < 12; i++) count += (mask >> i) & 1u;
        wo = degree >= 0 ? degree / count : -((-degree + count - 1) / count);
        degree -= wo * count;
        for (i = 0; i < 12; i++)
            if ((mask >> i) & 1u) { if (!degree) break; degree--; }
        n = 60 + root + 12 * wo + i;
    }
    return clampn(n + oct + trn);
}

int k_play_note(const KApp *a, int t, int n, int oct)
{
    const KVal *s;
    if ((unsigned)t >= K_TRACKS || k_is_drum(a, t)) return clampn(n + oct);
    s = a->params[t][K_PAGE_SCL];
    return k_scale_map(s[2], s[0], s[1], s[3], n, oct);
}

/* chord keys: the shape on the mapped root. A voice that is not poly plays the root alone. */
int k_chord_notes(const KApp *a, int t, int root, uint8_t *out, int max)
{
    static const int8_t SHAPE[7][4] = {{0, 4, 7, -1}, {0, 3, 7, -1}, {0, 4, 7, 10}, {0, 4, 7, 11}, {0, 3, 7, 10}, {0, 5, 7, -1}, {0, 7, 12, -1}};
    int mode, voic, n = 0, i, tones[4], nt = 0;
    if (!out || max < 1 || root < 0) return 0;
    out[n++] = (uint8_t)root;
    if ((unsigned)t >= K_TRACKS || k_is_drum(a, t) || max < 2) return n;
    mode = a->params[t][K_PAGE_CHORD][0];
    voic = a->params[t][K_PAGE_CHORD][1];
    if (mode <= 0 || a->params[t][K_PAGE_VOICE][0] != 0) return n;   /* Off, or not Poly: the root alone */
    if (mode == 1 || mode == 2) {   /* the scale's triad or seventh, every tone in key */
        const int rootn = a->params[t][K_PAGE_SCL][0], scl = a->params[t][K_PAGE_SCL][1] & 15;
        const unsigned mask = k_scale_masks[scl ? scl : 1];   /* chromatic: the major scale of the root */
        int deg = 0, r = root;
        while (deg < 12 && !((mask >> ((r - rootn + 1200) % 12)) & 1u)) { r--; deg++; }
        tones[nt++] = 0;
        { int seen = 0, want = mode == 1 ? 3 : 4;
          for (i = 1; i < 24 && nt < want; i++)
            if ((mask >> ((r + i - rootn + 1200) % 12)) & 1u) { seen++; if ((seen & 1) == 0) tones[nt++] = (r - root) + i; } }
        root = r;
        out[0] = (uint8_t)root;
    } else if (mode >= 3 && mode <= 9) {
        for (i = 0; i < 4 && SHAPE[mode - 3][i] >= 0; i++) tones[nt++] = SHAPE[mode - 3][i];
    } else return n;
    if (voic == 1 && nt >= 3) { const int x = tones[1]; tones[1] = tones[2]; tones[2] = x + 12; }   /* open: 1 5 3 */
    else if (voic == 2 && nt >= 2) { tones[0] += 12; }   /* first inversion: the old root an octave up, sorted below */
    else if (voic == 3 && nt >= 3) { tones[0] += 12; tones[1] += 12; }
    else if (voic == 4 && nt >= 1) {   /* the root an octave down; a seventh drops its fifth */
        if (nt == 4) { tones[2] = tones[3]; nt = 3; }
        if (n < max && root - 12 >= 0) out[n++] = (uint8_t)(root - 12);
    }
    for (i = 0; i < nt && n < max; i++) {
        int note = root + tones[i], k, dup = 0;
        if (note < 0 || note > 127) continue;
        for (k = 0; k < n; k++) dup |= out[k] == note;
        if (!dup) out[n++] = (uint8_t)note;
    }
    /* root position keeps the played note first; inversions may have moved it */
    return n;
}

int k_key_scale(const KApp *a, int id)
{
    const int t = a->track;
    const KVal *s;
    int n;
    if (id < 0 || id > 26 || k_is_drum(a, t) || a->page == K_PAGE_STEP || a->page == K_PAGE_DRUM) return 0;
    s = a->params[t][K_PAGE_SCL];
    if (s[2] == K_QNT_OFF) return 0;
    n = k_key_pitch(a, id) - 12 * a->octave;   /* (the key's own note: the scale's place does not move with the octave) */
    if (s[2] == K_QNT_WHITE) {
        if ((n = k_scale_map(K_QNT_WHITE, s[0], s[1], 0, n, 0)) < 0) return 0;
    } else {
        n += s[3];
        if (!((k_scale_masks[s[1] & 15] >> ((n - s[0] + 1200) % 12)) & 1u)) return 0;
    }
    return (n - s[0] + 1200) % 12 == 0 ? 2 : 1;
}

/* the knobs' speed: the time between two detents the same way (ms, at least) and what a detent then moves. A slow turn is one
 * a detent (the tempo: 1 BPM); a quick flick crosses a 0..127 value in about two dozen detents. */
static const struct { uint16_t gap_ms; uint8_t steps; } K_KNOB_SPEED[] = {{70, 1}, {40, 2}, {22, 4}, {0, 8}};

int k_knob_speed(uint32_t gap_ms)
{
    unsigned i;
    for (i = 0; i < sizeof K_KNOB_SPEED / sizeof K_KNOB_SPEED[0] - 1u; i++)
        if (gap_ms >= K_KNOB_SPEED[i].gap_ms) break;
    return K_KNOB_SPEED[i].steps;
}

int k_knob_accel(KApp *a, int k, int n, uint32_t ms)
{
    const int dir = (n > 0) - (n < 0), m = n < 0 ? -n : n;
    int steps = 1;
    if (!n) return 0;
    k &= 7;
    if (a->knob_dir[k] == dir) steps = k_knob_speed((ms - a->knob_ms[k]) / (uint32_t)m);   /* (several detents at once: each its share) */
    a->knob_ms[k] = ms;
    a->knob_dir[k] = (int8_t)dir;
    return n * steps;
}

/* the keys' strength (the FM-1, A1): the reading between the hardest (K_VEL_HARD) and the lightest (K_VEL_LIGHT) press as 0 .. 128,
 * then a curve, nine points 16 apart. The ends are where fm1-ctl's Touch was tuned by playing (530 and 896 with the row driven);
 * not yet tried on this firmware: the owner's device decides (the console's stat: key_raw, key_vel). Normal rises fast and
 * flattens (a light press still speaks); Soft gives more to the light ones. */
#define K_VEL_HARD 530
#define K_VEL_LIGHT 896
static const uint8_t VEL_CURVE[2][9] = {{1, 28, 50, 68, 83, 96, 107, 118, 127}, {1, 44, 68, 85, 98, 108, 116, 122, 127}};

int k_key_velocity(int mode, int raw)
{
    int x, i, f;
    const uint8_t *c;
    if (mode <= 0 || mode > 2 || raw < 0) return 100;
    c = VEL_CURVE[mode - 1];
    x = (K_VEL_LIGHT - raw) * 128 / (K_VEL_LIGHT - K_VEL_HARD);
    x = x < 0 ? 0 : x > 128 ? 128 : x;
    i = x >> 4; f = x & 15;
    return i >= 8 ? c[8] : c[i] + ((c[i + 1] - c[i]) * f + 8) / 16;
}

int k_tap_tempo(KApp *a, uint32_t ms)
{
    int n, bpm;
    uint32_t span;
    if (a->tap_n && ms - a->tap_ms[(a->tap_n - 1) & 3] > K_TAP_PAUSE_MS) a->tap_n = 0;   /* (a pause: from the start) */
    a->tap_ms[a->tap_n & 3] = ms;
    if (a->tap_n < 255) a->tap_n++;
    n = a->tap_n < 4 ? a->tap_n : 4;
    if (n < 2 || a->clock_src > 0) return n;
    span = ms - a->tap_ms[(a->tap_n - n) & 3];
    if (!span) return n;
    bpm = (int)((60000u * (uint32_t)(n - 1) + span / 2u) / span);
    a->bpm = bpm < 40 ? 40 : bpm > 240 ? 240 : bpm;
    return n;
}
