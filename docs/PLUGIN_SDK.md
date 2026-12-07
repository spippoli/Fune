# Plugin SDK and API

How to write a sound engine for Kreisel and how the host takes it in. The reasons behind the rules are in
[PLUGINS.md](PLUGINS.md); this page is the reference.

**Status (2026-11-05).** The record, the descriptor, the DSP interface, the needs check and the registry are in place and
tested. **On a desktop (SDL, libretro) a plugin is a shared library loaded at start** (below: *Building one*); the first is
FM2 (`plugins/fm2`), tested by `tests/plugin_test.c`. On the FM-1 a plugin is still built into the firmware: loading one from
its flash (installed from the web IDE) is not done yet. Effects (`K_PLUG_EFFECT`) have a mono Q15 DSP ABI and play in the
track inserts. A plugin draws nothing: the host shows it with the vanilla view.

## The parts of a plugin

A plugin is three things, and nothing else:

| Part | Type | Header | What it is |
| --- | --- | --- | --- |
| Record | `KPlugin` | `src/kreisel_plugin.h` | Its kind, version, what it needs; points at the other two |
| Descriptor | `KEngine` | `src/kreisel_engine.h` | Its name, id, parameters, macros, pages: what the host shows |
| DSP | `engine_t` | `src/kreisel_engine_types.h` | How it sounds: integer audio code |

**A plugin draws nothing.** The host builds the vanilla view from the parameter descriptor. Built-in engines may have
custom views owned by the host (`src/ui/draw.c`), but outside plugins always use the host's vanilla UI on every device.

## The record: `KPlugin`

```c
typedef struct {
    uint32_t size;          /* sizeof(KPlugin) as the plugin was built */
    uint16_t abi;           /* K_PLUGIN_ABI (1) */
    uint16_t version;       /* the plugin's own version (a song keeps it beside the id) */
    uint8_t kind;           /* K_PLUG_SYNTH (notes) or K_PLUG_DRUM (lanes) */
    const KEngine *desc;    /* the descriptor; desc->uid is its identity */
    const void *dsp;        /* a synth's `const engine_t *` */
    /* what it needs (0: not said) */
    uint32_t fs;            /* the sample rate its DSP was built for; 0 any */
    uint32_t ram;           /* bytes of state it keeps, all parts and voices together */
    uint16_t cost;          /* microseconds one voice takes a 32-sample block on the FM-1 */
    uint16_t needs;         /* K_NEED_FLOAT if it uses floating point */
    const uint8_t *lane_notes;   /* a synth that is a drum: the note each lane plays (8); 0: General MIDI's */
} KPlugin;
```

- **The record only grows at its end.** A field added later reads 0 in an older record, and 0 always means "what the
  interface did before". `size` says how much of the record the plugin knows; a record of `K_PLUGIN_SIZE_1` bytes (before
  the needs) is still taken.
- **Say what you need, never which devices you are for.** Each device has its room (`KDeviceCaps`). The installer compares
  your needs with a device's room before it sends the plugin, and the host compares them again when it registers the
  plugin. A new device then needs no change to any plugin.

| Device | `fs` | RAM for plugins | `cost` budget a track | Floats |
| --- | --- | --- | --- | --- |
| FM-1 | 44100 | 16 KB | 120 us (6 voices: 20 us a voice) | no |
| SDL, web | 44100 | 1 MB | 2000 us | yes |

## The descriptor: `KEngine`

```c
typedef struct {
    const char *name;             /* "FUZZ": shown on the engine bar and the cards */
    uint32_t uid;                 /* K_UID('f','u','z','z'): its identity, forever */
    const char *page_title[3];    /* names of its rows of four ("" goes with the engine's own) */
    KParamDesc edit[K_ENGINE_PARAMS];   /* up to 20 parameters */
    uint8_t drum;                 /* 1: plays lanes (a drum), not notes; a SYNTH may say so of itself (below) */
    const char *lanes[10];        /* a drum: its lanes, two letters each ("BD"); the host plays eight */
    uint8_t macro[4];             /* four of its parameters (indexes): HOME's first row of cards */
    uint8_t nparams;              /* how many of edit[] it has */
    uint8_t page2;                /* edit[0 .. page2-1] on SOUND (after ENGINE), the rest on EDIT */
    uint8_t nomod;                /* K_NOMOD_FILTER, K_NOMOD_SHAPE: host modulation it does not read */
    uint8_t gate;                 /* 1: picked at its defaults, the track's ENV 1 becomes a gate */
} KEngine;
```

### The id

