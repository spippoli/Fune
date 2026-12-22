/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#include "kreisel_song.h"
#include "kreisel_plugin.h"
#include "kreisel_engine.h"
#include "kreisel_engine_api.h"   /* k_param_id: a parameter by its label's id */
#include "kreisel_level.h"
#include <string.h>
#if K_WITH_SAMPLES
#include "sample/k_smp.h"   /* SMPL: a Sampler track's file (Linux and macOS) */
#include "kreisel_audio.h"   /* K_SAMPLER_UID */
#endif

#define MAGIC0 'K'
#define MAGIC1 'R'
#define MAGIC2 'S'
#define MAGIC3 'G'
#define HDR 8u
#define CRCLEN 2u
#define NPAT 4
#define CH_HDR 6u            /* tag + u16 length */

#define TAG(a, b, c, d) K_UID(a, b, c, d)

/* The host pages whose parameters are saved, with ids of their own so the enum may be reordered. SOUND's engine parameters are saved
 * with the engine (by label id); the pages without parameter storage (HOME, STEP, DRUM, ROLL, SONG, CLOCK) are not here. */
static const struct { uint8_t id; KPage page; } PAGES[] = {
    {1, K_PAGE_MIXER}, {2, K_PAGE_FX}, {3, K_PAGE_ENV1}, {4, K_PAGE_ENV2}, {5, K_PAGE_ENV_DEST},
    {6, K_PAGE_BUS1}, {7, K_PAGE_BUS2}, {8, K_PAGE_LFO}, {9, K_PAGE_ARP}, {10, K_PAGE_SCL},
};
#define NPAGES ((int)(sizeof PAGES / sizeof PAGES[0]))

/* ---------------------------------------------------------------- parameters --- */
static int pdesc_page(KPage p) { return p == K_PAGE_LFO || p == K_PAGE_ARP || p == K_PAGE_SCL || p == K_PAGE_LFO2 || p == K_PAGE_MOD || p == K_PAGE_VOICE || p == K_PAGE_CHORD; }
static int pdesc_n(KPage p) { return p == K_PAGE_LFO ? 16 : p == K_PAGE_ARP ? 5 : p == K_PAGE_LFO2 ? 8 : p == K_PAGE_MOD ? 12 : p == K_PAGE_VOICE || p == K_PAGE_CHORD ? 2 : 4; }
static int pdef(KPage p, int j)
{
    if (pdesc_page(p) && j < pdesc_n(p)) return k_page_desc(p)[j].def;
    if ((p == K_PAGE_MIXER && j == 0) || ((p == K_PAGE_BUS1 || p == K_PAGE_BUS2) && j == 3)) return K_LEVEL_0DB;   /* a level, a return: 0 dB */
    if (p == K_PAGE_MIXER && (j == 2 || j == 3)) return 0;   /* the sends: none */
    return p == K_PAGE_FX && (j == 0 || j == 4) ? 0 : 50;   /* as k_init sets them */
}
static int pclamp(KPage p, int j, int v)
{
    if (pdesc_page(p) && j < pdesc_n(p)) return k_param_clamp(&k_page_desc(p)[j], v);
    if (p == K_PAGE_FX && (j == 0 || j == 4)) return v < 0 ? 0 : v > K_FX_TYPES - 1 ? K_FX_TYPES - 1 : v;
    return v < 0 ? 0 : v > 100 ? 100 : v;
}
static int pcount(KPage p) { int n = p == K_PAGE_ENV1 ? 4 : p == K_PAGE_ENV2 ? 8 :   /* (ENV 2's 4 .. 7: PHASE's DCO envelope) */ p == K_PAGE_LFO ? 16 : k_param_count(p);   /* (LFO: and a drum track's LANE, an engine's own targets) */ return n > K_MAX_PARAMS ? K_MAX_PARAMS : n; }   /* (ENV 1, 2: their own four; the destinations are ENV DEST's) */

/* A parameter's id: FNV-1a of its label, folded to 16 bits (never 0). Not its position: the table may grow or be reordered. */
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ---------------------------------------------------------------- writer --- */
typedef struct { uint8_t *b; size_t cap, n; int ok; } W;
static void w8(W *w, unsigned v) { if (w->n < w->cap) w->b[w->n] = (uint8_t)v; else w->ok = 0; w->n++; }
static void w16(W *w, unsigned v) { w8(w, v & 255u); w8(w, (v >> 8) & 255u); }
static void w32(W *w, uint32_t v) { w16(w, v & 0xFFFFu); w16(w, v >> 16); }
static void wtag(W *w, uint32_t t) { w8(w, t >> 24); w8(w, t >> 16); w8(w, t >> 8); w8(w, t); }
static void wbias(W *w, int v) { w8(w, (unsigned)(clampi(v, -128, 127) + 128)); }

static uint16_t crc16(const uint8_t *p, size_t n)   /* CCITT, 0xFFFF start */
{
    uint16_t c = 0xFFFF;
    size_t i;
    int k;
    for (i = 0; i < n; i++) {
        c ^= (uint16_t)((unsigned)p[i] << 8);
        for (k = 0; k < 8; k++) c = (uint16_t)((c & 0x8000u) ? (c << 1) ^ 0x1021u : c << 1);
    }
    return c;
}

/* a name as kept: up to K_NAME_LEN of A-Z 0-9 space - . (others become a space), trailing spaces cut */
static int name_len(const char *s)
{
    int n = 0;
    while (s && n < K_NAME_LEN && s[n]) n++;
    while (n > 0 && s[n - 1] == ' ') n--;
    return n;
}
static int name_ch(int c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ? c : c >= 'a' && c <= 'z' ? c - 32 : ' '; }
static void wname(W *w, const char *s)
{
    const int n = name_len(s);
    int i;
    if (!n) return;
    wtag(w, TAG('N', 'A', 'M', 'E')); w16(w, (unsigned)n);
    for (i = 0; i < n; i++) w8(w, (unsigned)name_ch((unsigned char)s[i]));
}
static size_t finish(W *w, uint8_t *buf, size_t cap, size_t len_at)
{
    size_t plen;
    uint16_t c;
    if (!w->ok || w->n + CRCLEN > cap) return 0;
    plen = w->n - HDR;
    if (plen > 0xFFFFu) return 0;
    buf[len_at] = (uint8_t)plen; buf[len_at + 1] = (uint8_t)(plen >> 8);
    c = crc16(buf, w->n);
    buf[w->n] = (uint8_t)c; buf[w->n + 1] = (uint8_t)(c >> 8);
    return w->n + CRCLEN;
}
/* an outside drum's lanes TRAK carries for track t (its first values' count; 0: none): the drum in use, or a missing one's as read */
static int trak_lanes(const KApp *a, int t)
{
    if (k_track_missing(a, t)) {
        const int n = a->missing[t].n;
        return a->plug_lane_uid[t] && a->plug_lane_uid[t] == a->missing[t].uid ? (n < K_LANE_VALS ? n : K_LANE_VALS) : 0;
    }
    return k_plugin_lane_params(a->sound[t]);
}
/* the lanes after TRAK's values: m, then each lane's m values (+128), of TRAK's first m parameters */
static void wlanes(W *w, const KApp *a, int t, int m)
{
    int l, k;
    if (!m) return;
    w8(w, (unsigned)m);
    for (l = 0; l < K_LANES; l++) for (k = 0; k < m; k++) wbias(w, k_track_missing(a, t) ? a->plug_lane[t][l][k] : k_lane_val(a, t, l, k));
}
/* TRAK for track t, written as track `as` (a preset: 0) */
static void wtrak(W *w, const KApp *a, int t, int as)
{
    const KEngine *e = k_engine_at(a->sound[t]);   /* a bad index writes the engine the app would play */
    const int lm = trak_lanes(a, t);
    const unsigned lb = lm ? 1u + (unsigned)(K_LANES * lm) : 0u;
    int i;
    if (k_track_missing(a, t)) {   /* a plugin that is not here: its id, version and values written back as they were read */
        int m = a->missing[t].n > K_ENGINE_PARAMS ? K_ENGINE_PARAMS : a->missing[t].n;
        wtag(w, TAG('T', 'R', 'A', 'K')); w16(w, 1 + 4 + 1 + 1 + 1 + 1 + (unsigned)m * 3u + lb);
        w8(w, (unsigned)as); w32(w, a->missing[t].uid); w8(w, a->missing[t].version);
        w8(w, (unsigned)clampi(a->tcolor[t], 0, 255)); w8(w, (unsigned)clampi(a->pattern[t], 0, 255)); w8(w, (unsigned)m);
        for (i = 0; i < m; i++) { w8(w, a->missing[t].raw[i][0]); w8(w, a->missing[t].raw[i][1]); w8(w, a->missing[t].raw[i][2]); }
        wlanes(w, a, t, lm);
        return;
    }
    wtag(w, TAG('T', 'R', 'A', 'K')); w16(w, 1 + 4 + 1 + 1 + 1 + 1 + (unsigned)e->nparams * 3u + lb);
    w8(w, (unsigned)as); w32(w, e->uid); w8(w, (unsigned)k_plugin_at(a->sound[t])->version);
    w8(w, (unsigned)clampi(a->tcolor[t], 0, 255)); w8(w, (unsigned)clampi(a->pattern[t], 0, 255)); w8(w, e->nparams);
    for (i = 0; i < e->nparams; i++) {
        int v = a->params[t][K_PAGE_SOUND][4 + i];
        if (e->uid == K_UID('K', 'F', 'M', '6') && i >= 4) {
            const int op = clampi(a->params[t][K_PAGE_SOUND][4 + 3], 1, 6) - 1;
            v = a->fm6[t][op][i - 4];
        }
        w16(w, k_param_id(e->edit[i].label)); wbias(w, v);
    }
    wlanes(w, a, t, lm);
}
/* PRMS for track t (as `as`): what differs from the default, on the pages `mask` has (bit = PAGES[] index) */
static void wprms(W *w, const KApp *a, int t, int as, unsigned mask)
{
    int n = 0, i, j;
    for (i = 0; i < NPAGES; i++) if (mask >> i & 1u) for (j = 0; j < pcount(PAGES[i].page); j++)
        if (a->params[t][PAGES[i].page][j] != pdef(PAGES[i].page, j)) n++;
    wtag(w, TAG('P', 'R', 'M', 'S')); w16(w, 1 + (unsigned)n * 3u);
    w8(w, (unsigned)as);
    for (i = 0; i < NPAGES; i++) if (mask >> i & 1u) for (j = 0; j < pcount(PAGES[i].page); j++) {
        int v = a->params[t][PAGES[i].page][j];
        if (v != pdef(PAGES[i].page, j)) { w8(w, PAGES[i].id); w8(w, (unsigned)j); wbias(w, v); }
    }
}
#define ALL_PAGES ((1u << NPAGES) - 1u)
/* SMPL (2026-11-14, Linux and macOS) for track t, written as track `as` (a preset: 0): the track's sample, its path (in the samples
 * folder: relative), never the frames; nothing when it has none */
