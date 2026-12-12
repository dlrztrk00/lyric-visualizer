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

    const juce::Colour outline  { 0xff141414 };
    const juce::Colour shell    { 0xff9a9a9a };
    const juce::Colour white    { 0xffffffff };
    const juce::Colour legs     { 0xff2e2e2e };
    const juce::Colour heartOn  { 0xffff3355 };
    const juce::Colour heartOff { 0xff553344 };
    const juce::Colour groundLine { 0xff8a8a9a };

    const char* const heart[] = { ".X.X.", "XXXXX", ".XXX.", "..X.." };
}

// A palette swap, like an old console changing levels. The chord's root picks
// the hue on a 12-step colour wheel (C red, then every semitone 30 degrees on);
// a minor chord is the same hue, less saturated. No chord yet: the blue night.
LyricVisualizerEditor::Palette LyricVisualizerEditor::paletteFor (int c)
{
    if (c < 0)
        return { { juce::Colour (0xff04050c), juce::Colour (0xff070b1e), juce::Colour (0xff0b1434),
                   juce::Colour (0xff10204c), juce::Colour (0xff152c60) },
                 juce::Colour (0xff1c6e6a), juce::Colour (0xff1f2f8e), juce::Colour (0xff4a1a5c),
                 juce::Colour (0xff3dc8e0) };

    const auto hue = (float) (c % 12) / 12.0f;
    const auto sat = c >= 12 ? 0.45f : 0.75f;
    const auto at  = [] (float h) { return h - std::floor (h); };

    Palette p;
    for (int i = 0; i < 5; ++i)
        p.sky[i] = juce::Colour::fromHSL (hue, sat, 0.05f + 0.045f * (float) i, 1.0f);
    p.farHills  = juce::Colour::fromHSL (at (hue + 0.11f), sat, 0.38f, 1.0f);
    p.nearHills = juce::Colour::fromHSL (at (hue + 0.22f), sat, 0.30f, 1.0f);
    p.ground    = juce::Colour::fromHSL (at (hue + 0.33f), sat, 0.20f, 1.0f);
    p.accent    = juce::Colour::fromHSL (at (hue + 0.5f), 0.85f, 0.62f, 1.0f);   // opposite hue: pupils + sparks pop
    return p;
}

LyricVisualizerEditor::LyricVisualizerEditor (LyricVisualizerProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    demo = juce::SystemStats::getEnvironmentVariable ("LV_DEMO", {}).isNotEmpty();
    sparks.reserve (256);

    juce::Random starRng (1993);
    for (int i = 0; i < 26; ++i)
        stars.push_back ({ starRng.nextInt (sceneW), starRng.nextInt (44) });
    addChildComponent (lyricsPanel);
    cleanView = audioProcessor.getCleanView();
    setResizable (true, true);
    setResizeLimits (baseW, baseH, baseW * 4, baseH * 4);
    getConstrainer()->setFixedAspectRatio ((double) baseW / baseH);
    const auto envW = juce::SystemStats::getEnvironmentVariable ("LV_WIDTH", {}).getIntValue();   // dev: open at this width
    const auto w = juce::jlimit (baseW, baseW * 4, envW > 0 ? envW : audioProcessor.getEditorWidth());
    setSize (w, w * baseH / baseW);
    // Dev, for README/site images: LV_SNAPSHOT=<dir> saves a 2x PNG of the
    // window every 0.75 s for the first 15 s; LV_CLEAN=1 starts in clean view;
    // LV_PANEL=1 opens the lyrics panel.
    snapshotDir = juce::SystemStats::getEnvironmentVariable ("LV_SNAPSHOT", {});
    if (juce::SystemStats::getEnvironmentVariable ("LV_CLEAN", {}).isNotEmpty()) cleanView = true;
    if (juce::SystemStats::getEnvironmentVariable ("LV_PANEL", {}).isNotEmpty()) lyricsPanel.open();
    startTimerHz (120);
}

