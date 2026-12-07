/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The M5Stack CoreS3's side (cores3_hw.c, ESP-IDF), kept in its own file so that the Kreisel layer (cores3_main.c) sees
 * none of the board's registers. Ported from Felucca-Stack/main/cores3_hw.h, the author's own code (relicensed MPL-2.0
 * for Kreisel): two touches read instead of one, and the power key. */
#ifndef CORES3_HW_H
#define CORES3_HW_H
#include <stdint.h>

#define HW_LCD_W 320u
#define HW_LCD_H 240u

void hw_init(void);                                   /* I2C, AXP2101, AW9523B, the LCD on and cleared */
void hw_lcd_window(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1);
void hw_lcd_pixels(const void *p, uint32_t bytes);    /* RGB565, high byte first, into the window (p: DMA-capable) */
void hw_lcd_fill(uint32_t n, uint16_t c);             /* n pixels of c (native RGB565) into the window */
void hw_lcd_cmd(uint8_t c);
void hw_audio_init(uint32_t fs);                      /* I2S to the AW88298 */
void hw_audio_write(const int16_t *lr, uint32_t frames);   /* blocks while the DMA is full: it paces the audio */
uint32_t hw_amp_status(void);                         /* AW88298: ID << 16 | SYSST */
typedef struct { uint32_t n, x[2], y[2]; } HwTouch;
int hw_touch(HwTouch *t);                             /* FT6336U: 0 read (t->n touches, 0..2, their places), else an error */
int hw_power_key(void);                               /* AXP2101: 1 a short press since the last call, 2 a long one, 0 none */
uint32_t hw_us(void);                                 /* wraps after 71 minutes: for spans */
uint32_t hw_ms(void);                                 /* since boot (49 days) */
void hw_delay_ms(uint32_t ms);
void hw_lock(void);                                   /* recursive: the audio's state, between the UI and the audio */
void hw_unlock(void);
void hw_start(void (*ui)(void), void (*audio)(void)); /* the UI on core 0, the audio on core 1 */

#endif