#if K_WITH_SAMPLES
static void wsmpl(W *w, int t, int as)
{
    const char *sp = k_smp_path(t);
    const size_t n = strlen(sp);
    size_t i;
    if (!n) return;
    wtag(w, TAG('S', 'M', 'P', 'L')); w16(w, (unsigned)(1 + n));
    w8(w, (unsigned)as);
    for (i = 0; i < n; i++) w8(w, (uint8_t)sp[i]);
}
/* an SMPL chunk's path given to track t: printable ASCII only, never "..": 1 taken, 0 refused */
static int load_smpl(int t, const uint8_t *d, size_t len)
{
    char sp[K_SMP_NAME];
    size_t q, ok = 1;
    if (len < 2 || len > K_SMP_NAME || t < 0 || t >= K_TRACKS) return 0;
    for (q = 0; q + 1 < len; q++) { sp[q] = (char)d[1 + q]; ok &= d[1 + q] >= 32 && d[1 + q] < 127; }
    sp[len - 1] = 0;
    if (!ok || strstr(sp, "..")) return 0;
    k_smp_assign(t, sp);
    return 1;
}
#endif
/* a sound's pages: the inserts, the envelopes and where they go, the LFO (not the mixer, the buses, ARP, SCL) */
static unsigned sound_mask(void)
{
    unsigned m = 0;
    int i;
    for (i = 0; i < NPAGES; i++)
        if (PAGES[i].page == K_PAGE_FX || PAGES[i].page == K_PAGE_ENV1 || PAGES[i].page == K_PAGE_ENV2 || PAGES[i].page == K_PAGE_ENV_DEST || PAGES[i].page == K_PAGE_LFO || PAGES[i].page == K_PAGE_LFO2 || PAGES[i].page == K_PAGE_MOD || PAGES[i].page == K_PAGE_VOICE) m |= 1u << i;
    return m;
}

/* a track's chunks (format 2, 2026-11-21): a synth track writes its notes (ROL2), a drum track its lanes (DRM2), not both: the one its
 * engine does not play is not kept (A1: what makes room for the locks) */
#define TRAK_MAX (CH_HDR + 1 + 4 + 1 + 1 + 1 + 1 + K_ENGINE_PARAMS * 3)
#define LANES_MAX (1 + K_LANES * K_LANE_VALS)                           /* an outside drum's lanes in TRAK, or DRUM's kit in DRM2 */
#define ROL2_MAX (CH_HDR + 2 + K_ROLL_NOTES * 5)                         /* every note with a timing */
#define DRM2_MAX (CH_HDR + 2 + NPAT * K_LANES * 2 + NPAT * K_LANES * 4)  /* the lanes, and every lane's strengths */
#define COND_LEN (1 + NPAT * 8)
#define LOCK_FILE_LEVEL 250u                                             /* LOCK's value codes past the engine's: the level, the pan */
#define LOCK_FILE_PAN 251u
static size_t song_track_max(void)
{
    size_t params = 0;
    int i;
    const size_t synth = TRAK_MAX + ROL2_MAX, drum = TRAK_MAX + LANES_MAX + DRM2_MAX;
    for (i = 0; i < NPAGES; i++) params += (size_t)pcount(PAGES[i].page) * 3u;
    return (synth > drum ? synth : drum) + (CH_HDR + 1 + params) /* PRMS */ + (CH_HDR + COND_LEN)
#if K_WITH_SAMPLES
              + (CH_HDR + 1 + K_SMP_NAME)                               /* SMPL */
#endif
              ;
}
size_t k_song_max_size(void)
{
    return HDR + (CH_HDR + 6) + (CH_HDR + K_SCENES * (2 + (K_TRACKS + 1) / 2)) + (CH_HDR + 1 + K_CHAIN * 2 + 1) + (CH_HDR + K_NAME_LEN) +
           K_TRACKS * song_track_max() + K_TRACKS * (CH_HDR + 1 + 24) + (CH_HDR + K_LOCKS * 4) + (CH_HDR + K_HITX * 3) + (CH_HDR + 1 + K_MOTIONS * 4) + CRCLEN;   /* (GLOB, SCN2, CHAN, NAME, the tracks, FM6P, LOCK, HITX, MOTN) */
}
/* the track's lanes are its data (DRM2), not its notes: a drum engine, or a missing plugin that was saved with a drum's lanes */
static int song_drum(const KApp *a, int t) { return k_track_missing(a, t) ? trak_lanes(a, t) > 0 : k_is_drum(a, t); }
/* a lock or a hit's extra is written while its step still sounds (a missing plugin's: as read) */
static int keep_step(const KApp *a, int t, int at, int lane) { return t < K_TRACKS && (k_track_missing(a, t) || k_step_sounds(a, t, at, lane)); }
static int scene_kept(const KApp *a, int s);
static unsigned scene_cell(const KApp *a, int s, int t);

/* a track's sequence data, written for the song and for the link (k_track_seq_save): the notes or the lanes (kit_ok: DRUM's kit with them),
 * the steps' conditions, the locks and the drum hits' timing (only_t: that track's; -1 the song's) */
