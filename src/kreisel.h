/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#ifndef KREISEL_H
#define KREISEL_H

#include <stdint.h>
#include "kreisel_engine.h"

#ifndef K_TRACKS
#define K_TRACKS 4           /* tracks: a platform's own (platforms/platforms.toml, -DK_TRACKS=N), 1..8 (mute and solo are bits of a byte) */
#endif
#if K_TRACKS < 1 || K_TRACKS > 8
#error "K_TRACKS is 1..8"
#endif
#define K_STEPS 16
/* HOME's items: the track in hand's four macros, then LEVEL of every track, PAN of every track, the colour of every track */
#define K_NOTE_Q 64          /* the live notes' queue (a power of two): a note-off is never dropped from it (63 held: the 27 keys and MIDI) */
#define K_ROLL_NOTES 64      /* the notes a synth track holds, its four patterns together (a song slot on the FM-1 is one 4 KB sector) */
typedef struct { uint8_t at, len, note, vel; } KNote;   /* at: pattern << 4 | step; len 1..16 steps, 0 an empty slot; note, vel MIDI */
#define K_HOME_ITEMS (4 + 3 * K_TRACKS)
#define K_HOME_COLOR0 (4 + 2 * K_TRACKS)   /* the first colour item */
#define K_HOME_TRACK(i) (((i) - 4) % K_TRACKS)   /* the track of an item past the macros */
#define K_SCENES 8
#define K_MAX_PARAMS 24      /* the most parameters a page can have; all are saved, a device shows some of them */
/* the Switch's SOUND (K_LAY_SYNTH_ALL) holds the engine and then ENV 1's page (with ENV 2 paired: 16) and the LFO's (9): at most
 * K_SYNTH_ALL_MOD more (k_synth_all_sub) */
#define K_SYNTH_ALL_MOD 25
#define K_ITEM_SLOTS_A (K_HOME_ITEMS > K_MAX_PARAMS ? K_HOME_ITEMS : K_MAX_PARAMS)
#define K_ITEM_SLOTS (K_ITEM_SLOTS_A > K_ENGINE_PARAMS + K_SYNTH_ALL_MOD ? K_ITEM_SLOTS_A : K_ENGINE_PARAMS + K_SYNTH_ALL_MOD)   /* a page's items at most */
_Static_assert(K_ITEM_SLOTS <= 64, "KApp.touched is a bit an item");
#define K_DEFAULT_SHOWN 4
#define K_FX_TYPES 16        /* NONE plus 15 built-in effects; legacy ids 1..4 preserved */
#define K_FX_SLOTS 2
#define K_FX_EXTRA_PER_SLOT 8    /* extra parameters after the original TYPE / P0 / P1 / MIX */
#define K_FX_ITEMS (8 + K_FX_SLOTS * K_FX_EXTRA_PER_SLOT) /* 24 stored values per track */
static inline int k_fx_store_param(int slot, int param)
{
    return param < 2 ? slot * 4 + 1 + param : 8 + slot * K_FX_EXTRA_PER_SLOT + param - 2;
}
#define K_MAX_FOCUS 176       /* a drum page: 10 lanes of 16 steps, and the cards */
#define K_LANES 8
#define K_NAME_LEN 10         /* a song's or a preset's name: A-Z 0-9 space - . */
#define K_LANE_ENV 5          /* lane_p: where a lane's ENV values start (ATK PDEP PTIM CLIK) */
#define K_LANE_PAN 9          /* lane_p: its PAN, 0 left .. 50 centre .. 100 right */
#define K_LANE_VALS 10        /* lane_p: the values a lane keeps */
#define K_DRUM_PIECES 35     /* the pieces a drum lane can pick (drum_kreisel.c DP[], the DRUM engine's PIECE names): 31 recipes, 3 samples, TP ZP */
#define K_PALETTE 8          /* the colours a track can take (HOME: TRACK COLOR): the owner's table */

