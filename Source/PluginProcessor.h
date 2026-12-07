#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>

// M0: passes audio through untouched and measures it.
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

    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    // Linear gain, 0..1+. Safe to call from any thread.
    float getRms() const noexcept  { return rms.load (std::memory_order_relaxed); }
    float getPeak() const noexcept { return peak.load (std::memory_order_relaxed); }

private:
    std::atomic<float> rms { 0.0f }, peak { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LyricVisualizerProcessor)
};
