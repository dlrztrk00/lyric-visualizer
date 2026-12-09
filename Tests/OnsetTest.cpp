// Guitar analyser test.
//
//   onset_test              synthetic strums at known times -> hits, misses, false alarms
//                           + timbre: the same chord clean vs distorted -> tone must rise
//                           + chords: ten real voicings, clean and overdriven -> named correctly
//                           + progression C G Am F through reverb and hiss -> every change followed
//                           + each voicing with realistic strings + reverb -> right >= 85% of the time
//   onset_test file.wav     prints the strum times it finds in a real recording
//
// Exit code 0 = synthetic test passed.

#include <juce_audio_formats/juce_audio_formats.h>
#include "../Source/GuitarAnalyser.h"
#include "../Source/ChordDetector.h"
#include "../Source/Lyrics.h"
#include <cmath>
#include <cstdio>
#include <random>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>

namespace
{
    constexpr double fs = 44100.0;

    struct Strum { double time; float amp; int chord; };

    // Guitar voicings, string frequencies low to high. The first four feed the strum test.
    struct Voicing { const char* name; int expected; std::vector<double> strings; };
    const std::vector<Voicing> chords = {
        { "E",  4,      { 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 } },   // 022100
        { "A",  9,      { 110.0, 164.81, 220.0, 277.18, 329.63 } },            // x02220
        { "D",  2,      { 146.83, 220.0, 293.66, 369.99 } },                   // xx0232
        { "G",  7,      { 98.0, 123.47, 146.83, 196.0, 246.94, 392.0 } },      // 320003
        { "Am", 12 + 9, { 110.0, 164.81, 220.0, 261.63, 329.63 } },            // x02210
        { "Em", 12 + 4, { 82.41, 123.47, 164.81, 196.0, 246.94, 329.63 } },    // 022000
        { "Dm", 12 + 2, { 146.83, 220.0, 293.66, 349.23 } },                   // xx0231
        { "C",  0,      { 130.81, 164.81, 196.0, 261.63, 329.63 } },           // x32010
        { "F",  5,      { 87.31, 130.81, 174.61, 220.0, 261.63, 349.23 } },    // 133211 barre
        { "Bm", 12 + 11,{ 123.47, 185.0, 246.94, 293.66, 369.99 } },           // x24432 barre
    };

    // Realism for the chord tests: real strings are slightly out of tune and
    // inharmonic (overtones run sharp), and a real chord rings over a body and
    // room that the templates know nothing about. Off for the strum/timbre tests.
    bool realistic = false;
    unsigned tuneSeed = 3;   // which random detuning the realistic strings get

