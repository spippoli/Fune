/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* SONG: the chain, an entry a column, the tracks as lanes of its scene's patterns. */
#include "draw_int.h"
#include "draw_livefx.h"

/* SONG as the track view shows the tracks, after Logic Pro's pattern regions and Felucca 2.0's timeline: one well, the four tracks as
 * lanes (no names, no line: the regions carry the track's colour), the chain's entries left to right under a thin ruler of their
 * scene's number and bars (5x4: scene 5, four bars). In a lane each entry is a block in the track's colour, the pattern's letter at its
 * top left, the pattern in miniature inside it (a note's height for a synth, the lanes hit for a drum track). A resting track ("-") is
 * the empty lane with a faint line. After the last entry its end: Stop or Loop. The entry in hand: its column a little lighter; the one
 * playing framed white, its playhead across it over its bars. The strip of scenes and mutes (GLO held) is draw_strip. */
static void song_mini(const KApp *a, int t, int pat, int x, int y, int w, int h, uint32_t ink)
{
    int i, lo = 127, hi = 0, drum = k_is_drum(a, t);
    uint16_t on = a->steps[t][pat];
    if (w < 4 || h < 3) return;
    for (i = 0; i < K_STEPS; i++)
        if ((on >> i) & 1) { int n = step_top(a, t, pat, i); if (n < lo) lo = n; if (n > hi) hi = n; }
    for (i = 0; i < K_STEPS; i++) {
        int cx = x + i * w / K_STEPS, cw = x + (i + 1) * w / K_STEPS - cx, by, bh = 2;
        if (drum) {
            int l, hits = 0;
            for (l = 0; l < K_LANES; l++) hits += (k_lanes(a, t, pat)[l] >> i) & 1;   /* (that pattern's lanes) */
            if (!hits) continue;
            bh = 2 + hits * (h - 2) / K_LANES;
            by = y + h - bh;
        } else {
            if (!((on >> i) & 1)) continue;
            by = hi > lo ? y + (h - 2) * (hi - step_top(a, t, pat, i)) / (hi - lo) : y + (h - 2) / 2;
        }
        g_fill(&cv, cx, by, cw > 1 ? cw - 1 : 1, bh, ink);
    }
}
static int strip_docked;   /* SONG drew the strip at its foot this frame (a device with a pointer) */
void page_song(KApp *a)
{
    const int desk = (prof->input & K_IN_MOUSE) != 0, dock = (prof->input & (K_IN_MOUSE | K_IN_TOUCH)) != 0;
    int r, c, hw = desk ? 22 : 4, ruler = g_text_h(GF_S) + 2;   /* (no names, no line: the regions are in the track's colour; a desktop: a chip a track) */
    KRect w = pic;
    if (dock) {   /* a pointer: the strip at the foot, its squares to tap (the scenes, the mutes, the solos) */
        const int sh = strip_h();
        w.h = (int16_t)(w.h - sh - 4);
        draw_strip_at(a, (KRect){w.x, (int16_t)(w.y + w.h + 4), w.w, (int16_t)sh});
        strip_docked = 1;
    }
    int rx = w.x + hw, rw = w.w - hw - 4, top = w.y + 2 + ruler, lh = (w.y + w.h - 3 - top) / K_TRACKS;
    const int len = k_chain_len(a), foc = a->focused < a->focus_count && a->focus[a->focused].kind == K_NODE_SCENE ? a->focus[a->focused].index : -1;
    const int off = a->song_off, end = off + K_SONG_VIS;   /* the window: entries off .. end - 1 (the chain's end: column len) */
    const int playing = a->chain_play && a->playing && a->chain_pos >= 0 && a->chain_pos < len;
    char b[12];
    well(w);
#define SX(c) (rx + ((c) - off) * rw / K_SONG_VIS)
    for (c = off; c < end; c++) {   /* the ruler: the scenes' numbers and bars; the entries' boundaries faint across the lanes */
        const int x0 = SX(c), x1 = SX(c + 1), sel = k_selected(a, K_SEL_SCENE) == c, lit = playing && c == a->chain_pos;
        song_col_hdr[c - off] = (KRect){0, 0, 0, 0};
        if (c > len) continue;
        if (c > off) g_fill(&cv, x0, top, 1, K_TRACKS * lh, k_mix(th.bg, th.text, 10));
        if (c == len) snprintf(b, sizeof b, "End");
        else {
            snprintf(b, sizeof b, "%dx%d", a->chain[c].scene + 1, a->chain[c].bars);
            if (g_text_w(GF_S, b) > x1 - x0 - 2) snprintf(b, sizeof b, "%d", a->chain[c].scene + 1);   /* (too narrow: the scene alone) */
        }
        song_col_hdr[c - off] = (KRect){(int16_t)x0, (int16_t)(w.y + 1), (int16_t)(x1 - x0), (int16_t)ruler};
        if (sel || lit) g_rrect(&cv, x0 + 2, w.y + 1, x1 - x0 - 4, ruler, 4, lit ? th.text : th.sel);
        g_text_box(&cv, x0, w.y + 2 - (sel || lit), x1 - x0, ruler, GF_S, b, sel || lit ? th.ink : foc == c ? th.text : th.dim, 0);   /* (in a pill: 1 px up) */
    }
    g_fill(&cv, w.x + 4, top - 1, w.w - 8, 1, k_mix(th.bg, th.text, 14));
    for (r = 0; r < K_TRACKS; r++) {
        int y = top + r * lh, cur = r == a->track;
        uint32_t hue = track_hue(r);
        if (r) g_fill(&cv, rx, y, rw, 1, k_mix(th.bg, th.text, 8));
        if (desk) {   /* the track's chip: its number in its colour */
            char nb[4]; snprintf(nb, sizeof nb, "%d", r + 1);
            g_rrect(&cv, w.x + 2, y + 2, hw - 3, lh - 4, 4, k_mix(th.bg, hue, 35));
            g_text_box(&cv, w.x + 2, y + 2, hw - 3, lh - 4, GF_S, nb, th.text, 0);
        }
        for (c = off; c < end && c < len; c++) {   /* each entry: its scene's cell on this track, a block of its own */
            const int x0 = SX(c) + 1, x1 = SX(c + 1) - 1, s = a->chain[c].scene, pat = s < K_SCENES ? a->scene[s][r] : K_SCENE_FREE;
            const int lit = foc == c;
            uint32_t face, ink;
            if (pat >= 4) {   /* resting (or a scene not used): the empty lane */
                g_fill(&cv, x0 + 2, y + lh / 2, x1 - x0 - 4, 1, k_mix(th.bg, th.text, pat == K_SCENE_REST ? 14 : 7));
                continue;
            }
            face = lit ? hue : cur ? k_mix(hue, th.bg, 30) : k_mix(hue, th.bg, 55);
            ink = lit ? th.ink : k_mix(hue, 0xFFFFFF, cur ? 55 : 35);
            g_rrect(&cv, x0, y + 2, x1 - x0, lh - 4, 3, face);   /* the block, flat */
            if (c > off && a->chain[c - 1].scene < K_SCENES && a->scene[a->chain[c - 1].scene][r] == pat)
                g_fill(&cv, x0, y + 2, 3, lh - 4, face);   /* the same pattern beside it: that side square, */
            if (c + 1 < end && c + 1 < len && a->chain[c + 1].scene < K_SCENES && a->scene[a->chain[c + 1].scene][r] == pat)
                g_fill(&cv, x1 - 3, y + 2, 3, lh - 4, face);   /* a run reads (--|--) */
            b[0] = (char)('A' + pat); b[1] = 0;
            g_text(&cv, x0 + 3, y + 2, GF_S, b, lit ? th.ink : k_mix(hue, 0xFFFFFF, 70));
            {   const int sx = x0 + 2, sw = x1 - 2 - sx, my = y + 2 + g_text_h(GF_S) + 1;
                song_mini(a, r, pat, sx, my, sw, y + lh - 5 - my, ink); }
        }
    }
    if (len >= off && len < end) {   /* the chain's end: Stop or Loop */
        const int x0 = SX(len), x1 = SX(len + 1);
        g_text_box(&cv, x0, top, x1 - x0, K_TRACKS * lh, GF_S, a->chain_loop ? "Loop" : "Stop", foc == len ? th.text : th.dim, 0);
    }
    for (c = off; c < end && c <= len; c++) k_set_bounds(a, K_NODE_SCENE, c, (KRect){(int16_t)SX(c), (int16_t)top, (int16_t)(SX(c + 1) - SX(c)), (int16_t)(K_TRACKS * lh)});
    if (foc >= off && foc < end && (prof->input & K_IN_KNOBS)) {   /* the entry SELECT is on (its knobs set it): its column a little lighter */
        const int x0 = SX(foc), x1 = SX(foc + 1);
        g_rrect_a(&cv, x0 + 1, top + 1, x1 - x0 - 2, K_TRACKS * lh - 2, 3, 0xFFFFFF, 48);
    }
    if (playing && a->chain_pos >= off && a->chain_pos < end) {   /* the entry playing: framed white, its playhead across it over its bars */
        const int e = a->chain_pos, x0 = SX(e), x1 = SX(e + 1), hh = K_TRACKS * lh, bars = a->chain[e].bars ? a->chain[e].bars : 1;
        int done = (int)a->bars_played - 1 - (int)a->chain_bar0, px;
        done = done < 0 ? 0 : done >= bars ? bars - 1 : done;
        px = x0 + 2 + (x1 - x0 - 4) * (done * K_STEPS + (a->step < 0 ? 0 : a->step)) / (bars * K_STEPS);
        g_fill(&cv, x0, top, x1 - x0, 1, th.text); g_fill(&cv, x0, top + hh - 1, x1 - x0, 1, th.text);
        g_fill(&cv, x0, top, 1, hh, th.text); g_fill(&cv, x1 - 1, top, 1, hh, th.text);
        g_fill(&cv, px, top + 1, 1, hh - 2, th.text);
    }
    if (k_selected(a, K_SEL_SCENE) >= off && k_selected(a, K_SEL_SCENE) < end && k_selected(a, K_SEL_SCENE) < len) {   /* the selection: a veil over its column */
        const int si = k_selected(a, K_SEL_SCENE), x0 = SX(si), x1 = SX(si + 1);
        g_rrect_a(&cv, x0, top, x1 - x0, K_TRACKS * lh, 3, th.sel, 50);
    }
}
#undef SX

