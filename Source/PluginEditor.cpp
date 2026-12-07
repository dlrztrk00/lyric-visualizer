#include "PluginEditor.h"

namespace
{
    constexpr float floorDb = -60.0f;
    constexpr int   groundY = 70;

    float toMeter (float gain)
    {
        const auto db = juce::Decibels::gainToDecibels (gain, floorDb);
        return juce::jlimit (0.0f, 1.0f, (db - floorDb) / -floorDb);
    }

    // Fixed palette for now. M3 swaps it per chord.
    const juce::Colour outline  { 0xff141414 };
    const juce::Colour shell    { 0xff9a9a9a };
    const juce::Colour white    { 0xffffffff };
    const juce::Colour legs     { 0xff2e2e2e };
    const juce::Colour accent   { 0xff3dc8e0 };   // pupils + sparks: becomes the chord colour in M3
    const juce::Colour heartOn  { 0xffff3355 };
    const juce::Colour heartOff { 0xff553344 };

    const juce::Colour sky[] = { juce::Colour (0xff04050c), juce::Colour (0xff070b1e),
                                 juce::Colour (0xff0b1434), juce::Colour (0xff10204c),
                                 juce::Colour (0xff152c60) };
    const juce::Colour farHills   { 0xff1c6e6a };
    const juce::Colour nearHills  { 0xff1f2f8e };
    const juce::Colour ground     { 0xff4a1a5c };
    const juce::Colour groundLine { 0xff8a8a9a };

    const char* const heart[] = { ".X.X.", "XXXXX", ".XXX.", "..X.." };
}

LyricVisualizerEditor::LyricVisualizerEditor (LyricVisualizerProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    lastStrums = audioProcessor.getStrumCount();
    sparks.reserve (256);

    juce::Random starRng (1993);
    for (int i = 0; i < 26; ++i)
        stars.push_back ({ starRng.nextInt (sceneW), starRng.nextInt (44) });
    setSize (sceneW * scale, sceneH * scale);
    startTimerHz (60);
}

LyricVisualizerEditor::~LyricVisualizerEditor()
{
    stopTimer();
}

void LyricVisualizerEditor::onStrum()
{
    combo = (time - lastStrumTime < 1.0) ? combo + 1 : 1;
    lastStrumTime = time;
    score += 10 * combo;

    impulse   = 1.0f;
    tracking  = 0.5f + level * 0.5f;
    trackingY = rng.nextInt (sceneH - 16);

    // Sparks fly from the cassette: more when you hit harder.
    const auto n = 4 + juce::roundToInt (level * 18.0f);
    for (int i = 0; i < n && sparks.size() < 256; ++i)
    {
        const auto a = rng.nextFloat() * juce::MathConstants<float>::twoPi;
        const auto s = 0.4f + rng.nextFloat() * (0.6f + level * 1.4f);
        sparks.push_back ({ 44.0f, (float) groundY - 14.0f, std::cos (a) * s, std::sin (a) * s - 0.6f, 1.0f });
    }
}

