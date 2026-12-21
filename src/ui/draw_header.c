/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The header (the track, the page, the transport, the preset), the second header, the balloons and hints, the keycaps,
 * and SAVE's question. */
#include "draw_int.h"

/* -------------------------------------------------------------- header --- */
/* the second header: the engine (its icon and name) and the preset (no presets yet: the number is the sound's) */
void draw_header2(const KApp *a)
{
    char b[24];
    int cy = LINE_Y + 1 + (HEAD2_H - 1) / 2, k = a->sound[a->track], w;
    g_icon2(&cv, MARGIN, cy - 10, 20, (GIcon)engine_icon(k), k_mix(th.bg, th.text, 22), th.text);
    g_text(&cv, MARGIN + 26, cy - g_text_h(GF_M) / 2, GF_M, trk_engine(a, a->track), k_track_missing(a, a->track) ? th.rec : th.text);
    snprintf(b, sizeof b, "%s", trk_preset(a, a->track));
    w = g_text_w(GF_M, b);
    g_text(&cv, cv.w - MARGIN - 4 - w, cy - g_text_h(GF_M) / 2, GF_M, b, th.mid);
}
/* the header at rest: the track, play, the tempo and four beat dots, the page's icon. What a control just changed (the
 * level, the octave, the preset, a new page) drops in a balloon from the top for a moment (draw_balloon). */
/* the balloon (a preset's name, the octave, a page, SAVE's word): the hint's box, dropping from the top to just under the header,
 * the tempo left in sight. (MASTER is not a balloon but a gauge beside the tempo: draw_header.) */
/* a balloon's slide, Q16 (no float): in over 180 ms easing out, 1 - (1 - s / 180)^2; and away, (held - hold)^2 / out^2 */
static uint32_t ease_in16(int32_t shown)
{
    const uint32_t r = shown >= 180 ? 0u : (uint32_t)(180 - shown);
    return 65536u - (r * r * 65536u + 16200u) / 32400u;   /* (r^2 2^16 < 2^31) */
}
static uint32_t mul16(uint32_t a, uint32_t b) { return a >= 65536u ? b : a * b >> 16; }   /* a b of two Q16 fractions 0..1 */
static uint32_t ease_out_sq16(int32_t held)   /* held in K_BALLOON_HOLD_MS .. + K_BALLOON_OUT_MS: ((held - hold) / out)^2, rounded */
{
    const uint32_t d = (uint32_t)(held - (int32_t)K_BALLOON_HOLD_MS), q = K_BALLOON_OUT_MS * K_BALLOON_OUT_MS / 4u;   /* (d^2 2^14 < 2^32: d < 512) */
    return (d * d * 16384u + q / 2u) / q;
}
/* "waits for the bar" (K1): a ring whose arc is the steps left (clockwise from the top, the whole ring
 * dim under it) and the beats left inside it; an arrow drawn, not a character (the bitmap font has none): a shaft and a head */
static int turn16(int dx, int dy)   /* the angle of (dx, dy) clockwise from up, 0 .. 65535 (an octant's ratio: good to a few degrees) */
{
    const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int t = ax >= ay ? (ax ? 8192 * ay / ax : 0) : 16384 - 8192 * ax / ay;   /* 0 .. 16384 from the x axis toward the y axis */
    if (dx >= 0 && dy < 0) return 16384 - t;   /* up-right */
    if (dx >= 0) return 16384 + t;             /* down-right */
    if (dy >= 0) return 49152 - t;             /* down-left */
    return 49152 + t;                          /* up-left */
}
void draw_wait_ring(int cx, int cy, int r, int left, int beats, uint32_t arc, uint32_t dim)
{
    const int ro = r * 16 - 6, ri = (r - 2) * 16 - 6, end = left * 65536 / K_STEPS;   /* (just inside: no nubs at the four tips) */
    int x, y;
    char d[2];
    for (y = -r; y <= r; y++) for (x = -r; x <= r; x++) {
        const int px = x * 16, py = y * 16, q = px * px + py * py;   /* (the pixel's centre on the grid: crisp, no blur) */
        if (q > ro * ro || q < ri * ri) continue;
        g_fill(&cv, cx + x, cy + y, 1, 1, turn16(px, py) < end ? arc : dim);
    }
    if (beats > 0 && beats < 10) { d[0] = (char)('0' + beats); d[1] = 0; g_text_box(&cv, cx - r, cy - r, 2 * r + 1, 2 * r + 1, GF_S, d, arc, 0); }
}
void draw_wait_arrow(int x, int cy, int len, uint32_t col)   /* -> from x, len wide, centred on cy */
{
    int i;
    g_fill(&cv, x, cy - 1, len - 3, 2, col);
    for (i = 0; i < 4; i++) g_fill(&cv, x + len - 4 - i, cy - i - 1, 1, 2 * i + 2, col);
}
/* the Link mark (the web app's: two rings joined, app.html's b-link), LINK_W across from x, 9 tall on cy; crossed: a line through it
 * (Unlinked). Each ring's edge anti-aliased by its distance (integers, 1/16 px) */
