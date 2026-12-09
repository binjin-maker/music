# Pulse

A pattern-based music maker for Windows. It has a channel rack step sequencer, piano roll, playlist and mixer, plus built-in synths and drums. It's a single small native exe with no installer or dependencies, and it updates itself from this repo.

## Install

1. Download [`release/Pulse.ex_`](release/Pulse.ex_)
2. Rename it to `Pulse.exe` and run it

After that it keeps itself updated (see below).

## Auto-update

- On launch and every 20 seconds after, Pulse asks the GitHub API for the newest commit on `main`. It sends an ETag, so the repeat checks don't count against the API limit.
- It then downloads `release/Pulse.ex_` pinned to that exact commit. That skips the raw-file CDN cache, so a new push shows up within ~20s instead of ~5 min.
- If the update arrives in the first 20s after launch and you haven't edited anything, Pulse restarts into it on its own. Otherwise a **"Build N ready - click to restart"** button shows up top right. If you never click it, the update installs when you close Pulse.
- Your session is autosaved to `%APPDATA%\Pulse` and restored on every launch, so updates never lose work.

## Views

| Key | View | What it does |
|---|---|---|
| F6 | **Rack** | One row per instrument. Click steps to toggle (drag to paint, right-drag to erase). Double-click a step and drag right to stretch it into one long note. Each row has volume/pan knobs and a mute LED. Click a name to select and audition it, double-click to open the piano roll. The right panel edits the selected instrument. |
| F7 | **Piano Roll** | Click to draw notes, drag to move, drag the right edge (or double-click a note and drag) to stretch it, right-click to delete. Hold the middle mouse button to pan. Has a velocity lane, snap (1/4 step to beat), quantize and octave shift. Ctrl+wheel zooms, shift+wheel pans. |
| F8 | **Pixie** | A piano roll for several sounds at once, stacked in lanes like a rack. Click sounds at the top to add or remove lanes. Each lane has its own Hi/Lo key range (any order: an upper lane can sit lower in pitch than the one below it). Draw, move, stretch and delete notes in every lane on one shared timeline. Notes outside a lane's range show as "N above / below" (click it, or the lane's **Fit** button, to expand the range). Pixie and the Piano Roll edit the same notes and share zoom, scroll, snap and selection. Any sound you open in the Piano Roll gets a Pixie lane, and double-clicking a lane name opens it in the Piano Roll. |
| F5 | **Playlist** | Pick a pattern on the left, then click the grid to place it. Drag clips to move them, right-click to delete. Click the timeline to jump there. 16 tracks with mute. |
| F9 | **Mixer** | Master + 8 inserts with fader, meters, pan, low-pass filter, ping-pong delay and reverb send. Mute/solo on each insert. |

**Moving patterns around:** in the Rack, **Copy pat** (Ctrl+C) copies the whole pattern, including its sounds' settings and samples. **Paste pat** (Ctrl+V) adds it as a new pattern, in this project or in any other project you open. Sounds with the same name get reused, and missing ones are recreated. **Paste here** replaces the current pattern. **Save** puts the pattern in the Library for later.

**Deleting patterns:** hover a pattern in the Playlist's pattern list and click its **×**, or right-click it for **Delete**, **Duplicate**, **Delete all patterns not in the Playlist** and **Delete all empty patterns**. Ctrl+Z undoes any of them.

**PAT** loops the current pattern and **SONG** plays the playlist.

Pattern length: pick 1/2/4/8 bars or type any length up to 9999 bars into the box next to them. Up to 131,072 notes per project. The playlist also pans with the middle mouse button.

## Audio (WAV / MP3)

Click **Import Audio** or drag a file onto the window. It handles WAV, MP3, M4A/AAC, FLAC and WMA (anything Windows can decode). Then choose how to use it:

- **As Sound**: a sampler instrument in the Channel Rack. Place it with steps, the Piano Roll or Pixie, and the pitch follows the keys. It has a Pitch knob and **One-shot** (always plays the whole sample) or **Hold** (stops when the note ends).
- **As Track**: the whole audio file as a waveform clip in the Playlist, playing with the rest of your song (SONG mode). Track clips can be edited:
  - **Alt+click** a clip to cut it at that spot, or park the playhead and press **K**. Drag either edge to trim. Drag the body to move it (snaps to steps; hold Shift for fine).
  - Click a clip to open its controls: **Gain, Fade In, Fade Out, Pitch** (±24 semitones, changes speed), **Reverse**, **Split at playhead**, **Duplicate**, **Delete**.
  - **Make Sound** turns any slice into a sampler instrument, so you can play chops with notes.

Saved `.pulse` files include their audio, so projects are self-contained.

## MIDI import

Click **Import Audio** or drag a `.mid` file onto the window, and the notes go straight **into the pattern you're on**, next to your other sounds. They start at your pink paste spot if you've set one (Shift+click in Pixie / Piano Roll), otherwise at bar 1. The pattern gets longer if needed. Nothing gets added to the Playlist.

