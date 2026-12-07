/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#ifndef KREISEL_DRAW_H
#define KREISEL_DRAW_H
#include <stddef.h>
#include "kreisel.h"
#include "theme.h"
#include "gfx.h"

/* A profile is what a device gives the UI: its screen, and the kinds of input it has (a note for now: the UI does not
 * change with them yet). knobs: how many rotary knobs. shown: how many parameter cards it shows at once (its knobs when
 * it has them; else what its width holds). */
/* The input adapters follow these: a device is only given the controls it has. KEYS: a music key bed; KEYBOARD: a text
 * keyboard (arrows, Enter); PAD: a D-pad and buttons; TOUCH: a touch screen or a pointer on it. */
enum { K_IN_KNOBS = 1, K_IN_KEYS = 2, K_IN_PAD = 4, K_IN_TOUCH = 8, K_IN_KEYBOARD = 16 };
typedef struct {
    const char *name;
    int w, h;                 /* the logical size, when the profile is a fixture with no physical screen */
    unsigned input;
    int knobs, shown;
    int px_w, px_h; float diag;   /* a real screen: its pixels and its diagonal in inches; the logical size is then in dp */
    unsigned char font;       /* K_FONT_*: how its text is drawn (ui_draw_init sets it) */
} KProfile;
enum { K_FONT_VECTOR, K_FONT_BITMAP };   /* outlines filled at any size (a device with a fast FPU); the baked bitmaps (the FM-1) */
const char *ui_param_name(KPage page, int index);
int ui_param_icon(KPage page, int index);   /* the icon of a page item (a GIcon), or -1: after Felucca 2.0, by what the item is */
const char *ui_item_name(const KApp *a, KPage page, int i);   /* what a card says: a page's own label, or by the effect in an insert */
int ui_item_icon(const KApp *a, KPage page, int i);
int ui_item_value(const KApp *a, KPage page, int i, char *b, size_t n, const char **unit);   /* the value as text; 0: not a number */
int ui_param_track(KPage page, int index);   /* the track a page item is for (1..), or 0: the mixer items run across the tracks */
typedef enum { K_TIER_S, K_TIER_M, K_TIER_L } KTier;   /* small: 240 to 400 dp wide; medium: about 500 to 700; large: 850 up */
const KProfile *k_profile_find(const char *name);     /* NULL if unknown */
unsigned k_profile_layout(const KProfile *p);          /* how its screen joins pages (K_LAY_*, for k_set_layout): wide ones pair ENV 1 and 2 */
const KProfile *k_profile_default(void);
int k_profile_count(void);
const KProfile *k_profile_at(int i);
/* The size the UI is laid out in: dp, where 1 dp is a pixel at 160 ppi (scale = ppi / 160). A fixture with no diagonal
 * is already in dp. */
void k_profile_size(const KProfile *profile, int *w, int *h);
float k_profile_scale(const KProfile *profile);       /* real pixels per dp; 1 for a fixture */
KTier k_profile_tier(const KProfile *profile);
/* Whether the screen shows a focus cursor: only a device with a D-pad, a keyboard or a touch screen moves one. A device
 * of knobs and keys (the FM-1) edits what a knob or a key is set to, so it has none; a menu fills its selected row. */
int k_profile_cursor(const KProfile *profile);

/* How the screen moves, for tuning by hand: how long a touched card takes to open and to shut, and how long it stays. */
typedef struct { float open_ms, close_ms; unsigned hold_ms; } KFeel;
KFeel *ui_feel(void);

typedef struct { float x,y,w,h; int initialized; } KCursorVisual;
int ui_draw_init(const KProfile *profile, KThemeId theme);
void ui_draw_set_theme(KThemeId theme);
KThemeId ui_draw_theme(void);
/* draws the screen into the canvas; the platform shows it. now_ms is the platform's clock (the same one it gives the
 * core). Returns 1 while something is moving or waiting on the clock (the cursor gliding, a toast, a held page button):
 * the platform then redraws at once, else it can wait for input. */
int ui_draw(KApp *app, KCursorVisual *cursor, uint32_t now_ms);   /* 0 still; 1 moving (draw again at once); 2 a slow animation (again within ~100 ms) */
/* a platform may time the frame's parts: called at 0 (the start: the platform's own), 1 the ground drawn, 2 the header, 3 the page,
 * 4 its cards; 0 (none) by default */
extern void (*ui_mark)(int section);
const GCanvas *ui_draw_canvas(void);                  /* the last frame: 0xAARRGGBB, w x h of the profile */
void ui_draw_shutdown(void);
int ui_hit_header(int x, int y);                     /* the page name: opens the page menu */
int ui_hit_meter(int x, int y);                      /* the output's meter in the header: slid along, MASTER (ui_touch) */
int ui_hit_menu_index(const KApp *app, int x, int y);
void ui_tap(KApp *app, int x, int y, uint32_t ms);
void ui_touch(KApp *app, int phase, int x, int y, uint32_t ms);   /* 0 down (a tap), 1 moved (a value under it slides), 2 up */       /* a tap on the screen: overlays, the header, a focus target (every platform) */
#endif
