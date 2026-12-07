// Onset detector test.
//
//   onset_test              synthetic strums at known times -> hits, misses, false alarms
//   onset_test file.wav     prints the strum times it finds in a real recording
//
// Exit code 0 = synthetic test passed.

#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/OnsetDetector.h"
#include <cmath>
#include <cstdio>
#include <random>

namespace
{
    constexpr double fs = 44100.0;

    struct Strum { double time; float amp; int chord; };

    const double chords[4][6] = {
        { 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 },   // E
        { 110.0, 164.81, 220.0,  277.18, 329.63, 440.0  },   // A
        { 146.83, 220.0, 293.66, 369.99, 440.0,  587.33 },   // D
        { 98.0,  123.47, 146.83, 196.0,  246.94, 392.0  },   // G
    };

    std::vector<float> renderStrums (const std::vector<Strum>& strums, double seconds)
    {
        std::vector<float> out ((size_t) (seconds * fs), 0.0f);
        std::mt19937 rng (7);
        std::normal_distribution<float> noise (0.0f, 1.0f);

        for (auto& x : out) x = 0.001f * noise (rng);   // -60 dB noise floor

        for (const auto& s : strums)
        {
            const auto start = (size_t) (s.time * fs);
            for (int str = 0; str < 6; ++str)
            {
                // Strings enter one after another over ~15 ms, like a real downstroke.
                const auto offset = start + (size_t) (str * 0.003 * fs);
                const auto f = chords[s.chord][str];
                for (size_t i = 0; offset + i < out.size(); ++i)
                {
                    const auto t = (double) i / fs;
                    const auto env = std::exp (-t / 1.2);
                    if (env < 1e-4) break;
                    // fundamental + two harmonics, so it isn't a pure sine
                    const auto v = std::sin (2 * M_PI * f * t) + 0.5 * std::sin (4 * M_PI * f * t)
                                 + 0.25 * std::sin (6 * M_PI * f * t);
                    out[offset + i] += (float) (s.amp / 6.0 * env * v);
                }
            }
            // pick click: 4 ms of noise
            for (size_t i = 0; i < (size_t) (0.004 * fs) && start + i < out.size(); ++i)
                out[start + i] += s.amp * 0.3f * noise (rng) * (float) (1.0 - i / (0.004 * fs));
        }
        return out;
    }

    std::vector<double> detect (const float* data, size_t n, double sampleRate)
    {
        OnsetDetector d;
        d.prepare (sampleRate);
        std::vector<double> found;
        for (size_t i = 0; i < n; ++i)
            if (d.processSample (data[i]))
                found.push_back ((double) i / sampleRate);
        return found;
    }

    int runSynthetic()
    {
        std::vector<Strum> strums;
        const float amps[] = { 0.15f, 0.3f, 0.6f, 0.9f };
        for (int i = 0; i < 16; ++i)                      // 16 strums, every 0.5 s, varied loudness + chord
            strums.push_back ({ 0.5 + 0.5 * i, amps[i % 4], (i / 4) % 4 });
        // 8.5 s .. 11.5 s: last chord rings out, no new strums (false-alarm check)
        for (int i = 0; i < 4; ++i)                       // soft strums, ~ -30 dB
            strums.push_back ({ 11.5 + 0.6 * i, 0.04f, i });
        for (int i = 0; i < 8; ++i)                       // fast 16ths at 120 bpm (125 ms apart)
            strums.push_back ({ 14.5 + 0.125 * i, 0.5f, 0 });

        const auto audio = renderStrums (strums, 17.0);
        const auto found = detect (audio.data(), audio.size(), fs);

        constexpr double tol = 0.035;   // 35 ms: well under what the eye notices
        int hits = 0;
        double worstLag = 0.0;
        std::vector<bool> used (found.size(), false);

        for (const auto& s : strums)
        {
            bool hit = false;
            for (size_t j = 0; j < found.size(); ++j)
                if (! used[j] && found[j] >= s.time - 0.005 && found[j] <= s.time + tol)
                {
                    used[j] = hit = true;
                    worstLag = std::max (worstLag, found[j] - s.time);
                    break;
                }
            if (hit) ++hits;
            else std::printf ("  MISS  strum at %.3f s (amp %.2f)\n", s.time, s.amp);
        }

        int falseAlarms = 0;
        for (size_t j = 0; j < found.size(); ++j)
            if (! used[j]) { ++falseAlarms; std::printf ("  FALSE onset at %.3f s\n", found[j]); }

        std::printf ("strums %d  hits %d  misses %d  false alarms %d  worst lag %.1f ms\n",
                     (int) strums.size(), hits, (int) strums.size() - hits, falseAlarms, worstLag * 1000.0);

        const bool pass = hits == (int) strums.size() && falseAlarms == 0;
        std::printf (pass ? "PASS\n" : "FAIL\n");
        return pass ? 0 : 1;
    }

    int runFile (const char* path)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (juce::File (path)));
        if (reader == nullptr) { std::printf ("can't read %s\n", path); return 2; }

        juce::AudioBuffer<float> buf ((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read (&buf, 0, (int) reader->lengthInSamples, 0, true, true);

        std::vector<float> mono ((size_t) buf.getNumSamples(), 0.0f);
        for (int ch = 0; ch < buf.getNumChannels(); ++ch)
            for (int i = 0; i < buf.getNumSamples(); ++i)
                mono[(size_t) i] += buf.getSample (ch, i) / (float) buf.getNumChannels();

        const auto found = detect (mono.data(), mono.size(), reader->sampleRate);
        for (auto t : found) std::printf ("%.3f\n", t);
        std::printf ("%d strums in %.1f s\n", (int) found.size(), mono.size() / reader->sampleRate);
        return 0;
    }
}

int main (int argc, char** argv)
{
    return argc > 1 ? runFile (argv[1]) : runSynthetic();
}
