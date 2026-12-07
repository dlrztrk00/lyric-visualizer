#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <time.h>

LyricVisualizerProcessor::LyricVisualizerProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    addParameter (visualDelayMs = new juce::AudioParameterFloat (
        juce::ParameterID { "chordDelay", 1 }, "Visual delay",
        juce::NormalisableRange<float> (0.0f, 500.0f, 1.0f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));
}

void LyricVisualizerProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("LyricVisualizer");
    xml.setAttribute ("chordDelay", (double) visualDelayMs->get());
    copyXmlToBinary (xml, dest);
}

void LyricVisualizerProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        *visualDelayMs = (float) xml->getDoubleAttribute ("chordDelay", visualDelayMs->get());
}

void LyricVisualizerProcessor::prepareToPlay (double sampleRate, int)
{
    onsets.prepare (sampleRate);
    chords.prepare (sampleRate);
    currentFs = sampleRate;
    chord.store (-1);
    rms.store (0.0f);
    peak.store (0.0f);
}

bool LyricVisualizerProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // A guitar track is usually mono, a bus stereo: accept both, in == out.
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return out == layouts.getMainInputChannelSet();
}

void LyricVisualizerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numIn  = getTotalNumInputChannels();
    const auto numOut = getTotalNumOutputChannels();
    const auto n      = buffer.getNumSamples();

    for (auto ch = numIn; ch < numOut; ++ch)
        buffer.clear (ch, 0, n);

    // Audio is left untouched: this plugin only listens.
    float blockRms = 0.0f, blockPeak = 0.0f;
    for (auto ch = 0; ch < numIn; ++ch)
    {
        blockRms  = juce::jmax (blockRms,  buffer.getRMSLevel  (ch, 0, n));
        blockPeak = juce::jmax (blockPeak, buffer.getMagnitude (ch, 0, n));
    }

    rms.store  (blockRms,  std::memory_order_relaxed);
    peak.store (blockPeak, std::memory_order_relaxed);

    // When this block will be heard. Without a usable host time (Standalone,
    // some VST3 hosts, a clock that isn't mach time), assume now.
    const auto now = nowNs();
    int64_t blockNs = now;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto host = pos->getHostTimeNs())
                if (std::abs ((int64_t) *host - now) < 2'000'000'000)
                    blockNs = (int64_t) *host;
    blockNs += (int64_t) (visualDelayMs->get() * 1.0e6f);
    // Strums and chord changes are placed on the attack that caused them, not
    // on the sample where they were decided: during playback Logic has
    // processed far enough ahead that the decision is ready before the attack
    // is heard. Live, there's no lookahead: they show as soon as decided.
    const auto at = [&] (int i) { return blockNs + (int64_t) (i * 1.0e9 / currentFs); };

    pushEvent ({ blockNs, Event::level, blockRms });

    // Analysis runs on a mono mix of the input.
    if (numIn > 0)
    {
        const auto gain = 1.0f / (float) numIn;
        uint32_t found = 0;
        for (int i = 0; i < n; ++i)
        {
            float x = 0.0f;
            for (auto ch = 0; ch < numIn; ++ch)
                x += buffer.getSample (ch, i);
            if (onsets.processSample (x * gain))
            {
                ++found;
                chords.notifyStrum();
                pushEvent ({ at (i - (int) (ChordDetector::strumLagSeconds * currentFs)), Event::strum, 1.0f });
            }
            if (chords.processSample (x * gain))
                pushEvent ({ at (i - chords.getSamplesSinceAttack()), Event::chord, (float) chords.getChord() });
        }
        if (found > 0)
            strumCount.fetch_add (found, std::memory_order_relaxed);
        tone.store (onsets.getTone(), std::memory_order_relaxed);
        chord.store (chords.getChord(), std::memory_order_relaxed);
        pushEvent ({ blockNs, Event::tone, onsets.getTone() });
    }
}

int64_t LyricVisualizerProcessor::nowNs() noexcept
{
    return (int64_t) clock_gettime_nsec_np (CLOCK_UPTIME_RAW);   // mach_absolute_time in ns
}

void LyricVisualizerProcessor::pushEvent (const Event& e) noexcept
{
    const auto scope = fifo.write (1);
    if (scope.blockSize1 > 0) events[(size_t) scope.startIndex1] = e;   // full (editor closed): drop
}

bool LyricVisualizerProcessor::popEvent (Event& e) noexcept
{
    const auto scope = fifo.read (1);
    if (scope.blockSize1 == 0) return false;
    e = events[(size_t) scope.startIndex1];
    return true;
}

juce::AudioProcessorEditor* LyricVisualizerProcessor::createEditor()
{
    return new LyricVisualizerEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LyricVisualizerProcessor();
}
