#include "PluginProcessor.h"
#include "PluginEditor.h"

LyricVisualizerProcessor::LyricVisualizerProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    addParameter (chordDelayMs = new juce::AudioParameterFloat (
        juce::ParameterID { "chordDelay", 1 }, "Chord delay",
        juce::NormalisableRange<float> (0.0f, 200.0f, 1.0f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));
}

void LyricVisualizerProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("LyricVisualizer");
    xml.setAttribute ("chordDelay", (double) chordDelayMs->get());
    copyXmlToBinary (xml, dest);
}

void LyricVisualizerProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        *chordDelayMs = (float) xml->getDoubleAttribute ("chordDelay", chordDelayMs->get());
}

void LyricVisualizerProcessor::prepareToPlay (double sampleRate, int)
{
    onsets.prepare (sampleRate);
    chords.prepare (sampleRate);
    currentFs = sampleRate;
    pendingChord = -1; pendingLeft = 0;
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

    // Strum detection runs on a mono mix of the input.
    if (numIn > 0)
    {
        const auto gain = 1.0f / (float) numIn;
        uint32_t found = 0;
        const auto delaySamples = (int) (chordDelayMs->get() * 0.001 * currentFs);
        int shown = chord.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i)
        {
            float x = 0.0f;
            for (auto ch = 0; ch < numIn; ++ch)
                x += buffer.getSample (ch, i);
            if (onsets.processSample (x * gain))
            {
                ++found;
                chords.notifyStrum();
            }
            chords.processSample (x * gain);

            // Show a new chord only after the delay.
            const auto c = chords.getChord();
            if (c != pendingChord) { pendingChord = c; pendingLeft = delaySamples; }
            if (pendingLeft > 0) --pendingLeft;
            if (pendingLeft == 0) shown = pendingChord;
        }
        if (found > 0)
            strumCount.fetch_add (found, std::memory_order_relaxed);
        tone.store (onsets.getTone(), std::memory_order_relaxed);
        chord.store (shown, std::memory_order_relaxed);
    }
}

juce::AudioProcessorEditor* LyricVisualizerProcessor::createEditor()
{
    return new LyricVisualizerEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LyricVisualizerProcessor();
}