void link_glyph(int x, int cy, uint32_t col, uint32_t cross)
{
    const int r16 = 52, t16 = 12;   /* the rings: 3.25 px to the line's middle, 1.5 px thick */
    int px, py, i;
    for (py = -4; py <= 4; py++) for (px = 0; px < LINK_W; px++) {
        int al = 0;
        for (i = 0; i < 2; i++) {
            const int dx = px * 16 + 8 - (4 + 5 * i) * 16 - 8, dy = py * 16, d = (int)g_isqrt((uint32_t)(dx * dx + dy * dy));
            const int c = (t16 + 8 - (d > r16 ? d - r16 : r16 - d)) * 16;
            if (c > al) al = c;
        }
        if (al > 0) g_hline_a(&cv, x + px, cy + py, 1, col, al > 255 ? 255 : al);
    }
    if (cross) { g_line(&cv, x + 1, cy - 5, x + LINK_W - 2, cy + 5, 2, th.surf); g_line(&cv, x + 1, cy - 5, x + LINK_W - 2, cy + 5, 1, cross); }
}
void draw_balloon(const KApp *a)
{
    /* as the hint (draw_hint), from the top: down in 180 ms under the header, holds, and goes back up */
    char b[32];
    int32_t shown = (int32_t)(now - a->balloon.in_ms), held = (int32_t)(now - a->balloon.held_ms);
    int h = 26, w, x0, rest, y, tw, ic, slide = 0, shake = 0;
    uint32_t k, side;   /* (Q16) */
    if (!a->balloon.kind || a->balloon.kind == K_BALLOON_MASTER || a->balloon.kind == K_BALLOON_HINT) return;
    if (!k_balloon_active(&a->balloon, now)) return;
    if ((a->balloon.kind == K_BALLOON_PRESET || a->balloon.kind == K_BALLOON_NO_PRESET) && !(a->lay & K_LAY_PRESET_POP) &&
        (a->page == K_PAGE_SOUND || a->page == K_PAGE_EDIT || a->page == K_PAGE_ENV1 || a->page == K_PAGE_ENV2 ||
         a->page == K_PAGE_LFO || K_IS_HOME(a->page))) return;   /* a synth page names the preset itself;
                                                 * HOME too (its tile and its cards say it) */
    if (shown < 0) shown = 0;
    if (held < 0) held = 0;
    if (held >= (int32_t)(K_BALLOON_HOLD_MS + K_BALLOON_OUT_MS)) return;
    switch (a->balloon.kind) {
    case K_BALLOON_OCTAVE: snprintf(b, sizeof b, "Oct %+d", a->octave); break;
    case K_BALLOON_PRESET: case K_BALLOON_DIRTY: snprintf(b, sizeof b, "%s", trk_preset(a, a->track)); break;
    case K_BALLOON_NO_PRESET: snprintf(b, sizeof b, "No presets"); break;
    case K_BALLOON_MISSING: {   /* (every one missing a newer version of an engine here: Update) */
        int t, upd = 0, gone = 0;
        for (t = 0; t < K_TRACKS; t++) if (k_track_missing(a, t)) { if (k_track_newer(a, t)) upd = 1; else gone = 1; }
        snprintf(b, sizeof b, "%s", upd && !gone ? "Update" : "No plugin");
    } break;
    case K_BALLOON_SAVED: snprintf(b, sizeof b, "Saved"); break;
    case K_BALLOON_SAVE_FAIL: snprintf(b, sizeof b, "Not saved"); break;
    case K_BALLOON_LOADED: snprintf(b, sizeof b, "Loaded"); break;
    case K_BALLOON_ERASED: snprintf(b, sizeof b, "Erased"); break;
    case K_BALLOON_NAMED: snprintf(b, sizeof b, "Renamed"); break;
    case K_BALLOON_STOP: snprintf(b, sizeof b, "Stop to save"); break;
    case K_BALLOON_SAVE_WAIT: snprintf(b, sizeof b, "Save"); break;   /* (K2: the stop square and an arrow before it, below) */
    case K_BALLOON_SAVE_OFF: snprintf(b, sizeof b, "Cancelled"); break;
    case K_BALLOON_FULL: case K_BALLOON_LOCKS_FULL: snprintf(b, sizeof b, "0"); break;   /* (K8: the drawn note before it, a red rim, a shake) */
    case K_BALLOON_TRACKS: snprintf(b, sizeof b, "Tracks kept"); break;
    case K_BALLOON_PATTERN:   /* (one waiting for the bar: the ring and A -> B, above) */
        snprintf(b, sizeof b, "Pattern %c", 'A' + (a->pattern[a->track] & 3));
        break;
    case K_BALLOON_UNDO: snprintf(b, sizeof b, "Undo"); break;   /* (a larger device's: it does not open here) */
    case K_BALLOON_TEMPO: snprintf(b, sizeof b, "Tempo %d", a->bpm); break;   /* (tap tempo: the taps counted as dots after it) */
    case K_BALLOON_SCENE:   /* (one waiting for the bar: the ring and 3 -> 5, above) */
        if (a->scene_now >= 0) snprintf(b, sizeof b, "Scene %d", a->scene_now + 1);
        else snprintf(b, sizeof b, "Scene -");
        break;
#if K_WITH_CONNECT
    case K_BALLOON_LEARN: snprintf(b, sizeof b, "%s", a->learn_say); break;   /* MIDI learn's stage (kreisel_io.h) */
#endif
    case K_BALLOON_LINKED: snprintf(b, sizeof b, "Linked"); break;     /* (the mark before it; the song's name is the web's to say) */
    case K_BALLOON_UNLINKED: snprintf(b, sizeof b, "Unlinked"); break; /* (the mark crossed) */
    default: snprintf(b, sizeof b, "%s", track_page_name(a, a->page)); break;
    }
    {   /* waiting for the bar (a pattern, a scene): the ring, then "from -> to" with a drawn arrow, in the balloon as it is */
        const int wpat = a->balloon.kind == K_BALLOON_PATTERN && a->pat_next[a->track], wsc = a->balloon.kind == K_BALLOON_SCENE && a->scene_next >= 0;
        if (a->balloon.kind == K_BALLOON_COUNT && a->playing && a->count_in) {   /* K4: counted in: the ring in the record colour, -> the record circle */
            int bt, left = k_bar_left(a, &bt), rr = 9, aw = 12, cw, tx0, cy;
            const uint32_t kk = ease_in16(shown);
            cw = 2 * rr + 1 + 8 + aw + 4 + 18;
            w = 96; x0 = (cv.w - w) / 2; rest = HEAD_H + 6;
            y = rest - (int)(((uint32_t)(rest + h + 6) * (65536u - kk) + 32768u) >> 16);
            g_drop(&cv, x0, y, w, h, 6, 3, 50);
            g_rrect_frame(&cv, x0, y, w, h, 9, th.edge, th.surf);
            tx0 = x0 + (w - cw) / 2; cy = y + h / 2;
            draw_wait_ring(tx0 + rr, cy, rr, left, bt, th.rec, k_mix(th.surf, th.rec, 30));
            tx0 += 2 * rr + 1 + 8;
            draw_wait_arrow(tx0, cy, aw, th.text); tx0 += aw + 4;
            g_icon(&cv, tx0, cy - 9, 18, GI_RECORD, th.rec);
            return;
        }
        if ((wpat || wsc) && a->playing) {
            char f[4], t[4];
            int bt, left = k_bar_left(a, &bt), rr = 9, aw = 12, fw, ttw, cw, tx0, yy, cy;
            uint32_t kk = ease_in16(shown);
            if (wpat) { snprintf(f, sizeof f, "%c", 'A' + (a->pattern[a->track] & 3)); snprintf(t, sizeof t, "%c", 'A' + ((a->pat_next[a->track] - 1) & 3)); }
            else { if (a->scene_now >= 0) snprintf(f, sizeof f, "%d", a->scene_now + 1); else snprintf(f, sizeof f, "-"); snprintf(t, sizeof t, "%d", a->scene_next + 1); }
            fw = g_text_w(GF_M, f); ttw = g_text_w(GF_M, t);
            cw = 2 * rr + 1 + 8 + fw + 4 + aw + 4 + ttw;
            w = cw + 24 < 96 ? 96 : cw + 24;
            x0 = (cv.w - w) / 2; rest = HEAD_H + 6;
            y = rest - (int)(((uint32_t)(rest + h + 6) * (65536u - kk) + 32768u) >> 16);   /* (it stays while it waits: no going away) */
            g_drop(&cv, x0, y, w, h, 6, 3, 50);
            g_rrect_frame(&cv, x0, y, w, h, 9, th.edge, th.surf);
            tx0 = x0 + (w - cw) / 2; cy = y + h / 2; yy = y + (h - g_text_h(GF_M)) / 2 - 1;
            draw_wait_ring(tx0 + rr, cy, rr, left, bt, th.text, k_mix(th.surf, th.text, 22));
            tx0 += 2 * rr + 1 + 8;
            g_text(&cv, tx0, yy, GF_M, f, th.text); tx0 += fw + 4;
            draw_wait_arrow(tx0, cy, aw, th.text); tx0 += aw + 4;
            g_text(&cv, tx0, yy, GF_M, t, th.text);
            return;
        }
    }
    k = ease_in16(shown);   /* down in 180 ms, easing out */
    side = a->balloon.kind == K_BALLOON_PRESET && a->balloon.dir ? 65536u - k : 0u;   /* PRESETS: from the side it turned to, not from the top */
    if (side) k = 65536u;
    if (held >= (int32_t)K_BALLOON_HOLD_MS) {   /* and away: up, or a preset's back to the side it came from */
        const uint32_t oo = ease_out_sq16(held);
        if (a->balloon.kind == K_BALLOON_PRESET && a->balloon.dir) { side = oo; k = 65536u; }
        else k = mul16(k, 65536u - oo);
    }
    /* (a later detent while it is up: the name changes in place, no slide: turned on and on, it is not animated) */
    if ((a->balloon.kind == K_BALLOON_DIRTY || a->balloon.kind == K_BALLOON_FULL || a->balloon.kind == K_BALLOON_LOCKS_FULL) && shown < 420) {   /* no: a shake, as a wrong password's field (two and a half swings, dying) */
        const int sn = g_isin((uint32_t)shown * 35791394u + (uint32_t)shown * 16u / 120u), num = sn * 7 * (420 - shown), den = 420 * 16384;   /* (3.5 turns in 420 ms) */
        shake = num >= 0 ? (num + den / 2) / den : -((-num + den / 2) / den);
    }
    ic = (a->balloon.kind == K_BALLOON_PRESET || a->balloon.kind == K_BALLOON_DIRTY) && !k_track_missing(a, a->track) ? 16 + 4 : 0;   /* a preset: its engine's icon before it */
    if (a->balloon.kind == K_BALLOON_SAVE_WAIT) ic = 10 + 4 + 12 + 4;
    if (a->balloon.kind == K_BALLOON_FULL) ic = 6 + 4;
    if (a->balloon.kind == K_BALLOON_LOCKS_FULL) ic = 7 + 4;   /* K2: "at the stop -> Save", the waiting arrow of K1 */
    if (a->balloon.kind == K_BALLOON_LINKED || a->balloon.kind == K_BALLOON_UNLINKED) ic = LINK_W + 5;
    tw = g_text_w(GF_M, b);
    if (tw > cv.w - 2 * MARGIN - 40 - ic) tw = cv.w - 2 * MARGIN - 40 - ic;
    {   /* tap tempo: four dots after the tempo, as many lit as taps in its mean (the next tap's place: kikubari) */
        const int dots = a->balloon.kind == K_BALLOON_TEMPO ? 4 * 7 + 4 : 0;
        w = tw + ic + dots + 24 < 96 ? 96 : tw + ic + dots + 24;
        if (dots) {
            const int n = a->tap_n < 4 ? a->tap_n : 4;
            int i, dx;
            x0 = (cv.w - w) / 2; rest = HEAD_H + 6;
            y = rest - (int)(((uint32_t)(rest + h + 6) * (65536u - k) + 32768u) >> 16);
            g_drop(&cv, x0, y, w, h, 6, 3, 50);
            g_rrect_frame(&cv, x0, y, w, h, 9, th.edge, th.surf);
            dx = x0 + (w - tw - dots) / 2;
            text_fit(dx, y + (h - g_text_h(GF_M)) / 2 - 1, GF_M, b, tw, th.text);
            dx += tw + 6;
            for (i = 0; i < 4; i++) g_rrect(&cv, dx + i * 7, y + h / 2 - 2, 5, 5, 2, i < n ? th.text : k_mix(th.surf, th.text, 22));
            return;
        }
    }
    x0 = (cv.w - w) / 2 + shake + a->balloon.dir * (int)((side * (uint32_t)((cv.w + w) / 2 + 8) + 32768u) >> 16); rest = HEAD_H + 6;
    y = rest - (int)(((uint32_t)(rest + h + 6) * (65536u - k) + 32768u) >> 16);
    g_drop(&cv, x0, y, w, h, 6, 3, 50);
    g_rrect_frame(&cv, x0, y, w, h, 9, a->balloon.kind == K_BALLOON_DIRTY || a->balloon.kind == K_BALLOON_FULL || a->balloon.kind == K_BALLOON_LOCKS_FULL ? th.rec : th.edge, th.surf);   /* (refused: a red rim) */
    {
        const int tx = x0 + (w - tw - ic) / 2 + slide;
        if (a->balloon.kind == K_BALLOON_SAVE_WAIT) {
            g_rrect(&cv, tx, y + h / 2 - 5, 10, 10, 2, th.text);   /* the stop square */
            draw_wait_arrow(tx + 14, y + h / 2, 12, th.text);
        } else if (a->balloon.kind == K_BALLOON_FULL) note_glyph(tx, y + h / 2 - 1, th.rec);
        else if (a->balloon.kind == K_BALLOON_LOCKS_FULL) lock_glyph(tx, y + h / 2 - 1, th.rec);
        else if (a->balloon.kind == K_BALLOON_LINKED) link_glyph(tx, y + h / 2 - 1, track_hue(a->track), 0);
        else if (a->balloon.kind == K_BALLOON_UNLINKED) link_glyph(tx, y + h / 2 - 1, th.mid, th.rec);
        else if (ic) preset_icon(a, a->track, tx, y + h / 2, 16, th.mid);
        text_fit(tx + ic, y + (h - g_text_h(GF_M)) / 2 - 1, GF_M, b, tw, th.text);
    }
}
/* the hint (K_BALLOON_HINT): a balloon that pops up from the bottom of the screen, holds, and drops back: the control on a round
 * cushion, then what it does, "(ALGORITHM) move row" */