static void wseq_notes(W *w, const KApp *a, int t, int kit_ok)
{
    int l, i, j;
        if (!song_drum(a, t)) {   /* ROL2: the track's notes, those there only (pattern << 4 | step, length, note, velocity; a note's bit 7: its
                                   * timing follows, a byte, KNote.fx) */
            int c = 0, x = 0;
            for (i = 0; i < K_ROLL_NOTES; i++) { c += a->roll[t][i].len != 0; x += a->roll[t][i].len && a->roll[t][i].fx; }
            wtag(w, TAG('R', 'O', 'L', '2')); w16(w, (unsigned)(2 + c * 4 + x));
            w8(w, (unsigned)t); w8(w, (unsigned)c);
            for (i = 0; i < K_ROLL_NOTES; i++) {
                const KNote *n = &a->roll[t][i];
                if (!n->len) continue;
                w8(w, n->at); w8(w, n->len); w8(w, (n->note & 127u) | (n->fx ? 0x80u : 0u)); w8(w, n->vel & 127u);
                if (n->fx) w8(w, n->fx & 0x3Fu);
            }
        } else {   /* DRM2: flags (1 DRUM's kit follows the lanes, 2 the strengths follow), the four patterns' lanes, the kit, then each
                    * pattern's lanes' weak and strong steps (on steps only). A track whose TRAK has an outside drum's lanes: no kit */
            const int kit = kit_ok && !trak_lanes(a, t);
            int q, st = 0;
            for (q = 0; q < NPAT; q++) for (l = 0; l < K_LANES; l++) st |= (a->lane_lv[t][q][l][0] | a->lane_lv[t][q][l][1]) & k_lanes(a, t, q)[l];
            wtag(w, TAG('D', 'R', 'M', '2')); w16(w, (unsigned)(2 + NPAT * K_LANES * 2 + (kit ? K_LANES * K_LANE_VALS : 0) + (st ? NPAT * K_LANES * 4 : 0)));
            w8(w, (unsigned)t); w8(w, (kit ? 1u : 0u) | (st ? 2u : 0u));
            for (q = 0; q < NPAT; q++) for (l = 0; l < K_LANES; l++) w16(w, k_lanes(a, t, q)[l]);
            if (kit) for (l = 0; l < K_LANES; l++) for (j = 0; j < K_LANE_VALS; j++) w8(w, (unsigned)clampi(a->lane_p[t][l][j], 0, 127));
            if (st) for (q = 0; q < NPAT; q++) for (l = 0; l < K_LANES; l++) {
                const uint16_t on = k_lanes(a, t, q)[l];
                w16(w, a->lane_lv[t][q][l][0] & on); w16(w, a->lane_lv[t][q][l][1] & on);
            }
        }
}
static void wseq_cond(W *w, const KApp *a, int t)
{
    int j;
        if (a->chance[t][0] | a->chance[t][1] | a->chance[t][2] | a->chance[t][3]) {   /* COND (2026-11-21; PROB before: 2 bits): the steps'
                                                 * conditions, 4 bits a step, each pattern's; written only when a step has one */
            wtag(w, TAG('C', 'O', 'N', 'D')); w16(w, COND_LEN);
            w8(w, (unsigned)t);
            for (j = 0; j < NPAT; j++) { w32(w, (uint32_t)a->chance[t][j]); w32(w, (uint32_t)(a->chance[t][j] >> 32)); }
        }
}
static void wseq_pools(W *w, const KApp *a, int only_t)
{
    int i;
    {   /* LOCK: the song's locks (after the tracks: their TRAK names each value), 4 bytes each: the step (at), track << 4 | lane, the
         * value (its place in the track's TRAK; 250 the level, 251 the pan), the value + 128. HITX: a drum hit's timing, 3 bytes:
         * the step, track << 4 | lane, KNote.fx. Only those of steps that sound; none: not written */
        int nl = 0, nh = 0;
        for (i = 0; i < a->n_locks; i++) nl += (only_t < 0 || a->locks[i].track == only_t) && keep_step(a, a->locks[i].track, a->locks[i].at, a->locks[i].lane);
        for (i = 0; i < a->n_hitx; i++) nh += (only_t < 0 || a->hitx[i].track == only_t) && keep_step(a, a->hitx[i].track, a->hitx[i].at, a->hitx[i].lane);
#if K_TRACKS < K_PARK_TRACKS
        if (only_t < 0) { nl += a->park_nlocks; nh += a->park_nhitx; }   /* the kept tracks' locks and hit timings, as read */
#endif
        if (nl) {
            wtag(w, TAG('L', 'O', 'C', 'K')); w16(w, (unsigned)(nl * 4));
            for (i = 0; i < a->n_locks; i++) {
                const KLock *k = &a->locks[i];
                if ((only_t >= 0 && k->track != only_t) || !keep_step(a, k->track, k->at, k->lane)) continue;
                w8(w, k->at); w8(w, (unsigned)(k->track << 4 | (k->lane & 7u)));
                w8(w, k->k == K_LOCK_LEVEL ? LOCK_FILE_LEVEL : k->k == K_LOCK_PAN ? LOCK_FILE_PAN : k->k); wbias(w, k->v);
            }
#if K_TRACKS < K_PARK_TRACKS
            if (only_t < 0) for (i = 0; i < a->park_nlocks; i++) { w8(w, a->park_locks[i][0]); w8(w, a->park_locks[i][1]); w8(w, a->park_locks[i][2]); w8(w, a->park_locks[i][3]); }
#endif
        }
        if (nh) {
            wtag(w, TAG('H', 'I', 'T', 'X')); w16(w, (unsigned)(nh * 3));
            for (i = 0; i < a->n_hitx; i++) {
                const KHitX *h = &a->hitx[i];
                if ((only_t >= 0 && h->track != only_t) || !keep_step(a, h->track, h->at, h->lane)) continue;
                w8(w, h->at); w8(w, (unsigned)(h->track << 4 | (h->lane & 7u))); w8(w, h->fx & 0x3Fu);
            }
#if K_TRACKS < K_PARK_TRACKS
            if (only_t < 0) for (i = 0; i < a->park_nhitx; i++) { w8(w, a->park_hitx[i][0]); w8(w, a->park_hitx[i][1]); w8(w, a->park_hitx[i][2]); }
#endif
        }
    }
}
size_t k_song_save(const KApp *a, uint8_t *buf, size_t cap)
{
    W w;
    int t, i;
    size_t len_at;
    if (!a || !buf) return 0;
    w.b = buf; w.cap = cap; w.n = 0; w.ok = 1;
    w8(&w, MAGIC0); w8(&w, MAGIC1); w8(&w, MAGIC2); w8(&w, MAGIC3);
    w16(&w, K_SONG_FORMAT);
    len_at = w.n; w16(&w, 0);
    /* GLOB */
    wtag(&w, TAG('G', 'L', 'O', 'B')); w16(&w, 6);
    w8(&w, (unsigned)clampi(a->bpm, 0, 255)); w8(&w, (unsigned)clampi(a->swing, 0, 255)); w8(&w, (unsigned)clampi(a->clock_src, 0, 255));
    {
        unsigned mute = a->mute & ((1u << K_TRACKS) - 1u), solo = a->solo & ((1u << K_TRACKS) - 1u), ntrk = K_TRACKS;
#if K_TRACKS < K_PARK_TRACKS
        mute |= a->park_mute; solo |= a->park_solo;
        if (k_park_count(a)) {   /* the kept tracks are still the song's: a larger device reads them again */
            int pt;
            for (pt = K_PARK_TRACKS - 1; pt >= K_TRACKS; pt--) if (k_park_has(a, pt)) { ntrk = (unsigned)pt + 1u; break; }
        }
#endif
        w8(&w, mute); w8(&w, solo);
        w8(&w, ntrk);   /* the tracks the song holds (a file without this byte: four) */
    }
    {   /* SCN2 (2026-11-21): the scenes used, each its number, its tracks, a cell a nibble (0..3 a pattern, 4 a rest), two tracks a byte */
        int s, used = 0, ntrk = K_TRACKS;
#if K_TRACKS < K_PARK_TRACKS
        if (k_park_count(a)) {
            int pt;
            for (pt = K_PARK_TRACKS - 1; pt >= K_TRACKS; pt--) if (k_park_has(a, pt)) { ntrk = pt + 1; break; }
        }
#endif
        for (s = 0; s < K_SCENES; s++) used += scene_kept(a, s);
        if (used) {
            wtag(&w, TAG('S', 'C', 'N', '2')); w16(&w, (unsigned)(used * (2 + (ntrk + 1) / 2)));
            for (s = 0; s < K_SCENES; s++) {
                if (!scene_kept(a, s)) continue;
                w8(&w, (unsigned)s); w8(&w, (unsigned)ntrk);
                for (t = 0; t < ntrk; t += 2) {
                    const unsigned c0 = scene_cell(a, s, t), c1 = t + 1 < ntrk ? scene_cell(a, s, t + 1) : 4u;
                    w8(&w, c0 | c1 << 4);
                }
            }
        }
    }
    {   /* CHAN: the chain's entries (scene, bars) and its end (0 Stop, 1 Loop) */
        const int n = k_chain_len(a);
        if (n || a->chain_loop) {
            wtag(&w, TAG('C', 'H', 'A', 'N')); w16(&w, (unsigned)(1 + n * 2 + 1));
            w8(&w, (unsigned)n);
            for (i = 0; i < n; i++) { w8(&w, a->chain[i].scene); w8(&w, a->chain[i].bars); }
            w8(&w, a->chain_loop ? 1u : 0u);
        }
    }
    wname(&w, a->song_name);
    for (t = 0; t < K_TRACKS; t++) {
        wtrak(&w, a, t, t);
        if (k_engine_uid(a->sound[t]) == K_UID('K', 'F', 'M', '6')) {
            int o, j;
            wtag(&w, TAG('F', 'M', '6', 'P')); w16(&w, 1 + 24);
            w8(&w, (unsigned)t);
            for (o = 0; o < 6; o++) for (j = 0; j < 4; j++) wbias(&w, a->fm6[t][o][j]);
        }
        wseq_notes(&w, a, t, 1);
        wprms(&w, a, t, t, ALL_PAGES);   /* PRMS: only what differs from the default */
        wseq_cond(&w, a, t);
#if K_WITH_SAMPLES
        wsmpl(&w, t, t);
#endif
    }
#if K_TRACKS < K_PARK_TRACKS
    {   /* the tracks this device does not play, as they were read */
        size_t q = 0;
        while (q + CH_HDR <= a->park_n) {
            const size_t len = (size_t)a->park[q + 4] | (size_t)a->park[q + 5] << 8, n = CH_HDR + len;
            size_t b;
            if (q + n > a->park_n) break;
            for (b = 0; b < n; b++) w8(&w, a->park[q + b]);
            q += n;
        }
    }
#endif
    wseq_pools(&w, a, -1);
    {   /* MOTN: motion events, 4 bytes each (at, track << 4 | smooth << 3 | lane, value code, value + 128), and which tracks play
         * them. Written when there is an event or a track has play turned off. */
        int nm = a->n_motion, off = a->motion_on != (uint8_t)((1u << K_TRACKS) - 1u);
        if (nm > K_MOTIONS) nm = K_MOTIONS;
        if (nm || off) {
            wtag(&w, TAG('M', 'O', 'T', 'N')); w16(&w, (unsigned)(1 + nm * 4));
            w8(&w, a->motion_on & ((1u << K_TRACKS) - 1u));
            for (i = 0; i < nm; i++) {
                const KMotion *m = &a->motion[i];
                w8(&w, m->at); w8(&w, (unsigned)((m->track & 7u) << 4 | (m->lane & (K_MOTION_SMOOTH | 7u))));
                w8(&w, m->k == K_LOCK_LEVEL ? LOCK_FILE_LEVEL : m->k == K_LOCK_PAN ? LOCK_FILE_PAN : m->k);
                wbias(&w, m->v);
            }
        }
    }
    {   /* PLAY: LFO 2, the matrix, the voice and the chord keys, packed so a full song still fits the FM-1 slot. Written only when a track is off its defaults */
        int any = 0, t2, k;
        for (t2 = 0; t2 < K_TRACKS && !any; t2++) {
            for (k = 0; k < 8; k++) any |= a->params[t2][K_PAGE_LFO2][k] != k_page_desc(K_PAGE_LFO2)[k].def;
            for (k = 0; k < 12; k++) any |= a->params[t2][K_PAGE_MOD][k] != k_page_desc(K_PAGE_MOD)[k].def;
            any |= a->params[t2][K_PAGE_VOICE][0] || a->params[t2][K_PAGE_VOICE][1] || a->params[t2][K_PAGE_CHORD][0] || a->params[t2][K_PAGE_CHORD][1];
        }
        if (any) {
            wtag(&w, TAG('P', 'L', 'A', 'Y')); w16(&w, (unsigned)(1 + K_TRACKS * 24));
            w8(&w, K_TRACKS);
            for (t2 = 0; t2 < K_TRACKS; t2++) {
                for (k = 0; k < 8; k++) wbias(&w, k_param_clamp(&k_page_desc(K_PAGE_LFO2)[k], a->params[t2][K_PAGE_LFO2][k]));
                for (k = 0; k < 12; k++) wbias(&w, k_param_clamp(&k_page_desc(K_PAGE_MOD)[k], a->params[t2][K_PAGE_MOD][k]));
                w8(&w, (unsigned)clampi(a->params[t2][K_PAGE_VOICE][0], 0, 3)); w8(&w, (unsigned)clampi(a->params[t2][K_PAGE_VOICE][1], 0, 127));
                w8(&w, (unsigned)clampi(a->params[t2][K_PAGE_CHORD][0], 0, 9)); w8(&w, (unsigned)clampi(a->params[t2][K_PAGE_CHORD][1], 0, 4));
            }
        }
    }
    return finish(&w, buf, cap, len_at);
}

