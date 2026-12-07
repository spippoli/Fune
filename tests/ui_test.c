/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The UI library draws every profile without SDL, and the dp sizes and tiers come out as designed. */
#include "draw.h"
#include "kreisel_engine.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void near(int got, int want) { assert(got >= want - 2 && got <= want + 2); }
int main(void)
{
    int i, w, h;
    {
        /* Canonical effect identities exist independently of installed DSPs.
         * A legacy CHO slot is really FLNG and must not become chorus-pink. */
        const uint32_t expected[K_FX_COLOR_COUNT] = {
            0xE5484D, 0x4285E8, 0x9299A3, 0xE9C344, 0xF08A42,
            0xA176DB, 0xE774AF, 0x39AE74, 0xAC815E, 0x303238,
            0x37BDCF, 0xA3CF4E, 0xE7E9EB, 0x6171C8, 0x40BAA6
        };
        for (int k = 0; k < K_FX_COLOR_COUNT; k++)
            assert(k_fx_color((KFxColorId)k) == expected[k]);
        assert(k_fx_color((KFxColorId)-1) == 0);
        assert(k_fx_color(K_FX_COLOR_COUNT) == 0);
        assert(k_fx_color_for_uid(K_UID('F','L','N','G')) == k_fx_color(K_FX_COLOR_FLANGER));
        assert(k_fx_color_for_uid(K_UID('D','R','V','E')) == k_fx_color(K_FX_COLOR_DRIVE));
        assert(k_fx_color_for_uid(K_UID('T','R','M','L')) == k_fx_color(K_FX_COLOR_TREMOLO));
        assert(k_fx_color_for_uid(K_UID('P','I','T','C')) == 0); /* pitch shift != harmonizer */
        assert(k_fx_color_for_uid(0) == 0);
    }
    for (i = 0; i < k_profile_count(); i++) {   /* every profile draws a frame at its own size */
        const KProfile *p = k_profile_at(i);
        KApp a;
        KCursorVisual c = {0};
        const GCanvas *cv;
        k_profile_size(p, &w, &h);
        k_init(&a);
        k_set_shown(&a, p->shown);
        assert(ui_draw_init(p, K_THEME_DARK));
        ui_draw(&a, &c, 0);
        cv = ui_draw_canvas();
        assert(cv->w == w && cv->h == h && cv->px[0] != 0);
        ui_draw_shutdown();
    }
    {   /* every label fits inside the smallest card: 240 wide, four cards */
        int fit = ((240 - 2 * 3) - 3 * 4) / 4 - 4, v, pg, k;   /* a label may use the card but for 2 px each side */
        for (v = 0; v < 2; v++) {
            g_font_vector(v);
            for (pg = 0; pg < K_PAGE_COUNT; pg++)
                for (k = 0; k < k_param_count((KPage)pg); k++) {
                    int tw = g_text_w(GF_S, ui_param_name((KPage)pg, k)) + (ui_param_track((KPage)pg, k) || ui_param_icon((KPage)pg, k) >= 0 ? 15 : 0);   /* (a track number in its cushion, or an icon) */
                    if (tw > fit) printf("label too wide: page %d %s %d > %d\n", pg, ui_param_name((KPage)pg, k), tw, fit);
                    assert(tw <= fit);
                }
        }
        g_font_vector(1);
    }
    {   /* the row of cards is as wide as the picture above it, on every profile */
        for (i = 0; i < k_profile_count(); i++) {
            const KProfile *p = k_profile_at(i);
            KApp b; KCursorVisual c = {0}; const GCanvas *cv; int y, x, first = -1, last = -1, cf = -1, cl = -1;
            k_profile_size(p, &w, &h);
            k_init(&b); k_set_shown(&b, p->shown);
            assert(ui_draw_init(p, K_THEME_DARK));
            ui_draw(&b, &c, 0); cv = ui_draw_canvas();
            for (y = 30; y < h - 3 - 24 - 3; y++)   /* every row of the picture: its leftmost and rightmost pixel */
                for (x = 0; x < w; x++)
                    if (cv->px[(size_t)y * w + x] != cv->px[(size_t)y * w]) { if (first < 0 || x < first) first = x; if (x > last) last = x; }
            for (x = 0; x < w; x++) {   /* the gauges of the cards at rest */
                y = h - 3 - 24 + 19;
                if (cv->px[(size_t)y * w + x] != cv->px[(size_t)y * w]) { if (cf < 0) cf = x; cl = x; }
            }
            if (first != cf || last != cl) printf("%s: picture %d..%d, cards %d..%d\n", p->name, first, last, cf, cl);
            assert(first >= cf - 1 && first <= cf && last >= cl && last <= cl + 1);   /* a rounded corner may bleed a pixel */
            ui_draw_shutdown();
        }
    }
    {   /* a popup keeps the screen drawing until it has faded, and one frame past it (else its last frame stays up) */
        KApp b; KCursorVisual c = {0};
        k_init(&b); k_balloon_show(&b.balloon, K_BALLOON_PAGE, 0);
        assert(ui_draw_init(k_profile_find("fm1"), K_THEME_DARK));
        assert(ui_draw(&b, &c, 0) && ui_draw(&b, &c, 1000) && ui_draw(&b, &c, 1700));
        assert(ui_draw(&b, &c, 1790));
        assert(!ui_draw(&b, &c, 1900));
        ui_draw_shutdown();
    }
    {   /* a line always ends: every slope between two points reaches the second (a loop that never ended hung the mixer) */
        GCanvas c; int x, y;
        assert(g_init(&c, 64, 64));
        for (y = 0; y < 64; y += 7) for (x = 0; x < 64; x += 5) { g_line(&c, 32, 32, x, y, 2, 0xFFFFFF); g_line(&c, x, y, 32, 32, 2, 0xFFFFFF); }
        g_free(&c);
    }
    {   /* every engine's labels fit its column on SYNTH (a quarter of 240, no icon); its macros, with their icons, a card (HOME) */
        KApp b; int e, i, fit = ((240 - 2 * 3) - 3 * 4) / 4 - 4, col = (240 - 2 * 3) / 4 - 2;
        k_init(&b);
        for (e = 0; e < K_ENGINE_COUNT; e++) {
            b.sound[0] = e;
            for (i = 0; i < 4; i++) {
                int tw = g_text_w(GF_S, ui_item_name(&b, K_PAGE_HOME, i)) + (ui_item_icon(&b, K_PAGE_HOME, i) >= 0 ? 15 : 0);
                if (tw > fit) printf("macro label too wide: %s %s %d\n", K_ENGINE[e].name, ui_item_name(&b, K_PAGE_HOME, i), tw);
                assert(tw <= fit);
            }
            for (i = 0; i < 1 + K_ENGINE[e].nparams; i++) {
                int tw = g_text_w(GF_S, ui_item_name(&b, K_PAGE_SOUND, i)), room = col;
                if (tw > room) printf("engine label too wide: %s %s %d\n", K_ENGINE[e].name, ui_item_name(&b, K_PAGE_SOUND, i), tw);
                assert(tw <= room);
            }
        }
    }
    {   /* a song saved with another engine in the slot (a bad engine index, parameters out of their range): every page still draws */
        KApp b;KCursorVisual c={0};int pg,k;
        assert(ui_draw_init(k_profile_find("fm1"),K_THEME_DARK));
        k_init(&b);b.sound[0]=9999;
        for(k=0;k<K_MAX_PARAMS;k++){b.params[0][K_PAGE_SOUND][k]=100000;b.params[0][K_PAGE_FX][k]=-100000;}
        for(pg=0;pg<K_PAGE_COUNT;pg++){k_open_page(&b,(KPage)pg);ui_draw(&b,&c,0);}
        b.sound[0]=-3;for(pg=0;pg<K_PAGE_COUNT;pg++){k_open_page(&b,(KPage)pg);ui_draw(&b,&c,0);}
        ui_draw_shutdown();
    }
    {   /* LFO, ARP, SCL and CLOCK: their labels fit a card with their icons */
        KApp b; int pg, i, fit = ((240 - 2 * 3) - 3 * 4) / 4 - 4;
        k_init(&b);
        for (pg = 0; pg < K_PAGE_COUNT; pg++) {
            if (!k_page_desc((KPage)pg)) continue;
            for (i = 0; i < 4; i++) {
                int tw = g_text_w(GF_S, ui_item_name(&b, (KPage)pg, i)) + (ui_item_icon(&b, (KPage)pg, i) >= 0 ? 15 : 0);
                if (tw > fit) printf("page label too wide: %d %s %d\n", pg, ui_item_name(&b, (KPage)pg, i), tw);
                assert(tw <= fit);
            }
        }
    }
    {   /* the inserts' labels, for every effect, fit a card with their icons */
        KApp b; int t, slot, f, fit = ((240 - 2 * 3) - 3 * 4) / 4 - 4;
        k_init(&b);
        for (t = 0; t < K_FX_TYPES; t++) for (slot = 0; slot < 2; slot++) for (f = 0; f < 4; f++) {
            int i = slot * 4 + f, tw;
            b.params[0][K_PAGE_FX][slot * 4] = t;
            tw = g_text_w(GF_S, ui_item_name(&b, K_PAGE_FX, i)) + (ui_item_icon(&b, K_PAGE_FX, i) >= 0 ? 15 : 0);
            if (tw > fit) fprintf(stderr, "insert label too wide: %s %d (max %d)\n", ui_item_name(&b, K_PAGE_FX, i), tw, fit);
            assert(tw <= fit);
        }
    }
    k_profile_size(k_profile_find("fm1"), &w, &h);       assert(w == 240 && h == 240);        /* a fixture is in dp already */
    k_profile_size(k_profile_find("mpc"), &w, &h);       near(w, 307); near(h, 230);
    k_profile_size(k_profile_find("psp"), &w, &h);       near(w, 598); near(h, 339);
    k_profile_size(k_profile_find("switch"), &w, &h);    assert(w == 640 && h == 360);        /* (1280 x 720 at 2x) */
    k_profile_size(k_profile_find("deck"), &w, &h);      near(w, 950); near(h, 594);
    k_profile_size(k_profile_find("ally"), &w, &h);      near(w, 976); near(h, 549);
    assert(k_profile_tier(k_profile_find("fm1")) == K_TIER_S && k_profile_tier(k_profile_find("zero")) == K_TIER_S);
    assert(k_profile_tier(k_profile_find("mpc")) == K_TIER_S);
    assert(k_profile_tier(k_profile_find("psp")) == K_TIER_M);
    assert(k_profile_tier(k_profile_find("switch")) == K_TIER_M && k_profile_tier(k_profile_find("ally")) == K_TIER_L);
    assert(!(k_profile_find("fm1")->input & (K_IN_PAD | K_IN_TOUCH | K_IN_KEYBOARD)));   /* the FM-1: knobs and keys only */
    assert((k_profile_find("fm1")->input & K_IN_KNOBS) && (k_profile_find("handheld")->input & (K_IN_PAD | K_IN_TOUCH)));
    assert(!k_profile_cursor(k_profile_find("fm1")) && !k_profile_cursor(k_profile_find("mpc")));   /* knobs and keys: no cursor */
    assert(k_profile_cursor(k_profile_find("handheld")) && k_profile_cursor(k_profile_find("zero")) && k_profile_cursor(k_profile_find("cores3")));
    assert(k_profile_scale(k_profile_find("fm1")) == 1.0f);
    assert(k_profile_scale(k_profile_find("ally")) > 1.9f && k_profile_scale(k_profile_find("psp")) < 0.9f);
    /* PHASE: one envelope page, three rows (DCO, DCW, DCA: A D S R each), drawn as three graphs on both screens */
    {
        KApp a; KCursorVisual cur = {0};
        const KProfile *fm1 = k_profile_find("fm1");
        const KProfile *wide = k_profile_find("handheld");
        int phase = k_engine_find(K_UID('K','P','H','S'));
        assert(phase >= 0 && fm1 && wide);
        k_init(&a); a.sound[0] = phase;
        assert(!strcmp(ui_item_name(&a, K_PAGE_ENV1, 0), "ATK") && !strcmp(ui_item_name(&a, K_PAGE_ENV1, 7), "REL"));
        assert(!strcmp(ui_item_name(&a, K_PAGE_ENV1, 10), "SUS") && !strcmp(ui_item_name(&a, K_PAGE_ENV1, 12), ""));
        assert(ui_draw_init(fm1, K_THEME_DARK));
        k_open_page(&a, K_PAGE_ENV1); ui_draw(&a, &cur, 0);
        k_open_page(&a, K_PAGE_ENV2); assert(a.page == K_PAGE_ENV1 && a.win == 8); ui_draw(&a, &cur, 500);
        ui_draw_shutdown();
        assert(ui_draw_init(wide, K_THEME_DARK));
        k_set_layout(&a, k_profile_layout(wide));
        k_open_page(&a, K_PAGE_ENV1);
        assert(k_page_count(&a, K_PAGE_ENV1) == 12 && !strcmp(ui_item_name(&a, K_PAGE_ENV1, 8), "ATK"));
        ui_draw(&a, &cur, 900);
        ui_draw_shutdown();
    }
#if K_WITH_VECTOR
    /* VECTOR uses the host-rendered XY pad on 240x240 and 320x180. Changing
     * XY must move its graphic, without changing the regular knob focus model. */
    {
        const char *const screens[] = {"fm1", "handheld"};
        for (unsigned k = 0; k < 2; k++) {
            const KProfile *p = k_profile_find(screens[k]);
            KApp a; KCursorVisual cursor = {0};
            const GCanvas *cv;
            unsigned long long before = 0, after = 0;
            int id = k_engine_find(K_UID('K','V','E','C'));
            assert(p && id >= 0 && ui_draw_init(p, K_THEME_DARK));
            k_init(&a);
            a.sound[0] = id;
            k_open_page(&a, K_PAGE_SOUND);
            k_set_shown(&a, p->shown);
            assert(a.focus_count > 0);
            a.params[0][K_PAGE_SOUND][4] = 0;
            a.params[0][K_PAGE_SOUND][5] = 0;
            ui_draw(&a, &cursor, 0);
            cv = ui_draw_canvas();
            for (int j = 0; j < cv->w * cv->h; j++) before += (unsigned long long)cv->px[j];
            a.params[0][K_PAGE_SOUND][4] = 127;
            a.params[0][K_PAGE_SOUND][5] = 127;
            ui_draw(&a, &cursor, 1000);
            for (int j = 0; j < cv->w * cv->h; j++) after += (unsigned long long)cv->px[j];
            assert(before != after);
            ui_draw_shutdown();
        }
    }
    /* Visual review regressions: all four VECTOR corner assignments have to
     * affect the visible host panel, on SOUND *and* EDIT at both sizes.
     * The same screen must keep valid focus bounds for its four knobs. */
    {
        const char *const profile[] = {"fm1", "handheld"};
        for (unsigned v = 0; v < 2; v++) {
            KApp a; KCursorVisual cur = {0};
            const KProfile *p = k_profile_find(profile[v]);
            const GCanvas *canvas;
            int id = k_engine_find(K_UID('K','V','E','C'));
            int pages[2] = {K_PAGE_SOUND, K_PAGE_EDIT};
            assert(p && id >= 0);
            assert(ui_draw_init(p, K_THEME_DARK));
            k_init(&a); a.sound[0] = id; k_set_shown(&a, p->shown);
            for (unsigned pg = 0; pg < 2; pg++) {
                unsigned long long sum[2] = {0, 0};
                k_open_page(&a, (KPage)pages[pg]);
                a.balloon.kind = 0; /* compare the visual only, not a toast */
                for (unsigned j = 0; j < 2; j++) {
                    /* The wave choice changes text on the XY preview while
                     * the position itself stays fixed (unlike the older test). */
                    a.params[0][K_PAGE_SOUND][4+6] = j ? 7 : 0;
                    ui_draw(&a, &cur, 100);
                    canvas = ui_draw_canvas();
                    for (int n = 0; n < canvas->w * canvas->h; n++)
                        sum[j] += (unsigned long long)canvas->px[n];
                    for (int k = 0; k < a.focus_count; k++) {
                        if (a.focus[k].kind != K_NODE_PARAM) continue;
                        KRect r = a.focus[k].bounds;
                        assert(r.w > 0 && r.h > 0);
                        assert(r.x >= 0 && r.y >= 0);
                        assert(r.x + r.w <= canvas->w && r.y + r.h <= canvas->h);
                    }
                }
                assert(sum[0] != sum[1]);
            }
            ui_draw_shutdown();
        }
    }
#endif
    /* An active FX pair and AMP's extra parameter row must render without
     * invalid rectangles or leaking an old FX row's parameter identities. */
    {
        const char *const profile[] = {"fm1", "handheld"};
        for (unsigned v = 0; v < 2; v++) {
            KApp a; KCursorVisual cur = {0};
            const KProfile *p = k_profile_find(profile[v]);
            assert(p && ui_draw_init(p, K_THEME_DARK));
            k_init(&a); k_set_shown(&a, p->shown); k_open_page(&a, K_PAGE_FX);
            a.params[0][K_PAGE_FX][0] = 1; /* DIST */
            a.params[0][K_PAGE_FX][4] = 2; /* CHO */
            ui_draw(&a, &cur, 100);
            assert(!strcmp(ui_item_name(&a, K_PAGE_FX, 1), "DRIV"));
            assert(!strcmp(ui_item_name(&a, K_PAGE_FX, 5), "RATE"));
            a.params[0][K_PAGE_FX][0] = 15; /* AMP: extended parameters */
            k_set_shown(&a, p->shown);
            a.win = 8;
            ui_draw(&a, &cur, 200);
            assert(!strcmp(ui_item_name(&a, K_PAGE_FX, 8), "BASS"));
            assert(!strcmp(ui_item_name(&a, K_PAGE_FX, 9), "MID"));
            assert(!strcmp(ui_item_name(&a, K_PAGE_FX, 10), "TREB"));
            ui_draw_shutdown();
        }
    }
    /* Wide ENV2 navigation was silently redirected to ENV1 with window 0.
     * Check both synth types, the real menu selection and device rotation. */
    {
        const int synths[1] = {k_engine_find(K_UID('K','A','N','L'))};   /* (PHASE has one page of three: below) */
        for (int e = 0; e < 1; e++) {
            KApp a;
            assert(synths[e] >= 0);
            k_init(&a);
            a.sound[0] = synths[e];
            k_set_layout(&a, K_LAY_ENV_PAIR);
            k_open_page(&a, K_PAGE_ENV2);
            assert(a.page == K_PAGE_ENV1 && a.win == 8);
            assert(k_page_count(&a, K_PAGE_ENV1) >= 12);
            { int ix = 8; assert(k_item_page(&a, K_PAGE_ENV1, &ix) == K_PAGE_ENV2 && ix == 0); }
            k_set_layout(&a, 0);
            assert(a.page == K_PAGE_ENV2 && a.win == 0);
            k_set_layout(&a, K_LAY_ENV_PAIR);
            assert(a.page == K_PAGE_ENV1 && a.win == 8);
            k_open_page(&a, K_PAGE_ENV1);
            assert(a.page == K_PAGE_ENV1 && a.win == 0);
            k_open_page(&a, K_PAGE_ENV2);
            assert(a.win == 8);
        }
        {   /* PHASE: ENV 2 opens its one page on the DCA row, on either screen, and a turn of the screen keeps it */
            KApp a;
            k_init(&a);
            a.sound[0] = k_engine_find(K_UID('K','P','H','S'));
            k_set_layout(&a, K_LAY_ENV_PAIR);
            k_open_page(&a, K_PAGE_ENV2); assert(a.page == K_PAGE_ENV1 && a.win == 8 && k_page_count(&a, K_PAGE_ENV1) == 12);
            k_set_layout(&a, 0); assert(a.page == K_PAGE_ENV1 && a.win == 8);
            k_open_page(&a, K_PAGE_ENV2); assert(a.page == K_PAGE_ENV1 && a.win == 8);
        }
        { /* Drum ENV2 stays on its single lane ENV page, not at item 8. */
            KApp a;
            k_init(&a);
            a.sound[0] = k_engine_find(K_UID('D','R','U','M'));
            k_set_layout(&a, K_LAY_ENV_PAIR);
            k_open_page(&a, K_PAGE_ENV2);
            assert(a.page == K_PAGE_ENV1 && a.win == 0);
        }
    }
    {   /* a page the engine does without (ORGAN's ENV): drawn over the last page, it leaves nothing of it (the ground is not painted
         * under a panel page) */
        static uint32_t fresh[480 * 320];
        int w, h, i, d = 0, pg;
        const KProfile *p = k_profile_find("fm1");
        KApp b; KCursorVisual c = {0}; const GCanvas *cv;
        k_profile_size(p, &w, &h);
        for (pg = 0; pg < 2; pg++) {
            const KPage page = pg ? K_PAGE_LFO : K_PAGE_ENV1;
            assert(ui_draw_init(p, K_THEME_DARK));
            k_init(&b); k_set_shown(&b, p->shown);
            b.sound[0] = k_engine_find(K_UID('K','O','G','N')); k_open_page(&b, page);
            ui_draw(&b, &c, 0); cv = ui_draw_canvas();
            memcpy(fresh, cv->px, (size_t)w * h * 4);
            b.sound[0] = 0; k_open_page(&b, page); ui_draw(&b, &c, 0);       /* ANALOG's page ... */
            b.sound[0] = k_engine_find(K_UID('K','O','G','N')); k_open_page(&b, page); ui_draw(&b, &c, 0);   /* ... then ORGAN's */
            for (i = 0; i < w * h; i++) d += cv->px[i] != fresh[i];
            ui_draw_shutdown();
        }
        if (d) printf("organ's empty pages: %d pixels left of the last page\n", d);
        assert(d == 0);
    }
    {   /* taps (ui_tap): the settings' rows of the tab shown, their tabs, outside the box; SAVE's slots and actions */
        KApp t; KCursorVisual c = {0};
        assert(ui_draw_init(k_profile_find("handheld"), K_THEME_DARK));
        k_init(&t); t.settings_open = 1; t.settings_sel = K_SET_RESTORE;
        ui_draw(&t, &c, 0);
        {   /* the RESTORE LAST row: where page_settings put it (the DISPLAY tab's rows must not answer there) */
            int x, y, hit = 0;
            for (y = 0; y < 180 && !hit; y++) for (x = 0; x < 320 && !hit; x++)
                if (ui_hit_menu_index(&t, x, y) == K_SET_RESTORE) { ui_tap(&t, x, y, 10); hit = 1; }
            assert(hit && t.settings_sel == K_SET_RESTORE && t.set_v[K_SET_RESTORE] == 1);   /* a tap on the row in hand: its value */
            ui_draw(&t, &c, 20); ui_tap(&t, x, y, 30); assert(t.set_v[K_SET_RESTORE] == 0);   /* again: round to ON */
            for (y = 0; y < 180; y++) for (x = 0; x < 320; x++) { const int h = ui_hit_menu_index(&t, x, y); assert(h < 0 || h >= K_SET_RESTORE); }   /* (no DISPLAY row left behind) */
        }
        ui_tap(&t, 2, 178, 40); assert(!t.settings_open);   /* outside the box: closed */
        k_init(&t); k_open_page(&t, K_PAGE_HOME); k_dispatch(&t, (KAction){K_ACT_SAVE, 0, 0, 50}); assert(t.save_open == 1);
        ui_draw(&t, &c, 60);
        {   int x, y, done = 0;
            for (y = 62; y < 180 && !done; y += 2) for (x = 60; x < 120 && !done; x += 2) {   /* (below the two sides, left of the actions) */
                ui_tap(&t, x, y, 70); if (t.save_sel[0] == 2) done = 1;
            }
            assert(done);   /* a slot row picks its slot */
        }
        {   /* a swipe on a value: down on the mixer's first card, up 20 px: five steps up; down again: back */
            int x, y, found = 0, v0;
            k_init(&t); k_open_page(&t, K_PAGE_MIXER);
            ui_draw(&t, &c, 100);
            for (y = 179; y > 0 && !found; y--) for (x = 0; x < 160 && !found; x++) {
                const int n = k_hit_focus(&t, x, y);
                if (n >= 0 && t.focus[n].kind == K_NODE_PARAM && t.focus[n].index == 0) found = 1;
            }
            assert(found);
            x--; y++;   /* (the loop's last step past it) */
            v0 = t.params[0][K_PAGE_MIXER][0];
            ui_touch(&t, 0, x, y, 110);
            ui_touch(&t, 1, x, y - 10, 120); ui_touch(&t, 1, x, y - 20, 130);
            assert(t.params[0][K_PAGE_MIXER][0] == v0 + 5);
            ui_touch(&t, 1, x, y, 140); ui_touch(&t, 2, x, y, 150);
            assert(t.params[0][K_PAGE_MIXER][0] == v0);
            {   /* a drag from where no value is: nothing turns (not the one that had the focus) */
                int ex, ey, got = 0;
                for (ey = 40; ey < 170 && !got; ey++) for (ex = 0; ex < 320 && !got; ex++)
                    if (k_hit_focus(&t, ex, ey) < 0 && !ui_hit_header(ex, ey)) got = 1;
                ex--; ey--;
                assert(got);
                ui_touch(&t, 0, ex, ey, 160); ui_touch(&t, 1, ex, ey - 20, 170); ui_touch(&t, 2, ex, ey - 20, 180);
                assert(t.params[0][K_PAGE_MIXER][0] == v0);
            }
        }
        ui_draw_shutdown();
    }
    {   /* the Switch's synth: ANALOG, its ENV and LFO on the same panel, each a target: a swipe on ENV 1's DEC turns ENV 1's DEC */
        KApp w; KCursorVisual c = {0};
        const KProfile *sp = k_profile_find("switch");
        int i, n = -1, d0;
        assert(ui_draw_init(sp, K_THEME_DARK));
        k_init(&w); k_set_shown(&w, sp->shown); k_set_layout(&w, k_profile_layout(sp));
        assert(w.lay & K_LAY_SYNTH_ALL);
        k_open_page(&w, K_PAGE_SOUND); ui_draw(&w, &c, 100);
        for (i = 0; i < w.focus_count; i++)
            if (w.focus[i].kind == K_NODE_PARAM && w.focus[i].index == k_engine_at(w.sound[0])->nparams + 1) n = i;
        assert(n >= 0 && w.focus[n].bounds.w > 0);
        d0 = w.params[0][K_PAGE_ENV1][1];
        {   const KRect r = w.focus[n].bounds;
            ui_touch(&w, 0, r.x + r.w / 2, r.y + r.h / 2, 110); ui_touch(&w, 1, r.x + r.w / 2, r.y + r.h / 2 - 12, 120); ui_touch(&w, 2, r.x + r.w / 2, r.y + r.h / 2 - 12, 130); }
        assert(w.params[0][K_PAGE_ENV1][1] == d0 + 3);
        ui_draw_shutdown();
    }
    {   /* the piano roll under a finger (the Switch's and the handheld's screens): a cell drawn, made longer, moved, a tap deletes */
        static const char *const PR[2] = {"switch", "handheld"};
        int pi;
        for (pi = 0; pi < 2; pi++) {
            KApp a; KCursorVisual c = {0};
            const KProfile *pf = k_profile_find(PR[pi]);
            uint32_t ms = 1000;
            int i, x0, y0, cw, n, slot;
            assert(ui_draw_init(pf, K_THEME_DARK));
            k_init(&a); k_set_shown(&a, pf->shown); k_set_layout(&a, k_profile_layout(pf));
            k_roll_fill(&a, 0, 0, 0, 60);
            k_open_page(&a, K_PAGE_ROLL);
            for (i = 0; i < 5; i++) ui_draw(&a, &c, ms += 16);
            {   /* the cells, from the step columns the roll set (K_NODE_STEP) */
                const KRect r0 = a.focus[0].bounds, r1 = a.focus[1].bounds;
                assert(a.focus[0].kind == K_NODE_STEP && r0.w > 0);
                cw = r1.x - r0.x; x0 = r0.x + cw / 2; y0 = r0.y + r0.h / 2;
            }
            ui_touch(&a, 0, x0 + 2 * cw, y0, ms); ui_touch(&a, 1, x0 + 4 * cw, y0, ms + 10); ui_touch(&a, 2, x0 + 4 * cw, y0, ms + 20);   /* drawn on step 2, 3 long */
            assert(k_roll_count(&a, 0, 0, 2) == 1);
            for (slot = 0; slot < K_ROLL_NOTES && !a.roll[0][slot].len; slot++) {}
            assert(slot < K_ROLL_NOTES && a.roll[0][slot].len == 3 && a.rlen[0] == 3);
            n = a.roll[0][slot].note;
            ui_draw(&a, &c, ms += 16);
            ui_touch(&a, 0, x0 + 2 * cw, y0, ms); ui_touch(&a, 1, x0 + 6 * cw, y0 - 2 * (a.focus[0].bounds.h / 21), ms + 10); ui_touch(&a, 2, x0 + 6 * cw, y0, ms + 20);   /* moved */
            assert((a.roll[0][slot].at & 15) == 6 && a.roll[0][slot].len == 3 && a.roll[0][slot].note > n && k_roll_count(&a, 0, 0, 2) == 0);
            ui_draw(&a, &c, ms += 16);
            ui_touch(&a, 0, x0 + 6 * cw, y0 - 2 * (a.focus[0].bounds.h / 21), ms); ui_touch(&a, 2, x0 + 6 * cw, y0 - 2 * (a.focus[0].bounds.h / 21), ms + 10);   /* a tap: gone */
            assert(!a.roll[0][slot].len && !a.steps[0][0]);
            {   int got; KNoteEv e; int on = 0, off = 0; while ((got = k_take_note(&a, &e))) { if (e.vel) on++; else off++; } assert(on >= 2 && on == off); }   /* (heard while held, let go) */
            ui_draw_shutdown();
        }
    }
    puts("kreisel ui tests: OK");
    return 0;
}
