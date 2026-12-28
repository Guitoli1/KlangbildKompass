#include "GainView.h"

using namespace vintage;

namespace kompass
{
static juce::String u (const char* s) { return juce::String::fromUTF8 (s); }

GainView::GainView (KompassAudioProcessor& p, VintageLookAndFeel& l) : proc (p), lnf (l)
{
    auto setup = [this] (juce::TextButton& b, const juce::String& t, const juce::String& tip, std::function<void()> f)
    {
        b.setButtonText (t); b.setTooltip (tip); b.getProperties().set ("noLamp", true);
        b.setColour (juce::TextButton::buttonOnColourId, gold); b.onClick = std::move (f);
        addAndMakeVisible (b);
    };
    setup (findBtn, "REIHE FINDEN", u ("Sucht im Ordner des gewählten Profils nach demselben Amp mit anderen Gain-Stellungen"), [this] { if (onFind) onFind(); });
    setup (addBtn, "STUFE DAZU", u ("Nimmt das Profil aus dem gewählten Fach als weitere Stufe auf"), [this] { if (onAdd) onAdd(); });
    setup (clearBtn, "LEEREN", "Alle Stufen entfernen", [this] { proc.setSeries ({}); });
    setup (saveBtn, "REIHE SICHERN", u ("Speichert die Reihe als eine Datei. Klangbild Duo und der Kanalzug laden sie wie ein Profil und bekommen einen Gain-Regler"), [this] { if (onSave) onSave(); });
}

// Nur der Teil des Namens, in dem sich die Stufen unterscheiden – „JCM900 G12“ und „JCM900 G16“ werden zu „G12“ und „G16“
juce::StringArray GainView::shortNames (const std::vector<gainrun::Step>& steps)
{
    juce::StringArray r;
    for (auto& s : steps) r.add (s.name);
    if (r.size() < 2) return r;
    int same = 0;
    for (;; ++same)
    {
        bool ok = true;
        for (auto& n : r) ok = ok && same < n.length() - 1 && n[same] == r[0][same];
        if (! ok) break;
    }
    const auto& a = r.getReference (0);
    using CF = juce::CharacterFunctions;
    while (same > 0 && CF::isDigit (a[same - 1])) --same;            // Zahlen nicht zerschneiden
    if (same > 0 && ! CF::isLetterOrDigit (a[same - 1]) && CF::isDigit (a[same])) --same;
    while (same > 0 && CF::isLetter (a[same - 1])) { --same; if (CF::isUpperCase (a[same])) break; }
    for (auto& n : r) n = n.substring (same).trimCharactersAtStart (" _-+");
    return r;
}

void GainView::refresh()
{
    seen = proc.seriesVersion.load();
    series = proc.getSeries();
    for (auto& s : series.steps) { s.json.clear(); s.json.shrink_to_fit(); }
    names = shortNames (series.steps);
    rough.clear();
    for (size_t i = 0; i + 1 < series.steps.size(); ++i)
    {
        const auto& a = series.steps[i].m; const auto& b = series.steps[i + 1].m;
        rough.push_back (gainrun::inputOffset (a, b) > 15.0f || irtools::distance (a.loud, b.loud) > 6.5f);
    }
    clearBtn.setEnabled (! series.isEmpty()); saveBtn.setEnabled (series.steps.size() > 1);
    addBtn.setEnabled ((int) series.steps.size() < gainrun::maxSteps);
    shown = -1;
    timerCallback();
    repaint();
}

void GainView::timerCallback()
{
    if (proc.seriesVersion.load() != seen) { refresh(); return; }
    if (const float p = proc.value ("gain"); ! juce::exactlyEqual (p, shown)) { shown = p; repaint(); }
}

void GainView::setInputLevel (float peakDb)
{
    const float before = held;
    level = juce::jmax (peakDb, level - 0.8f);
    held = juce::jmax (level, held - 0.25f);
    if (std::abs (before - held) > 0.05f && held > -50.0f) repaint (plot().toNearestInt());
}

void GainView::resized()
{
    auto r = getLocalBounds().reduced (12, 10).removeFromTop (30);
    findBtn.setBounds (r.removeFromLeft (116)); r.removeFromLeft (6);
    addBtn.setBounds (r.removeFromLeft (116)); r.removeFromLeft (6);
    clearBtn.setBounds (r.removeFromLeft (80));
    saveBtn.setBounds (r.removeFromRight (124));
}

void GainView::setPosition (float x)
{
    const auto t = track();
    if (auto* p = proc.apvts.getParameter ("gain")) p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, (x - t.getX()) / t.getWidth()));
}

