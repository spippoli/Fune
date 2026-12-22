/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#ifndef KREISEL_H
#define KREISEL_H

#include <stdint.h>
#include "kreisel_engine.h"
#include "kreisel_live.h"

#ifndef K_TRACKS
#define K_TRACKS 4           /* tracks: a platform's own (platforms/platforms.toml, -DK_TRACKS=N), 1..8 (mute and solo are bits of a byte) */
#endif
#define K_PARK_TRACKS 8      /* a song may name this many tracks; those past K_TRACKS are kept, silent, and written back */
#define K_PARK_MAX 8192      /* the chunks of those tracks, kept as they were read */
#if K_TRACKS < 1 || K_TRACKS > 8
#error "K_TRACKS is 1..8"
#endif
#define K_STEPS 16
/* HOME's items: the track in hand's four macros, then LEVEL of every track, PAN of every track, the colour of every track */
#define K_NOTE_Q 64          /* the live notes' queue (a power of two): a note-off is never dropped from it (63 held: the 27 keys and MIDI) */
#define K_ROLL_NOTES 64      /* the notes a synth track holds, its four patterns together (a song slot on the FM-1 is one 4 KB sector) */
typedef int16_t KVal;   /* a saved value (a page's parameter, a drum lane's): every range fits in 16 bits */
/* one entry of the history (D7): 8 bytes. kind (K_HK_*, K_HK_CHAIN: undone and redone with the one before it); a value: track, page, item,
 * was, now; a drum step: page the lane, item the pattern << 4 | the step; a note: page its pitch, item the pattern << 4 | the step, was its
 * length | velocity << 8, now 1 it was put there, 0 taken away; the whole (a tool, a take, PRESETS: undo_*): was its number (hist_gen) */
typedef struct { uint8_t t, kind, page, item; int16_t was, now; } KHist;
enum { K_HK_NONE, K_HK_VALUE, K_HK_LANE, K_HK_NOTE, K_HK_WHOLE, K_HK_CHAIN = 0x80 };
#ifndef K_UNDO
#define K_UNDO 256   /* the undo history's entries (D7; the FM-1's target: 32, 256 B) */
#endif
typedef struct { uint8_t at, len, note, vel, fx; } KNote;   /* at: pattern << 4 | step; len 1..16 steps, 0 an empty slot; note, vel MIDI;
                                                         * fx (2026-11-21): K_FX_NUDGE / K_FX_RATCHET, 0 none */
/* a step's timing (KNote.fx, KHitX.fx): bits 0..3 the nudge in twelfths of a step, -5 .. +6 (two's complement, 0 on time); bits
 * 4..5 the ratchet, hits - 1 (0: one hit .. 3: four) */
#define K_NUDGE_MIN (-5)
#define K_NUDGE_MAX 6
#define K_FX_NUDGE(fx) ((int)(((fx) & 15u) ^ 8u) - 8)
#define K_FX_RATCHET(fx) ((int)(((fx) >> 4) & 3u) + 1)
#define K_FX_MAKE(nudge, ratchet) ((uint8_t)(((unsigned)(nudge) & 15u) | (((unsigned)(ratchet) - 1u) & 3u) << 4))
/* the step data's pools (the song's, every track's together): a lock is one value of a step
 * (a track's engine value k, or its level or pan), a hit's extra a drum lane's hit off its time or struck again */
#define K_LOCKS 128
#define K_HITX 32
#define K_LOCK_LEVEL K_ENGINE_PARAMS          /* KLock.k: 0 .. K_ENGINE_PARAMS - 1 the engine's values, then the mixer's level, pan */
#define K_LOCK_PAN (K_ENGINE_PARAMS + 1)
#define K_LOCK_KS (K_ENGINE_PARAMS + 2)
typedef struct { uint8_t track, at, lane, k; int16_t v; } KLock;   /* at as KNote's; lane: a drum track's (0 on a synth track) */
typedef struct { uint8_t track, at, lane, fx; } KHitX;            /* a drum lane's hit: fx as KNote's (never 0: then it is not kept) */
#define K_MOTIONS 64   /* motion events, every track together (Felucca's automation pool) */
typedef struct { uint8_t track, at, lane, k; int16_t v; } KMotion;   /* at and lane as KLock's; k as KLock's. Held from its step until the next event of that value, or the pattern's end */
#define K_MOTION_SMOOTH 8u   /* KMotion.lane: glides to the next event of its value instead of holding (the lane: lane & (K_LANES - 1)) */
#define K_POOL_WARN 8   /* a pool with this many or fewer free: the count left shows */
/* a step's condition (KApp.chance, 4 bits a step): the chances first, as before (0 .. 3), then by the pattern's pass (its first pass
 * since it began or was switched to: 1) */
enum { K_COND_ALWAYS, K_COND_75, K_COND_50, K_COND_25, K_COND_1_2, K_COND_2_2, K_COND_1_4, K_COND_2_4, K_COND_3_4, K_COND_4_4,
       K_COND_FIRST, K_COND_NOT_FIRST, K_COND_FILL, K_COND_NOT_FILL, K_CONDS };   /* Fill: only while Live FX's Fill plays */
#define K_HOME_ITEMS (4 + 3 * K_TRACKS)
#define K_HOME_COLOR0 (4 + 2 * K_TRACKS)   /* the first colour item */
#define K_HOME_TRACK(i) (((i) - 4) % K_TRACKS)   /* the track of an item past the macros */
#define K_SCENES 16       /* the scenes: what each track plays, a pattern or a rest; GLO + a white key */
#define K_SCENE_REST 4    /* a scene's cell: the track rests (silent while it sounds; its mute untouched) */
#define K_SCENE_FREE 0xFF /* every cell of a scene not used */
#define K_CHAIN 64        /* the chain (the song): entries of a scene and its bars, at most */
#define K_CHAIN_BARS 16   /* an entry's bars at most */
#define K_HIST 64         /* the scenes launched since PLAY, and their bars (SONG's tool Take makes them the chain) */
#define K_SONG_VIS 8      /* the chain's entries SONG shows at once (a window that follows the cursor and the chain playing) */
typedef struct { uint8_t scene, bars; } KChainEntry;   /* bars 1..K_CHAIN_BARS; 0: the chain ends there */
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
    K_PAGE_ENV1, K_PAGE_ENV2,
    K_PAGE_ENV_DEST,   /* not a page (2026-11-09): where ENV 1 and ENV 2 go (PIT FLT SHP AMP), kept here for the songs; ENV 1's and ENV 2's rows show them */
    K_PAGE_FX,
    K_PAGE_MIXER, K_PAGE_BUS1, K_PAGE_BUS2,   /* GLO: the mixer and the two effect buses */
    K_PAGE_LFO, K_PAGE_ARP, K_PAGE_SCL,   /* after Felucca 2.0: the LFO, the arp, the scale */
    K_PAGE_CLOCK,   /* not a page (2026-11-09): the tempo, swing and clock source (the song's), on SEQ's and SONG's cards and the header */
    K_PAGE_TRACKS,   /* the tracks one above the other, as a DAW shows them (from the page menu); HOME shows them 2 x 2 */
    K_PAGE_EDIT,     /* the engine's second half (edit[page2 ..]: ANALOG's filter), on the EDIT button; SOUND has the first */
    K_PAGE_LFO2, K_PAGE_MOD, K_PAGE_VOICE, K_PAGE_CHORD,   /* LFO again, LFO again: the matrix; EDIT again: the voice; SCL again: the chord keys */
    K_PAGE_MOTION,   /* SEQ again, after the steps: the motion list (a value set at a step, held until the next event) */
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
               K_BALLOON_LOADED, K_BALLOON_ERASED, K_BALLOON_NAMED, K_BALLOON_STOP, K_BALLOON_DIRTY, K_BALLOON_TRACKS, K_BALLOON_PATTERN, K_BALLOON_UNDO, K_BALLOON_SCENE, K_BALLOON_LEARN, K_BALLOON_TEMPO,
               K_BALLOON_SAVE_WAIT, K_BALLOON_SAVE_OFF, K_BALLOON_COUNT, K_BALLOON_FULL, K_BALLOON_LOCKS_FULL,
               K_BALLOON_LINKED, K_BALLOON_UNLINKED } KBalloonKind;   /* LINKED, UNLINKED: the FM-1 linked to the web app or let go (k_link_mark; the Link mark before the word, crossed when let go) */   /* LOCKS_FULL: a step's lock or timing refused, its pool full (K8's shake, a drawn lock) */   /* COUNT: K4, a bar counted in before recording (the ring, red) */   /* DIRTY: PRESETS refused once (the preset in hand changed): it shakes, a second turn discards; TRACKS: a song of more tracks than here */   /* (SAVE: a slot loaded, erased, renamed; STOP TO SAVE) */   /* HINT: what a control does on the page (SYNTH: ALGORITHM moves the row) */   /* MISSING: a song loaded names a plugin not here */
/* the settings' rows (k_setting_name; HOME held opens them) */
#ifndef K_WITH_CONNECT   /* the Connect tab (MIDI in, its channel, the clock): the SDL builds, not the FM-1's */
#ifdef KREISEL_BITMAP_FONT
#define K_WITH_CONNECT 0
#else
#define K_WITH_CONNECT 1
#endif
#endif
#ifndef K_WITH_PLUG_LIST   /* the outside plugins as a list on the device (settings > System > Plugins): off until
                            * the owner has seen the mockup; on: -DK_WITH_PLUG_LIST=1 (CMake KREISEL_PLUG_LIST) */