void draw_hint(const KApp *a)
{
    const int lanes = (prof->input & K_IN_KEYS) && k_is_drum(a, a->track);   /* a drum track on a device with keys: they pick the lane */
    const char *cap = lanes ? "BLACK KEY" : "SELECT", *what = lanes ? "select lane" : "move row";   /* (the white keys are the lane's steps) */
    /* the page's (SYNTH: a page opened) or a drum track's, arrived at on any page (KApp.hint: only where the keys pick the lane) */
    const KBalloon *b = a->balloon.kind == K_BALLOON_HINT && k_balloon_active(&a->balloon, now) ? &a->balloon : &a->hint;
    int32_t shown = (int32_t)(now - b->in_ms), held = (int32_t)(now - b->held_ms);
    int cw, ww, w2, h = 26, x0, rest, y, travel;
    uint32_t k;   /* (Q16) */
    if (!(prof->input & (K_IN_KNOBS | K_IN_KEYS))) return;   /* (SELECT, the black keys: a device that has them; a mouse or a pad has its own ways) */
    if (b->kind != K_BALLOON_HINT || !k_balloon_active(b, now) || (b == &a->hint && !lanes)) return;
    if (shown < 0) shown = 0;
    if (held < 0) held = 0;
    if (held >= (int32_t)(K_BALLOON_HOLD_MS + K_BALLOON_OUT_MS)) return;
    k = ease_in16(shown);   /* up in 180 ms, easing out */
    if (held >= (int32_t)K_BALLOON_HOLD_MS) k = mul16(k, 65536u - ease_out_sq16(held));   /* and down */
    cw = g_text_w(GF_S, cap) + 12; ww = g_text_w(GF_M, what); w2 = 8 + cw + 8 + ww + 12;
    x0 = (cv.w - w2) / 2; rest = cv.h - MARGIN - 6 - h; travel = cv.h - rest;
    y = rest + (int)(((uint32_t)travel * (65536u - k) + 32768u) >> 16);
    g_drop(&cv, x0, y, w2, h, 6, 3, 50);
    g_rrect_frame(&cv, x0, y, w2, h, 9, th.edge, th.surf);
    g_rrect(&cv, x0 + 6, y + 4, cw, h - 8, (h - 8) / 2, k_mix(th.surf, th.text, 72));   /* the cushion: round at the ends */
    g_text_box(&cv, x0 + 6, y + 4, cw, h - 8, GF_S, cap, th.ink, 0);
    g_text(&cv, x0 + 6 + cw + 8, y + (h - g_text_h(GF_M)) / 2 - 1, GF_M, what, th.text);   /* (1 px up: on the cushion's middle) */
}
/* a key of the device drawn as a cap (K1, SAVE, HOME): where the screen would otherwise say which key does what (
 * no lines of how-to on the screens). lit: the key that does it (accent), else a grey cap. Its width */
