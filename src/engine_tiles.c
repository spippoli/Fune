/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* K13: each built-in engine's face on a TRACKS tile, a small picture of how it sounds now, drawn from
 * its own values through the host's KDraw (the same lent pen a plugin's picture has: lines and fills in the frame, clipped, a budget
 * a frame). Integers only (the FM-1 has no FPU). The level (0..100, how loud the track just sounded) opens the picture up and lights
 * its line; a quiet track keeps a still, dim face. DRUM has none: its tile keeps the lanes' hits. */
#include "k_tiles.h"
#include "kreisel_plugin_ui.h"

/* a sine, 1024 a turn, -256..256: a quarter's 17 points and a line between them */
static int isin(int ph)
{
    static const int16_t Q[17] = {0, 25, 50, 74, 98, 121, 142, 162, 181, 198, 213, 226, 237, 245, 251, 255, 256};
    int q, i, f, s;
    ph &= 1023; q = ph >> 8; i = ph & 255;
    if (q & 1) i = 256 - i;
    f = i & 15; i >>= 4;
    s = i >= 16 ? 256 : Q[i] + ((Q[i + 1] - Q[i]) * f >> 4);
    return q >= 2 ? -s : s;
}
/* a stroke of a curve: the host's line (columns of plain fills cost more on the FM-1: measured, tools/bench_arm64/tiles.sh) */
static void seg(const KDraw *g, int x0, int y0, int x1, int y1, int col) { g->line(g, x0, y0, x1, y1, col); }
static int val(const int16_t *v, int n, int i, int def) { return i < n ? v[i] : def; }
static int lit_col(int level) { return level > 6 ? K_COL_ACCENT : K_COL_TEXT; }
static int amp_of(int level) { return 150 + (level > 100 ? 100 : level) * 106 / 100; }   /* (of 256: still 60 %, sounding up to all) */

/* a cycle's value, -256..256, at ph (0..1023): 0 saw, 1 square, 2 triangle, 3 sine, 4..6 pulses of 12, 25, 37 %, 7 noise */
static int shape_at(int shape, int ph, int duty)
{
    ph &= 1023;
    switch (shape) {
    case 0: return 256 - ph / 2;
    case 1: return ph < 512 ? 256 : -256;
    case 2: return ph < 512 ? -256 + ph : 768 - ph;
    case 3: return isin(ph);
    case 4: case 5: case 6: { static const int D[3] = {123, 256, 379}; return ph < D[shape - 4] ? 256 : -256; }
    case 8: return ph < duty ? 256 : -256;
    case 7: { unsigned r = (unsigned)ph * 2654435761u; return (int)(r >> 23) - 256; }
    default: return 0;
    }
}
/* the shape as a line across x0 .. x0 + w, cycles of it, its height amp (of 256) of h / 2 about y0 + h / 2 */
static void wave(const KDraw *g, int x0, int y0, int w, int h, int shape, int cycles, int amp, int duty, int col)
{
    int i, px = -1, py = 0;
    const int mid = y0 + h / 2, half = h / 2 - 1;
    if (w < 4 || h < 4) return;
    for (i = 0; i <= w - 1; i += 2) {
        const int ph = i * cycles * 1024 / (w - 1), y = mid - shape_at(shape, ph, duty) * amp / 256 * half / 256;
        if (px >= 0) seg(g, px, py, x0 + i, y, col);
        px = x0 + i; py = y;
    }
}

