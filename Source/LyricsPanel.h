#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include "PluginProcessor.h"

// Where the song is right now, as heard (the editor estimates it from the
// processor's transport events).
struct PlayheadNow
{
    double sec = 0.0, ppq = 0.0;
    bool hasPpq = false, playing = false, known = false;
};

// The lyric editor, over the game screen.
//   WRITE: type or paste the lyrics, one line per row.
//   SYNC:  play the song in Logic and tap as each line starts. The tap stores
//          the playhead position, so the line comes back at the same spot
//          every time the project plays.
class LyricsPanel : public juce::Component, private juce::Timer
{
public:
    LyricsPanel (LyricVisualizerProcessor& p, std::function<PlayheadNow()> playheadFn)
        : processor (p), playhead (std::move (playheadFn))
    {
        const auto mono = juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 17.0f, juce::Font::plain);

        for (auto* b : { &writeTab, &syncTab, &closeButton, &tapButton, &undoButton, &clearButton })
        {
            addAndMakeVisible (*b);
            b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff1b1f3a));
            b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3d4fe0));
            b->setColour (juce::TextButton::textColourOffId, juce::Colours::white);
            b->setColour (juce::TextButton::textColourOnId, juce::Colours::white);
            b->setWantsKeyboardFocus (false);
        }
        writeTab.setClickingTogglesState (false);
        syncTab.setClickingTogglesState (false);
        writeTab.onClick  = [this] { showPage (Page::write); };
        syncTab.onClick   = [this] { showPage (Page::sync); };
        closeButton.onClick = [this] { commitText(); setVisible (false); };
        tapButton.onClick = [this] { tap(); };
        undoButton.onClick = [this] { undo(); };
        clearButton.onClick = [this] { clearTimes(); };
        tapButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xffd23a5a));

        addChildComponent (text);
        text.setMultiLine (true, true);
        text.setReturnKeyStartsNewLine (true);
        text.setFont (juce::Font (mono));
        text.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff0b0d1c));
        text.setColour (juce::TextEditor::textColourId, juce::Colours::white);
        text.setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff3d4fe0));
        text.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (0xff3de08a));
        text.setColour (juce::CaretComponent::caretColourId, juce::Colour (0xff3de08a));
        text.setTextToShowWhenEmpty ("Type or paste the lyrics here, one line per row.", juce::Colour (0xff6a6f99));

        setWantsKeyboardFocus (true);
        showPage (Page::write);
    }

    void open()
    {
        text.setText (processor.withLyrics ([] (const Lyrics& l) { return l.toText(); }), false);
        setVisible (true);
        const bool hasLines = processor.withLyrics ([] (const Lyrics& l) { return ! l.lines.empty(); });
        showPage (hasLines ? Page::sync : Page::write);
        startTimerHz (30);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10);
        auto top = r.removeFromTop (34);
        writeTab.setBounds (top.removeFromLeft (110));
        top.removeFromLeft (6);
        syncTab.setBounds (top.removeFromLeft (110));
        closeButton.setBounds (top.removeFromRight (110));
        infoArea = top.reduced (10, 0);
        r.removeFromTop (8);

        auto bottom = r.removeFromBottom (44);
        r.removeFromBottom (8);
        listArea = r;
        text.setBounds (r.withTrimmedBottom (-52));   // WRITE uses the bottom bar's space too

        undoButton.setBounds (bottom.removeFromLeft (110));
        bottom.removeFromLeft (6);
        clearButton.setBounds (bottom.removeFromLeft (110));
        bottom.removeFromLeft (6);
        tapButton.setBounds (bottom);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xf0080a18));
        if (page != Page::sync) return;

        const auto mono = juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 17.0f, juce::Font::plain);
        g.setFont (juce::Font (mono));

        const auto ph = playhead();
        const auto [rows, playingRow] = processor.withLyrics ([&] (const Lyrics& l)
        {
            return std::pair { l.lines, l.lineAt (ph.sec, ph.ppq, ph.hasPpq) };
        });

        if (rows.empty())
        {
            g.setColour (juce::Colour (0xff6a6f99));
            g.drawText ("No lyrics yet: write them on the WRITE page first.", listArea, juce::Justification::centred);
            return;
        }

        // Keep the next line to tap in view.
        const int visible = juce::jmax (1, listArea.getHeight() / rowH);
        if (nextIndex < firstRow) firstRow = nextIndex;
        if (nextIndex >= firstRow + visible - 1) firstRow = juce::jmax (0, nextIndex - visible + 2);
        firstRow = juce::jlimit (0, juce::jmax (0, (int) rows.size() - visible), firstRow);

        for (int k = 0; k < visible && firstRow + k < (int) rows.size(); ++k)
        {
            const int i = firstRow + k;
            const auto& l = rows[(size_t) i];
            auto row = juce::Rectangle<int> (listArea.getX(), listArea.getY() + k * rowH, listArea.getWidth(), rowH);
            if (i == playingRow) { g.setColour (juce::Colour (0x553de08a)); g.fillRect (row); }
            if (i == nextIndex)  { g.setColour (juce::Colour (0xffd23a5a)); g.drawRect (row, 2); }

            g.setColour (l.isTimed() ? juce::Colour (0xff3de08a) : juce::Colour (0xff6a6f99));
            g.drawText (l.isTimed() ? timeText (l.sec) : "--:--.-", row.removeFromLeft (86).withTrimmedLeft (6), juce::Justification::centredLeft);
            g.setColour (juce::Colours::white);
            g.drawText ((i == nextIndex ? juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6 ")) : juce::String ("  ")) + l.text,
                        row, juce::Justification::centredLeft, true);
        }

        // Playhead, bottom-right of the list.
        g.setColour (ph.known ? (ph.playing ? juce::Colour (0xff3de08a) : juce::Colours::white) : juce::Colour (0xff6a6f99));
        g.drawText (ph.known ? (ph.playing ? "PLAY " : "STOP ") + timeText (ph.sec) : "no playhead",
                    infoArea, juce::Justification::centredRight);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (page != Page::sync || ! listArea.contains (e.getPosition())) return;
        const int i = firstRow + (e.y - listArea.getY()) / rowH;
        const int n = processor.withLyrics ([] (const Lyrics& l) { return (int) l.lines.size(); });
        if (i >= 0 && i < n) { nextIndex = i; repaint(); }
    }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        if (page != Page::sync) return;
        nextIndex = juce::jmax (0, nextIndex + (w.deltaY < 0 ? 1 : -1));
        const int n = processor.withLyrics ([] (const Lyrics& l) { return (int) l.lines.size(); });
        nextIndex = juce::jmin (nextIndex, juce::jmax (0, n - 1));
        repaint();
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (page != Page::sync) return false;
        if (k == juce::KeyPress::returnKey || k == juce::KeyPress::downKey || k.getTextCharacter() == 't')
        { tap(); return true; }
        if (k == juce::KeyPress::backspaceKey || k == juce::KeyPress::upKey)
        { undo(); return true; }
        return false;
    }

    static juce::String timeText (double sec)
    {
        sec = juce::jmax (0.0, sec);
        const int m = (int) (sec / 60.0);
        return juce::String (m).paddedLeft ('0', 2) + ":" + juce::String (sec - 60.0 * m, 1).paddedLeft ('0', 4);
    }