void LyricVisualizerEditor::saveSnapshot()
{
    if (snapshotDir.isEmpty() || time > 15.0 || time - lastSnapshot < 0.75) return;
    lastSnapshot = time;
    const auto image = createComponentSnapshot (getLocalBounds(), true, 2.0f);
    const juce::File file (snapshotDir + "/frame_" + juce::String (++snapshotCount).paddedLeft ('0', 2) + ".png");
    file.getParentDirectory().createDirectory();
    juce::FileOutputStream out (file);
    if (out.openedOk()) { out.setPosition (0); out.truncate(); juce::PNGImageFormat().writeImageToStream (image, out); }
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
        const auto s = (0.4f + rng.nextFloat() * (0.6f + level * 1.4f)) * (1.0f + tone * 1.2f);   // dirtier = wilder
        sparks.push_back ({ 44.0f, (float) groundY - 14.0f, std::cos (a) * s, std::sin (a) * s - 0.6f, 1.0f });
    }
}

// Sync diagnostics: when each strum/chord was decided, where it was placed and
// when it reached the screen. Off unless ~/Library/Logs/LyricVisualizer-sync.log
// exists (touch it to turn logging on, delete it to turn it off).
void LyricVisualizerEditor::syncLog (const LyricVisualizerProcessor::Event& ev, int64_t now)
{
    static const auto file = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                                 .getChildFile ("Library/Logs/LyricVisualizer-sync.log");
    if (! file.existsAsFile() || file.getSize() > 2'000'000) return;   // on only while the file exists
    const auto ms = [] (int64_t ns) { return juce::String ((double) ns / 1.0e6, 1); };
    file.appendText (juce::String (ev.type == LyricVisualizerProcessor::Event::chord ? "chord " + ChordDetector::chordName ((int) ev.value) : "strum")
                     + "  playback=" + juce::String (ev.playbackMode)
                     + "  block=" + juce::String (ev.blockSize)
                     + "  stamp-decided=" + ms (ev.atNs - ev.decidedNs) + "ms"
                     + "  shown-stamp=" + ms (now - ev.atNs) + "ms"
                     + "  shown-decided=" + ms (now - ev.decidedNs) + "ms"
                     + "  t=" + ms (now) + "\n");
}

// Applies every event whose audio is being heard now (see Processor::Event).
// Returns true if a strum or chord change landed.
bool LyricVisualizerEditor::pollEvents()
{
    LyricVisualizerProcessor::Event e;
    bool added = false;
    while (audioProcessor.popEvent (e)) { waiting.push_back (e); added = true; }
    // Strums and chords are stamped back on their attack, so they can be
    // earlier than events queued before them.
    if (added)
        std::stable_sort (waiting.begin(), waiting.end(), [] (const auto& x, const auto& y) { return x.atNs < y.atNs; });
    const auto now = LyricVisualizerProcessor::nowNs();
    bool strummed = false, changed = false;
    while (! waiting.empty() && waiting.front().atNs <= now)
    {
        const auto ev = waiting.front();
        waiting.pop_front();
        const bool stale = now - ev.atNs > 250'000'000;   // editor was closed: skip old strums
        if (ev.type == LyricVisualizerProcessor::Event::strum || ev.type == LyricVisualizerProcessor::Event::chord)
            syncLog (ev, now);
        switch (ev.type)
        {
            case LyricVisualizerProcessor::Event::level: targetLevel = toMeter (ev.value); break;
            case LyricVisualizerProcessor::Event::tone:  targetTone = ev.value; break;
            case LyricVisualizerProcessor::Event::strum: strummed |= ! stale; break;
            case LyricVisualizerProcessor::Event::transport: lastTransport = ev; haveTransport = true; break;
            case LyricVisualizerProcessor::Event::chord:
            {
                const auto c = (int) ev.value;
                if (c != chord) { chord = c; pal = paletteFor (c); changed = true; }
                break;
            }
        }
    }
    if (waiting.size() > 20000) waiting.clear();   // a clock gone wrong: don't grow forever
    if (strummed) onStrum();
    return strummed || changed;
}