typedef enum {
    K_PAGE_HOME,   /* the four tracks, 2 x 2 */
    K_PAGE_STEP, K_PAGE_DRUM, K_PAGE_ROLL, K_PAGE_SONG, K_PAGE_SOUND,   /* SEQ: STEP the steps of a track, DRUM the lanes of a drum track, ROLL the notes of a track on a piano roll */
    K_PAGE_ENV1, K_PAGE_ENV2, K_PAGE_ENV_DEST, K_PAGE_FX,
    K_PAGE_MIXER, K_PAGE_BUS1, K_PAGE_BUS2,   /* GLO: the mixer and the two effect buses */
    K_PAGE_LFO, K_PAGE_ARP, K_PAGE_SCL, K_PAGE_CLOCK,   /* after Felucca 2.0: the LFO, the arp, the scale, the clock */
    K_PAGE_TRACKS,   /* the tracks one above the other, as a DAW shows them (from the page menu); HOME shows them 2 x 2 */
    K_PAGE_EDIT,     /* the engine's second half (edit[page2 ..]: ANALOG's filter), on the EDIT button; SOUND has the first */
    K_PAGE_COUNT
} KPage;
#define K_IS_HOME(p) ((p) == K_PAGE_HOME || (p) == K_PAGE_TRACKS)   /* the two views of the tracks: the same cards (levels, pans, colours) */

typedef enum {
    K_GROUP_PATTERN, K_GROUP_GLO, K_GROUP_SOUND, K_GROUP_ENV, K_GROUP_FX, K_GROUP_EDIT, K_GROUP_LFO, K_GROUP_ARP,
    K_GROUP_ALL, K_GROUP_COUNT
} KPageGroup;

typedef enum {
    K_NODE_TRACK, K_NODE_STEP, K_NODE_SCENE, K_NODE_PARAM, K_NODE_SOUND
} KNodeKind;

/* The balloon: what a control just changed, shown over the tempo in the header for a moment (MASTER with its gauge, the octave, the
 * preset, the page). It dissolves in, holds while it is refreshed, and dissolves out. All the timing is here, on one clock the caller
 * gives; the UI only asks how visible it is and what it is. The same kind again while it still shows only holds on (turning a knob
 * does not make it blink or move). */
typedef enum { K_BALLOON_NONE, K_BALLOON_MASTER, K_BALLOON_OCTAVE, K_BALLOON_PRESET, K_BALLOON_PAGE, K_BALLOON_SAVED, K_BALLOON_SAVE_FAIL, K_BALLOON_MISSING, K_BALLOON_HINT, K_BALLOON_NO_PRESET,
               K_BALLOON_LOADED, K_BALLOON_ERASED, K_BALLOON_NAMED, K_BALLOON_STOP, K_BALLOON_DIRTY, K_BALLOON_TRACKS } KBalloonKind;   /* DIRTY: PRESETS refused once (the preset in hand changed): it shakes, a second turn discards; TRACKS: a song of more tracks than here */   /* (SAVE: a slot loaded, erased, renamed; STOP TO SAVE) */   /* HINT: what a control does on the page (SYNTH: ALGORITHM moves the row) */   /* MISSING: a song loaded names a plugin not here */
/* the settings' rows (k_setting_name; HOME held opens them) */
enum { K_SET_LEDS, K_SET_ANIM, K_SET_SCREEN_OFF, K_SET_HELP, K_SET_RESTORE, K_SET_CLEAR, K_SET_ABOUT, K_SETTINGS };
#define K_BALLOON_HOLD_MS 1500u
#define K_BALLOON_OUT_MS 250u
typedef struct { int kind; uint32_t in_ms, held_ms, step_ms; int8_t dir; } KBalloon;   /* step_ms, dir: PRESETS' last detent and its way (the name slides in from that side) */
void k_balloon_show(KBalloon *b, KBalloonKind kind, uint32_t now_ms);
int k_balloon_alpha(const KBalloon *b, uint32_t now_ms);    /* 0 (gone) .. 255 (fully there) */
int k_balloon_active(const KBalloon *b, uint32_t now_ms);   /* still to be drawn, or fading: the platform keeps drawing */

typedef struct { int x, y, w, h; } KRect;
typedef struct { KNodeKind kind; int index; KRect bounds; } KFocusNode;

