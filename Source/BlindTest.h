#pragma once

#include "VintageUI.h"
#include "RatingUI.h"
#include "IrTools.h"

// Blindtest: Zwei bis vier Sounds, gleich laut und in zufälliger Reihenfolge, stehen nur als Nummern da.
// Anhören, Sterne vergeben, dann auflösen. Wer den Namen nicht kennt, hört ehrlicher.
namespace kb
{
struct BlindItem { juce::File file; juce::String name, info; juce::Colour colour; irtools::Curve curve {}; };

class BlindTest : public juce::Component, private juce::Timer
{
public:
    enum Source { own = 0, favourites, similar, random, numSources };

    explicit BlindTest (VintageLookAndFeel& l) : lnf (l)
    {
        const auto button = [this] (juce::TextButton& b, const juce::String& t, std::function<void()> f)
        {
            b.setButtonText (t); b.getProperties().set ("noLamp", true);
            b.setColour (juce::TextButton::buttonOnColourId, vintage::gold);
            b.onClick = std::move (f); addChildComponent (b);
        };
        const char* names[] = { "SELBST GEWÄHLT", "MEINE BESTEN", "ÄHNLICH WIE A", "ZUFALL" };
        for (int i = 0; i < numSources; ++i) button (sourceBtns[(size_t) i], u (names[i]), [this, i] { setSource ((Source) i); });
        for (int i = 0; i < 3; ++i) button (countBtns[(size_t) i], juce::String (i + 2), [this, i] { setCount (i + 2); });
        button (startBtn, "START", [this] { start(); });
        button (revealBtn, u ("AUFLÖSEN"), [this] { reveal(); });
        button (againBtn, "NOCH EINMAL", [this] { shuffleAgain(); });
        button (otherBtn, "NEUE RUNDE", [this] { toSetup(); });
        button (starsBtn, u ("STERNE ÜBERNEHMEN"), [this] { saveStars(); });
        button (loopBtn, u ("HÖRPROBE"), [this] { if (onLoop) onLoop(); });
        button (closeBtn, "FERTIG", [this] { close(); });
        loopBtn.setTooltip (u ("Spielt deine letzten Takte in Schleife, dann hast du die Hände frei"));
        setWantsKeyboardFocus (true);
        setAlwaysOnTop (true);
        setVisible (false);
    }

    // Was die Sammlung beisteuert. Vorschläge kommen schon durchgemischt oder nach Ähnlichkeit geordnet
    std::function<std::vector<BlindItem> (Source, int count, juce::String& problem)> propose;
    std::function<void()> onBegin, onEnd;                            // Zustand merken und wiederherstellen
    std::function<void (const juce::File&)> onPlay;                  // in Fach A legen, gleich laut
    std::function<void (const juce::File&)> onChoose;                // nach dem Ende dort behalten
    std::function<void()> onLoop;                                    // leer: keine Hörprobe
    std::function<bool()> isLooping;
    std::function<void()> onPicksChanged;
    Ratings* ratings = nullptr;
    juce::String word = "Profile";

    static constexpr int maxItems = 4;
    // Von Hand vormerken (Rechtsklick in der Liste)
    bool isPicked (const juce::File& f) const { for (auto& p : picks) if (p.file == f) return true; return false; }
    bool toggle (const BlindItem& i)
    {
        for (size_t k = 0; k < picks.size(); ++k) if (picks[k].file == i.file) { picks.erase (picks.begin() + (int) k); picksChanged(); return true; }
        if ((int) picks.size() >= maxItems) return false;
        picks.push_back (i); picksChanged();
        return true;
    }
    int numPicks() const { return (int) picks.size(); }

    void open()
    {
        if (isVisible()) return;
        message = {};
        source = picks.size() >= 2 ? own : source == own ? random : source;
        setVisible (true); toFront (true);
        toSetup();
        startTimerHz (12);
    }
    void close()
    {
        if (! isVisible()) return;
        finish();
        stopTimer(); setVisible (false);
    }
    // Fenster zu mitten im Test: den alten Stand zurückholen
    ~BlindTest() override { stopTimer(); }
    void finish()
    {
        if (! running) return;
        running = false;
        if (onEnd) onEnd();
        if (keep != juce::File() && onChoose) onChoose (keep);
        keep = juce::File();
    }
    bool isRunning() const { return running; }

