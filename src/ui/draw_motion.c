/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* MOTION: the track's motion events and locks of the pattern in hand, a row each, and an add row.
 * The cards name the knobs: STEP, PARM, VAL, PLAY. */
#include "draw_int.h"

void page_motion(KApp *a)
{
    KAutoRow row[K_MOTIONS + K_LOCKS];
    const int t = a->track, pat = a->pattern[t] & 3;
    const int n = k_auto_rows(a, t, pat, row, K_MOTIONS + K_LOCKS);
    const int rows = n + 1;
    int r, off = a->motion_off, sel = a->motion_sel, vis;
    char line[32];
    KRect w = pic;
    if (sel < 0) sel = 0;
    if (sel > n) sel = n;
    vis = (w.h - 20) / 16;
    if (vis < 1) vis = 1;
    if (vis > 8) vis = 8;
    if (sel < off) off = sel;
    if (sel >= off + vis) off = sel - vis + 1;
    if (off < 0) off = 0;
    well(w);
    snprintf(line, sizeof line, "T%d %c  %s  %d", t + 1, 'A' + pat, (a->motion_on >> t & 1u) ? "Play" : "Off", n);
    g_text_box(&cv, w.x + 4, w.y + 2, w.w - 8, 14, GF_S, line, th.text, 0);
    if (!n) g_text_box(&cv, w.x + 6, w.y + 20, w.w - 12, 16, GF_S, "No events", th.dim, 0);
    for (r = 0; r < vis && off + r < rows; r++) {
        const int at_row = off + r, y = w.y + 18 + r * 16, on = at_row == sel;
        const int live = a->playing && a->step >= 0 && at_row < n && (row[at_row].at & 15) == (a->step & 15);
        if (at_row == n) snprintf(line, sizeof line, "+");
        else snprintf(line, sizeof line, "%2d %s %-4s %d", (row[at_row].at & 15) + 1, row[at_row].mode == K_AUTO_LOCK ? "LK" : row[at_row].mode == K_AUTO_SMOOTH ? "SM" : "AU",
                      k_motion_name(a, t, row[at_row].k), row[at_row].v);
        if (on) g_rrect(&cv, w.x + 2, y, w.w - 4, 15, 3, th.sel);
        else if (live) g_fill(&cv, w.x + 2, y + 6, 3, 3, th.accent);
        g_text_box(&cv, w.x + 8, y, w.w - 12, 15, GF_S, line, on ? th.ink : live ? th.text : th.mid, 0);
    }
}