int keycap(int x, int y, const char *label, int lit)
{
    const int w = g_text_w(GF_S, label) + 12;
    g_rrect(&cv, x, y, w, 16, 8, lit ? th.accent : k_mix(th.surf, th.text, 40));
    g_text_box(&cv, x, y, w, 16, GF_S, label, lit ? th.ink : th.text, 0);
    return w;
}
int keycap_w(const char *label) { return g_text_w(GF_S, label) + 12; }
int keycap_n(int x, int y, const char *label, int lit)   /* a narrow cap (less padding), where a line of them is tight (NAME) */
{
    const int w = g_text_w(GF_S, label) + 6;
    g_rrect(&cv, x, y, w, 16, 7, lit ? th.accent : k_mix(th.surf, th.text, 40));
    g_text_box(&cv, x, y, w, 16, GF_S, label, lit ? th.ink : th.text, 0);
    return w;
}
/* the device's own key for a job (K_KEY_*), as its cap says, or 0: it has none (its profile's table). Only a key the device has is
 * drawn or named (no FM-1 keys on the other devices; an MPC or a Behringer box has its own); where it has none,
 * a card is pressed again, a button is there to press, Enter or A does it, Esc or B lets it go */
const char *key_name(int role) { return prof && prof->keys && role >= 0 && role < K_KEY_ROLES ? prof->keys[role] : 0; }
/* a dialog where the device answers with keys (its own caps: the FM-1's HOME and SAVE; a keyboard alone, the Zero: Del and Enter) */
static int dialog_keys(const char **no, const char **ok)
{
    if (key_name(K_KEY_OK)) { *no = key_name(K_KEY_CANCEL); *ok = key_name(K_KEY_OK); return 1; }
    if (prof && (prof->input & K_IN_KEYBOARD)) { *no = prof->input & K_IN_MOUSE ? "Esc" : "Del"; *ok = "Enter"; return 1; }   /* (a computer: Esc;
                                                 * the Zero: Del. A screen alone, the web: its own cards and taps, no box) */
    return 0;
}
/* the question in a box in the middle: its title (the thing: "Erase song 3?"), what it is about under it, and at its foot the two
 * answers, [HOME] Cancel at the left and [SAVE] OK at the right; a danger (erase, clear) draws OK red */
