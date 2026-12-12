#pragma once

#include <deque>

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "LyricsPanel.h"
#include "LyricRenderer.h"
#include <vector>

// Screen (M3): a 160x90 pixel-art game scene, upscaled 4x without smoothing,
// under a CRT/VHS layer. The cassette stays calm (1-2 px bounce); the world
// around it carries the energy:
//   loudness -> scroll speed, reel speed, hearts
//   strum    -> spark burst, VHS tracking slip, flash, score + combo
//   tone     -> clean: smooth and calm; distorted: jagged hills, RGB split,
//               static, jittering rows, faster sparks
//   chord    -> palette swap of the whole scene; chord name in the HUD
// Lyrics (M4-M5): the line playing now sits in an RPG-style dialog box at the
// bottom, animated by the guitar (see LyricRenderer). LYRICS opens the
// editor; KARAOKE / PARTICLE switches the style.
// Polls the processor at 120 Hz; never touches the audio thread.
class LyricVisualizerEditor : public juce::AudioProcessorEditor,
                              private juce::Timer
{
public:
    explicit LyricVisualizerEditor (LyricVisualizerProcessor&);
    ~LyricVisualizerEditor() override;

    void paint (juce::Graphics&) override;

    void resized() override;

    static constexpr int sceneW = 160, sceneH = 90, scale = 4;
    static constexpr int baseW = sceneW * scale, baseH = sceneH * scale;   // drawing space; the window scales it

private:
    struct Spark { float x, y, vx, vy, life; };

    // Every scene colour that follows the chord.
    struct Palette { juce::Colour sky[5], farHills, nearHills, ground, accent; };
    static Palette paletteFor (int chord);

    void timerCallback() override;
    bool pollEvents();
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    float zoom() const { return (float) getWidth() / (float) baseW; }

    // Clean view, for screen recordings: the on-screen controls hide, and come
    // back for 2 s when the mouse moves over the window.
    bool   cleanView = false;
    double lastMouseMove = -10.0;
    bool   controlsShown() const { return ! cleanView || time - lastMouseMove < 2.0; }
    juce::Rectangle<int> cleanArea() const  { return { 446, 38, 90, 28 }; }
    // VCR-style display, top centre: mode + timecode, and the lyrics button.
    juce::Rectangle<int> modeArea() const   { return { 210, 8, 200, 28 }; }
    juce::Rectangle<int> lyricsArea() const { return { 210, 38, 98, 28 }; }
    juce::Rectangle<int> styleArea() const  { return { 310, 38, 134, 28 }; }
    PlayheadNow playheadNow() const;
    juce::Rectangle<int> dialogBox() const  { return { 6 * scale, 72 * scale, 148 * scale, 15 * scale }; }
    void onStrum();
    void syncLog (const LyricVisualizerProcessor::Event&, int64_t now);
    void drawScene();
    void drawHud (juce::Graphics&) const;
    void drawCrt (juce::Graphics&);

    LyricVisualizerProcessor& audioProcessor;
    juce::Image scene { juce::Image::ARGB, sceneW, sceneH, true };
    juce::Image redFringe { juce::Image::ARGB, sceneW, sceneH, true };   // RGB split layers
    juce::Image blueFringe { juce::Image::ARGB, sceneW, sceneH, true };
    juce::Random rng;
    std::vector<Spark> sparks;
    std::vector<juce::Point<int>> stars;   // fixed random sky, generated once

    float    level      = 0.0f;   // 0..1, smoothed meter position (-60..0 dB)
    float    tone       = 0.0f;   // 0..1, smoothed slowly: timbre shouldn't flicker
    float    impulse    = 0.0f;   // 1 on a strum, decays: bounce + flash
    float    tracking   = 0.0f;   // VHS slip strength, kicked by strums
    int      trackingY  = 0;      // scene row where the slip band starts
    float    reelAngle  = 0.0f;
    float    scroll     = 0.0f;
    double   time       = 0.0, lastStrumTime = -10.0;
    int      score = 0, combo = 0;
    int      chord = -1;
    Palette  pal = paletteFor (-1);
    std::deque<LyricVisualizerProcessor::Event> waiting;   // popped, not yet due
    float    targetLevel = 0.0f, targetTone = 0.0f;
    uint32_t timerTick = 0;
    juce::String snapshotDir;   // LV_SNAPSHOT, dev only
    double   lastSnapshot = -1.0;
    int      snapshotCount = 0;
    void     saveSnapshot();
    bool     demo = false;
    bool     demoLyricsLoaded = false;   // LV_DEMO=1: fake input, for checking the look without a guitar

    // Playhead, as heard: the last transport event that came due.
    LyricVisualizerProcessor::Event lastTransport { 0, LyricVisualizerProcessor::Event::transport, 0.0f };
    bool     haveTransport = false;

    // The line on screen, refreshed every frame.
    int          lyricIndex = -1;
    juce::String lyricText;
    double       lyricInto = 0.0;   // seconds since the line started
    double       lyricDuration = 4.0;
    LyricRenderer lyricRenderer;

    LyricsPanel lyricsPanel { audioProcessor, [this] { return playheadNow(); } };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LyricVisualizerEditor)
};
