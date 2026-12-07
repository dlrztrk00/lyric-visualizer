#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>

// Listens to the guitar, one FFT frame every hop, and extracts:
//   - strums: spectral flux on log-compressed magnitudes, adaptive threshold,
//     peak picking
//   - timbre: spectral centroid (brightness) and the share of energy above 1.5 kHz
//     ("grit"). Distortion raises both, grit most: clipping throws energy into
//     upper harmonics that a clean guitar barely has.
//
// A strum is a burst of new energy across many frequencies at once. Spectral flux
// sums how much each frequency bin *grew* since the previous frame (only increases
// count), so a sustained, ringing chord scores low and a fresh attack scores high.
//
// Feed it one mono sample at a time from the audio thread. Allocates only in
// prepare(); processSample() is real-time safe.
class GuitarAnalyser
{
public:
    static constexpr int fftOrder = 10;
    static constexpr int fftSize  = 1 << fftOrder;   // 1024: ~23 ms at 44.1 kHz
    static constexpr int hopSize  = 256;             // a new frame every ~5.8 ms
    static constexpr int numBins  = fftSize / 2 + 1;

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        ring.assign (fftSize, 0.0f);
        frame.assign (2 * fftSize, 0.0f);
        prevMag.assign (numBins, 0.0f);
        window.resize (fftSize);
        juce::dsp::WindowingFunction<float>::fillWindowingTables (window.data(), fftSize,
            juce::dsp::WindowingFunction<float>::hann, false);
        refractoryHops = juce::jmax (1, (int) std::round (0.08 * fs / hopSize));   // 80 ms
        reset();
    }

    void reset()
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        std::fill (prevMag.begin(), prevMag.end(), 0.0f);
        history.fill (0.0f);
        writePos = 0; sinceHop = 0; histPos = 0;
        f1 = f2 = 0.0f; hopsSinceOnset = 1 << 20;
    }

    // Returns true on the hop where a strum is detected (about one hop late,
    // because peak picking needs to see the flux start falling).
    bool processSample (float x) noexcept
    {
        if (ring.empty()) return false;   // not prepared yet
        ring[(size_t) writePos] = x;
        writePos = (writePos + 1) % fftSize;

        if (++sinceHop < hopSize)
            return false;
        sinceHop = 0;
        return analyseFrame();
    }

    float getLastFlux() const noexcept { return f1; }

    // Timbre of the latest frame that had signal (held through silence).
    float getCentroidHz() const noexcept { return centroidHz; }
    float getHighRatio() const noexcept  { return highRatio; }

    // 0 = dark / clean, 1 = bright / distorted. Half brightness, half grit, each
    // on a log scale. Ranges calibrated 2026-12-07 on Logic's guitar samples,
    // clean and through tanh overdrive (see Tests/OnsetTest.cpp).
    float getTone() const noexcept
    {
        const auto bright = juce::jlimit (0.0f, 1.0f, (std::log2 (juce::jmax (centroidHz, 1.0f)) - std::log2 (minCentroid))
                                                     / (std::log2 (maxCentroid) - std::log2 (minCentroid)));
        const auto grit   = juce::jlimit (0.0f, 1.0f, (std::log10 (juce::jmax (highRatio, 1e-6f)) - std::log10 (minHigh))
                                                     / (std::log10 (maxHigh) - std::log10 (minHigh)));
        return 0.5f * bright + 0.5f * grit;
    }

    static constexpr float minCentroid = 250.0f, maxCentroid = 2500.0f;
    static constexpr float minHigh = 0.002f, maxHigh = 0.3f;

private:
    bool analyseFrame() noexcept
    {
        // Oldest sample first, windowed.
        double energy = 0.0;
        for (int i = 0; i < fftSize; ++i)
        {
            const auto s = ring[(size_t) ((writePos + i) % fftSize)];
            energy += (double) s * s;
            frame[(size_t) i] = s * window[(size_t) i];
        }
        std::fill (frame.begin() + fftSize, frame.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (frame.data(), true);

        // Timbre, from the raw magnitudes, up to ~8 kHz (above that a guitar is
        // mostly noise floor). Skipped in silence so the last value holds.
        const auto rms = std::sqrt (energy / fftSize);
        if (rms >= 0.0018)
        {
            const auto binHz  = (float) (fs / fftSize);
            const auto topBin = juce::jmin (numBins - 1, (int) (8000.0f / binHz));
            const auto hfBin  = (int) (1500.0f / binHz);
            double sumMag = 0.0, sumFMag = 0.0, sumPow = 0.0, highPow = 0.0;
            for (int b = 1; b <= topBin; ++b)
            {
                const double m = frame[(size_t) b];
                sumMag  += m;
                sumFMag += m * b * binHz;
                sumPow  += m * m;
                if (b >= hfBin) highPow += m * m;
            }
            centroidHz = (float) (sumFMag / juce::jmax (sumMag, 1e-12));
            highRatio  = (float) (highPow / juce::jmax (sumPow, 1e-12));
        }

        float flux = 0.0f;
        for (int b = 1; b < numBins; ++b)
        {
            const auto mag = std::log1p (100.0f * frame[(size_t) b]);   // log compression
            const auto diff = mag - prevMag[(size_t) b];
            if (diff > 0.0f) flux += diff;
            prevMag[(size_t) b] = mag;
        }
        flux /= (float) numBins;

        // Below ~-55 dBFS there is nothing worth calling a strum: just noise.
        if (rms < 0.0018) flux = 0.0f;

        // Adaptive threshold from recent history, so loud and quiet passages
        // both work without a sensitivity knob.
        float mean = 0.0f;
        for (auto h : history) mean += h;
        mean /= (float) history.size();
        const auto threshold = 1.6f * mean + 0.04f;

        // Peak picking: the previous frame was a local maximum above threshold.
        const bool isPeak = f1 > threshold && f1 > f2 && f1 >= flux;
        const bool ready  = hopsSinceOnset >= refractoryHops;

        history[(size_t) histPos] = flux;
        histPos = (histPos + 1) % (int) history.size();
        f2 = f1; f1 = flux;
        ++hopsSinceOnset;

        if (isPeak && ready)
        {
            hopsSinceOnset = 0;
            return true;
        }
        return false;
    }

    juce::dsp::FFT fft { fftOrder };
    double fs = 44100.0;
    std::vector<float> ring, frame, window, prevMag;
    std::array<float, 24> history {};   // ~140 ms of flux
    int writePos = 0, sinceHop = 0, histPos = 0;
    int refractoryHops = 14, hopsSinceOnset = 1 << 20;
    float f1 = 0.0f, f2 = 0.0f;
    float centroidHz = 0.0f, highRatio = 0.0f;
};
