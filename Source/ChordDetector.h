#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <memory>
#include <vector>

// Chord detector: chroma (energy per pitch class, 100 Hz-1.5 kHz) matched against
// chord templates, with a bonus for the chord whose root is the bass note.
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
        hop   = size / 8;   // ~23 ms: a change can register sooner
        fft   = std::make_unique<juce::dsp::FFT> (order);

        ring.assign ((size_t) size, 0.0f);
        frame.assign ((size_t) (2 * size), 0.0f);
        window.resize ((size_t) size);
        juce::dsp::WindowingFunction<float>::fillWindowingTables (window.data(), (size_t) size,
            juce::dsp::WindowingFunction<float>::hann, false);

        // Map each FFT bin to its nearest pitch class: 100 Hz..chromaTopHz for the
        // chord, 70..260 Hz (low E to middle C) for the bass note.
        binLo     = juce::jmax (1, (int) std::ceil (100.0 * size / fs));
        binHi     = juce::jmin (size / 2, (int) std::floor ((double) chromaTopHz * size / fs));
        bassBinLo = juce::jmax (1, (int) std::ceil (70.0 * size / fs));
        bassBinHi = (int) std::floor (260.0 * size / fs);
        pitchClass.assign ((size_t) (juce::jmax (binHi, bassBinHi) + 1), 0);
        for (int b = 1; b < (int) pitchClass.size(); ++b)
        {
            const auto midi = 69.0 + 12.0 * std::log2 (b * fs / size / 440.0);
            pitchClass[(size_t) b] = ((int) std::lround (midi) % 12 + 12) % 12;
        }

        buildTemplates();
        reset();
    }

    void reset()
    {
        freshFrames = strumWindow = 0;
        samplesSinceStrum = 1 << 30;
        std::fill (ring.begin(), ring.end(), 0.0f);
        chroma.fill (0.0f);
        bassChroma.fill (0.0f);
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
        if (samplesSinceStrum < size) ++samplesSinceStrum;
        // The first look after a strum happens as soon as there is enough audio
        // for it, not at the next hop.
        const bool firstLook = samplesSinceStrum == minPostStrum();
        if (++sinceHop < hop && ! firstLook) return false;
        sinceHop = 0;
        return analyseFrame();
    }

    // Call when the strum detector fires. A strum is exactly when a chord change
    // happens, so for the next few frames: forget the old chord's smoothing
    // history and confirm a new chord after 1-2 frames instead of 16.
    //
    // Also: until a full window has passed, analyse only the audio since the
    // strum. A full window right after a strum is mostly the old chord ringing,
    // and the Hann window weighs the newest samples (the new chord) least.
    void notifyStrum() noexcept
    {
        freshFrames = 6; strumWindow = 12;                     // ~140 ms, ~280 ms
        samplesSinceStrum = (int) (strumLagSeconds * fs);
    }

    int getChord() const noexcept { return chord; }

    // How far back the last change most likely began, in samples: the strum's
    // attack when it came right after one; otherwise the first frame that
    // agreed on it, minus one window (measured 2026-12-07 on the progression
    // without strums: half a window placed changes ~90 ms late; a full one
    // within about +-100 ms). Lets Playback mode place a change where it
    // happened, not where it was decided (60-600 ms later).
    int getSamplesSinceAttack() const noexcept { return lastChangeLookback; }

    // The strum detector fires this long after the attack.
    static constexpr double strumLagSeconds = 0.017;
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
        // Right after a strum: only the samples since it, with their own Hann
        // window, zero-padded. The first look happens 55 ms after the attack
        // (processSample triggers it then, not at the next hop); shorter looks
        // misread the chord more often. Tuned 2026-12-07 on the progression
        // test: 50-60 ms all 100% right with 1-2 wrong flashes; 35-45 ms gave
        // 8-12 flashes.
        const bool postStrum = samplesSinceStrum < size;
        const int  len       = postStrum ? samplesSinceStrum : size;
        if (postStrum && len < minPostStrum())
            return false;

        std::fill (frame.begin(), frame.end(), 0.0f);
        double energy = 0.0;
        const int start = writePos + size - len;   // oldest sample to use
        for (int i = 0; i < len; ++i)
        {
            const auto s = ring[(size_t) ((start + i) % size)];
            energy += (double) s * s;
            const auto w = postStrum ? 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) (len - 1))
                                     : window[(size_t) i];
            frame[(size_t) i] = s * w;
        }
        if (std::sqrt (energy / len) < 0.0025)   // ~-52 dBFS: silence, hold the last chord
            return false;

        fft->performFrequencyOnlyForwardTransform (frame.data(), true);

        std::array<float, 12> raw {};
        for (int b = binLo; b <= binHi; ++b)
            raw[(size_t) pitchClass[(size_t) b]] += std::sqrt (frame[(size_t) b]);   // sqrt: tame the bass

        float peak = 1e-9f;
        for (auto v : raw) peak = juce::jmax (peak, v);
        const bool fresh = freshFrames > 0;
        const auto keep  = fresh ? 0.0f : 0.775f;   // smooth over ~140 ms, except right after a strum
        for (size_t i = 0; i < 12; ++i)
            chroma[i] = keep * chroma[i] + (1.0f - keep) * (raw[i] / peak);

        // Bass: the strongest pitch class among the low strings. On guitar the
        // lowest note almost always names the chord (an open Em's E, not the B
        // that two strings and every E overtone pile up).
        std::array<float, 12> bassRaw {};
        for (int b = bassBinLo; b <= bassBinHi; ++b)
            bassRaw[(size_t) pitchClass[(size_t) b]] += frame[(size_t) b];
        float bassPeak = 1e-9f;
        for (auto v : bassRaw) bassPeak = juce::jmax (bassPeak, v);
        int bassPc = 0;
        for (size_t i = 0; i < 12; ++i)
        {
            bassChroma[i] = keep * bassChroma[i] + (1.0f - keep) * (bassRaw[i] / bassPeak);
            if (bassChroma[i] > bassChroma[(size_t) bassPc]) bassPc = (int) i;
        }

        if (fresh) --freshFrames;
        if (strumWindow > 0) --strumWindow;

        float cnorm = 0.0f;
        for (auto v : chroma) cnorm += v * v;
        cnorm = std::sqrt (cnorm) + 1e-9f;

        int best = -1;
        float bestScore = 0.0f, secondScore = 0.0f, currentScore = 0.0f;
        for (int c = 0; c < 24; ++c)
        {
            float dot = 0.0f;
            for (size_t i = 0; i < 12; ++i) dot += chroma[i] * templates[(size_t) c][i];
            const auto score = dot / cnorm + (c % 12 == bassPc ? bassBonus : 0.0f);
            if (score > bestScore) { secondScore = bestScore; bestScore = score; best = c; }
            else if (score > secondScore) secondScore = score;
            if (c == chord) currentScore = score;
        }
        confidence = bestScore;

        // Relative, not absolute: on real guitar (amp, reverb, buzz) the best
        // match typically scores 0.6-0.75, so a fixed bar like 0.7 blocks most
        // changes. A new chord takes over when it beats the current one by a
        // small margin, above a low floor, for some frames in a row:
        //   - right after a strum, when chords really change: 1 frame if the
        //     winner leads the runner-up by clearLead, else 2 (~23 ms apart)
        //   - 16 frames (~370 ms) otherwise: between strums a "change" is
        //     usually flicker (D/Dm, A/Am, F/Dm on a ringing chord)
        const bool better = best != chord && bestScore > minScore && bestScore - currentScore > margin;
        if (better)
        {
            if (best == candidate) ++candidateFrames;
            else { candidate = best; candidateFrames = 1; }

            const bool clear = bestScore - secondScore > clearLead;
            if (candidateFrames >= (strumWindow > 0 ? (clear ? 1 : 2) : 16))
            {
                lastChangeLookback = postStrum ? samplesSinceStrum
                                               : (candidateFrames - 1) * hop + size;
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

    int minPostStrum() const noexcept { return (int) (0.055 * fs); }

    static constexpr float minScore = 0.5f, margin = 0.02f, clearLead = 0.03f;

    // Tuned 2026-12-07 on the realistic test (detuned, inharmonic strings +
    // reverb): with a 5 kHz ceiling an open Em read as E most of the time,
    // because overtones of its three E strings land on G# and B. Up to 1.5 kHz
    // mostly fundamentals and low harmonics count. The bass bonus then keeps a
    // chord's root from losing to a chord built on its loudest other note.
    static constexpr float bassBonus = 0.06f, chromaTopHz = 1500.0f;

    std::unique_ptr<juce::dsp::FFT> fft;
    double fs = 44100.0;
    int order = 13, size = 8192, hop = 2048, binLo = 1, binHi = 1, bassBinLo = 1, bassBinHi = 1;
    std::vector<float> ring, frame, window;
    std::vector<int> pitchClass;
    std::array<std::array<float, 12>, 24> templates {};
    std::array<float, 12> chroma {}, bassChroma {};
    int writePos = 0, sinceHop = 0;
    int chord = -1, candidate = -1, candidateFrames = 0, freshFrames = 0;
    int strumWindow = 0;               // frames left in which a strum-backed change needs only 2 frames
    int samplesSinceStrum = 1 << 30;   // >= size: no recent strum, use the full window
    float confidence = 0.0f;
    int lastChangeLookback = 0;
};