typedef enum {
    K_ACT_FOCUS_NEXT, K_ACT_FOCUS_PREV,
    K_ACT_UP, K_ACT_DOWN, K_ACT_LEFT, K_ACT_RIGHT,
    K_ACT_ACCEPT, K_ACT_BACK, K_ACT_PLAY,
    K_ACT_TRACK_DELTA, K_ACT_VALUE_DELTA,
    K_ACT_PARAM_DELTA,      /* a: the k-th VISIBLE parameter (a knob's position), b: delta. Not the parameter's own number. */
    K_ACT_PAGE_GROUP_DOWN, K_ACT_PAGE_GROUP_UP,
    K_ACT_PAGE_MENU, K_ACT_POINTER,
    K_ACT_SOUND_DELTA,      /* a: steps through the track's sound. */
    K_ACT_MASTER_DELTA,     /* a: output level. */
    K_ACT_OCTAVE_DELTA,     /* a: octave. */
    K_ACT_STEP_TOGGLE,      /* a: toggle step a of the current pattern (a key bed, where there is one). */
    K_ACT_SAVE,             /* SAVE: confirms in a menu; elsewhere opens the SAVE overlay (kreisel_save.h), and turns its side */
    K_ACT_REC,              /* Toggle recording (a red mark in the header; nothing is recorded yet). */
    K_ACT_LANE_SELECT,      /* a: the lane in hand on a DRUM page (a black key). */
    K_ACT_KEY,              /* a: a key of the bed (0..15 the white keys, 16..26 the black ones, left to right), b: 1 down, 0 up. What it does
                             * depends on the page: STEP and DRUM, the steps and the lanes; ROLL, a note (step entry). */
    K_ACT_HOME_DOWN,        /* the HOME button down: a short press is BACK (on release), held 500 ms it opens the settings */
    K_ACT_HOME_UP,
    K_ACT_SETTINGS,         /* open / close the settings (a platform with no HOME button to hold) */
    K_ACT_SELECT_DELTA,     /* a: the SELECT encoder (the FM-1's): the cursor (rows, steps, lanes, menus); with HOME held, the track */
    K_ACT_TYPE_DELTA        /* a: the ALGORITHM encoder (the FM-1's): the engine (SOUND, EDIT, ENV, LFO) or the effect in hand (FX) */
} KActionType;

typedef struct {
    KActionType type;
    int a, b;              /* Group/parameter and delta, or pointer x/y. */
    uint32_t time_ms;       /* Event clock, injected by the platform. */
} KAction;

typedef struct { uint8_t track, note, vel; } KNoteEv;   /* a live note for the sound: vel 0 = off */
/* The external clock follower's state (src/kreisel_clock.c). */
typedef struct {
    uint32_t pulses;        /* clocks since the last Start (a Continue picks up on the next step boundary) */
    uint32_t pend;          /* accepted clocks the platform has not yet handed to the audio (k_clock_take) */
    uint32_t gen;           /* counts Start and Continue, so the audio can tell a restart while playing */
    uint32_t last_ms;       /* when the last clock came (while playing) */
    uint32_t n, ts[24];     /* the tempo window: clocks seen and the times of the last 24 */
    uint8_t seen, cont;     /* seen: a clock since Start; cont: the last transport start was a Continue */
} KClock;