/* The strip: GLO held K_STRIP_MS, it rises from the bottom of the screen, laid out as the keys
 * are: the sixteen scenes on the white keys (empty: a faint outline; used: the tracks' patterns as stripes in their colours, a rest
 * dark; the one sounding lit and framed; the one waiting framed, blinking), above them the black keys, the first four the tracks'
 * mutes (sounding: the track's colour; silenced by a solo or a rest: dimmed; muted: dark), the next four their solos (lit while
 * soloed), the rest faint. No words. A device with a pointer: SONG shows it docked at its foot (draw_strip_at). */
KRect strip_sq[16], strip_bk[11];   /* (a tap on one: ui_touch) */
static const uint8_t BLACK_GAP[11] = {0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14};   /* the white key each black key follows (F# G# A# C# D# ...) */
int strip_h(void) { return cv.w >= 400 ? 64 : 52; }
void draw_strip_at(const KApp *a, KRect box)
{
    const int pad = 4, x0 = box.x + pad, wd = box.w - 2 * pad, ww = wd / 16, bh = (box.h - 3 * pad) * 2 / 5, wh = box.h - 3 * pad - bh;
    const int wy = box.y + 2 * pad + bh, by = box.y + pad, blink = (now / 300u) & 1u;
    int i, t;
    g_rrect_frame(&cv, box.x, box.y, box.w, box.h, 6, k_mix(th.surf, th.text, 22), th.surf);
    for (i = 0; i < 16; i++) {   /* the white keys: the scenes */
        const int x = x0 + i * wd / 16 + 1, w = ww - 2, used = i < K_SCENES && k_scene_used(a, i), on = a->scene_now == i, wait = a->scene_next == i;
        strip_sq[i] = (KRect){(int16_t)x, (int16_t)wy, (int16_t)w, (int16_t)wh};
        if (!used) { g_rrect_frame(&cv, x, wy, w, wh, 3, k_mix(th.surf, th.text, wait && !blink ? 90 : 18), th.surf); continue; }
        g_rrect(&cv, x, wy, w, wh, 3, on ? k_mix(th.surf, th.text, 30) : k_mix(th.surf, th.text, 10));
        for (t = 0; t < K_TRACKS; t++) {   /* the tracks' stripes, a row a track (as SONG's lanes) */
            const int sy = wy + 3 + t * (wh - 6) / K_TRACKS, sh = wy + 3 + (t + 1) * (wh - 6) / K_TRACKS - sy, c = a->scene[i][t];
            if (c < 4) g_fill(&cv, x + 3, sy, w - 6, sh > 2 ? sh - 1 : 1, on ? track_hue(t) : k_mix(track_hue(t), th.surf, 30));
        }
        if (on || (wait && !blink)) {   /* framed: the one sounding, the one waiting (blinking) */
            g_fill(&cv, x, wy, w, 1, th.text); g_fill(&cv, x, wy + wh - 1, w, 1, th.text);
            g_fill(&cv, x, wy, 1, wh, th.text); g_fill(&cv, x + w - 1, wy, 1, wh, th.text);
        }
    }
    for (i = 0; i < 11; i++) {   /* the black keys: mutes, solos, the rest faint */
        const int cx = x0 + (BLACK_GAP[i] + 1) * wd / 16, w = ww * 2 / 3, x = cx - w / 2;
        strip_bk[i] = (KRect){(int16_t)x, (int16_t)by, (int16_t)w, (int16_t)bh};
        if (i < 4 && i < K_TRACKS) {
            const int lv = k_glo_key_level(a, 16 + i) >= 0 ? k_glo_key_level(a, 16 + i) : (a->mute >> i & 1) ? 0 : 64;
            if (lv) g_rrect(&cv, x, by, w, bh, 3, lv >= 64 ? track_hue(i) : k_mix(track_hue(i), th.surf, 70));
            else g_rrect_frame(&cv, x, by, w, bh, 3, k_mix(track_hue(i), th.surf, 50), th.surf);
        } else if (i >= 4 && i < 8 && i - 4 < K_TRACKS) {
            if (a->solo >> (i - 4) & 1) g_rrect(&cv, x, by, w, bh, 3, track_hue(i - 4));
            else g_rrect_frame(&cv, x, by, w, bh, 3, k_mix(track_hue(i - 4), th.surf, 50), th.surf);
        } else g_rrect_frame(&cv, x, by, w, bh, 3, k_mix(th.surf, th.text, 10), th.surf);
    }
}
/* HOME's strip: HOME held a moment, alone: what HOME + a control does, as
 * the control's cap and a picture, two rows of three. SELECT the track (the tracks' colours, the one in hand bright), K1-4 the default,
 * PLAY on from where it stopped, REC undo, SAVE the page's tools, GLO the settings. No words */
