# Lyric Visualizer (working title)

An audio plugin (AU + VST3) for guitar, built with [JUCE](https://juce.com).
You write your lyrics inside the DAW. While you play, they appear on screen and
react to the guitar: chords pick the colour, loudness sets the size, strums
make them bounce, and tone shapes the texture. The look is a 90s TV and a
pixel-art game, with a cassette tape as the character.

## Status: M0, skeleton

What works now:
- Loads in Logic as an audio effect (`aufx`). Audio passes through untouched.
- The window shows a blocky level meter with a peak hold, plus scanlines.

Next: M1, where loudness and strum detection drive the first visual.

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
A clean DI signal works best for the analysis that comes in later milestones.
