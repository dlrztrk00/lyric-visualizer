#include "PluginEditor.h"

namespace
{
    constexpr float floorDb   = -60.0f;
    constexpr int   segments  = 24;
    constexpr int   holdFrames = 30;   // peak marker holds ~1 s at 30 Hz

    float toMeter (float gain)
    {
        const auto db = juce::Decibels::gainToDecibels (gain, floorDb);
        return juce::jlimit (0.0f, 1.0f, (db - floorDb) / -floorDb);
    }

    juce::Colour segmentColour (int i, bool lit)
    {
        const auto base = i >= segments - 3 ? juce::Colour (0xffff3355)    // top 3: red
                        : i >= segments - 8 ? juce::Colour (0xffffc23d)    // next 5: amber
                                            : juce::Colour (0xff3de08a);   // rest: green
        return lit ? base : base.withBrightness (0.18f);
    }
}

LyricVisualizerEditor::LyricVisualizerEditor (LyricVisualizerProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    setSize (640, 360);
    startTimerHz (30);
}

LyricVisualizerEditor::~LyricVisualizerEditor()
{
    stopTimer();
}

void LyricVisualizerEditor::timerCallback()
{
    const auto rms  = audioProcessor.getRms();
    const auto peak = audioProcessor.getPeak();

    shownRms = juce::jmax (rms, shownRms * 0.85f);

    if (peak >= heldPeak) { heldPeak = peak; holdTicks = holdFrames; }
    else if (--holdTicks <= 0) heldPeak *= 0.9f;

    repaint();
}

void LyricVisualizerEditor::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.fillAll (juce::Colour (0xff101828));

    const auto mono = juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 18.0f, juce::Font::bold);

    g.setColour (juce::Colours::white.withAlpha (0.9f));
    g.setFont (mono);
    g.drawText ("PLAY >", 24, 20, 200, 24, juce::Justification::left);
    g.drawText ("LYRIC VISUALIZER  M0", bounds.getWidth() - 324, 20, 300, 24, juce::Justification::right);

    // Blocky meter: discrete segments, like an old hi-fi.
    const auto meterArea = juce::Rectangle<int> (40, 150, bounds.getWidth() - 80, 48);
    const auto segW      = meterArea.getWidth() / segments;
    const auto lit       = juce::roundToInt (toMeter (shownRms) * segments);
    const auto peakSeg   = juce::jlimit (0, segments - 1, juce::roundToInt (toMeter (heldPeak) * segments) - 1);

    for (int i = 0; i < segments; ++i)
    {
        const auto seg = juce::Rectangle<int> (meterArea.getX() + i * segW, meterArea.getY(), segW - 4, meterArea.getHeight());
        g.setColour (segmentColour (i, i < lit));
        g.fillRect (seg);
    }

    if (heldPeak > 0.001f)
    {
        g.setColour (juce::Colours::white);
        g.fillRect (meterArea.getX() + peakSeg * segW, meterArea.getY() - 8, segW - 4, 4);
    }

    const auto db = juce::Decibels::gainToDecibels (shownRms, floorDb);
    g.setColour (juce::Colours::white.withAlpha (0.7f));
    g.drawText (db <= floorDb ? juce::String ("-inf dB") : juce::String (db, 1) + " dB",
                meterArea.getX(), meterArea.getBottom() + 16, 200, 24, juce::Justification::left);

    // Scanlines last, over everything: the cheapest version of the 90s TV look.
    g.setColour (juce::Colours::black.withAlpha (0.28f));
    for (int y = 0; y < bounds.getHeight(); y += 4)
        g.fillRect (0, y, bounds.getWidth(), 2);
}
