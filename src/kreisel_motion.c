/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Motion: a value set at a step and held until the next event of that value, or until the pattern ends; a smooth one
 * (K_MOTION_SMOOTH) glides to that next event instead. A lock is the third kind: it lasts its step only. Together they are
 * the automation (KAutoRow); the sound's own values stay in the song. */
#include "kreisel.h"
#include "kreisel_engine.h"
#include <string.h>

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int drum_track(const KApp *a, int t) { return k_is_drum(a, t); }

int k_motion_targets(const KApp *a, int t)
{
    const KEngine *e;
    int k, n = 0;
    if (!a || t < 0 || t >= K_TRACKS || k_track_missing(a, t)) return 2;   /* level and pan still */
    e = k_engine_at(a->sound[t]);
    for (k = 0; k < e->nparams && k < K_ENGINE_PARAMS; k++)
        if (e->edit[k].fmt != KF_LINK_FENV) n++;
    return n + 2;
}

int k_motion_target(const KApp *a, int t, int n, int *lane, int *k)
{
    const KEngine *e;
    int i, seen = 0;
    if (!a || n < 0 || t < 0 || t >= K_TRACKS) return 0;
    if (k_track_missing(a, t)) {
        if (n > 1) return 0;
        if (lane) *lane = 0;
        if (k) *k = n ? K_LOCK_PAN : K_LOCK_LEVEL;
        return 1;
    }
    e = k_engine_at(a->sound[t]);
    for (i = 0; i < e->nparams && i < K_ENGINE_PARAMS; i++) {
        if (e->edit[i].fmt == KF_LINK_FENV) continue;
        if (seen == n) {
    if (lane) *lane = drum_track(a, t) ? (a->cur_lane[t] & (K_LANES - 1)) : 0;
    if (k) *k = i;
    return 1;
        }
        seen++;
    }
    if (n == seen) { if (lane) *lane = 0; if (k) *k = K_LOCK_LEVEL; return 1; }
    if (n == seen + 1) { if (lane) *lane = 0; if (k) *k = K_LOCK_PAN; return 1; }
    return 0;
}

const char *k_motion_name(const KApp *a, int t, int k)
{
    const KEngine *e;
    if (k == K_LOCK_LEVEL) return "LEVL";
    if (k == K_LOCK_PAN) return "PAN";
    if (!a || t < 0 || t >= K_TRACKS || k < 0 || k >= K_ENGINE_PARAMS) return "?";
    e = k_engine_at(a->sound[t]);
    if (k < e->nparams && e->edit[k].label && e->edit[k].label[0]) return e->edit[k].label;
    return "?";
}

int k_motion_base(const KApp *a, int t, int lane, int k)
{
    const KEngine *e;
    if (!a || t < 0 || t >= K_TRACKS) return 0;
    if (k == K_LOCK_LEVEL) return a->params[t][K_PAGE_MIXER][0];
    if (k == K_LOCK_PAN) return a->params[t][K_PAGE_MIXER][1];
    e = k_engine_at(a->sound[t]);
    if (k < 10 && e->uid == K_UID('D', 'R', 'U', 'M')) {
        static const uint8_t DRUM_LANE[10] = {0, 4, K_LANE_PAN, 1, 2, 3, K_LANE_ENV + 3, K_LANE_ENV, K_LANE_ENV + 1, K_LANE_ENV + 2};
        return a->lane_p[t][lane & (K_LANES - 1)][DRUM_LANE[k]];
    }
    return k_lane_val(a, t, lane, k);
}

static int value_ok(const KApp *a, int t, int k, int *lo, int *hi)
{
    const KEngine *e;
    if (k == K_LOCK_LEVEL || k == K_LOCK_PAN) { *lo = 0; *hi = 100; return 1; }
    if (t < 0 || t >= K_TRACKS || k < 0 || k >= K_ENGINE_PARAMS || k_track_missing(a, t)) return 0;
    e = k_engine_at(a->sound[t]);
    if (k >= e->nparams || e->edit[k].fmt == KF_LINK_FENV) return 0;
    *lo = e->edit[k].min; *hi = e->edit[k].max;
    if (*hi < *lo) { int s = *lo; *lo = *hi; *hi = s; }
    return 1;
}

int k_motion_find(const KApp *a, int t, int at, int lane, int k)
{
    int i;
    if (!a) return -1;
    lane &= K_LANES - 1;
    for (i = 0; i < a->n_motion; i++)
        if (a->motion[i].track == t && a->motion[i].at == at && (a->motion[i].lane & (K_LANES - 1)) == lane && a->motion[i].k == k) return i;
    return -1;
}