`K_UID(a, b, c, d)`: four printable characters. **Upper-case letters and digits only are Hügelton Instruments'** (the
built-in `KANL`, `KPHS`, `KTRI`, `KLOF`, `KOGN`, `DRUM`). Yours must have at least one lower-case letter. The id never
changes and is never given to another engine: a song names its engines by id, so a missing or changed engine can never be
mistaken for another.

### Parameters: `KParamDesc`

```c
typedef struct {
    const char *label;            /* about four capitals: it sits beside an icon on the smallest card */
    uint8_t fmt;                  /* KF_* */
    int16_t min, max, def;
    const char *const *names;     /* KF_ENUM: a 0-terminated list */
    const char *unit;             /* KF_INT / KF_ENUM: an optional unit ("ct") */
} KParamDesc;
```

| `fmt` | Shown as | Notes |
| --- | --- | --- |
| `KF_INT` | the number (and `unit`) | |
| `KF_PCT` | 0 .. 100 % of its range | most knobs: `0, 127` |
| `KF_BIPCT` | -100 .. +100 % | from the middle |
| `KF_SEMI` | +7st | a knob from the middle |
| `KF_ENUM` | one of `names` | a rotary switch; a few names get marked places |
| `KF_ONOFF` | On / Off | drawn as a switch |
| `KF_CUTOFF`, `KF_TIME`, `KF_DB`, `KF_NOTE`, `KF_OCT` ... | in their unit | see `kreisel_engine.h` |
| `KF_LINK_FENV` | the host's ENV 1 -> filter amount | the slot is not yours: it stands for the host's value, so a filter engine can show it on its EDIT row |

- Labels: keep them to about four letters ("CUT", "DCAY"); `tests/ui_test.c` checks the built-in ones.
- Order: put the sound sources first (SOUND, before `page2`) and the shaping (filter, amp: EDIT) after.
- An enum's values are clamped to its names, whatever `max` says. The host never trusts a stored value.

### Pages and rows

SOUND shows `edit[0 .. page2-1]` from K1 (the engine is picked with ALGORITHM, not a knob of the rows), four a row (a row a knob set, SELECT moves between rows; ALGORITHM picks the engine). EDIT shows
`edit[page2 ..]`. The host's own pages (ENV 1, ENV 2, LFO, FX) follow every engine. Keep each page to three rows: on the
FM-1 a page fits one screen.

### Host modulation: `nomod`, `gate`

The host modulates every voice: pitch (ENV 1, LFO, bend), a cutoff offset and a shape offset (ENV 1 and LFO destinations FLT
and SHP), and the amplitude. If your DSP does not read `vmod_t.cutoff` or `vmod_t.shape`, set `K_NOMOD_FILTER` /
`K_NOMOD_SHAPE`: the host still lets those destinations turn but shows them dim. An organ-like engine sets `gate = 1`: when
it is picked at its defaults the track's ENV 1 becomes a gate (attack 0, sustain full, a short release).

## The DSP: `engine_t`

Your engine is an `engine_t` (`src/kreisel_engine_types.h`); the host calls these members:

| Member | When | Required |
| --- | --- | --- |
| `render(t, v, out, n, m)` | each block of `n` (32) samples, for each sounding voice | yes |
| `note_on(t, v)` | a voice starts (set its phases and state) | no |
| `block(t)` | once a block and part, before its voices (shared state: an LFO, a rotor) | no |
| `amp(t, v, adsr)` | once a control tick: your own amplitude curve from the ADSR value (Q15) | no |
| `keep` | bits of `v->s[]` kept when a sounding voice is retriggered | no |

Other `engine_t` members (`ownenv`, `done`, `post`, `keys`, `mem` ...) are not called by Kreisel yet; leave them 0.

### Reading your parameters

Your parameters arrive in the part's array, `t->p[P_E0 + k]` for `edit[k]`, as stored (the host clamps them to your
range). Read them once per block, outside the sample loop.

### `render`

```c
void render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m);
```

- `m->inc`: the phase increment of the note (32-bit phase, 2^32 a cycle); `m->pitch16` the pitch in 1/16 semitone;
  `m->fine` a residual detune (1/4096).
- `m->cutoff`, `m->shape`: the host's modulation, `0 .. 127 << 8`, to add to your own (see `nomod`).
- Add your output into `out[i]` (do not overwrite: voices sum), through `voice_amp(s, m, i)`, which applies the envelope,
  the velocity and the LFO's amplitude. Keep `s` about +-16000 (Q15 with headroom).
- Per-voice state: `v->ph[0..2]` (phases) and `v->s[0..7]` (filters, envelopes, noise). Anything larger: your own arrays,
  indexed by part and voice, and counted in `KPlugin.ram`.

