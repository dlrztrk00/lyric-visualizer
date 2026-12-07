#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include "GuitarAnalyser.h"
#include "ChordDetector.h"

// Passes audio through untouched and listens: loudness (RMS/peak), strums, timbre, chords.
// The audio thread writes the levels; the editor reads them on the message thread.
class LyricVisualizerProcessor : public juce::AudioProcessor
{
public:
    LyricVisualizerProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Linear gain, 0..1+. Safe to call from any thread.
    float getRms() const noexcept  { return rms.load (std::memory_order_relaxed); }
    float getPeak() const noexcept { return peak.load (std::memory_order_relaxed); }

    // Increments once per detected strum. The editor compares it with the last
    // value it saw, so no strum is lost between two repaints.
    uint32_t getStrumCount() const noexcept { return strumCount.load (std::memory_order_relaxed); }

    // Timbre, 0 = dark / clean, 1 = bright / distorted (see GuitarAnalyser::getTone).
    float getTone() const noexcept { return tone.load (std::memory_order_relaxed); }

    // -1 none yet, 0..11 major C..B, 12..23 minor (see ChordDetector).
    int getChord() const noexcept { return chord.load (std::memory_order_relaxed); }

private:
    std::atomic<float> rms { 0.0f }, peak { 0.0f };
    std::atomic<uint32_t> strumCount { 0 };
    std::atomic<float> tone { 0.0f };
    std::atomic<int> chord { -1 };

    // How long the screen waits before showing a new chord. The detector
    // decides ~60 ms after a strum, which can be ahead of what you hear: Logic
    // processes playback ahead of time, and the interface's output buffer
    // delays the sound. The right value depends on the setup, so it's a knob.
    juce::AudioParameterFloat* chordDelayMs = nullptr;
    int pendingChord = -1, pendingLeft = 0;
    double currentFs = 44100.0;

    GuitarAnalyser onsets;
    ChordDetector chords;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LyricVisualizerProcessor)
};