typedef struct {
    KPage page;
    int playing;
    int recording;
    int swing, clock_src;   /* the clock page: the swing (0..100) and where the clock comes from (INT USB TRS) */
    int step;               /* the 16th being played, 0..15, -1 when stopped (counted from play_ms at the tempo). */
    int last_idx;           /* how many 16ths have been counted since play (-1: none yet) */
    uint32_t hit_ms[K_TRACKS];   /* when a track last sounded a step, and how hard: what the level meter shows until there is audio */
    uint8_t hit_v[K_TRACKS];
    int beat;               /* 0..3 while playing (the beat in the bar, from k_tick), -1 when stopped. */
    uint32_t play_ms;
    uint32_t clock_ms;      /* the last time the platform gave (an action or a tick). */
    int bpm;
    int track;
    int pattern[K_TRACKS];
    uint16_t steps[K_TRACKS][4];
    KNote roll[K_TRACKS][K_ROLL_NOTES];  /* a synth track's notes, its four patterns' together (KNote.at); steps[t][p] says which steps
                                          * of pattern p have one: the k_roll_* functions keep it */
    int rsel[K_TRACKS];                  /* ROLL: the note in hand (a slot of roll[t]), -1 none (the step in hand is empty) */
    int rnote[K_TRACKS], rlen[K_TRACKS], rvel[K_TRACKS];   /* its NOTE, LEN, VEL as ROLL's knobs turn them (the next note's when none) */
    int cur[K_TRACKS];                   /* the step the STEP and ROLL pages edit */
    uint32_t keys_down;                  /* bit id: the key (as K_ACT_KEY numbers it) is down */
    uint8_t key_note[27];                /* the note each down key started (its release stops that one, whatever the octave is by then) */
    uint8_t key_track[27];               /* the track each down key played (its release goes there, whatever track is in hand by then) */
    uint8_t midi_on[128];                /* a MIDI note sounding: 1 + the track it went to (0: none), and midi_lane what it pushed there */
    uint8_t midi_lane[128];
    KNoteEv note_q[K_NOTE_Q];            /* live notes for the sound: keys and MIDI in, taken by the platform (k_take_note) */
    uint8_t note_r, note_w;
    int tcolor[K_TRACKS];                /* each track's colour: an index into the palette */
    uint8_t mute, solo;                  /* bit t: track t is muted / soloed (HOME: M and S; any solo silences the unsoloed tracks) */
    int entry_open;                      /* ROLL step entry: a key has written the step in hand, and the cursor moves on when all are up */
    uint16_t lane_on[K_TRACKS][K_LANES]; /* a drum track: the steps of each lane */
    int cur_lane[K_TRACKS];
    int lane_p[K_TRACKS][K_LANES][K_LANE_VALS];   /* a drum lane: its piece, tune, tone, decay, level, then attack, pitch depth, pitch
                                          * time, click (K_LANE_ENV), then its pan (K_LANE_PAN) */
    uint8_t song[K_SCENES][K_TRACKS];
    int sound[K_TRACKS];
    int16_t eng_mem[K_TRACKS][K_ENGINE_COUNT + 8][K_ENGINE_PARAMS];   /* each engine's values as the track last had them: a switch of engine
                                                         * keeps them, and switching back brings that sound back (not saved in a
                                                         * song: only the engine in use is). (+ 8: the plugin slots, K_PLUGIN_SLOTS) */
    uint32_t eng_mem_set[K_TRACKS];                     /* bit e: engine e has values kept for the track */
    struct {                /* a track whose saved engine is not here (a plugin missing), as a DAW keeps one: its id, version and values
                             * untouched, written back on a save; the track plays silent and says NO PLUGIN. uid 0: none missing. */
        uint32_t uid;
        uint8_t version, n;
        uint8_t raw[K_ENGINE_PARAMS][3];  /* the values as saved: parameter id (2 bytes), value (biased) */
    } missing[K_TRACKS];
    int params[K_TRACKS][K_PAGE_COUNT][K_MAX_PARAMS];
    KFocusNode focus[K_MAX_FOCUS];
    int focus_count;
    int focused;
    int battery;            /* -1: none (a desktop); 0..4: the level the platform reports. */
    int charging;
    uint8_t arp_hist[K_TRACKS][8];   /* the arp's last eight notes on each track (pitches), the newest at arp_n - 1 (mod 8): the ARP page */
    uint8_t arp_n[K_TRACKS];
    uint32_t arp_ms[K_TRACKS];     /* when its last one played (the key lit, the bar glowing) */
    uint8_t out_lv[2];      /* the output's level, left and right, 0 (-48 dB or less) .. 100 (0 dB, the ceiling): the header's meter */
    uint32_t out_ms;        /* when it was last set (its fall) */
    int shown;              /* parameter cards a device shows at once: its knobs, or what its width holds. */
    int win;                /* the first parameter of that window; it slides with the focus. */
    unsigned lay;           /* K_LAY_*: how the device's screen joins pages (k_set_layout) */
    uint64_t touched;       /* bit i: parameter i was touched or turned, at touch_ms[i]; knobs turn together, so several cards open. */
    uint32_t touch_ms[K_ITEM_SLOTS];
    int menu_open;
    int menu_is_hold;
    int menu_changed;
    KPageGroup menu_group;
    int menu_selected;
    int menu_cols;          /* the page menu drawn as tiles, this many across (the UI sets it; 0 or 1: a list): up / down move a row of them */
    uint32_t act_n;         /* actions dispatched so far (the UI tells a pad's from its own touches: the cursor hides under a finger) */
    int master;             /* Output level 0..100. */
    int octave;             /* -3..3. */
    KBalloon balloon;       /* what changed last, over the tempo in the header, briefly */
    KBalloon hint;          /* the hint on its own (K_BALLOON_HINT): a drum track arrived at, its black keys pick the lane (beside the balloon) */
    int group_held;         /* -1 when none. */
    uint8_t group_combo;    /* the held page key was used with a key of the bed (GLO + black key: mute/solo); its release does nothing */
    uint8_t home_held, home_fired;   /* HOME down (K_ACT_HOME_DOWN), and its hold has been used (the settings; SELECT turned the track) */
    int8_t preset_slot[K_TRACKS];   /* the user preset a track's sound came from (PRESETS steps on from it), -1 none */
    int8_t factory[K_TRACKS];       /* or the factory preset of its engine (presets_factory.c), -1 none */
    char preset_name[K_TRACKS][K_NAME_LEN + 1];   /* its name (the header shows it), "" none */
    uint32_t home_since;
    uint8_t settings_open;  /* the settings (HOME held), after Felucca's MENU > SYSTEM: a list of rows, a value each */
    int settings_sel;
    uint8_t set_v[K_SETTINGS];   /* the settings' values (an index into each row's list) */
    uint8_t set_pending;         /* a setting changed: kept (k_settings_save) once the settings close and the transport stops */
    uint32_t set_try_ms;                 /* when the settings were last written (a failed write: tried again 2 s later) */
    uint8_t set_ask;             /* CLEAR ALL turned once: once more clears, anything else lets it go */
    char song_name[K_NAME_LEN + 1];   /* the song's name (saved with it); "" until it is named */
    uint8_t song_from;      /* 1 + the song slot it was loaded from or saved to; 0 none */
    uint8_t save_open;      /* the SAVE overlay (kreisel_save.h): 0 closed, 1 SONG, 2 SOUND */
    uint8_t preset_dirty[K_TRACKS];   /* the preset in hand (factory or user) changed since it was picked: its name shows a '*' */
    uint8_t save_ask;       /* SAVE on a synth page with a user preset in hand: "overwrite?" up; SAVE again writes it, any other control cancels */
    int8_t save_act;        /* the action a knob armed: K_SAVE_* */
    uint8_t save_sel[2];    /* the slot in hand on each side */
    uint8_t name_open;      /* the NAME screen: 0 closed, 1 for a SAVE, 2 a rename */
    uint8_t name_pos;
    char name_buf[K_NAME_LEN + 1];

    uint32_t held_since_ms;
    KClock clk;             /* the external clock follower (clock_src USB or TRS) */
} KApp;