### Rules for the DSP

- **Integers.** No `float` on the FM-1 (a float operation is a library call there; `K_NEED_FLOAT` if you must). Multiply is
  not free either: hoist what you can out of the sample loop.
- **No divide in the sample loop.** Take reciprocals once a block.
- **No allocation, no I/O, no blocking.** The audio runs on an interrupt with a hard deadline (a block is 726 us at 44.1 kHz).
- **The sample rate is fixed at build time** (`FS`, 44100). Declare it in `KPlugin.fs`.
- Helpers from `dsp.c`: `sine_i(ph)`, `osc_saw(ph, inc)`, `osc_pulse(ph, inc, pw)` (band-limited), `osc_tri(ph)`,
  `softclip(x)`, `noise32(&state)`, `mulq15(a, b)`, `cents_inc(pitch16, cents, fine)`, `pitch_inc(pitch16)`, the SVF
  `tsvf_coef()`.

## Registering

```c
int k_plugin_register(const KPlugin *plugin);   /* its index, or K_PLUG_E_* */
void k_plugin_set_caps(const KDeviceCaps *caps); /* the platform's room, at start */
int k_plugin_fits(const KPlugin *p, const KDeviceCaps *c, uint32_t used); /* the installer's check */
```

The registry copies the record; your descriptor and DSP must outlive it. Up to `K_PLUGIN_SLOTS` (8) plugins sit after the
built-in engines; SOUND's ENGINE knob steps through them all.