#define K_WITH_PLUG_LIST 0
#endif
enum { K_SET_LEDS, K_SET_ANIM, K_SET_SCREEN_OFF, K_SET_HELP, K_SET_RESTORE, K_SET_CLEAR, K_SET_ABOUT,
       K_SET_METRO, K_SET_CLICK, K_SET_COUNT,   /* the metronome (a setting, as usual): Off / On (only while REC), its sound, a bar counted in */
#if K_WITH_CONNECT
       K_SET_MIDI_IN, K_SET_MIDI_CH, K_SET_MIDI_CLOCK,   /* MIDI in: All, None, a name (io.conf); its channel: All, 1 .. 16; the clock: Internal, Follow (KApp.clock_src) */
       K_SET_MIDI_LEARN,   /* MIDI learn (kreisel_io.h k_learn_*): OK on it, then a control on the page, then a MIDI control: a profile's row */
#endif
       K_SET_USB_LEVEL,   /* the USB audio's level (a device with one: K_LAY_USB_AUDIO): Fixed, whatever the volume knob, or Volume */
#if K_WITH_CONNECT
       K_SET_LINK,   /* Ableton Link: Off, On (a build with it: KApp.link_peers >= 0); last, as the settings' record keeps rows by place */
#endif
       K_SET_VELOCITY,   /* the keys' strength (a device that reads it: K_LAY_VEL_KEYS): Fixed (100), Keys, Soft (k_key_velocity); past Link: rows are kept by place */
#if K_WITH_PLUG_LIST
       K_SET_PLUGINS,    /* an action: OK opens the list of the outside plugins (k_plug_host); its value how many */
#endif
       K_SETTINGS };
#if K_WITH_PLUG_LIST
/* the outside plugins a device holds (the FM-1: its images, fm1_plugins.c), as the list shows them */
typedef struct {
    const char *name;   /* the engine's name while live, else 0 (the id is shown) */
    uint32_t uid;
    uint8_t version, kind;   /* KPluginKind */
    uint8_t on;         /* switched on (from the next start) */
    uint8_t live;       /* plays now; on != live: it changes at the next start */
    uint8_t refused;    /* on, but the device would not take it (damaged, another interface, no room in RAM) */
    uint32_t size;      /* bytes it takes in flash */
} KPlugRow;
typedef struct {
    int (*count)(void *ctx);
    int (*row)(void *ctx, int i, KPlugRow *out);   /* 0, or not there */
    int (*set_on)(void *ctx, int i, int on);       /* 0 done, else refused */
    int (*erase)(void *ctx, int i);                /* 0 done (the rows after it move up), else refused (live: a restart first) */
    uint32_t (*room)(void *ctx);                   /* free flash for more, bytes */
    void *ctx;
} KPlugHost;
enum { K_PLUGS_LIST, K_PLUGS_MENU, K_PLUGS_SURE };   /* KApp.plugs_act: the rows; a row's menu (switch, erase); erase asked (a dialog) */
enum { K_PLUGS_M_SWITCH, K_PLUGS_M_ERASE, K_PLUGS_M_ROWS };
void k_plug_host_set(const KPlugHost *h);   /* the platform's (0: none, the list empty) */
const KPlugHost *k_plug_host(void);
#define K_PLUGS_MAX 8
#endif
#define K_BALLOON_HOLD_MS 1500u
#define K_BALLOON_OUT_MS 250u
typedef struct { int kind; uint32_t in_ms, held_ms, step_ms; int8_t dir; } KBalloon;   /* step_ms, dir: PRESETS' last detent and its way (the name slides in from that side) */
void k_balloon_show(KBalloon *b, KBalloonKind kind, uint32_t now_ms);
int k_balloon_alpha(const KBalloon *b, uint32_t now_ms);    /* 0 (gone) .. 255 (fully there) */
int k_balloon_active(const KBalloon *b, uint32_t now_ms);   /* still to be drawn, or fading: the platform keeps drawing */

typedef struct { int16_t x, y, w, h; } KRect;   /* (16 bits: a screen is under 32768 units; the FM-1 keeps 176 of them in KApp) */
typedef struct { KNodeKind kind; int index; KRect bounds; } KFocusNode;