void GainView::mouseDown (const juce::MouseEvent& e)
{
    dragging = false;
    if (series.isEmpty() || ! track().expanded (40.0f, 30.0f).contains (e.position)) return;
    if (e.mods.isPopupMenu())
    {
        for (int i = 0; i < (int) series.steps.size(); ++i) if (std::abs (e.position.x - stepX (i)) < 30.0f) { stepMenu (i); return; }
        return;
    }
    dragging = true;
    proc.apvts.getParameter ("gain")->beginChangeGesture();
    setPosition (e.position.x);
}
void GainView::mouseDrag (const juce::MouseEvent& e) { if (dragging) setPosition (e.position.x); }
void GainView::mouseUp (const juce::MouseEvent&) { if (dragging) proc.apvts.getParameter ("gain")->endChangeGesture(); dragging = false; }
void GainView::mouseDoubleClick (const juce::MouseEvent& e)          // genau auf die nächste Stufe
{
    if (series.steps.size() < 2 || ! track().expanded (40.0f, 30.0f).contains (e.position)) return;
    int best = 0;
    for (int i = 1; i < (int) series.steps.size(); ++i) if (std::abs (stepX (i) - e.position.x) < std::abs (stepX (best) - e.position.x)) best = i;
    setPosition (stepX (best));
}

void GainView::stepMenu (int i)
{
    juce::PopupMenu m; m.setLookAndFeel (&lnf);
    m.addSectionHeader (series.steps[(size_t) i].name);
    m.addItem (1, "Entfernen");
    const auto origin = series.steps[(size_t) i].origin;
    m.addItem (2, "Ins Fach laden", origin.isNotEmpty() && ! origin.containsChar ('|'));
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [safe = juce::Component::SafePointer<GainView> (this), i, origin] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r == 2) { if (safe->onShow) safe->onShow (origin); return; }
        auto s = safe->proc.getSeries();
        if (! juce::isPositiveAndBelow (i, (int) s.steps.size())) return;
        s.steps.erase (s.steps.begin() + i);
        safe->proc.setSeries (std::move (s));
    });
}

