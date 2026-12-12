# Lyric Visualizer (working title)

An audio plugin (AU + VST3) for guitar, built with [JUCE](https://juce.com).
Write your lyrics inside the DAW; while you play, they appear on screen and
react to the guitar. The look is a 90s TV and a pixel-art game, with a calm
cassette tape as the character.

![The plugin while playing: a pixel-art cassette on night hills, a score and combo counter, the chord G, and a lyric line filling in letter by letter in the colours of the chords it was sung on](docs/images/screen.jpg)

**Status:** working in Logic Pro (M0–M5 checked); M6, recording-ready, built
2026-12-09 and not yet tried in Logic.

## What the guitar does

| You play | The screen |
|---|---|
| a chord | the whole scene changes palette; the root picks the hue (C red, each semitone 30° on), minor is less saturated |
| a strum | sparks, a VHS tracking slip, a flash of static, score and combo; the cassette bounces |
| louder | the hills scroll faster, the reels spin faster, the lyrics grow a little |
| distortion | jagged hills, red split from blue, jittering rows; the HUD reads CLEAN / CRUNCH / FUZZ |

![Three frames side by side: C in red and orange, G in blue and purple, F in green and blue with jagged hills](docs/images/chords.jpg)

![The scene played through fuzz: jagged hills, the cassette smeared with a VHS slip, red and blue split apart on the lyrics](docs/images/distorted.jpg)

## Using it

Put it as an insert on the guitar track (Audio FX → Dilara → Lyric
Visualizer); a clean DI signal works best. The controls sit top centre:

- **✎ LYRICS** opens the editor. **WRITE**: paste the lyrics, one line per
  row. **SYNC**: play the song and press **TAP** (or Return) as each line
  starts. Times are kept in beats, so a line stays on its bar if the tempo
  changes; everything is saved in the Logic project.
- **♪ KARAOKE / ✦ PARTICLE**: Karaoke fills the line in letter by letter, each
  letter in the colour of the chord it was sung on. Particle keeps it still
  and white.
- **● LIVE / ▶ PLAYBACK**: see below.
- **○ CLEAN** hides these controls for screen recording; they come back for
  2 s when the mouse moves over the window. The window scales from its corner
  (16:9, up to 2560x1440) and stays pixel-sharp.

![The lyrics panel on its SYNC page: four lines with their start times, the playing line framed in green, and TAP, UNDO and CLEAR ALL buttons](docs/images/lyrics-panel.jpg)

### Live or Playback

A chord has to be heard before it can be named, so the picture can't be ahead
of the analysis.

- **Live** (default), for playing through it: no added delay; a chord change
  shows ~60 ms after the strum.
- **Playback**, for recorded tracks: the plugin reports 0.75 s of latency, so
  it hears every strum ahead of time and shows each change on the strum itself
  (within a few ms). Played live in this mode you'd hear yourself late.

**Visual delay** (Logic's View → Controls, 0–500 ms) shifts the picture later
if it still looks early on your setup. Logic loads a rebuilt plugin only after
a full quit (Cmd+Q).

## How it works

- **Strums:** spectral flux with an adaptive threshold (1024-point FFT).
  Synthetic test: 28/28 strums, no false alarms, worst lag 17 ms.
- **Tone:** spectral centroid plus the share of energy above 1.5 kHz, scaled
  0 (clean) to 1 (distorted).
- **Chords:** an 8192-point FFT folded into 12 notes (100 Hz–1.5 kHz), matched
  against 24 major/minor templates with a bonus for the bass note. Right after
  a strum it looks at only the audio since the strum. Ten real voicings named
  10/10, clean and overdriven.
- **Timing:** events are stamped with when they're heard, on the plugin's own
  clock (Logic gives this AU no host time), and shown when due; the screen
  checks 120 times a second.
- **Screen:** a 160x90 pixel scene upscaled 4x under a CRT/VHS layer, drawn in
  a 640x360 space and scaled as one.

## Build

Requires CMake and the Xcode toolchain; JUCE 8.0.15 is fetched automatically.
The AU and VST3 are copied into `~/Library/Audio/Plug-Ins/` on build.

```bash
cmake -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
auval -v aufx Lyv1 Dlra
```

For an Xcode project: `cmake -B build-xcode -G Xcode` (a fresh Mac may need
`sudo xcodebuild -runFirstLaunch` first).

## Tests and demo

```bash
build/onset_test_artefacts/Release/onset_test            # strums, tone, chords, lyrics -> PASS/FAIL
build/onset_test_artefacts/Release/onset_test take.wav   # strums and tone of a real take
```

Options: `CHORDS=1` prints the chord timeline, `ONSET_TIMES=1` every strum,
`LATENCIES=1 STAMPS=1` per-change latency, `NO_STRUMS=1` chords without strum
detection, `DRIVE=30` runs the take through overdrive first.

Demo mode fakes a guitar (strums every 0.5 s, C G Am F, tone sweeping clean to
fuzz) so the look can be checked without one:

```bash
open --env LV_DEMO=1 "build/LyricVisualizer_artefacts/Release/Standalone/Lyric Visualizer.app"
```

With it: `LV_WIDTH=1280` sets the window width, `LV_SNAPSHOT=<folder>` saves
2x PNGs for 15 s (how the images here were made), `LV_CLEAN=1` starts in clean
view, `LV_PANEL=1` opens the lyrics panel. The images are demo mode, not a
real take.

Sync diagnostics: `touch ~/Library/Logs/LyricVisualizer-sync.log` turns on a
timing log; delete the file to turn it off.