typedef enum {
    K_ACT_FOCUS_NEXT, K_ACT_FOCUS_PREV,
    K_ACT_UP, K_ACT_DOWN, K_ACT_LEFT, K_ACT_RIGHT,
    K_ACT_ACCEPT, K_ACT_BACK, K_ACT_PLAY,
    K_ACT_TRACK_DELTA, K_ACT_VALUE_DELTA,
    K_ACT_PARAM_DELTA,      /* a: the k-th VISIBLE parameter (a knob's position), b: delta. Not the parameter's own number. */
    K_ACT_KNOB_TURN,        /* a: as PARAM_DELTA's, b: detents of a device's endless knob; the core gives them their speed (k_knob_accel)
                             * and passes them on as PARAM_DELTA, two a detent, where a knob is not a value (the tools, the settings) */
    K_ACT_PAGE_GROUP_DOWN, K_ACT_PAGE_GROUP_UP,
    K_ACT_PAGE_MENU, K_ACT_POINTER,
    K_ACT_SOUND_DELTA,      /* a: steps through the track's sound. */
    K_ACT_MASTER_DELTA,     /* a: output level. */
    K_ACT_OCTAVE_DELTA,     /* a: octave. */
    K_ACT_STEP_TOGGLE,      /* a: toggle step a of the current pattern (a key bed, where there is one). */
    K_ACT_SAVE,             /* SAVE: confirms in a menu; elsewhere opens the SAVE overlay (kreisel_save.h), and turns its side */
    K_ACT_REC,              /* Toggle recording (a red mark in the header; nothing is recorded yet). */
    K_ACT_LANE_SELECT,      /* a: the lane in hand on a DRUM page (a black key). */
    K_ACT_KEY,              /* a: a key of the bed (0..15 the white keys, 16..26 the black ones, left to right), b: 0 up, else down, its bits
                             * 8..14 the strength (0: 100; a device that reads it, A1: 1 | vel << 8). What it does
                             * depends on the page: STEP and DRUM, the steps and the lanes; ROLL, a note (step entry). */
    K_ACT_HOME_DOWN,        /* the HOME button down: a short press is BACK (on release); held, its strip (HOME + GLO: the settings) */
    K_ACT_HOME_UP,
    K_ACT_SETTINGS,         /* open / close the settings (a platform with no HOME button to hold) */
    K_ACT_SELECT_DELTA,     /* a: the SELECT encoder (the FM-1's): the cursor (rows, steps, lanes, menus); with HOME held, the track */
    K_ACT_TYPE_DELTA,       /* a: the ALGORITHM encoder (the FM-1's): the engine (SOUND, EDIT, ENV, LFO) or the effect in hand (FX) */
    K_ACT_TOOLS,            /* open / close the page's tools (a long press: the platform tells it); k_tools_page says which have them */
    K_ACT_GRAB,             /* a: 1 down, 0 up: OK held as a grip (the roll as cells: held, the arrows edit the note under the cursor;
                             * let go unmoved, OK). Elsewhere its press is ACCEPT */
    K_ACT_UNDO,             /* the last tool undone (again: redone), as HOME + REC: a desktop's Cmd+Z */
    K_ACT_SCENE,            /* a: a scene (0..K_SCENES-1), as GLO + a white key: a used one launched (playing: at the next bar, all tracks;
                             * pressed again while it waits: let go), an empty one keeps the combination sounding now (k_scene_launch) */
    K_ACT_STEP_HOLD,        /* a: a step of the pattern in hand held (b 1) or let go (b 0): STEP and DRUM (k_hold; 2026-11-21) */
    K_ACT_PARAM_SET,        /* the link's absolute form of a value turned (kreisel_link.h): a track << 16 | page << 8 | the page's item, b the value */
    K_ACT_NAME,             /* a letter of a name (a desktop's name written in place, D2): a = what (0 the song's, 1 a track's preset's) | the
                             * track << 4, b = the place << 8 | the letter (A-Z 0-9 space - .; 0: the name ends there). k_name_char */
    K_ACT_REDO,             /* the last undone done again (D7: a desktop's Cmd+Shift+Z, the FM-1's HOME + REC held) */
    K_ACT_COUNT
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

typedef struct KApp {
    KPage page;
    int playing;
    int recording;
    KVal swing, clock_src;   /* the clock page: the swing (0..100) and where the clock comes from (INT USB TRS) */
    KVal time_ui;           /* (ROLL's Time as a value a card shows: step * 12 + nudge of the note in hand; k_param_at fills it) */
    uint32_t time_ms;       /* (when Time last turned: a touch (K_GHOST_MS without a turn) keeps one undo step) */
    uint8_t time_kept;
    KVal chance_ui;         /* (the step in hand's chance as a value a card turns: k_param_at fills it, the turn packs it back) */
    uint8_t count_in;       /* PLAY counts a bar in first (the settings' Count-in, REC armed, the internal clock): the steps start at play_ms */
    int step;               /* the 16th being played, 0..15, -1 when stopped (counted from play_ms at the tempo). */
    int last_idx;           /* how many 16ths have been counted since play (-1: none yet) */
    uint32_t hit_ms[K_TRACKS];   /* when a track last sounded a step, and how hard: what the level meter shows until there is audio */
    uint8_t hit_v[K_TRACKS];
    uint8_t trk_lv[K_TRACKS], trk_live;   /* the tracks' meters from the audio (0..100 over 48 dB, falling), once it reports (k_set_track_peaks) */
    uint32_t trk_ms;
    int beat;               /* 0..3 while playing (the beat in the bar, from k_tick), -1 when stopped. */
    uint32_t play_ms;
    int step_seen;          /* the step k_tick last saw playing (-1 none) and when it began: live REC rounds to the nearer step */
    uint32_t step_ms;
    uint32_t clock_ms;      /* the last time the platform gave (an action or a tick). */
    KVal bpm;
    int track;
    int pattern[K_TRACKS];
    uint8_t pat_next[K_TRACKS];   /* a pattern asked for while playing (its number + 1, 0 none): taken at the next bar (k_pattern_ask) */
    uint16_t steps[K_TRACKS][4];
    KNote roll[K_TRACKS][K_ROLL_NOTES];  /* a synth track's notes, its four patterns' together (KNote.at); steps[t][p] says which steps
                                          * of pattern p have one: the k_roll_* functions keep it */
    int rsel[K_TRACKS];                  /* ROLL: the note in hand (a slot of roll[t]), -1 none (the step in hand is empty) */
    KVal rnote[K_TRACKS], rlen[K_TRACKS], rvel[K_TRACKS];   /* its NOTE, LEN, VEL as ROLL's knobs turn them (the next note's when none) */
    KVal cur[K_TRACKS];                   /* the step the STEP and ROLL pages edit */
    uint32_t keys_down;                  /* bit id: the key (as K_ACT_KEY numbers it) is down */
    uint8_t key_note[27];                /* the note each down key started (its release stops that one, whatever the octave is by then) */
    uint8_t key_track[27];               /* the track each down key played (its release goes there, whatever track is in hand by then) */
    uint8_t key_chord[27][4], key_chn[27];   /* the notes that key started (a chord: more than one) */
    uint8_t midi_on[128];                /* a MIDI note sounding: 1 + the track it went to (0: none), and midi_lane what it pushed there */
    uint8_t midi_lane[128];
    uint8_t midi_chord[128][4], midi_chn[128];
    struct { uint8_t t, at, note, on; } rec_held[8];
    struct { uint8_t t, at, note, vel, lane; } rec_wait[8];   /* live REC: notes and hits for the next step (rounded up), written once the
                                             * playhead is on it, so the sequence does not strike them again (lane 0xFF: a note) */
    uint8_t rec_wait_n; int8_t rec_wait_from;   /* live REC: a note written while playing and still held (its length: at its release) */
    KNoteEv note_q[K_NOTE_Q];            /* live notes for the sound: keys and MIDI in, taken by the platform (k_take_note) */
    uint8_t note_r, note_w;
    KVal tcolor[K_TRACKS];                /* each track's colour: an index into the palette */
    uint8_t mute, solo;                  /* bit t: track t is muted / soloed (HOME: M and S; any solo silences the unsoloed tracks) */
    int entry_open;                      /* ROLL step entry: a key has written the step in hand, and the cursor moves on when all are up */
    uint8_t grab, grab_moved;            /* the roll as cells: OK held (K_ACT_GRAB), and the arrows have edited since */
    int16_t bend[K_TRACKS];              /* MIDI pitch bend in, a track's: -8192 .. 8191 (1/4096 semitone, +-2 semitones) */
    uint8_t rows_view;                   /* SEQ as a tracker: rows the steps, columns the tracks, the scene's patterns */
    uint16_t lane_on[K_TRACKS][K_LANES]; /* a drum track: the steps of each lane, the pattern in hand's (k_pattern_set swaps them) */
    uint16_t lane_pat[K_TRACKS][4][K_LANES];   /* the patterns' lanes (2026-11-12: a drum track's patterns differ); the one in hand's is in
                                          * lane_on, its row here stale: k_lanes reads either */
    int cur_lane[K_TRACKS];
    uint64_t chance[K_TRACKS][4];        /* each pattern's steps' condition (K_COND_*), 4 bits a step (step s: bits 4s .. 4s + 3; 2026-11-21, before
                                          * 2 bits, the chances alone): a synth step's notes, a drum step's hits, together; 0 always */
    uint16_t lane_lv[K_TRACKS][4][K_LANES][2];   /* a drum lane's hits' strength, each pattern's: [0] weak, [1] strong (neither: normal) */
    KLock locks[K_LOCKS];                /* the song's locks, the first n_locks in use (no order) */
    KHitX hitx[K_HITX];                  /* the drum hits off their time or struck again, the first n_hitx */
    uint8_t n_locks, n_hitx;
    uint16_t lock_gen;                   /* counts every change of the locks (the audio copies them when it moves) */
    KMotion motion[K_MOTIONS];           /* the song's motion events, the first n_motion */
    uint8_t n_motion;
    uint8_t motion_on;                   /* bit t: track t plays its motion (off keeps the events and plays the sound's own values) */
    uint16_t motion_gen;                 /* counts every change of the motion (the audio copies it when it moves) */
    int8_t motion_sel;                   /* MOTION: the row in hand (the events of the track and pattern in hand, then the add row) */
    uint8_t motion_off;                  /* MOTION: the first row shown */
    uint8_t motion_snap;                 /* a recording pass has the sound's own values kept, to put back when it ends */
    KVal motion_keep_snd[K_TRACKS][K_MAX_PARAMS];
    KVal motion_keep_ed[K_TRACKS][8];
    KVal motion_keep_mix[K_TRACKS][2];
    KVal motion_keep_lane[K_TRACKS][K_LANES][K_LANE_VALS];
    KVal motion_keep_plug[K_TRACKS][K_LANES][K_LANE_VALS];
    /* a step held (STEP, DRUM: its key down; a cursor's device: OK held on it): the knobs work on that step alone (k_hold_*) */
    int8_t hold_step;                    /* -1 none */
    uint8_t hold_used;                   /* a knob turned or a step copied while it was held: its release does not switch it */
    uint8_t hold_lane;                   /* the lane in hand as it was taken (a drum track) */
    uint32_t hold_copied;                /* the keys pressed as copy targets while it was held: their releases do nothing */
    KPage lock_page;                     /* the row the held cards show: the SOUND, EDIT or MIXER page last seen, and its window */
    int8_t lock_win;
    uint8_t hold_grab;                   /* held by a cursor's OK (K_ACT_GRAB): up / down pick hold_row, the value keys turn it, left / right
                                          * move hold_to (let go there: a copy) */
    int8_t hold_row, hold_to;
    KVal fm6[K_TRACKS][6][4];            /* FM6: each operator's ratio, level, attack, release. The EDIT cards show the operator OP selects */
    KVal lane_p[K_TRACKS][K_LANES][K_LANE_VALS];   /* a drum lane: its piece, tune, tone, decay, level, then attack, pitch depth, pitch
                                          * time, click (K_LANE_ENV), then its pan (K_LANE_PAN) */
    /* an outside drum's values for each lane (a synth whose descriptor says drum: k_plugin_lane_params, its first ten at most; the
     * rest stay the track's, as DRUM's kit). One drum's at a time, the one whose id plug_lane_uid says (0: none, each lane then
     * plays the track's values, params[t][K_PAGE_SOUND][4 + k]); taken over, from the track's values, as the values of another
     * drum are first reached (kreisel_param.c lane_claim). A missing plugin's are kept as they were read (its id), and saved back */
    KVal plug_lane[K_TRACKS][K_LANES][K_LANE_VALS];
    uint32_t plug_lane_uid[K_TRACKS];
    /* scenes and the chain (kreisel_scene.c) */
    uint8_t scene[K_SCENES][K_TRACKS];   /* a scene's cells: 0..3 the patterns A..D, K_SCENE_REST; all K_SCENE_FREE: not used */
    int8_t scene_now;       /* the scene sounding (-1: none, the patterns changed by hand since) */
    int8_t scene_next;      /* a scene launched while playing: taken at the next bar, all tracks together (-1 none) */
    uint8_t rest;           /* bit t: track t rests (a scene's): its sequence silent, its mute untouched; a pattern changed by hand lifts it */
    uint8_t scene_seen;     /* the audio's scene count (KAudio.scene_gen) as k_audio_song_follow last took it */
    KChainEntry chain[K_CHAIN];   /* the chain, ended by an entry of 0 bars */
    uint8_t chain_loop;     /* the chain's end: 0 stop, 1 again from its first entry */
    uint8_t song_off;       /* SONG's window: the first entry shown (K_SONG_VIS of them) */
    uint8_t chain_play;     /* PLAY on SONG: the chain plays from chain_pos, each entry its bars (the audio's) */
    int chain_pos;          /* the entry it is on (the audio's, k_audio_song_follow) */
    uint16_t chain_bar0;    /* the bars played before that entry's first (its playhead on SONG) */
    KChainEntry hist[K_HIST];   /* what has sounded since PLAY: a scene and its bars each (the last still counting) */
    uint8_t hist_n, hist_open;  /* entries; the last is still counting */
    uint16_t hist_bar0;     /* the audio's bars (KAudio.bar_n) before the last entry's first */
    uint16_t bars_played;   /* the bars begun since PLAY (the audio's, k_audio_song_follow) */
    uint8_t undo_scene[K_SCENES][K_TRACKS];   /* the scenes and the chain as they were before a SONG tool (UNDO) */
    KChainEntry undo_chain[K_CHAIN];
    uint8_t undo_loop;
    int sound[K_TRACKS];
    int16_t eng_mem[K_TRACKS][K_ENGINE_MAX][K_ENGINE_PARAMS];   /* each engine's values as the track last had them: a switch of engine
                                                         * keeps them, and switching back brings that sound back (not saved in a
                                                         * song: only the engine in use is). (K_ENGINE_MAX: the built-in ones and the plugin slots) */
    uint32_t eng_mem_set[K_TRACKS];                     /* bit e: engine e has values kept for the track */
    struct {                /* a track whose saved engine is not here (a plugin missing), as a DAW keeps one: its id, version and values
                             * untouched, written back on a save; the track plays silent and says NO PLUGIN. uid 0: none missing. */
        uint32_t uid;
        uint8_t version, n;
        uint8_t raw[K_ENGINE_PARAMS][3];  /* the values as saved: parameter id (2 bytes), value (biased) */
        uint8_t newer;                    /* 1: the engine is here, older than the song's: kept as a missing one (kreisel_engine_api.h) */
    } missing[K_TRACKS];
    KVal params[K_TRACKS][K_PAGE_COUNT][K_MAX_PARAMS];   /* (16 bits: every range fits; owner's RAM, 2026-11-12) */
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
    uint32_t knob_ms[8];    /* each knob's last turn and its way (k_knob_accel: a fast turn moves more) */
    int8_t knob_dir[8];
    int16_t turn_steps;     /* the knob turn being dispatched, in steps (0: none; K_ACT_KNOB_TURN) */
    uint32_t tap_ms[4];     /* tap tempo (k_tap_tempo): the last taps' times, round, and how many since a pause */
    uint8_t tap_n;
    int8_t stop_step;       /* the step after the last one played when the transport stopped (HOME held + PLAY continues there) */
    uint8_t play_cont, play_from;   /* the transport was started by Continue, from that step (0: PLAY, from the bar's first) */
    uint8_t lane_mute[K_TRACKS];   /* a drum track's lanes muted (bit l; SEQ held + its black key): the steps do not play them. Not saved */
    uint64_t ghost;         /* K6: bit i: item i of ghost_page (track ghost_track) stood at ghost_v[i] before this touch began */
    int16_t ghost_v[K_ITEM_SLOTS];
    uint8_t ghost_page, ghost_track;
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
    uint8_t home_held, home_fired;   /* HOME down (K_ACT_HOME_DOWN), and its hold has been used by a combo */
    int8_t preset_slot[K_TRACKS];   /* the user preset a track's sound came from (PRESETS steps on from it), -1 none */
    int8_t factory[K_TRACKS];       /* or the factory preset of its engine (presets_factory.c), -1 none */
    char preset_name[K_TRACKS][K_NAME_LEN + 1];   /* its name (the header shows it), "" none */
    uint32_t home_since;
    uint8_t settings_open;  /* the settings (HOME held), after Felucca's MENU > SYSTEM: a list of rows, a value each */
    int settings_sel;
    uint8_t set_v[K_SETTINGS];   /* the settings' values (an index into each row's list) */
#if K_WITH_CONNECT
    int8_t link_peers;           /* Ableton Link (the platform's): -1 not in this build, else the other apps in the session while on */
#endif
    uint8_t set_pending;         /* a setting changed: kept (k_settings_save) once the settings close and the transport stops */
    uint32_t set_try_ms;                 /* when the settings were last written (a failed write: tried again 2 s later) */
    uint8_t set_ask;             /* CLEAR ALL turned once: once more clears, anything else lets it go */
#if K_WITH_PLUG_LIST
    uint8_t plugs_open;          /* the settings' Plugins list (over the settings): SELECT the row, SAVE its menu, HOME back */
    int8_t plugs_sel;
    uint8_t plugs_act;           /* K_PLUGS_*: the list, a row's menu, erase asked */
    uint8_t plugs_mrow;          /* the menu's row in hand (K_PLUGS_M_*) */
    uint32_t plugs_no_ms;        /* a switch refused while playing: when (the row shows the stop for a moment) */
#endif
    char song_name[K_NAME_LEN + 1];   /* the song's name (saved with it); "" until it is named */
#if K_TRACKS < K_PARK_TRACKS
    /* tracks this device does not play (K_TRACKS .. 7): kept as the file had them, written back on save, dropped one at a time */
    uint8_t park[K_PARK_MAX];
    uint16_t park_n;
    uint8_t park_mute, park_solo;     /* their mute and solo bits (bit t) */
    uint8_t park_scene[K_SCENES][K_PARK_TRACKS];   /* their scene cells; K_SCENE_FREE when the scene did not name them */
    uint8_t park_undo_scene[K_SCENES][K_PARK_TRACKS];
    uint8_t park_locks[K_LOCKS][4], park_nlocks;
    uint8_t park_hitx[K_HITX][3], park_nhitx;
    uint8_t park_lost;                /* a chunk of theirs did not fit: it was not kept */
#endif
    uint8_t song_from;      /* 1 + the song slot it was loaded from or saved to; 0 none */
    uint8_t save_wait;      /* K2: a SAVE made while playing waits for the stop: 0 none, 1 + K_STORE_SONG / K_STORE_PRESET (kreisel_save.c) */
    uint8_t save_wait_slot, save_wait_track;
    uint32_t save_wait_ms;  /* (the last tick it played: written K_SAVE_SETTLE_MS after the stop) */
    uint8_t song_changed;   /* K3: the song differs from what was loaded or saved last (the header's dot) */
    uint8_t link_mark;      /* linked to another screen that holds this song (the FM-1's console, `link on`: k_link_mark): the header's Link mark.
                             * Only the screen that makes the sound sets it; the web, desktop and Zero builds never do (their headers unchanged) */
    uint32_t link_blink_ms; /* the song taken again over the link (k_link_mark_resync): the mark blinks once from then; 0 none */
    uint32_t song_sum, song_look_ms;   /* (its fingerprint then, 0 take it afresh; when it was last looked at) */
    uint8_t save_open;      /* the SAVE overlay (kreisel_save.h): 0 closed, 1 SONG, 2 SOUND */
    uint8_t preset_dirty[K_TRACKS];   /* the preset in hand (factory or user) changed since it was picked: its name shows a '*' */
    uint8_t save_ask;       /* SAVE on a synth page with a user preset in hand: "overwrite?" up; SAVE again writes it, any other control cancels */
    int8_t save_act;        /* the action a knob armed: K_SAVE_* */
    uint8_t save_sel[2];    /* the slot in hand on each side */
    uint8_t name_open;      /* the NAME screen: 0 closed, 1 for a SAVE, 2 a rename */
    uint8_t name_pos;
    char name_buf[K_NAME_LEN + 1];

    /* the sequencer's tools (kreisel_seqtool.c): the track before the last one (UNDO), what COPY took, their random numbers */
    KNote undo_roll[K_ROLL_NOTES];
    uint16_t undo_lanes[K_LANES];
    uint8_t undo_lpat;      /* the pattern undo_lanes are of (and undo_chance) */
    uint64_t undo_chance;   /* that pattern's chances (kind 1) */
    uint64_t undo_chances[4];   /* every pattern's, when the tool changed them all (undo_all: Dynamite's All on a synth track) */
    uint8_t undo_all;
    int8_t undo_t;          /* the track undo_* hold, -1 none */
    uint8_t undo_preset[640];   /* K10 (undo_kind 6): the track's whole sound as a preset file, before PRESETS let its changes go */
    uint16_t undo_plen;
    int8_t undo_pslot, undo_pfactory; uint8_t undo_pdirty; char undo_pname[K_NAME_LEN + 1];   /* (which preset it was, and its '*') */
    uint8_t undo_rec;       /* K5: what undo_* hold is the track before a recording pass (REC's LED dim while it can be undone) */
    uint8_t rec_pass;       /* 1 + the track a live recording pass is writing (its start kept for UNDO once); 0 none */
    KHist uh[K_UNDO];       /* the undo history (D7): what was done, newest at hist_w - 1; undone ones (redo) from hist_w on */
    uint16_t hist_w, hist_len, hist_redo, hist_gen;   /* the next to write; how many can be undone, redone; the whole kept's number */
    uint32_t hist_ms;       /* when the newest value entry was last turned (a turn within K_GHOST_MS is one entry) */
    uint8_t hist_mute, hist_chain;   /* nothing recorded (an undo applying, the link's); the next entry goes with the one before */
    uint8_t undo_kind;      /* what undo_roll holds: 1 a track's notes and lanes (undo_lanes too); else, in its bytes, 2 the song, 3 a sound,
                             * 4 the mixer, 5 a track's inserts (kreisel_seqtool.c); 6 a track's whole sound before PRESETS (undo_preset) */
    uint8_t clip_kind;      /* K_CLIP_*: the one clipboard, what was copied last (C3): a pattern's notes (clip, their steps only), a drum
                             * lane's steps (clip_lane), a sound, a track's inserts, a value, SONG's column or row (those in clip's bytes) */
    uint8_t clip_n;
    uint16_t clip_lane;
    KNote clip[K_ROLL_NOTES];
    uint32_t tool_rng;
    /* what is selected for a copy, a paste, a clear (k_edit; C3: here, not in a device's UI) */
    uint8_t sel_kind, sel_idx;        /* K_SEL_*: none (the value in hand), a scene's column, a track's row on SONG; the lane in hand on DRUM */
    uint8_t tools_open;     /* the tools' list over a SEQ page (K_ACT_TOOLS): its row in hand, the one tried on the track (live, -1 none) */
    int8_t tools_sel, tools_try;
    uint8_t tools_stage, tools_which;   /* K_LAY_SHEET_CURSOR: 0 the list, 1 the tool's values (tools_which the one in hand) */
    int16_t tool_x[35], tool_y[35];   /* each tool's values (K_TOOL_COUNT), kept while the device is on */
    uint8_t boom, boom_tool; int8_t boom_track, boom_x, boom_y; uint32_t boom_ms;   /* Dynamite (the clear tools): lit, it
                                     * goes off after K_BOOM_MS (the rings drawn); pressed again before, nothing is cleared */

    uint32_t held_since_ms;
    KLive live;             /* Live FX (kreisel_live.c): FX held, the keys are effects; never saved */
    KClock clk;             /* the external clock follower (clock_src USB or TRS) */
#if K_WITH_CONNECT
    uint8_t learn;          /* MIDI learn (kreisel_io.h): 0 off, 1 waiting for a control on the page, 2 for a MIDI control, 3 bound (the platform
                             * writes learn_row into the port's profile, then k_learn_done) */
    char learn_what[16];    /* the control: a profile row's words ("knob 1") */
    char learn_row[40];     /* the row bound ("cc 74 = knob 1") */
    char learn_say[32];     /* the balloon's text (K_BALLOON_LEARN) */
#endif
} KApp;

void k_init(KApp *app);
/* The sequencer's tools (kreisel_seqtool.c) on the track in hand: a synth track's pattern in hand, a drum track's lane in hand. x, y as
 * each says. They return 1 when they did something. UNDO puts back the track before the last tool (twice: as it was after). */
typedef enum {
    K_TOOL_CLEAR,      /* x 1 on a drum track: every lane */
    K_TOOL_FILL,       /* a note every x steps (1, 2, 4): the note in hand's pitch, velocity and length (at most x) */
    K_TOOL_RANDOM,     /* x 0..100 % of the steps; y 0..12: the pitch wanders so many notes of the scale (SCL) from the note in hand */
    K_TOOL_EUCLID,     /* x onsets spread over 16 steps, turned y steps later */
    K_TOOL_SHIFT,      /* x steps later (negative earlier), round */
    K_TOOL_REVERSE,
    K_TOOL_TRANSPOSE,  /* x semitones (a synth track) */
    K_TOOL_COPY,       /* the pattern's notes, or the lane's steps (to the clipboard: a desktop's copy, k_edit; not in the lists) */
    K_TOOL_PASTE,      /* over the pattern, or the lane */
    K_TOOL_DUP,        /* the pattern onto pattern x (0..3), or the lane's steps onto lane x (0..7) */
    K_TOOL_HUMANIZE,   /* the velocities, up to x either way (a synth track) */
    K_TOOL_UNDO,       /* the last tool undone, whatever page it was on (again: redone) */
    /* SONG: on the chain's entry in hand (its column) */
    K_TOOL_SC_INSERT,  /* an entry there of the scene sounding (else the one in hand's), 4 bars; the later ones an entry on */
    K_TOOL_SC_DUP,     /* the entry again, after it */
    K_TOOL_SC_DELETE,  /* it goes, the later ones an entry back */
    K_TOOL_SC_CLEAR,   /* x 0: the chain emptied; 1: the chain and every scene */
    /* SOUND and EDIT: the sound of the track in hand (a drum track's: the lane in hand's) */
    K_TOOL_SN_INIT,    /* the engine's defaults (a drum lane keeps its piece) */
    K_TOOL_SN_RANDOM,  /* every value x % of the way to a random one (a drum lane keeps its piece) */
    K_TOOL_SN_COPY,
    K_TOOL_SN_PASTE,   /* onto a track (a lane) of the same engine */
    K_TOOL_SN_DUP,     /* the sound onto track x (its engine with it), a drum lane's onto lane x */
    /* MIXER and TRACKS: every track */
    K_TOOL_MX_LEVELS,  /* the levels at 0 dB */
    K_TOOL_MX_PANS,    /* centred */
    K_TOOL_MX_SENDS,   /* B1 and B2 off */
    K_TOOL_MX_UNMUTE,  /* no mute, no solo */
    /* FX: the inserts of the track in hand */
    K_TOOL_FX_SWAP,    /* the two slots change places */
    K_TOOL_FX_INIT,    /* x 0 slot 1, 1 slot 2, 2 both: empty */
    K_TOOL_FX_COPY,
    K_TOOL_FX_PASTE,
    K_TOOL_FX_DUP,     /* the inserts onto track x */
    K_TOOL_VIEW,       /* SEQ: the tracker view on or off (KApp.rows_view; not a change: no undo) */
    K_TOOL_CHANCE,     /* SEQ: x % (25, 50, 75, 100) the chance of the step in hand (y 0) or of every step of the pattern (y 1) */
    K_TOOL_SC_TAKE,    /* SONG: the scenes launched since PLAY, with their bars, become the chain */
    K_TOOL_SC_STORE,   /* SONG: the combination sounding now over the entry in hand's scene */
    K_TOOL_MX_DROP,    /* MIXER: drop kept track x (one this device does not play); only while such a track is kept */
    K_TOOL_COUNT
} KTool;
int k_seq_tool(KApp *app, KTool tool, int x, int y);
/* The history (D7): a value turned (one entry a turn), a step, a note put or taken by a step, the whole a
 * tool or a take or PRESETS kept (undo_*: one at a time, so an older whole stops the undo there). k_hist_undo / k_hist_redo: one press
 * (1 done); a value goes back through k_param_set and is told to the link (k_hist_set_tx: as K_ACT_PARAM_SET) */
int k_hist_undo(KApp *app);
int k_hist_redo(KApp *app);
void k_hist_value(KApp *app, KPage page, int i, int was);   /* (the core's value writers: was the value before, the track in hand's) */
void k_hist_lane(KApp *app, int t, int lane, int step);     /* a drum step switched (either way) */
void k_hist_note(KApp *app, int t, int slot, int put);      /* a note put (1) or about to be taken (0) by a step */
void k_hist_clear(KApp *app);                               /* (a song loaded: nothing to go back to) */
void k_hist_forget_sound(KApp *app, int t);                 /* track t's engine changed: its sound's values are other values now */
void k_hist_set_tx(void (*tx)(KApp *app, int t, int page, int item, int v));
int k_hist_can_undo(const KApp *app);
void k_seq_tool_revert(KApp *app);           /* the track the last tool changed, back as it was (undo_* kept: a tool tried, then let go) */
/* the tools' list (tools_open): its rows on the page in hand, a row's tool, and the tools' names and values */
/* a yes or no waits (the panel lights the keys that answer it): K_ASK_DIALOG SAVE yes, HOME no (a dialog, the tools' list, SAVE's
 * menu, NAME; 2026-11-22); 0 none */
enum { K_ASK_NONE, K_ASK_DIALOG };
int k_asks(const KApp *app);
int k_tools_page(const KApp *app);           /* the page in hand has tools (STEP DRUM ROLL SONG SOUND EDIT MIXER TRACKS FX) */
int k_tools_count(const KApp *app);
int k_tools_of(const KApp *app, KPage page, KTool *out, int max);   /* a page's tools, in their list's order: how many (0: none) */
KTool k_tools_item(const KApp *app, int row);
const char *k_tool_name(KTool tool);
int k_tool_vals(KTool tool, int drum);       /* how many values it takes: 0, 1 (x) or 2 (x, y) */
const char *k_tool_val_name(KTool tool, int which, int drum);
void k_tool_val_text(const KApp *app, KTool tool, int which, char *out, int n);
void k_tools_init(KApp *app);
int k_tool_turn(KApp *app, KTool tool, int which, int d);
int k_tool_range(const KApp *app, KTool tool, int which, int *lo, int *hi);   /* a value's ends; 0 none */
int k_tool_set(KApp *app, KTool tool, int which, int v);   /* set outright within them; 1 moved */
void k_tools_value(KApp *app, int which, int v);
/* the pattern a track plays and edits, 0 .. 3 (A .. D): the SEQ pages' ALGORITHM. 1 changed */
const uint16_t *k_lanes(const KApp *app, int t, int p);   /* a drum track's lanes in pattern p (the one in hand: lane_on) */
uint16_t *k_lanes_mut(KApp *app, int t, int p);
/* an outside drum's k-th value as lane `lane` of track t plays it (its own when the track keeps the drum's lanes, else the track's) */
int k_lane_val(const KApp *app, int t, int lane, int k);
int k_pattern_set(KApp *app, int track, int p);
/* the same as a player asks: while the patterns play (not a song) it waits for the next bar (KApp.pat_next), stopped it is taken
 * at once. p the one in hand: what waits is let go. 1: something changed */
int k_pattern_ask(KApp *app, int track, int p);
/* SONG's blocks (a desktop's selection): the chain's entry idx copied (op 0), pasted over (1), taken out (2); kind 1 (an entry). 1 done */
int k_song_block(KApp *app, int op, int kind, int idx);
/* scenes and the chain (kreisel_scene.c) */
int k_scene_used(const KApp *app, int s);
/* tracks past this device's, kept from the song (kreisel_song.c): how many, whether track t is one, and dropping one (1 dropped) */
int k_park_count(const KApp *app);
int k_park_has(const KApp *app, int t);
int k_park_kill(KApp *app, int t);
int k_scene_launch(KApp *app, int s, uint32_t time_ms);   /* K_ACT_SCENE: 1 something changed */
int k_scene_store(KApp *app, int s);         /* the combination sounding now (the patterns, the rests) into scene s; 1 done */
void k_scene_apply(KApp *app, int s);        /* scene s now: its patterns, its rests, scene_now (a stopped launch; the audio's at a bar) */
void k_scene_hand(KApp *app, int t);
void k_scene_find(KApp *app);                /* scene_now: the first scene that is what sounds, else -1 (a song loaded) */         /* a pattern changed by hand on track t: its rest lifted, scene_now let go if it differs */
int k_chain_len(const KApp *app);            /* the chain's entries (to the first of 0 bars) */
int k_chain_entry(const KApp *app);          /* SONG: the entry in hand (its column; the end's column: k_chain_len) */
int k_chain_insert(KApp *app, int at, int scene, int bars);   /* an entry put in at `at` (0..len), the later ones on; 1 done (not full) */
int k_chain_delete(KApp *app, int at);       /* 1 done */
void k_hist_begin(KApp *app, int s, unsigned bar0);   /* the audio began scene s (-1: none) after bar0 bars: a new entry of what has sounded */
void k_hist_bars(KApp *app, unsigned bars);  /* the audio's bars since PLAY: the last entry's counted on (past K_CHAIN_BARS: another) */
int k_chain_take(KApp *app);                 /* what has sounded since PLAY becomes the chain; 1 done */
/* GLO held (the FM-1's keys as scenes, mutes and solos): key id's light 0..64 (0 off), -1 when GLO is not held. White keys the scenes
 * (empty off, used a quarter, the one sounding full, the one waiting blinking 300 ms); black keys 16..19 the tracks' mutes (sounding full,
 * silenced by a solo or a rest a quarter, muted off), 20..23 their solos (lit while soloed) */
int k_glo_key_level(const KApp *app, int id);
/* REC's LED as the undo has it: K11 HOME held with an undo there: blinking (0.3 s on, 0.3 s off:
 * press REC to undo); K5 dim (16 of 64) while the last recording pass can be undone; -1 none (the panel's own: lit while armed) */
int k_undo_ready(const KApp *app);   /* the one undo slot holds something (HOME + REC would undo, or redo) */
int k_rec_led_level(const KApp *app, uint32_t now);
/* K6: "back to here": the value item i of the page in hand had before this touch began, while the touch is fresh (a turn within
 * K_GHOST_MS of the last), else -1 (none, or the value is there again). A turn after a longer pause begins a new touch */
#define K_GHOST_MS 1300u   /* (as the cards' hold, KFeel.hold_ms: the mark goes when the card closes) */
int k_ghost(const KApp *app, int i, uint32_t now);
void k_rec_pass(KApp *app, int t);
/* ROLL's notes by a selection (bit i: track t's note slot i; a desktop's, D6): moved ds steps and dn semitones together (refused whole, 0,
 * when one would leave the pattern or land on a note not moved), copied ds steps on (the copies' bits: 0 none fitted, refused whole),
 * removed. Each keeps the track for UNDO first (once a gesture: keep 0 after its first) */
int k_roll_shift(KApp *app, int t, uint64_t sel, int ds, int dn, int keep);
uint64_t k_roll_dup(KApp *app, int t, uint64_t sel, int ds);
int k_roll_remove_sel(KApp *app, int t, uint64_t sel);
void k_undo_keep_roll(KApp *app, int t);   /* track t's notes (and the pattern in hand's lanes) as they are, for UNDO: before ROLL's Time turns them */
int k_roll_time_value(const KApp *app, int t);   /* ROLL's Time shown: step * 12 + nudge of the note in hand (the step in hand * 12 when none) */
int k_roll_time(KApp *app, int t, int d);   /* ROLL's Time: the note in hand moved d twelfths of a step (the nudge, carrying into the next or the previous step); 1 if it moved */
void k_undo_keep_preset(KApp *app, int t);   /* K10: track t's sound as it is (a changed preset PRESETS is about to let go), for UNDO */   /* a live recording pass writes on track t: its notes and lanes kept for UNDO before the first write */
/* what waits for the bar (a pattern, a scene: the balloon's ring): steps left 16 .. 1 and beats left 4 .. 1; 0 when stopped */
int k_bar_left(const KApp *app, int *beats);
#define K_STRIP_MS 300u   /* GLO held so long: the strip of scenes and mutes rises from the bottom of the screen */
int k_strip_rise(const KApp *app, uint32_t now_ms);   /* how far it is up, 0 (none) .. 256 (all) */
#define K_HOME_TAP_MS 500u   /* HOME let go sooner: HOME (held longer: only its strip was looked at) */
int k_home_strip_rise(const KApp *app, uint32_t now_ms);   /* as k_strip_rise; 0 once HOME did a combo */
/* the selection and the clipboard (C3): one for every device. k_select: SONG's column (K_SEL_SCENE, idx the chain's entry),
 * DRUM's lane in hand (K_SEL_LANE, idx the lane: it is taken in hand); K_SEL_NONE the value in hand. k_edit: op 0
 * copy, 1 paste, 2 clear, on what is selected on the page in hand (else on the value in hand: clear its default); 1 done.
 * k_value_copy / k_value_paste: a value of a page's item (a menu's on another than the one in hand) */
enum { K_SEL_NONE, K_SEL_SCENE, K_SEL_ROW, K_SEL_LANE };
/* what the one clipboard holds (KApp.clip_kind): a paste takes only its own kind */
enum { K_CLIP_NONE, K_CLIP_NOTES, K_CLIP_LANE, K_CLIP_SOUND, K_CLIP_INSERTS, K_CLIP_VALUE, K_CLIP_SCENE, K_CLIP_ROW };
void k_select(KApp *app, int kind, int idx);
int k_selected(const KApp *app, int kind);   /* the index selected of that kind on the page in hand, -1 none */
int k_edit(KApp *app, int op);
int k_value_copy(KApp *app, KPage page, int i);
int k_value_paste(KApp *app, KPage page, int i);   /* SONG: op 0 copy, 1 paste, 2 clear a scene's column (kind 1) or a track's row (2) */   /* the list's row in hand: its value set (a slider) and tried at once */
unsigned k_euclid(int k, int rot);           /* k onsets spread over 16 steps (bit i: step i), turned rot steps later */
extern const uint16_t k_scale_masks[16];     /* SCL's scales: bit i, the note i semitones over the root */
/* External clock (kreisel_clock.c): the platform feeds MIDI realtime bytes; see kreisel_clock.h */

/* the link's live input (kreisel_link.h): the core tells it what was played, as given */
enum { K_LINK_NOTE, K_LINK_LANE, K_LINK_BEND, K_LINK_MOD, K_LINK_CC, K_LINK_COUNT };   /* NOTE: a = the note, b = its strength (0 off); LANE: a = the lane, b = its strength (0 off);
                                                 * BEND: a = 0..16383 (8192 the middle); MOD: a = 0..127; CC: a = the controller, b = its value */
void k_link_emit(const KApp *app, int kind, int a, int b);
void k_link_played(const KApp *app, int kind, int a, int b, int track);   /* played here, to be shown on the other screen (track -1: in hand) */
void k_dispatch(KApp *app, KAction action);        /* kreisel_link.c: k_dispatch_local, and with the link on the same action sent to the other screen */
void k_dispatch_local(KApp *app, KAction action);
#if K_WITH_SAMPLES
/* (Linux and macOS) the platform's look at an action first: 1 when it took it (the Sampler's page: REC records the input, PRESETS
 * step through the samples folder). Never the FM-1's */
extern int (*k_action_hook)(KApp *app, const KAction *action);
#endif
#define K_BOOM_MS 900u   /* Dynamite's fuse: the rings drawn, then the clear */
void k_tick(KApp *app, uint32_t time_ms);
void k_open_page(KApp *app, KPage page);
void k_set_battery(KApp *app, int level, int charging);   /* from the platform; level -1 hides it */
void k_arp_note(KApp *app, int track, int note, uint32_t ms);   /* from the platform: the arp just played `note` on `track` */
void k_set_track_peaks(KApp *app, const uint16_t *peaks, uint32_t ms);   /* from the audio: each track's peak since the last call (0..32767) */
void k_set_out_peak(KApp *app, int left, int right, uint32_t ms);   /* from the platform: the output's peaks since the last call, 0..32767
                                                 * (32767 the ceiling); the meter rises at once and falls ~30 dB a second */
void k_set_shown(KApp *app, int n);        /* from the device's profile, after k_init */
/* How a screen joins pages, from the device's profile (after k_init). The pages stay what they are (their values, a song); a wide
 * screen shows two at once. K_LAY_ENV_PAIR: ENV 1 and ENV 2 side by side, as one page (ENV 1's): its items 0 .. 7 ENV 1's, 8 ..
 * 15 ENV 2's; its rows ENV 1's two, then ENV 2's two; ENV 2 opens it. */
#define K_LAY_ENV_PAIR 1u
#define K_LAY_CONNECT 16u  /* the settings' Connect tab shown (every profile but the FM-1's, whose build has no MIDI choice: K_WITH_CONNECT) */
#define K_LAY_ROLL_CELLS 32u   /* the piano roll as cells under a cursor (a step and a pitch), no cards: a device that only moves a cursor (the
                                  * Zero). The FM-1 keeps its column and its knobs */
