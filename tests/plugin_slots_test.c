/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The synth plugins' slots, as a device's target file gives them (K_PLUGIN_SLOTS: kreisel_engine.h). Built twice (CMakeLists.txt):
 * as the desktop (16, the Sampler, Granular and SF2 in three of them when K_WITH_SAMPLES) and with the FM-1's count from
 * platforms/targets/fm1.toml (12). Either way every slot takes a plugin and the next is refused; on the desktop more than eight
 * outside plugins load beside the Sampler's three (the Zero's six: FLAT FM2 Acid Ensemble EPNO Mini, 2026-11-25). */
#include <assert.h>
#include <stdio.h>
#include "kreisel.h"
#include "kreisel_plugin.h"
#include "kreisel_audio.h"

#ifndef EXPECT_SLOTS
#error "EXPECT_SLOTS: the count the build's target gives"
#endif

int main(void)
{
    static KEngine more[K_PLUGIN_SLOTS + 1];
    static const int dummy_dsp = 0;   /* (the core never looks inside a DSP) */
    int i, host = 0, outside = 0, r;
    _Static_assert(K_PLUGIN_SLOTS == EXPECT_SLOTS, "the slots as the target file says");
    _Static_assert(sizeof(((KApp *)0)->eng_mem[0]) / sizeof(((KApp *)0)->eng_mem[0][0]) == K_ENGINE_MAX, "a track keeps every engine's values");
    k_plugin_reset();
#if K_WITH_SAMPLES   /* the desktop's own engines first, as the platform registers them (platforms/sdl/sampler.c) */
    assert(k_plugin_register_host(&K_SAMPLER_PLUGIN) >= 0);
    assert(k_plugin_register_host(&K_GRANULAR_PLUGIN) >= 0);
    assert(k_plugin_register_host(&K_SF2_PLUGIN) >= 0);
    host = 3;
#endif
    for (i = 0; i <= K_PLUGIN_SLOTS; i++) {
        KPlugin p = {sizeof(KPlugin), K_PLUGIN_ABI, 1, K_PLUG_SYNTH, &more[i], &dummy_dsp};
        more[i] = K_ENGINE[0];
        more[i].uid = K_UID('s', 'l', (char)('a' + i / 26), (char)('a' + i % 26));
        r = k_plugin_register(&p);
        if (host + i < K_PLUGIN_SLOTS) { assert(r == K_ENGINE_COUNT + host + i); outside++; }
        else assert(r == K_PLUG_E_FULL);
    }
    assert(k_plugin_count() == K_ENGINE_MAX);
#if K_WITH_SAMPLES
    assert(outside > 8);   /* (the Zero's six and more, beside the Sampler's three) */
#endif
    {   /* every engine, the last plugin's too, keeps a track's values across a switch (KApp.eng_mem, eng_mem_set's bits) */
        KApp a;
        k_init(&a);
        k_track_engine(&a, 0, 0); a.eng_mem_set[0] = 0;   /* (from the first engine, nothing kept yet) */
        for (i = 1; i < k_engine_count(); i++) k_track_engine(&a, 0, i);
        assert(a.sound[0] == K_ENGINE_MAX - 1);
        assert(a.eng_mem_set[0] == (uint32_t)((1ull << (K_ENGINE_MAX - 1)) - 1u));   /* (each engine left: its bit) */
        k_track_engine(&a, 0, 0);
        assert(a.eng_mem_set[0] >> (K_ENGINE_MAX - 1) & 1u);
    }
    k_plugin_reset();
    printf("plugin slots: %d (%d the host's, %d outside), the next refused\n", K_PLUGIN_SLOTS, host, outside);
    return 0;
}
