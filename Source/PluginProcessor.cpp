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
    addParameter (mode = new juce::AudioParameterChoice (
        juce::ParameterID { "mode", 1 }, "Mode", juce::StringArray { "Live", "Playback" }, 0));
    addParameter (style = new juce::AudioParameterChoice (
        juce::ParameterID { "style", 1 }, "Lyrics style", juce::StringArray { "Karaoke", "Particle" }, 0));
}

void LyricVisualizerProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("LyricVisualizer");
    xml.setAttribute ("chordDelay", (double) visualDelayMs->get());
    xml.setAttribute ("mode", mode->getIndex());
    xml.setAttribute ("style", style->getIndex());
    xml.setAttribute ("editorWidth", editorWidth);
    xml.setAttribute ("cleanView", cleanView);
    withLyrics ([&] (const Lyrics& l) { xml.addChildElement (l.toXml().release()); });
    copyXmlToBinary (xml, dest);
}

void LyricVisualizerProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        *visualDelayMs = (float) xml->getDoubleAttribute ("chordDelay", visualDelayMs->get());
        *mode = xml->getIntAttribute ("mode", mode->getIndex());
        *style = xml->getIntAttribute ("style", style->getIndex());
        editorWidth = xml->getIntAttribute ("editorWidth", editorWidth);
        cleanView = xml->getBoolAttribute ("cleanView", cleanView);
        if (auto* l = xml->getChildByName ("Lyrics"))
        {
            withLyrics ([&] (Lyrics& lyr) { lyr.fromXml (*l); });
            lyricsChanged();
        }
    }
}

void LyricVisualizerProcessor::prepareToPlay (double sampleRate, int)
{
    onsets.prepare (sampleRate);
    chords.prepare (sampleRate);
    currentFs = sampleRate;
    lookaheadSamples = (int) (lookaheadSeconds * sampleRate);
    delayLine.setSize (2, lookaheadSamples);
    delayLine.clear();
    delayPos = 0;
    samplesSeen = 0;
    clockOrigin = -1.0e18;
    lastChordNs = 0;
    playbackActive = mode->getIndex() == 1;
    setLatencySamples (playbackActive ? lookaheadSamples : 0);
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

    // This plugin only listens: Live passes audio untouched, Playback only
    // delays it (see below).
    float blockRms = 0.0f, blockPeak = 0.0f;
    for (auto ch = 0; ch < numIn; ++ch)
    {
        blockRms  = juce::jmax (blockRms,  buffer.getRMSLevel  (ch, 0, n));
        blockPeak = juce::jmax (blockPeak, buffer.getMagnitude (ch, 0, n));
    }

    rms.store  (blockRms,  std::memory_order_relaxed);
    peak.store (blockPeak, std::memory_order_relaxed);

    // Live or Playback. Playback reports lookaheadSeconds of latency: Logic
    // then feeds this track that much early (and lines the rest of the project
    // up), so the analysis hears each strum before you do, and this plugin
    // delays its own audio by the same amount. Live adds no delay to what you
    // hear while playing; the picture can only follow the decision.
    const bool playback = mode->getIndex() == 1;
    if (playback != playbackActive)
    {
        playbackActive = playback;
        delayLine.clear();
        setLatencySamples (playback ? lookaheadSamples : 0);
    }

    // When will input sample s be heard? Logic gives this AU no host time (it
    // runs out of process), so keep a steady clock: the latest wall time at
    // which our running sample count was reached. Logic processes in bursts
    // ahead of time; the latest is closest to just-in-time. It decays 1 ms per
    // second so it can follow clock drift, and jumps on a stop/start.
    const auto now = nowNs();
    const double nsPerSample = 1.0e9 / currentFs;
    clockOrigin = juce::jmax ((double) now - (double) samplesSeen * nsPerSample,
                              clockOrigin - 1.0e6 * n / currentFs);
    const double heardOffset = (playback ? lookaheadSamples * nsPerSample : 0.0) + visualDelayMs->get() * 1.0e6;
    const auto heard = [&] (int i)
    {
        return (int64_t) (clockOrigin + (double) (samplesSeen + i) * nsPerSample + heardOffset);
    };
    const auto blockNs = heard (0);

    // Strums and chord changes are placed where they happened (the attack, or
    // the estimated start of a change), not where they were decided. In
    // Playback the lookahead covers the decision time, so the colour lands on
    // the strum; Live, the moment is already past and it shows at once.
    pushEvent ({ blockNs, Event::level, blockRms });

    // Where the song is, stamped like everything else with when it's heard, so
    // lyrics line up with the sound in both modes.
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            Event t { blockNs, Event::transport, 0.0f };
            t.playing = pos->getIsPlaying();
            if (auto sec = pos->getTimeInSeconds()) t.seconds = *sec;
            else if (auto smp = pos->getTimeInSamples()) t.seconds = (double) *smp / currentFs;
            if (auto q = pos->getPpqPosition()) { t.ppq = *q; t.hasPpq = true; }
            if (auto b = pos->getBpm()) t.bpm = *b;
            pushEvent (t);
        }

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
                pushEvent ({ heard (i - (int) (ChordDetector::strumLagSeconds * currentFs)), Event::strum, 1.0f, now, n, playback ? 1 : 0 });
            }
            if (chords.processSample (x * gain))
            {
                // Never place a change before the one decided ahead of it: a
                // change found between strums is back-dated further than one
                // right after a strum, and the screen would show them in the
                // wrong order, leaving the older chord up.
                const auto at = juce::jmax (heard (i - chords.getSamplesSinceAttack()), lastChordNs + 1);
                lastChordNs = at;
                pushEvent ({ at, Event::chord, (float) chords.getChord(), now, n, playback ? 1 : 0 });
            }
        }
        if (found > 0)
            strumCount.fetch_add (found, std::memory_order_relaxed);
        tone.store (onsets.getTone(), std::memory_order_relaxed);
        chord.store (chords.getChord(), std::memory_order_relaxed);
        pushEvent ({ blockNs, Event::tone, onsets.getTone() });
    }
    samplesSeen += n;

    // Playback: the audio leaves lookaheadSeconds late, as reported.
    if (playback)
        for (int i = 0; i < n; ++i)
        {
            for (auto ch = 0; ch < juce::jmin (numIn, 2); ++ch)
            {
                auto* d = delayLine.getWritePointer (ch);
                const auto x = buffer.getSample (ch, i);
                buffer.setSample (ch, i, d[delayPos]);
                d[delayPos] = x;
            }
            delayPos = (delayPos + 1) % lookaheadSamples;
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
