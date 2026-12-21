/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* FM6: six sine operators, 32 algorithms. The algorithm flag bytes are the DX7 routing
 * as published in music-synthesizer-for-android (Google Inc., Apache-2.0): each byte is
 * an input bus, an output bus, a carrier add, and feedback. This file reimplements the
 * routing in integer C. It does not include Felucca's FM6 engine.
 *
 * SOUND P_E0 PITCH, 1 ALG, 2 FB, 3 OP. The operator in hand's RATIO LEVL ATK REL are
 * KApp.fm6 / KAudio.fm6, shown on EDIT. A track plays at most 3 voices: six operators
 * are heavier than the other engines, and the load guard can lower that further. */

/* Apache-2.0, Google Inc. 2012, music-synthesizer-for-android FmCore::algorithms. */
static const uint8_t FM6_ALG[32][6] = {
    {0xc1, 0x11, 0x11, 0x14, 0x01, 0x14}, {0x01, 0x11, 0x11, 0x14, 0xc1, 0x14},
    {0xc1, 0x11, 0x14, 0x01, 0x11, 0x14}, {0xc1, 0x11, 0x94, 0x01, 0x11, 0x14},
    {0xc1, 0x14, 0x01, 0x14, 0x01, 0x14}, {0xc1, 0x94, 0x01, 0x14, 0x01, 0x14},
    {0xc1, 0x11, 0x05, 0x14, 0x01, 0x14}, {0x01, 0x11, 0xc5, 0x14, 0x01, 0x14},
    {0x01, 0x11, 0x05, 0x14, 0xc1, 0x14}, {0x01, 0x05, 0x14, 0xc1, 0x11, 0x14},
    {0xc1, 0x05, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x05, 0x14, 0xc1, 0x14},
    {0xc1, 0x05, 0x05, 0x14, 0x01, 0x14}, {0xc1, 0x05, 0x11, 0x14, 0x01, 0x14},
    {0x01, 0x05, 0x11, 0x14, 0xc1, 0x14}, {0xc1, 0x11, 0x02, 0x25, 0x05, 0x14},
    {0x01, 0x11, 0x02, 0x25, 0xc5, 0x14}, {0x01, 0x11, 0x11, 0xc5, 0x05, 0x14},
    {0xc1, 0x14, 0x14, 0x01, 0x11, 0x14}, {0x01, 0x05, 0x14, 0xc1, 0x14, 0x14},
    {0x01, 0x14, 0x14, 0xc1, 0x14, 0x14}, {0xc1, 0x14, 0x14, 0x14, 0x01, 0x14},
    {0xc1, 0x14, 0x14, 0x01, 0x14, 0x04}, {0xc1, 0x14, 0x14, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x14, 0x04, 0x04, 0x04}, {0xc1, 0x05, 0x14, 0x01, 0x14, 0x04},
    {0x01, 0x05, 0x14, 0xc1, 0x14, 0x04}, {0x04, 0xc1, 0x11, 0x14, 0x01, 0x14},
    {0xc1, 0x14, 0x01, 0x14, 0x04, 0x04}, {0x04, 0xc1, 0x11, 0x14, 0x04, 0x04},
    {0xc1, 0x14, 0x04, 0x04, 0x04, 0x04}, {0xc4, 0x04, 0x04, 0x04, 0x04, 0x04},
};

typedef struct {
    uint32_t ph[6];
    int32_t env[6];          /* Q15 */
    int32_t fb0, fb1;
    uint8_t seen;
} fm6_voice_t;
static fm6_voice_t fm6_v[NPART][NVOICE];
static int32_t fm6_gain[6], fm6_astep[6], fm6_rstep[6];
static int16_t fm6_opv[NPART][6][4];   /* filled by k_audio_sync */

static void kfm6_note_on(track_t *t, voice_t *v)
{
    const int ti = (int)(t - trk), vi = (int)(v - t->v);
    fm6_voice_t *s;
    int i;
    if ((unsigned)ti >= NPART || (unsigned)vi >= NVOICE) return;
    s = &fm6_v[ti][vi];
    if (!s->seen) {
        for (i = 0; i < 6; i++) { s->ph[i] = 0; s->env[i] = 0; }
        s->fb0 = s->fb1 = 0;
    }
    s->seen = 1;
}

static void kfm6_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int ti = (int)(t - trk), vi = (int)(v - t->v);
    const int alg = clamp(t->p[P_E1], 1, 32) - 1;
    const int fb = clamp(t->p[P_E2], 0, 7);
    const uint8_t *flags = FM6_ALG[alg];
    fm6_voice_t *s;
    uint32_t i;
    int op;
    if ((unsigned)ti >= NPART || (unsigned)vi >= NVOICE) return;
    s = &fm6_v[ti][vi];
    {   /* gains and steps once a block: the FM-1 has no divider in the sample loop */
        int opb;
        for (opb = 0; opb < 6; opb++) {
            fm6_gain[opb] = v->gate ? fm6_opv[ti][opb][1] * 331 : 0;
            fm6_astep[opb] = 64 + fm6_opv[ti][opb][2] * 24;
            fm6_rstep[opb] = 32 + (99 - fm6_opv[ti][opb][3]) * 16;
        }
    }
    for (i = 0; i < n; i++) {
        int32_t bus[3] = {0, 0, 0}, mix = 0;
        uint8_t has[3] = {1, 0, 0};
        for (op = 0; op < 6; op++) {
            const uint8_t f = flags[op];
            const int inb = (f >> 4) & 3, outb = f & 3, add = f & 4;
            const int ratio = fm6_opv[ti][op][0];
            uint32_t inc = m->inc;
            int32_t mod = 0, y, target;
            if (ratio <= 0) inc >>= 1;
            else inc *= (uint32_t)ratio;
            if ((f & 0xc0) == 0xc0) mod = ((s->fb0 + s->fb1) >> 1) * fb;
            else if (inb && has[inb]) mod = bus[inb];
            target = fm6_gain[op];
            if (s->env[op] < target) {
                s->env[op] += fm6_astep[op];
                if (s->env[op] > target) s->env[op] = target;
            } else if (s->env[op] > target) {
                s->env[op] -= fm6_rstep[op];
                if (s->env[op] < target) s->env[op] = target;
            }
            y = sine_i(s->ph[op] + (uint32_t)(mod << 8));
            y = (y * (s->env[op] >> 8)) >> 7;
            s->ph[op] += inc;
            if ((f & 0xc0) == 0xc0) { s->fb1 = s->fb0; s->fb0 = y; }
            if (add) mix += y;
            else if (outb) {
                if (has[outb]) bus[outb] += y;
                else bus[outb] = y;
                has[outb] = 1;
            }
        }
        out[i] += voice_amp(mix >> 1, m, i);
    }
}

static const engine_t ENG_KFM6 = {
    .name = K_ENGINE_NAME_KFM6,
    .page_title = {"ALGO", "OPER"},
    .note_on = kfm6_note_on,
    .render = kfm6_render,
    .knob = {P_E1, P_E2, P_E5, P_E4},
    .poly = 3,
};
