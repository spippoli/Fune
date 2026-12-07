/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* An outside plugin as a desktop host loads it: FM2 (plugins/fm2) from build/plugins. It registers after the built-in engines,
 * a track can take it and it sounds; a song names it by its id, and a host without it keeps the track as NO PLUGIN (a sine). */
#include "kreisel.h"
#include "kreisel_audio.h"
#include "kreisel_plugin.h"
#include "kreisel_plugin_load.h"
#include "kreisel_song.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static double play(KApp *g)   /* a chord on track 1 for a fifth of a second: its energy */
{
    static KAudio a;
    static float buf[2 * 4096];
    double sum = 0;
    int n;
    size_t i;
    k_audio_init(&a, 44100);
    k_audio_sync(&a, g);
    k_audio_note(&a, 0, 60, 100, 1);
    k_audio_note(&a, 0, 67, 100, 1);
    for (n = 0; n < 2; n++) {
        k_audio_render(&a, buf, 4096);
        for (i = 0; i < 8192; i++) { assert(fabsf(buf[i]) <= 1.f); sum += (double)buf[i] * buf[i]; }
    }
    return sum;
}

int main(void)
{
    static const KDeviceCaps desk = {44100u, 1u << 20, 2000u, K_AUDIO_VOICES, K_NEED_FLOAT};
    static uint8_t song[4096];
    KApp g;
    int fm, i;
    size_t n;
    double e_fm, e_sine;
    k_plugin_set_caps(&desk);
    assert(k_plugin_load_dir("/nonexistent") == 0);
    assert(k_plugin_load_dir(KREISEL_PLUGIN_DIR) == 1);
    fm = k_engine_find(K_UID('k', 'f', 'm', '2'));
    assert(fm == K_ENGINE_COUNT && k_engine_count() == K_ENGINE_COUNT + 1 && k_plugin_at(fm)->kind == K_PLUG_SYNTH);
    assert(!k_engine_at(fm)->drum && k_engine_at(fm)->nparams == 11 && k_engine_at(fm)->page2 == 7);

    k_init(&g);   /* a track takes it at its defaults, and it sounds */
    g.sound[0] = fm;
    for (i = 0; i < k_engine_at(fm)->nparams; i++) g.params[0][K_PAGE_SOUND][4 + i] = k_engine_at(fm)->edit[i].def;
    e_fm = play(&g);
    assert(e_fm > 1e-3);
    n = k_song_save(&g, song, sizeof song);   /* the song names it by its id */
    assert(n > 0);

    k_plugin_reset();   /* a host without it: the track is kept, says NO PLUGIN, plays a sine */
    {
        KApp h;
        k_init(&h);
        assert(k_song_load(&h, song, n) == 0 && k_track_missing(&h, 0));
        e_sine = play(&h);
        assert(e_sine > 1e-3 && fabs(e_sine - e_fm) > 1e-4);
        assert(k_plugin_load_dir(KREISEL_PLUGIN_DIR) == 1);   /* installed again: the same song finds it */
        k_init(&h);
        assert(k_song_load(&h, song, n) == 0 && !k_track_missing(&h, 0) && h.sound[0] == k_engine_find(K_UID('k', 'f', 'm', '2')));
    }
    printf("plugin: FM2 loaded, energy %.4f (a sine without it %.4f)\nkreisel plugin test: OK\n", e_fm, e_sine);
    return 0;
}