#define K_LAY_SHEET_CURSOR 256u   /* the action sheets (the tools) as a cursor's: a list of names, OK opens a
                                  * second box of its values (up / down a value, left / right turn it, OK does, BACK returns): the Zero, a pad */
#define K_LAY_SHEET_POINTER 512u  /* as a pointer's: the names on the rail, the row clicked open (a desktop); neither: a knobs device's (the FM-1) */
#define K_LAY_VEL_KEYS 2048u   /* the device reads its keys' strength (the FM-1): the settings' Velocity row */
#define K_LAY_USB_AUDIO 1024u   /* the device sends its sound over USB audio (the FM-1): the settings' USB level row */
#define K_LAY_ENGINE_LIST 32768u   /* the engine's selector on SOUND: its arrows dim at the ends of the list, its name a list to pick from (a pointer: the web) */
#define K_LAY_PAGE_WORDS 65536u   /* the pages named in words, one name for the sound page (Sound, Home, Roll; the FM-1's SYNTH, its button's SEL)
                                     * and one icon each in the list of all pages, MIXER not listed (HOME's key opens it): a pointer's (the web) */
#define K_LAY_NAME_FIELD 262144u   /* the platform writes a name in a field of its own over it (the web's input: D2): a double click on a name, a track menu's Name */
#define K_LAY_PAGE_TABS 131072u   /* the pages as tabs in the header, drawn by the platform (the web's HTML): a desktop's tempo goes to the right */
#define K_LAY_MENU_TRACKER 16384u   /* the list of all pages has a Tracker cell (SEQ's third press on the FM-1: the table view of the notes), for a device with no SEQ key to press three times */
#define K_LAY_NO_SLEEP 4096u   /* the device has no screen timer to set (a browser): no Screen off row */
#define K_LAY_NO_LEARN 8192u   /* the platform keeps no learned controls (a browser): no Learn row */
#define K_LAY_LEDS 64u   /* the device has LEDs (the FM-1): the settings' LEDs row (not on a screen without them) */
#define K_LAY_PRESET_POP 128u   /* the preset's name as a balloon on every page as PRESETS turns, none in the header (the FM-1: the header had
                                 * room for three letters) */