- Each MIDI track or channel becomes its own sound. The General MIDI instrument picks the closest preset (piano → Keys, bass → Bass, strings → Pad, leads → Lead, and so on).
- The drum channel splits into Kick, Snare, Clap, Hat, Open Hat and Tom.
- The tempo is copied over, the pattern is sized to fit the whole song, and it's placed in the Playlist.
- It opens in **Pixie** with every part in its own lane, with key ranges fitted automatically.

## Sheet music (MusicXML)

Drag a `.mxl`, `.musicxml` or `.xml` file onto the window, or use **Import Audio**. It loads the same way MIDI does: a new pattern with a sound per part, and piano parts split into upper and lower staff. Chords, rests, ties, tempo and grace notes (skipped) are handled. Repeat signs aren't expanded, so copy/paste the repeated sections yourself.

**From a photo or PDF of sheet music:** scan it with **Audiveris** (free, github.com/Audiveris/audiveris/releases), fix any mistakes it shows, export MusicXML, and drag the `.mxl` into Pulse.

## Note Editor (F3)

A waveform editor for any imported sound or track. Open it from the **Note Editor** button, a sampler's **Edit** button, or a track clip's **Edit** button (which preselects that clip's region).

- Drag to select. Ctrl+wheel zooms, wheel or middle-drag scrolls. **Play sel**, **Play all** and **Stop** let you listen.
- Edits apply to the selection, or to the whole sound if nothing is selected: **Cut** (Delete key), **Crop**, **Silence**, **Reverse**, **Normalize**, **Fade In / Out**, **±3 dB**, **Pitch ±1 / ±12** semitones, **Repeat**.
- **New Sound** turns the selection into a new sampler instrument. **To Library** saves it for later.
- Edits change that sound everywhere it's used. Ctrl+Z undoes them.

## Backups

Pulse saves a backup every minute while you're editing, and keeps the last 30. Open **Library → Restore backup...** to jump back to any of them (Ctrl+Z undoes a restore). They live in `%APPDATA%\\Pulse\\history`.

## Library (F4)

Everything you import is saved to the **Library** automatically and stays there across all projects. You can also save note clips: select notes in the Piano Roll or Pixie and press **Ctrl+L** (or the "Save sel" button). From the Library you can drop any audio back in as a Sound or a Track, or paste a note clip into the current pattern. Click a name to rename it. Everything lives in `%APPDATA%\Pulse`.

## Instruments

**Changing a sound but keeping its notes:** right-click a sound's name in the Rack or a Pixie lane, then pick any preset or imported sample. Clicking a preset in the instrument panel does the same thing. The notes, the name and the Pixie lane stay; the name only changes if it was just a preset name.


Drums: Kick, Snare, Clap, Hat, Open Hat (choked by Hat), Tom, 808.
Synths: Bass, Lead, Pad, Pluck, Keys, Supersaw, Sub, Goat Pluck (bouncy square pluck with a pitch blip). The subtractive synth has saw/square/tri/sine/noise waves, up to 3 unison voices, a sub osc, a resonant filter with its own envelope, ADSR, and **Blip** (a quick pitch drop at the start of each note that gives plucks their bounce).

## Selecting notes (Piano Roll + Pixie)

- **Shift+drag** on empty space: box-select (adds to the selection). **Shift+click** a note: toggle it.
- **Drag a selected note:** moves the whole group together, keeping the spacing.
- **Drag a selected note's right edge** (or double-click and drag): every selected note gets longer or shorter by the same amount, and their start spacing doesn't change.
- **Shift+click an empty square**: set the **paste spot** (pink marker). Ctrl+V pastes there, on that sound's lane, keeping the original pitches. The spot moves forward after each paste so you can chain them, the pattern grows if needed, and Esc clears it.
- **Ctrl+C / Ctrl+X / Ctrl+V**: copy / cut / paste. Pasting into the same pattern drops the notes right after the copied block (paste again to keep going). In the Piano Roll it pastes onto the current sound; in Pixie each note goes back to its own sound.
- **Ctrl+A**: select all. **Delete** or **Backspace**: delete the selection. **Esc**: deselect.
- The selection clears when you switch view, sound or pattern, so a leftover selection can never get deleted by accident.
- Clicking empty space without Shift deselects.

## Keys

- **Space**: play / pause (keeps your position; the ■ button rewinds to the start)
- Click or drag any ruler (Piano Roll, Pixie, Playlist) to move the playhead
- **K** (Playlist): cut track clips at the playhead (just the selected clip if one is selected)
- **Z-M / Q-P**: play the selected instrument like a piano. **[ ]** changes octave.
- **Up/Down** (Rack / Playlist): change pattern
- **Backspace / mouse back button / Back button**: return to the last view, pattern and channel you were on
- **Ctrl+Z / Ctrl+Y**: undo/redo
- **Ctrl+S**: save (Ctrl+Shift+S: save as)
- **Ctrl+O**: open
- **Ctrl+N**: new
- **Ctrl+E**: export WAV
- Knobs: drag up/down (shift = fine), scroll, right-click to reset

## Building

Cross-compiles from Linux with mingw-w64:

```
./build.sh
```

This bumps `release/build.txt` and writes `release/Pulse.ex_`. Commit both together and push; running copies pick it up within ~20s.