/* Retro: its first oscillator's wave, as loud as LVL1, and the filter's curve, the knee at CUT, a bump as high as RES */
void k_tile_retro(const KDraw *g, const int16_t *v, int n, int level)
{
    const int w = g->w, h = g->h, ww = w * 3 / 5, fx = ww + 6, fw = w - fx - 2, cut = val(v, n, 12, 100), res = val(v, n, 13, 0);
    static const int8_t SH[7] = {0, 1, 2, 3, 4, 5, 6};
    const int sh = SH[val(v, n, 4, 0) % 7];
    int i, px = -1, py = 0, knee;
    wave(g, 2, 2, ww - 2, h - 4, sh, 2, amp_of(level) * (40 + val(v, n, 5, 110)) / 167, 0, lit_col(level));
    if (fw < 8) return;
    g->fill(g, fx - 3, 3, 1, h - 6, K_COL_LINE);   /* (a hairline between the two) */
    knee = fw * cut / 127;
    for (i = 0; i <= fw; i += 2) {   /* flat to the knee, the bump at it, falling after */
        int y = h / 3, d = i - knee;
        if (d > -fw / 6 && d < fw / 6) y -= (res * (h / 3 - 2) / 127) * (fw / 6 - (d < 0 ? -d : d)) / (fw / 6 + 1);
        if (d > 0) y += d * (h - h / 3) * 2 / (fw + 1);
        if (y > h - 3) y = h - 3;
        if (px >= 0) seg(g, px, py, fx + i, y, K_COL_TEXT);
        px = fx + i; py = y;
    }
}
/* Phase: a cosine bent by DCW1 (its first half squeezed toward the knee), two cycles */
void k_tile_phase(const KDraw *g, const int16_t *v, int n, int level)
{
    const int w = g->w - 4, h = g->h - 4, d = val(v, n, 6, 64), k = 512 - d * 440 / 127, amp = amp_of(level), half = h / 2 - 1;
    int i, px = -1, py = 0;
    for (i = 0; i <= w; i += 2) {
        int ph = (i * 2 * 1024 / (w + 1)) & 1023, q, y;
        q = ph < k ? ph * 512 / k : 512 + (ph - k) * 512 / (1024 - k);
        y = 2 + h / 2 + isin(q + 256) * amp / 256 * half / 256;   /* (-cos) */
        if (px >= 0) seg(g, px, py, 2 + i, y, lit_col(level));
        px = 2 + i; py = y;
    }
}
/* Trio: its three oscillators, a row each, as loud as their levels */
void k_tile_trio(const KDraw *g, const int16_t *v, int n, int level)
{
    static const int8_t SH[6] = {2, 0, 8, 7, 0, 8};   /* TRI SAW PLS NOI S&T P&S (the pairs: their first) */
    const int rh = (g->h - 2) / 3, duty = 128 + val(v, n, 7, 64) * 768 / 127;
    int r;
    if (rh < 6) {   /* (a short tile, the Zero's: the first oscillator alone, the whole height) */
        const int s = val(v, n, 4, 0);
        wave(g, 2, 1, g->w - 4, g->h - 2, SH[(s < 0 ? 0 : s) % 6], 3, amp_of(level) * val(v, n, 8, 100) / 127, duty, lit_col(level));
        return;
    }
    for (r = 0; r < 3; r++) {
        const int s = val(v, n, 4 + r, 0), lv = val(v, n, 8 + r, 100);
        wave(g, 2, 1 + r * rh, g->w - 4, rh, SH[(s < 0 ? 0 : s) % 6], 3, amp_of(level) * lv / 127, duty, r == 0 ? lit_col(level) : K_COL_TEXT);
    }
}
/* Lofi: its wave in coarse steps: as few levels as CRSH leaves, held as long as SRATE asks; DUTY the pulse's */
void k_tile_lofi(const KDraw *g, const int16_t *v, int n, int level)
{
    static const int8_t LV[8] = {16, 12, 10, 8, 6, 4, 3, 2};
    static const int16_t DU[4] = {128, 256, 512, 768};
    const int wv = val(v, n, 0, 0), crsh = val(v, n, 2, 0) & 7, hold = 3 + val(v, n, 3, 0) * 6 / 127, w = g->w - 4, h = g->h - 4;
    const int sh = wv == 0 ? 8 : wv == 1 ? 2 : wv == 2 ? 0 : 7, levels = LV[crsh], amp = amp_of(level);
    int i, py = -1;
    for (i = 0; i + hold <= w; i += hold) {
        int s = shape_at(sh, i * 2 * 1024 / (w + 1), DU[val(v, n, 1, 2) & 3]) * amp / 256, q, y;
        q = (s + 256) * (levels - 1) / 512;   /* (a level of levels) */
        y = 2 + (h - 2) - q * (h - 2) / (levels - 1);
        g->fill(g, 2 + i, y, hold, 2, lit_col(level));
        if (py >= 0 && py != y) g->fill(g, 2 + i, py < y ? py : y, 1, (py < y ? y - py : py - y) + 2, K_COL_MID);
        py = y;
    }
}
/* Organ: its nine drawbars, pulled down as far as they are set, a cap at each end */
void k_tile_organ(const KDraw *g, const int16_t *v, int n, int level)
{
    const int gap = 3, bw = (g->w - 4 - 8 * gap) / 9, h = g->h - 6;
    int k;
    if (bw < 2) return;
    for (k = 0; k < 9; k++) {
        const int b = val(v, n, 3 + k, 0), x = 2 + k * (bw + gap), len = (b < 0 ? 0 : b > 8 ? 8 : b) * h / 8;
        g->fill(g, x, 2, bw, 1, K_COL_LINE);   /* (its slot) */
        if (len > 2) g->fill(g, x + bw / 4, 3, bw - bw / 2 > 1 ? bw - bw / 2 : 1, len - 2, K_COL_MID);
        g->fill(g, x, 3 + (len > 2 ? len - 2 : 0), bw, 3, b ? lit_col(level) : K_COL_LINE);
    }
}
/* Digital (FM2): its two operators (OP2 over OP1), the link as thick as INDEX, a loop on OP2 for FEED; beside them the wave they make:
 * a sine whose phase OP2 pushes by INDEX at RATIO */