// The playhead as heard now: the last transport event that came due, run
// forward while playing. At most 0.25 s forward, so a host that stops
// calling the plugin doesn't run the lyrics on by themselves.
PlayheadNow LyricVisualizerEditor::playheadNow() const
{
    PlayheadNow p;
    if (! haveTransport) return p;
    const auto& t = lastTransport;
    const auto dt = t.playing ? juce::jlimit (0.0, 0.25, (double) (LyricVisualizerProcessor::nowNs() - t.atNs) / 1.0e9) : 0.0;
    p.sec = t.seconds + dt;
    p.ppq = t.ppq + dt * t.bpm / 60.0;
    p.hasPpq = t.hasPpq;
    p.playing = t.playing;
    p.known = true;
    return p;
}

// 120 Hz: events are checked every tick, so a strum or chord reaches the
// screen ~4 ms sooner on average than at 60 Hz (and in step with a 120 Hz
// display). The animation itself still steps at 60 Hz.
void LyricVisualizerEditor::timerCallback()
{
    const bool step = (++timerTick & 1) == 0;
    if (! step)
    {
        if (! demo && pollEvents())
        {
            drawScene();
            repaint();
        }
        return;
    }

    time += 1.0 / 60.0;
    saveSnapshot();

    if (demo)
    {
        // Strum every 0.5 s; tone sweeps clean -> fuzz -> clean over 12 s.
        const auto phase = std::fmod (time, 12.0) / 12.0;
        tone  = (float) (0.5 - 0.5 * std::cos (phase * juce::MathConstants<double>::twoPi));
        level = juce::jmax (0.75f, level * 0.92f);
        if (time - lastStrumTime >= 0.5)
        {
            onStrum();
            // C G Am F, four strums each
            const int progression[] = { 0, 7, 12 + 9, 5 };
            const auto c = progression[((int) (time / 0.5) / 4) % 4];
            if (c != chord) { chord = c; pal = paletteFor (c); }
        }

        // A fake playhead, so the lyrics run too.
        lastTransport.seconds = time;
        lastTransport.playing = false;
        haveTransport = true;
        const auto ph = playheadNow();
        audioProcessor.withLyrics ([&] (Lyrics& l)
        {
            if (! demoLyricsLoaded)   // the demo's own text, whatever the saved state had
            {
                demoLyricsLoaded = true;
                l.setText ({});
                l.setText ("This is the line playing now\nEach letter fills in with the colour of the chord it was sung on, and long lines wrap\nStrum, and the last word jumps\nThen the demo loops");
                for (size_t i = 0; i < l.lines.size(); ++i) l.lines[i].sec = 2.0 * (double) i;
            }
            const auto loopSec = std::fmod (ph.sec, 8.0);
            lyricIndex = l.lineAt (loopSec, 0.0, false);
            lyricText  = lyricIndex >= 0 ? l.lines[(size_t) lyricIndex].text : juce::String();
            lyricInto  = l.secondsInto (lyricIndex, loopSec);
            lyricDuration = l.durationOf (lyricIndex);
        });
    }
    else
    {
        pollEvents();
        const auto ph = playheadNow();
        audioProcessor.withLyrics ([&] (const Lyrics& l)
        {
            lyricIndex = ph.known ? l.lineAt (ph.sec, ph.ppq, ph.hasPpq) : -1;
            lyricText  = lyricIndex >= 0 ? l.lines[(size_t) lyricIndex].text : juce::String();
            lyricInto  = l.secondsInto (lyricIndex, ph.sec);
            lyricDuration = l.durationOf (lyricIndex);
        });
        level = juce::jmax (targetLevel, level * 0.92f);
        tone += (targetTone - tone) * 0.06f;   // ~0.3 s to settle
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

    lyricRenderer.update (lyricIndex, lyricText, lyricInto, lyricDuration, level, tone, impulse, pal.accent, time);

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
        px (0, i * 10, sceneW, 10, pal.sky[i]);
    px (0, 50, sceneW, groundY - 50, pal.sky[4]);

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
        // Clean: smooth rolling hills. Distorted: a jagged ridge grows on top.
        const auto jag = std::sin (u * 1.7f) * std::sin (u * 0.9f) * tone * 4.0f;
        const auto h = 16.0f + std::sin (u * 0.05f) * 7.0f + std::sin (u * 0.13f) * 3.0f + jag;
        px (x, groundY - (int) h, 1, (int) h, pal.farHills);
    }
    for (int x = 0; x < sceneW; ++x)
    {
        const auto u = (float) x + scroll * 0.7f;
        const auto jag = std::abs (std::sin (u * 2.3f)) * tone * 3.0f;
        const auto h = 6.0f + std::abs (std::sin (u * 0.08f)) * 7.0f + jag;
        px (x, groundY - (int) h, 1, (int) h, pal.nearHills);
    }

    // Ground, with dashes that run at full speed.
    px (0, groundY, sceneW, sceneH - groundY, pal.ground);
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
        px (cx - 2, cy - 2, 4, 4, pal.accent);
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

    // Sparks: white while fresh, accent colour as they fade.
    for (const auto& s : sparks)
        px ((int) s.x, (int) s.y, 2, 2, s.life > 0.5f ? white : pal.accent);

    // RPG dialog box for the lyric line, along the bottom (text: drawHud).
    if (lyricIndex >= 0 && lyricText.isNotEmpty())
    {
        px (4, 70, 152, 19, outline);
        px (5, 71, 150, 17, white);
        px (6, 72, 148, 15, juce::Colour (0xff10123a));
    }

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

    // Chord, under the hearts, in the palette's accent colour.
    g.setColour (juce::Colours::black);
    g.drawText (ChordDetector::chordName (chord), baseW - 203, 47, 180, 26, juce::Justification::right);
    g.setColour (pal.accent);
    g.drawText (ChordDetector::chordName (chord), baseW - 206, 44, 180, 26, juce::Justification::right);

    // Tone, like a game's status: under the chord.
    const auto [word, colour] = tone < 0.33f ? std::pair { "CLEAN",  juce::Colour (0xff3dc8e0) }
                              : tone < 0.55f ? std::pair { "CRUNCH", juce::Colour (0xffffc23d) }
                                             : std::pair { "FUZZ",   juce::Colour (0xffff3355) };
    g.setColour (juce::Colours::black);
    g.drawText (word, baseW - 203, 77, 180, 26, juce::Justification::right);
    g.setColour (colour);
    g.drawText (word, baseW - 206, 74, 180, 26, juce::Justification::right);

    // The lyric line, animated (LyricRenderer), in the dialog box drawn in drawScene.
    lyricRenderer.paint (g, dialogBox().reduced (14, 4),
                         audioProcessor.getStyleParameter().getIndex() == 1 ? LyricRenderer::Style::particle
                                                                            : LyricRenderer::Style::karaoke);

    // VCR on-screen display, top centre: mode + timecode (click to switch the
    // mode), then LYRICS, the style and CLEAN. Hidden in clean view unless the
    // mouse just moved.
    if (! controlsShown()) return;
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 17.0f, juce::Font::bold));
    const bool playback = audioProcessor.getModeParameter().getIndex() == 1;
    const auto ph = playheadNow();
    const auto modeText = (playback ? juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6 PLAYBACK")) : juce::String (juce::CharPointer_UTF8 ("\xe2\x97\x8f LIVE")))
                        + (ph.known ? "  " + LyricsPanel::timeText (ph.sec).substring (0, 5) : juce::String());
    shadowText (modeText, modeArea().getX() + 6, modeArea().getY() + 1, playback ? juce::Colour (0xff3de08a) : juce::Colour (0xffff3355));
    shadowText (juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x8e LYRICS")), lyricsArea().getX() + 6, lyricsArea().getY() + 1, juce::Colour (0xffffc23d));
    const bool particle = audioProcessor.getStyleParameter().getIndex() == 1;
    shadowText (particle ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\xa6 PARTICLE")) : juce::String (juce::CharPointer_UTF8 ("\xe2\x99\xaa KARAOKE")),
                styleArea().getX() + 6, styleArea().getY() + 1, juce::Colour (0xff3dc8e0));
    shadowText (juce::String (juce::CharPointer_UTF8 (cleanView ? "\xe2\x97\x89 CLEAN" : "\xe2\x97\x8b CLEAN")),
                cleanArea().getX() + 6, cleanArea().getY() + 1, cleanView ? juce::Colour (0xff3de08a) : juce::Colour (0xffb0b4d8));
}

void LyricVisualizerEditor::mouseMove (const juce::MouseEvent&)
{
    lastMouseMove = time;
}

void LyricVisualizerEditor::mouseDown (const juce::MouseEvent& event)
{
    lastMouseMove = time;
    const auto pos = (event.position / zoom()).toInt();
    if (cleanView && ! controlsShown()) return;   // first click only brings the controls back
    if (cleanArea().contains (pos))
    {
        cleanView = ! cleanView;
        audioProcessor.setCleanView (cleanView);
        return;
    }
    if (lyricsArea().contains (pos))
    {
        lyricsPanel.open();
        return;
    }
    if (styleArea().contains (pos))
    {
        auto& st = audioProcessor.getStyleParameter();
        st.beginChangeGesture();
        st.setValueNotifyingHost (st.getIndex() == 1 ? 0.0f : 1.0f);
        st.endChangeGesture();
        return;
    }
    if (! modeArea().contains (pos)) return;
    auto& p = audioProcessor.getModeParameter();
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.getIndex() == 1 ? 0.0f : 1.0f);
    p.endChangeGesture();
}

