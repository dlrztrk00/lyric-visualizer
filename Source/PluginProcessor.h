#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include "GuitarAnalyser.h"
#include "ChordDetector.h"
#include "Lyrics.h"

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

    // What the screen shows, stamped with when its audio will be heard.
    //
    // Why: Logic processes recorded tracks ahead of playback, by hundreds of ms
    // at times, so reacting the moment the audio arrives puts the picture ahead
    // of the sound. Each block's host time (from the AU timestamp) says when it
    // plays; the editor holds every event until then. Clock: mach host time in
    // ns, the same as nowNs().
    struct Event
    {
        enum Type { level, tone, strum, chord, transport };
        int64_t atNs;
        Type type;
        float value;
        int64_t decidedNs = 0;   // sync log: when the audio thread saw it
        int32_t blockSize = 0;
        int32_t playbackMode = 0;
        // transport only: the host playhead at this block's first sample
        double seconds = 0.0, ppq = 0.0, bpm = 120.0;
        bool playing = false, hasPpq = false;
    };

    static int64_t nowNs() noexcept;

    // The song's lyrics, saved with the project. Message thread only; the
    // version goes up on every change so the editor knows to redraw.
    template <typename Fn> auto withLyrics (Fn&& fn)
    {
        const juce::ScopedLock sl (lyricsLock);
        return fn (lyrics);
    }
    void lyricsChanged() noexcept { ++lyricsVersion; }
    uint32_t getLyricsVersion() const noexcept { return lyricsVersion.load(); }

    // 0 Live (no added delay), 1 Playback (lookahead; see processBlock).
    juce::AudioParameterChoice& getModeParameter() noexcept { return *mode; }

    // 0 Karaoke (the line fills with the chords), 1 Particle (still text).
    juce::AudioParameterChoice& getStyleParameter() noexcept { return *style; }

    // Window size and clean view: not parameters, just remembered in the project.
    int  getEditorWidth() const noexcept { return editorWidth; }
    void setEditorWidth (int w) noexcept { editorWidth = w; }
    bool getCleanView() const noexcept { return cleanView; }
    void setCleanView (bool c) noexcept { cleanView = c; }

    // Message thread: takes the next waiting event. False when none.
    bool popEvent (Event&) noexcept;

private:
    std::atomic<float> rms { 0.0f }, peak { 0.0f };
    std::atomic<uint32_t> strumCount { 0 };
    std::atomic<float> tone { 0.0f };
    std::atomic<int> chord { -1 };

    // Fine-tune on top of the host time: shifts everything the screen shows
    // later by this much (0-500 ms), for setups where it still runs early.
    juce::AudioParameterFloat* visualDelayMs = nullptr;
    double currentFs = 44100.0;

    juce::AudioParameterChoice* mode = nullptr;   // 0 Live, 1 Playback
    juce::AudioParameterChoice* style = nullptr;  // 0 Karaoke, 1 Particle
    int  editorWidth = 640;
    bool cleanView = false;
    static constexpr double lookaheadSeconds = 0.75;   // > the slowest decision (~600 ms between strums)
    int lookaheadSamples = 0, delayPos = 0;
    juce::AudioBuffer<float> delayLine;
    bool playbackActive = false;
    int64_t samplesSeen = 0;
    double clockOrigin = -1.0e18;
    int64_t lastChordNs = 0;

    Lyrics lyrics;
    juce::CriticalSection lyricsLock;
    std::atomic<uint32_t> lyricsVersion { 0 };

    void pushEvent (const Event&) noexcept;
    juce::AbstractFifo fifo { 4096 };
    std::array<Event, 4096> events {};

    GuitarAnalyser onsets;
    ChordDetector chords;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LyricVisualizerProcessor)
};
