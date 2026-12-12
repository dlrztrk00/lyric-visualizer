# Lyric Visualizer (working title)

An audio plugin (AU + VST3) for guitar, built with [JUCE](https://juce.com).
You write your lyrics inside the DAW. While you play, they appear on screen and
react to the guitar. The look is a 90s TV and a pixel-art game, with a calm
cassette tape as the character.

![The plugin while playing: a pixel-art cassette on night hills, a score and combo counter, the chord G, and a lyric line filling in letter by letter in the colours of the chords it was sung on](docs/images/screen.jpg)

## Status: M6, recording-ready (built 2026-12-09, not yet tried in Logic)

## What the guitar does to the screen

| You play | The screen |
|---|---|
| a chord | the whole scene changes palette, like an old console changing levels; the chord name sits top right |
| a strum | sparks, a VHS tracking slip, a flash of static, score and combo; the cassette bounces a pixel or two |
| louder | the hills scroll faster, the reels spin faster, the lyrics grow a little |
| distortion | jagged hills, red split from blue, jittering rows; the HUD reads CLEAN / CRUNCH / FUZZ |

**Chords pick the colour.** The root sets the hue on a 12-step wheel (C red,
each semitone 30° on); minor is the same hue, less saturated.

![Three frames side by side: C in red and orange, G in blue and purple, F in green and blue with jagged hills](docs/images/chords.jpg)

**Tone sets the texture.** Clean is smooth and calm; turn up the drive and the
picture breaks up with it.

![The scene played through fuzz: jagged hills, the cassette smeared with a VHS slip, red and blue split apart on the lyrics](docs/images/distorted.jpg)

**Lyrics live in the plugin.** Write them in the panel, then play the song and
tap as each line starts. The times are kept in beats, so a line stays on its
bar if the tempo changes, and everything is saved in the Logic project.

![The lyrics panel on its SYNC page: four lines with their start times, the playing line framed in green, and TAP, UNDO and CLEAR ALL buttons](docs/images/lyrics-panel.jpg)

On screen, the line playing now fills in letter by letter (karaoke), and each
letter keeps the colour of the chord it was sung on, so a finished line shows
the chords under it.

**Made to be screen-recorded.** The window scales from its corner and stays
pixel-sharp; **○ CLEAN** hides the controls for a take.

![Clean view: the same scene with the top-centre controls hidden; only score, hearts, chord, tone and lyrics remain](docs/images/clean-view.jpg)

Images are from the Standalone's demo mode (see below), not a real take.

## How it works

- Loads in Logic as an audio effect (`aufx`). Audio passes through untouched.
- **Strum detection:** spectral flux on log-compressed magnitudes, with an
  adaptive threshold and peak picking (1024-point FFT, 256-sample hop, 80 ms
  refractory). Synthetic test: 28/28 strums, no false alarms, worst lag 17 ms.
- **Timbre ("tone", 0 = dark/clean, 1 = bright/distorted):** half spectral
  centroid, half the share of energy above 1.5 kHz, both on log scales,
  computed in the same FFT frame. Calibrated on Logic's guitar samples, clean
  (0.16–0.34) and through tanh overdrive (0.46–0.70).
- **Chords:** their own 8192-point FFT (5.4 Hz bins, so the low strings'
  semitones separate), folded into a 12-bin chroma between 100 Hz and 1.5 kHz
  (higher, overtones fake notes: an open Em read as E), matched against 24
  major/minor templates that include each note's first six harmonics, with a
  bonus for the chord whose root is the bass note. A new chord takes over when
  it beats the current one by a small margin, checked every ~23 ms. Right
  after a strum (when chords really change) it looks at only the audio since
  the strum, first at 55 ms after the attack, and switches at once if the
  winner clearly leads, or one look later if not. Between strums a change
  needs ~370 ms of agreement (there it's usually flicker).
  Tests: ten real voicings (open E A D G Am Em Dm C, barre F and Bm) named 10/10
  clean and overdriven, and 98-100% of the time with detuned, inharmonic strings
  through reverb; C G Am F through reverb and hiss followed 100% of the time,
  a change shows on average 59 ms after the strum (149 ms before 2026-12-07),
  slowest 78 ms, one brief wrong colour in the whole song. `LATENCIES=1` prints each change.
- **The screen:** a 160x90 pixel-art game scene upscaled 4x, under a CRT/VHS
  layer. The cassette stays calm: its reels spin with loudness, and each strum
  gives a 1–2 pixel bounce. The world carries the energy instead:
  - loudness → how fast the hills and ground scroll (parallax), and the hearts
  - each strum → a spark burst (bigger when harder), a VHS tracking slip, a
    flash of static, and score + combo in the HUD
  - tone → clean is smooth and calm; distorted grows jagged ridges on the
    hills, splits red from blue, jitters rows, adds static and speeds up the
    sparks. The HUD reads CLEAN / CRUNCH / FUZZ.
  - chord → palette swap of the whole scene, like an old console changing
    levels: the root picks the hue on a 12-step wheel (C red, every semitone
    30 degrees on), minor is the same hue less saturated; eyes and sparks take
    the opposite hue. The chord name sits in the HUD.
  - always on: scanlines, curved-tube vignette, light static

- **Lyrics (M4):** the line playing now sits in an RPG-style dialog box along
  the bottom, typed in letter by letter (~40 a second); long lines wrap to two
  rows. **✎ LYRICS** (top centre) opens the editor:
  - **WRITE** — type or paste the lyrics, one line per row (blank rows are
    dropped). Editing keeps each line's time when its text is unchanged, so a
    typo fix untimes only that line and inserting a line shifts nothing.
  - **SYNC** — play the song in Logic and press **TAP** (or Return / ↓ / T)
    as each line starts; the red frame is the next line, green the one
    playing. Click a line to tap it next; **UNDO** (or ↑ / Backspace) steps
    back; **CLEAR ALL** removes every time.
  A tap stores the playhead in seconds and in beats; playback uses beats when
  Logic gives them, so a line stays on its bar if the tempo changes. The
  lyrics are saved in the plugin state, i.e. in the Logic project. The
  playhead is stamped like the strums (when it's heard), so tapping and
  playback line up within the same mode; tap in the mode you'll play in.
- **VCR display**, top centre: ● LIVE / ▶ PLAYBACK (click to switch) and the
  timecode. If the timecode doesn't move while Logic plays, the playhead isn't
  reaching the plugin.

- **Animated lyrics (M5).** Two styles, switched by clicking ♪ KARAOKE /
  ✦ PARTICLE (top centre; also the **Lyrics style** parameter):
  - **Karaoke** (default): the whole line is there to read, dim, and fills in
    letter by letter over most of the line's time (never slower than ~5
    letters a second). Each letter takes the colour of the chord playing when
    it fills, so a finished line records the chords under it. Each letter hops
    as it fills; a strum lifts the last few filled letters. Loudness makes the
    text a little bigger (up to +12%). Distortion splits red from blue on the
    filled letters and makes them jitter; clean stays crisp.
  - **Particle**: the line stays still, white and readable; the scene carries
    the music.
  The line wraps to two rows and shrinks only if it has to.

- **Recording-ready (M6).** Takes are made by screen-recording the plugin
  next to Logic and a camera window, so:
  - the window resizes from its corner (640x360 up to 2560x1440, 16:9); the
    whole screen is drawn in a 640x360 space and scaled as one, so the pixel
    scene stays crisp and text is redrawn sharp. The size is saved with the
    project.
  - **○ CLEAN** (top centre) hides the on-screen controls; they come back for
    2 s when the mouse moves over the window (the first click only brings
    them back). Score, hearts, chord, tone and lyrics stay.
  Offline video export was the original M6; dropped 2026-12-09 in favour of
  live screen recording.

## Live and Playback

The mode sits top centre on the screen, like a VCR display; click it to
switch (it's also the **Mode** parameter). Default: Live.

- **● LIVE** — for playing through it. Adds no delay to what you hear. The
  picture follows the analysis: a chord shows ~60 ms after a clear strum, up
  to ~0.5 s when no strum was detected (soft, legato playing).
- **▶ PLAYBACK** — for recorded tracks and video. The plugin reports 0.75 s of
  latency; Logic then feeds the track that much early and lines the project
  up, and the plugin delays its own audio by the same amount. The analysis
  hears every strum before you do, so each strum and chord change is shown
  where it happened: on the strum (within a few ms) or, with no detected
  strum, within ~±100 ms of the change. Playing live through it in this mode,
  you'd hear yourself 0.75 s late. After switching, stop and restart playback.
  A change is never placed before one decided ahead of it (a change found
  between strums is back-dated further than one right after a strum, and
  out of order the older chord stayed on screen).

The screen checks for events 120 times a second (animation still steps at
60), so a strum or chord lands ~4 ms sooner on average and in step with a
120 Hz display. In Live the analysis itself is the floor: earlier looks after
a strum (40–50 ms instead of 55) only added wrong flashes (sweep 2026-12-08).

Logic gives this AU no host time (it runs out of process), so the plugin keeps
its own clock: the latest wall time at which each sample count was reached.
**Visual delay** (0–500 ms, default 0, in Logic's View → Controls) shifts the
whole picture later if it still looks early on your setup.

Logic loads a rebuilt plugin only after a full quit (Cmd+Q).

Sync diagnostics: `touch ~/Library/Logs/LyricVisualizer-sync.log` turns on a
log of when each strum/chord was decided, placed and shown; delete the file to
turn it off.

## Demo mode

To check the look without a guitar, launch the Standalone with `LV_DEMO=1`:
it strums every 0.5 s, sweeps tone from clean to fuzz and back over 12 s,
plays C G Am F, four strums each, and loops four demo lyric lines.

```bash
open --env LV_DEMO=1 "build/LyricVisualizer_artefacts/Release/Standalone/Lyric Visualizer.app"
```

Dev options, all with `LV_DEMO=1`:
- `LV_WIDTH=1280` opens the window at that width (for checking the scaling).
- `LV_SNAPSHOT=<folder>` saves a 2x PNG of the window every 0.75 s for the
  first 15 s (how the images above were made); `LV_CLEAN=1` starts in clean
  view; `LV_PANEL=1` opens the lyrics panel.

## Test the analyser

```bash
build/onset_test_artefacts/Release/onset_test                 # synthetic strums + clean/dark/distorted timbre -> PASS/FAIL
build/onset_test_artefacts/Release/onset_test take.wav        # strum count + median timbre of a real take
DRIVE=30 build/onset_test_artefacts/Release/onset_test take.wav   # same, through tanh overdrive first
ONSET_TIMES=1 build/onset_test_artefacts/Release/onset_test take.wav   # also print every strum time
CHORDS=1 build/onset_test_artefacts/Release/onset_test take.wav        # also print the chord timeline
NO_STRUMS=1 build/onset_test_artefacts/Release/onset_test             # chord tests as if no strum were detected
LATENCIES=1 STAMPS=1 build/onset_test_artefacts/Release/onset_test    # per-change latency and placement error
```

## Build

Requires CMake and the Xcode toolchain. JUCE 8.0.15 is fetched automatically.

Command line:

```bash
cmake -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Xcode project (open `build-xcode/LyricVisualizer.xcodeproj` to debug):

```bash
cmake -B build-xcode -G Xcode
cmake --build build-xcode --config Release
```

On a fresh Mac, the Xcode generator needs Xcode's first-launch components first:
`sudo xcodebuild -runFirstLaunch`.

The AU and VST3 are copied into `~/Library/Audio/Plug-Ins/` on build.

## Validate the AU

```bash
auval -v aufx Lyv1 Dlra
```

## In Logic

Put it as an insert on the guitar track (Audio FX → Dilara → Lyric Visualizer).
A clean DI signal works best for the analysis.