int k_motion_set(KApp *a, int t, int at, int lane, int k, int v)
{
    int i, lo, hi;
    if (!a || t < 0 || t >= K_TRACKS || (at >> 4) > 3 || (at & 15) >= K_STEPS) return 0;
    if (!value_ok(a, t, k, &lo, &hi)) return 0;
    if (!drum_track(a, t)) lane = 0;
    else if (k < K_LOCK_LEVEL) lane &= K_LANES - 1;
    else lane = 0;
    v = clampi(v, lo, hi);
    i = k_motion_find(a, t, at, lane, k);
    if (i >= 0) {
        if (a->motion[i].v == v) return 1;
        a->motion[i].v = (int16_t)v;
        a->motion_gen++;
        a->motion_on |= (uint8_t)(1u << t);
        return 1;
    }
    if (a->n_motion >= K_MOTIONS) return 0;
    a->motion[a->n_motion++] = (KMotion){(uint8_t)t, (uint8_t)at, (uint8_t)lane, (uint8_t)k, (int16_t)v};
    a->motion_gen++;
    a->motion_on |= (uint8_t)(1u << t);
    return 1;
}

int k_motion_del(KApp *a, int i)
{
    if (!a || i < 0 || i >= a->n_motion) return 0;
    a->motion[i] = a->motion[--a->n_motion];
    a->motion_gen++;
    return 1;
}

int k_motion_rows(const KApp *a, int t, int pat, uint8_t *idx, int max)
{
    int i, n = 0, j;
    if (!a || !idx || max <= 0) return 0;
    for (i = 0; i < a->n_motion && n < max; i++)
        if (a->motion[i].track == t && (a->motion[i].at >> 4) == (pat & 3)) idx[n++] = (uint8_t)i;
    for (i = 1; i < n; i++) {   /* insertion: step, then value */
        const uint8_t s = idx[i];
        for (j = i; j > 0; j--) {
            const KMotion *p = &a->motion[idx[j - 1]], *q = &a->motion[s];
            if (p->at < q->at || (p->at == q->at && p->k <= q->k)) break;
            idx[j] = idx[j - 1];
        }
        idx[j] = s;
    }
    return n;
}

int k_motion_key(const KApp *a, KPage page, int i, int *lane, int *k)
{
    const KEngine *e;
    int t, kk;
    if (!a) return 0;
    t = a->track;
    if (t < 0 || t >= K_TRACKS) return 0;
    if (page == K_PAGE_MIXER && (i == 0 || i == 1)) {
        if (lane) *lane = 0;
        if (k) *k = i ? K_LOCK_PAN : K_LOCK_LEVEL;
        return 1;
    }
    if (k_track_missing(a, t)) return 0;
    e = k_engine_at(a->sound[t]);
    if (page == K_PAGE_SOUND) kk = i;
    else if (page == K_PAGE_EDIT) kk = e->page2 + i;
    else return 0;
    if (kk < 0 || kk >= e->nparams || kk >= K_ENGINE_PARAMS || e->edit[kk].fmt == KF_LINK_FENV) return 0;
    if (lane) *lane = drum_track(a, t) ? (a->cur_lane[t] & (K_LANES - 1)) : 0;
    if (k) *k = kk;
    return 1;
}

int k_motion_free(const KApp *a) { return a ? K_MOTIONS - a->n_motion : 0; }

int k_auto_rows(const KApp *a, int t, int pat, KAutoRow *out, int max)
{
    int i, n = 0, j;
    if (!a || !out || max <= 0 || t < 0 || t >= K_TRACKS) return 0;
    pat &= 3;
    for (i = 0; i < a->n_motion && n < max; i++) {
        const KMotion *m = &a->motion[i];
        if (m->track == t && (m->at >> 4) == pat)
            out[n++] = (KAutoRow){(m->lane & K_MOTION_SMOOTH) ? K_AUTO_SMOOTH : K_AUTO_HOLD, (uint8_t)i, m->at,
                                  (uint8_t)(m->lane & (K_LANES - 1)), m->k, m->v};
    }
    for (i = 0; i < a->n_locks && n < max; i++) {
        const KLock *l = &a->locks[i];
        if (l->track == t && (l->at >> 4) == pat) out[n++] = (KAutoRow){K_AUTO_LOCK, (uint8_t)i, l->at, l->lane, l->k, l->v};
    }
    for (i = 1; i < n; i++) {   /* by step, the motion before the locks, then by value */
        const KAutoRow s = out[i];
        const int sl = s.mode == K_AUTO_LOCK;
        for (j = i; j > 0; j--) {
            const KAutoRow *p = &out[j - 1];
            const int pl = p->mode == K_AUTO_LOCK;
            if (p->at < s.at || (p->at == s.at && pl < sl) || (p->at == s.at && pl == sl && p->k <= s.k)) break;
            out[j] = out[j - 1];
        }
        out[j] = s;
    }
    return n;
}