private:
    enum class Page { write, sync };

    void showPage (Page p)
    {
        if (page == Page::write && p != Page::write) commitText();
        page = p;
        writeTab.setToggleState (p == Page::write, juce::dontSendNotification);
        syncTab.setToggleState (p == Page::sync, juce::dontSendNotification);
        text.setVisible (p == Page::write);
        for (auto* b : { &tapButton, &undoButton, &clearButton })
            b->setVisible (p == Page::sync);
        if (p == Page::sync)
        {
            nextIndex = processor.withLyrics ([] (const Lyrics& l)
            {
                for (size_t i = 0; i < l.lines.size(); ++i)
                    if (! l.lines[i].isTimed()) return (int) i;
                return 0;
            });
            if (isShowing()) grabKeyboardFocus();
        }
        else if (isShowing())
            text.grabKeyboardFocus();
        repaint();
    }

    void commitText()
    {
        if (! text.isVisible()) return;
        const auto t = text.getText();
        processor.withLyrics ([&] (Lyrics& l) { l.setText (t); });
        processor.lyricsChanged();
    }

    void tap()
    {
        const auto ph = playhead();
        processor.withLyrics ([&] (Lyrics& l)
        {
            if (nextIndex < 0 || nextIndex >= (int) l.lines.size()) return;
            auto& line = l.lines[(size_t) nextIndex];
            line.sec = ph.sec;
            line.ppq = ph.hasPpq ? ph.ppq : -1.0;
            nextIndex = juce::jmin (nextIndex + 1, (int) l.lines.size() - 1);
        });
        processor.lyricsChanged();
        repaint();
    }

    void undo()
    {
        processor.withLyrics ([&] (Lyrics& l)
        {
            if (l.lines.empty()) return;
            // Step back to the last timed line at or before the cursor and untime it.
            int i = juce::jmin (nextIndex, (int) l.lines.size() - 1);
            if (! l.lines[(size_t) i].isTimed() && i > 0) --i;
            l.lines[(size_t) i].sec = l.lines[(size_t) i].ppq = -1.0;
            nextIndex = i;
        });
        processor.lyricsChanged();
        repaint();
    }

    void clearTimes()
    {
        processor.withLyrics ([] (Lyrics& l) { for (auto& line : l.lines) line.sec = line.ppq = -1.0; });
        processor.lyricsChanged();
        nextIndex = 0;
        repaint();
    }

    void timerCallback() override
    {
        if (! isVisible()) { stopTimer(); return; }
        if (page == Page::sync) { repaint (listArea); repaint (infoArea); }
    }

    LyricVisualizerProcessor& processor;
    std::function<PlayheadNow()> playhead;
    juce::TextButton writeTab { "WRITE" }, syncTab { "SYNC" }, closeButton { "CLOSE" },
                     tapButton { "TAP  (Return)  - next line starts now" }, undoButton { "UNDO" }, clearButton { "CLEAR ALL" };
    juce::TextEditor text;
    juce::Rectangle<int> listArea, infoArea;
    Page page = Page::write;
    int nextIndex = 0, firstRow = 0;
    static constexpr int rowH = 24;
};