static void draw_dialog(const char *title, const char *sub, int danger)
{
    const char *no, *ok;
    const int lh = g_text_h(GF_M), w = cv.w - 2 * MARGIN - 16 < 236 ? cv.w - 2 * MARGIN - 16 : 236, h = 8 + lh + (sub ? 4 + lh : 0) + 10 + 16 + 8;
    const int x = (cv.w - w) / 2, y = (cv.h - h) / 2 + 6, ky = y + h - 8 - 16;
    const uint32_t okc = danger ? th.rec : th.accent;
    int kx, kw;
    if (!dialog_keys(&no, &ok)) return;
    g_rrect_a(&cv, 0, 0, cv.w, cv.h, 0, 0x000000, MENU_VEIL);   /* the page behind it sunk */
    g_rrect_frame(&cv, x, y, w, h, 10, danger ? th.rec : th.accent, th.surf);
    g_text_box(&cv, x + 6, y + 8, w - 12, lh, GF_M, title, th.text, 0);
    if (sub) g_text_box(&cv, x + 10, y + 12 + lh, w - 20, lh, GF_M, sub, danger ? th.rec : th.accent, 0);
    kx = x + 10;   /* Cancel: its key's cap, grey, the word */
    kx += keycap_n(kx, ky, no, 0) + 4;
    g_text(&cv, kx, ky + (16 - g_text_h(GF_S)) / 2, GF_S, "Cancel", th.mid);
    kw = keycap_w(ok) - 6 + 4 + g_text_w(GF_S, "OK");   /* OK: at the right, its key's cap lit (red: a danger) */
    kx = x + w - 10 - kw;
    g_rrect(&cv, kx, ky, keycap_w(ok) - 6, 16, 7, okc);
    g_text_box(&cv, kx, ky, keycap_w(ok) - 6, 16, GF_S, ok, th.ink, 0);
    g_text(&cv, kx + keycap_w(ok) - 6 + 4, ky + (16 - g_text_h(GF_S)) / 2, GF_S, "OK", okc);
}
void draw_dialogs(const KApp *a)
{
    char t[32], sub[32];
    if (a->save_ask) { snprintf(sub, sizeof sub, "%s", a->preset_name[a->track]); draw_dialog("Overwrite preset?", sub, 0); return; }
#if K_WITH_PLUG_LIST
    if (a->settings_open && a->plugs_open && a->plugs_act == K_PLUGS_SURE) {   /* erase an image: its name, version and size under it */
        const KPlugHost *h = k_plug_host();
        KPlugRow p = {0};
        char kb[12];
        if (h && h->row && h->row(h->ctx, a->plugs_sel, &p) == 0) {
            plug_label(&p, sub, sizeof sub); snprintf(t, sizeof t, "Erase %s?", sub);
            plug_kb(p.size, kb, sizeof kb); snprintf(sub, sizeof sub, "v%u %s", (unsigned)p.version, kb);
            draw_dialog(t, sub, 1); return;
        }
    }
#endif
    if (a->settings_open && a->set_ask) { draw_dialog("Clear all?", a->song_name[0] ? a->song_name : 0, 1); return; }   /* (a new song: the slots kept) */
    if (a->save_open && !a->name_open && (a->save_act == K_SAVE_SURE || a->save_act == K_SAVE_LOAD_SURE)) {
        const int kind = a->save_open - 1, sel = a->save_sel[kind], er = a->save_act == K_SAVE_SURE;
        snprintf(t, sizeof t, "%s %s %d?", er ? "Erase" : "Load", kind ? "preset" : "song", sel + 1);
        snprintf(sub, sizeof sub, "%s", k_save_name(kind, sel));
        draw_dialog(t, sub[0] ? sub : 0, er);
    }
}
int dialogs_drawn(void) { const char *n, *o; return dialog_keys(&n, &o); }
/* SAVE's question on a synth page (KApp.save_ask): overwrite the user preset in hand? SAVE again yes, HOME or anything else no (the dialog: draw_dialogs) */
void draw_save_ask(const KApp *a)
{
    const int w = cv.w - 2 * MARGIN - 24 < 220 ? cv.w - 2 * MARGIN - 24 : 220, h = key_name(K_KEY_SAVE) ? 78 : 58,   /* (no SAVE key drawn: shorter) */ x = (cv.w - w) / 2, y = (cv.h - h) / 2 + 6;
    const int lh = g_text_h(GF_M);
    char l2[32];
    if (!a->save_ask) return;
    if (dialogs_drawn()) return;   /* (the dialog: draw_dialogs) */
    g_rrect_a(&cv, 0, 0, cv.w, cv.h, 0, 0x000000, MENU_VEIL);   /* the page behind it sunk (flat: no shadow) */
    g_rrect_frame(&cv, x, y, w, h, 10, th.accent, th.surf);
    g_text_box(&cv, x, y + 8, w, lh, GF_M, "Overwrite preset?", th.text, 0);
    snprintf(l2, sizeof l2, "%s", a->preset_name[a->track]);
    g_text_box(&cv, x + 10, y + 10 + lh, w - 20, lh, GF_M, l2, th.accent, 0);
    if (key_name(K_KEY_SAVE)) keycap(x + (w - keycap_w(key_name(K_KEY_SAVE))) / 2, y + h - 24, key_name(K_KEY_SAVE), 1);   /* the answer: SAVE again (anything else lets it go) */
}
/* a debugging aid (ui_draw_outline): each part of the header in a red frame, as CSS's outline: 1px solid red */
static int outline_on;
void ui_draw_outline(int on) { outline_on = on; }
KRect hdr_tgt[8]; int hdr_kind[8], hdr_tn;   /* the header's parts a pad's cursor can stand on (ui_pad), left to right */
static void hdr_target(int kind, int x, int y, int w, int h) { if (hdr_tn < 8) { hdr_tgt[hdr_tn] = (KRect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h}; hdr_kind[hdr_tn++] = kind; } }
static KRect hdr_box[16];
static int hdr_n;
static void hdr_part(int x, int y, int w, int h) { if (hdr_n < 16) hdr_box[hdr_n++] = (KRect){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h}; }
/* K7: which tracks are not heard, seen from any page. A look for the owner to choose: off by default
 * (KREISEL_HDR_MUTES 0); 1 the four numbers in the header (muted: dark, the number dim; soloed: a white frame; the track in hand
 * full, the others in their colour dimmed), 2 a thin bar a track along the header's foot (muted dark, soloed bright with a light
 * edge, the rest dim while one is soloed). */