#define K_LAY_MIX_KEYS 8u  /* a keyboard alone (the Cardputer Zero): the mixer without cards, the arrows its strips and values, 1..4 its control
                            * */
#define K_LAY_SYNTH_ALL 4u /* a large screen with no knobs (the Switch): SOUND shows the whole engine, its EDIT half too, every
                           * control a target (no window of four, no cards) */
#define K_LAY_FX_ALGO 2u   /* the device turns the effect type with an encoder of its own (the FM-1's ALGORITHM): FX's rows are all
                            * parameters, P1 P2 P3 MIX, then P4 .. four a row; else TYPE P1 P2 MIX, then P3 .. */
void k_set_layout(KApp *app, unsigned lay);
int k_fx_item(const KApp *app, int item, int *slot, int *param); /* page index -> stored index; -1 TYPE, -2 MIX, -3 blank */
/* an insert's effect on the track in hand (0 NONE .. k_effect_count()): every way of picking one (ALGORITHM, < >, a list) goes
 * through these; a change marks the preset changed. step: d one way or the other, wrap: round the ends (NONE after the last). 1 changed */
int k_fx_type_set(KApp *app, int slot, int type);
int k_fx_type_step(KApp *app, int slot, int d, int wrap);
int k_page_tabs(const KApp *app, int *at);   /* the turns a page key gives the page in hand (its rows, its group's pages): the tabs beside the preset; 0: none */
int k_page_count(const KApp *app, KPage page);   /* the items a page has on this screen (k_param_count, or a pair's both) */
KPage k_item_page(const KApp *app, KPage page, int *index);   /* the page an item is of, its index there (a pair's ENV 2 items) */
int k_param_count(KPage page);             /* parameters the page has */
const KParamDesc *k_page_desc(KPage page);   /* the four descriptors of a ROLL, LFO, ARP, SCL or CLOCK page, else 0 */
KPage k_seq_page(const KApp *app);        /* the SEQ view of the selected track: DRUM for a drum engine, else STEP */
int k_is_drum(const KApp *app, int track);
int k_track_missing(const KApp *app, int track);
int k_track_newer(const KApp *app, int track);     /* missing because the song names a newer version of an engine that is here */
/* a page the track's engine does without (ORGAN, DRUM: no ENV 1, ENV 2, ENV DEST, LFO): shown as such, its knobs turn nothing */
int k_page_unused(const KApp *app, KPage page);   /* its engine is a plugin that is not here: silent, NO PLUGIN, its knobs still */
/* a drum lane's step (track, lane 0..K_LANES-1, step 0..15): every way of writing one (a key, a tap, a drag across, recording)
 * goes through these. 1 changed */
