#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

// Draws the lyric line in the dialog box, animated by the guitar (M5).
//
// Karaoke (the default):
//   - the whole line is there to read, dim; it fills in letter by letter over
//     the line's time, like 90s TV karaoke
//   - chord -> each letter takes the chord's colour at the moment it fills, so
//     a finished line is a record of the chords under it
//   - each letter hops as it fills (the "current letter bounces"); a strum
//     lifts the last few filled letters
//   - loudness -> the text grows a little
//   - timbre  -> clean is crisp; distorted splits red from blue on the filled
//     letters and makes them jitter
// Particle: the line stays still, white and readable; the scene behind it
// carries the music.
//
// Message thread only. Monospaced, so layout is a grid of cells.
class LyricRenderer
{
public:
    enum class Style { karaoke, particle };

    // Call every animation step (60 Hz). `into`: seconds since the line
    // started; `duration`: seconds until the next line (or a default).
    void update (int index, const juce::String& text, double into, double duration,
                 float level, float tone, float impulse, juce::Colour chordColour, double now)
    {
        if (index != lineIndex || text != lineText)
        {
            lineIndex = index;
            lineText = text;
            cells.assign ((size_t) text.length(), {});
        }
        levelNow = level; toneNow = tone; impulseNow = impulse; timeNow = now;

        // Fill over most of the line, but not slower than ~5 letters a second:
        // a long gap before the next line shouldn't make the fill crawl.
        const auto len = (double) text.length();
        const auto fillDur = juce::jlimit (0.3, juce::jmax (0.8, len * 0.2), 0.85 * duration);
        filled = juce::jlimit (0, (int) len, (int) std::ceil (into / fillDur * len));
        for (int i = 0; i < filled; ++i)
            if (! cells[(size_t) i].filled)
            {
                cells[(size_t) i].filled = true;
                cells[(size_t) i].colour = chordColour;
                // A jump (seek, editor opened mid-line) fills at once without hopping.
                cells[(size_t) i].filledAt = (filled - i) > 3 ? now - 1.0 : now;
            }
    }

    void paint (juce::Graphics& g, juce::Rectangle<int> box, Style style) const
    {
        if (lineIndex < 0 || lineText.isEmpty()) return;

        // Size: as large as fits in two rows, then a little bigger when loud.
        const auto fontName = juce::Font::getDefaultMonospacedFontName();
        float size = 24.0f;
        Layout lay;
        for (; size >= 13.0f; size -= 1.0f)
        {
            lay = layout (juce::Font (juce::FontOptions (fontName, size, juce::Font::bold)), box);
            if (lay.fits) break;
        }
        const bool karaoke = style == Style::karaoke;
        const auto grow = karaoke ? 1.0f + 0.12f * levelNow : 1.0f;
        const juce::Font font (juce::FontOptions (fontName, size * grow, juce::Font::bold));
        g.setFont (font);

        const auto grit = karaoke ? juce::jmax (0.0f, (toneNow - 0.3f) / 0.7f) : 0.0f;   // 0 clean .. 1 fuzz
        const auto frame = (int) (timeNow * 20.0);

        for (int i = 0; i < lineText.length(); ++i)
        {
            const auto c = lineText[i];
            if (c == ' ') continue;
            const auto& cell = cells[(size_t) i];
            auto x = lay.x0 + (float) lay.col[(size_t) i] * lay.cellW;
            auto y = lay.y0 + (float) lay.row[(size_t) i] * lay.rowH;
            const auto s = juce::String::charToString (c);

            if (! karaoke)
            {
                shadowed (g, s, x, y, juce::Colours::white);
                continue;
            }

            if (! cell.filled)
            {
                shadowed (g, s, x, y, juce::Colours::white.withAlpha (0.45f));
                continue;
            }

            // Hop as it fills: up and back down over 0.18 s.
            const auto age = (float) (timeNow - cell.filledAt);
            if (age < 0.18f) y -= std::sin (age / 0.18f * juce::MathConstants<float>::pi) * 7.0f;
            // A strum lifts the last few filled letters, the newest most.
            const int back = filled - 1 - i;
            if (back < 5) y -= impulseNow * 6.0f * (1.0f - (float) back / 5.0f);
            // Distortion: letters jitter by a pixel or two.
            if (grit > 0.0f)
            {
                const auto h = (unsigned) (i * 7919 + frame * 104729);
                y += (float) ((int) (h % 5) - 2) * grit;
                x += (float) ((int) ((h / 5) % 3) - 1) * grit;
            }

            if (grit > 0.0f)
            {
                const auto d = 1.0f + 4.0f * grit;
                g.setColour (juce::Colour (0xffff2050).withAlpha (0.55f * grit));
                g.drawSingleLineText (s, juce::roundToInt (x - d), juce::roundToInt (y));
                g.setColour (juce::Colour (0xff20a0ff).withAlpha (0.55f * grit));
                g.drawSingleLineText (s, juce::roundToInt (x + d), juce::roundToInt (y));
            }
            shadowed (g, s, x, y, cell.colour);
        }
    }

private:
    struct Cell { bool filled = false; juce::Colour colour; double filledAt = -10.0; };

    struct Layout
    {
        bool fits = false;
        float cellW = 0.0f, rowH = 0.0f, x0 = 0.0f, y0 = 0.0f;
        std::vector<int> col, row;
    };

    // Word wrap into at most two rows of fixed-width cells, centred vertically.
    Layout layout (const juce::Font& font, juce::Rectangle<int> box) const
    {
        Layout lay;
        lay.cellW = juce::GlyphArrangement::getStringWidth (font, "M");
        lay.rowH  = font.getHeight() * 1.05f;
        const int perRow = juce::jmax (1, (int) ((float) box.getWidth() / lay.cellW));
        const int n = lineText.length();
        lay.col.assign ((size_t) n, 0);
        lay.row.assign ((size_t) n, 0);

        int r = 0, c = 0, i = 0;
        while (i < n)
        {
            int j = i;
            while (j < n && lineText[j] != ' ') ++j;   // [i, j) is a word
            const int w = j - i;
            if (c > 0 && c + w > perRow) { ++r; c = 0; }
            for (int k = i; k < j; ++k)
            {
                if (c >= perRow) { ++r; c = 0; }   // a word longer than a row
                lay.col[(size_t) k] = c++; lay.row[(size_t) k] = r;
            }
            if (j < n) { lay.col[(size_t) j] = c; lay.row[(size_t) j] = r; if (c < perRow) ++c; }
            i = j + 1;
        }
        const int rows = r + 1;
        lay.fits = rows <= 2;
        lay.x0 = (float) box.getX();
        lay.y0 = (float) box.getCentreY() - lay.rowH * (float) rows * 0.5f + font.getAscent();
        return lay;
    }

    static void shadowed (juce::Graphics& g, const juce::String& s, float x, float y, juce::Colour c)
    {
        g.setColour (juce::Colours::black.withAlpha (c.getFloatAlpha()));
        g.drawSingleLineText (s, juce::roundToInt (x) + 2, juce::roundToInt (y) + 2);
        g.setColour (c);
        g.drawSingleLineText (s, juce::roundToInt (x), juce::roundToInt (y));
    }

    int lineIndex = -1;
    juce::String lineText;
    std::vector<Cell> cells;
    int filled = 0;
    float levelNow = 0.0f, toneNow = 0.0f, impulseNow = 0.0f;
    double timeNow = 0.0;
};
