#include "PluginEditor.h"

namespace
{
    constexpr float floorDb = -60.0f;

    float toMeter (float gain)
    {
        const auto db = juce::Decibels::gainToDecibels (gain, floorDb);
        return juce::jlimit (0.0f, 1.0f, (db - floorDb) / -floorDb);
    }

    const juce::Colour outline  { 0xff141414 };
    const juce::Colour shell    { 0xff9a9a9a };
    const juce::Colour label    { 0xffffffff };
    const juce::Colour legs     { 0xff2e2e2e };
    const juce::Colour pupil    { 0xff3dc8e0 };   // becomes the chord colour in M3

    const juce::Colour sky[] = { juce::Colour (0xff0c1222), juce::Colour (0xff101a30),
                                 juce::Colour (0xff15213c), juce::Colour (0xff1b2948) };
    const juce::Colour ground     { 0xff1d3b2a };
    const juce::Colour groundLine { 0xff2c5a3f };
}

LyricVisualizerEditor::LyricVisualizerEditor (LyricVisualizerProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    lastStrums = audioProcessor.getStrumCount();
    setSize (sceneW * scale, sceneH * scale);
    startTimerHz (60);
}

LyricVisualizerEditor::~LyricVisualizerEditor()
{
    stopTimer();
}

void LyricVisualizerEditor::timerCallback()
{
    time += 1.0 / 60.0;

    // Loudness: rise instantly, fall smoothly.
    level = juce::jmax (toMeter (audioProcessor.getRms()), level * 0.92f);

    // Strums: any number may have arrived since the last frame.
    const auto strums = audioProcessor.getStrumCount();
    if (strums != lastStrums)
    {
        strumsSeen += strums - lastStrums;
        lastStrums  = strums;
        impulse     = 1.0f;
    }
    impulse *= 0.82f;

    reelAngle += 0.04f + level * 0.45f;   // reels: slow when soft, fast when loud
    scroll    += 0.15f + level * 0.6f;

    drawScene();
    repaint();
}

void LyricVisualizerEditor::drawScene()
{
    juce::Graphics g (scene);
    const auto px = [&g] (int x, int y, int w, int h, juce::Colour c)
    {
        g.setColour (c);
        g.fillRect (x, y, w, h);
    };

    // Sky in four flat bands, then stars that twinkle.
    for (int i = 0; i < 4; ++i)
        px (0, i * 18, sceneW, 18, sky[i]);

    const auto tick = (int) (time * 2.0);
    for (int i = 0; i < 18; ++i)
        if ((i + tick) % 5 != 0)
            px ((i * 41) % sceneW, (i * 17) % 50, 1, 1, juce::Colours::white);

    // Ground with dashes that scroll.
    constexpr int groundY = 72;
    px (0, groundY, sceneW, sceneH - groundY, ground);
    for (int x = -((int) scroll % 8); x < sceneW; x += 8)
        px (x, groundY, 4, 1, groundLine);

    // The cassette. Restrained motion: 1 px bounce, 1 px squash at the very top of a strum.
    const int bounce = impulse > 0.5f ? 1 : 0;
    const int squash = impulse > 0.7f ? 1 : 0;
    const int x = sceneW / 2 - 14;
    const int y = groundY - 20 + bounce + squash;

    px (x, y, 28, 16 - squash, outline);
    px (x + 1, y + 1, 26, 14 - squash, shell);
    px (x + 3, y + 3, 22, 7, label);

    const auto reel = [&] (int cx, int cy)
    {
        px (cx - 3, cy - 3, 6, 6, label);
        px (cx - 2, cy - 2, 4, 4, pupil);
        px (cx - 1, cy - 1, 2, 2, outline);
        // two-frame spin: spokes on the axes, then on the diagonals
        if (((int) reelAngle) % 2 == 0)
        { px (cx, cy - 3, 1, 1, outline); px (cx + 2, cy, 1, 1, outline); px (cx, cy + 2, 1, 1, outline); px (cx - 3, cy, 1, 1, outline); }
        else
        { px (cx + 2, cy - 3, 1, 1, outline); px (cx + 2, cy + 2, 1, 1, outline); px (cx - 3, cy + 2, 1, 1, outline); px (cx - 3, cy - 3, 1, 1, outline); }
    };
    reel (x + 9,  y + 6);
    reel (x + 19, y + 6);

    px (x + 11, y + 11 - squash, 6, 2, outline);                   // tape window
    px (x + 5,  y + 16 - squash, 2, 4 - bounce, legs);              // legs: shorter on the bounce,
    px (x + 21, y + 16 - squash, 2, 4 - bounce, legs);              // so the feet stay on the ground
}

void LyricVisualizerEditor::drawHud (juce::Graphics& g) const
{
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 20.0f, juce::Font::bold));

    const auto shadowText = [&g] (const juce::String& s, int x, int y, int w, juce::Justification j)
    {
        g.setColour (juce::Colours::black);
        g.drawText (s, x + 2, y + 2, w, 24, j);
        g.setColour (juce::Colours::white.withAlpha (0.92f));
        g.drawText (s, x, y, w, 24, j);
    };

    shadowText ("STRUMS " + juce::String (strumsSeen).paddedLeft ('0', 4), 20, 16, 300, juce::Justification::left);

    // Loudness as 8 blocks, top right.
    const int blocks = juce::roundToInt (level * 8.0f);
    for (int i = 0; i < 8; ++i)
    {
        const auto r = juce::Rectangle<int> (getWidth() - 20 - (8 - i) * 14, 20, 10, 16);
        g.setColour (juce::Colours::black);
        g.fillRect (r.translated (2, 2));
        g.setColour (i < blocks ? (i >= 6 ? juce::Colour (0xffff3355) : juce::Colour (0xff3de08a))
                                : juce::Colour (0xff334040));
        g.fillRect (r);
    }
}

void LyricVisualizerEditor::paint (juce::Graphics& g)
{
    // Nearest-neighbour upscale keeps the pixels square and sharp.
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImage (scene, getLocalBounds().toFloat());

    drawHud (g);

    // Scanlines over everything: the base of the 90s TV look.
    g.setColour (juce::Colours::black.withAlpha (0.28f));
    for (int y = 0; y < getHeight(); y += scale)
        g.fillRect (0, y, getWidth(), 2);
}