int k_lane_step_set(KApp *app, int track, int lane, int step, int on);
int k_lane_step_toggle(KApp *app, int track, int lane, int step);   /* (a toggle: that step the one in hand, cur) */
/* a step's condition (KApp.chance, K_COND_*): 0 always, 1 75 %, 2 50 %, 3 25 % (k_chance_pct), then the passes; set: 1 changed */
int k_chance(const KApp *app, int track, int pattern, int step);
int k_chance_set(KApp *app, int track, int pattern, int step, int c);
#define k_chance_pct(c) ((c) < 4 ? 100 - 25 * ((c) & 3) : 100)
int k_cond_pass(int c, unsigned pass);   /* a condition on the pattern's pass (0 its first): 1 it may sound (the chances: 1, their dice apart) */
/* the step data (kreisel_step.c). A step of track t is at = pattern << 4 | step; a drum track's lane l.
 * All 1 changed (or done), 0 not (full, nothing there, out of range) */
int k_lock_find(const KApp *app, int t, int at, int lane, int k);    /* the lock's slot, -1 none */
int k_lock_set(KApp *app, int t, int at, int lane, int k, int v);    /* a new one refused when the pool is full (nothing taken back) */
int k_lock_clear(KApp *app, int t, int at, int lane, int k);         /* k < 0: every lock of the step (its lane) */
int k_locks_at(const KApp *app, int t, int at, int lane);            /* the step's locks (a drum track: its lane's) */
int k_locks_free(const KApp *app);
int k_hitx_free(const KApp *app);
int k_step_fx(const KApp *app, int t, int at, int lane);            /* the step's timing: a synth step's first note's, a drum hit's (0 none) */
int k_step_fx_set(KApp *app, int t, int at, int lane, int fx);      /* every note of the step, or the drum hit (refused: no note, pool full) */
int k_lane_strength(const KApp *app, int t, int p, int lane, int s);   /* 0 weak, 1 normal, 2 strong */
int k_lane_strength_set(KApp *app, int t, int p, int lane, int s, int v);
int k_step_copy(KApp *app, int t, int from, int to);                 /* step from onto step to of the pattern in hand (a drum track: the lane
                                                                      * in hand's hit): notes, locks, timing, strength, condition */
