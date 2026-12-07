#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

// M0 screen: a blocky 90s-style level meter on a CRT-ish background.
// Polls the processor at 30 Hz; never touches the audio thread.
class LyricVisualizerEditor : public juce::AudioProcessorEditor,
                              private juce::Timer
{
public:
    explicit LyricVisualizerEditor (LyricVisualizerProcessor&);
    ~LyricVisualizerEditor() override;

    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;

    LyricVisualizerProcessor& audioProcessor;

    float shownRms  = 0.0f;   // smoothed, so the meter falls instead of flickering
    float heldPeak  = 0.0f;
    int   holdTicks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LyricVisualizerEditor)
};