void k_tile_fm2(const KDraw *g, const int16_t *v, int n, int level)
{
    static const int8_t RN[8] = {1, 1, 2, 3, 4, 6, 8, 16}, RD[8] = {2, 1, 1, 1, 1, 1, 1, 1};
    const int r = val(v, n, 2, 1) & 7, idx = val(v, n, 4, 50), fb = val(v, n, 6, 0), h = g->h, s = h / 3 > 12 ? 12 : h / 3;
    const int ox = 4, wx = ox + s + 10, w = g->w - wx - 2, amp = amp_of(level), half = (h - 4) / 2 - 1;
    int i, k, px = -1, py = 0;
    /* the operators: two squares, OP2 on top */
    for (k = 0; k < 2; k++) {
        const int y = k ? h - 3 - s : 2;
        g->fill(g, ox, y, s + 1, 1, K_COL_TEXT); g->fill(g, ox, y + s, s + 1, 1, K_COL_TEXT);
        g->fill(g, ox, y, 1, s + 1, K_COL_TEXT); g->fill(g, ox + s, y, 1, s + 1, K_COL_TEXT);
    }
    if (h - 5 - 2 * s > 0) g->fill(g, ox + s / 2 - 1, 2 + s, 1 + idx * 3 / 127, h - 5 - 2 * s, lit_col(level));   /* the link */
    if (fb > 0 && s > 4) { const int fx = ox + s + 3; g->fill(g, ox + s, 4, 4, 1, K_COL_MID); g->fill(g, fx, 4, 1, s - 3, K_COL_MID); g->fill(g, ox + s, s, 4, 1, K_COL_MID); }
    for (i = 0; i <= w; i += 2) {
        const int ph = i * 2 * 1024 / (w + 1), m = isin(ph * RN[r] / RD[r]) * idx / 64, y = 2 + (h - 4) / 2 - isin(ph + m) * amp / 256 * half / 256;
        if (px >= 0) seg(g, px, py, wx + i, y, lit_col(level));
        px = wx + i; py = y;
    }
}
/* FM6: six operator squares, lit by the algorithm number. */
void k_tile_fm6(const KDraw *g, const int16_t *v, int n, int level)
{
    const int alg = val(v, n, 1, 5), h = g->h;
    int i, s = h / 4;
    if (s > 8) s = 8;
    if (s < 2 || g->w < 3 + 3 * (s + 2) || h < 2 + 2 * (s + 2)) return;   /* (a small tile: the notes stay) */
    for (i = 0; i < 6; i++) {
        const int x = 2 + (i % 3) * (s + 2), y = 1 + (i / 3) * (s + 2);
        g->fill(g, x, y, s, s, (alg + i) & 1 ? lit_col(level) : K_COL_MID);
    }
}
/* Formant: a mouth, as open and as wide as the vowel (VOWL: A E I O U along its range) puts it, opening further as it sounds */
void k_tile_formant(const KDraw *g, const int16_t *v, int n, int level)
{
    static const uint8_t W[5] = {90, 92, 100, 56, 36}, H[5] = {100, 62, 34, 90, 60};   /* A E I O U: width, height, % */
    const int vo = val(v, n, 0, 0), pos = vo * 4 * 64 / 127, a = pos >> 6, f = pos & 63, b = a < 4 ? a + 1 : 4;
    const int ww = (W[a] * (64 - f) + W[b] * f) / 64, hh = (H[a] * (64 - f) + H[b] * f) / 64;
    const int cx = g->w / 2, cy = g->h / 2, rx0 = g->h * 2 < g->w / 2 ? g->h * 2 : g->w / 2 - 4, rx = rx0 * ww / 100, ry0 = (g->h / 2 - 1) * hh / 100;
    const int ry = ry0 * (75 + (level > 100 ? 100 : level) * 25 / 100) / 100;   /* (a mouth's proportions: no wider than twice the tile is tall) */
    int i, px = 0, pu = 0, pd = 0;
    for (i = 0; i <= 24; i++) {   /* the lips, left to right: the upper and the lower, the inside darker between */
        const int ph = 512 - i * 512 / 24, x = cx + isin(ph + 256) * rx / 256, dy = isin(ph) * (ry > 1 ? ry : 1) / 256, u = cy - dy, d = cy + dy;
        if (i) {
            if (x > px && d - u > 3) g->fill(g, px, u + 2, x - px, d - u - 3, K_COL_LINE);
            seg(g, px, pu, x, u, lit_col(level));
            seg(g, px, pd, x, d, lit_col(level));
        }
        px = x; pu = u; pd = d;
    }
}