void GainView::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1d1814), 0, 0, juce::Colour (0xff100d0b), 0, b.getBottom(), false));
    g.fillRoundedRectangle (b, 6.0f);
    g.setColour (juce::Colours::black); g.drawRoundedRectangle (b.reduced (1.0f), 6.0f, 2.0f);

    // Verzerrung über dem Anschlag
    const auto r = plot();
    auto xFor = [&] (float db) { return r.getX() + r.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 48.0f); };
    auto yFor = [&] (float t) { return r.getBottom() - r.getHeight() * std::sqrt (juce::jlimit (0.0f, 1.0f, t / 100.0f)); };
    g.setFont (lnf.labelFontRegular (12.0f));
    for (int db = -48; db <= 0; db += 6)
    {
        g.setColour (cream.withAlpha (0.10f)); g.drawVerticalLine ((int) xFor ((float) db), r.getY(), r.getBottom());
        g.setColour (cream.withAlpha (0.5f)); g.drawText (juce::String (db) + (db == 0 ? " dB" : ""), juce::Rectangle<float> (44, 14).withCentre ({ juce::jmin (xFor ((float) db), r.getRight() - 12.0f), r.getBottom() + 9.0f }), juce::Justification::centred);
    }
    for (int t : { 0, 1, 5, 10, 25, 50, 100 })
    {
        g.setColour (cream.withAlpha (t == 0 ? 0.25f : 0.09f)); g.drawHorizontalLine ((int) yFor ((float) t), r.getX(), r.getRight());
        g.setColour (cream.withAlpha (0.5f)); g.drawText (juce::String (t) + " %", juce::Rectangle<float> (34, 14).withPosition (r.getX() - 38.0f, yFor ((float) t) - 7.0f), juce::Justification::centredRight);
    }
    if (series.isEmpty())
    {
        g.setColour (cream.withAlpha (0.75f)); g.setFont (lnf.labelFontRegular (17.0f));
        g.drawFittedText (u ("Bau dir einen echten Gain-Regler: Lade ein Profil in ein Fach und klick REIHE FINDEN,\noder nimm mit STUFE DAZU eine Gain-Stellung nach der anderen auf."), r.toNearestInt(), juce::Justification::centred, 3);
        return;
    }
    g.setColour (cream.withAlpha (0.6f)); g.setFont (lnf.labelFont (12.0f, 0.08f));
    g.drawText (u ("VERZERRUNG JE NACH ANSCHLAG"), r.reduced (8.0f, 4.0f), juce::Justification::topLeft);
    if (held > -47.5f)
    {
        g.setColour (gold.withAlpha (0.16f)); g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xFor (juce::jmax (-48.0f, level)), r.getY(), xFor (held), r.getBottom()));
        g.setColour (gold); g.fillRect (juce::Rectangle<float> (2.0f, r.getHeight()).withPosition (xFor (held) - 1.0f, r.getY()));
        const bool left = xFor (held) > r.getRight() - 110.0f;
        g.drawText ("DEIN ANSCHLAG", juce::Rectangle<float> (100, 14).withPosition (left ? xFor (held) - 106.0f : xFor (held) + 6.0f, r.getY() + 20.0f), left ? juce::Justification::centredRight : juce::Justification::centredLeft);
    }

    const int n = (int) series.steps.size();
    const float pos = juce::jlimit (0.0f, 1.0f, shown * 0.01f);
    auto colourOf = [this] (int i) { return gainColour (series.steps[(size_t) i].m.gain); };
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (r.expanded (1.0f).toNearestInt());
        auto draw = [&] (float at, juce::Colour c, float width)
        {
            juce::Path p;
            for (int i = 0; i <= 96; ++i)
            {
                const float db = -48.0f + 0.5f * (float) i, y = yFor (series.thd (at, db));
                if (i == 0) p.startNewSubPath (xFor (db), y); else p.lineTo (xFor (db), y);
            }
            g.setColour (c); g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved));
        };
        for (int i = 0; i < n; ++i) draw (n < 2 ? 0.0f : (float) i / (float) (n - 1), colourOf (i).withAlpha (0.6f), 1.4f);
        draw (pos, juce::Colour (0xfff6ead0), 2.8f);
    }

    // Strecke mit Stufen
    const auto t = track();
    const float y = t.getY() + 26.0f, cell = n > 1 ? t.getWidth() / (float) (n - 1) : 220.0f;
    for (int i = 0; i + 1 < n; ++i)
    {
        g.setGradientFill (juce::ColourGradient (colourOf (i), stepX (i), y, colourOf (i + 1), stepX (i + 1), y, false));
        g.fillRect (juce::Rectangle<float> (stepX (i), y - 2.0f, cell, 4.0f));
        if (rough[(size_t) i])
        {
            g.setColour (juce::Colour (0xffe8a04a)); g.setFont (lnf.labelFontRegular (11.5f));
            g.drawText (u ("großer Sprung"), juce::Rectangle<float> (cell - 30.0f, 13.0f).withCentre ({ stepX (i) + cell * 0.5f, y - 14.0f }), juce::Justification::centred);
        }
    }
    for (int i = 0; i < n; ++i)
    {
        const float x = stepX (i);
        g.setColour (juce::Colour (0xff15110e)); g.fillEllipse (juce::Rectangle<float> (16, 16).withCentre ({ x, y }));
        g.setColour (colourOf (i)); g.drawEllipse (juce::Rectangle<float> (15, 15).withCentre ({ x, y }), 2.4f);
        g.setColour (cream.withAlpha (0.85f)); g.setFont (lnf.labelFontRegular (13.0f));
        const float w = juce::jmin (cell - 8.0f, 170.0f);
        g.drawFittedText (names[i], juce::Rectangle<float> (w, 16.0f).withCentre ({ x, y + 25.0f }).toNearestInt(), juce::Justification::centred, 1, 0.75f);
        g.setColour (cream.withAlpha (0.5f)); g.setFont (lnf.labelFontRegular (11.5f));
        g.drawText (juce::String (gainName (series.steps[(size_t) i].m.gain)) + " " + juce::String (juce::roundToInt (series.steps[(size_t) i].m.gain)), juce::Rectangle<float> (w, 14.0f).withCentre ({ x, y + 40.0f }), juce::Justification::centred);
    }
    if (n < 2) return;

    // Drehknopf wie am Amp; er dreht sich beim Schieben mit
    const float kx = t.getX() + t.getWidth() * pos, rad = 15.0f, a = juce::MathConstants<float>::pi * (-0.8f + 1.6f * pos);
    g.setColour (juce::Colours::black.withAlpha (0.45f)); g.fillEllipse (juce::Rectangle<float> (2 * rad + 2, 2 * rad + 2).withCentre ({ kx + 2.0f, y + 3.0f }));
    juce::Path edge;
    for (int i = 0; i < 48; ++i)
    {
        const float w = juce::MathConstants<float>::twoPi * (float) i / 48.0f + a, q = rad - (i % 4 < 2 ? 0.0f : 1.3f);
        const juce::Point<float> pt (kx + q * std::sin (w), y - q * std::cos (w));
        if (i == 0) edge.startNewSubPath (pt); else edge.lineTo (pt);
    }
    edge.closeSubPath();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4a423a), kx - rad, y - rad, juce::Colour (0xff17130f), kx + rad, y + rad, false));
    g.fillPath (edge);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe6cf93), kx - 8.0f, y - 8.0f, juce::Colour (0xff9a7736), kx + 8.0f, y + 8.0f, false));
    g.fillEllipse (juce::Rectangle<float> (18, 18).withCentre ({ kx, y }));
    g.setColour (juce::Colour (0xfffdf6e4));
    g.drawLine (kx + 5.0f * std::sin (a), y - 5.0f * std::cos (a), kx + rad * std::sin (a), y - rad * std::cos (a), 2.6f);
}
} // namespace kompass