| Refusal | Why |
| --- | --- |
| `K_PLUG_E_NULL` | no record or no descriptor |
| `K_PLUG_E_ABI` | another `abi`, or a record shorter than `K_PLUGIN_SIZE_1` |
| `K_PLUG_E_UID` | not four printable characters, or no lower-case letter (Hügelton's space) |
| `K_PLUG_E_TAKEN` | the id is there already |
| `K_PLUG_E_KIND` | missing DSP for a synth/effect; a drum with no lanes |
| `K_PLUG_E_DESC` | a bad range or default, a macro past `nparams`, `page2` past `nparams` |
| `K_PLUG_E_FULL` | all slots taken |
| `K_PLUG_E_RATE` / `RAM` / `CPU` / `NEED` | it does not fit this device |

## What the host does with it

- **Songs** keep, per track, your id, your `version` and the values by parameter. Rearranging the built-in engines, or
  installing others, never changes what a song plays.
- **A missing plugin** (a song names an id that is not installed): the track says NO PLUGIN, keeps your values untouched and
  writes them back on save, and plays its notes with a plain sine meanwhile. Installing the plugin brings the sound back.
- **Switching engines** keeps each engine's values for the track; switching back restores them.
- **Screens**: the vanilla view on every device. ENV 1 and ENV 2 sit side by side on a wide screen (320 x 180); that is the
  host's business, not yours.

## Building one (a desktop)

Include `sdk/kreisel_sdk.h` (one header: the descriptor and the record, the DSP interface, the parameter slots `P_E0 ..`, a
part as an engine sees it, and the host's integer helpers and tables, compiled into the plugin) and export one function:

```c
#include "kreisel_sdk.h"
/* ... the descriptor, the engine_t, the KPlugin record (as below) ... */
KREISEL_PLUGIN_EXPORT const KPlugin *kreisel_plugin(void) { return &MY_PLUGIN; }
```

Build it as a shared library with `sdk` and `src` on the include path (the repository's
CMake builds `plugins/fm2` so: `build/plugins/fm2.so`). Put it in `~/.kreisel/plugins/` for the SDL build, or in
`<the frontend's system folder>/kreisel/plugins/` for the libretro core: the host opens every `.dylib`, `.so` or `.dll` there
before it loads the song (`k_plugin_load_dir`, `src/kreisel_plugin_load.c`), registers what `kreisel_plugin()` returns
(checked against the device's room) and keeps it open. A song that names a plugin that is not there keeps its track as
NO PLUGIN and plays a sine; put the library back and the song finds it again.

## A minimal synth

```c
/* a sine with a fold: two parameters */
static const KEngine FOLDY_DESC = {
    .name = "FOLDY", .uid = K_UID('f', 'o', 'l', 'd'), .page_title = {"", "", ""},
    .edit = {{"FOLD", KF_PCT, 0, 127, 0, 0, 0}, {"LVL", KF_PCT, 0, 127, 110, 0, 0}},
    .macro = {0, 1, 0, 1}, .nparams = 2, .page2 = 1,
    .nomod = K_NOMOD_FILTER | K_NOMOD_SHAPE,
};
static void foldy_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const int32_t fold = t->p[P_E0] * 300, lvl = t->p[P_E1] * 258;   /* once a block */
    uint32_t ph = v->ph[0], i;
    for (i = 0; i < n; i++) {
        int32_t x = sine_i(ph) + mulq15(sine_i(ph), fold);
        while (x > 32767 || x < -32767) x = x > 32767 ? 65534 - x : -65534 - x;   /* fold back */
        out[i] += voice_amp(mulq15(x, lvl) >> 1, m, i);
        ph += m->inc;
    }
    v->ph[0] = ph;
}
static const engine_t FOLDY_DSP = {.name = "FOLDY", .render = foldy_render};
static const KPlugin FOLDY = {sizeof(KPlugin), K_PLUGIN_ABI, 1, K_PLUG_SYNTH, &FOLDY_DESC, &FOLDY_DSP,
                              44100, 0, 6, 0};   /* 44.1 kHz, no state of its own, ~6 us a voice, integers */

/* at start, after k_plugin_set_caps(): */
if (k_plugin_register(&FOLDY) < 0) { /* refused: see the table above */ }
```

## Still to come

- Loading plugins from the User DSP flash area, installed over USB from the web IDE (the installer checks
  `k_plugin_fits` against the device's room first).
- Effect buses: track inserts are supported; shared effect buses are not yet plugin-routed.
- `NEEDS UPDATE`: a plugin whose parameter table changed in a way it does not declare compatible.
- Measuring `cost` on the device for you (a console command), instead of declaring it by hand.


## Effects (experimental: feature/plugin-ui-api branch)

The effect DSP signature is in `src/kreisel_effect.h`, separate from the voice-based synth `engine_t`.
It provides `init(state, memory, sample_rate)`, `process(state, in, out, frames)`,
`reset(state)`, `set_param(state, id, value)`, and optional `mem_size(rate)`.
The processing stream is Q15 in `int32_t`, mono, in-place permitted, up to 32 frames per call.
No heap allocation, blocking, libc calls or floating point inside `process`.
The host owns wet/dry, the two per-track insert slots, and routing.

Built-in effect types 1..4 retain their original song meaning:
DIST=Drive, CHO=Flanger, DLY=Delay, REV=Room. Types 5..15 add Gain, Filter, Fuzz,
Auto Wah, Crush, Phaser, Tremolo, Wobble, Noise, Pitch and Amp. These DSPs
are imported from Pendel (the author's own, relicensed MPL-2.0 in Kreisel's copy).
The FX page exposes all effect parameters through additional rows while preserving the
original two parameter positions and mix controls in older song files.

Effect ids live in a separate registry from sound-engine ids. `k_effect_at(type)`
returns an effect by type (0 means NONE); `k_plugin_register` accepts
`K_PLUG_EFFECT` and returns its effect type, while synth registration still
returns its engine index. An effect's `KPlugin.dsp` points to a `KEffectDSP`.
For synths it still points to Felucca's `engine_t`.

All plugin screens are **vanilla host UI**, generated from `KEngine.edit[]`.
The FX page starts with the two legacy slot rows (TYPE, P0, P1, MIX), then
offers the remaining parameters in four-control rows. Unused cells are hidden.
Up to ten parameters per insert are supported; all values persist with the song.
The host owns focus, navigation, routing, bypass and wet/dry.

The built-in Pendel effects publish `fs`, `ram`, and provisional `cost`
estimates in `KPlugin`. The FM-1 host's `KDeviceCaps` limits allocation
and execution; an effect that does not fit is bypassed safely. Cost figures
are budget estimates, **not yet measured on FM-1 hardware**. The large
delay effect may not fit the FM-1's current 16 KiB plugin RAM allowance.

## A synth that is a drum

A `K_PLUG_SYNTH` plugin may declare itself a drum: `desc->drum = 1` and its lanes named in `desc->lanes` (two letters each; the
host plays eight). The host then treats its track as a drum track: the DRUM sequencer page with lanes, not the piano roll; on a
device with a key bed (the FM-1) a black key picks a lane and plays it and the white keys are that lane's sixteen steps, on every
page. Each lane is played as a note of the synth's own voices, a step long: `lane_notes[lane]`, or when it is 0 (or the record is
older and has no such field) General MIDI's: BD 36, SD 38, CH 42, OH 46, CP 39, LT 45, HT 50, RS 37. A synth that says it is a drum
but names no lanes is refused (`K_PLUG_E_KIND`). The arpeggiator does not run on such a track.