/* ---- tracks this device does not play, kept ---- */
static int scene_kept(const KApp *a, int s)
{
    int t;
    if (k_scene_used(a, s)) return 1;
#if K_TRACKS < K_PARK_TRACKS
    if ((unsigned)s < K_SCENES) for (t = K_TRACKS; t < K_PARK_TRACKS; t++) if (a->park_scene[s][t] != K_SCENE_FREE) return 1;
#else
    (void)t;
#endif
    return 0;
}
static unsigned scene_cell(const KApp *a, int s, int t)
{
    int c;
    if (t < K_TRACKS) c = a->scene[s][t];
#if K_TRACKS < K_PARK_TRACKS
    else if (t < K_PARK_TRACKS) c = a->park_scene[s][t];
#endif
    else c = K_SCENE_REST;
    return c > 4 ? 4u : (unsigned)c;   /* unused: the track rests */
}
#if K_TRACKS < K_PARK_TRACKS
static int park_track_chunk(uint32_t tag)
{
    return tag == TAG('T', 'R', 'A', 'K') || tag == TAG('S', 'T', 'E', 'P') || tag == TAG('R', 'O', 'L', 'L') || tag == TAG('D', 'R', 'U', 'M')
        || tag == TAG('P', 'R', 'M', 'S') || tag == TAG('R', 'O', 'L', '2') || tag == TAG('D', 'R', 'M', '2') || tag == TAG('P', 'R', 'O', 'B')
        || tag == TAG('C', 'O', 'N', 'D') || tag == TAG('S', 'M', 'P', 'L') || tag == TAG('F', 'M', '6', 'P');
}
static void park_put(KApp *a, const uint8_t *chunk, size_t n)
{
    if (a->park_n + n > K_PARK_MAX) { a->park_lost = 1; return; }
    memcpy(a->park + a->park_n, chunk, n);
    a->park_n = (uint16_t)(a->park_n + n);
}
int k_park_has(const KApp *a, int t)
{
    size_t q;
    int s;
    if (!a || t < K_TRACKS || t >= K_PARK_TRACKS) return 0;
    if ((a->park_mute | a->park_solo) >> t & 1) return 1;
    for (s = 0; s < K_SCENES; s++) if (a->park_scene[s][t] != K_SCENE_FREE) return 1;
    for (q = 0; q + CH_HDR <= a->park_n;) {
        const size_t len = (size_t)a->park[q + 4] | (size_t)a->park[q + 5] << 8;
        if (q + CH_HDR + len > a->park_n) break;
        if (len >= 1 && a->park[q + CH_HDR] == t) return 1;
        q += CH_HDR + len;
    }
    for (q = 0; q < a->park_nlocks; q++) if ((a->park_locks[q][1] >> 4) == t) return 1;
    for (q = 0; q < a->park_nhitx; q++) if ((a->park_hitx[q][1] >> 4) == t) return 1;
    return 0;
}
int k_park_count(const KApp *a)
{
    int t, n = 0;
    if (!a) return 0;
    for (t = K_TRACKS; t < K_PARK_TRACKS; t++) n += k_park_has(a, t);
    return n;
}
int k_park_kill(KApp *a, int t)
{
    size_t q, w;
    int i, s;
    if (!a || !k_park_has(a, t)) return 0;
    a->park_mute = (uint8_t)(a->park_mute & ~(1u << t));
    a->park_solo = (uint8_t)(a->park_solo & ~(1u << t));
    for (s = 0; s < K_SCENES; s++) a->park_scene[s][t] = K_SCENE_FREE;
    for (q = 0, w = 0; q + CH_HDR <= a->park_n;) {
        const size_t len = (size_t)a->park[q + 4] | (size_t)a->park[q + 5] << 8, n = CH_HDR + len;
        if (q + n > a->park_n) break;
        if (!(len >= 1 && a->park[q + CH_HDR] == t)) {
            if (w != q) memmove(a->park + w, a->park + q, n);
            w += n;
        }
        q += n;
    }
    a->park_n = (uint16_t)w;
    for (i = 0; i < a->park_nlocks;) {
        if ((a->park_locks[i][1] >> 4) == t) {
            a->park_locks[i][0] = a->park_locks[--a->park_nlocks][0];
            a->park_locks[i][1] = a->park_locks[a->park_nlocks][1];
            a->park_locks[i][2] = a->park_locks[a->park_nlocks][2];
            a->park_locks[i][3] = a->park_locks[a->park_nlocks][3];
        } else i++;
    }
    for (i = 0; i < a->park_nhitx;) {
        if ((a->park_hitx[i][1] >> 4) == t) {
            a->park_hitx[i][0] = a->park_hitx[--a->park_nhitx][0];
            a->park_hitx[i][1] = a->park_hitx[a->park_nhitx][1];
            a->park_hitx[i][2] = a->park_hitx[a->park_nhitx][2];
        } else i++;
    }
    return 1;
}
#else
int k_park_has(const KApp *a, int t) { (void)a; (void)t; return 0; }
int k_park_count(const KApp *a) { (void)a; return 0; }
int k_park_kill(KApp *a, int t) { (void)a; (void)t; return 0; }
#endif

/* ---------------------------------------------------------------- loader --- */
static unsigned r16(const uint8_t *p) { return (unsigned)p[0] | (unsigned)p[1] << 8; }
static uint32_t r32(const uint8_t *p) { return (uint32_t)r16(p) | (uint32_t)r16(p + 2) << 16; }
static int unbias(uint8_t b) { return (int)b - 128; }

/* the engines Kreisel had before its own (Felucca-Engines' ids, songs saved before 2026-11-05): their successors, at those
 * engines' defaults (the old parameters have other ids, so none is taken). NOISE went into LOFI, WHEEL is the ORGAN. */
static uint32_t song_uid(uint32_t u)
{
    switch (u) {
    case K_UID('A', 'N', 'L', 'G'): return K_UID('K', 'A', 'N', 'L');
    case K_UID('P', 'H', 'A', 'S'): return K_UID('K', 'P', 'H', 'S');
    case K_UID('T', 'R', 'I', 'O'): return K_UID('K', 'T', 'R', 'I');
    case K_UID('L', 'O', 'F', 'I'): case K_UID('N', 'O', 'I', 'S'): return K_UID('K', 'L', 'O', 'F');
    case K_UID('W', 'H', 'E', 'L'): return K_UID('K', 'O', 'G', 'N');
    default: return u;
    }
}
/* (2026-11-26, the engines' brush-up) A track saved by Retro, Trio, Phase or Lofi at version 1
 * plays at version 2 as it did: the values whose curves changed are moved to where the new curve gives the old sound. Retro's and
 * Trio's RES (k now exponential over 40; Trio's old top was 120), their KTR (127 now follows the keys fully: the old v is v x 27 / 64),
 * Phase's DCW1 / DCW2 on a bent wave (the bend now exponential: matched at the DCW envelope's default sustain, 50), Lofi's SRATE (the
 * hold now (v x 15 + 126) / 127, was v / 8: the middle of the old hold's values). Only the values read from the file (got): those
 * left out take the new defaults, which already sound as the old ones did. */
static const uint8_t V1_RES_RETRO[128] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
    32, 33, 34, 35, 36, 37, 38, 39, 40, 40, 41, 41, 42, 42, 42, 43, 43, 44, 44, 45, 45, 45, 46, 46, 47, 47, 48, 48, 49, 49, 50, 50,
    51, 51, 52, 52, 53, 54, 54, 55, 55, 56, 56, 57, 58, 58, 59, 60, 60, 61, 62, 62, 63, 64, 65, 65, 66, 67, 68, 68, 69, 70, 71, 72,
    73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 84, 85, 86, 87, 89, 90, 92, 93, 95, 97, 98, 100, 102, 104, 107, 109, 111, 114, 117, 120, 123, 127,
};
static const uint8_t V1_RES_TRIO[128] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
    32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 41, 42, 42, 43, 43, 44, 44, 45, 45, 46, 47, 47, 48, 48, 49, 50, 50, 51, 51, 52, 53, 53,
    54, 55, 55, 56, 57, 58, 58, 59, 60, 61, 61, 62, 63, 64, 65, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 82,
    83, 84, 85, 86, 88, 89, 91, 92, 93, 95, 97, 98, 100, 102, 103, 105, 107, 109, 111, 114, 116, 118, 121, 124, 126, 126, 126, 126, 126, 126, 126, 126,
};
static const uint8_t V1_DCW[128] = {
    0, 0, 1, 1, 1, 1, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 9,
    10, 10, 10, 11, 11, 11, 11, 12, 12, 12, 13, 13, 13, 14, 14, 14, 15, 15, 16, 16, 16, 17, 17, 17, 18, 18, 18, 19, 19, 19, 20, 20,
    21, 21, 21, 22, 22, 22, 23, 23, 24, 24, 24, 25, 25, 25, 26, 26, 27, 27, 27, 28, 28, 29, 29, 30, 30, 30, 31, 31, 32, 32, 33, 33,
    33, 34, 34, 35, 35, 36, 36, 37, 37, 37, 38, 38, 39, 39, 40, 40, 41, 41, 42, 42, 43, 43, 44, 44, 45, 45, 46, 46, 47, 47, 48, 49,
};
static const uint8_t V1_SRATE[128] = {
    0, 0, 0, 0, 0, 0, 0, 0, 5, 5, 5, 5, 5, 5, 5, 5, 13, 13, 13, 13, 13, 13, 13, 13, 21, 21, 21, 21, 21, 21, 21, 21,
    30, 30, 30, 30, 30, 30, 30, 30, 38, 38, 38, 38, 38, 38, 38, 38, 47, 47, 47, 47, 47, 47, 47, 47, 55, 55, 55, 55, 55, 55, 55, 55,
    64, 64, 64, 64, 64, 64, 64, 64, 72, 72, 72, 72, 72, 72, 72, 72, 81, 81, 81, 81, 81, 81, 81, 81, 89, 89, 89, 89, 89, 89, 89, 89,
    98, 98, 98, 98, 98, 98, 98, 98, 106, 106, 106, 106, 106, 106, 106, 106, 115, 115, 115, 115, 115, 115, 115, 115, 123, 123, 123, 123, 123, 123, 123, 123,
};
static void trak_v1(KApp *a, int t, int e, uint32_t got)
{
    const KEngine *en = k_engine_at(e);
    const uint32_t u = en->uid;
    int i;
    for (i = 0; i < en->nparams; i++) {
        const char *l = en->edit[i].label;
        KVal *v = &a->params[t][K_PAGE_SOUND][4 + i];
        const int x = clampi(*v, 0, 127);
        if (!(got >> i & 1u)) continue;
        if (u == K_UID('K', 'A', 'N', 'L') || u == K_UID('K', 'T', 'R', 'I')) {
            if (!strcmp(l, "RES")) *v = (KVal)(u == K_UID('K', 'A', 'N', 'L') ? V1_RES_RETRO[x] : V1_RES_TRIO[x]);
            else if (!strcmp(l, "KTR")) *v = (KVal)((x * 27 + 32) / 64);
        } else if (u == K_UID('K', 'P', 'H', 'S')) {
            if (!strcmp(l, "DCW1") || !strcmp(l, "DCW2")) {
                const int w = a->params[t][K_PAGE_SOUND][4 + i - 2];   /* (its line's WAVE, two before it) */
                if (w < 5) *v = (KVal)V1_DCW[x];                     /* (RSAW RTRI RTRP: DCW is their ratio, unchanged) */
            }
        } else if (u == K_UID('K', 'L', 'O', 'F') && !strcmp(l, "SRATE")) *v = (KVal)V1_SRATE[x];
    }
}

