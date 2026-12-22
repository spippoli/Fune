/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Host tool: renders every page at the FM-1 (240x240) and the Cardputer Zero (320x170) profile into PNG files.
 *   kreisel_shots [outdir]     (default build/shots; files fm1_home.png, zero_mixer.png ...)
 * The PNG is written with stored (uncompressed) deflate blocks: no zlib needed. */
#include "draw.h"
#include "kreisel_engine.h"
#include "kreisel_save.h"
#include "kreisel_song.h"
#include "kreisel_io.h"
#include "kreisel_audio.h"
#include "kreisel_link.h"
#include "k_formant.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef G_RECORD   /* kreisel_sketch: the same screens as their shapes, a JSON line each (gfx_rec.h; tools/ui_sketch.py makes the .sketch) */
#include "gfx_rec.h"
FILE *g_rec_out;
int g_rec_depth;
static void rec_str(const char *s)
{
    fputc('"', g_rec_out);
    for (; s && *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', g_rec_out); if ((unsigned char)*s >= 32) fputc(*s, g_rec_out); }
    fputc('"', g_rec_out);
}
void g_rec(const char *kind, const int *iv, int ni, const uint32_t *cv, int nc, const char *s)
{
    int i;
    fprintf(g_rec_out, "{\"k\":\"%s\",\"i\":[", kind);
    for (i = 0; i < ni; i++) fprintf(g_rec_out, "%s%d", i ? "," : "", iv[i]);
    fprintf(g_rec_out, "],\"c\":[");
    for (i = 0; i < nc; i++) fprintf(g_rec_out, "%s%u", i ? "," : "", cv[i]);
    fprintf(g_rec_out, "]");
    if (s) { fprintf(g_rec_out, ",\"s\":"); rec_str(s); }
    fprintf(g_rec_out, "}\n");
}
void g_rec_curve16(const int *p16, int n, int th16, uint32_t col, int base)   /* (points in 1/16 px, th16 = thick / 2 + 1/2; 0: a fill) */
{
    int i;
    fprintf(g_rec_out, "{\"k\":\"curve\",\"t\":%.2f,\"b\":%d,\"c\":[%u],\"p\":[", th16 > 8 ? (th16 - 8) / 8.0 : 0.0, base, col);
    for (i = 0; i < n; i++) fprintf(g_rec_out, "%s%.2f,%.2f", i ? "," : "", p16[2 * i] / 16.0, p16[2 * i + 1] / 16.0);
    fprintf(g_rec_out, "]}\n");
}
#endif

static uint32_t crc_tab[256];
static void crc_init(void)
{
    uint32_t n, k, c;
    for (n = 0; n < 256; n++) { c = n; for (k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; crc_tab[n] = c; }
}
static uint32_t crc_upd(uint32_t c, const uint8_t *p, size_t n) { while (n--) c = crc_tab[(c ^ *p++) & 255u] ^ (c >> 8); return c; }
static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void chunk(FILE *f, const char *type, const uint8_t *d, size_t n)
{
    uint8_t h[8], t[4]; uint32_t c;
    be32(h, (uint32_t)n); memcpy(h + 4, type, 4); memcpy(t, type, 4);
    fwrite(h, 1, 8, f);
    c = crc_upd(0xFFFFFFFFu, t, 4);
    if (n) { fwrite(d, 1, n, f); c = crc_upd(c, d, n); }
    be32(h, ~c); fwrite(h, 1, 4, f);
}
static int write_png(const char *path, const GCanvas *cv)
{
    size_t rowb = 1 + (size_t)cv->w * 3, raw = rowb * (size_t)cv->h, nblk = (raw + 65534) / 65535, zn = 2 + raw + 5 * nblk + 4, i, o = 0, left;
    uint8_t *img = malloc(raw), *z = malloc(zn), ihdr[13];
    uint32_t a = 1, b = 0;
    FILE *f;
    int x, y;
    if (!img || !z) return 0;
    for (y = 0; y < cv->h; y++) {
        uint8_t *r = img + rowb * (size_t)y;
        r[0] = 0;
        for (x = 0; x < cv->w; x++) { uint32_t p = GPIX_RGB(cv->px[y * cv->w + x]); r[1 + 3 * x] = (uint8_t)(p >> 16); r[2 + 3 * x] = (uint8_t)(p >> 8); r[3 + 3 * x] = (uint8_t)p; }
    }
    for (i = 0; i < raw; i++) { a = (a + img[i]) % 65521u; b = (b + a) % 65521u; }
    z[o++] = 0x78; z[o++] = 0x01;
    for (i = 0, left = raw; left;) {
        size_t n = left > 65535 ? 65535 : left;
        z[o++] = left == n; z[o++] = (uint8_t)n; z[o++] = (uint8_t)(n >> 8); z[o++] = (uint8_t)~n; z[o++] = (uint8_t)(~n >> 8);
        memcpy(z + o, img + i, n); o += n; i += n; left -= n;
    }
    be32(z + o, (b << 16) | a); o += 4;
    be32(ihdr, (uint32_t)cv->w); be32(ihdr + 4, (uint32_t)cv->h); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    f = fopen(path, "wb");
    if (!f) { free(img); free(z); return 0; }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    chunk(f, "IHDR", ihdr, 13); chunk(f, "IDAT", z, o); chunk(f, "IEND", NULL, 0);
    fclose(f); free(img); free(z);
    return 1;
}

/* a store in memory with a few things in it, for the SAVE shots */
static uint8_t smem[2][K_USER_PRESETS][K_SAVE_BUF];
static long slen[2][K_USER_PRESETS];
static long s_read(void *c, int k, int s, uint8_t *b, size_t cap) { (void)c; if (slen[k][s] > (long)cap) return -1; memcpy(b, smem[k][s], (size_t)slen[k][s]); return slen[k][s]; }
static int s_write(void *c, int k, int s, const uint8_t *b, size_t n) { (void)c; memcpy(smem[k][s], b, n); slen[k][s] = (long)n; return 0; }
static int s_erase(void *c, int k, int s) { (void)c; slen[k][s] = 0; return 0; }
static const KStore SSTORE = {s_read, s_write, s_erase, 0, 0};
static void fill_store(void)
{
    static const char *const SONGS[3] = {"JAZZ NIGHT", "SUB DEMO", "TEST 3"};
    static const int AT[3] = {0, 1, 3};
    KApp a;
    int i;
    for (i = 0; i < 3; i++) { k_init(&a); a.bpm = 100 + i * 10; snprintf(a.song_name, sizeof a.song_name, "%s", SONGS[i]); slen[0][AT[i]] = (long)k_song_save(&a, smem[0][AT[i]], K_SAVE_BUF); }
    for (i = 0; i < 6; i++) { char nm[16]; k_init(&a); a.sound[0] = i % (K_ENGINE_COUNT - 1); snprintf(nm, sizeof nm, "%s %d", i % 2 ? "PAD" : "BASS", i + 1); slen[1][i] = (long)k_preset_save(&a, 0, nm, smem[1][i], K_SAVE_BUF); }
    k_store_set(&SSTORE);
}
#define K_SHOTS_LAST 89   /* the last of the shots past the pages (K_PAGE_COUNT + this) */
static void lower(char *d, const char *s) { for (; *s; s++, d++) *d = (char)(*s >= 'A' && *s <= 'Z' ? *s + 32 : *s == ' ' ? '_' : *s); *d = 0; }

static void eng_defaults(KApp *a, uint32_t uid)   /* track 1 on that engine, at its defaults */
{
    int e = k_engine_find(uid), i;
    if (e < 0) return;   /* (an engine not built in) */
    a->sound[0] = e;
    for (i = 0; i < K_ENGINE[e].nparams; i++) a->params[0][K_PAGE_SOUND][4 + i] = K_ENGINE[e].edit[i].def;
    if (K_ENGINE[e].gate) { a->params[0][K_PAGE_ENV1][0] = 0; a->params[0][K_PAGE_ENV1][2] = 100; a->params[0][K_PAGE_ENV1][3] = 10; }   /* (as engine_defaults) */
}
#if K_WITH_PLUG_LIST
/* the settings' Plugins list: a pretend FM-1 with images in its flash, driven by the core's keys */
static KPlugRow plug_rows[K_PLUGS_MAX];
static int plug_n;
static int pm_count(void *ctx) { (void)ctx; return plug_n; }
static int pm_row(void *ctx, int i, KPlugRow *out) { (void)ctx; if (i < 0 || i >= plug_n) return -1; *out = plug_rows[i]; return 0; }
static int pm_set_on(void *ctx, int i, int on) { (void)ctx; if (i < 0 || i >= plug_n || plug_rows[i].refused) return -1; plug_rows[i].on = (uint8_t)on; return 0; }
static int pm_erase(void *ctx, int i)
{
    (void)ctx;
    if (i < 0 || i >= plug_n || plug_rows[i].live) return -1;
    memmove(&plug_rows[i], &plug_rows[i + 1], sizeof plug_rows[0] * (size_t)(plug_n - i - 1));
    plug_n--;
    return 0;
}
static uint32_t pm_room(void *ctx)   /* the FM-1's region, 292 KiB, less what the images take */
{
    uint32_t u = 0; int i;
    (void)ctx;
    for (i = 0; i < plug_n; i++) u += plug_rows[i].size;
    return 292u * 1024u - u;
}
static const KPlugHost PM_HOST = {pm_count, pm_row, pm_set_on, pm_erase, pm_room, 0};
static int plug_mockups(const char *dir)
{
    static const char *PR[2] = {"fm1", "zero"};
    static const KPlugRow SOME[6] = {   /* (as the FM-1 has them: EPNO, Acid live; Mini switched off; Vector off; Macro on but refused) */
        {"EPNO", K_UID('e','p','n','o'), 1, 0, 1, 1, 0, 24576}, {"Acid", K_UID('a','c','i','d'), 2, 0, 1, 1, 0, 12288},
        {"Mini", K_UID('m','i','n','i'), 1, 0, 1, 1, 0, 16384}, {0, K_UID('v','e','c','t'), 2, 0, 0, 0, 0, 20480},
        {0, K_UID('m','a','c','r'), 1, 0, 1, 0, 1, 36864}, {"Ensemble", K_UID('e','n','s','m'), 2, 0, 1, 1, 0, 28672}};
    static const char *SHOT[10] = {"settings", "list", "menu", "next_start", "erase_menu", "erase_ask", "erased", "refused", "playing", "empty"};
    int pi, st, i;
    char path[512];
    k_plug_host_set(&PM_HOST);
    for (pi = 0; pi < 2; pi++) for (st = 0; st < 10; st++) {
        const KProfile *p = k_profile_find(PR[pi]);
        KApp a; KCursorVisual c = {0}; uint32_t now = 5000; int ok = 1;
        plug_n = st == 9 ? 0 : 6;
        for (i = 0; i < plug_n; i++) plug_rows[i] = SOME[i];
        k_init(&a); k_set_shown(&a, p->shown); k_set_layout(&a, k_profile_layout(p));
        a.battery = 3; k_open_page(&a, K_PAGE_HOME);
        k_dispatch(&a, (KAction){K_ACT_SETTINGS, 0, 0, now});
        a.settings_sel = K_SET_PLUGINS;
#define PK(t, x) k_dispatch(&a, (KAction){(t), (x), 0, now += 10})
        if (st > 0) PK(K_ACT_SAVE, 0);                                    /* SAVE on Plugins: the list */
        if (st == 2) PK(K_ACT_SAVE, 0), ok = a.plugs_act == K_PLUGS_MENU;   /* SAVE on EPNO: its menu (Off; Erase dim: live) */
        if (st == 3) { PK(K_ACT_FOCUS_NEXT, 0); PK(K_ACT_FOCUS_NEXT, 0); PK(K_ACT_SAVE, 0); PK(K_ACT_SAVE, 0); ok = !plug_rows[2].on; }   /* Mini off: from the next start */
        if (st >= 4 && st <= 6) { for (i = 0; i < 3; i++) PK(K_ACT_FOCUS_NEXT, 0); PK(K_ACT_SAVE, 0); PK(K_ACT_FOCUS_NEXT, 0); ok = a.plugs_mrow == K_PLUGS_M_ERASE; }   /* vect: Erase */
        if (st >= 5 && st <= 6) PK(K_ACT_SAVE, 0), ok = ok && a.plugs_act == K_PLUGS_SURE;   /* asked */
        if (st == 6) PK(K_ACT_SAVE, 0), ok = ok && plug_n == 5;                               /* erased */
        if (st == 7) { for (i = 0; i < 4; i++) PK(K_ACT_FOCUS_NEXT, 0); PK(K_ACT_SAVE, 0); PK(K_ACT_SAVE, 0); ok = a.plugs_no_ms != 0; }   /* macr: refused, its switch too */
        if (st == 8) { a.playing = 1; a.step = 5; PK(K_ACT_FOCUS_NEXT, 0); PK(K_ACT_SAVE, 0); PK(K_ACT_SAVE, 0); ok = plug_rows[1].on && a.plugs_no_ms; }   /* playing: no */
#undef PK
        if (!ok || (st > 0 && !a.plugs_open)) {
            fprintf(stderr, "plugins %s %s: the keys did not do what they should\n", PR[pi], SHOT[st]);
            return 1;
        }
        if (!ui_draw_init(p, K_THEME_DARK)) return 1;
        for (i = 0; i < 30; i++) ui_draw(&a, &c, now + 16u * (unsigned)i);   /* (the cursor's corners settle) */
        snprintf(path, sizeof path, "%s/plugins_%s_%02d_%s.png", dir, PR[pi], st + 1, SHOT[st]);
        if (!write_png(path, ui_draw_canvas())) return 1;
        ui_draw_shutdown();
    }
    k_plug_host_set(0);
    return 0;
}
#endif
/* look mockups (not docs/screens): KREISEL_MOCKUPS=dir kreisel_shots ... writes their pieces into dir
 * (tools/mockup_sheet.py lays them side by side). K7: the mutes in the header, its two looks, on the FM-1 and the Zero, on STEP */
static int mockups(const char *dir)
{
    static const char *PR[2] = {"fm1", "zero"};
    int pi, v, st;
    char path[512];
    for (pi = 0; pi < 2; pi++) for (v = 1; v <= 2; v++) for (st = 0; st < 3; st++) {
        const KProfile *p = k_profile_find(PR[pi]);
        KApp a; KCursorVisual c = {0}; uint32_t now = 5000; int t, i;
        k_init(&a); k_set_shown(&a, p->shown); k_set_layout(&a, k_profile_layout(p));
        for (t = 0; t < K_TRACKS; t++) for (i = 0; i < K_STEPS; i += 2 + t % 2) k_roll_add(&a, t, 0, i, 48 + (i * 5 + t * 3) % 17, 1 + i % 3, 90);
        a.playing = 1; a.step = 5; a.beat = 1; a.battery = 3; a.out_lv[0] = 60; a.out_lv[1] = 64;
        k_open_page(&a, K_PAGE_STEP);
        if (st == 1) a.mute = 1u << 2;               /* track 3 muted */
        if (st == 2) { a.mute = 1u << 2; a.solo = 1u << 1; }   /* and track 2 soloed */
        ui_header_mutes(v);
        if (!ui_draw_init(p, K_THEME_DARK)) return 1;
        ui_draw(&a, &c, now);
        snprintf(path, sizeof path, "%s/k7_%s_%c_%d.png", dir, PR[pi], 'a' + v - 1, st);
        if (!write_png(path, ui_draw_canvas())) return 1;
        ui_draw_shutdown();
    }
    ui_header_mutes(0);
    /* K13: TRACKS with each built-in engine's face: set A Retro Organ Digital Formant, set B Phase Trio Lofi Drum; looks 0 (today),
     * 1 (face + notes), 2 (face alone); each track sounding a little less than the one above it */
    for (pi = 0; pi < 2; pi++) for (v = 0; v <= 2; v++) for (st = 0; st < 2; st++) {
        static const uint32_t SET[2][4] = {{K_UID('K','A','N','L'), K_UID('K','O','G','N'), K_UID('K','F','M','2'), K_UID('K','F','M','T')},
                                           {K_UID('K','P','H','S'), K_UID('K','T','R','I'), K_UID('K','L','O','F'), K_UID('D','R','U','M')}};
        const KProfile *p = k_profile_find(PR[pi]);
        KApp a; KCursorVisual c = {0}; uint32_t now = 5000; int t, i;
        k_init(&a); k_set_shown(&a, p->shown); k_set_layout(&a, k_profile_layout(p));
        for (t = 0; t < K_TRACKS && t < 4; t++) {
            const int e = k_engine_find(SET[st][t]);
            if (e < 0) continue;
            k_track_engine(&a, t, e);
            for (i = 0; i < K_ENGINE[e].nparams; i++) a.params[t][K_PAGE_SOUND][4 + i] = K_ENGINE[e].edit[i].def;
            if (K_ENGINE[e].drum) for (i = 0; i < K_LANES; i++) a.lane_on[t][i] = (uint16_t)(0x1111u << (i % 4));
            else for (i = 0; i < K_STEPS; i += 2 + t % 2) k_roll_add(&a, t, 0, i, 48 + (i * 5 + t * 3) % 17, 1 + i % 3, 90);
            a.hit_ms[t] = now - 60u * (unsigned)(t + 1); a.hit_v[t] = (uint8_t)(95 - 20 * t);
        }
        if (st == 0) { a.params[2][K_PAGE_SOUND][4 + 4] = 100; a.params[3][K_PAGE_SOUND][4] = 40; }   /* (Digital's INDEX up; the Formant near E) */
        else { a.params[0][K_PAGE_SOUND][4 + 6] = 110; a.params[2][K_PAGE_SOUND][4 + 2] = 5; a.params[2][K_PAGE_SOUND][4 + 3] = 70; }   /* (Phase bent; Lofi crushed, held) */
        a.playing = 1; a.step = 5; a.beat = 1; a.battery = 3;
        k_open_page(&a, K_PAGE_TRACKS);
        ui_tracks_faces(v);
        if (!ui_draw_init(p, K_THEME_DARK)) return 1;
        ui_draw(&a, &c, now);
        snprintf(path, sizeof path, "%s/k13_%s_%d_%c.png", dir, PR[pi], v, 'a' + st);
        if (!write_png(path, ui_draw_canvas())) return 1;
        ui_draw_shutdown();
    }
    ui_tracks_faces(0);
#if K_WITH_PLUG_LIST
    if (plug_mockups(dir)) return 1;
#endif
    return 0;
}
/* ORGAN's Rotary half disc and Vib/Cho knob after Doctor Ivanov's panel (KREISEL_ORGAN_SHOTS=dir): on the FM-1, a
 * 320 x 180 screen and the Zero's 320 x 170, each Rotary value, each Vib/Cho value, the one in hand and just turned; his two panels (felucca_my2.jpg) */
static int organ_shots(const char *dir)
{
    static const struct { const char *name; signed char bars[9]; signed char rot, vib, perc, sel, hot; } S[] = {
        {"my2_left", {8, 8, 8, 8, 8, 8, 8, 8, 8}, 2, 3, 2, 0, -1}, {"my2_right", {5, 7, 3, 7, 6, 8, 2, 8, 1}, 1, 2, 2, 0, -1},
        {"rot_0", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 0, 3, 2, 0, -1}, {"rot_S", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 3, 2, 0, -1},
        {"rot_F", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 2, 3, 2, 0, -1}, {"rot_F_hot", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 2, 3, 2, 0, 0},
        {"vib_off", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 0, 2, 1, -1}, {"vib_V1", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 1, 2, 1, -1},
        {"vib_V2", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 2, 2, 1, -1}, {"vib_V3", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 3, 2, 1, -1},
        {"vib_C1", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 4, 2, 1, -1}, {"vib_C2", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 5, 2, 1, -1},
        {"vib_C3", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 6, 2, 1, -1}, {"vib_C3_hot", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 6, 2, 1, 1},
        {"perc_sel", {8, 8, 8, 0, 0, 0, 0, 0, 0}, 1, 3, 2, 2, -1}, {"bars_sel", {8, 6, 8, 4, 0, 3, 0, 0, 2}, 1, 3, 2, 5, -1}};
    int pi, k, n;
    char path[512];
    for (pi = 0; pi < 3; pi++) for (n = 0; n < (int)(sizeof S / sizeof S[0]); n++) {
        KApp a; KCursorVisual c = {0}; uint32_t now = 5000; int f;
        const KProfile *p = k_profile_find(pi == 2 ? "zero" : pi ? "handheld" : "fm1");
        k_init(&a); k_set_shown(&a, p->shown); k_set_layout(&a, k_profile_layout(p));
        eng_defaults(&a, K_UID('K','O','G','N'));
        k_open_page(&a, K_PAGE_SOUND);
        for (k = 0; k < 9; k++) *k_param(&a, K_PAGE_SOUND, 3 + k) = S[n].bars[k];
        *k_param(&a, K_PAGE_SOUND, 0) = S[n].rot; *k_param(&a, K_PAGE_SOUND, 1) = S[n].vib; *k_param(&a, K_PAGE_SOUND, 2) = S[n].perc;
        a.win = S[n].sel / a.shown * a.shown;   /* (the one in hand in the window: the FM-1's row) */
        k_set_shown(&a, a.shown);
        for (f = 0; f < a.focus_count; f++) if (a.focus[f].kind == K_NODE_PARAM && a.focus[f].index == S[n].sel) a.focused = f;
        if (S[n].hot >= 0) { a.touched |= (uint64_t)1 << S[n].hot; a.touch_ms[S[n].hot] = now - 50; }
        if (!ui_draw_init(p, K_THEME_DARK)) return 1;
        ui_draw(&a, &c, now);
        snprintf(path, sizeof path, "%s/%s_%s.png", dir, pi == 2 ? "zero" : pi ? "w320x180" : "fm1", S[n].name);
        if (!write_png(path, ui_draw_canvas())) return 1;
        ui_draw_shutdown();
    }
    return 0;
}
int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "build/shots";
    fill_store();
    static const char *PROF[2] = {"fm1", "zero"};
    int pi, pg, t, i, n = 0, np = 2;
    if (argc > 2) { PROF[0] = argv[2]; np = 1; }   /* kreisel_shots dir switch: one other profile (not the documented set) */
    crc_init();
    for (pi = 0; pi < np; pi++) {
        const KProfile *p = k_profile_find(PROF[pi]);
        for (pg = 0; pg <= K_PAGE_COUNT + K_SHOTS_LAST; pg++) {   /* past the pages: the page menu, the settings, SYNTH with its hint, each engine's SOUND and EDIT */
            KApp a; KCursorVisual c = {0}; char name[48], path[256]; uint32_t now = 5000;
            k_init(&a); k_set_shown(&a, p->shown); k_set_layout(&a, k_profile_layout(p));
            a.sound[1] = K_ENGINE_COUNT - 1;   /* track 2 is the drum track (DRUM page) */
            for (i = 0; i < K_ENGINE[K_ENGINE_COUNT - 1].nparams; i++) a.params[1][K_PAGE_SOUND][4 + i] = K_ENGINE[K_ENGINE_COUNT - 1].edit[i].def;   /* at its defaults */
            for (t = 0; t < K_TRACKS; t++) {
                a.hit_ms[t] = now - 60u * (unsigned)(t + 1); a.hit_v[t] = (uint8_t)(95 - 20 * t);
                for (i = 0; i < K_STEPS; i += 2 + t % 2) { k_roll_add(&a, t, a.pattern[t], i, 48 + (i * 5 + t * 3) % 17, 1 + i % 3, 60 + (i * 11) % 60); }
            }
            for (i = 0; i < K_LANES; i++) { int q; a.lane_on[1][i] = (uint16_t)(0x1111u << (i % 4)) | (uint16_t)(i * 0x0505u); for (q = 0; q < 4; q++) a.lane_pat[1][q][i] = a.lane_on[1][i]; }   /* (every pattern the same beat) */
            a.playing = 1; a.step = 5; a.beat = 1; a.master = 80; a.battery = 3; a.out_lv[0] = 78; a.out_lv[1] = 93;   /* (the meter: left green, right into the red) */
            a.track = pg == K_PAGE_DRUM ? 1 : 0;
            {   /* a song to show (the app starts empty): five scenes (the fourth rests track 2), a chain of seven entries */
                static const KChainEntry CH[7] = {{0, 2}, {1, 2}, {2, 4}, {1, 1}, {3, 4}, {4, 2}, {0, 1}};
                for (i = 0; i < 5; i++) for (t = 0; t < K_TRACKS; t++) a.scene[i][t] = (uint8_t)(i == 3 && t == 1 ? K_SCENE_REST : (i + t) % 4);
                for (i = 0; i < 7; i++) a.chain[i] = CH[i];
            }
            if (pg == K_PAGE_SONG) { a.chain_play = 1; a.chain_pos = 2; a.chain_bar0 = 4; a.bars_played = 6; a.scene_now = 2; }   /* SONG: entry 3 playing,
                                                * its second bar of four: framed, its playhead */
            if (pg == K_PAGE_ARP) { static const uint8_t H[8] = {60, 64, 67, 72, 67, 64, 60, 55}; for (i = 0; i < 8; i++) a.arp_hist[0][i] = H[i]; a.arp_n[0] = 8; a.arp_ms[0] = now - 60; a.clock_ms = now; }   /* (the arp playing) */
            if (pg == K_PAGE_MOTION) {   /* a cutoff sweep and one lock, the step playing marked */
                k_motion_set(&a, 0, 0, 0, 12, 40); k_motion_set(&a, 0, 4, 0, 12, 90); k_motion_set(&a, 0, 8, 0, 12, 20);
                k_lock_set(&a, 0, 5, 0, K_LOCK_LEVEL, 70); a.motion_sel = 1;
            }
            if (pg == K_PAGE_COUNT + 1 || pg == K_PAGE_COUNT + 28 || pg == K_PAGE_ENV_DEST || pg == K_PAGE_CLOCK) continue;   /* (ENV DEST, CLOCK: their values only, on ENV 1 and ENV 2's rows, on SEQ's and SONG's cards; no page; were the settings: none yet; DRUM's LFO wave: DRUM has no LFO) */
            if (pg < K_PAGE_COUNT && k_page_folded(&a, (KPage)pg)) continue;   /* (a big screen: ENV, LFO, EDIT are on SOUND, no page of their own to shoot) */
            if (pg >= K_PAGE_COUNT + 19 && pg <= K_PAGE_COUNT + 22) continue;   /* (were ENSEMBLE's and VECTOR's: plugins now, plugins/) */
            if (pg == K_PAGE_COUNT) { k_open_page(&a, K_PAGE_HOME); a.menu_open = 1; a.menu_group = K_GROUP_PATTERN; a.menu_selected = 1; snprintf(name, sizeof name, "menu"); }
            else if (pg == K_PAGE_COUNT + 3) { eng_defaults(&a, K_UID('K','L','O','F')); k_open_page(&a, K_PAGE_SOUND); snprintf(name, sizeof name, "lofi_sel"); }
            else if (pg == K_PAGE_COUNT + 4) { eng_defaults(&a, K_UID('K','L','O','F')); k_open_page(&a, K_PAGE_EDIT); snprintf(name, sizeof name, "lofi_edit"); }
            else if (pg == K_PAGE_COUNT + 5) { eng_defaults(&a, K_UID('K','L','O','F')); k_open_page(&a, K_PAGE_ENV1); snprintf(name, sizeof name, "lofi_env1"); }
            else if (pg == K_PAGE_COUNT + 6) { eng_defaults(&a, K_UID('K','P','H','S')); k_open_page(&a, K_PAGE_SOUND); snprintf(name, sizeof name, "phase_sel"); }
            else if (pg == K_PAGE_COUNT + 7) { eng_defaults(&a, K_UID('K','P','H','S')); k_open_page(&a, K_PAGE_EDIT); snprintf(name, sizeof name, "phase_edit"); }
            else if (pg == K_PAGE_COUNT + 8) { eng_defaults(&a, K_UID('K','T','R','I')); k_open_page(&a, K_PAGE_SOUND); snprintf(name, sizeof name, "trio_sel"); }
            else if (pg == K_PAGE_COUNT + 9) { eng_defaults(&a, K_UID('K','T','R','I')); k_open_page(&a, K_PAGE_EDIT); snprintf(name, sizeof name, "trio_edit"); }
            else if (pg == K_PAGE_COUNT + 10) { eng_defaults(&a, K_UID('K','O','G','N')); k_open_page(&a, K_PAGE_SOUND); snprintf(name, sizeof name, "organ_sel"); }
            else if (pg == K_PAGE_COUNT + 11) { eng_defaults(&a, K_UID('K','O','G','N')); k_open_page(&a, K_PAGE_EDIT); snprintf(name, sizeof name, "organ_edit"); }
            else if (pg == K_PAGE_COUNT + 12) { eng_defaults(&a, K_UID('K','O','G','N')); k_open_page(&a, K_PAGE_ENV1); a.win = 4; snprintf(name, sizeof name, "organ_env1"); }   /* (its second row in hand: FLT SHP dim) */
            else if (pg == K_PAGE_COUNT + 13) { eng_defaults(&a, K_UID('K','O','G','N')); k_open_page(&a, K_PAGE_LFO); a.win = 4; snprintf(name, sizeof name, "organ_lfo"); }
            else if (pg == K_PAGE_COUNT + 14) { a.missing[0].uid = K_UID('f','u','z','z'); a.missing[0].version = 1; k_open_page(&a, K_PAGE_ENV1); snprintf(name, sizeof name, "missing_env1"); }   /* a plugin missing: the plain skin */
            else if (pg == K_PAGE_COUNT + 15) { a.track = 1; k_open_page(&a, K_PAGE_SOUND); snprintf(name, sizeof name, "drum_sel"); }
            else if (pg == K_PAGE_COUNT + 16) { a.track = 1; k_open_page(&a, K_PAGE_EDIT); snprintf(name, sizeof name, "drum_edit"); }
            else if (pg == K_PAGE_COUNT + 17) { a.track = 1; a.lane_p[1][0][K_LANE_ENV + 1] = 80; a.lane_p[1][0][K_LANE_ENV + 3] = 40; k_open_page(&a, K_PAGE_ENV1); snprintf(name, sizeof name, "drum_env1"); }
            else if (pg == K_PAGE_COUNT + 18) { a.track = 1; k_open_page(&a, K_PAGE_LFO); a.win = 8; snprintf(name, sizeof name, "drum_lfo"); }
            else if (pg == K_PAGE_COUNT + 23) { eng_defaults(&a, K_UID('K','P','H','S')); k_open_page(&a, K_PAGE_ENV1); snprintf(name, sizeof name, "phase_dcw"); }
            else if (pg == K_PAGE_COUNT + 24) { eng_defaults(&a, K_UID('K','P','H','S')); k_open_page(&a, K_PAGE_ENV2); snprintf(name, sizeof name, "phase_dca"); }
            else if (pg == K_PAGE_COUNT + 25) {
                eng_defaults(&a, K_UID('K','P','H','S'));
                k_open_page(&a, K_PAGE_ENV1);
                a.menu_open = 1; a.menu_group = K_GROUP_ENV; a.menu_selected = 1;
                snprintf(name, sizeof name, "phase_env_menu");
            }
            else if (pg == K_PAGE_COUNT + 26) {
                k_open_page(&a, K_PAGE_FX);
                a.params[0][K_PAGE_FX][0] = 1; /* DIST */
                a.params[0][K_PAGE_FX][1] = 76; a.params[0][K_PAGE_FX][2] = 35; a.params[0][K_PAGE_FX][3] = 60;
                a.params[0][K_PAGE_FX][4] = 2; /* CHO */
                a.params[0][K_PAGE_FX][5] = 28; a.params[0][K_PAGE_FX][6] = 67; a.params[0][K_PAGE_FX][7] = 40;
                snprintf(name, sizeof name, "fx_loaded");
            }
            else if (pg == K_PAGE_COUNT + 27) {
                k_open_page(&a, K_PAGE_FX);
                a.params[0][K_PAGE_FX][0] = 15; /* AMP: has more than two parameters */
                for (i = 8; i < 12; i++) *k_param(&a, K_PAGE_FX, i) = 20 + (i - 8) * 22;
                a.win = 8; /* the first extra row, not just the initial two FX parameters */
                k_set_shown(&a, p->shown);
                snprintf(name, sizeof name, "fx_extended");
            }
            else if (pg == K_PAGE_COUNT + 29) { k_open_page(&a, K_PAGE_HOME); a.playing = 0; a.song_from = 2; snprintf(a.song_name, sizeof a.song_name, "SUB DEMO"); k_dispatch(&a, (KAction){K_ACT_SAVE, 0, 0, now}); a.save_act = K_SAVE_LOAD; snprintf(name, sizeof name, "save_song"); }
            else if (pg == K_PAGE_COUNT + 30) { k_open_page(&a, K_PAGE_SOUND); a.playing = 0; k_dispatch(&a, (KAction){K_ACT_SAVE, 0, 0, now}); a.save_open = 2; a.save_act = K_SAVE_NONE; a.save_sel[1] = 2; snprintf(name, sizeof name, "save_sound"); }
            else if (pg == K_PAGE_COUNT + 31) { k_open_page(&a, K_PAGE_HOME); a.playing = 0; k_dispatch(&a, (KAction){K_ACT_SAVE, 0, 0, now}); a.save_sel[0] = 1; a.save_act = K_SAVE_NAME; k_dispatch(&a, (KAction){K_ACT_SAVE, 0, 0, now}); snprintf(name, sizeof name, "save_name");   /* the menu's Name, SAVE */ }
            else if (pg == K_PAGE_COUNT + 32) { eng_defaults(&a, K_UID('K','F','M','2')); k_open_page(&a, K_PAGE_SOUND); snprintf(name, sizeof name, "fm2_sel"); }
            else if (pg == K_PAGE_COUNT + 33) { eng_defaults(&a, K_UID('K','F','M','2')); k_open_page(&a, K_PAGE_EDIT); snprintf(name, sizeof name, "fm2_edit"); }
            else if (pg == K_PAGE_COUNT + 34) { a.track = 1; k_open_page(&a, K_PAGE_SOUND); k_balloon_show(&a.balloon, K_BALLOON_HINT, now - 500); snprintf(name, sizeof name, "drum_hint"); }
            else if (pg == K_PAGE_COUNT + 35) { k_open_page(&a, K_PAGE_SOUND); a.preset_slot[0] = 3; snprintf(a.preset_name[0], sizeof a.preset_name[0], "MY BASS"); a.save_ask = 1; snprintf(name, sizeof name, "save_ask"); }
            else if (pg == K_PAGE_COUNT + 36) { k_open_page(&a, K_PAGE_HOME); snprintf(a.preset_name[0], sizeof a.preset_name[0], "Fat Bass"); k_balloon_show(&a.balloon, K_BALLOON_PRESET, now - 500); snprintf(name, sizeof name, "preset_balloon"); }
            else if (pg == K_PAGE_COUNT + 37) { k_open_page(&a, K_PAGE_HOME); snprintf(a.preset_name[0], sizeof a.preset_name[0], "Fat Bass"); a.factory[0] = 0; a.preset_dirty[0] = 1; k_balloon_show(&a.balloon, K_BALLOON_DIRTY, now - 500); snprintf(name, sizeof name, "preset_dirty"); }
            else if (pg == K_PAGE_COUNT + 38) { k_open_page(&a, K_PAGE_HOME); a.settings_open = 1; a.settings_sel = K_SET_ANIM; a.set_v[K_SET_LEDS] = 1; snprintf(name, sizeof name, "settings"); }
            else if (pg == K_PAGE_COUNT + 39) { k_open_page(&a, K_PAGE_FX); a.settings_open = 1; a.settings_sel = K_SET_CLEAR; a.set_ask = 1; snprintf(name, sizeof name, "settings_clear"); }
            else if (pg == K_PAGE_COUNT + 40) {   /* the tools' list on ROLL: EUCLID tried on the pattern (its values red) */
                k_open_page(&a, K_PAGE_ROLL); a.playing = 0;
                k_dispatch(&a, (KAction){K_ACT_TOOLS, 0, 0, now});
                k_dispatch(&a, (KAction){K_ACT_FOCUS_NEXT, 0, 0, now});
                k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 0, 2, now});
                snprintf(name, sizeof name, "roll_tools");
            }
            else if (pg == K_PAGE_COUNT + 41) {   /* on DRUM: the lane in hand, RANDOM in hand */
                a.track = 1; k_open_page(&a, K_PAGE_DRUM); a.playing = 0; a.cur_lane[1] = 2;
                k_dispatch(&a, (KAction){K_ACT_TOOLS, 0, 0, now});
                k_dispatch(&a, (KAction){K_ACT_FOCUS_NEXT, 0, 0, now}); k_dispatch(&a, (KAction){K_ACT_FOCUS_NEXT, 0, 0, now});
                snprintf(name, sizeof name, "drum_tools");
            }
            else if (pg >= K_PAGE_COUNT + 42 && pg <= K_PAGE_COUNT + 45) {   /* the other pages' tools: SONG (DUPLICATE in hand), SYNTH (RANDOM
                                                * tried), MIXER, FX */
                static const KPage TP[4] = {K_PAGE_SONG, K_PAGE_SOUND, K_PAGE_MIXER, K_PAGE_FX};
                static const char *const TN[4] = {"song_tools", "synth_tools", "mixer_tools", "fx_tools"};
                const int w = pg - K_PAGE_COUNT - 42;
                k_open_page(&a, TP[w]); a.playing = 0;
                k_dispatch(&a, (KAction){K_ACT_TOOLS, 0, 0, now});
                if (w == 0) k_dispatch(&a, (KAction){K_ACT_FOCUS_NEXT, 0, 0, now});
                if (w == 1) k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 0, 2, now});
                if (w == 3) k_dispatch(&a, (KAction){K_ACT_FOCUS_NEXT, 0, 0, now});
                snprintf(name, sizeof name, "%s", TN[w]);
            }
            else if (pg == K_PAGE_COUNT + 46) {   /* the tracker view (SEQ's tools, Tracker): the steps 4 on, the playhead at 5 */
                k_open_page(&a, K_PAGE_ROLL); a.rows_view = 1;
                for (i = 0; i < 4; i++) k_dispatch(&a, (KAction){K_ACT_DOWN, 0, 0, now});
                snprintf(name, sizeof name, "tracker");
            }
            else if (pg == K_PAGE_COUNT + 47) {   /* the steps' chances (2026-11-12): on DRUM, the odd steps at 50 %, the sixth at 25 % (fainter);
                                                * the tools at Chance, 75 % tried on the step in hand */
                a.track = 1; k_open_page(&a, K_PAGE_DRUM); a.playing = 0; a.cur_lane[1] = 2;
                for (i = 1; i < K_STEPS; i += 2) k_chance_set(&a, 1, a.pattern[1], i, 2);
                k_chance_set(&a, 1, a.pattern[1], 6, 3);
                k_lane_step_toggle(&a, 1, 2, 4); k_lane_step_toggle(&a, 1, 2, 4);   /* (the step in hand: the fifth) */
                k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 3, 2, now});   /* K4: the step in hand's chance (its card, in use) */
                snprintf(name, sizeof name, "drum_chance");
            }
            else if (pg == K_PAGE_COUNT + 48) { k_open_page(&a, K_PAGE_HOME); a.settings_open = 1; a.settings_sel = K_SET_METRO; a.set_v[K_SET_METRO] = 1; a.set_v[K_SET_COUNT] = 1; snprintf(name, sizeof name, "settings_metro"); }   /* the metronome's tab */
            else if (pg == K_PAGE_COUNT + 49) {   /* a tool's values (the action sheets): a cursor's second box, Euclid opened and turned; a knobs
                                                 * device's values over its knobs */
                k_open_page(&a, K_PAGE_ROLL); a.playing = 0;
                k_dispatch(&a, (KAction){K_ACT_TOOLS, 0, 0, now});
                if (a.lay & K_LAY_SHEET_CURSOR) { k_dispatch(&a, (KAction){K_ACT_DOWN, 0, 0, now}); k_dispatch(&a, (KAction){K_ACT_ACCEPT, 0, 0, now}); k_dispatch(&a, (KAction){K_ACT_RIGHT, 0, 0, now}); }
                else { k_dispatch(&a, (KAction){K_ACT_FOCUS_NEXT, 0, 0, now}); k_dispatch(&a, (KAction){K_ACT_FOCUS_NEXT, 0, 0, now}); k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 1, 4, now}); }   /* (Random, K2 its range) */
                snprintf(name, sizeof name, "tools_values");
            }
            else if (pg == K_PAGE_COUNT + 50 || pg == K_PAGE_COUNT + 51) {   /* MIDI learn (a device with the Connect tab): its Learn row; then
                                                 * knob 1 pointed at and CC 74 moved: the balloon says what was bound */
                if (!K_WITH_CONNECT || !(a.lay & K_LAY_CONNECT)) continue;
#if K_WITH_CONNECT
                a.playing = 0;
                if (pg == K_PAGE_COUNT + 50) { k_open_page(&a, K_PAGE_HOME); a.settings_open = 1; a.settings_sel = K_SET_MIDI_LEARN; snprintf(name, sizeof name, "settings_connect"); }
                else {
                    k_open_page(&a, K_PAGE_SOUND); a.clock_ms = now - 900;
                    k_learn_start(&a);
                    k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 0, 1, now - 800});
                    k_learn_midi(&a, 0xB0, 1, 74, 10, now - 500);
                    snprintf(name, sizeof name, "midi_learn");
                }