void k_init(KApp *app);
/* External clock (kreisel_clock.c): the platform feeds MIDI realtime bytes; see kreisel_clock.h */

void k_dispatch(KApp *app, KAction action);
void k_tick(KApp *app, uint32_t time_ms);
void k_open_page(KApp *app, KPage page);
void k_set_battery(KApp *app, int level, int charging);   /* from the platform; level -1 hides it */
void k_arp_note(KApp *app, int track, int note, uint32_t ms);   /* from the platform: the arp just played `note` on `track` */
void k_set_out_peak(KApp *app, int left, int right, uint32_t ms);   /* from the platform: the output's peaks since the last call, 0..32767
                                                 * (32767 the ceiling); the meter rises at once and falls ~30 dB a second */
void k_set_shown(KApp *app, int n);        /* from the device's profile, after k_init */
/* How a screen joins pages, from the device's profile (after k_init). The pages stay what they are (their values, a song); a wide
 * screen shows two at once. K_LAY_ENV_PAIR: ENV 1 and ENV 2 side by side, as one page (ENV 1's): its items 0 .. 7 ENV 1's, 8 ..
 * 15 ENV 2's; its rows ENV 1's two, then ENV 2's two; ENV 2 opens it. */
#define K_LAY_ENV_PAIR 1u
#define K_LAY_SYNTH_ALL 4u /* a large screen with no knobs (the Switch): SOUND shows the whole engine, its EDIT half too, every
                           * control a target (no window of four, no cards) */
#define K_LAY_FX_ALGO 2u   /* the device turns the effect type with an encoder of its own (the FM-1's ALGORITHM): FX's rows are all
                            * parameters, P1 P2 P3 MIX, then P4 .. four a row; else TYPE P1 P2 MIX, then P3 .. */
