/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#ifndef KREISEL_ENGINE_NAMES_H
#define KREISEL_ENGINE_NAMES_H
/* The built-in engines' names as shown (the engine's bar, HOME, the mixer, PRESETS, a preset's default name): one place, by each
 * engine's id. A name is only what the screen says: songs, presets and the skins know an engine by its id (K_UID), never by
 * its name, so renaming one here breaks nothing saved. tools/gen_engines.py reads this file for the tables it writes
 * (src/engines_data.c: run it again after a change); each eng_*.c names its DSP by the same macro.
 * (2026-11-07: the owner is renaming them; so far ANALOG is RETRO and FM2 is DIGITAL.) */
#define K_ENGINE_NAME_KANL "RETRO"
#define K_ENGINE_NAME_KPHS "PHASE"
#define K_ENGINE_NAME_KTRI "TRIO"
#define K_ENGINE_NAME_KLOF "LOFI"
#define K_ENGINE_NAME_KOGN "ORGAN"
#define K_ENGINE_NAME_KENS "ENSEMBLE"
#define K_ENGINE_NAME_KVEC "VECTOR"
#define K_ENGINE_NAME_KFM2 "DIGITAL"
#define K_ENGINE_NAME_DRUM "DRUM"
#endif