#endif
            }
            else if (pg == K_PAGE_COUNT + 52) {   /* the effects' switches standing up: TREMOLO's WAVE on (Sqr), GAIN's SAT off */
                int it, sl, pa;
                k_open_page(&a, K_PAGE_FX);
                k_fx_type_set(&a, 0, 11); k_fx_type_set(&a, 1, 5);
                for (it = 0; it < k_page_count(&a, K_PAGE_FX); it++) { sl = -1; pa = -3; k_fx_item(&a, it, &sl, &pa); if (sl == 0 && pa == 2) k_param_set(&a, K_PAGE_FX, it, 100); }
                snprintf(name, sizeof name, "fx_switches");
            }
            else if (pg == K_PAGE_COUNT + 53 || pg == K_PAGE_COUNT + 54) {   /* a pattern asked for while playing: it waits for the bar (A > B in the balloon) */
                const int dr = pg == K_PAGE_COUNT + 54;
                a.track = dr; k_open_page(&a, dr ? K_PAGE_DRUM : K_PAGE_STEP);
                a.step = 1;   /* (early in the bar: the ring nearly full, 4 beats left) */
                k_dispatch(&a, (KAction){K_ACT_TYPE_DELTA, 1, 0, now - 500});
                snprintf(name, sizeof name, "%s", dr ? "drum_pattern_wait" : "step_pattern_wait");
            }
            else if (pg == K_PAGE_COUNT + 55 || pg == K_PAGE_COUNT + 56) {   /* GLO held: the strip of scenes and
                                                * mutes up (scene 3 sounding, track 3 muted, track 2 soloed); then on STEP, scene 5 launched and waiting */
                const int wait = pg == K_PAGE_COUNT + 56;
                k_open_page(&a, wait ? K_PAGE_STEP : K_PAGE_MIXER);
                a.scene_now = 2; a.clock_ms = now;
                if (!wait) { a.mute = 4; a.solo = 2; }
                k_dispatch(&a, (KAction){K_ACT_PAGE_GROUP_DOWN, K_GROUP_GLO, 0, now - 600});
                if (wait) { a.step = 13; k_dispatch(&a, (KAction){K_ACT_KEY, 4, 1, now - 300}); }   /* (GLO + the fifth white key, in the bar's
                                                * last beat: the ring nearly empty, 1) */
                snprintf(name, sizeof name, "%s", wait ? "scene_wait" : "glo_strip");
            }
            else if (pg >= K_PAGE_COUNT + 57 && pg <= K_PAGE_COUNT + 59) {   /* the Formant: SOUND at rest, SOUND with a voice singing "I" (its mouth open, the formants where the vowel puts them), EDIT */
                static KAudio au;
                eng_defaults(&a, K_UID('K','F','M','T'));
                if (pg == K_PAGE_COUNT + 58) {
                    float buf[2 * 441]; int q;
                    a.params[0][K_PAGE_SOUND][4 + KFMT_VOWL] = 64;
                    k_audio_init(&au, 44100); k_audio_sync(&au, &a); k_audio_note(&au, 0, 57, 110, 1);
                    for (q = 0; q < 8; q++) k_audio_render(&au, buf, 441);
                }
                if (pg == K_PAGE_COUNT + 59) { a.params[0][K_PAGE_SOUND][4 + KFMT_VOWL] = 16; a.params[0][K_PAGE_SOUND][4 + KFMT_VOW2] = 110; a.params[0][K_PAGE_SOUND][4 + KFMT_MOVE] = 30; }   /* (a glide from near E to near U) */
                k_open_page(&a, pg == K_PAGE_COUNT + 59 ? K_PAGE_EDIT : K_PAGE_SOUND);
                snprintf(name, sizeof name, "%s", pg == K_PAGE_COUNT + 57 ? "formant_sel" : pg == K_PAGE_COUNT + 58 ? "formant_sing" : "formant_edit");
            }
            else if (pg == K_PAGE_COUNT + 60) {   /* tap tempo (SEQ held + PLAY): three taps half a second apart, 120; the dots the taps */
                k_open_page(&a, K_PAGE_STEP);
                k_dispatch(&a, (KAction){K_ACT_PAGE_GROUP_DOWN, K_GROUP_PATTERN, 0, now - 1200});
                for (i = 0; i < 3; i++) k_dispatch(&a, (KAction){K_ACT_PLAY, 0, 0, now - 1100 + 500u * (unsigned)i});
                a.tap_n = 3; a.bpm = 120;
                snprintf(name, sizeof name, "tap_tempo");
            }
            else if (pg == K_PAGE_COUNT + 61) {   /* ARP's Hold, on (SELECT to it, K4 turned) */
                k_open_page(&a, K_PAGE_ARP);
                a.params[0][K_PAGE_ARP][0] = 1;
                for (i = 0; i < 4; i++) k_dispatch(&a, (KAction){K_ACT_SELECT_DELTA, 1, 0, now - 900 + 10u * (unsigned)i});   /* (the cursor to Hold:
                                                * the window slides one, Hold under K4) */
                k_dispatch(&a, (KAction){K_ACT_KNOB_TURN, 3, 1, now - 300});
                snprintf(name, sizeof name, "arp_hold");
            }
            else if (pg == K_PAGE_COUNT + 62) {   /* DRUM, lanes 2 and 4 muted (SEQ held + their black keys): dimmed */
                a.track = 1; k_open_page(&a, K_PAGE_DRUM);
                k_dispatch(&a, (KAction){K_ACT_PAGE_GROUP_DOWN, K_GROUP_PATTERN, 0, now - 900});
                k_dispatch(&a, (KAction){K_ACT_KEY, K_STEPS + 1, 1, now - 800}); k_dispatch(&a, (KAction){K_ACT_KEY, K_STEPS + 1, 0, now - 790});
                k_dispatch(&a, (KAction){K_ACT_KEY, K_STEPS + 3, 1, now - 700}); k_dispatch(&a, (KAction){K_ACT_KEY, K_STEPS + 3, 0, now - 690});
                k_dispatch(&a, (KAction){K_ACT_PAGE_GROUP_UP, K_GROUP_PATTERN, 0, now - 600});
                snprintf(name, sizeof name, "drum_lane_mute");
            }
            else if (pg == K_PAGE_COUNT + 63) {   /* the tools on ROLL: Dynamite in hand, K1 turned to every pattern (tried: the roll empty) */
                k_open_page(&a, K_PAGE_ROLL); a.playing = 0;
                k_dispatch(&a, (KAction){K_ACT_TOOLS, 0, 0, now});
                for (i = 0; i < k_tools_count(&a) && k_tools_item(&a, a.tools_sel) != K_TOOL_CLEAR; i++)
                    k_dispatch(&a, (KAction){(a.lay & K_LAY_SHEET_CURSOR) ? K_ACT_DOWN : K_ACT_FOCUS_NEXT, 0, 0, now});
                if (a.lay & K_LAY_SHEET_CURSOR) { k_dispatch(&a, (KAction){K_ACT_ACCEPT, 0, 0, now}); k_dispatch(&a, (KAction){K_ACT_RIGHT, 0, 0, now}); }
                else k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 0, 2, now});
                snprintf(name, sizeof name, "roll_dynamite_all");
            }
            else if (pg == K_PAGE_COUNT + 64 || pg == K_PAGE_COUNT + 65) {   /* the Formant's LFO: Rate Wave Phase Fade, then its seven depths (the second row in hand; then the third, Tone Pitch Level) */
                static const int D[K_LFO_OWN_N] = {36, -20, 0, 18, 0, 10, -30};
                int q;
                eng_defaults(&a, K_UID('K','F','M','T'));
                for (q = 0; q < K_LFO_OWN_N; q++) a.params[0][K_PAGE_LFO][K_LFO_OWN_SLOT + q] = D[q];
                a.params[0][K_PAGE_LFO][0] = 70; a.params[0][K_PAGE_LFO][1] = 1;
                k_open_page(&a, K_PAGE_LFO); a.win = pg == K_PAGE_COUNT + 64 ? 4 : 8;
                snprintf(name, sizeof name, "%s", pg == K_PAGE_COUNT + 64 ? "formant_lfo" : "formant_lfo2");
            }
            else if (pg >= K_PAGE_COUNT + 66 && pg <= K_PAGE_COUNT + 68) {   /* K2, K3: the song changed (a dot
                                                * left of the tempo); SAVE's Save while playing (it waits: the ring round the dot, "stop -> Save");
                                                * stopped, written ("Saved", the dot gone) */
                const int w = pg - K_PAGE_COUNT - 66;
                k_open_page(&a, K_PAGE_HOME);
                a.song_sum = 1; a.song_changed = 1; a.song_look_ms = now;
                if (w) {
                    a.clock_ms = now - (w == 1 ? 500 : 900);
                    k_dispatch(&a, (KAction){K_ACT_SAVE, 0, 0, a.clock_ms});
                    a.save_sel[0] = 2; a.save_act = K_SAVE_SAVE;
                    k_dispatch(&a, (KAction){K_ACT_SAVE, 0, 0, a.clock_ms});
                }
                if (w == 2) { a.playing = 0; a.step = -1; a.beat = -1; a.clock_ms = now - 500; k_save_tick(&a, now - 500); }
                snprintf(name, sizeof name, "%s", w == 0 ? "song_changed" : w == 1 ? "save_wait" : "save_done");
            }
            else if (pg == K_PAGE_COUNT + 69) {   /* K4: REC armed, Count-in on, PLAY: a bar counted in, its second beat (the ring red, 3) */
                k_open_page(&a, K_PAGE_ROLL); a.playing = 0; a.step = -1; a.beat = -1;
                a.set_v[K_SET_COUNT] = 1; a.recording = 1;
                k_dispatch(&a, (KAction){K_ACT_PLAY, 0, 0, now - 900});
                k_tick(&a, now - 600); k_tick(&a, now);
                snprintf(name, sizeof name, "count_in");
            }
            else if (pg == K_PAGE_COUNT + 70 || pg == K_PAGE_COUNT + 71) {   /* K6: a knob turned (SYNTH's first card; the mixer's level): a faint mark
                                                * where it stood before the touch */
                const int mx = pg == K_PAGE_COUNT + 71;
                k_open_page(&a, mx ? K_PAGE_MIXER : K_PAGE_SOUND);
                if (!mx && p->knobs) a.win = 4;   /* (SYNTH: the knobs on the row after the engine's; the Zero: no knobs, its first row in hand) */
                k_set_shown(&a, p->shown);
                a.clock_ms = now - 300;
                {   const int it = mx ? 0 : 5;   /* (SYNTH: Level 1 down; the mixer: the level) */
                    for (i = 0; i < 6; i++) {
                        if (p->knobs) { a.clock_ms = now - 1150 + 200u * (unsigned)i; k_knob_turn(&a, it - a.win, -1); }   /* (a slow hand: the knobs' speed not in it) */
                        else { k_param_set(&a, a.page, it, k_param_get(&a, a.page, it) - (mx ? 9 : 5)); a.touched |= (uint64_t)1 << it; a.touch_ms[it] = a.clock_ms; }   /* (no knobs: a drag) */
                    } }
                snprintf(name, sizeof name, "%s", mx ? "ghost_mixer" : "ghost_card");
            }
            else if (pg >= K_PAGE_COUNT + 72 && pg <= K_PAGE_COUNT + 74) {   /* K8: few notes left (5) on ROLL and STEP; then none, and one more refused:
                                                * the balloon (a note, 0) shakes */
                const int w = pg - K_PAGE_COUNT - 72;
                int q = 0;
                k_open_page(&a, w == 1 ? K_PAGE_STEP : K_PAGE_ROLL);
                for (i = 0; k_roll_left(&a, 0) > (w == 2 ? 0 : 5) && q < 200; q++) k_roll_add(&a, 0, 1 + q / 32 % 3, q % 16, 40 + q / 16, 1, 80);   /* (the other patterns filled) */
                if (w == 2) { a.clock_ms = now - 150; k_roll_add(&a, 0, a.pattern[0], 3, 77, 1, 90); }
                snprintf(name, sizeof name, "%s", w == 0 ? "roll_few" : w == 1 ? "step_few" : "roll_full");
            }
            else if (pg == K_PAGE_COUNT + 75) { k_open_page(&a, K_PAGE_HOME); a.song_sum = 1; a.song_changed = 1; a.battery = 1; a.charging = 0; snprintf(name, sizeof name, "battery_low_changed"); }   /* K9: the battery
                                                * low, the song changed: the dot red as the battery */
            else if (pg == K_PAGE_COUNT + 76 || pg == K_PAGE_COUNT + 77) {   /* SEQ held with SELECT turned (the page picker, STEP in hand), FX held on HOME (Live FX's surface) */
                const int fx = pg == K_PAGE_COUNT + 77;
                k_open_page(&a, fx ? K_PAGE_HOME : K_PAGE_ROLL);
                k_dispatch(&a, (KAction){K_ACT_PAGE_GROUP_DOWN, fx ? K_GROUP_FX : K_GROUP_PATTERN, 0, now - 600});
                if (!fx) k_dispatch(&a, (KAction){K_ACT_SELECT_DELTA, 1, 0, now - 590});
                if (fx) {   /* Live FX: Wide locked (pressed twice), Low held hard; the sound's slices as a bar would give them */
                    int q;
                    k_dispatch(&a, (KAction){K_ACT_KEY, LFX_WIDE, 1, now - 500}); k_dispatch(&a, (KAction){K_ACT_KEY, LFX_WIDE, 0, now - 480});
                    k_dispatch(&a, (KAction){K_ACT_KEY, LFX_WIDE, 1, now - 400}); k_dispatch(&a, (KAction){K_ACT_KEY, LFX_WIDE, 0, now - 380});
                    k_dispatch(&a, (KAction){K_ACT_KEY, LFX_LOW, 1 | (110 << 8), now - 300});
                    for (q = 0; q < LFX_BARS; q++) {
                        const int e = q % 8;
                        a.live.scope.wave[q][0] = (uint8_t)(34 - e % 4 * 4); a.live.scope.wave[q][1] = (uint8_t)(e == 0 ? 78 : e == 1 ? 50 : e == 4 ? 24 : 9);
                        a.live.scope.wave[q][2] = (uint8_t)(e >= 4 && e < 7 ? 28 - (e - 4) * 7 : 5); a.live.scope.wave[q][3] = (uint8_t)(16 + (q * 7) % 9);
                    }
                }
                snprintf(name, sizeof name, "%s", fx ? "fx_held_strip" : "page_picker");
            }
            else if (pg >= K_PAGE_COUNT + 78 && pg <= K_PAGE_COUNT + 79) {   /* the step data on STEP: locks on
                                                * steps 1 3 5 (a dot), step 3 late (its line right), step 7 early, step 9 three hits, step 13 1:2 and
                                                * step 11 First (a line over them); then step 5 held, its second card locked (white), the others its track's */
                const int at0 = (a.pattern[0] & 3) << 4;
                k_open_page(&a, K_PAGE_SOUND); a.win = 4; k_open_page(&a, K_PAGE_STEP); a.playing = 0;   /* (the held cards: SOUND's second row) */
                k_lock_set(&a, 0, at0 | 0, 0, 5, 90); k_lock_set(&a, 0, at0 | 4, 0, 4, 30); k_lock_set(&a, 0, at0 | 8, 0, 6, 70);
                k_step_fx_set(&a, 0, at0 | 4, 0, K_FX_MAKE(4, 1)); k_step_fx_set(&a, 0, at0 | 6, 0, K_FX_MAKE(-3, 1)); k_step_fx_set(&a, 0, at0 | 8, 0, K_FX_MAKE(0, 3));
                k_chance_set(&a, 0, a.pattern[0], 12, K_COND_1_2); k_chance_set(&a, 0, a.pattern[0], 10, K_COND_FIRST);
                if (pg == K_PAGE_COUNT + 79) {
                    if (a.lay & K_LAY_SHEET_CURSOR) {   /* a cursor's: OK held on the step, the second line in hand */
                        for (i = 0; i < a.focus_count; i++) if (a.focus[i].kind == K_NODE_STEP && a.focus[i].index == 4) a.focused = i;
                        k_dispatch(&a, (KAction){K_ACT_GRAB, 1, 0, now}); k_dispatch(&a, (KAction){K_ACT_DOWN, 0, 0, now}); k_dispatch(&a, (KAction){K_ACT_VALUE_DELTA, 9, 0, now});
                    } else { k_dispatch(&a, (KAction){K_ACT_KEY, 4, 1, now - 400}); k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 1, 9, now - 200}); }
                }
                snprintf(name, sizeof name, "%s", pg == K_PAGE_COUNT + 78 ? "step_locks" : "step_held");
            }
            else if (pg >= K_PAGE_COUNT + 80 && pg <= K_PAGE_COUNT + 82) {   /* DRUM: the strengths (BD soft, normal, hard; the hats' offbeats soft),
                                                * a snare late, a hat in four hits, a lock on the clap (its dot), a 1:4 over step 15; then the snare's
                                                * step held (Hit: its strength, then the lane's values); then the locks nearly all taken (the count) */
                const int at0 = (a.pattern[1] & 3) << 4;
                a.track = 1; k_open_page(&a, K_PAGE_DRUM); a.playing = 0; a.cur_lane[1] = 1;
                k_lane_strength_set(&a, 1, a.pattern[1], 0, 4, 0); k_lane_strength_set(&a, 1, a.pattern[1], 0, 8, 2);
                for (i = 2; i < K_STEPS; i += 4) if ((a.lane_on[1][2] >> i) & 1) k_lane_strength_set(&a, 1, a.pattern[1], 2, i, 0);
                for (i = 0; i < K_STEPS; i++) if ((a.lane_on[1][3] >> i) & 1) { k_lane_strength_set(&a, 1, a.pattern[1], 3, i, 2); break; }
                for (i = 0; i < K_STEPS; i++) if ((a.lane_on[1][1] >> i) & 1) { k_step_fx_set(&a, 1, at0 | i, 1, K_FX_MAKE(3, 1)); a.cur[1] = (KVal)i; break; }
                for (i = K_STEPS - 1; i >= 0; i--) if ((a.lane_on[1][2] >> i) & 1) { k_step_fx_set(&a, 1, at0 | i, 2, K_FX_MAKE(0, 4)); break; }
                for (i = 0; i < K_STEPS; i++) if ((a.lane_on[1][4] >> i) & 1) { k_lock_set(&a, 1, at0 | i, 4, 3, 100); break; }
                k_chance_set(&a, 1, a.pattern[1], 15, K_COND_1_4);
                if (pg == K_PAGE_COUNT + 81) {
                    const int st = a.cur[1];
                    if (a.lay & K_LAY_SHEET_CURSOR) {
                        for (i = 0; i < a.focus_count; i++) if (a.focus[i].kind == K_NODE_STEP && a.focus[i].index == 1 * K_STEPS + st) a.focused = i;
                        k_dispatch(&a, (KAction){K_ACT_GRAB, 1, 0, now}); k_dispatch(&a, (KAction){K_ACT_VALUE_DELTA, 1, 0, now});
                    } else { k_dispatch(&a, (KAction){K_ACT_KEY, st, 1, now - 400}); k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 0, 2, now - 300}); k_dispatch(&a, (KAction){K_ACT_PARAM_DELTA, 3, -20, now - 200}); }
                }
                if (pg == K_PAGE_COUNT + 82) {   /* (the rest of the pool taken on steps that sound: five left) */
                    int l, q = 0;
                    for (l = 0; l < K_LANES && a.n_locks < K_LOCKS - 5; l++) for (i = 0; i < K_STEPS && a.n_locks < K_LOCKS - 5; i++)
                        if ((a.lane_on[1][l] >> i) & 1) for (q = 0; q < 6 && a.n_locks < K_LOCKS - 5; q++) k_lock_set(&a, 1, at0 | i, l, 1 + q, 60);
                }
                snprintf(name, sizeof name, "%s", pg == K_PAGE_COUNT + 80 ? "drum_strength" : pg == K_PAGE_COUNT + 81 ? "drum_held" : "drum_pool_low");
            }
            else if (pg == K_PAGE_COUNT + 83) {   /* ROLL's K1 is Time: the note on step 5 turned 3 twelfths late (the card "5+3"; the Zero: the header) */
                const int sl = k_roll_at(&a, 0, a.pattern[0], 4, 48 + (4 * 5) % 17);
                a.playing = 0; k_open_page(&a, K_PAGE_ROLL);
                k_roll_select(&a, 0, sl);
                a.clock_ms = now - 900;
                for (i = 0; i < 3; i++) { a.clock_ms = now - 600 + 100u * (unsigned)i; k_roll_time(&a, 0, 1); }
                a.touched |= 1u; a.touch_ms[0] = now - 200;
                snprintf(name, sizeof name, "roll_time");
            }
            else if (pg == K_PAGE_COUNT + 84 || pg == K_PAGE_COUNT + 85) {   /* the dialogs (SAVE OK, HOME cancel): Load asked
                                                * (the song changed since it was saved), Erase asked (OK red) */
                const int er = pg == K_PAGE_COUNT + 85;
                k_open_page(&a, K_PAGE_STEP); a.playing = 0; a.song_from = 2; snprintf(a.song_name, sizeof a.song_name, "SUB DEMO");
                k_dispatch(&a, (KAction){K_ACT_SAVE, 0, 0, now}); a.save_sel[0] = er ? 3 : 0; a.save_act = er ? K_SAVE_SURE : K_SAVE_LOAD_SURE;
                snprintf(name, sizeof name, "%s", er ? "save_erase_ask" : "save_load_ask");
            }
            else if (pg == K_PAGE_COUNT + 86) {   /* HOME held alone 0.5 s: its strip (the combos as keycaps), the ring to the settings */
                k_open_page(&a, K_PAGE_SOUND);
                k_dispatch(&a, (KAction){K_ACT_HOME_DOWN, 0, 0, now - 500});
                snprintf(name, sizeof name, "home_strip");
            }
            else if (pg == K_PAGE_COUNT + 2) { k_open_page(&a, K_PAGE_SOUND); k_balloon_show(&a.balloon, K_BALLOON_HINT, now - 500); snprintf(name, sizeof name, "synth_hint"); }
            else if (pg >= K_PAGE_COUNT + 87 && pg <= K_PAGE_COUNT + 89) {   /* linked to the web app (the FM-1's `link on`):
                                                * the Link mark left of the tempo (the song changed: beside its dot); the balloons Linked, Unlinked */
                if (strcmp(PROF[pi], "fm1")) continue;   /* (only the FM-1 links: the others never set it) */
                k_open_page(&a, pg == K_PAGE_COUNT + 87 ? K_PAGE_STEP : K_PAGE_HOME);
                if (pg == K_PAGE_COUNT + 87) { a.song_sum = 1; a.song_changed = 1; a.link_mark = 1; }
                else { k_link_mark(&a, 1, now - 3000); if (pg == K_PAGE_COUNT + 89) k_link_mark(&a, 0, now - 500); else k_balloon_show(&a.balloon, K_BALLOON_LINKED, now - 500); }
                snprintf(name, sizeof name, "%s", pg == K_PAGE_COUNT + 87 ? "link_header" : pg == K_PAGE_COUNT + 88 ? "link_balloon" : "unlink_balloon");
            }
            else { k_open_page(&a, (KPage)pg); lower(name, k_page_name((KPage)pg)); }
            if (pg == K_PAGE_MIXER || pg == K_PAGE_FX) { a.touched = 1u << 1; a.touch_ms[1] = now - 100; }   /* a card in use */
            /* The scripted a.win assignments (ORGAN and DRUM LFO rows) must
             * also rebuild focus nodes. Otherwise the image emphasizes row 2
             * or 3 while the interactive cursor still points at row 1. */
            k_set_shown(&a, p->shown);
            /* Screenshot fixtures must be legal UI states, never an invalid
             * menu index silently producing a blank highlight. */
            if (a.menu_open && (a.menu_selected < 0 || a.menu_selected >= k_menu_count(&a))) {
                fprintf(stderr, "invalid menu selection in %s: %d\n", name, a.menu_selected);
                return 1;
            }
            if (pg == K_PAGE_ENV2 && (a.lay & K_LAY_ENV_PAIR) && a.win != 8) {
                fprintf(stderr, "ENV2 screenshot failed to focus the right-hand half\n");
                return 1;
            }
            if ((!strcmp(name, "synth_hint") || !strcmp(name, "drum_hint")) && !(p->input & (K_IN_KNOBS | K_IN_KEYS))) continue;   /* (the hint names SELECT: a device that has one) */
            if (pg == K_PAGE_HOME) {   /* (HOME's tiles are oscilloscopes: sound for them to show) */
                static KAudio hau;
                float buf[2 * 441]; int q;
                k_audio_init(&hau, 44100); k_audio_sync(&hau, &a);
                for (q = 0; q < K_TRACKS; q++) k_audio_note(&hau, q, q == 1 ? 36 : 45 + 7 * q, 110, 1);
                for (q = 0; q < 6; q++) k_audio_render(&hau, buf, 441);
            }
            if (!ui_draw_init(p, K_THEME_DARK)) return 1;
            ui_draw(&a, &c, now - 400); ui_draw(&a, &c, now - 200);
