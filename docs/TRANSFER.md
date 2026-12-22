# Songs and presets between the FM-1 and a computer

A song or a user preset moves as a `.fune` file: the bytes exactly as a slot keeps them, a song (`KRSG`) or a preset (`KRSP`),
the format in `src/kreisel_song.h`. The same file is what the desktop build keeps in its own slots
(`~/Library/Application Support/Kreisel/songs/song1.krs .. song6.krs`, `presets/preset01.krp .. preset24.krp`; on Linux
`~/.local/share/kreisel/`): a `.krs` or `.krp` copied out and renamed `.fune` is the same thing, and the other way round.

## FM-1 to computer

The FM-1 connected over USB, its console answering (`platforms/fm1hw/fm1_con.py stat`). Requires pyserial (`~/fm1-venv`).

```bash
~/fm1-venv/bin/python platforms/fm1hw/fm1_slots.py list                    # the six songs and 24 presets, by name
~/fm1-venv/bin/python platforms/fm1hw/fm1_slots.py pull song 1             # -> NAME.fune (the song's name), or song1.fune
~/fm1-venv/bin/python platforms/fm1hw/fm1_slots.py pull preset 5 bass.fune
```

`pull` reads the slot as it is in flash (not the song being played: `save` it first if it changed). The bytes come with a CRC-32;
a damaged transfer is refused, try again.

## Computer to FM-1

```bash
~/fm1-venv/bin/python platforms/fm1hw/fm1_slots.py check song.fune       # what the file is (no device)
~/fm1-venv/bin/python platforms/fm1hw/fm1_slots.py push song.fune 3      # a song into song slot 3; a preset file into preset slot 3
```

`push` overwrites the slot. Stop the transport first: the FM-1 refuses while it plays (writing flash silences the audio). It also
refuses a file whose CRC-32 does not match what was sent, and anything its loader would refuse (another kind, a damaged file, a
newer format). The song being played is not changed: open the slot with LOAD on the SAVE page (or `fm1_con.py "load 3"`).

## A Felucca project

`python3 tools/felucca_import.py PROJECT OUT.fune` writes a Fune song from a Felucca FUN10 project (Felucca 1.2 and later, 3840 bytes). A `felucca-backup` JSON writes one `.fune` file per project into the output folder: the music in hand, then project slots 1 to 4.

**What comes across**: tempo, swing, clock, name; each track's notes, chords, ties, accents, ratchets, chances and conditions, drum hits and their accents; level, pan, the reverb and delay sends, ADSR, envelope amounts, LFO, arp, scale, matrix, voice and chord settings; per-step locks and motion on level, pan and the sound values Fune can automate. A track longer than 16 steps, or with its own length or a 1/8 or 1/4 step, is unrolled into patterns A to D with a chain: press PLAY on SONG to hear them in turn.

**Sounds** are Fune's engines set from Felucca's values, so they are close, not the same. Analog, Phase, Lofi, Trio, Wheel, Drum, Noise, Voice (Formant) and FM6 map onto Fune's engines (Noise onto Lofi's noise; a Wheel registration onto drawbars). An FM6 voice keeps its algorithm, feedback, and each operator's ratio, level and a plain attack and release. Sample, Grain, Slice and Phys tracks keep their notes on Retro.

**Not carried** (the importer says which): slides, steps of chance 0 (left out), DIST, CHORUS, the insert, the slicer, LFO SYNC, drum kits other than the standard one, the delay's and reverb's own settings, motion on values Fune cannot automate, more than 64 notes a track or 64 locks or motion points a song. A Felucca song chain points at other project slots A to D, not at patterns inside one song: import each project on its own. Projects older than FUN10 are refused (in a backup, that slot is skipped).

Open the `.fune` file on a computer, or send it to the FM-1 as any other song.

## On the desktop (macOS, Linux)

- `Fune song.fune` (or `build/Fune.app/Contents/MacOS/Fune song.fune`), drop the file on the window, or open it from
  the Finder (the app takes `.fune` files).
- A song replaces the song in hand; a preset goes onto the track in hand, with its engine. A file that would not load is refused
  and nothing changes (the reason on stderr).
- SAVE then keeps it in a slot, as any song or preset.

To send a desktop song to the FM-1: SAVE it into a slot, copy `songs/songN.krs` to `NAME.fune`, `push` it. The FM-1 plays the first four tracks and keeps tracks 5–8. Saving there writes those tracks back. A slot holds 3584 bytes: a song that no longer fits is not saved, and the kept tracks are not dropped to make room.

## The console commands (fm1_console.c)

| Command | Reply |
| --- | --- |
| `slots` | `ok s1=NAME .. s6=.. p1=.. p24=..` (`_` for a space, `*` no name, `-` empty) |
| `slotget song\|preset N` | `ok bytes=N crc=0x........` (zlib CRC-32): the slot read into the transfer buffer |
| `slotdata OFF` | `ok OFF HEX`: 64 bytes of it from OFF |
| `songput N`, `songdata HEX` | the bytes of a file on their way in (24 a line: a console line holds 64 characters) |
| `slotput song\|preset N CRC` | `ok slot=N bytes=.. name=..`, or `err slotput crc`, `err slotput playing`, `err slotput RC` |

`slotput` checks the CRC-32, then the file as the loader would (`k_song_check` / `k_preset_check`: the very refusals of
`k_song_load` / `k_preset_load`, run without an app, since a second KApp does not fit the FM-1's RAM), then writes the slot
(`k_save_put`). A preset is at most 384 bytes on the FM-1 (a cell of its bank).

## In a browser

`platforms/web/transfer/` does the same in Chrome or Edge (Web Serial), with nothing to install: the page *Songs and presets*,
beside the web installer (`platforms/web/installer/build.sh` puts it in the installer's `transfer/`). Connect, pick the FM-1's
port; it lists the slots (presets: the used ones, the empty ones on request). Download saves a slot as a .fune file; Load (an
empty slot) or Replace (asks first) sends one in, and a file dropped on a slot does the same. *Back up all* saves every used slot
in one zip (`songs/01-NAME.fune`, `presets/..`). Files are checked as `fm1_slots.py` checks them: the header and CRC-16, then
CRC-32 both ways; the FM-1 checks again before it writes, and refuses while it plays (the page says to stop it).

`transfer.js` holds the console code; `tests/transfer_test.mjs` runs it against a simulated console (in ctest), or against the
FM-1 (`--port /dev/cu.usbmodem...`: reads every slot; `--write N` also writes a song into slot N and reads it back). On the FM-1
(2026-11-15): a 1.6 KB song read in ~1.4 s, written and read back in ~3.2 s.
