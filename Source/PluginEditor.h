#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

// M1 screen: a 160x90 pixel-art scene, upscaled 4x without smoothing.
// The cassette's reels spin with loudness; each strum gives a 1-2 pixel bounce.
// Polls the processor at 60 Hz; never touches the audio thread.
class LyricVisualizerEditor : public juce::AudioProcessorEditor,
                              private juce::Timer
{
public:
    explicit LyricVisualizerEditor (LyricVisualizerProcessor&);
    ~LyricVisualizerEditor() override;

    void paint (juce::Graphics&) override;

    static constexpr int sceneW = 160, sceneH = 90, scale = 4;

private:
    void timerCallback() override;
    void drawScene();
    void drawHud (juce::Graphics&) const;

    LyricVisualizerProcessor& audioProcessor;
    juce::Image scene { juce::Image::ARGB, sceneW, sceneH, true };

    float    level      = 0.0f;   // 0..1, smoothed meter position (-60..0 dB)
    float    impulse    = 0.0f;   // 1 on a strum, decays: drives the bounce
    float    reelAngle  = 0.0f;
    float    scroll     = 0.0f;
    double   time       = 0.0;
    uint32_t lastStrums = 0, strumsSeen = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LyricVisualizerEditor)
};
