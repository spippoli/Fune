# Fune

A small music studio for multiple platforms

Fune is Hügelton's successor to [Felucca](https://github.com/hugelton/Felucca), the custom firmware for the
M-VAVE FM-1. It also runs on the other platforms in the table below.

<a href="https://hugelton.itch.io/fune"><img src="docs/images/itch-badge.svg" alt="Available on itch.io" height="40"></a>

![Fune on the M-VAVE FM-1 and the M5Stack Cardputer Zero](docs/images/screens.png)

**Status: 0.0.3 Alpha, in development.** Song and preset files may still change between builds.

**Install on an FM-1**: the [web installer](https://hugelton.com/fune/install/) (Chrome or Edge on a computer, over USB).
**macOS and the Cardputer Zero**: the [latest release](https://github.com/hugelton/Fune/releases/latest).
**In a browser**: [hugelton.com/fune/app](https://hugelton.com/fune/app/); with Chrome or Edge it links with an FM-1 over USB
(the song kept in step, plugins installed from the Library).
**How to use it**: the [user's guide](https://github.com/hugelton/Fune/wiki), with pictures of every screen.

| Platform | Status |
| --- | --- |
| M-VAVE FM-1 | Beta |
| M-VAVE SMK-37 Pro / Elite | Alpha |
| macOS | Alpha |
| Linux (desktop) | Planned |
| Web (desktop, tablet) | Alpha: [open it in the browser](https://hugelton.com/fune/app/) |
| M5Stack Cardputer Zero | Alpha |
| H700 handhelds (PortMaster) | Planned |
| M5Stack CoreS3 (ESP32-S3) | Tested, an older version: [branch esp32-s3](https://github.com/hugelton/Fune/tree/esp32-s3) |
| ESP32-P4 | Planned |

## Coming from Felucca?

- Fune is a separate project: a small music studio for multiple platforms, not a new version of the Felucca firmware.
- Fune is currently not compatible with Felucca: songs, presets and plugins do not currently carry over.
- **Before switching to Fune**, save a full backup of your Felucca work with the [Felucca web editor](https://hugelton.github.io/Felucca/webapp/editor/) (BACKUP > Save).
- [Felucca 1.x](https://github.com/hugelton/Felucca) stays available as Legacy (bug fixes as needed), from the [Felucca web installer](https://hugelton.github.io/Felucca/).
- **To return to Felucca**: put M-VAVE's official firmware back with their updater, then install Felucca 1.x with the [Felucca web installer](https://hugelton.github.io/Felucca/). Restore the backup from the Felucca web editor (BACKUP > Restore).

## Features

- **Sequencer**: 16 steps, four patterns a track; a piano roll, a step grid, drum lanes and a tracker view; per-step value locks,
  timing and conditions; a song of sixteen scenes and a chain
- **Synths**: Retro, Phase, Trio, Lofi, Organ, Digital, Formant and FM6, each with its own panel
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
- Fune is currently not compatible with Felucca or the custom firmwares derived from it: songs, presets and plugins do not currently carry over.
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

## Credits and licence

[MPL-2.0](LICENSE); the plugin SDK and the example plugins MIT; the documentation CC BY 4.0; the third-party parts keep their
own ([LICENSING.md](LICENSING.md)). The macOS, Linux and Cardputer Zero programs include Ableton Link (GPL-2.0-or-later), so
each of them as a whole is under the GPL; Fune's own files stay MPL-2.0. Thanks: [CREDITS.md](CREDITS.md); the ORGAN panel's design (the drawbars, Rotary, Vib/Cho)
is Doctor Ivanov's, drawn for Fune. The name and the logo: [TRADEMARK.md](TRADEMARK.md).

M-VAVE, FM-1 and SMK-37 are trademarks of their respective owners. Fune is not affiliated with or endorsed by them.

Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