void k_step_forget(KApp *app, int t, int at, int lane);             /* a step switched off: its locks and timing let go */
void k_locks_prune(KApp *app);                                       /* locks and extras of steps that no longer sound let go */
/* motion (kreisel_motion.c): a value set at a step and held, separate from a lock */
int k_motion_find(const KApp *app, int t, int at, int lane, int k);
int k_motion_set(KApp *app, int t, int at, int lane, int k, int v);   /* 0 refused (full, or out of range) */
int k_motion_del(KApp *app, int i);                                    /* the pool slot; 0 none */
int k_motion_rows(const KApp *app, int t, int pat, uint8_t *idx, int max);   /* pool slots of that track and pattern, by step then value */
int k_motion_targets(const KApp *app, int t);                          /* values a motion event can name, 0 .. n-1 */
int k_motion_target(const KApp *app, int t, int n, int *lane, int *k);  /* the n-th: lane and lock value; 0 none */
const char *k_motion_name(const KApp *app, int t, int k);              /* a short name of lock value k */
int k_motion_base(const KApp *app, int t, int lane, int k);
int k_motion_key(const KApp *app, KPage page, int i, int *lane, int *k); /* the page item as a motion value; 0 it is not one */
void k_motion_record(KApp *app, KPage page, int i);                    /* REC and playing: the value just turned, at the step playing */
void k_motion_snap(KApp *app);                                         /* keep the sound's own values before a recorded turn */
void k_motion_restore(KApp *app);                                      /* the recording pass ended: those values back */
int k_motion_free(const KApp *app);
/* automation: one kind of point in three modes; a hold or smooth point is a motion event, a step point a lock */
#define K_AUTO_HOLD 0     /* held until the next point of its value */
#define K_AUTO_LOCK 1     /* its step only (a lock) */
#define K_AUTO_SMOOTH 2   /* glides to the next point of its value */
typedef struct { uint8_t mode, idx, at, lane, k; int16_t v; } KAutoRow;   /* one point of a pattern: mode K_AUTO_*, idx its pool slot (the
                                                                            * locks' for K_AUTO_LOCK, else the motion's), lane without flags */
int k_auto_rows(const KApp *app, int t, int pat, KAutoRow *out, int max);
int k_auto_mode(KApp *app, int t, const KAutoRow *row, int mode);   /* the point in another mode (moved between the pools); 0 refused (full) */
void k_motion_clear(KApp *app, int t, int pat);   /* the track's motion events of that pattern */
int k_step_sounds(const KApp *app, int t, int at, int lane);         /* a note starts there (a drum track: the lane hits there) */
/* holding a step (the knobs on that step alone): every device's way. hold: step s of the pattern in hand (-1: let go; a let go with
 * no turn switches it, as a press did before). While held: k_hold_turn the card k turned (a drum track's K1 the strength), k_hold_reset
 * its lock taken off, k_hold_nudge / k_hold_ratchet the timing, k_hold_copy step s onto another */
void k_hold(KApp *app, int s);
int k_hold_turn(KApp *app, int k, int d);
int k_hold_reset(KApp *app, int k);
int k_hold_nudge(KApp *app, int d);
int k_hold_ratchet(KApp *app, int d);
int k_hold_copy(KApp *app, int to);
int k_hold_cards(const KApp *app);   /* the cards a held step shows (the page's window) */
int k_hold_lock_k(const KApp *app, int card);   /* the lock's k card `card` stands for, -1 none (a drum track's K1: the strength) */
int k_step_on(const KApp *app, int track, int step);   /* the track sounds on that step (a note, or any lane) */
int k_track_audible(const KApp *app, int track);   /* not muted, and (if any track is soloed) soloed */
void k_mute_toggle(KApp *app, int track);          /* M (the mixer's, GLO + a black key): every way of muting goes through it */
void k_solo_toggle(KApp *app, int track);          /* S, the same */
void k_init_released(KApp *app);   /* k_init, the notes still sounding let go (their note-offs queued again after the reset) */
int k_take_note(KApp *app, KNoteEv *out);          /* the next live note (keys, MIDI in) for the sound; 0 when there is none */
void k_bend_in(KApp *app, int v14);
void k_knob_in(KApp *app, int slot, int v127);     /* a controller's knob: the slot-th knob of the page in hand to v (0 .. 127 its range) */
void k_knob_turn(KApp *app, int slot, int delta);  /* a controller's endless encoder: the slot-th knob turned */
void k_level_in(KApp *app, int t, int v127);       /* a controller's fader: track t's level (-1: the track in hand's) */                /* a MIDI pitch bend in (0 .. 16383, 8192 none): the track in hand's */
void k_note_in(KApp *app, int note, int vel);
/* a touch surface's drum pad (draw_surface.c): lane 0..7 of the track in hand struck (vel 1..127) or let go (0), as a key's lane
 * is, without the General MIDI numbers k_note_in maps; armed, it is written at the step */
void k_lane_hit(KApp *app, int lane, int vel);
/* the modulation wheel (a surface's strip, MIDI CC 1): 0..127 onto the track in hand's first macro (HOME's), through its value's
 * own range (the preset decides what the macro moves) */
void k_mod_in(KApp *app, int v127);      /* a MIDI note in (vel 0 = off): sounds on the selected track; armed, it is written like a key */
void k_cc_in(KApp *app, int cc, int value);       /* a MIDI control change: CC 7 level, 10 pan, 16..19 the macros of the track in hand */
/* the piano roll of pattern p of track t: its notes (KApp.roll), steps[t][p] kept with them. add: a note (the same step and pitch
 * there already: that one, its length and velocity set); the slot, -1 when full. at: the note sounding at step s on pitch n (it
 * starts there or reaches over it), -1 none. set: moved and sized (clamped to the bar). clear: the notes starting at step s */
int k_roll_add(KApp *app, int t, int p, int step, int note, int len, int vel);   /* (K8: no room left: -1, and the balloon FULL shakes) */
int k_roll_left(const KApp *app, int t);
/* the battery is low (its picture red; K9: the song's changed dot red too: save now): known, 1 or 0 of 4, not on USB power */
static inline int k_battery_low(const KApp *a) { return a->battery >= 0 && a->battery <= 1 && !a->charging; }   /* K8: the notes track t still has room for (of K_ROLL_NOTES, its four patterns together) */
#define K_ROLL_FEW 8   /* K8: this few left or fewer: STEP and ROLL show the count */
int k_roll_at(const KApp *app, int t, int p, int step, int note);
void k_roll_set(KApp *app, int t, int slot, int step, int note, int len);
void k_roll_remove(KApp *app, int t, int slot);
void k_roll_clear(KApp *app, int t, int p, int step);
int k_roll_count(const KApp *app, int t, int p, int step);   /* the notes starting at step s of pattern p */
void k_roll_fill(KApp *app, int t, int p, unsigned bits, int note);   /* pattern p as bits says: a note (length 1, velocity 100) a step */
void k_roll_select(KApp *app, int t, int slot);   /* the note in hand (its step the one in hand, its NOTE LEN VEL ROLL's knobs); -1 none */
void k_preview(KApp *app, int note, int on);      /* a note heard on the track in hand, not written (the roll's finger on a note) */
int k_key_pitch(const KApp *app, int id);   /* the note key id plays on a ROLL page (F3 and up from the lowest key, by the octave) */
/* SCL on the keys (kreisel_play.c): QNT's values; the note n (a key's, or MIDI's) plays as k_play_note (-1: silent, White's black
 * keys), oct the semitones the octave buttons add; k_key_scale: key id on the scale (1), its root (2), or not lit by it (0) */
enum { K_QNT_OFF, K_QNT_SNAP, K_QNT_WHITE, K_QNT_SEQ, K_QNT_SEQT };
int k_scale_snap(int n, int root, unsigned mask);
int k_scale_map(int qnt, int root, int scl, int trn, int n, int oct);
int k_play_note(const KApp *app, int t, int n, int oct);
int k_chord_notes(const KApp *app, int t, int root, uint8_t *out, int max);   /* the notes a key plays: 1, or a chord. root already mapped */
int k_key_scale(const KApp *app, int id);
/* A knob's speed (kreisel_play.c): n detents of knob k at ms as the steps they move, by the time since its last detent the same
 * way (K_KNOB_SPEED's table: slow 1 a detent, fast up to 8); a few values (enums, notes, small ranges) stay one a detent in
 * k_ref_turn whatever this gives */
int k_knob_speed(uint32_t gap_ms);
/* Tap tempo (kreisel_play.c; the FM-1: SEQ held + PLAY tapped): a tap at ms; from the second the tempo is the mean of the last
 * three gaps (four taps), whole BPM in 40 .. 240; a pause over K_TAP_PAUSE_MS starts again. Not while an outside clock leads.
 * Returns the taps counted (1 .. 4) */