    // auch für Tests
    void setSource (Source s) { source = s; message = {}; update(); }
    void setCount (int n) { count = juce::jlimit (2, maxItems, n); message = {}; update(); }
    void start()
    {
        juce::String problem;
        auto list = source == own ? picks : propose ? propose (source, count, problem) : std::vector<BlindItem>();
        if (list.size() < 2) { message = problem.isNotEmpty() ? problem : source == own ? u ("Merke dir erst zwei bis vier Einträge vor: Rechtsklick in der Liste, „In den Blindtest“") : u ("Dafür sind zu wenige da"); repaint(); return; }
        if (list.size() > (size_t) maxItems) list.resize ((size_t) maxItems);
        items = std::move (list);
        if (! running) { running = true; keep = juce::File(); if (onBegin) onBegin(); }
        shuffleAgain();
    }
    void shuffleAgain()
    {
        // neue Reihenfolge; bei „noch einmal“ garantiert nicht dieselbe
        const auto before = items;
        for (int tries = 0; tries < 20; ++tries)
        {
            for (int i = (int) items.size() - 1; i > 0; --i) std::swap (items[(size_t) i], items[(size_t) rng.nextInt (i + 1)]);
            bool same = true;
            for (size_t i = 0; i < items.size(); ++i) same = same && items[i].file == before[i].file;
            if (! same || state != revealed) break;
        }
        stars.fill (0); heard.fill (false); saved = false; message = {};
        state = blind; now = -1;
        play (0);
        grabKeyboardFocus();
    }
    void play (int i)
    {
        if (! running || ! juce::isPositiveAndBelow (i, (int) items.size()) || state == setup) return;
        heard[(size_t) i] = true;
        if (i != now) { now = i; if (onPlay) onPlay (items[(size_t) i].file); }
        update();
    }
    void rate (int i, int s) { stars[(size_t) i] = stars[(size_t) i] == s ? 0 : s; saved = false; repaint(); }
    void reveal() { if (state != blind) return; state = revealed; update(); }
    void saveStars()
    {
        if (ratings == nullptr || state != revealed) return;
        int n = 0;
        for (size_t i = 0; i < items.size(); ++i) if (stars[i] > 0) { ratings->set (items[i].file, stars[i], ratings->note (items[i].file)); ++n; }
        message = n == 0 ? u ("Du hast noch keine Sterne vergeben") : n == 1 ? u ("Ein Eintrag bewertet") : juce::String (n) + u (" Einträge bewertet, zu sehen in allen Klangbild-Plugins");
        saved = n > 0;
        if (onPicksChanged) onPicksChanged();
        update();
    }
    const std::vector<BlindItem>& current() const { return items; }
    int playing() const { return now; }