void LyricVisualizerEditor::drawCrt (juce::Graphics& g)
{
    const auto w = baseW, h = baseH;

    // RGB split: red and blue ghosts of the scene pulled apart. Grows with grit,
    // kicks on a strum.
    const int split = juce::roundToInt (tone * 10.0f + impulse * 4.0f);
    if (split > 1)
    {
        const juce::Image::BitmapData src (scene, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData r (redFringe, juce::Image::BitmapData::writeOnly);
        juce::Image::BitmapData b (blueFringe, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < sceneH; ++y)
            for (int x = 0; x < sceneW; ++x)
            {
                const auto c = src.getPixelColour (x, y);
                r.setPixelColour (x, y, juce::Colour (c.getRed(), (juce::uint8) 0, (juce::uint8) 0, (juce::uint8) (c.getRed() / 2)));
                b.setPixelColour (x, y, juce::Colour ((juce::uint8) 0, (juce::uint8) 0, c.getBlue(), (juce::uint8) (c.getBlue() / 2)));
            }
        g.drawImage (redFringe,  -split, 0, w, h, 0, 0, sceneW, sceneH);
        g.drawImage (blueFringe,  split, 0, w, h, 0, 0, sceneW, sceneH);
    }

    // Distorted tone: random rows jitter sideways, like a weak signal.
    const int jitterRows = juce::roundToInt (juce::jmax (0.0f, tone - 0.35f) * 40.0f);
    for (int i = 0; i < jitterRows; ++i)
    {
        const int row = rng.nextInt (sceneH);
        const int dx  = (rng.nextBool() ? 1 : -1) * (1 + rng.nextInt (2)) * scale;
        g.drawImage (scene, dx, row * scale, w, scale, 0, row, sceneW, 1);
    }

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
    const int specks = 60 + juce::roundToInt (tone * 500.0f + impulse * 300.0f);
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

// Everything is drawn in the base 640x360 space and scaled as one: the pixel
// scene stays blocky (nearest neighbour), text and lines are drawn sharp at
// the real size.
void LyricVisualizerEditor::paint (juce::Graphics& g)
{
    g.addTransform (juce::AffineTransform::scale (zoom()));
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImage (scene, juce::Rectangle<float> (0.0f, 0.0f, (float) baseW, (float) baseH));
    drawCrt (g);
    drawHud (g);
}

void LyricVisualizerEditor::resized()
{
    lyricsPanel.setBounds (0, 0, baseW, baseH);
    lyricsPanel.setTransform (juce::AffineTransform::scale (zoom()));
    audioProcessor.setEditorWidth (getWidth());
}