/* TRAK into track t; whole: also its colour and the pattern in use (a song; a preset keeps the track's) */
static void load_trak_to(KApp *a, int t, const uint8_t *p, size_t len, int whole)
{
    int e, n, i, k, newer;
    uint32_t got = 0;
    const uint8_t *q;
    if (len < 9) return;
    e = k_engine_find(song_uid(r32(p + 1)));
    /* p[5]: the engine's version. Params are matched by id, so a table that grew or moved still reads right; a song made with a
     * newer version than the one here is kept untouched, as a missing one (its values may mean what this one does not know) */
    newer = e >= 0 && p[5] > k_plugin_at(e)->version;
    if (whole) {
        a->tcolor[t] = clampi(p[6], 0, K_PALETTE - 1);
        a->pattern[t] = clampi(p[7], 0, NPAT - 1);
        a->pat_next[t] = 0;   /* (what waited for the bar is let go) */
    }
    n = p[8];
    q = p + 9;
    if ((size_t)n * 3u > len - 9) n = (int)((len - 9) / 3u);
    a->missing[t].uid = 0;
    a->missing[t].newer = (uint8_t)newer;
    if (e < 0 || newer) {   /* a plugin that is not here (or older than the song's): kept as it was saved (id, version, values), the track silent; the first engine
                    * holds its place so every index stays good */
        a->missing[t].uid = r32(p + 1);
        a->missing[t].version = p[5];
        a->missing[t].n = (uint8_t)(n > K_ENGINE_PARAMS ? K_ENGINE_PARAMS : n);
        for (k = 0; k < a->missing[t].n; k++) { a->missing[t].raw[k][0] = q[3 * k]; a->missing[t].raw[k][1] = q[3 * k + 1]; a->missing[t].raw[k][2] = q[3 * k + 2]; }
        if (!a->missing[t].uid) a->missing[t].uid = 1;   /* (an id of 0 in a file: still missing, still written back) */
        e = 0;
        n = 0;
    }
    a->sound[t] = e;
    a->plug_lane_uid[t] = 0;   /* (no lanes after the values: an old song's, or another engine's; each lane plays the track's) */
    for (i = 0; i < K_ENGINE_PARAMS; i++) a->params[t][K_PAGE_SOUND][4 + i] = i < k_engine_at(e)->nparams ? k_engine_at(e)->edit[i].def : 0;
    for (k = 0; k < n; k++, q += 3) {
        uint16_t id = (uint16_t)r16(q);
        for (i = 0; i < k_engine_at(e)->nparams; i++)
            if (k_param_id(k_engine_at(e)->edit[i].label) == id) {
                a->params[t][K_PAGE_SOUND][4 + i] = k_param_clamp(&k_engine_at(e)->edit[i], unbias(q[2]));
                got |= 1u << i;
                break;
            }
    }
    if (n && p[5] < 2 && e < K_ENGINE_COUNT) trak_v1(a, t, e, got);   /* (a built-in engine's values from before its version 2) */
    if (k_engine_uid(a->sound[t]) == K_UID('K', 'F', 'M', '6')) {   /* before the lane returns: a synth TRAK has no lanes and leaves here */
        const int op = clampi(a->params[t][K_PAGE_SOUND][4 + 3], 1, 6) - 1;
        int o, j;
        for (o = 0; o < 6; o++) {
            a->fm6[t][o][0] = (KVal)(o ? 2 : 1);
            a->fm6[t][o][1] = (KVal)(o == 0 || o == 2 ? 90 : 70);
            a->fm6[t][o][2] = 80; a->fm6[t][o][3] = 40;
        }
        for (j = 0; j < 4; j++) a->fm6[t][op][j] = a->params[t][K_PAGE_SOUND][4 + 4 + j];
    }
    {   /* an outside drum's lanes (2026-11-12): m, then each lane's m values of the first m parameters above (q: there) */
        const size_t at = 9 + (size_t)p[8] * 3u;
        const int m = at < len ? p[at] : 0;
        const uint8_t *lv = p + at + 1;
        if (!m || at + 1 + (size_t)(K_LANES * m) > len) return;
        if (a->missing[t].uid) {   /* kept as read, written back with the values (the rest of the first ten: the track's) */
            const int keep = a->missing[t].n < K_LANE_VALS ? a->missing[t].n : K_LANE_VALS;
            int l;
            for (l = 0; l < K_LANES; l++) for (k = 0; k < keep; k++) a->plug_lane[t][l][k] = unbias(k < m ? lv[l * m + k] : a->missing[t].raw[k][2]);
            a->plug_lane_uid[t] = a->missing[t].uid;
            return;
        }
        {
            const KEngine *en = k_engine_at(e);
            const int lm = k_plugin_lane_params(e);
            int l;
            if (!lm) return;   /* (not a drum here: dropped) */
            for (l = 0; l < K_LANES; l++) for (k = 0; k < lm; k++) a->plug_lane[t][l][k] = a->params[t][K_PAGE_SOUND][4 + k];
            for (k = 0; k < m && k < n; k++) {   /* the file's k-th: the parameter of its id */
                const uint16_t id = (uint16_t)r16(p + 9 + 3 * k);
                for (i = 0; i < lm; i++) if (k_param_id(en->edit[i].label) == id) {
                    for (l = 0; l < K_LANES; l++) a->plug_lane[t][l][i] = k_param_clamp(&en->edit[i], unbias(lv[l * m + k]));
                    break;
                }
            }
            a->plug_lane_uid[t] = en->uid;
        }
    }
}
/* the ids a song's TRAK gave each track's values, in their order: a lock names its value by its place there (LOCK) */
static uint16_t ld_ids[K_TRACKS][K_ENGINE_PARAMS];
static uint8_t ld_n[K_TRACKS];
static void load_trak(KApp *a, const uint8_t *p, size_t len)
{
    int k;
    if (len < 9 || p[0] >= K_TRACKS) return;
    load_trak_to(a, p[0], p, len, 1);
    ld_n[p[0]] = 0;
    for (k = 0; k < p[8] && k < K_ENGINE_PARAMS && 9 + (size_t)k * 3 + 3 <= len; k++) ld_ids[p[0]][k] = (uint16_t)r16(p + 9 + 3 * k);
    ld_n[p[0]] = (uint8_t)k;
}
/* ROL2 (format 2): as ROLL, a note's bit 7 saying a byte of its timing follows */
static void load_rol2(KApp *a, const uint8_t *p, size_t len)
{
    int t, i, c;
    size_t q = 2;
    if (len < 2 || p[0] >= K_TRACKS) return;
    t = p[0]; c = p[1];
    memset(a->roll[t], 0, sizeof a->roll[t]);
    for (i = 0; i < NPAT; i++) a->steps[t][i] = 0;
    for (i = 0; i < c && q + 4 <= len; i++) {
        const uint8_t *n = p + q;
        const int fx = (n[2] & 0x80u) && q + 5 <= len ? n[4] & 0x3F : 0;
        q += (n[2] & 0x80u) ? 5 : 4;
        if ((n[0] >> 4) < NPAT && n[1]) {
            const int sl = k_roll_add(a, t, n[0] >> 4, n[0] & 15, n[2] & 127, n[1], n[3] & 127);
            if (sl >= 0) a->roll[t][sl].fx = (uint8_t)(K_FX_NUDGE(fx) < K_NUDGE_MIN ? K_FX_MAKE(K_NUDGE_MIN, K_FX_RATCHET(fx)) : fx);   /* (-8 .. -6: as early as it goes) */
        }
    }
}
/* DRM2 (format 2): flags, the four patterns' lanes, DRUM's kit (flag 1), the strengths (flag 2) */
static void load_drm2(KApp *a, const uint8_t *p, size_t len)
{
    int t, l, j, q;
    const uint8_t *d;
    if (len < 2 + NPAT * K_LANES * 2 || p[0] >= K_TRACKS) return;
    t = p[0];
    d = p + 2;
    for (q = 0; q < NPAT; q++) for (l = 0; l < K_LANES; l++, d += 2) a->lane_pat[t][q][l] = (uint16_t)r16(d);
    memcpy(a->lane_on[t], a->lane_pat[t][a->pattern[t] & 3], sizeof a->lane_on[t]);   /* (TRAK, before, set the pattern) */
    if ((p[1] & 1u) && (size_t)(d - p) + K_LANES * K_LANE_VALS <= len)
        for (l = 0; l < K_LANES; l++) for (j = 0; j < K_LANE_VALS; j++, d++) a->lane_p[t][l][j] = clampi(*d, 0, !j ? K_DRUM_PIECES - 1 : j >= K_LANE_ENV ? 100 : 127);
    if ((p[1] & 2u) && (size_t)(d - p) + NPAT * K_LANES * 4 <= len)
        for (q = 0; q < NPAT; q++) for (l = 0; l < K_LANES; l++, d += 4) {
            const uint16_t w = (uint16_t)r16(d), s2 = (uint16_t)(r16(d + 2) & ~w);   /* (both: weak) */
            a->lane_lv[t][q][l][0] = w; a->lane_lv[t][q][l][1] = s2;
        }
}
/* LOCK, HITX (format 2): the song's pools; a lock's value by its place in its track's TRAK (an engine here: by that id) */
static void load_lock(KApp *a, const uint8_t *p, size_t len)
{
    size_t q;
    for (q = 0; q + 4 <= len; q += 4) {
        const int at = p[q], t = p[q + 1] >> 4, lane = p[q + 1] & 7, code = p[q + 2];
        int k = -1, i;
#if K_TRACKS < K_PARK_TRACKS
        if (t >= K_TRACKS && t < K_PARK_TRACKS && (at >> 4) < NPAT && a->park_nlocks < K_LOCKS) {
            a->park_locks[a->park_nlocks][0] = p[q]; a->park_locks[a->park_nlocks][1] = p[q + 1];
            a->park_locks[a->park_nlocks][2] = p[q + 2]; a->park_locks[a->park_nlocks][3] = p[q + 3];
            a->park_nlocks++;
            continue;
        }
#endif
        if (a->n_locks >= K_LOCKS) continue;
        if (t >= K_TRACKS || (at >> 4) >= NPAT) continue;
        if (code == LOCK_FILE_LEVEL) k = K_LOCK_LEVEL;
        else if (code == LOCK_FILE_PAN) k = K_LOCK_PAN;
        else if (code < K_ENGINE_PARAMS && k_track_missing(a, t)) k = code;   /* (a missing plugin's: as read, written back) */
        else if (code < ld_n[t]) {
            const KEngine *e = k_engine_at(a->sound[t]);
            for (i = 0; i < e->nparams; i++) if (k_param_id(e->edit[i].label) == ld_ids[t][code]) { k = i; break; }
        }
        if (k < 0 || k_lock_find(a, t, at, lane, k) >= 0) continue;
        {
            int v = unbias(p[q + 3]);
            if (k >= K_LOCK_LEVEL) v = clampi(v, 0, 100);
            else if (!k_track_missing(a, t)) v = k_param_clamp(&k_engine_at(a->sound[t])->edit[k], v);
            a->locks[a->n_locks++] = (KLock){(uint8_t)t, (uint8_t)at, (uint8_t)lane, (uint8_t)k, (int16_t)v};
        }
    }
}
static void load_hitx(KApp *a, const uint8_t *p, size_t len)
{
    size_t q;
    for (q = 0; q + 3 <= len; q += 3) {
        const int at = p[q], t = p[q + 1] >> 4, lane = p[q + 1] & 7, fx = p[q + 2] & 0x3F;
        int i, dup = 0;
#if K_TRACKS < K_PARK_TRACKS
        if (t >= K_TRACKS && t < K_PARK_TRACKS && (at >> 4) < NPAT && fx && a->park_nhitx < K_HITX) {
            a->park_hitx[a->park_nhitx][0] = p[q]; a->park_hitx[a->park_nhitx][1] = p[q + 1]; a->park_hitx[a->park_nhitx][2] = p[q + 2];
            a->park_nhitx++;
            continue;
        }
#endif
        if (a->n_hitx >= K_HITX) continue;
        if (t >= K_TRACKS || (at >> 4) >= NPAT || !fx || K_FX_NUDGE(fx) < K_NUDGE_MIN) continue;
        for (i = 0; i < a->n_hitx; i++) dup |= a->hitx[i].track == t && a->hitx[i].at == at && a->hitx[i].lane == lane;
        if (!dup) a->hitx[a->n_hitx++] = (KHitX){(uint8_t)t, (uint8_t)at, (uint8_t)lane, (uint8_t)fx};
    }
}
/* STEP (songs before the piano roll's chords, 2026-11-08): a note a step, the same in the four patterns, where a pattern's bit
 * is on; read into the track's notes */
