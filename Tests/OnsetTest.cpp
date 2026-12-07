// Guitar analyser test.
//
//   onset_test              synthetic strums at known times -> hits, misses, false alarms
//                           + timbre: the same chord clean vs distorted -> tone must rise
//   onset_test file.wav     prints the strum times it finds in a real recording
//
// Exit code 0 = synthetic test passed.

#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/GuitarAnalyser.h"
#include <cmath>
#include <cstdio>
#include <random>
#include <algorithm>
#include <cstdlib>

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
                    // 12 harmonics falling off as 1/n^1.3, roughly a plucked steel string;
                    // upper harmonics die faster, as on a real guitar
                    double v = 0.0;
                    for (int h = 1; h <= 12; ++h)
                        v += std::sin (2 * M_PI * f * h * t) * std::pow (h, -1.3) * std::exp (-t * 0.4 * h);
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
        GuitarAnalyser d;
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

    struct Timbre { float tone, centroid, high; };

    Timbre measureTimbre (const std::vector<float>& audio)
    {
        GuitarAnalyser d;
        d.prepare (fs);
        double tone = 0, cen = 0, flat = 0; int n = 0;
        for (size_t i = 0; i < audio.size(); ++i)
        {
            d.processSample (audio[i]);
            // sample once per hop, skipping the first 0.1 s (attack)
            if (i > (size_t) (0.1 * fs) && i % GuitarAnalyser::hopSize == 0)
            {
                tone += d.getTone(); cen += d.getCentroidHz(); flat += d.getHighRatio(); ++n;
            }
        }
        return { (float) (tone / n), (float) (cen / n), (float) (flat / n) };
    }

    int runTimbre()
    {
        // One E chord ringing for 1.5 s, at a realistic DI level.
        const auto clean = renderStrums ({ { 0.0, 0.5f, 0 } }, 1.5);

        auto dist = clean;                                  // overdrive: same tanh as DRIVE=30 in file mode
        float peak = 1e-9f;
        for (auto x : clean) peak = std::max (peak, std::abs (x));
        for (auto& x : dist) x = 0.5f * std::tanh (30.0f * x / peak);

        auto dark = clean;                                  // neck pickup / tone knob down: one-pole low-pass
        float z = 0.0f;
        for (auto& x : dark) { z += 0.08f * (x - z); x = z; }

        const auto c = measureTimbre (clean), d = measureTimbre (dist), k = measureTimbre (dark);
        std::printf ("timbre   dark:  tone %.2f  centroid %5.0f Hz  high %.4f\n", k.tone, k.centroid, k.high);
        std::printf ("         clean: tone %.2f  centroid %5.0f Hz  high %.4f\n", c.tone, c.centroid, c.high);
        std::printf ("         dist:  tone %.2f  centroid %5.0f Hz  high %.4f\n", d.tone, d.centroid, d.high);

        const bool pass = k.tone < c.tone && d.tone > c.tone + 0.2f;
        std::printf (pass ? "timbre PASS (dark < clean, distorted clearly above)\n" : "timbre FAIL\n");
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

        // DRIVE=n runs the take through tanh overdrive first (for calibration).
        if (const char* drive = std::getenv ("DRIVE"))
        {
            const auto g = (float) std::atof (drive);
            float peak = 1e-9f;
            for (auto x : mono) peak = std::max (peak, std::abs (x));
            for (auto& x : mono) x = 0.5f * std::tanh (g * x / peak);
        }

        const auto found = detect (mono.data(), mono.size(), reader->sampleRate);
        if (std::getenv ("ONSET_TIMES") != nullptr)
            for (auto t : found) std::printf ("%.3f\n", t);
        std::printf ("%d strums in %.1f s\n", (int) found.size(), mono.size() / reader->sampleRate);

        // Timbre: median over frames with signal, so silences and attacks don't skew it.
        GuitarAnalyser d;
        d.prepare (reader->sampleRate);
        std::vector<float> cen, flat, tone;
        double e = 0; size_t k = 0;
        for (size_t i = 0; i < mono.size(); ++i)
        {
            d.processSample (mono[i]);
            e += (double) mono[i] * mono[i];
            if (++k == GuitarAnalyser::hopSize)
            {
                if (std::sqrt (e / k) > 0.003) { cen.push_back (d.getCentroidHz()); flat.push_back (d.getHighRatio()); tone.push_back (d.getTone()); }
                e = 0; k = 0;
            }
        }
        const auto median = [] (std::vector<float> v) { if (v.empty()) return 0.0f; std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end()); return v[v.size() / 2]; };
        std::printf ("timbre: tone %.2f  centroid %5.0f Hz  high %.4f\n", median (tone), median (cen), median (flat));
        return 0;
    }
}

int main (int argc, char** argv)
{
    if (argc > 1) return runFile (argv[1]);
    const auto strums = runSynthetic();
    const auto timbre = runTimbre();
    return strums | timbre;
}