static int home_strip_h(void) { return 2 * 16 + 3 * 5; }
static int home_pic_w(int k) { return k == 2 ? 19 : 16; }
static void home_pic(const KApp *a, int k, int x, int y)
{
    switch (k) {
    case 0: {   /* the track: the tracks' colours, the one in hand bright */
        const int bw = 16 / K_TRACKS > 1 ? 16 / K_TRACKS : 2;
        int t;
        for (t = 0; t < K_TRACKS; t++) g_fill(&cv, x + t * bw, y + 2, bw - 1, 12, t == a->track ? track_hue(t) : k_mix(track_hue(t), th.surf, 45));
        break; }
    case 1: g_icon(&cv, x, y, 16, GI_T_INIT, th.mid); break;
    case 2: g_fill(&cv, x, y + 2, 2, 12, th.mid); g_icon(&cv, x + 3, y, 16, GI_PLAY, th.mid); break;   /* on from where it stopped */
    case 3: g_icon(&cv, x, y, 16, GI_T_UNDO, th.mid); break;
    case 4: g_icon(&cv, x, y, 16, GI_T_TOOLS, th.mid); break;   /* (the page's tools) */
    default: g_icon(&cv, x, y, 16, GI_CONFIG, th.mid); break;   /* the settings */
    }
}
static void draw_home_strip(const KApp *a, KRect box)
{
    static const char *const CAP[6] = {"SELECT", "K1-4", "PLAY", "REC", "SAVE", "GLO"};
    int r, k;
    g_rrect_frame(&cv, box.x, box.y, box.w, box.h, 6, k_mix(th.surf, th.text, 22), th.surf);
    for (r = 0; r < 2; r++) {
        const int y = box.y + 5 + r * 21, avail = box.w - 8;
        int sum = 0, narrow = 0, gap, x;
        for (k = r * 3; k < r * 3 + 3; k++) sum += keycap_w(CAP[k]) + 3 + home_pic_w(k);
        if (sum > avail - 8) { narrow = 1; sum = 0; for (k = r * 3; k < r * 3 + 3; k++) sum += keycap_w(CAP[k]) - 6 + 3 + home_pic_w(k); }
        gap = (avail - sum) / 4;
        x = box.x + 4 + gap;
        for (k = r * 3; k < r * 3 + 3; k++) {
            x += (narrow ? keycap_n(x, y, CAP[k], 1) : keycap(x, y, CAP[k], 1)) + 3;
            home_pic(a, k, x, y);
            x += home_pic_w(k) + gap;
        }
    }
}
void draw_strip(const KApp *a)
{
    {   const int hr = k_strip_rise(a, now) ? 0 : k_home_strip_rise(a, now), hh = home_strip_h();
        if (hr) { draw_home_strip(a, (KRect){(int16_t)2, (int16_t)(cv.h - 2 - hh * hr / 256), (int16_t)(cv.w - 4), (int16_t)hh}); return; }
    }
    const int rise = k_strip_rise(a, now), h = strip_h();
    if (rise && a->group_held == K_GROUP_FX) { draw_live_surface(a, rise); return; }   /* FX held: Live FX's surface (draw_livefx.c) */
    int i;
    if (!rise) {   /* (down: no squares to tap, but SONG's docked ones) */
        if (!strip_docked) { for (i = 0; i < 16; i++) strip_sq[i].w = 0; for (i = 0; i < 11; i++) strip_bk[i].w = 0; }
        strip_docked = 0;
        return;
    }
    strip_docked = 0;
    draw_strip_at(a, (KRect){(int16_t)2, (int16_t)(cv.h - 2 - h * rise / 256), (int16_t)(cv.w - 4), (int16_t)h});
}