static void load_step(KApp *a, const uint8_t *p, size_t len)
{
    int t, i, pt;
    if (len < 1 + NPAT * 2 + K_STEPS * 3 || p[0] >= K_TRACKS) return;
    t = p[0];
    memset(a->roll[t], 0, sizeof a->roll[t]);
    for (pt = 0; pt < NPAT; pt++) {
        const unsigned bits = r16(p + 1 + pt * 2);
        for (i = 0; i < K_STEPS; i++) {
            const uint8_t *q = p + 1 + NPAT * 2 + i * 3;
            if (bits >> i & 1u) k_roll_add(a, t, pt, i, clampi(q[0], 0, 127), clampi(q[2], 1, K_STEPS), clampi(q[1], 1, 127));
        }
    }
}
static void load_roll(KApp *a, const uint8_t *p, size_t len)
{
    int t, i, c;
    if (len < 2 || p[0] >= K_TRACKS) return;
    t = p[0]; c = p[1];
    if ((size_t)(2 + c * 4) > len) c = (int)((len - 2) / 4);
    memset(a->roll[t], 0, sizeof a->roll[t]);
    for (i = 0; i < NPAT; i++) a->steps[t][i] = 0;
    for (i = 0; i < c; i++) {
        const uint8_t *q = p + 2 + i * 4;
        if ((q[0] >> 4) < NPAT && q[1]) k_roll_add(a, t, q[0] >> 4, q[0] & 15, q[2] & 127, q[1], q[3] & 127);
    }
}
static void load_drum(KApp *a, const uint8_t *p, size_t len)
{
    int t, l, j;
    if (p[0] >= K_TRACKS) return;
    t = p[0];
    if (len == 1 + 10 * 5) {   /* before the pieces: ten lanes of level, tune, decay (BD SD CH OH CP LT MT HT RI CY): eight of them kept */
        static const int8_t FROM[K_LANES] = {0, 1, 2, 3, 4, 5, 7, 8};
        const uint8_t *on = p + 1, *pr = p + 1 + 20;
        for (l = 0; l < K_LANES; l++) {
            a->lane_on[t][l] = (uint16_t)r16(on + 2 * FROM[l]);
            { int q; for (q = 0; q < 4; q++) a->lane_pat[t][q][l] = a->lane_on[t][l]; }
            a->lane_p[t][l][4] = clampi(pr[3 * FROM[l]], 0, 127);
            a->lane_p[t][l][1] = clampi(64 + pr[3 * FROM[l] + 1] / 4, 0, 127);
            a->lane_p[t][l][3] = clampi(pr[3 * FROM[l] + 2], 0, 127);
        }
        return;
    }
    if (len == 1 + K_LANES * 2 * 4) {   /* the four patterns' lanes alone (an outside drum's track: its values are TRAK's) */
        int q;
        for (q = 0; q < 4; q++) for (l = 0; l < K_LANES; l++) a->lane_pat[t][q][l] = (uint16_t)r16(p + 1 + 2 * (q * K_LANES + l));
        memcpy(a->lane_on[t], a->lane_pat[t][a->pattern[t] & 3], sizeof a->lane_on[t]);
        return;
    }
    if (len < 1 + K_LANES * 7) return;
    {   /* eight lanes of five (the pieces), of nine (and their ENV) or of ten (and their pan); what a file has not, its default */
        const int nv = len >= 1 + K_LANES * 12 ? K_LANE_VALS : len >= 1 + K_LANES * 11 ? 9 : 5;
        p++;
        const int more = nv == K_LANE_VALS && len >= 1 + K_LANES * 12 + 3 * K_LANES * 2;   /* (B C D's lanes after: else A's for all) */
        int q;
        for (l = 0; l < K_LANES; l++, p += 2) for (q = 0; q < 4; q++) a->lane_pat[t][q][l] = (uint16_t)r16(p);
        for (l = 0; l < K_LANES; l++) {
            for (j = 0; j < nv; j++) a->lane_p[t][l][j] = clampi(*p++, 0, !j ? K_DRUM_PIECES - 1 : j >= K_LANE_ENV ? 100 : 127);
            if (nv < K_LANE_VALS) a->lane_p[t][l][K_LANE_PAN] = 50;
        }
        if (more) for (q = 1; q < 4; q++) for (l = 0; l < K_LANES; l++, p += 2) a->lane_pat[t][q][l] = (uint16_t)r16(p);
        memcpy(a->lane_on[t], a->lane_pat[t][a->pattern[t] & 3], sizeof a->lane_on[t]);   /* (TRAK, before, set the pattern) */
    }
}
static void load_prms_to(KApp *a, int t, const uint8_t *p, size_t len)
{
    int i;
    size_t k;
    if (len < 1) return;
    for (k = 1; k + 3 <= len; k += 3) {
        int pg = -1, j = p[k + 1];
        for (i = 0; i < NPAGES; i++) if (PAGES[i].id == p[k]) pg = i;
        if (pg < 0 || j >= pcount(PAGES[pg].page)) continue;   /* a page or parameter this build does not have: ignored */
        a->params[t][PAGES[pg].page][j] = pclamp(PAGES[pg].page, j, unbias(p[k + 2]));
    }
}
static void load_prms(KApp *a, const uint8_t *p, size_t len) { if (len >= 1 && p[0] < K_TRACKS) load_prms_to(a, p[0], p, len); }
static void load_name(char *out, const uint8_t *d, size_t len)
{
    size_t i, n = len > K_NAME_LEN ? K_NAME_LEN : len;
    for (i = 0; i < n; i++) out[i] = (char)name_ch(d[i]);
    out[n] = 0;
}
/* the header, the CRC, and chunks that tile the payload exactly: the payload's end, or a K_SONG_ERR_* */
static long check_file(const uint8_t *buf, size_t n, char m3)
{
    size_t plen, pos, end;
    if (!buf) return K_SONG_ERR_ARG;
    if (n < HDR + CRCLEN) return K_SONG_ERR_TRUNC;
    if (buf[0] != MAGIC0 || buf[1] != MAGIC1 || buf[2] != MAGIC2 || buf[3] != (uint8_t)m3) return K_SONG_ERR_MAGIC;
    if (r16(buf + 4) == 0 || r16(buf + 4) > K_SONG_FORMAT) return K_SONG_ERR_VERSION;   /* a newer file: not guessed at */
    plen = r16(buf + 6);
    end = HDR + plen;
    if (end + CRCLEN > n) return K_SONG_ERR_TRUNC;
    if (crc16(buf, end) != (uint16_t)r16(buf + end)) return K_SONG_ERR_CRC;
    for (pos = HDR; pos < end;) {
        if (end - pos < CH_HDR) return K_SONG_ERR_TRUNC;
        pos += CH_HDR + r16(buf + pos + 4);
        if (pos > end) return K_SONG_ERR_TRUNC;
    }
    return (long)end;
}

/* every refusal k_song_load / k_preset_load can make, and nothing else: past these the loads cannot fail (the FM-1 checks a file
 * sent to a slot with these: a second KApp to load it into does not fit its RAM) */
int k_song_check(const uint8_t *buf, size_t n)
{
    const long e = check_file(buf, n, MAGIC3);
    return e < 0 ? (int)e : K_SONG_OK;
}
int k_preset_check(const uint8_t *buf, size_t n)
{
    const long end = check_file(buf, n, 'P');
    size_t pos;
    if (end < 0) return (int)end;
    for (pos = HDR; pos < (size_t)end; pos += CH_HDR + r16(buf + pos + 4))   /* a preset without its engine is refused */
        if (TAG(buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]) == TAG('T', 'R', 'A', 'K') && r16(buf + pos + 4) >= 9) return K_SONG_OK;
    return K_SONG_ERR_TRUNC;
}

