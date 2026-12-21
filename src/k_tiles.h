/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* K13: the built-in engines' faces on a TRACKS tile (src/engine_tiles.c), KEngine.tile's. */
#ifndef K_TILES_H
#define K_TILES_H
#include <stdint.h>
struct KDraw;
void k_tile_retro(const struct KDraw *g, const int16_t *v, int n, int level);
void k_tile_phase(const struct KDraw *g, const int16_t *v, int n, int level);
void k_tile_trio(const struct KDraw *g, const int16_t *v, int n, int level);
void k_tile_lofi(const struct KDraw *g, const int16_t *v, int n, int level);
void k_tile_organ(const struct KDraw *g, const int16_t *v, int n, int level);
void k_tile_fm2(const struct KDraw *g, const int16_t *v, int n, int level);
void k_tile_fm6(const struct KDraw *g, const int16_t *v, int n, int level);
void k_tile_formant(const struct KDraw *g, const int16_t *v, int n, int level);
#endif