int k_auto_mode(KApp *a, int t, const KAutoRow *row, int mode)
{
    int i;
    if (!a || !row || t < 0 || t >= K_TRACKS || mode < K_AUTO_HOLD || mode > K_AUTO_SMOOTH) return 0;
    if (mode == row->mode) return 1;
    if (row->mode != K_AUTO_LOCK && mode != K_AUTO_LOCK) {   /* hold <-> smooth: the flag */
        if (row->idx >= a->n_motion) return 0;
        if (mode == K_AUTO_SMOOTH) a->motion[row->idx].lane |= K_MOTION_SMOOTH;
        else a->motion[row->idx].lane &= (uint8_t)~K_MOTION_SMOOTH;
        a->motion_gen++;
        return 1;
    }
    if (mode == K_AUTO_LOCK) {   /* a motion event to a lock of its step */
        k_lock_set(a, t, row->at, row->lane, row->k, row->v);   /* (0 also when that lock was already there with this value) */
        if (k_lock_find(a, t, row->at, row->lane, row->k) < 0) return 0;
        i = k_motion_find(a, t, row->at, row->lane, row->k);
        if (i >= 0) k_motion_del(a, i);
        return 1;
    }
    if (!k_motion_set(a, t, row->at, row->lane, row->k, row->v)) return 0;   /* a lock to a motion event */
    i = k_motion_find(a, t, row->at, row->lane, row->k);
    if (i >= 0 && mode == K_AUTO_SMOOTH) a->motion[i].lane |= K_MOTION_SMOOTH;
    k_lock_clear(a, t, row->at, row->lane, row->k);
    return 1;
}

void k_motion_clear(KApp *a, int t, int pat)
{
    int i;
    if (!a || t < 0 || t >= K_TRACKS) return;
    for (i = a->n_motion - 1; i >= 0; i--)
        if (a->motion[i].track == t && (a->motion[i].at >> 4) == (pat & 3)) k_motion_del(a, i);
}

void k_motion_snap(KApp *a)
{
    int t;
    if (!a || a->motion_snap) return;
    for (t = 0; t < K_TRACKS; t++) {
        memcpy(a->motion_keep_snd[t], a->params[t][K_PAGE_SOUND], sizeof a->motion_keep_snd[t]);
        memcpy(a->motion_keep_ed[t], a->params[t][K_PAGE_EDIT], sizeof a->motion_keep_ed[t]);
        a->motion_keep_mix[t][0] = a->params[t][K_PAGE_MIXER][0];
        a->motion_keep_mix[t][1] = a->params[t][K_PAGE_MIXER][1];
        memcpy(a->motion_keep_lane[t], a->lane_p[t], sizeof a->motion_keep_lane[t]);
        memcpy(a->motion_keep_plug[t], a->plug_lane[t], sizeof a->motion_keep_plug[t]);
    }
    a->motion_snap = 1;
}

void k_motion_restore(KApp *a)
{
    int t;
    if (!a || !a->motion_snap) return;
    for (t = 0; t < K_TRACKS; t++) {
        memcpy(a->params[t][K_PAGE_SOUND], a->motion_keep_snd[t], sizeof a->motion_keep_snd[t]);
        memcpy(a->params[t][K_PAGE_EDIT], a->motion_keep_ed[t], sizeof a->motion_keep_ed[t]);
        a->params[t][K_PAGE_MIXER][0] = a->motion_keep_mix[t][0];
        a->params[t][K_PAGE_MIXER][1] = a->motion_keep_mix[t][1];
        memcpy(a->lane_p[t], a->motion_keep_lane[t], sizeof a->motion_keep_lane[t]);
        memcpy(a->plug_lane[t], a->motion_keep_plug[t], sizeof a->motion_keep_plug[t]);
    }
    a->motion_snap = 0;
}

void k_motion_record(KApp *a, KPage page, int i)
{
    int lane = 0, k = 0, v, at;
    if (!a || !a->recording || !a->playing || a->step < 0 || a->count_in) return;
    if (!k_motion_key(a, page, i, &lane, &k)) return;
    at = (a->pattern[a->track] & 3) << 4 | (a->step & 15);
    v = k_motion_base(a, a->track, lane, k);
    k_motion_set(a, a->track, at, lane, k, v);
}