#define K_TAP_PAUSE_MS 2000u
int k_tap_tempo(KApp *app, uint32_t ms);
/* A key's strength from a device's reading (kreisel_play.c): mode K_SET_VELOCITY's (0 Fixed: 100), raw the reading (the FM-1's
 * lowest driven ADC value of the key since it went down, 1023 open, falling as it is pressed; < 0: none, 100) */
int k_key_velocity(int mode, int raw);
int k_knob_accel(KApp *app, int k, int n, uint32_t ms);
int k_factory_count(uint32_t engine_uid);              /* the factory presets of an engine (presets_factory.c) */
const char *k_factory_name(uint32_t engine_uid, int n);
void k_track_engine(KApp *app, int t, int engine);     /* track t onto that engine, as ALGORITHM does (PRESETS across engines) */
int k_factory_apply(KApp *app, int t, int n);          /* track t's engine's n-th factory preset onto it; 0 done */
int k_factory_check(char *bad, int len);               /* (tests) the words of the factory presets that set nothing; 0 all right */
int k_key_lit(const KApp *app, int id);     /* key i of the bed is lit: step i of the page in hand (STEP, or the lane in hand on DRUM) */
int k_key_playing(const KApp *app, int id);   /* key i is the step playing on a drum track (its steps are the white keys, on every page) */
int k_page_rowed(KPage page);              /* SELECT steps the page a row of cards at a time (the mixer, the synth, the inserts) */
KVal *k_param(KApp *app, KPage page, int i);          /* where parameter i of a page lives: the mixer's run across the tracks */
int k_param_get(const KApp *app, KPage page, int i);
int k_param_reset(KApp *app, KPage page, int i);
int k_name_char(KApp *app, int what, int track, int pos, int ch);   /* K_ACT_NAME's: 1 when the name changed */
int k_param_set(KApp *app, KPage page, int i, int v);   /* set outright, kept within its range (a paste); 1 done, 0 not a value to set */   /* the value back at its default (option-click); 1 done, 0 nothing there to reset */
int k_synth_all_sub(const KApp *app, KPage page, int i, KPage *page_out, int *item_out);   /* the Switch's SOUND: an ENV / LFO item */
/* The values' table (src/kreisel_param.c): every value a track, the song or the device keeps has an id, and one entry says where
 * it lives, its range, its default (what a reset gives), how it is shown (KF_*) and where a turn stops on the way across (a
 * bipolar's 0, a pan's centre, a fader's 0 dB). An engine's values and an effect's take their range and format from its
 * descriptor (KEngine.edit), so the entry says only where. A page's item (page, i) is a lookup into it: k_param_ref. */
typedef enum {
    K_P_RAW,                                   /* a slot past what a page has (params[t][page][i]): 0..100, nothing else */
    K_P_ENG,                                   /* + k: the k-th parameter of the track's engine (a drum's: its lane in hand's) */
    K_P_ENV1 = K_P_ENG + K_ENGINE_PARAMS,      /* + 0..3: ENV 1's ATK DEC SUS REL (PHASE: its DCW) */
    K_P_ENV2 = K_P_ENV1 + 4,                   /* + 0..3: ENV 2's DLY HOLD CRV AMT */
    K_P_PH_DCO = K_P_ENV2 + 4,                 /* + 0..3: PHASE's DCO, A D S R (kept in ENV 2's items 4 .. 7) */
    K_P_PH_DCA = K_P_PH_DCO + 4,               /* + 0..3: PHASE's DCA, A D S R (kept where ENV 2's own are) */
    K_P_DEST = K_P_PH_DCA + 4,                 /* + 0..3: where ENV 1 goes (PIT FLT SHP) and ENV 2 (AMP): 50 none */
    K_P_KIT_ENV = K_P_DEST + 4,                /* + 0..3: a drum lane's ATK PDEP PTIM CLIK, as ENV 1 shows them */
    K_P_LFO = K_P_KIT_ENV + 4,                 /* + 0..15: the LFO (k_page_desc; 9 .. 15 an engine's own targets, K_LFO_OWN) */
    K_P_ARP = K_P_LFO + 16,                     /* + 0..3 */
    K_P_SCL = K_P_ARP + 4,                     /* + 0..3 */
    K_P_BPM = K_P_SCL + 4, K_P_SWING, K_P_CLOCK_SRC,   /* the song's (KApp.bpm, swing, clock_src) */
    K_P_CHANCE,                                /* STEP's and DRUM's fourth card: the step in hand's chance (KApp.chance, 2026-11-12) */
    K_P_ROLL_TIME, K_P_ROLL_NOTE, K_P_ROLL_LEN, K_P_ROLL_VEL,   /* ROLL: the step in hand, the next note's */
    K_P_LEVEL, K_P_PAN, K_P_SEND1, K_P_SEND2,  /* a track's strip on the mixer */
    K_P_BUS1, K_P_BUS2 = K_P_BUS1 + 4,         /* + 0..3: a bus (the song's, kept with track 1) */
    K_P_FX = K_P_BUS2 + 4,                     /* + 0..23: an insert's value, by where it is stored (k_fx_item) */
    K_P_COLOR = K_P_FX + K_FX_ITEMS,           /* a track's colour */
    K_P_ARP_HOLD,                              /* ARP's fifth: Hold (2026-11-21; last, the ids before it as they were) */
    K_P_COUNT
} KParamId;
/* an item looked up: the value's id, the track it is of, where (a slot of K_P_RAW, an engine's k), and how the item shows it */
typedef struct { uint8_t id, track, page, idx, view; } KParamRef;
#define K_V_DEAD 1u     /* nothing there (an insert's empty row): not set, reset, turned or shown */
#define K_V_NOTURN 2u   /* not turned (SOUND past its half, where EDIT has the rest) */
#define K_V_NOSHOW 4u   /* its value not shown (the same) */
#define K_V_PLAIN 8u    /* shown as 0..100 with no centre (ENV 2's blank rows past LVL) */
#define K_V_C50 16u     /* a turn stops at 50 (PHASE's DCW and DCA where ENV's destinations are on other engines) */
#define K_NO_CENTER (-999)
/* a value's properties as they are now: d its range, format and names (an engine's, an effect's own), lo .. hi what it is kept
 * in, reset what a reset gives, center where a turn stops (K_NO_CENTER none) */
#define K_PF_PRESET 1u       /* part of a sound (a preset): a turn marks the preset changed */
#define K_PF_DIRTY_SET 2u    /* set outright, it marks the preset changed */
#define K_PF_DIRTY_RESET 4u  /* reset, the same */
#define K_PF_NOSET 8u        /* not set outright (an insert's effect, ROLL's step) */
#define K_PF_NORESET 16u     /* not reset (an insert's effect and mix, a colour, ROLL's step) */
#define K_PF_COARSE 32u      /* turned as it comes, never a step at a time (an effect's values) */
typedef struct { KParamDesc d; int16_t lo, hi, reset, center; uint8_t flags; } KParamProps;
KParamRef k_param_ref(const KApp *app, KPage page, int i);
KVal *k_param_at(KApp *app, KParamRef r);
int k_param_props(const KApp *app, KParamRef r, KParamProps *out);   /* 0: nothing to set, turn or show (no plugin, past the engine's) */
int k_ref_set(KApp *app, KParamRef r, int v);      /* k_param_set's */
int k_ref_reset(KApp *app, KParamRef r);           /* k_param_reset's */
void k_ref_turn(KApp *app, KParamRef r, int delta);   /* a turn (add_param_raw): within its range, a step a detent where few values */
int k_ref_center(const KApp *app, KParamRef r);
/* the held cards (the UI): card k's value ref (on the lock row), whether it is locked and its value (base: the track's own) */
int k_hold_card(const KApp *app, int k, KParamRef *ref, int *locked, int *value, int *base);
int k_params_visible(const KApp *app);     /* min(shown, the page's) */
void k_set_bounds(KApp *app, KNodeKind kind, int index, KRect bounds);
int k_hit_focus(const KApp *app, int x, int y);
KRect k_focus_rect(const KApp *app);
const char *k_page_name(KPage page);
const char *k_group_name(KPageGroup group);
int k_menu_count(const KApp *app);
const char *k_tip_full(const char *label);   /* pagedefs.c: a card's abbreviation as a full name; 0 if it is none */
const char *k_tip_named(const char *key);    /* a control's tooltip by its key ("glo", "play", "engine" ...) */
void k_open_tracker(KApp *app);   /* the table view of the notes (the tracker: SEQ's third press), on the track in hand's sequence page */
int k_menu_tracker(const KApp *app, int i);   /* 1: cell i of the list of all pages is the Tracker view (K_LAY_MENU_TRACKER; the last one) */
int k_page_hidden(const KApp *app, KPage page);   /* the track's engine has no such page (K_NO_AMP_PAGE: ENV 1): the page key and the menus skip it */
int k_lfo_slot(const KApp *app, int item);       /* where the LFO page's item is kept (its params slot, and its descriptor in k_page_desc): the item itself, unless it is an engine's own target */
int k_lfo_own(const KApp *app);                  /* the track's engine has its own LFO targets (K_LFO_OWN): the LFO page's items 4 .. 10 are its */
int k_page_folded(const KApp *app, KPage page);   /* folded into another on this screen (a big one: EDIT, ENV, LFO into SOUND) */
/* the settings (HOME held, after Felucca's MENU): rows in tabs, a value each (an action: CLEAR ALL, asked twice) */
#define K_SETTING_TABS (3 + K_WITH_CONNECT)
const char *k_setting_name(int i);
const char *k_setting_value(const KApp *app, int i);
int k_setting_tab(int i);                  /* the tab a row is in */
int k_setting_tabs(const KApp *app);       /* the tabs shown (Connect: K_LAY_CONNECT) */
int k_setting_visible(const KApp *app, int i);   /* row i shown on this device (LEDs: K_LAY_LEDS; Connect's: K_LAY_CONNECT) */
int k_setting_first(const KApp *app);      /* the first row shown */
#ifndef K_PAGE_BALLOON
#define K_PAGE_BALLOON 0   /* a new page naming itself in a balloon at the top: hidden (not wanted; the code kept, 1 shows it) */
#endif
const char *k_setting_tab_name(int tab);
KPage k_menu_page(const KApp *app, int option);

#endif
