# Fune — user's guide

Fune is a small groovebox. It has four tracks on the M-VAVE FM-1 and eight on a computer. Each track gets:
- a 16-step sequencer with four patterns (a piano roll, steps, or eight drum lanes)
- a synth engine or a drum kit
- two insert effects

A mixer with two effect buses sits over all the tracks. Songs and presets are saved on the device.

![The mixer on the FM-1](screens/fm1_mixer.png) ![The mixer in the web app](screens/web/desktop_mixer.png)

The screens show no instructions. A key that does something is drawn as a keycap, so this guide is where the handling is written down. It is
written for the FM-1 first. The computer, the Cardputer Zero and handhelds with a pad are covered at the end.

There is nothing to install to try it: Fune also runs in the browser, at [hugelton.com/fune/app](https://hugelton.com/fune/app/).

## The FM-1's controls

| Control | What it is for |
| --- | --- |
| K1–K4 | the four values of the row in hand: turned slowly, one step a detent (the tempo 1 BPM); turned fast, up to eight. A value with few steps (a list, a note) is always one a detent |
| SELECT (encoder) | moves through rows; held HOME + SELECT changes the track |
| ALGORITHM (encoder) | the engine on a synth page, the effect on FX, the pattern A–D on a sequencer page |
| PRESETS (encoder) | the next or previous preset of the track in hand |
| Page buttons | SEQ, GLO, HOME, SEL (sound), EDIT, ENV, LFO, FX, ARP: a press opens the family's first page, the next press its next page (LFO: LFO, LFO 2, MOD; EDIT: EDIT, VOICE; ARP: ARP, SCL, CHORD); held, the family's pages as a list (the page picker) |
| PLAY, REC | play (from the bar's first step) / stop; HOME held + PLAY plays on from where it stopped; arm recording |
| OCT+ / OCT- | the octave of the keys, everywhere |
| SAVE | save, load, name and erase songs; on a synth page, overwrite the preset in hand; when something asks, OK |
| 27 keys | play the track in hand; on a drum track the white keys are steps, the black keys lanes |

Rules that hold everywhere:
- **SAVE is OK, HOME is cancel.** Every question is a box in the middle of the screen with two keycaps at its foot: [HOME]
  Cancel at the left, [SAVE] OK at the right (OK red where something is lost: erase, clear all). The tools, a name and the
  SAVE page's menu answer the same way. While something asks, SAVE never opens the SAVE page and a HOME press never turns to
  the mixer; SAVE and HOME blink.
- **OCT+ / OCT-** only move the octave, also while something asks (the question stays).
- **A page button held** (SEQ, ENV, EDIT, LFO, ARP; GLO with SELECT) raises a list of the family's pages: SELECT picks, let go and that page opens (let go without a turn: it shuts, the page stays). A half second of holding raises it too. SEQ's list ends with the Tracker view; GLO held alone is the scenes and mutes, FX held is Live FX.
- **HOME held + SAVE** opens the page's tools (see *Tools*); the pages without tools do nothing.
- **HOME held** a moment raises a strip of what HOME + another control does, as keycaps (SELECT the track, K1-4 the default,
  PLAY on from where it stopped, REC undo, SAVE the page's tools, GLO the settings). Let go after half a second or more, nothing happens.
  While something asks, HOME only cancels it.
- **HOME held + GLO** opens the settings (again: shuts them).
- **HOME held + K1–K4** sets that value back to its default (its card shows it, as a turn does).

## First start

On the first start Fune opens an empty song: every track on the same engine and sound (ANALOG at its defaults, as *Clear
all* leaves it), 120 BPM, nothing playing. Play the keys to hear the track in hand. After that Fune opens the song you saved
last, unless *Restore last* is off in the settings.

The top line of the screen shows:
- the track in hand (its number in its colour)
- the transport
- the preset's name
- the tempo
- the meters
- the page

![The Sound page, with the top line over it](screens/fm1_synth.png)

## Tracks and the mixer

- **HOME** opens the mixer: one row per track, with its level, pan and the sends to BUS 1 and BUS 2.
- **HOME again** shows the track's four macros, its most-used values, under a tile a track: its preset's name, an oscilloscope of its
  sound and its level. A third press goes back to the mixer.
- **Change track**: HOME held + SELECT. On HOME and the mixer, SELECT alone does it.
- **Mute and solo**: GLO held + a black key.
- **A drum lane's mute**: on a drum track, SEQ held + the lane's black key (again: back). The lane is dimmed and its steps
  are silent; while SEQ is held the black keys light the lanes that sound. Lane mutes are not saved with the song.
- **Scenes**: GLO held + a white key (see *Scenes and the song*).
- **TRACKS** (in the page menu on a computer) lists the tracks one above another.
- **A song of more tracks** than this device plays opens on the tracks it has. The others are kept, silent, and written back when the song is saved. The mixer tools list **Drop** while any are kept: the track number, then apply, removes that one.

![HOME again: the four macros of each track](screens/fm1_home.png) ![GLO held: the scenes, mutes and solos as the keys](screens/fm1_glo_strip.png) ![TRACKS](screens/fm1_tracks.png)

## Playing and recording

- The keys play the track in hand. OCT+ / OCT- move the octave; HOME held + PRESETS does the same.
- On the FM-1 the keys play at 100 unless the settings' *Velocity* is Keys or Soft: then as hard as they are pressed (the seven highest keys, C#5 to G5, cannot be read: they play as hard as the last key that was). Recording keeps it.
- To record live, press REC, then PLAY. Notes go into the pattern as you play, on the nearest step: a note played a little early lands on the beat. A note's length is how long you held it.
- **Count-in**: with *Count-in* on in the settings' *Metro* tab, REC then PLAY counts a bar first. A balloon shows a red ring
  whose arc is the bar still to come and the beats left inside it, an arrow, and the record circle; recording starts when it
  runs out.
- **A take can be undone**: one live recording pass (REC on, playing, until REC goes off or the transport stops) is one undo
  step. After it, REC's light stays dim while HOME held + REC can take the whole pass back (held 0.6 s: it comes back).
- **The metronome** sounds only with REC armed, while the transport runs (stopped, or not armed: silent). Turn it on in the settings' *Metro* tab. There you also choose its sound
  (Beep, Click, Wood) and whether a bar is counted in before recording starts.

![The count-in balloon](screens/fm1_count_in.png)

## The sequencer (SEQ)

A synth track holds 64 notes over its four patterns. When 8 or fewer are left, ROLL and STEP show a note and the count in
the picture's corner; a note that does not fit is refused with a shaking balloon (a note and 0).

![ROLL](screens/fm1_roll.png) ![STEP](screens/fm1_step.png) ![DRUM](screens/fm1_drum.png) ![The tracker view](screens/fm1_tracker.png)

SEQ opens ROLL. Each further press moves on: ROLL, then STEP, then MOTION, then the tracker view, then ROLL again. On a drum track the
turn is DRUM, then MOTION, then the tracker view.

- **ROLL** is a piano roll. SELECT moves through the steps and the notes of a chord. K1–K4 set the note's time, pitch, length and
  velocity. Time moves the note in twelfths of a step, a twelfth a detent (a fast turn crosses several); the card shows the step and the twelfths off it
  (*5*, *5+3*, *5-2*), and past +6 or -5 the note goes on into the next or the previous step, so one knob takes it anywhere. The
  chord's other notes and the length stay; HOME held + REC takes the turn back. A note's length stops at the next note.
- **STEP** shows the steps of the track.
- **DRUM** (on a drum track) has eight lanes. The black keys pick a lane, the white keys set its steps.
- **Patterns**: ALGORITHM picks pattern A, B, C or D of the track. While the music plays the change waits for the next bar (the balloon shows a ring counting down the beats left, 4 3 2 1, and *A→B*; ALGORITHM again goes on from the one that waits, turning back to the one playing lets the wish go); stopped, it changes at once. Playing the chain, it leaves the chain; a track resting in a scene sounds again.
- **Condition** (the Prob card): the fourth card on STEP and DRUM, for the step in hand. A step can play 100, 75, 50 or 25 % of
  the time (drawn faint), or on some passes of its pattern: *1:2* and *2:2* every other pass, *1:4* .. *4:4* one pass in four,
  *1st* only the first pass, *!1st* every pass but the first. Passes count from when the pattern starts playing or is switched
  to. A step with a condition has a short line over it.
- **Holding a step** (STEP and DRUM): hold a step's white key and the knobs work on that step alone; let go and they are back.
  - K1–K4 *lock* the value on the card under them for this step only: the step plays it, the track keeps its own. The cards
    show the last SOUND or EDIT row you looked at (or the mixer's Level and Pan, after you turned them there). A locked value
    is white, the others faint, with a mark where the track's own value stands. A step with locks has a dot in its corner.
  - HOME + K1–K4 takes that lock off.
  - SELECT moves the step earlier or later, in twelfths of a step (5 early to 6 late): its line moves left or right.
  - ALGORITHM strikes it 1, 2, 3 or 4 times within the step (a ratchet): 2 to 4 lines.
  - Another step's key copies the step there: its notes, locks, timing, strength and condition.
  - Let go without turning anything: the step switches on or off, as a press always did. Once you turned something it stays
    as it is.
  - On a drum track K1 is the hit's strength (Soft, Mid, Hard; drawn darker or brighter), K2–K4 lock the lane's values.
    With the setting Velocity on Keys, a hard hit while recording goes in as Hard.
  - A song holds 128 locks and 32 drum hits off their time or struck again. When 8 or fewer are left, a lock and the count
    show in the picture's corner (red at 0); a full pool refuses a new one and keeps every one it has.
- **MOTION** lists the track's motion events and locks of the pattern in hand. An event (AU) sets a value at its step and holds it until the next event of that value. A lock (LK) lasts its step only. The pattern starts again from the sound's own value. SELECT picks a row. The cards are STEP, PARM, VAL and PLAY: K1 moves the step, K2 the value's name, K3 the number, K4 turns Play off or on for the track. A lock row takes K3 and OK only. OK deletes the row, or adds an event on the last row. ALGORITHM clears the pattern's motion events and leaves the locks. Arm REC and turn a knob while the pattern plays: the move is written at the step playing, and the sound's own value comes back when recording or playback stops. A song holds 64 events. A save that no longer fits the FM-1 slot is refused.
- **The tracker view** shows the same notes as a table: a row per step, a column per track.
  - SELECT moves through the rows (steps), as on ROLL. K1 moves between columns (tracks), on the same row.
  - The keys write a note into the row.
  - On a drum column the white keys are the lanes' pads.

![A step held: its cards](screens/fm1_step_held.png) ![Steps with locks](screens/fm1_step_locks.png) ![A drum step's condition](screens/fm1_drum_chance.png)

![A pattern waiting for the next bar: A→B and the beats left](screens/fm1_drum_pattern_wait.png)

## Scenes and the song (GLO)

A **scene** is what every track plays at once: a pattern (A–D) or a rest. There are sixteen, one on each white key.

- **GLO held + a white key** launches that scene. While the music plays, every track changes together at the next bar
  (the balloon shows the same ring and *3→5*); press the key again before the bar to let it go. Stopped, it changes at once. The scene
  loops until you launch another.
- **GLO held + an empty white key** keeps what plays now in that scene (the balloon: *Scene 5*). A used scene is never
  overwritten from the keys: use SONG's *Store*.
- A track that **rests** in a scene is silent while the scene plays; its mute is not touched. Changing that track's pattern
  with ALGORITHM brings it back.
- While GLO is held the key lights show the scenes (off: empty, dim: used, bright: playing, blinking: waiting for the bar)
  and the mutes and solos on the black keys. Hold GLO a moment and a strip rises at the bottom of the screen with the same
  picture, laid out as the keys.

![A scene waiting for the bar: 3→5](screens/fm1_scene_wait.png)

GLO opens SONG, then BUS 1, then BUS 2.

**SONG** is the song, a **chain** of scenes: each column an entry, a scene played for so many bars (the ruler says *3x4*:
scene 3, four bars). After the last entry comes its end, *Stop* or *Loop*.
- SELECT picks the entry. K1 sets its scene, K2 its bars (1–16).
- On the end's column, K1 adds an entry (the scene playing) and K2 chooses Stop or Loop.
- PLAY plays the chain from the entry in hand, then stops or starts again from its first entry.
- Launching a scene while the chain plays leaves the chain: that scene loops.
- **Play it, then keep it**: everything you launch after PLAY is remembered with its bars. SONG's tool **Take** makes
  that the chain.

SONG's tools (HOME held + SAVE): Insert (the scene playing, before the entry in hand), Duplicate, Delete, Take, Store (what
plays now, into the entry's scene), Dynamite (the chain, or the chain and every scene) and Undo.

![SONG: the chain of scenes](screens/fm1_song.png) ![SONG's tools](screens/fm1_song_tools.png)

The tempo, swing and clock source are on the cards of the SEQ and SONG pages.

**Tap tempo**: hold SEQ and tap PLAY in time (the music keeps playing or stays stopped). From the second tap the tempo follows;
it is the mean of the last four taps, and a pause of two seconds starts again. The balloon shows the tempo and, as dots, the
taps counted. Following an outside clock, the taps change nothing.

![Tap tempo](screens/fm1_tap_tempo.png)

## Sounds

Turning a knob shows a faint mark where the value stood before you touched it (on the knob's ring, a card's gauge, the
mixer's fader), until you let go for a moment. PRESETS over a sound you changed still refuses the first turn (it shakes);
the second turn lets the changes go, but HOME held + REC brings them back once.

The synth pages are Sound (the SEL button; the FM-1's screen says SYNTH), EDIT, ENV 1 / ENV 2 and LFO.

- **ALGORITHM** on a synth page picks the engine. Each engine keeps its own values per track, so turning back brings the sound
  back.
- **PRESETS** steps through the factory sounds and your own. When a sound has changed since its preset, the name shows a `*`.
- **To keep a sound**: on a synth page press SAVE, then SAVE again in the dialog (HOME keeps the preset as it was). This overwrites the user preset in hand. A new
  user preset is made from the SAVE page.

![A changed sound: the name with a *](screens/fm1_preset_dirty.png) ![SAVE on a synth page: overwrite the preset?](screens/fm1_save_ask.png)

| Engine | Sound |
| --- | --- |
| Retro | two oscillators, a sub and noise into a filter |
| Phase | phase distortion: two lines, each with its own DCO, DCW and DCA envelope |
| Trio | three chip-style oscillators and a filter |
| Lofi | a pulse with motion (sweep, vibrato, arpeggio) and noise |
| Organ | nine drawbars, rotary, percussion and click; it plays as a gate (no envelope pages) |
| Digital | two FM operators |
| Formant | a sung vowel (three formants, a glide from one vowel to another), with a moving vocal tract on its page; on every device, the FM-1 too |
| FM6 | six FM operators and 32 algorithms. OP picks the operator; RATIO, LEVL, ATK and REL are that operator's. A track plays at most three voices |
| Drum | eight lanes of synthesised pieces (and three samples) |
| EPNO | an electric piano: two-operator tines, bark and tremolo (built in on the FM-1 and in the web app) |
| Acid | a mono bass line with accent and slide (the same) |
| Ensemble | divide-down strings with a three-tap chorus (the same) |
| Vector | four wavetables at the corners of a square, mixed by X and Y (the same) |
| Sampler | a WAV file across the keys or in slices, and recording (on a computer and the Cardputer Zero, not the FM-1) |
| Granular | the Sampler's files as a cloud of grains (the same devices) |
| SoundFont | a preset of an `.sf2` file (the same devices) |

There are 85 factory presets: 12 each for Retro, Trio, Lofi and Digital, 11 for Phase, 8 each for Formant and FM6, 4 for Organ, and 6 drum kits. There
are 24 user preset slots. EPNO, Acid, Ensemble and Vector bring presets of their own. They are plugins that come inside the FM-1's
firmware and the web app; elsewhere they are installed like any plugin. Macro, a bigger one, is in the web app; on an FM-1 install it.

![Retro](screens/fm1_synth.png) ![Phase](screens/fm1_phase_sel.png) ![Trio](screens/fm1_trio_sel.png) ![Lofi](screens/fm1_lofi_sel.png)
![Organ](screens/fm1_organ_sel.png) ![Digital](screens/fm1_fm2_sel.png) ![Formant](screens/fm1_formant_sel.png) ![Drum](screens/fm1_drum_edit.png)
![ENV 1](screens/fm1_env_1.png) ![LFO](screens/fm1_lfo.png)

**ARP** opens the arpeggiator: Mode, Rate, Oct, Gate and, SELECT past Gate, **Hold**: on, the keys you let go keep the arp
going; keys played after all were let go start a new set; turning Hold or the arp off, or stopping, lets them go. ARP again opens **SCL**, the scale: ROOT, SCL (the scale), QNT and TRN (semitones, moving
the keys and MIDI in). SCL again opens **CHORD**: CHRD Off, or a chord on each key (the scale's triad or seventh, or a fixed shape), and VOIC how it is stacked. A voice that is not Poly plays the root alone.

**LFO** again opens **LFO 2** (Rate, Wave, Sync, Fade, and where it goes) and again **MOD**, four slots of a source, a destination and an amount. **EDIT** again opens **VOICE**: Poly, Mono, Legato or Unison, and Glide. QNT says how the scale plays:

| QNT | The keys and MIDI in | The steps |
| --- | --- | --- |
| Off | as they are | as written |
| Snap | the nearest note of the scale | as written |
| White | the white keys walk the scale from C4, the root; the black keys are silent | as written |
| Seq | as Snap | snapped to the scale as they play |
| Seq+T | as Snap | moved by TRN, then snapped |

With QNT on, the FM-1's keys show the scale: its notes dim, the root brighter.

![ARP](screens/fm1_arp.png) ![SCL, the scale](screens/fm1_scl.png)

## Effects

**FX** shows the track's two insert slots.
- In an empty slot, turn ALGORITHM to insert an effect: Dist, Cho, Dly, Rev, Gain, Filter, Fuzz, Wah, Crush, Phaser,
  Tremolo, Wobble, Noise, Pitch or Amp.
- K1–K4 set its values. K4 is the mix.
- A value with two positions is drawn as a switch.
- A value that picks a wave is drawn as that wave.

![FX: two empty slots](screens/fm1_fx.png) ![FX: Dist and Chorus](screens/fm1_fx_loaded.png) ![A switch and a wave](screens/fm1_fx_switches.png)

**BUS 1 and BUS 2** (GLO) are shared effects. Each track sends to them from the mixer.

![BUS 1](screens/fm1_bus_1.png) ![BUS 2](screens/fm1_bus_2.png)

## Tools

HOME held + SAVE opens the tools of the page in hand and picks a row with SELECT; HOME let go, the list stays open. A page without tools (ENV, LFO, ARP) does nothing.
- K1–K4 set the tool's values. You hear the result at once.
- SAVE does it; HOME lets it go (the list's foot shows both keys). OCT+ / OCT- stay the octave.

The tools act on the pattern: Fill, Euclid, Random, Shift, Reverse, Duplicate, Dynamite (the clear) and others, depending on the page.
Dynamite's K1 says how much: on a synth track the pattern in hand (One) or every pattern of the track (All); on a drum track
the lane in hand or every lane. Undo brings all of it back.
**Undo** with HOME held + REC: each press goes one step back (a value turned, a step, a tool, a recording pass, the sound a
PRESETS turn let go). Keep REC held with HOME (0.6 s) to go one step forward again. While HOME is held and there is something to
undo, REC blinks. The FM-1 keeps the last 32 steps, the other devices 256. A tool, a take and a PRESETS turn keep the whole track,
one at a time: undoing past an older one stops there.

![ROLL's tools](screens/fm1_roll_tools.png) ![A tool's values](screens/fm1_tools_values.png)

GLO held for a moment raises a strip from the bottom of the screen with the scenes and mutes; FX held, Live FX's keys.

## Saving

SAVE opens the song slots (six on the FM-1). Choose a slot with SELECT, then press SAVE for its menu (it opens on *Save*);
SELECT picks the row, SAVE does it, HOME backs out a step. ALGORITHM switches between Song and Sound.

| Action | Keys |
| --- | --- |
| Save where the song came from | SAVE, SAVE, SAVE |
| Load | SAVE, the slot, PLAY (stopped). Or: SAVE, the slot, SAVE, SELECT to *Load*, SAVE. If the song has changed since it was loaded or saved, a dialog asks first: SAVE (or PLAY) loads, HOME keeps the song |
| Name | SAVE, SAVE, SELECT to *Name*, SAVE; then K1 moves the cursor, K2 picks the letter, SAVE finishes (HOME lets it go) |
| Erase | SAVE, SAVE, SELECT to *Erase*, SAVE; a dialog asks: SAVE erases, HOME keeps it |

![The song slots](screens/fm1_save_song.png) ![Naming a song](screens/fm1_save_name.png) ![Load: a dialog asks first](screens/fm1_save_load_ask.png)

**Saving while playing**: Save in the menu (or SAVE over a user preset on a synth page) no longer asks you to stop. It waits:
a ring appears left of the tempo, and the song is written when you stop (the FM-1's flash write silences the sound, so it
never happens while playing). Press SAVE again before stopping to cancel. Renaming and erasing still need the transport
stopped.

![Saving while playing: the ring waits for the stop](screens/fm1_save_wait.png)

**Changed since saved**: a small dot left of the tempo means the song differs from what was loaded or saved last. Put a
change back and the dot goes too. When the battery runs low (its picture turns red), the dot turns red as well: save now.

Songs and presets can be copied to and from a computer as `.fune` files ([TRANSFER.md](TRANSFER.md)).

## Settings (HOME held + GLO)

| Tab | Rows |
| --- | --- |
| Display | the LEDs (the FM-1), screen off, help |
| System | restore last (open the last song at start), clear all (a dialog asks: SAVE clears, HOME keeps the song), about; on the FM-1, USB level (Fixed: full level whatever the volume knob; Volume: as the knob) and Velocity (Fixed: every key plays 100; Keys: as hard as it is pressed; Soft: the same, more for a light touch) |
| Metro | the metronome, its sound, count-in |
| Connect | on a computer and the Zero (the FM-1 has no Connect tab: it hears every channel, and its clock is the SEQ card *Clk*): MIDI in, channel, clock (internal or external), *Learn* and *Link* (below) |

![Display](screens/fm1_settings.png) ![Metro](screens/fm1_settings_metro.png) ![Connect, on the Cardputer Zero](screens/zero_settings_connect.png)

## MIDI

- **In**: notes (to the track in hand), the clock and pitch bend; over USB and TRS on the FM-1. Control changes: on a computer
  and the Zero, CC 7 the level, CC 10 the pan and CC 16–19 the four macros of the track in hand (and what a controller's
  profile maps); on the FM-1 only CC 100 (opens page N) and CC 102 (play / stop), the others are not heard.
- **Out**: the keys and the sequencer's notes, one channel per track. Drum lanes go out as General MIDI notes: BD 36, SD 38,
  CH 42, OH 46, CP 39, LT 45, HT 50, RS 37. When Fune runs on its own tempo, the clock goes out too, with Start and Stop (Continue after HOME held + PLAY).
- **The FM-1 over USB** is also an audio interface: a computer can record it (the device "Felucca"). By default it
  records at full level whatever the MASTER knob says (the knob sets the headphones and the line out only); the settings'
  *USB level* set to Volume makes it follow the knob.
- **On a computer**, Fune shows up as the MIDI source "Fune". To map a controller's knobs, use *Learn* in the Connect tab:
  1. Press OK on *Learn*.
  2. Touch the knob, fader or button on the screen.
  3. Move the controller's knob.

![Learn: touch a value, then move the controller](screens/zero_midi_learn.png)

  The mapping is saved in a profile per controller ([CONTROLLERS.md](CONTROLLERS.md)).

## Ableton Link

On a computer and on the Cardputer Zero, *Link* in the Connect tab joins Fune to the other Link apps on the same network
(Ableton Live, phone and tablet apps). When others are there, the row shows how many ("2 peers").

- **Tempo**: turned in Fune, the others follow; turned elsewhere, Fune follows (shown as a whole BPM).
- **The bar**: the sequencer's first step falls on the session's bar.
- **PLAY / STOP**: either side starts and stops both. Alone, PLAY starts at once; with others, on the next bar.
- No count-in while Link is on. While the clock follows MIDI (*Clock: Follow*), Link rests.

## On a computer

`Fune.app` (macOS) and `kreisel` (Linux) have eight tracks. Every value can be dragged with the mouse or turned with the
wheel. The keyboard works as well.

| Action | Mouse | Keyboard |
| --- | --- | --- |
| A value | drag it, or the wheel (Shift: finely); a double click: its default | + / - |
| Focus, accept, back | click | arrows, Return, Escape |
| Page menu | the page name in the header | Tab |
| Track | click a track; a double click: its Sound | Page Up / Page Down |
| Tools | TOOLS in the header | T |
| Copy, paste, clear | right click | Cmd+C, Cmd+V, Delete |
| Undo / redo | | Cmd+Z (a step back each time), Cmd+Shift+Z (forward) |
| Save | | Cmd+S |
| Play / stop | the header's play | Space |
| A scene, a mute, a solo | the squares under SONG; a SONG column launches its scene | ` held + q w e r t y u i / a s d f g h j k (scenes 1–16), z x c v (mutes), b n m , (solos) |
| A step held (STEP, DRUM) | drag a card while Return is held | Return held on the step: up / down a card, + / - its lock, Escape the lock off, , . earlier / later, ; ' the ratchet, arrows along and let go: a copy |

A `.fune` file can be opened by dropping it on the window.

### Sampler

The Sampler plays one WAV file across the keys. Its files are in the samples folder: `~/Library/Application Support/Kreisel/samples`
on macOS, `~/.local/share/kreisel/samples` on Linux and the Zero.

| Action | Does |
| --- | --- |
| REC on its page | records from the input; again: stops, keeps it as `rec-DATE-TIME.wav` and plays it |
| TOOLS, or a click on the file's name | the files: the one under the cursor plays at once, OK keeps it, Back puts the old one back |
| OK on a folder in the files | into it (`..` goes back up) |
| REC in the files, twice | the file in hand moves to the samples folder's `.trash` |
| PRESETS | the next or the previous file in its folder |
| A WAV dropped on the window | copied into the folder and played |

Its values: Start, End, Loop (Off, Fwd, Ping) and Loop st on the first row; Start fine, End fine, Mode and Slices on the second;
Root (the key that plays the file at its own pitch, or the first slice), Tune, Dir and Key; Cutoff, Res, Type and Env; Level
and Vel. A song and a user preset keep the file's name, not the sound.

Mode: *Keys* plays the file across the keys. *Slice* cuts Start .. End into Slices equal parts, *Auto* at its strongest hits
(at most Slices); the keys from Root up play one slice each, once, at its own pitch, and start again after the last.

### Granular

The Granular plays the same files as the Sampler (the same page, REC, files and PRESETS), as a cloud of short grains.
Position, Size, Density and Spray on the first row; Speed (0: it holds still; 100%: it moves through the file at its own pace;
negative: backwards), Jitter, Root and Tune on the second. On the second page: Start and End (the part it plays from), Key,
Reverse (the chance a grain plays backwards), Cutoff, Res, Type, Env, Level and Vel.

### SoundFont

The SoundFont plays a preset of an `.sf2` file in the samples folder. TOOLS (or a click on the file's name) lists the `.sf2`
files; Preset, or PRESETS, picks one of the file's presets (shown as bank:program, its name above the keys). Tune, Cutoff,
Res, Type, Env, Level and Vel. The file's envelopes and modulators are not read: the track's ENV 1 and LFO shape the sound.

### Formant

The Formant sings a vowel. Vowel (A to U), Shift, Res and Breath on the first row; Tone, Vibrato, Vib rate and Level on the
second; Vowel 2, Move, Vel and Fade on the second page (Move above 0: each note glides from Vowel to Vowel 2). Fade sets the
voice's own envelope: 0 comes on and lets go quickly, up it comes up slowly and rings out; the Formant has no ENV 1 page (the
ENV key opens ENV 2). Its LFO page has the Formant's own targets: Rate, Wave, Phase and Fade on the first row, then a depth
(either way) for Vowel, Shift, Res and Breath, then Tone, Pitch and Level; all seven work at once, SELECT moves between the
rows. Its page shows the vocal tract from the side, moving with the sound; on the FM-1 the picture
sits in a black screen over the row in hand (SELECT moves between the two rows) and its EDIT page draws the glide.

## The web app

The web app is Fune in the browser, at **[hugelton.com/fune/app](https://hugelton.com/fune/app/)**: nothing to install. It plays
songs made on an FM-1, with more on the screen at once.

The pages have the same names as everywhere else, in words: Home, Seq (Roll, Step), Sound, Edit, Env, LFO, FX, Arp, Glo. On a computer
or a tablet the header has a tab for each (Arp is in the page list), the page you are on lit in the track's colour; a phone's header
holds Glo, Seq and Home and the rest are in the page list (Pages, in the right column). The speaker mark in the header is
Audio: it starts the sound, it is not the Sound page.

![The web app on a computer](screens/web/desktop_mixer.png)
![The web app on a phone](screens/web/phone_mixer.png)

With a keyboard the digits open the pages as on the Mac app and the Cardputer Zero: 1 Home, 2 Seq, 3 Glo (held), 4 Sound,
5 Edit, 6 Env, 7 LFO, 8 FX, 9 Arp, 0 the page list. The letters play notes. More: `docs/WEB_ALPHA.md`.

With a mouse:

| Action | Does |
| --- | --- |
| Double click a track (a mixer strip, a Home or Tracks tile, a tracker column's head) | opens its Sound page; a single click only selects the track |
| Double click a value | back to its default (as Option-click) |
| Double click the preset's name (the header) or the song's name (Save) | write it in place: Enter keeps it, Esc lets it go |
| Right click a track | Sound, Name, Copy sound, Paste sound, Duplicate to another track, Clear notes, Mute, Solo |
| Drag over steps (Step, Drum) | they all take the first step's new state; Shift-click: every step from the last one clicked |
| Shift + drag, Shift + wheel | turns the value finely |
| The pointer over a value | its edge lights (the wheel turns it); a knob's ring lights |
| On Roll: click a note, Shift-click, drag a frame | select notes (a click on the empty grid draws one) |
| On Roll: drag a selected note; its right end | moves every selected note; sizes it |
| On Roll: Delete, Cmd+A, Cmd+D, the arrows (Shift: an octave), Esc | remove, select all, duplicate after, move, select none |
| Drop a preset file on a track (a mixer strip, a tile) | the preset goes into that track |
| Tab, Shift+Tab | the next or the previous page tab |
| Esc | closes the list, menu, sheet or Live page that is open |
| Cmd+Z, Cmd+Shift+Z | undo, redo, as many steps as you like (values, steps, notes, tools) |
| Cmd+1 .. Cmd+4 | that track |

![The page list](screens/web/desktop_page_list.png) ![Right click a track](screens/web/desktop_track_menu.png)
![Roll: selected notes](screens/web/desktop_roll_select.png) ![Lofi's own Sound page](screens/web/desktop_sound_lofi.png)
![Live: the XY pad over the spectrum](screens/web/desktop_live.png)

## The web app as the FM-1's big screen (Link)

In Chrome or Edge, open the Fune web app ([hugelton.com/fune/app](https://hugelton.com/fune/app/)) with the FM-1 on USB and click the Link mark (two rings) in the header: the web app takes the FM-1's song, and from then on what you do on either one happens on both, on whatever page each is on. The FM-1 plays the sound; the web app is silent until you click the mark again or pull the cable. The web app's own song is kept in the browser before the FM-1's comes over. What you play on the FM-1 lights the web app's keyboard and pads (its Bend and Mod strips follow too). Details and limits: `docs/WEB_ALPHA.md`.

![The FM-1, linked](screens/fm1_link_balloon.png) ![The web app, linked](screens/web/desktop_link_on.png)

## On the Cardputer Zero and on handhelds

![The mixer on the Cardputer Zero](screens/zero_mixer.png) ![ENV 1 and ENV 2 side by side](screens/zero_env_1.png)

- **Cardputer Zero** (keyboard only):
  - F Z X C move the cursor. K and L change the value.
  - 1–0 open the pages. OK (Enter) or s is yes, Del or 1 is no (the dialogs show Del and Enter), Space plays.
  - 3 held is GLO held: q w e r t y u i and a s d f g h j k launch scenes 1–16, z x c v mute tracks 1–4, b n m , solo them.
  - b and n (or `,` and `.`) do ALGORITHM's job: the engine, the pattern, the effect. q and w change the track.
  - r is REC, s SAVE, g the settings, u undo, t the tools.
  - h and j (or `[` and `]`) change the octave, o and p the presets. K and L held go faster the longer.
  - On the Sound page's engine bar (SYNTH on the Zero's screen; the cursor up to it), OK is the next engine and Del the one before.
  - On STEP and DRUM, OK held on a step holds it: up and down pick a card, K and L turn it (a lock; a drum track's first: the
    strength), Del takes its lock off, h and j move it earlier or later, b and n set the ratchet. Move the cursor along
    (Z, C) and let OK go: the step is copied there. Let go where it was, unturned: the step switches.
- **A pad** (H700 handhelds):
  - The D-pad moves the cursor. A held + the D-pad changes a value.
  - A presses, B goes back, X opens the tools, Y is REC.
  - L and R change the track, START plays, SELECT opens the page list. L2 and R2 change the octave.
  - SELECT held + START saves, + Y undoes, + L / R changes the preset.

## When something goes wrong

- **Keep M-VAVE's stock bootloader** on the FM-1 (and the SMK-37): Fune is tested on it, and replacement bootloaders
  are not recommended ([FM1_INSTALL.md](FM1_INSTALL.md)).
- **The FM-1 restarts or hangs at start**: hold HOME while it starts. It then opens without the saved song.
  [FM1_INSTALL.md](FM1_INSTALL.md) explains how to get out of a crash loop and how to install again.
- **A song from a newer version** can still be opened. A sound whose engine this version lacks stays silent and is marked
  *Update*; it is kept as it was.