#ifndef KREISEL_HDR_MUTES
#define KREISEL_HDR_MUTES 0
#endif
static int hdr_mutes = KREISEL_HDR_MUTES;
void ui_header_mutes(int v) { hdr_mutes = v; }   /* (the mockups' tool) */
static int mute_chips(const KApp *a, int x, int cy)   /* A: returns the x after them */
{
    int t;
    for (t = 0; t < K_TRACKS; t++) {
        const int mine = t == a->track, w = mine ? 16 : 12, y = cy - 8, muted = !k_track_audible(a, t);
        const uint32_t hue = track_hue(t), bg = muted ? k_mix(th.bg, hue, 18) : mine ? hue : k_mix(th.bg, hue, 62);
        char nb[2] = {(char)('1' + t), 0};
        g_colored(&cv, x, y, w, 16, 4, bg);
        if (a->solo >> t & 1) { g_fill(&cv, x, y - 2, w, 1, th.text); g_fill(&cv, x, y + 17, w, 1, th.text); }   /* (soloed: a line over and under) */
        g_text_box(&cv, x, y, w, 16, GF_S, nb, muted ? k_mix(th.bg, th.text, 35) : th.ink, 0);
        if (mine) { hdr_part(x, y, w, 16); hdr_target(HT_TRACK, x - 2, y - 2, w + 4, 20); }
        x += w + 2;
    }
    return x - 2;
}
static void mute_strip(const KApp *a)   /* B */
{
    const int n = K_TRACKS, g = 3, w = (cv.w - 2 * MARGIN - (n - 1) * g) / n, y = HEAD_H - 1;
    int t;
    for (t = 0; t < n; t++) {
        const int x = MARGIN + t * (w + g), muted = !k_track_audible(a, t), solo = a->solo >> t & 1;
        g_fill(&cv, x, y, w, 2, muted ? k_mix(th.bg, th.text, 14) : solo ? k_mix(track_hue(t), 0xFFFFFF, 30) : a->solo ? k_mix(th.bg, track_hue(t), 45) : track_hue(t));
    }
}
/* the song's mark (K2, K3): its width, the gap before the tempo included; 0 none. Linked (KApp.link_mark), the Link mark before it */
static int dot_w(const KApp *a) { return a->save_wait ? 13 + 5 : a->song_changed ? 5 + 5 : 0; }
static int song_mark_w(const KApp *a) { return dot_w(a); }
static void song_mark(const KApp *a, int cx, int cy)
{
    const uint32_t c = k_battery_low(a) ? th.rec : th.text;   /* K9: the battery low: red, as its picture (a change would be lost) */
    if (a->save_wait) draw_wait_ring(cx, cy, 6, K_STEPS, 0, c, c);   /* (waiting: K1's ring, whole: no count, the stop is the player's) */
    g_rrect(&cv, cx - 2, cy - 2, 5, 5, 2, c);   /* the dot (while a save waits it is in the ring, changed or not) */
}
void draw_header(const KApp *a)
{
    char b[32];
    const int desk = (prof->input & K_IN_MOUSE) != 0, up = desk ? 0 : 1;   /* a desktop: the parts on the bar's middle (it is HEAD_H + 2 tall), the
                                                                           * icons of one size (18), the text not lifted (the FM-1's bitmaps are) */
    const int pi = desk ? 18 : PICON;
    int x = MARGIN, cy = desk ? (HEAD_H + 2) / 2 : HEAD_H / 2, w, d, right;
    hdr_n = 0; hdr_tn = 0;
    g_vgrad(&cv, 0, 0, cv.w, HEAD_H + 2, k_mix(th.bg, 0xFFFFFF, 9), k_mix(th.bg, 0xFFFFFF, 3));   /* the bar: a step lighter than the ground, a dark line under it */
    g_hline_a(&cv, 0, HEAD_H + 2, cv.w, 0x000000, 150);
    if (hdr_mutes == 1 && K_TRACKS <= 4) x = mute_chips(a, x, cy) - 16;   /* K7 A: the four tracks' numbers (off by default) */
    else {
    b[0] = (char)('1' + a->track); b[1] = 0;
    g_colored(&cv, x, cy - 8, 16, 16, 4, track_hue(a->track));   /* the track in hand: its number in its colour (16, the small font: 
                                                 * header C, mockups/2026-11-12_header_v2.png) */
    g_text_box(&cv, x, cy - 8, 16, 16, GF_S, b, th.ink, 0);
    hdr_part(x, cy - 8, 16, 16); hdr_target(HT_TRACK, x - 2, cy - 10, 20, 20);
    }
    if (hdr_mutes == 2) mute_strip(a);   /* K7 B: a thin bar a track under the header (off by default) */
    /* one gap between the parts of a group (HGAP): chip, play, record | tempo, beat, level | page, battery */
#define HGAP 8
    x += 16 + HGAP;
    g_icon(&cv, x - TICON * 6 / 22, cy - TICON / 2, TICON, a->playing ? GI_PLAY : GI_STOP, th.text);   /* the Fill glyphs: solid (its ink 6/22 in from its box, 11/22 wide) */
    hdr_part(x - TICON * 6 / 22, cy - TICON / 2, TICON, TICON); hdr_target(HT_PLAY, x - TICON * 6 / 22, cy - TICON / 2, TICON, TICON);
    x += TICON * 11 / 22 + HGAP;
    if (a->link_mark) {   /* linked (the web app holds this song too): the Link mark in the track's colour, right after play (B) */
        if (k_link_mark_shown(a, now)) link_glyph(x, cy, track_hue(a->track), 0);   /* (a resync: gone a moment, its place kept) */
        hdr_part(x, cy - 4, LINK_W, 9);
        x += LINK_W + HGAP;
    }
    {   int left = 0;   /* (where the tempo may start: right of the record circle and the song's disc) */
    if (a->recording) {   /* a red circle while recording, in a place of its own: the tempo does not move for it */
        g_icon(&cv, x - 3, cy - 9, 18, GI_RECORD, th.rec); hdr_part(x - 3, cy - 9, 18, 18);
        left = x - 3 + 18 + 3;
    }
    if (a->chain_play && a->playing) {   /* the chain playing: Fukiai's disc, then the entry of how many (3/8), after the record circle */
        char sc[8];
        const int sx = a->recording ? x + 18 : x - 3;
        snprintf(sc, sizeof sc, "%d/%d", a->chain_pos + 1, k_chain_len(a));
        g_icon(&cv, sx, cy - pi / 2 - (desk ? 0 : 0), desk ? 18 : 16, GI_SONG, th.accent);
        left = g_text(&cv, sx + (desk ? 20 : 18), cy - g_text_h(GF_S) / 2 - up, GF_S, sc, th.text) + 4;
        hdr_part(sx, cy - 8, left - 4 - sx, 16);
    }
    snprintf(b, sizeof b, "%d.0", a->bpm);
    w = g_text_w(GF_M, b);
    {   /* the tempo with its four beat dots, and the output's meter: a pair, centred as a whole */
        int dots = desk ? HGAP + 25 : HGAP + 10, gap = HGAP, gw = cv.w <= 240 ? 30 : 44;   /* (a desktop: the four dots in a row) */   /* (the meter: wider than the master's gauge it replaced, 2026-11-07; the FM-1's
                                                 * shorter, for the preset's name) */
        const int mk = (prof->input & K_IN_MOUSE) ? 26 : 0;   /* a desktop has no level knob of its own: one after the meter */
        int px = (cv.w - (w + dots + gap + gw + mk)) / 2, gx;
        if (a->lay & K_LAY_PAGE_TABS) px = cv.w - MARGIN - 60 - (w + dots + gap + gw + mk);   /* (the web's page tabs fill the rail's room: the tempo at the right) */
        if (!(prof->input & K_IN_MOUSE)) {   /* a device: the tempo and the meter to the right, against the page's icon, so the preset's name
                                         * has the room after play; a desktop keeps them centred */
            int rr = cv.w - MARGIN - 4;
            if (a->battery >= 0) rr = cv.w - MARGIN - (BAT * 438 + 250) / 500 + BAT * 75 / 500 - (HGAP - 1);
            rr -= pi + HGAP + 6;
            if ((prof->input & K_IN_TOUCH) && k_tools_page(a) && !tools_rail(a)) rr -= HGAP + 4 + pi;
            px = rr - (w + dots + gap + gw);
        }
        {   /* K2, K3: left of the tempo, the song's mark: a dot while it differs from what was saved, a
             * ring round it while a SAVE waits for the stop */
            const int mw = song_mark_w(a);
            if (px < left + mw) px = left + mw;   /* (the record circle, 53..71, and the song's disc have their places) */
            if (dot_w(a)) song_mark(a, px - dot_w(a) / 2 - 1, cy);
        }
        {   /* the track in hand's preset, after play (cut short with "..." where it is long) */
            const int sx = left > x ? left : x, avail = px - song_mark_w(a) - (cv.w <= 240 ? 8 : 14) - sx, small = cv.w <= 240; (void)small;
            header_preset = (KRect){0, 0, 0, 0};
            if (avail > 22 && !(a->lay & K_LAY_PRESET_POP)) {   /* (the FM-1: a balloon instead) */
                const int iw = 0, tw = g_text_w(GF_S, trk_preset(a, a->track));   /* (the name alone: no library icon before it) */
                const int shown = tw < avail - iw ? tw : avail - iw;
                text_fit(sx + iw, cy - g_text_h(GF_S) / 2, GF_S, trk_preset(a, a->track), avail - iw, th.text);
                header_preset = (KRect){(int16_t)(sx - 5), 1, (int16_t)(iw + shown + 10), (int16_t)HEAD_H};   /* (a click: the presets; lit as the bar's other buttons) */
                hdr_part(sx, cy - 9, 18, 18); hdr_part(sx + iw, cy - g_text_h(GF_S) / 2, shown, g_text_h(GF_S));
                hdr_target(HT_PRESET, sx, cy - 9, iw + shown, 18);
            }
        }
        hdr_part(px, cy - g_text_h(GF_M) / 2 - up, w, g_text_h(GF_M)); hdr_target(HT_TEMPO, px - 2, cy - g_text_h(GF_M) / 2 - up, w + 4, g_text_h(GF_M)); hdr_part(px + w + HGAP, cy - 5, dots - HGAP, 10); hdr_part(px + w + dots + gap, cy - 3, gw, 5);
        if (desk) hdr_target(HT_CLOCK, px + w + HGAP - 3, cy - 8, dots - HGAP + 6, 16);   /* (the dots: a click, the clock's balloon) */
        x = g_text(&cv, px, cy - g_text_h(GF_M) / 2 - up, GF_M, b, th.text);   /* (1 px up: the figures' ink on the bar's middle, as the chip, play, dots, battery) */
        for (d = 0; d < 4; d++)   /* four dots count the beat while playing: 2 x 2, as tall as the figures (10 px), clockwise from the top left; a
                                   * desktop: in a row */
            if (desk) g_rrect(&cv, px + w + HGAP + d * 7, cy - 2, 4, 4, 2, d == a->beat ? th.accent : th.dim);
            else g_rrect(&cv, px + w + HGAP + (d == 1 || d == 2) * 6, cy - 5 + (d >> 1) * 6, 4, 4, 2, d == a->beat ? th.accent : th.dim);
        gx = px + w + dots + gap;   /* the output's level, left over right: two lanes of 2 px, a pixel apart (5 px: centred on the bar
                                     * with the dots' 10), green to -14 dB, yellow to -5, red over; no number, no box, always shown */
        {   int ln;
            for (ln = 0; ln < 2; ln++) {
                const int ly = cy - 3 + ln * 3, fill = gw * a->out_lv[ln] / 100;
                g_fill(&cv, gx, ly, gw, 2, k_mix(th.bg, th.text, 14));
                if (fill > 0) {
                    const int g1 = gw * 70 / 100, g2 = gw * 90 / 100;
                    g_fill(&cv, gx, ly, fill < g1 ? fill : g1, 2, th.ok);
                    if (fill > g1) g_fill(&cv, gx + g1, ly, (fill < g2 ? fill : g2) - g1, 2, 0xFFD60A);
                    if (fill > g2) g_fill(&cv, gx + g2, ly, fill - g2, 2, th.rec);
                }
            } }
        header_master = (KRect){0, 0, 0, 0};
        if (mk) {   /* the output level (KApp.master): the wheel or a drag up and down turns it */
            const int kx = gx + gw + 8 + 9;
            header_master = (KRect){(int16_t)(kx - 14), 1, 28, (int16_t)HEAD_H};
            knob(kx, cy, 7, a->master, 0, th.sel, k_mix(th.bg, th.text, 30), th.text);   /* (18 across with its ring: the icons' size) */
            hdr_part(kx - 9, cy - 9, 18, 18); hdr_target(HT_MASTER, kx - 9, cy - 9, 18, 18);
        }
    } }
    w = pi;
    right = cv.w - MARGIN - 4;
    if (a->battery >= 0) {   /* the battery, top right: low is the warning colour */
        GIcon bi = a->charging ? GI_BATTERY_CHARGING : (GIcon)(GI_BATTERY_0 + a->battery);
        int bx = cv.w - MARGIN - (BAT * 438 + 250) / 500;   /* the glyph's nub (x 438 of 500) at the margin */
        right = bx + BAT * 75 / 500;                         /* its left edge (x 75) */
        uint32_t line = a->charging ? th.ok : k_battery_low(a) ? th.rec : th.text;   /* charging: the bolt is green */
        g_icon2(&cv, bx, cy - BAT / 2, BAT, bi, k_mix(th.bg, a->charging ? th.text : line, 30), line);
        hdr_part(bx, cy - BAT / 2, BAT, BAT);
        right -= HGAP - 1;   /* (the page icon's ink stops a pixel inside its box) */
    }
    header_page = (KRect){right - w, 0, w, HEAD_H};
    g_icon2(&cv, header_page.x, cy - pi / 2, pi, page_icon(a->page), k_mix(th.bg, th.text, 22), a->menu_open ? th.text : th.mid);
    hdr_part(header_page.x, cy - pi / 2, pi, pi); hdr_target(HT_PAGE, header_page.x, cy - pi / 2, pi, pi);
    header_tools = (KRect){0, 0, 0, 0};
    if ((prof->input & K_IN_TOUCH) && k_tools_page(a) && !tools_rail(a)) {   /* a touch screen: the page's tools, a button beside its icon */
        header_tools = (KRect){(int16_t)(header_page.x - HGAP - 4 - pi), 0, (int16_t)pi, HEAD_H};
        g_icon(&cv, header_tools.x, cy - pi / 2, pi, GI_T_TOOLS, a->tools_open ? th.accent : th.mid);
        hdr_part(header_tools.x, cy - pi / 2, pi, pi); hdr_target(HT_TOOLS, header_tools.x, cy - pi / 2, pi, pi);
        if (desk) header_tools = (KRect){(int16_t)(header_tools.x - 5), 1, (int16_t)(pi + 10), HEAD_H};   /* (lit as the bar's other buttons) */
    }
    if (outline_on) {   /* each part in a red frame, and the bar's middle line */
        int i;
        for (i = 0; i < hdr_n; i++) {
            const KRect r = hdr_box[i];
            g_fill(&cv, r.x, r.y, r.w, 1, 0xFF0000); g_fill(&cv, r.x, r.y + r.h - 1, r.w, 1, 0xFF0000);
            g_fill(&cv, r.x, r.y, 1, r.h, 0xFF0000); g_fill(&cv, r.x + r.w - 1, r.y, 1, r.h, 0xFF0000);
        }
        g_fill(&cv, 0, cy, cv.w, 1, 0x00A0FF);
    }
}
