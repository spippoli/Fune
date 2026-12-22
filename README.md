# Fune

A small music studio for multiple platforms

**Fune** [ɸɯne], Japanese for *boat*

Fune is Hügelton's successor to [Felucca](https://github.com/hugelton/Felucca), the custom firmware for the
M-VAVE FM-1. It also runs on the other platforms in the table below.

<a href="https://hugelton.itch.io/fune"><img src="docs/images/itch-badge.svg" alt="Available on itch.io" height="40"></a>

![Fune on the M-VAVE FM-1 and the M5Stack Cardputer Zero](docs/images/screens.png)

**Status: 0.0.4 Alpha, in development.** Song and preset files may still change between builds.

**Install on an FM-1 or SMK-37**: the [web installer](https://hugelton.com/fune/install/) (Chrome or Edge on a computer, over USB).
**The Cardputer Zero**: the [latest release](https://github.com/hugelton/Fune/releases/latest).
**In a browser**: [hugelton.com/fune/app](https://hugelton.com/fune/app/); with Chrome or Edge it links with an FM-1 over USB
(the song kept in step, plugins installed from the Library).
**How to use it**: the [user's guide](https://github.com/hugelton/Fune/wiki), with pictures of every screen.

| Platform | Status | Tracks | Sampler | Ableton Link |
| --- | --- | :-: | :-: | :-: |
| M-VAVE FM-1 | Beta | 4 | — | — |
| M-VAVE SMK-37 Pro / Elite | Alpha | 4 | — | — |
| Web (desktop, tablet) | Alpha: [open it in the browser](https://hugelton.com/fune/app/) | 4 | — | — |
| M5Stack Cardputer Zero | Alpha | 8 | ✓ | ✓ |
| PortMaster | Planned |  |  |  |
| ESP32-S3 | Tested, an older version: [branch esp32-s3](https://github.com/hugelton/Fune/tree/esp32-s3) |  |  |  |

Sampler: a WAV file across the keys or in slices, Granular, SoundFont and recording.

## Coming from Felucca?

- Fune is a separate project: a small music studio for multiple platforms, not a new version of the Felucca firmware.
- A Felucca FUN10 project, or a Felucca backup, converts with `python3 tools/felucca_import.py` (see `docs/TRANSFER.md`). Voice becomes Formant; locks and motion on level, pan and shared sound labels come across. Presets, plugins and Felucca's project-slot song chain do not.
- **Before switching to Fune**, save a full backup of your Felucca work with the [Felucca web editor](https://hugelton.github.io/Felucca/webapp/editor/) (BACKUP > Save).
- [Felucca 1.x](https://github.com/hugelton/Felucca) stays available as Legacy (bug fixes as needed), from the [Felucca web installer](https://hugelton.github.io/Felucca/).
- **To return to Felucca**: put M-VAVE's official firmware back with their updater, then install Felucca 1.x with the [Felucca web installer](https://hugelton.github.io/Felucca/). Restore the backup from the Felucca web editor (BACKUP > Restore).

## Features

- **Sequencer**: 16 steps, four patterns a track; a piano roll, a step grid, drum lanes and a tracker view; per-step value locks,
  timing and conditions; a song of sixteen scenes and a chain
- **Synths**: see [Engines](#engines), each with its own panel
- **Drums**: eight lanes of synthesised pieces a kit
- **Sampler** (macOS, Linux, the Cardputer Zero): a WAV file across the keys or in slices, Granular, SoundFont (`.sf2`),
  recording from the microphone, a file browser
- **Effects**: two inserts a track from fifteen, two send buses, a mixer
- **Presets and songs**: factory and user presets, songs saved on the device
- **Tools**: fill, Euclid, random, shift, humanize, reverse, Dynamite, undo
- **MIDI**: in and out, clock sync, MIDI learn on a computer
- **Ableton Link** (macOS, Linux, the Cardputer Zero): tempo, bar and start / stop with other Link apps
- **Plugins**: synth engines and effects from outside the core (an SDK); the [Fune Library](https://hugelton.github.io/fune-library/) lists them

## Before you install on an FM-1

- Fune runs only with M-VAVE's own (stock) bootloader. On a modified bootloader it refuses to write anything.
- It has been tested on FM-1 units with the earlier flash chip only; units with the newer chip should work but are untested.
- A Felucca FUN10 project converts with `tools/felucca_import.py`. Felucca presets and plugins do not carry over.
- To go back, install M-VAVE's official firmware with their updater.

## Build

```bash
git clone --recursive https://github.com/hugelton/Fune.git && cd Fune   # (or: git submodule update --init)
cmake -S . -B build && cmake --build build -j8
ctest --test-dir build
open build/Fune.app      # macOS; ./build/kreisel elsewhere
```

Needs CMake, a C11 compiler, SDL2 and Python 3 with Pillow and fontTools. The FM-1 image: `bash platforms/fm1hw/build.sh`
(Docker). More: [docs/README.md](docs/README.md) (the manual, installing on the FM-1, plugins).

## Engines

| Engine | Sound | Built into | Licence |
| --- | --- | --- | --- |
| Retro | two oscillators, a sub and noise into a filter | everywhere | MPL-2.0 |
| Phase | phase distortion, two lines | everywhere | MPL-2.0 |
| Trio | three chip-style oscillators and a filter | everywhere | MPL-2.0 |
| Lofi | a pulse with sweep, vibrato and arpeggio, and noise | everywhere | MPL-2.0 |
| Organ | nine drawbars, rotary and percussion | everywhere | MPL-2.0 |
| Digital | two-operator FM | everywhere | MPL-2.0 |
| Formant | a sung vowel | everywhere | MPL-2.0 |
| FM6 | six-operator FM, 32 algorithms | everywhere | MPL-2.0 |
| Drum | eight lanes of synthesised pieces | everywhere | MPL-2.0 |
| [EPNO](https://github.com/hugelton/fune-plugins/tree/main/epiano) | an electric piano | FM-1, Web | MPL-2.0 |
| [Acid](https://github.com/hugelton/fune-plugins/tree/main/acid) | a mono bass line with accent and slide | FM-1, Web | MIT |
| [Ensemble](https://github.com/hugelton/fune-plugins/tree/main/ensemble) | divide-down strings with a chorus | FM-1, Web | MPL-2.0 |
| [Vector](https://github.com/hugelton/fune-plugins/tree/main/vector) | four wavetables mixed by X and Y | FM-1, Web | MPL-2.0 |
| [Macro](https://github.com/hugelton/fune-plugins/tree/main/macro) | synthesis models after Mutable Instruments Plaits | Web | MIT |
| [Mini](https://github.com/hugelton/fune-plugins/tree/main/mini) | a three-oscillator mono synth of the early 1970s | not built in: install it | GPL-3.0-or-later |

More come as [plugins](https://hugelton.github.io/fune-library/).

## Make your own engine or effect

**You can write your own engines and effects for Fune, and we hope you will publish them.** A plugin is one C file against a
small SDK: no change to Fune, no fork. The same source runs on the FM-1 and on a computer, and Fune draws the screen for you.

- Start: [PLUGIN_SDK.md](docs/PLUGIN_SDK.md), with a minimal engine in [plugins/beep](plugins/beep); real ones in
  [fune-plugins](https://github.com/hugelton/fune-plugins).
- Share it: publish it in a repository of your own, under the licence you choose (the SDK is MIT).
- To have it listed in the [Fune Library](https://hugelton.github.io/fune-library/), where users install it from the browser,
  send a pull request to [fune-plugins](https://github.com/hugelton/fune-plugins).

## Contributing

Fune is free software under the MPL-2.0: you may use it, change it and fork it as the licence says. One request on top,
which is not a condition of the licence: **if your changes are small, please send them here as a pull request** rather than
keeping them in a fork of their own. Many separate forks leave every user choosing between good things. Together they make
one better instrument. This is the lesson I learned with Felucca.

- Bug fixes, small features and presets are welcome.
- **Ports to more platforms are welcome.** New hardware goes under `platforms/`, beside the others.
- A new engine can be a plugin, with no change to Fune itself ([PLUGIN_SDK.md](docs/PLUGIN_SDK.md)).
- For something big, open an issue first, so no work is wasted.

## Support

Fune is free. If it is useful to you, you can support its development on
[GitHub Sponsors](https://github.com/sponsors/hugelton).

## Credits and licence

[MPL-2.0](LICENSE); the plugin SDK and the example plugins MIT; the documentation CC BY 4.0; the third-party parts keep their
own ([LICENSING.md](LICENSING.md)). The macOS, Linux and Cardputer Zero programs include Ableton Link (GPL-2.0-or-later), so
each of them as a whole is under the GPL; Fune's own files stay MPL-2.0. Thanks: [CREDITS.md](CREDITS.md); the ORGAN panel's design (the drawbars, Rotary, Vib/Cho)
is Doctor Ivanov's, drawn for Fune. The name and the logo: [TRADEMARK.md](TRADEMARK.md).

M-VAVE, FM-1 and SMK-37 are trademarks of their respective owners. Fune is not affiliated with or endorsed by them.

Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