#ifdef G_RECORD
            {   /* only the screens asked for (KREISEL_SKETCH="organ_sel organ_edit ..."; all when unset) */
                const char *want = getenv("KREISEL_SKETCH");
                char key[64], all[512];
                snprintf(key, sizeof key, " %s ", name);
                snprintf(all, sizeof all, " %s ", want ? want : "");
                if (!want || strstr(all, key)) {
                    snprintf(path, sizeof path, "%s/%s_%s.jsonl", dir, PROF[pi], name);
                    g_rec_out = fopen(path, "w");
                }
            }
#endif
            ui_draw(&a, &c, now);
#ifdef G_RECORD
            if (g_rec_out) { fclose(g_rec_out); g_rec_out = 0; }
            ui_draw_shutdown(); n++;
            continue;
#endif
            snprintf(path, sizeof path, "%s/%s_%s.png", dir, PROF[pi], name);
            if (!write_png(path, ui_draw_canvas())) { fprintf(stderr, "cannot write %s (make the directory first)\n", path); ui_draw_shutdown(); return 1; }
            ui_draw_shutdown(); n++;
            if (!strcmp(name, "save_done")) { memset(slen, 0, sizeof slen); fill_store(); }   /* (its song written: the store as the other shots know it) */
        }
    }
    printf("%d screenshots in %s\n", n, dir);
    if (getenv("KREISEL_MOCKUPS")) return mockups(getenv("KREISEL_MOCKUPS"));
    if (getenv("KREISEL_ORGAN_SHOTS")) return organ_shots(getenv("KREISEL_ORGAN_SHOTS"));
    return 0;
}