    std::vector<float> renderStrums (const std::vector<Strum>& strums, double seconds)
    {
        std::mt19937 tuneRng (tuneSeed);
        std::uniform_real_distribution<double> cents (-12.0, 12.0);
        std::vector<float> out ((size_t) (seconds * fs), 0.0f);
        std::mt19937 rng (7);
        std::normal_distribution<float> noise (0.0f, 1.0f);

        for (auto& x : out) x = 0.001f * noise (rng);   // -60 dB noise floor

        for (const auto& s : strums)
        {
            const auto start = (size_t) (s.time * fs);
            const auto& strings = chords[(size_t) s.chord].strings;
            for (size_t str = 0; str < strings.size(); ++str)
            {
                // Strings enter one after another over ~15 ms, like a real downstroke.
                const auto offset = start + (size_t) ((double) str * 0.003 * fs);
                const auto f = strings[str] * (realistic ? std::pow (2.0, cents (tuneRng) / 1200.0) : 1.0);
                const auto B = realistic ? 0.0004 : 0.0;   // inharmonicity
                for (size_t i = 0; offset + i < out.size(); ++i)
                {
                    const auto t = (double) i / fs;
                    const auto env = std::exp (-t / 1.2);
                    if (env < 1e-4) break;
                    // 12 harmonics falling off as 1/n^1.3, roughly a plucked steel string;
                    // upper harmonics die faster, as on a real guitar
                    double v = 0.0;
                    for (int h = 1; h <= 12; ++h)
                        v += std::sin (2 * M_PI * f * h * std::sqrt (1.0 + B * h * h) * t) * std::pow (h, -1.3) * std::exp (-t * 0.4 * h)
                           * (realistic ? 0.5 + 0.5 * std::sin (h * 1.7 + (double) str) : 1.0);   // pickup/body comb: uneven harmonics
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

    int runChords()
    {
        int correct = 0, correctDriven = 0;
        std::printf ("chords   ");
        for (size_t c = 0; c < chords.size(); ++c)
        {
            // two strums of the chord, 1 s apart, then read what the detector settled on
            const auto clean = renderStrums ({ { 0.0, 0.5f, (int) c }, { 1.0, 0.4f, (int) c } }, 2.0);
            auto driven = clean;
            float peak = 1e-9f;
            for (auto x : clean) peak = std::max (peak, std::abs (x));
            for (auto& x : driven) x = 0.5f * std::tanh (10.0f * x / peak);

            const auto settle = [] (const std::vector<float>& a)
            {
                ChordDetector d;
                d.prepare (fs);
                for (auto x : a) d.processSample (x);
                return d.getChord();
            };
            const auto got = settle (clean), gotDriven = settle (driven);
            correct += got == chords[c].expected;
            correctDriven += gotDriven == chords[c].expected;
            std::printf ("%s:%s/%s  ", chords[c].name, ChordDetector::chordName (got).toRawUTF8(),
                         ChordDetector::chordName (gotDriven).toRawUTF8());
        }
        std::printf ("\n         clean %d/%d, overdriven %d/%d\n", correct, (int) chords.size(), correctDriven, (int) chords.size());
        const bool pass = correct == (int) chords.size() && correctDriven >= (int) chords.size() - 2;
        std::printf (pass ? "chords PASS\n" : "chords FAIL\n");
        return pass ? 0 : 1;
    }

    // Cheap room reverb: four feedback combs + an allpass (Schroeder).
    std::vector<float> addReverb (const std::vector<float>& in, float wet)
    {
        std::vector<float> out (in.size(), 0.0f);
        const int combs[] = { 1557, 1617, 1491, 1422 };
        for (int d : combs)
        {
            std::vector<float> buf ((size_t) d, 0.0f);
            size_t k = 0;
            for (size_t i = 0; i < in.size(); ++i)
            {
                const auto y = buf[k];
                buf[k] = in[i] + y * 0.84f;
                k = (k + 1) % buf.size();
                out[i] += y * 0.25f;
            }
        }
        std::vector<float> ap (556, 0.0f);
        size_t k = 0;
        for (auto& x : out)
        {
            const auto b = ap[k];
            const auto y = -x + b;
            ap[k] = x + b * 0.5f;
            k = (k + 1) % ap.size();
            x = y;
        }
        for (size_t i = 0; i < in.size(); ++i) out[i] = in[i] * (1.0f - wet) + out[i] * wet;
        return out;
    }

    // A progression strummed every 0.5 s, 2 s per chord, through reverb and noise:
    // the detector has to follow every change. Index into `chords`.
    // Lyrics: editing keeps times, lookup picks the right line, state round-trips.
    int runLyrics()
    {
        bool ok = true;
        const auto check = [&] (bool c, const char* what) { if (! c) { std::printf ("  lyrics FAIL: %s\n", what); ok = false; } };

        Lyrics l;
        l.setText ("first\n\n  second  \nthird");
        check (l.lines.size() == 3 && l.lines[1].text == "second", "blank rows dropped, lines trimmed");
        l.lines[0].sec = 1.0; l.lines[1].sec = 5.0; l.lines[2].sec = 9.0;
        l.lines[1].ppq = 8.0;

        check (l.lineAt (0.5, 0.0, false) == -1, "nothing before the first line");
        check (l.lineAt (1.0, 0.0, false) == 0, "a line starts exactly on its time");
        check (l.lineAt (6.0, 0.0, false) == 1, "seconds lookup");
        check (l.lineAt (20.0, 0.0, false) == 2, "last line holds");
        check (l.lineAt (4.0, 8.5, true) == 1, "ppq wins when both have it (tempo changed)");

        l.setText ("intro\nfirst\nsecond\nthird");   // a line inserted on top
        check (l.lines[0].sec < 0 && l.lines[1].sec == 1.0 && l.lines[2].sec == 5.0 && l.lines[3].sec == 9.0, "insert keeps times by text");
        l.setText ("intro\nfirst\nsecnd\nthird");    // a typo
        check (l.lines[2].sec < 0 && l.lines[3].sec == 9.0, "edited line untimed, others kept");

        Lyrics back;
        back.fromXml (*l.toXml());
        check (back.lines.size() == 4 && back.lines[3].sec == 9.0 && back.lines[1].text == "first", "saves and loads");

        Lyrics tr;
        tr.setText (juce::String (juce::CharPointer_UTF8 ("\xc4\x9f\xc3\xbc\xc5\x9f \xc3\xa7\xc4\xb1\xc4\x9f\xc4\xb1r")));
        Lyrics trBack; trBack.fromXml (*tr.toXml());
        check (trBack.lines[0].text == tr.lines[0].text, "Turkish letters survive saving");

        std::printf (ok ? "lyrics PASS\n" : "lyrics FAIL\n");
        return ok ? 0 : 1;
    }

    int runProgression()
    {
        const int prog[] = { 7, 3, 4, 8, 7, 3, 4, 8 };   // C G Am F, twice
        std::vector<Strum> strums;
        for (int c = 0; c < 8; ++c)
            for (int k = 0; k < 4; ++k)
                strums.push_back ({ 0.2 + 2.0 * c + 0.5 * k, k == 0 ? 0.5f : 0.3f, prog[c] });
        realistic = true;
        auto audio = addReverb (renderStrums (strums, 16.5), 0.45f);
        realistic = false;

        std::mt19937 rng (11);
        std::normal_distribution<float> noise (0.0f, 0.01f);   // -40 dB hiss
        for (auto& x : audio) x += noise (rng);

        ChordDetector d;
        d.prepare (fs);
        GuitarAnalyser strumsSeen;   // wired exactly as in the plugin
        strumsSeen.prepare (fs);
        int right = 0, total = 0, reported = 0, stamps = 0;
        double stampErrSum = 0.0, stampErrMax = 0.0;
        std::vector<float> conf;
        double worstLatency = 0.0;
        std::vector<double> firstRight (8, -1.0);
        for (size_t i = 0; i < audio.size(); ++i)
        {
            if (strumsSeen.processSample (audio[i]) && std::getenv ("NO_STRUMS") == nullptr) d.notifyStrum();
            const bool changed = d.processSample (audio[i]);
            if (changed) ++reported;
            const auto t = (double) i / fs;
            const auto seg = juce::jlimit (0, 7, (int) ((t - 0.2) / 2.0));
            const auto expected = chords[(size_t) prog[seg]].expected;
            // Playback mode places a change at t - lookback: how close to the real change?
            if (changed && d.getChord() == expected)
            {
                const auto signedErr = t - d.getSamplesSinceAttack() / fs - (0.2 + 2.0 * seg); const auto err = std::abs (signedErr); if (std::getenv ("STAMPS")) std::printf ("  stamp %+.0f ms\n", signedErr * 1000.0);
                if (err < 0.9) { stampErrSum += err; stampErrMax = std::max (stampErrMax, err); ++stamps; }
            }
            if (d.getChord() == expected && firstRight[(size_t) seg] < 0 && t >= 0.2 + 2.0 * seg)
                firstRight[(size_t) seg] = t - (0.2 + 2.0 * seg);
            // score the time after the first 0.4 s of each chord
            if (i % 512 == 0 && t > 0.2 + 2.0 * seg + 0.4) { ++total; right += d.getChord() == expected; }
            if (i % 2048 == 0 && d.getConfidence() > 0.0f) conf.push_back (d.getConfidence());
        }
        bool allFound = true;
        double sumLatency = 0.0;
        for (auto f : firstRight) { allFound &= f >= 0; worstLatency = std::max (worstLatency, f); sumLatency += std::max (f, 0.0); }
        const auto pct = 100 * right / juce::jmax (1, total);
        if (std::getenv ("LATENCIES") != nullptr)
            for (int c = 0; c < 8; ++c)
                std::printf ("  change %d -> %s: %.0f ms\n", c, chords[(size_t) prog[c]].name, firstRight[(size_t) c] * 1000.0);
        std::sort (conf.begin(), conf.end());
        std::printf ("progression confidence p50 %.2f (real guitar measured ~0.67)\n", conf[conf.size() / 2]);
        std::printf ("progression (C G Am F x2, reverb + hiss): %d%% of the time right, every change found: %s, average change %.0f ms, slowest %.0f ms, wrong flashes %d\n",
                     pct, allFound ? "yes" : "NO", sumLatency / 8.0 * 1000.0, worstLatency * 1000.0, juce::jmax (0, reported - 8));
        std::printf ("progression placed on the change (Playback mode): average off %.0f ms, worst %.0f ms\n",
                     stampErrSum / juce::jmax (1, stamps) * 1000.0, stampErrMax * 1000.0);
        const bool pass = allFound && pct >= 90 && worstLatency < 0.6;
        std::printf (pass ? "progression PASS\n" : "progression FAIL\n");
        return pass ? 0 : 1;
    }

    // Each voicing, realistic strings through reverb, 6 detunings: how much of
    // the time is the right chord on screen, and what is shown when it's wrong.
    int runChordsRealistic()
    {
        int worstPct = 100;
        std::printf ("chords, realistic strings + reverb (time right, wrong readings):\n");
        for (size_t c = 0; c < chords.size(); ++c)
        {
            int right = 0, total = 0;
            std::map<std::string, int> wrong;
            for (unsigned seed = 1; seed <= 6; ++seed)
            {
                tuneSeed = seed; realistic = true;
                auto audio = addReverb (renderStrums ({ { 0.1, 0.5f, (int) c }, { 0.6, 0.35f, (int) c },
                                                        { 1.1, 0.45f, (int) c }, { 1.6, 0.35f, (int) c } }, 2.2), 0.4f);
                realistic = false; tuneSeed = 3;
                ChordDetector d; d.prepare (fs);
                GuitarAnalyser a; a.prepare (fs);
                for (size_t i = 0; i < audio.size(); ++i)
                {
                    if (a.processSample (audio[i]) && std::getenv ("NO_STRUMS") == nullptr) d.notifyStrum();
                    d.processSample (audio[i]);
                    if (i % 512 == 0 && (double) i / fs > 0.45)
                    {
                        ++total;
                        if (d.getChord() == chords[c].expected) ++right;
                        else ++wrong[ChordDetector::chordName (d.getChord()).toStdString()];
                    }
                }
            }
            const auto pct = 100 * right / juce::jmax (1, total);
            worstPct = std::min (worstPct, pct);
            std::printf ("  %-3s %3d%%  ", chords[c].name, pct);
            for (const auto& [name, n] : wrong) std::printf ("%s:%d%% ", name.c_str(), 100 * n / total);
            std::printf ("\n");
        }
        const bool pass = worstPct >= 85;
        std::printf (pass ? "realistic chords PASS (every voicing right >= 85%% of the time)\n"
                          : "realistic chords FAIL (worst voicing %d%%, need 85%%)\n", worstPct);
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

        // CHORDS=1: the chord timeline, one line per change.
        if (std::getenv ("CHORDS") != nullptr)
        {
            ChordDetector cd;
            cd.prepare (reader->sampleRate);
            std::vector<float> conf;
            for (size_t i = 0; i < mono.size(); ++i)
            {
                if (cd.processSample (mono[i]))
                    std::printf ("  %7.2f s  %s\n", (double) i / reader->sampleRate, ChordDetector::chordName (cd.getChord()).toRawUTF8());
                if (i % 2048 == 0 && cd.getConfidence() > 0.0f) conf.push_back (cd.getConfidence());
            }
            std::sort (conf.begin(), conf.end());
            if (! conf.empty())
                std::printf ("confidence: p10 %.2f  p50 %.2f  p90 %.2f  (frames above 0.7: %d%%)\n",
                             conf[conf.size() / 10], conf[conf.size() / 2], conf[conf.size() * 9 / 10],
                             (int) (100 * std::count_if (conf.begin(), conf.end(), [] (float c) { return c > 0.7f; }) / (long) conf.size()));
        }
        return 0;
    }
}

int main (int argc, char** argv)
{
    if (argc > 1) return runFile (argv[1]);
    const auto strums = runSynthetic();
    const auto timbre = runTimbre();
    const auto chordsOk = runChords();
    const auto lyricsResult = runLyrics();
    const auto progression = runProgression();
    const auto realisticChords = runChordsRealistic();
    return strums | timbre | chordsOk | progression | realisticChords | lyricsResult;
}