int k_song_load(KApp *a, const uint8_t *buf, size_t n)
{
    size_t pos, end;
    int shown, battery, charging, master, octave;
    uint32_t clock_ms;
    if (!a || !buf) return K_SONG_ERR_ARG;
    {
        const int rc = k_song_check(buf, n);
        if (rc != K_SONG_OK) return rc;
        end = HDR + r16(buf + 6);
    }
    /* a song of more tracks than this device's opens with the tracks it plays. The others are kept as read and written back on save */
    /* From here on it cannot fail: start from a fresh app that keeps what the device owns, then apply what is valid. */
    unsigned lay = a->lay;
    uint8_t set_v[K_SETTINGS];
    memcpy(set_v, a->set_v, sizeof set_v);   /* (the settings are the device's, and one changed and not yet kept) */
    const uint8_t set_pending = a->set_pending, link_mark = a->link_mark;   /* (linked: the device's, the link goes on) */
    shown = a->shown; battery = a->battery; charging = a->charging; master = a->master; octave = a->octave; clock_ms = a->clock_ms;
    k_init_released(a);   /* (a note held through the load: let go, not left ringing) */
    a->lay = lay;   /* (the device's: how its screen joins pages) */
    memcpy(a->set_v, set_v, sizeof set_v);
    a->set_pending = set_pending;
    a->link_mark = link_mark;
    a->clock_ms = clock_ms;
    a->charging = charging != 0;
    k_set_battery(a, battery, charging);
    k_set_shown(a, shown);
    a->master = clampi(master, 0, 100);
    a->octave = clampi(octave, -3, 3);
#if K_WITH_SAMPLES
    k_smp_clear_all();   /* (a song's tracks have no sample but what its SMPL chunks give them) */
#endif
    memset(ld_n, 0, sizeof ld_n);
    for (pos = HDR; pos < end;) {
        uint32_t tag;
        const uint8_t *d = buf + pos + CH_HDR;
        size_t len = r16(buf + pos + 4);
        tag = TAG(buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]);
#if K_TRACKS < K_PARK_TRACKS
        if (park_track_chunk(tag) && len >= 1 && d[0] >= K_TRACKS && d[0] < K_PARK_TRACKS) {   /* kept whole, not played here */
            park_put(a, buf + pos, CH_HDR + len);
            pos += CH_HDR + len;
            continue;
        }
#endif
#if K_WITH_SAMPLES
        if (tag == TAG('S', 'M', 'P', 'L') && len >= 2) load_smpl(d[0], d, len);   /* (never trusted: load_smpl) */
#endif
        if (tag == TAG('G', 'L', 'O', 'B') && len >= 5) {
            const KParamDesc *c = k_page_desc(K_PAGE_CLOCK);
            a->bpm = k_param_clamp(&c[0], d[0]); a->swing = k_param_clamp(&c[1], d[1]); a->clock_src = k_param_clamp(&c[2], d[2]);
            a->mute = (uint8_t)(d[3] & ((1u << K_TRACKS) - 1u)); a->solo = (uint8_t)(d[4] & ((1u << K_TRACKS) - 1u));
#if K_TRACKS < K_PARK_TRACKS
            a->park_mute = (uint8_t)(d[3] & ~((1u << K_TRACKS) - 1u)); a->park_solo = (uint8_t)(d[4] & ~((1u << K_TRACKS) - 1u));
#endif
        } else if (tag == TAG('S', 'C', 'N', '2')) {   /* the scenes used: number, tracks, two cells a byte (a track not in it rests) */
            size_t q = 0;
            while (q + 2 <= len) {
                const size_t sc = d[q], tr = d[q + 1], nb = (tr + 1) / 2;
                size_t t;
                if (!tr || q + 2 + nb > len) break;
                if (sc < K_SCENES) for (t = 0; t < K_TRACKS; t++)
                    a->scene[sc][t] = (uint8_t)(t < tr ? clampi((d[q + 2 + t / 2] >> ((t & 1) * 4)) & 15, 0, 4) : K_SCENE_REST);
#if K_TRACKS < K_PARK_TRACKS
                if (sc < K_SCENES) for (t = K_TRACKS; t < K_PARK_TRACKS && t < tr; t++)
                    a->park_scene[sc][t] = (uint8_t)clampi((d[q + 2 + t / 2] >> ((t & 1) * 4)) & 15, 0, 4);
#endif
                q += 2 + nb;
            }
        } else if (tag == TAG('C', 'H', 'A', 'N') && len >= 1) {   /* the chain: count, (scene, bars) each, its end (an entry of 0 bars ends it) */
            size_t q, nn = d[0];
            memset(a->chain, 0, sizeof a->chain);
            for (q = 0; q < nn && q < K_CHAIN && 1 + q * 2 + 2 <= len && d[2 + q * 2]; q++) {
                a->chain[q].scene = (uint8_t)clampi(d[1 + q * 2], 0, K_SCENES - 1);
                a->chain[q].bars = (uint8_t)clampi(d[2 + q * 2], 1, K_CHAIN_BARS);
            }
            if (1 + nn * 2 < len) a->chain_loop = d[1 + nn * 2] ? 1 : 0;
        } else if (tag == TAG('T', 'R', 'A', 'K')) load_trak(a, d, len);   /* (the old song's SCNS and SONG: skipped) */
        else if (tag == TAG('S', 'T', 'E', 'P')) load_step(a, d, len);
        else if (tag == TAG('R', 'O', 'L', 'L')) load_roll(a, d, len);
        else if (tag == TAG('D', 'R', 'U', 'M')) load_drum(a, d, len);
        else if (tag == TAG('P', 'R', 'M', 'S')) load_prms(a, d, len);
        else if (tag == TAG('R', 'O', 'L', '2')) load_rol2(a, d, len);
        else if (tag == TAG('D', 'R', 'M', '2')) load_drm2(a, d, len);
        else if (tag == TAG('P', 'R', 'O', 'B') && len >= 1 + 4 * 4 && d[0] < K_TRACKS) {   /* (format 1: 2 bits a step, the chances alone) */
            int q, st;
            for (q = 0; q < 4; q++) { const uint32_t w = r32(d + 1 + 4 * q); a->chance[d[0]][q] = 0; for (st = 0; st < K_STEPS; st++) a->chance[d[0]][q] |= (uint64_t)(w >> (2 * st) & 3u) << (4 * st); }
        } else if (tag == TAG('C', 'O', 'N', 'D') && len >= COND_LEN && d[0] < K_TRACKS) {
            int q, st;
            for (q = 0; q < NPAT; q++) {
                uint64_t w = (uint64_t)r32(d + 1 + 8 * q) | (uint64_t)r32(d + 5 + 8 * q) << 32;
                for (st = 0; st < K_STEPS; st++) if ((w >> (4 * st) & 15u) >= K_CONDS) w &= ~((uint64_t)15u << (4 * st));   /* (a condition not known here: always) */
                a->chance[d[0]][q] = w;
            }
        }
        else if (tag == TAG('L', 'O', 'C', 'K')) load_lock(a, d, len);
        else if (tag == TAG('H', 'I', 'T', 'X')) load_hitx(a, d, len);
        else if (tag == TAG('N', 'A', 'M', 'E')) load_name(a->song_name, d, len);
        else if (tag == TAG('M', 'O', 'T', 'N') && len >= 1) {
            size_t q;
            a->motion_on = (uint8_t)(d[0] & ((1u << K_TRACKS) - 1u));
            a->n_motion = 0;
            for (q = 1; q + 4 <= len && a->n_motion < K_MOTIONS; q += 4) {
                const int at = d[q], t = d[q + 1] >> 4, lane = d[q + 1] & 7, code = d[q + 2];
                int k = code, v = unbias(d[q + 3]);
                if (t >= K_TRACKS || (at >> 4) > 3) continue;
                if (code == LOCK_FILE_LEVEL) k = K_LOCK_LEVEL;
                else if (code == LOCK_FILE_PAN) k = K_LOCK_PAN;
                if (k_motion_set(a, t, at, lane, k, v) && (d[q + 1] & K_MOTION_SMOOTH)) {
                    const int i = k_motion_find(a, t, at, lane, k);
                    if (i >= 0) a->motion[i].lane |= K_MOTION_SMOOTH;
                }
            }
            a->motion_on = (uint8_t)(d[0] & ((1u << K_TRACKS) - 1u));
        }
        else if (tag == TAG('F', 'M', '6', 'P') && len >= 25 && d[0] < K_TRACKS) {
            int o, j;
            for (o = 0; o < 6; o++) for (j = 0; j < 4; j++) {
                const KParamDesc *dsc = &k_engine_at(k_engine_find(K_UID('K', 'F', 'M', '6')))->edit[4 + j];
                a->fm6[d[0]][o][j] = (KVal)k_param_clamp(dsc, unbias(d[1 + o * 4 + j]));
            }
        }
        else if (tag == TAG('P', 'L', 'A', 'Y') && len >= 1) {
            int t2, k, nt = d[0] < K_TRACKS ? d[0] : K_TRACKS;
            for (t2 = 0; t2 < nt && 1 + (t2 + 1) * 24 <= (int)len; t2++) {
                const uint8_t *q = d + 1 + t2 * 24;
                for (k = 0; k < 8; k++) a->params[t2][K_PAGE_LFO2][k] = k_param_clamp(&k_page_desc(K_PAGE_LFO2)[k], unbias(q[k]));
                for (k = 0; k < 12; k++) a->params[t2][K_PAGE_MOD][k] = k_param_clamp(&k_page_desc(K_PAGE_MOD)[k], unbias(q[8 + k]));
                a->params[t2][K_PAGE_VOICE][0] = clampi(q[20], 0, 3); a->params[t2][K_PAGE_VOICE][1] = clampi(q[21], 0, 127);
                a->params[t2][K_PAGE_CHORD][0] = clampi(q[22], 0, 9); a->params[t2][K_PAGE_CHORD][1] = clampi(q[23], 0, 4);
            }
        }
        pos += CH_HDR + len;
    }
    k_scene_find(a);   /* (the scene that sounds, if one does) */
    k_hist_clear(a);   /* (D7: another song: nothing to go back to) */
    k_open_page(a, K_PAGE_MIXER);   /* opened on the mixer, HOME's first (the layout anew: the engines may have changed) */
    if (k_park_count(a)) k_balloon_show(&a->balloon, K_BALLOON_TRACKS, a->clock_ms);   /* tracks this device does not play, kept */
    else {   /* a plugin missing: said at once, as a DAW lists them on opening */
        int t;
        for (t = 0; t < K_TRACKS; t++) if (k_track_missing(a, t)) { k_balloon_show(&a->balloon, K_BALLOON_MISSING, a->clock_ms); break; }
    }
    return K_SONG_OK;
}

/* ---------------------------------------------------------------- presets --- */
/* A user preset ("KRSP", the song's header, chunks and CRC): one track's sound. NAME, TRAK (as track 0: the engine and its
 * parameters), KIT (a drum track: its lanes' pieces and their ENV, 8 x 9), PRMS (as track 0: the sound's pages, sound_mask). */
