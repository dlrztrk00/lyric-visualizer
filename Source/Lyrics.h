#pragma once

#include <juce_core/juce_core.h>
#include <vector>

// The song's lyrics: one entry per line, each with the moment it starts.
//
// A line's time is kept two ways: in seconds, and in quarter notes (ppq) when
// the host gives a musical position. Lookup uses ppq when both the line and the
// playhead have it, so a line stays on its bar if the tempo changes; seconds
// otherwise (Standalone, a host without a tempo map).
//
// Message thread only. The processor guards it with a lock and saves it in the
// plugin state, so it lives in the Logic project.
struct LyricLine
{
    juce::String text;
    double sec = -1.0;   // < 0: not timed yet
    double ppq = -1.0;   // < 0: no musical position

    bool isTimed() const noexcept { return sec >= 0.0; }
};

class Lyrics
{
public:
    std::vector<LyricLine> lines;

    // Replaces the text, one line per row; blank rows are dropped. A line keeps
    // its time when the same text is still there: first at the same position,
    // then anywhere not yet claimed. So fixing a typo untimes only that line,
    // and inserting a line doesn't shift every time below it.
    void setText (const juce::String& text)
    {
        juce::StringArray rows;
        rows.addLines (text);
        std::vector<LyricLine> next;
        for (auto& r : rows)
            if (r.trim().isNotEmpty())
                next.push_back ({ r.trim() });

        std::vector<bool> used (lines.size(), false);
        for (size_t i = 0; i < next.size() && i < lines.size(); ++i)
            if (lines[i].text == next[i].text)
            {
                next[i].sec = lines[i].sec; next[i].ppq = lines[i].ppq;
                used[i] = true;
            }
        for (auto& n : next)
        {
            if (n.isTimed()) continue;
            for (size_t j = 0; j < lines.size(); ++j)
                if (! used[j] && lines[j].text == n.text)
                {
                    n.sec = lines[j].sec; n.ppq = lines[j].ppq;
                    used[j] = true;
                    break;
                }
        }
        lines = std::move (next);
    }

    juce::String toText() const
    {
        juce::StringArray rows;
        for (auto& l : lines) rows.add (l.text);
        return rows.joinIntoString ("\n");
    }

    // The line playing at this position: the timed line with the latest start
    // at or before it. -1 before the first timed line.
    int lineAt (double sec, double ppq, bool hasPpq) const noexcept
    {
        int best = -1;
        double bestStart = -1.0e300;
        for (size_t i = 0; i < lines.size(); ++i)
        {
            const auto& l = lines[i];
            if (! l.isTimed()) continue;
            const bool musical = hasPpq && l.ppq >= 0.0;
            const auto start = musical ? l.ppq : l.sec;
            const auto now   = musical ? ppq : sec;
            if (start <= now + 1.0e-9 && start >= bestStart) { best = (int) i; bestStart = start; }
        }
        return best;
    }

    // Seconds into the line (for the typewriter), from its own start.
    double secondsInto (int index, double sec) const noexcept
    {
        if (index < 0 || index >= (int) lines.size()) return 0.0;
        return juce::jmax (0.0, sec - lines[(size_t) index].sec);
    }

    // How long the line lasts: until the next line starts, in seconds; 4 s
    // for the last one.
    double durationOf (int index) const noexcept
    {
        if (index < 0 || index >= (int) lines.size()) return 4.0;
        const auto start = lines[(size_t) index].sec;
        double next = 1.0e300;
        for (auto& l : lines)
            if (l.isTimed() && l.sec > start + 1.0e-6) next = juce::jmin (next, l.sec);
        return next < 1.0e299 ? next - start : 4.0;
    }

    std::unique_ptr<juce::XmlElement> toXml() const
    {
        auto xml = std::make_unique<juce::XmlElement> ("Lyrics");
        for (auto& l : lines)
        {
            auto* e = xml->createNewChildElement ("Line");
            e->setAttribute ("sec", l.sec);
            e->setAttribute ("ppq", l.ppq);
            e->addTextElement (l.text);
        }
        return xml;
    }

    void fromXml (const juce::XmlElement& xml)
    {
        lines.clear();
        for (auto* e : xml.getChildWithTagNameIterator ("Line"))
            lines.push_back ({ e->getAllSubText(), e->getDoubleAttribute ("sec", -1.0), e->getDoubleAttribute ("ppq", -1.0) });
    }
};