void LyricVisualizerEditor::timerCallback()
{
    time += 1.0 / 60.0;

    level = juce::jmax (toMeter (audioProcessor.getRms()), level * 0.92f);

    const auto strums = audioProcessor.getStrumCount();
    if (strums != lastStrums)
    {
        lastStrums = strums;
        onStrum();
    }
    if (time - lastStrumTime > 1.5) combo = 0;

    impulse  *= 0.82f;
    tracking *= 0.85f;

    reelAngle += 0.04f + level * 0.45f + impulse * 0.3f;
    scroll    += 0.1f + level * 1.4f;   // the world runs when you play loud

    for (auto& s : sparks)
    {
        s.x += s.vx; s.y += s.vy; s.vy += 0.05f; s.life -= 0.02f;
    }
    sparks.erase (std::remove_if (sparks.begin(), sparks.end(), [] (const Spark& s) { return s.life <= 0.0f; }),
                  sparks.end());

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

    // Sky bands and slowly drifting, twinkling stars.
    for (int i = 0; i < 5; ++i)
        px (0, i * 10, sceneW, 10, sky[i]);
    px (0, 50, sceneW, groundY - 50, sky[4]);

    const auto tick = (int) (time * 3.0);
    for (size_t i = 0; i < stars.size(); ++i)
    {
        const int sx = (int) ((float) stars[i].x - scroll * 0.08f) % sceneW;
        if (((int) i + tick) % 7 != 0)
            px ((sx + sceneW) % sceneW, stars[i].y, 1, 1, white);
    }

    // Two layers of hills, parallax: far ones slow, near ones faster.
    for (int x = 0; x < sceneW; ++x)
    {
        const auto u = (float) x + scroll * 0.3f;
        const auto h = 16.0f + std::sin (u * 0.05f) * 7.0f + std::sin (u * 0.13f) * 3.0f;
        px (x, groundY - (int) h, 1, (int) h, farHills);
    }
    for (int x = 0; x < sceneW; ++x)
    {
        const auto u = (float) x + scroll * 0.7f;
        const auto h = 6.0f + std::abs (std::sin (u * 0.08f)) * 7.0f;
        px (x, groundY - (int) h, 1, (int) h, nearHills);
    }

    // Ground, with dashes that run at full speed.
    px (0, groundY, sceneW, sceneH - groundY, ground);
    for (int x = -((int) scroll % 8); x < sceneW; x += 8)
        px (x, groundY + 1, 4, 1, groundLine);

    // The cassette: restrained, 1 px bounce and 1 px squash at the peak of a strum.
    const int bounce = impulse > 0.5f ? 1 : 0;
    const int squash = impulse > 0.7f ? 1 : 0;
    const int x = 30;
    const int y = groundY - 20 + bounce + squash;

    px (x, y, 28, 16 - squash, outline);
    px (x + 1, y + 1, 26, 14 - squash, shell);
    px (x + 3, y + 3, 22, 7, white);

    const auto reel = [&] (int cx, int cy)
    {
        px (cx - 3, cy - 3, 6, 6, white);
        px (cx - 2, cy - 2, 4, 4, accent);
        px (cx - 1, cy - 1, 2, 2, outline);
        if (((int) reelAngle) % 2 == 0)
        { px (cx, cy - 3, 1, 1, outline); px (cx + 2, cy, 1, 1, outline); px (cx, cy + 2, 1, 1, outline); px (cx - 3, cy, 1, 1, outline); }
        else
        { px (cx + 2, cy - 3, 1, 1, outline); px (cx + 2, cy + 2, 1, 1, outline); px (cx - 3, cy + 2, 1, 1, outline); px (cx - 3, cy - 3, 1, 1, outline); }
    };
    reel (x + 9,  y + 6);
    reel (x + 19, y + 6);

    px (x + 11, y + 11 - squash, 6, 2, outline);
    px (x + 5,  y + 16 - squash, 2, 4 - bounce, legs);
    px (x + 21, y + 16 - squash, 2, 4 - bounce, legs);

    // Sparks: white while fresh, accent as they fade.
    for (const auto& s : sparks)
        px ((int) s.x, (int) s.y, 2, 2, s.life > 0.5f ? white : accent);

    // Hearts = loudness, top right, in scene pixels so they stay crisp.
    const int lit = juce::roundToInt (level * 5.0f);
    for (int i = 0; i < 5; ++i)
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 5; ++c)
                if (heart[r][c] == 'X')
                    px (sceneW - 34 + i * 6 + c, 4 + r, 1, 1, i < lit ? heartOn : heartOff);
}

void LyricVisualizerEditor::drawHud (juce::Graphics& g) const
{
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 22.0f, juce::Font::bold));

    const auto shadowText = [&g] (const juce::String& s, int x, int y, juce::Colour c)
    {
        g.setColour (juce::Colours::black);
        g.drawText (s, x + 3, y + 3, 400, 26, juce::Justification::left);
        g.setColour (c);
        g.drawText (s, x, y, 400, 26, juce::Justification::left);
    };

    shadowText ("SCORE " + juce::String (score).paddedLeft ('0', 6), 16, 10, juce::Colours::white);
    if (combo > 1)
        shadowText ("x" + juce::String (combo) + " COMBO", 16, 40, juce::Colour (0xff3de08a));
}

void LyricVisualizerEditor::drawCrt (juce::Graphics& g)
{
    const auto w = getWidth(), h = getHeight();

    // VHS tracking: one horizontal band slips sideways on a strum.
    if (tracking > 0.03f)
    {
        const int bandH  = 10 + rng.nextInt (8);
        const int offset = juce::roundToInt ((rng.nextFloat() - 0.3f) * tracking * 60.0f);
        g.drawImage (scene, offset, trackingY * scale, w, bandH * scale, 0, trackingY, sceneW, bandH);
        g.setColour (juce::Colours::white.withAlpha (tracking * 0.25f));
        g.fillRect (0, (trackingY + bandH) * scale - 4, w, 3);
    }

    // Static: a little always, more right after a strum.
    const int specks = 60 + juce::roundToInt (impulse * 300.0f);
    for (int i = 0; i < specks; ++i)
    {
        g.setColour (juce::Colours::white.withAlpha (0.15f + rng.nextFloat() * 0.25f));
        g.fillRect (rng.nextInt (w), rng.nextInt (h), 2, 1);
    }

    // Phosphor flash on the hit.
    if (impulse > 0.05f)
    {
        g.setColour (juce::Colours::white.withAlpha (impulse * 0.07f));
        g.fillAll();
    }

    // Scanlines.
    g.setColour (juce::Colours::black.withAlpha (0.38f - level * 0.12f));
    for (int y = 0; y < h; y += scale)
        g.fillRect (0, y, w, 2);

    // Curved-tube vignette.
    juce::ColourGradient vignette (juce::Colours::transparentBlack, (float) w / 2, (float) h / 2,
                                   juce::Colours::black.withAlpha (0.65f), 0.0f, 0.0f, true);
    vignette.addColour (0.55, juce::Colours::transparentBlack);
    g.setGradientFill (vignette);
    g.fillAll();
}

void LyricVisualizerEditor::paint (juce::Graphics& g)
{
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImage (scene, getLocalBounds().toFloat());
    drawCrt (g);
    drawHud (g);
}