void k_set_layout(KApp *app, unsigned lay);
int k_fx_item(const KApp *app, int item, int *slot, int *param); /* page index -> stored index; -1 TYPE, -2 MIX, -3 blank */
int k_page_tabs(const KApp *app, int *at);   /* the turns a page key gives the page in hand (its rows, its group's pages): the tabs beside the preset; 0: none */
int k_page_count(const KApp *app, KPage page);   /* the items a page has on this screen (k_param_count, or a pair's both) */
KPage k_item_page(const KApp *app, KPage page, int *index);   /* the page an item is of, its index there (a pair's ENV 2 items) */
int k_param_count(KPage page);             /* parameters the page has */
const KParamDesc *k_page_desc(KPage page);   /* the four descriptors of a ROLL, LFO, ARP, SCL or CLOCK page, else 0 */
KPage k_seq_page(const KApp *app);        /* the SEQ view of the selected track: DRUM for a drum engine, else STEP */
int k_is_drum(const KApp *app, int track);
int k_track_missing(const KApp *app, int track);
/* a page the track's engine does without (ORGAN, DRUM: no ENV 1, ENV 2, ENV DEST, LFO): shown as such, its knobs turn nothing */
int k_page_unused(const KApp *app, KPage page);   /* its engine is a plugin that is not here: silent, NO PLUGIN, its knobs still */
int k_step_on(const KApp *app, int track, int step);   /* the track sounds on that step (a note, or any lane) */
int k_track_audible(const KApp *app, int track);   /* not muted, and (if any track is soloed) soloed */
void k_init_released(KApp *app);   /* k_init, the notes still sounding let go (their note-offs queued again after the reset) */
int k_take_note(KApp *app, KNoteEv *out);          /* the next live note (keys, MIDI in) for the sound; 0 when there is none */
void k_note_in(KApp *app, int note, int vel);      /* a MIDI note in (vel 0 = off): sounds on the selected track; armed, it is written like a key */
void k_cc_in(KApp *app, int cc, int value);       /* a MIDI control change: CC 7 level, 10 pan, 16..19 the macros of the track in hand */
/* the piano roll of pattern p of track t: its notes (KApp.roll), steps[t][p] kept with them. add: a note (the same step and pitch
 * there already: that one, its length and velocity set); the slot, -1 when full. at: the note sounding at step s on pitch n (it
 * starts there or reaches over it), -1 none. set: moved and sized (clamped to the bar). clear: the notes starting at step s */
int k_roll_add(KApp *app, int t, int p, int step, int note, int len, int vel);
int k_roll_at(const KApp *app, int t, int p, int step, int note);
void k_roll_set(KApp *app, int t, int slot, int step, int note, int len);
void k_roll_remove(KApp *app, int t, int slot);
void k_roll_clear(KApp *app, int t, int p, int step);
int k_roll_count(const KApp *app, int t, int p, int step);   /* the notes starting at step s of pattern p */
void k_roll_fill(KApp *app, int t, int p, unsigned bits, int note);   /* pattern p as bits says: a note (length 1, velocity 100) a step */
void k_roll_select(KApp *app, int t, int slot);   /* the note in hand (its step the one in hand, its NOTE LEN VEL ROLL's knobs); -1 none */
void k_preview(KApp *app, int note, int on);      /* a note heard on the track in hand, not written (the roll's finger on a note) */
int k_key_pitch(const KApp *app, int id);   /* the note key id plays on a ROLL page (F3 and up from the lowest key, by the octave) */
int k_factory_count(uint32_t engine_uid);              /* the factory presets of an engine (presets_factory.c) */
const char *k_factory_name(uint32_t engine_uid, int n);
void k_track_engine(KApp *app, int t, int engine);     /* track t onto that engine, as ALGORITHM does (PRESETS across engines) */
int k_factory_apply(KApp *app, int t, int n);          /* track t's engine's n-th factory preset onto it; 0 done */
int k_factory_check(char *bad, int len);               /* (tests) the words of the factory presets that set nothing; 0 all right */
int k_key_lit(const KApp *app, int id);     /* key i of the bed is lit: step i of the page in hand (STEP, or the lane in hand on DRUM) */
int k_key_playing(const KApp *app, int id);   /* key i is the step playing on a drum track (its steps are the white keys, on every page) */
int k_page_rowed(KPage page);              /* SELECT steps the page a row of cards at a time (the mixer, the synth, the inserts) */
int *k_param(KApp *app, KPage page, int i);          /* where parameter i of a page lives: the mixer's run across the tracks */
int k_param_get(const KApp *app, KPage page, int i);
int k_synth_all_sub(const KApp *app, KPage page, int i, KPage *page_out, int *item_out);   /* the Switch's SOUND: an ENV / LFO item */
int k_params_visible(const KApp *app);     /* min(shown, the page's) */
void k_set_bounds(KApp *app, KNodeKind kind, int index, KRect bounds);
int k_hit_focus(const KApp *app, int x, int y);
KRect k_focus_rect(const KApp *app);
const char *k_page_name(KPage page);
const char *k_group_name(KPageGroup group);
int k_menu_count(const KApp *app);
/* the settings (HOME held, after Felucca's MENU): rows in tabs, a value each (an action: CLEAR ALL, asked twice) */
#define K_SETTING_TABS 2
const char *k_setting_name(int i);
const char *k_setting_value(const KApp *app, int i);
int k_setting_tab(int i);                  /* the tab a row is in */
const char *k_setting_tab_name(int tab);
KPage k_menu_page(const KApp *app, int option);

#endif