    void paint (juce::Graphics& g) override
    {
        using namespace vintage;
        const auto b = getLocalBounds().toFloat();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff33291f), 0, 0, juce::Colour (0xff1c1612), 0, b.getBottom(), false));
        g.fillRect (b);
        g.setGradientFill (juce::ColourGradient (gold.brighter (0.2f), 0, 0, gold.darker (0.7f), 0, b.getBottom(), false));
        g.drawRoundedRectangle (b.reduced (5.0f), 8.0f, 2.0f);
        g.setColour (gold); g.setFont (lnf.labelFont (18.0f, 0.16f));
        g.drawText ("BLINDTEST", 26, 16, 360, 34, juce::Justification::centredLeft);
        g.setColour (cream.withAlpha (0.65f)); g.setFont (lnf.labelFontRegular (16.0f));
        g.drawText (state == setup ? "Wer den Namen nicht sieht, entscheidet nur mit den Ohren"
                  : state == blind ? u ("Nummer anklicken und spielen. Alle sind gleich laut")
                                   : u ("So heißen sie wirklich"), 180, 17, getWidth() - 340, 34, juce::Justification::centredLeft, true);
        if (state == setup) paintSetup (g); else for (int i = 0; i < (int) items.size(); ++i) paintCard (g, i);
        g.setColour (message.isNotEmpty() ? gold : cream.withAlpha (0.55f)); g.setFont (lnf.labelFontRegular (15.5f));
        g.drawFittedText (message.isNotEmpty() ? message : hint(), foot, juce::Justification::centredLeft, 2, 0.85f);
    }
    void resized() override { place(); }
    void mouseMove (const juce::MouseEvent& e) override
    {
        const int c = cardAt (e.getPosition()), s = c >= 0 ? starAt (c, e.getPosition()) : 0;
        if (c != hoverCard || s != hoverStar) { hoverCard = c; hoverStar = s; repaint(); }
        setMouseCursor (c >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseExit (const juce::MouseEvent&) override { hoverCard = -1; hoverStar = 0; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        if (state == setup)
        {
            for (int i = 0; i < (int) picks.size(); ++i) if (source == own && removeArea (i).contains (p)) { picks.erase (picks.begin() + i); picksChanged(); update(); return; }
            return;
        }
        const int c = cardAt (p);
        if (c < 0) return;
        if (const int s = starAt (c, p); s > 0) { rate (c, s); return; }
        if (state == revealed && keepArea (c).contains (p))
        {
            keep = items[(size_t) c].file;
            close();
            return;
        }
        play (c);
    }
    bool keyPressed (const juce::KeyPress& k) override
    {
        const auto c = k.getTextCharacter();
        if (state != setup && c >= '1' && c <= '4') { play (c - '1'); return true; }
        if (state != setup && (k.isKeyCode (juce::KeyPress::rightKey) || k.isKeyCode (juce::KeyPress::leftKey)))
        {
            const int n = (int) items.size();
            play ((now + (k.isKeyCode (juce::KeyPress::rightKey) ? 1 : n - 1)) % n);
            return true;
        }
        if (k.isKeyCode (juce::KeyPress::escapeKey)) { close(); return true; }
        return false;
    }

private:
    enum State { setup, blind, revealed };
    static juce::String u (const char* s) { return juce::String::fromUTF8 (s); }

    void picksChanged() { if (onPicksChanged) onPicksChanged(); repaint(); }
    void toSetup() { state = setup; items.clear(); now = -1; message = {}; update(); }
    juce::String hint() const
    {
        if (state == setup)
        {
            if (source == own) return picks.empty() ? u ("Noch nichts vorgemerkt: Rechtsklick in der Liste, „In den Blindtest“") : u ("Vorgemerkt per Rechtsklick in der Liste. Die Reihenfolge wird gemischt");
            if (source == favourites) return u ("Nimmt zufällig aus allem, was du mit Sternen versehen hast, die besten zuerst");
            if (source == similar) return u ("A tritt gegen die an, die ihm am nächsten kommen und sich trotzdem hörbar unterscheiden");
            return u ("Nimmt zufällig aus dem, was die Liste gerade zeigt. Suche und Filter gelten also mit");
        }
        if (state == blind) return u ("Tasten 1 bis 4 wechseln, Pfeile blättern. Regler und EQ gelten für alle gleich");
        return u ("BEHALTEN legt den Sound in Fach A. Mit FERTIG ist alles wie vor dem Test");
    }
    void timerCallback() override
    {
        const bool on = isLooping && isLooping();
        if (on != loopBtn.getToggleState()) { loopBtn.setToggleState (on, juce::dontSendNotification); loopBtn.setButtonText (on ? "STOPP" : u ("HÖRPROBE")); }
    }
    void update()
    {
        for (int i = 0; i < numSources; ++i) { sourceBtns[(size_t) i].setVisible (state == setup); sourceBtns[(size_t) i].setToggleState (source == i, juce::dontSendNotification); }
        for (int i = 0; i < 3; ++i) { countBtns[(size_t) i].setVisible (state == setup && source != own); countBtns[(size_t) i].setToggleState (count == i + 2, juce::dontSendNotification); }
        startBtn.setVisible (state == setup);
        revealBtn.setVisible (state == blind);
        againBtn.setVisible (state == revealed); otherBtn.setVisible (state == revealed); starsBtn.setVisible (state == revealed);
        starsBtn.setEnabled (! saved);
        loopBtn.setVisible (state != setup && onLoop != nullptr);
        closeBtn.setVisible (true);
        place(); repaint();
    }
    void place()
    {
        const int W = getWidth(), H = getHeight(), m = 22;
        closeBtn.setBounds (W - m - 110, 18, 110, 32);
        int x = W - m;
        for (auto* b : { &startBtn, &revealBtn, &starsBtn, &againBtn, &otherBtn, &loopBtn })
            if (b->isVisible()) { const int w = b == &starsBtn ? 180 : b == &startBtn || b == &revealBtn ? 150 : 126; b->setBounds (x - w, H - m - 34, w, 34); x -= w + 8; }
        foot = { 26, H - m - 38, juce::jmax (100, x - 46), 40 };
        auto body = juce::Rectangle<int>::leftTopRightBottom (m + 4, 66, W - m - 4, H - m - 52);
        area = body;
        auto row = body.removeFromTop (40);
        const int bw = juce::jmin (190, (row.getWidth() - 24) / 4);
        for (auto& b : sourceBtns) { b.setBounds (row.removeFromLeft (bw)); row.removeFromLeft (8); }
        body.removeFromTop (54);
        auto counts = body.removeFromTop (40);
        for (auto& b : countBtns) { b.setBounds (counts.removeFromLeft (64)); counts.removeFromLeft (8); }
    }
    void paintSetup (juce::Graphics& g)
    {
        using namespace vintage;
        g.setColour (cream.withAlpha (0.8f)); g.setFont (lnf.labelFontRegular (15.0f));
        if (source != own) g.drawText (u ("Wie viele?"), area.getX(), area.getY() + 62, 300, 26, juce::Justification::centredLeft);
        else
            for (int i = 0; i < maxItems; ++i)
            {
                const auto r = pickArea (i).toFloat();
                g.setColour (juce::Colour (0xff15110e)); g.fillRoundedRectangle (r, 5.0f);
                g.setColour (gold.withAlpha (i < (int) picks.size() ? 0.7f : 0.2f)); g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
                if (i >= (int) picks.size()) { g.setColour (cream.withAlpha (0.25f)); g.drawText (i < 2 ? "frei" : u ("frei, muss nicht"), r.reduced (14.0f, 0.0f), juce::Justification::centredLeft); continue; }
                g.setColour (picks[(size_t) i].colour); g.fillEllipse (r.getX() + 14.0f, r.getCentreY() - 4.0f, 8.0f, 8.0f);
                g.setColour (cream); g.drawText (picks[(size_t) i].name, r.withTrimmedLeft (32.0f).withTrimmedRight (52.0f), juce::Justification::centredLeft, true);
                const auto c = removeArea (i).toFloat().getCentre();
                g.setColour (cream.withAlpha (0.7f)); g.drawLine (c.x - 5, c.y - 5, c.x + 5, c.y + 5, 1.6f); g.drawLine (c.x + 5, c.y - 5, c.x - 5, c.y + 5, 1.6f);
            }
        // Vier verdeckte Karten als Bild dafür, was kommt
        const int n = source == own ? juce::jlimit (0, maxItems, (int) picks.size()) : count;
        const auto stage = area.withTrimmedTop (source == own ? 280 : 160).toFloat();
        const float h = juce::jmin (stage.getHeight(), 250.0f), w = h * 0.68f;
        if (h < 60.0f) return;
        for (int i = 0; i < n; ++i)
        {
            const auto r = juce::Rectangle<float> (w, h).withPosition (stage.getCentreX() - 0.5f * ((float) n * (w + 18.0f) - 18.0f) + (float) i * (w + 18.0f), stage.getY() + (stage.getHeight() - h) * 0.5f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2b221b), r.getTopLeft(), juce::Colour (0xff120e0b), r.getBottomLeft(), false)); g.fillRoundedRectangle (r, 8.0f);
            g.setColour (gold.withAlpha (0.55f)); g.drawRoundedRectangle (r.reduced (1.0f), 8.0f, 1.4f);
            g.setFont (lnf.labelFont (h * 0.42f, 0.0f)); g.drawText ("?", r, juce::Justification::centred);
        }
    }
    void paintCard (juce::Graphics& g, int i)
    {
        using namespace vintage;
        const auto r = cardArea (i).toFloat();
        const auto& it = items[(size_t) i];
        const bool on = i == now, open = state == revealed;
        g.setGradientFill (juce::ColourGradient (juce::Colour (on ? 0xff3a2d20 : 0xff241d17), r.getTopLeft(), juce::Colour (0xff120e0b), r.getBottomLeft(), false)); g.fillRoundedRectangle (r, 9.0f);
        g.setColour (gold.withAlpha (on ? 1.0f : i == hoverCard ? 0.6f : 0.3f)); g.drawRoundedRectangle (r.reduced (1.0f), 9.0f, on ? 2.6f : 1.4f);

        auto top = r.reduced (16.0f, 14.0f);
        VintageLookAndFeel::drawJewel (g, juce::Rectangle<float> (18.0f, 18.0f).withCentre ({ r.getRight() - 26.0f, r.getY() + 26.0f }), lampAmber, on);
        const auto big = open ? top.removeFromTop (44.0f) : top.withTrimmedBottom (84.0f);
        g.setColour (on ? gold.brighter (0.15f) : cream.withAlpha (heard[(size_t) i] ? 0.9f : 0.45f));
        g.setFont (lnf.labelFont (open ? 34.0f : juce::jmin (150.0f, big.getHeight() * 0.7f), 0.0f));
        g.drawText (juce::String (i + 1), big, open ? juce::Justification::centredLeft : juce::Justification::centred);
        if (open)
        {
            g.setColour (cream); g.setFont (lnf.labelFontRegular (16.0f));
            g.drawFittedText (it.name, top.removeFromTop (62.0f).toNearestInt(), juce::Justification::topLeft, 3, 0.85f);
            g.setColour (it.colour); g.fillEllipse (top.getX(), top.getY() + 8.0f, 8.0f, 8.0f);
            g.setColour (cream.withAlpha (0.55f)); g.setFont (lnf.labelFontRegular (13.0f));
            g.drawText (it.info, top.removeFromTop (24.0f).withTrimmedLeft (14.0f), juce::Justification::centredLeft, true);
            const int before = ratings != nullptr ? ratings->stars (it.file) : 0;
            if (! saved) g.drawText (before > 0 ? "bisher " + juce::String (before) + (before == 1 ? " Stern" : " Sterne") : juce::String ("bisher ohne Sterne"), top.removeFromTop (20.0f), juce::Justification::centredLeft);
            // Frequenzgang, 60 Hz – 12 kHz
            const auto plot = top.withTrimmedTop (4.0f).withTrimmedBottom (112.0f);
            if (plot.getHeight() > 30.0f)
            {
                juce::Graphics::ScopedSaveState save (g); g.reduceClipRegion (plot.toNearestInt());
                juce::Path p; bool first = true;
                for (int k = 0; k < irtools::numPoints; ++k)
                {
                    const double f = irtools::pointFreq (k); if (f < 60 || f > 12000) continue;
                    const float x = plot.getX() + plot.getWidth() * (float) (std::log (f / 60.0) / std::log (200.0)), y = plot.getY() + plot.getHeight() * (16.0f - juce::jlimit (-26.0f, 16.0f, it.curve[(size_t) k])) / 42.0f;
                    if (std::exchange (first, false)) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                g.setColour (cream.withAlpha (0.8f)); g.strokePath (p, juce::PathStrokeType (1.6f));
            }
            const auto k = keepArea (i).toFloat();
            g.setColour (gold.withAlpha (0.16f)); g.fillRoundedRectangle (k, 5.0f); g.setColour (gold); g.drawRoundedRectangle (k, 5.0f, 1.2f);
            g.setFont (lnf.labelFont (12.0f, 0.1f)); g.drawText ("BEHALTEN", k, juce::Justification::centred);
        }
        const int shown = hoverCard == i && hoverStar > 0 ? hoverStar : stars[(size_t) i];
        for (int s = 1; s <= 5; ++s)
        {
            const auto a = starArea (i, s).toFloat();
            const auto p = starPath (a.getCentre(), juce::jmin (a.getWidth(), a.getHeight()) * 0.42f);
            if (s <= shown) { g.setColour (gold); g.fillPath (p); } else { g.setColour (cream.withAlpha (0.35f)); g.strokePath (p, juce::PathStrokeType (1.2f)); }
        }
    }
    juce::Rectangle<int> pickArea (int i) const { return { area.getX(), area.getY() + 60 + i * 44, juce::jmin (area.getWidth(), 620), 36 }; }
    juce::Rectangle<int> removeArea (int i) const { return i < (int) picks.size() ? pickArea (i).withTrimmedLeft (pickArea (i).getWidth() - 44) : juce::Rectangle<int>(); }
    juce::Rectangle<int> cardArea (int i) const
    {
        const int n = juce::jmax (1, (int) items.size()), w = juce::jmin (300, (area.getWidth() - (n - 1) * 16) / n);
        return { area.getX() + (area.getWidth() - n * w - (n - 1) * 16) / 2 + i * (w + 16), area.getY(), w, area.getHeight() };
    }
    juce::Rectangle<int> starArea (int i, int s) const
    {
        const auto c = cardArea (i); const int w = juce::jmin (46, (c.getWidth() - 24) / 5);
        return { c.getCentreX() - 5 * w / 2 + (s - 1) * w, c.getBottom() - (state == revealed ? 100 : 66), w, 44 };
    }
    juce::Rectangle<int> keepArea (int i) const { const auto c = cardArea (i); return state == revealed ? juce::Rectangle<int> (c.getX() + 16, c.getBottom() - 46, c.getWidth() - 32, 32) : juce::Rectangle<int>(); }
    int cardAt (juce::Point<int> p) const { if (state != setup) for (int i = 0; i < (int) items.size(); ++i) if (cardArea (i).contains (p)) return i; return -1; }
    int starAt (int card, juce::Point<int> p) const { for (int s = 1; s <= 5; ++s) if (starArea (card, s).contains (p)) return s; return 0; }

    VintageLookAndFeel& lnf;
    std::vector<BlindItem> picks, items;
    std::array<int, maxItems> stars {};
    std::array<bool, maxItems> heard {};
    State state = setup;
    Source source = random;
    int count = 3, now = -1, hoverCard = -1, hoverStar = 0;
    bool running = false, saved = false;
    juce::File keep;
    juce::String message;
    juce::Random rng { juce::Time::currentTimeMillis() };
    juce::Rectangle<int> area, foot;
    std::array<juce::TextButton, numSources> sourceBtns;
    std::array<juce::TextButton, 3> countBtns;
    juce::TextButton startBtn, revealBtn, againBtn, otherBtn, starsBtn, loopBtn, closeBtn;
};

// Aus einer geordneten Liste so auswählen, dass sich alle hörbar unterscheiden
template <typename Distance>
inline std::vector<int> pickDistinct (const std::vector<int>& order, int count, float least, Distance&& distance)
{
    std::vector<int> r;
    for (float limit = least; (int) r.size() < count && limit > 0.05f; limit *= 0.5f)
        for (int i : order)
        {
            if ((int) r.size() >= count) break;
            bool ok = std::find (r.begin(), r.end(), i) == r.end();
            for (int k : r) ok = ok && distance (i, k) >= limit;
            if (ok) r.push_back (i);
        }
    return r;
}
} // namespace kb