size_t k_preset_max_size(void)
{
    size_t params = 0;
    int i;
    for (i = 0; i < NPAGES; i++) if (sound_mask() >> i & 1u) params += (size_t)pcount(PAGES[i].page) * 3u;
    return HDR + (CH_HDR + K_NAME_LEN) + (CH_HDR + 1 + 4 + 1 + 1 + 1 + 1 + K_ENGINE_PARAMS * 3) + (CH_HDR + 1 + K_LANES * K_LANE_VALS) + (CH_HDR + 1 + params) + (CH_HDR + 1 + 24) + CRCLEN   /* (TRAK's lanes, or KIT, and an FM6 patch) */
#if K_WITH_SAMPLES
           + (CH_HDR + 1 + K_SMP_NAME)   /* SMPL */
#endif
           ;
}
size_t k_preset_save(const KApp *a, int t, const char *name, uint8_t *buf, size_t cap)
{
    W w;
    size_t len_at;
    int l, j;
    if (!a || !buf || t < 0 || t >= K_TRACKS || k_track_missing(a, t)) return 0;
    w.b = buf; w.cap = cap; w.n = 0; w.ok = 1;
    w8(&w, MAGIC0); w8(&w, MAGIC1); w8(&w, MAGIC2); w8(&w, 'P');
    w16(&w, K_SONG_FORMAT);
    len_at = w.n; w16(&w, 0);
    wname(&w, name);
    wtrak(&w, a, t, 0);
    if (k_engine_uid(a->sound[t]) == K_UID('K', 'F', 'M', '6')) {
        int o, j;
        wtag(&w, TAG('F', 'M', '6', 'P')); w16(&w, 1 + 24);
        w8(&w, 0);
        for (o = 0; o < 6; o++) for (j = 0; j < 4; j++) wbias(&w, a->fm6[t][o][j]);
    }
    if (k_is_drum(a, t) && !trak_lanes(a, t)) {   /* DRUM's kit (an outside drum's lanes are TRAK's) */
        wtag(&w, TAG('K', 'I', 'T', ' ')); w16(&w, K_LANES * K_LANE_VALS);
        for (l = 0; l < K_LANES; l++) for (j = 0; j < K_LANE_VALS; j++) w8(&w, (unsigned)clampi(a->lane_p[t][l][j], 0, 127));
    }
    wprms(&w, a, t, 0, sound_mask());
#if K_WITH_SAMPLES
    if (K_UID_SAMPLED(k_engine_uid(a->sound[t]))) wsmpl(&w, t, 0);   /* (a Sampler's sound is its file too, 2026-11-19; the Granular's too) */
#endif
    return finish(&w, buf, cap, len_at);
}
int k_preset_load(KApp *a, int t, const uint8_t *buf, size_t n)
{
    const int rc = k_preset_check(buf, n);
    size_t pos, end;
    int i, j;
    if (!a || t < 0 || t >= K_TRACKS) return K_SONG_ERR_ARG;
    if (rc != K_SONG_OK) return rc;
    end = HDR + r16(buf + 6);
    for (i = 0; i < NPAGES; i++) if (sound_mask() >> i & 1u)   /* the sound's pages from their defaults, then what the preset has */
        for (j = 0; j < pcount(PAGES[i].page); j++) a->params[t][PAGES[i].page][j] = pdef(PAGES[i].page, j);
    for (pos = HDR; pos < end;) {
        const uint8_t *d = buf + pos + CH_HDR;
        size_t len = r16(buf + pos + 4);
        uint32_t tag = TAG(buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]);
        if (tag == TAG('T', 'R', 'A', 'K')) load_trak_to(a, t, d, len, 0);
        else if (tag == TAG('F', 'M', '6', 'P') && len >= 25) {
            int o, j;
            for (o = 0; o < 6; o++) for (j = 0; j < 4; j++) {
                const KParamDesc *dsc = &k_engine_at(k_engine_find(K_UID('K', 'F', 'M', '6')))->edit[4 + j];
                a->fm6[t][o][j] = (KVal)k_param_clamp(dsc, unbias(d[1 + o * 4 + j]));
            }
        } else if (tag == TAG('K', 'I', 'T', ' ') && len >= K_LANES * 9) {
            int l;
            const int nv = len >= K_LANES * K_LANE_VALS ? K_LANE_VALS : 9;   /* (a preset from before PAN: centred) */
            for (l = 0; l < K_LANES; l++) for (j = 0; j < K_LANE_VALS; j++)
                a->lane_p[t][l][j] = j < nv ? clampi(d[l * nv + j], 0, !j ? K_DRUM_PIECES - 1 : j >= K_LANE_ENV ? 100 : 127) : 50;
        } else if (tag == TAG('P', 'R', 'M', 'S')) load_prms_to(a, t, d, len);
#if K_WITH_SAMPLES
        else if (tag == TAG('S', 'M', 'P', 'L')) load_smpl(t, d, len);   /* (the preset's file onto this track; none in it: the track's as it was) */
#endif
        pos += CH_HDR + len;
    }
    return K_SONG_OK;
}

/* ---------------------------------------------------------------- names --- */
int k_file_info(const uint8_t *buf, size_t n, char *name, uint32_t *engine)
{
    long end = check_file(buf, n, buf && n >= 4 ? (char)buf[3] : 'G');
    size_t pos;
    if (end < 0) return (int)end;
    if (buf[3] != 'G' && buf[3] != 'P') return K_SONG_ERR_MAGIC;
    if (name) name[0] = 0;
    if (engine) *engine = 0;
    for (pos = HDR; pos < (size_t)end; pos += CH_HDR + r16(buf + pos + 4)) {
        uint32_t tag = TAG(buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]);
        size_t len = r16(buf + pos + 4);
        if (tag == TAG('N', 'A', 'M', 'E') && name) load_name(name, buf + pos + CH_HDR, len);
        else if (tag == TAG('T', 'R', 'A', 'K') && engine && !*engine && len >= 9) *engine = song_uid(r32(buf + pos + CH_HDR + 1));   /* (an old id: as it is now) */
    }
    return K_SONG_OK;
}
size_t k_file_rename(uint8_t *buf, size_t n, size_t cap, const char *name)
{
    long end = check_file(buf, n, buf && n >= 4 ? (char)buf[3] : 'G');
    size_t pos, o, nl = (size_t)name_len(name), out;
    int i;
    if (end < 0 || (buf[3] != 'G' && buf[3] != 'P')) return 0;
    for (pos = HDR, o = 0; pos < (size_t)end; pos += CH_HDR + r16(buf + pos + 4))   /* the size without the old NAME */
        if (TAG(buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]) == TAG('N', 'A', 'M', 'E')) o += CH_HDR + r16(buf + pos + 4);
    out = (size_t)end - o + (nl ? CH_HDR + nl : 0) + CRCLEN;
    if (out > cap) return 0;
    for (pos = HDR; pos < (size_t)end;) {   /* drop the old NAME in place */
        size_t len = CH_HDR + r16(buf + pos + 4);
        if (TAG(buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]) == TAG('N', 'A', 'M', 'E')) {
            memmove(buf + pos, buf + pos + len, (size_t)end - pos - len);
            end -= (long)len;
        } else pos += len;
    }
    if (nl) {   /* the new one first, after the header */
        memmove(buf + HDR + CH_HDR + nl, buf + HDR, (size_t)end - HDR);
        buf[HDR] = 'N'; buf[HDR + 1] = 'A'; buf[HDR + 2] = 'M'; buf[HDR + 3] = 'E';
        buf[HDR + 4] = (uint8_t)nl; buf[HDR + 5] = 0;
        for (i = 0; i < (int)nl; i++) buf[HDR + CH_HDR + i] = (uint8_t)name_ch((unsigned char)name[i]);
        end += (long)(CH_HDR + nl);
    }
    {
        size_t plen = (size_t)end - HDR;
        uint16_t c;
        buf[6] = (uint8_t)plen; buf[7] = (uint8_t)(plen >> 8);
        c = crc16(buf, (size_t)end);
        buf[end] = (uint8_t)c; buf[end + 1] = (uint8_t)(c >> 8);
    }
    return (size_t)end + CRCLEN;
}

/* ---- a track's sequence data alone, for the link: "KRSQ", the format, a length, the chunks of
 * one track (ROL2 or DRM2 without the kit, COND, LOCK, HITX), a CRC-16. Loaded into a running app it replaces that track's notes, lanes,
 * strengths, conditions, locks and hit timings and nothing else: not the sounds, the transport, the page, the other tracks ---- */
size_t k_track_seq_save(const KApp *a, int t, uint8_t *buf, size_t cap)
{
    W w;
    size_t len_at;
    if (!a || !buf || t < 0 || t >= K_TRACKS) return 0;
    w.b = buf; w.cap = cap; w.n = 0; w.ok = 1;
    w8(&w, 'K'); w8(&w, 'R'); w8(&w, 'S'); w8(&w, 'Q');
    w16(&w, K_SONG_FORMAT);
    len_at = w.n; w16(&w, 0);
    wseq_notes(&w, a, t, 0);
    wseq_cond(&w, a, t);
    wseq_pools(&w, a, t);
    return finish(&w, buf, cap, len_at);
}
int k_track_seq_load(KApp *a, int t, const uint8_t *buf, size_t n)
{
    size_t pos, end;
    int i, drum;
    if (!a || !buf || t < 0 || t >= K_TRACKS) return K_SONG_ERR_ARG;
    if (n < HDR + CRCLEN) return K_SONG_ERR_TRUNC;
    if (buf[0] != 'K' || buf[1] != 'R' || buf[2] != 'S' || buf[3] != 'Q') return K_SONG_ERR_MAGIC;
    if (r16(buf + 4) == 0 || r16(buf + 4) > K_SONG_FORMAT) return K_SONG_ERR_VERSION;
    end = HDR + r16(buf + 6);
    if (end + CRCLEN > n) return K_SONG_ERR_TRUNC;
    if (crc16(buf, end) != (uint16_t)r16(buf + end)) return K_SONG_ERR_CRC;
    for (pos = HDR; pos < end;) {   /* (the chunks tile the payload) */
        if (end - pos < CH_HDR) return K_SONG_ERR_TRUNC;
        pos += CH_HDR + r16(buf + pos + 4);
        if (pos > end) return K_SONG_ERR_TRUNC;
    }
    drum = song_drum(a, t);
    /* the track's own data out, then what came in */
    memset(a->roll[t], 0, sizeof a->roll[t]);
    for (i = 0; i < NPAT; i++) { a->steps[t][i] = 0; a->chance[t][i] = 0; }
    memset(a->lane_pat[t], 0, sizeof a->lane_pat[t]);
    memset(a->lane_lv[t], 0, sizeof a->lane_lv[t]);
    for (i = 0; i < a->n_locks;) if (a->locks[i].track == t) a->locks[i] = a->locks[--a->n_locks]; else i++;
    for (i = 0; i < a->n_hitx;) if (a->hitx[i].track == t) a->hitx[i] = a->hitx[--a->n_hitx]; else i++;
    memset(ld_n, 0, sizeof ld_n);
    if (!k_track_missing(a, t)) {   /* (a lock's value is named by its place in the engine's parameters: here, this engine's) */
        const KEngine *e = k_engine_at(a->sound[t]);
        ld_n[t] = (uint8_t)(e->nparams < K_ENGINE_PARAMS ? e->nparams : K_ENGINE_PARAMS);
        for (i = 0; i < ld_n[t]; i++) ld_ids[t][i] = (uint16_t)k_param_id(e->edit[i].label);
    }
    for (pos = HDR; pos < end;) {
        const uint32_t tag = TAG(buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]);
        const uint8_t *d = buf + pos + CH_HDR;
        const size_t len = r16(buf + pos + 4);
        if (tag == TAG('R', 'O', 'L', '2') && !drum) load_rol2(a, d, len);
        else if (tag == TAG('D', 'R', 'M', '2') && drum) load_drm2(a, d, len);
        else if (tag == TAG('C', 'O', 'N', 'D') && len >= COND_LEN && d[0] == t) {
            int q, st;
            for (q = 0; q < NPAT; q++) {
                uint64_t w = (uint64_t)r32(d + 1 + 8 * q) | (uint64_t)r32(d + 5 + 8 * q) << 32;
                for (st = 0; st < K_STEPS; st++) if ((w >> (4 * st) & 15u) >= K_CONDS) w &= ~((uint64_t)15u << (4 * st));
                a->chance[t][q] = w;
            }
        } else if (tag == TAG('L', 'O', 'C', 'K')) load_lock(a, d, len);
        else if (tag == TAG('H', 'I', 'T', 'X')) load_hitx(a, d, len);
        pos += CH_HDR + len;
    }
    return K_SONG_OK;
}
