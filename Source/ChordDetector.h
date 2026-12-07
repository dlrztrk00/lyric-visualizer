#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <memory>
#include <vector>

// Chord detector: chroma (energy per pitch class) matched against chord templates.
//
// Why its own FFT: at 1024 points (the strum detector) a bin is 43 Hz wide, but
// on a guitar's low strings a semitone is ~5 Hz. 8192 points gives 5.4 Hz bins
// at 44.1 kHz. That is too slow for strum timing (186 ms window) and fine for
// chords, which change at most a few times a second.
//
// Templates include each chord tone's first six harmonics (3rd harmonic = a
// fifth up, 5th = a major third up, ...), because that is what a string
// actually puts into the spectrum. Without them a minor chord's root drifts
// toward a major reading.
//
// Chord index: -1 none, 0..11 major on C..B, 12..23 minor on C..B.
class ChordDetector
{
public:
    void prepare (double sampleRate)
    {
        fs    = sampleRate;
        order = sampleRate > 60000.0 ? 14 : 13;   // keep ~5 Hz bins at 88.2/96 kHz
        size  = 1 << order;
        hop   = size / 4;
        fft   = std::make_unique<juce::dsp::FFT> (order);

        ring.assign ((size_t) size, 0.0f);
        frame.assign ((size_t) (2 * size), 0.0f);
        window.resize ((size_t) size);
        juce::dsp::WindowingFunction<float>::fillWindowingTables (window.data(), (size_t) size,
            juce::dsp::WindowingFunction<float>::hann, false);

        // Map each FFT bin between 100 Hz and 5 kHz to its nearest pitch class.
        binLo = juce::jmax (1, (int) std::ceil (100.0 * size / fs));
        binHi = juce::jmin (size / 2, (int) std::floor (5000.0 * size / fs));
        pitchClass.assign ((size_t) (binHi + 1), 0);
        for (int b = binLo; b <= binHi; ++b)
        {
            const auto midi = 69.0 + 12.0 * std::log2 (b * fs / size / 440.0);
            pitchClass[(size_t) b] = ((int) std::lround (midi) % 12 + 12) % 12;
        }

        buildTemplates();
        reset();
    }

    void reset()
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        chroma.fill (0.0f);
        writePos = sinceHop = 0;
        chord = candidate = -1;
        candidateFrames = 0;
    }

    // Returns true when the reported chord changes.
    bool processSample (float x) noexcept
    {
        if (ring.empty()) return false;
        ring[(size_t) writePos] = x;
        writePos = (writePos + 1) % size;
        if (++sinceHop < hop) return false;
        sinceHop = 0;
        return analyseFrame();
    }

    int getChord() const noexcept { return chord; }
    float getConfidence() const noexcept { return confidence; }
    const std::array<float, 12>& getChroma() const noexcept { return chroma; }

    static juce::String chordName (int c)
    {
        static const char* const names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        if (c < 0) return "-";
        return juce::String (names[c % 12]) + (c >= 12 ? "m" : "");
    }

private:
    void buildTemplates()
    {
        // semitones above the note for harmonics 1..6
        const int harmonicSemis[] = { 0, 12, 19, 24, 28, 31 };
        for (int c = 0; c < 24; ++c)
        {
            auto& t = templates[(size_t) c];
            t.fill (0.0f);
            const int root  = c % 12;
            const int third = c >= 12 ? 3 : 4;
            for (int interval : { 0, third, 7 })
                for (int h = 0; h < 6; ++h)
                    t[(size_t) ((root + interval + harmonicSemis[h]) % 12)] += std::pow (0.6f, (float) h);

            float norm = 0.0f;
            for (auto v : t) norm += v * v;
            norm = std::sqrt (norm);
            for (auto& v : t) v /= norm;
        }
    }

    bool analyseFrame() noexcept
    {
        double energy = 0.0;
        for (int i = 0; i < size; ++i)
        {
            const auto s = ring[(size_t) ((writePos + i) % size)];
            energy += (double) s * s;
            frame[(size_t) i] = s * window[(size_t) i];
        }
        if (std::sqrt (energy / size) < 0.0025)   // ~-52 dBFS: silence, hold the last chord
            return false;

        std::fill (frame.begin() + size, frame.end(), 0.0f);
        fft->performFrequencyOnlyForwardTransform (frame.data(), true);

        std::array<float, 12> raw {};
        for (int b = binLo; b <= binHi; ++b)
            raw[(size_t) pitchClass[(size_t) b]] += std::sqrt (frame[(size_t) b]);   // sqrt: tame the bass

        float peak = 1e-9f;
        for (auto v : raw) peak = juce::jmax (peak, v);
        for (size_t i = 0; i < 12; ++i)
            chroma[i] = 0.6f * chroma[i] + 0.4f * (raw[i] / peak);   // smooth over ~3 frames

        float cnorm = 0.0f;
        for (auto v : chroma) cnorm += v * v;
        cnorm = std::sqrt (cnorm) + 1e-9f;

        int best = -1;
        float bestScore = 0.0f;
        for (int c = 0; c < 24; ++c)
        {
            float dot = 0.0f;
            for (size_t i = 0; i < 12; ++i) dot += chroma[i] * templates[(size_t) c][i];
            const auto score = dot / cnorm;
            if (score > bestScore) { bestScore = score; best = c; }
        }
        confidence = bestScore;

        // A new chord must win 3 frames in a row (~140 ms) and match reasonably.
        if (best != chord && bestScore > 0.7f)
        {
            if (best == candidate) ++candidateFrames;
            else { candidate = best; candidateFrames = 1; }

            if (candidateFrames >= 3)
            {
                chord = best;
                candidateFrames = 0;
                return true;
            }
        }
        else
        {
            candidate = -1;
            candidateFrames = 0;
        }
        return false;
    }

    std::unique_ptr<juce::dsp::FFT> fft;
    double fs = 44100.0;
    int order = 13, size = 8192, hop = 2048, binLo = 1, binHi = 1;
    std::vector<float> ring, frame, window;
    std::vector<int> pitchClass;
    std::array<std::array<float, 12>, 24> templates {};
    std::array<float, 12> chroma {};
    int writePos = 0, sinceHop = 0;
    int chord = -1, candidate = -1, candidateFrames = 0;
    float confidence = 0.0f;
};
