#include "PluginEditor.h"

using namespace vintage;
namespace kompass
{
static juce::String hz (double f) { return f >= 1000 ? juce::String (f / 1000.0, f >= 10000 ? 1 : 2).replaceCharacter ('.', ',') + " kHz" : juce::String (juce::roundToInt (f)) + " Hz"; }

juce::Colour gainColour (float gain)
{
    static const std::pair<float, juce::Colour> stops[] = { { 0.0f, juce::Colour (0xff8cc4ec) }, { 30.0f, juce::Colour (0xff9bd67a) }, { 60.0f, juce::Colour (0xffe9c25a) },
                                                            { 82.0f, juce::Colour (0xffe9904a) }, { 100.0f, juce::Colour (0xffe8483a) } };
    for (int i = 1; i < 5; ++i)
        if (gain <= stops[i].first || i == 4)
            return stops[i - 1].second.interpolatedWith (stops[i].second, juce::jlimit (0.0f, 1.0f, (gain - stops[i - 1].first) / (stops[i].first - stops[i - 1].first)));
    return stops[4].second;
}

void Display::setEntries (std::vector<EntryPtr> e)
{
    entries.clear();
    for (auto& p : e) if (p->measured) entries.push_back (p);
    // Breite an die Sammlung anpassen; einzelne Ausreißer (2 %) landen am Rand
    if (! entries.empty())
    {
        std::vector<float> x;
        for (auto& p : entries) x.push_back (p->m.bright);
        std::sort (x.begin(), x.end());
        minX = x[(size_t) ((double) (x.size() - 1) * 0.02)];
        maxX = x[(size_t) ((double) (x.size() - 1) * 0.98)];
        const float pad = juce::jmax (1.0f, (maxX - minX) * 0.08f);
        minX -= pad; maxX += pad;
    }
    repaint();
}

void Display::setInputLevel (float db, bool)
{
    const float before2 = level, h = held;
    level = juce::jmax (db, level - 1.2f);
    held = juce::jmax (db, held - 0.12f);
    if (mode == drive && (std::abs (before2 - level) > 0.05f || std::abs (h - held) > 0.05f) && held > -60.0f) repaint();
}

float Display::gainPosition (float gain)
{
    const float edge[] = { 0.0f, 22.0f, 45.0f, 76.0f, 88.0f, 100.0f };
    for (int i = 0; i < 5; ++i)
        if (gain <= edge[i + 1] || i == 4)
            return ((float) i + juce::jlimit (0.0f, 1.0f, (gain - edge[i]) / (edge[i + 1] - edge[i]))) / 5.0f;
    return 1.0f;
}

juce::Point<float> Display::dotPosition (const Measurement& m) const
{
    const auto r = plot();
    return { r.getX() + r.getWidth() * juce::jlimit (0.0f, 1.0f, (m.bright - minX) / (maxX - minX)),
             r.getBottom() - r.getHeight() * (0.02f + 0.96f * gainPosition (m.gain)) };
}

juce::Point<float> Display::handlePosition (int h) const
{
    if (h >= 4)                                                     // am Rand ganz sichtbar bleiben
        return { juce::jlimit (xFor (20.0f) + 13.0f, xFor (20000.0f) - 13.0f, xFor (proc.value (KompassAudioProcessor::cutId (before, h == 4)))), yFor (-12.0f) };
    return { xFor (proc.value (KompassAudioProcessor::bandId (before, h, "freq"))),
             yFor (proc.value (KompassAudioProcessor::bandId (before, h, "gain"))) };
}

int Display::handleAt (juce::Point<float> p) const
{
    int best = -1; float bd = 14.0f;
    if (mode == curve && editOn())
        for (int h = 0; h < numHandles; ++h)
            if (const float d = p.getDistanceFrom (handlePosition (h)); d < bd) { bd = d; best = h; }
    return best;
}

EntryPtr Display::dotAt (juce::Point<float> p) const
{
    EntryPtr best; float bd = 12.0f;
    for (auto& e : entries)
        if (const float d = p.getDistanceFrom (dotPosition (e->m)); d < bd) { bd = d; best = e; }
    return best;
}

std::vector<juce::RangedAudioParameter*> Display::dragParams (int h) const
{
    if (h == 4) return { param (KompassAudioProcessor::cutId (before, true)) };
    if (h == 5) return { param (KompassAudioProcessor::cutId (before, false)) };
    return { param (KompassAudioProcessor::bandId (before, h, "freq")), param (KompassAudioProcessor::bandId (before, h, "gain")) };
}

//==============================================================================
void Display::mouseMove (const juce::MouseEvent& e)
{
    const int h = handleAt (e.position);
    const auto d = mode == map ? dotAt (e.position) : nullptr;
    if (h != hoverHandle || d != hoverDot) { hoverHandle = h; hoverDot = d; repaint(); }
    setMouseCursor (h >= 4 ? juce::MouseCursor::LeftRightResizeCursor
                    : h >= 0 ? juce::MouseCursor::UpDownLeftRightResizeCursor
                    : d != nullptr ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void Display::mouseExit (const juce::MouseEvent&) { hoverHandle = -1; hoverDot = nullptr; repaint(); }

void Display::mouseDown (const juce::MouseEvent& e)
{
    if (mode == map)
    {
        if (auto d = dotAt (e.position); d != nullptr && onPick) onPick (d);
        return;
    }
    dragHandle = handleAt (e.position);
    if (dragHandle >= 0) for (auto* p : dragParams (dragHandle)) p->beginChangeGesture();
}

void Display::mouseDrag (const juce::MouseEvent& e)
{
    if (dragHandle < 0) return;
    const auto ps = dragParams (dragHandle);
    setParam (ps[0], (float) freqAt (e.position.x));
    if (ps.size() > 1) setParam (ps[1], juce::jlimit (-12.0f, 12.0f, dbAt (e.position.y)));
    repaint();
}

void Display::mouseUp (const juce::MouseEvent&)
{
    if (dragHandle >= 0) for (auto* p : dragParams (dragHandle)) p->endChangeGesture();
    dragHandle = -1;
}

void Display::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int h = handleAt (e.position);
    if (h < 0) return;
    auto ps = dragParams (h);
    if (h < 4) ps.push_back (param (KompassAudioProcessor::bandId (before, h, "q")));
    for (auto* p : ps)
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getDefaultValue());
        p->endChangeGesture();
    }
    repaint();
}

void Display::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int h = handleAt (e.position);
    if (h < 0 || h > 3) return;
    auto* p = param (KompassAudioProcessor::bandId (before, h, "q"));
    p->beginChangeGesture();
    p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->getValue() + w.deltaY * 0.3f));
    p->endChangeGesture();
    repaint();
}

//==============================================================================
juce::Path Display::curvePath (const irtools::Curve& c) const
{
    juce::Path p;
    for (int i = 0; i < irtools::numPoints; ++i)
    {
        const float x = xFor (irtools::pointFreq (i)), y = yFor (juce::jlimit (bottomDb - 20.0f, topDb + 6.0f, c[(size_t) i]));
        if (irtools::pointFreq (i) > 16000.0) break;               // darüber sagt die Messung nichts Verlässliches
        if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
    }
    return p;
}

void Display::paintCurve (juce::Graphics& g)
{
    const auto r = plot();
    g.setFont (lnf.labelFontRegular (12.0f));
    for (double f : { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
    {
        const float x = xFor (f);
        g.setColour (cream.withAlpha (0.10f));
        g.drawVerticalLine ((int) x, r.getY(), r.getBottom());
        g.setColour (cream.withAlpha (0.55f));
        g.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f),
                    juce::Rectangle<float> (40, 14).withCentre ({ juce::jmin (x, r.getRight() - 8.0f), r.getBottom() + 11.0f }), juce::Justification::centred);
    }
    for (int db = 12; db >= -36; db -= 12)
    {
        g.setColour (cream.withAlpha (db == 0 ? 0.28f : 0.10f));
        g.drawHorizontalLine ((int) yFor ((float) db), r.getX(), r.getRight());
        g.setColour (cream.withAlpha (0.55f));
        g.drawText ((db > 0 ? "+" : "") + juce::String (db), juce::Rectangle<float> (30, 14).withPosition (r.getX() - 35.0f, yFor ((float) db) - 7.0f), juce::Justification::centredRight);
    }

    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (r.expanded (1.0f).toNearestInt());
    const bool two = view.slot[0].loaded && view.slot[1].loaded;
    if (view.any)
    {
        auto p = curvePath (view.curve), fill = p;
        fill.lineTo (fill.getCurrentPosition().x, r.getBottom() + 80.0f); fill.lineTo (r.getX(), r.getBottom() + 80.0f); fill.closeSubPath();
        g.setGradientFill (juce::ColourGradient (colourMix.withAlpha (0.20f), 0, r.getY(), colourMix.withAlpha (0.02f), 0, r.getBottom(), false));
        g.fillPath (fill);
        for (int s = 0; s < 2; ++s)
            if (view.slot[(size_t) s].loaded)
            {
                g.setColour ((s == 0 ? colourA : colourB).withAlpha (two ? 0.85f : 0.7f));
                g.strokePath (curvePath (view.slot[(size_t) s].m.loud), juce::PathStrokeType (1.5f));
                // Leises Spiel gestrichelt: Wo die Kurven auseinanderlaufen, ändert der Amp mit dem Anschlag seinen Klang
                juce::Path dots;
                const float dash[] = { 2.0f, 3.5f };
                juce::PathStrokeType (1.3f).createDashedStroke (dots, curvePath (view.slot[(size_t) s].m.soft), dash, 2);
                g.setColour ((s == 0 ? colourA : colourB).withAlpha (0.6f));
                g.fillPath (dots);
            }
        g.setColour (colourMix);
        g.strokePath (p, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved));
    }
    if (preview != nullptr && preview->measured)
    {
        g.setColour (colourHover);
        juce::Path dashed;
        const float dash[] = { 5.0f, 4.0f };
        juce::PathStrokeType (1.6f).createDashedStroke (dashed, curvePath (preview->m.loud), dash, 2);
        g.fillPath (dashed);
    }

    if (editOn())
    {
        // Kurve der Bearbeitung um die 0-dB-Linie
        const auto filters = proc.editFilters (before, 48000.0);
        irtools::Curve c {};
        for (auto& f : filters)
        {
            eq::BandCoeffs bc; bc.stage[0] = f; bc.numStages = 1;
            for (int i = 0; i < irtools::numPoints; ++i)
                c[(size_t) i] += (float) eq::magnitudeDb (bc, juce::jmin (irtools::pointFreq (i), 48000.0 * 0.49), 48000.0);
        }
        g.setColour (gold.withAlpha (0.9f));
        g.strokePath (curvePath (c), juce::PathStrokeType (1.3f));

        const char* labels[] = { "1", "2", "3", "4", "LC", "HC" };
        for (int h = 0; h < numHandles; ++h)
        {
            const auto pos = handlePosition (h);
            const bool hot = h == hoverHandle || h == dragHandle;
            const auto dot = juce::Rectangle<float> (hot ? 24.0f : 20.0f, hot ? 24.0f : 20.0f).withCentre (pos);
            g.setColour (hot ? gold.brighter (0.4f) : gold);
            g.fillEllipse (dot);
            g.setColour (juce::Colour (0xff1a1410));
            g.drawEllipse (dot, 1.2f);
            g.setFont (lnf.labelFont (h < 4 ? 13.0f : 11.0f, 0.0f));
            g.drawText (labels[h], dot, juce::Justification::centred);
        }
        if (const int h = dragHandle >= 0 ? dragHandle : hoverHandle; h >= 0 && h < numHandles)
        {
            juce::String t;
            if (h == 4) t = "Low Cut  " + hz (proc.value (KompassAudioProcessor::cutId (before, true)));
            else if (h == 5) t = "High Cut  " + hz (proc.value (KompassAudioProcessor::cutId (before, false)));
            else
                for (auto* w : { "freq", "gain", "q" })
                    t << (t.isEmpty() ? "" : "   ") << (w[0] == 'q' ? "Q " : "") << param (KompassAudioProcessor::bandId (before, h, w))->getCurrentValueAsText();
            g.setFont (lnf.labelFont (14.0f, 0.02f));
            const auto pos = handlePosition (h);
            auto box = juce::Rectangle<float> (190, 22).withCentre ({ pos.x, pos.y - 28.0f });
            box.setX (juce::jlimit (r.getX(), r.getRight() - box.getWidth(), box.getX()));
            if (box.getY() < r.getY()) box.setY (pos.y + 18.0f);
            g.setColour (juce::Colour (0xf0110e0c)); g.fillRoundedRectangle (box, 4.0f);
            g.setColour (gold); g.drawText (t, box, juce::Justification::centred);
        }
    }
}

void Display::paintDrive (juce::Graphics& g)
{
    const auto r = plot(), top = thdArea(), low = outArea();
    auto yThd = [&] (float t) { return top.getBottom() - top.getHeight() * std::sqrt (juce::jlimit (0.0f, 1.0f, t / 100.0f)); };
    auto yOut = [&] (float db) { return low.getBottom() - low.getHeight() * juce::jlimit (-0.05f, 1.05f, (db + 60.0f) / 66.0f); };

    g.setFont (lnf.labelFontRegular (12.0f));
    for (int db = -48; db <= 0; db += 6)
    {
        const float x = xForLevel ((float) db);
        g.setColour (cream.withAlpha (0.10f));
        g.drawVerticalLine ((int) x, top.getY(), top.getBottom()); g.drawVerticalLine ((int) x, low.getY(), low.getBottom());
        g.setColour (cream.withAlpha (0.55f));
        g.drawText (juce::String (db) + (db == 0 ? " dB" : ""), juce::Rectangle<float> (44, 14).withCentre ({ juce::jmin (x, r.getRight() - 12.0f), r.getBottom() + 11.0f }), juce::Justification::centred);
    }
    for (int t : { 0, 1, 5, 10, 25, 50, 100 })
    {
        g.setColour (cream.withAlpha (t == 0 ? 0.28f : 0.10f)); g.drawHorizontalLine ((int) yThd ((float) t), top.getX(), top.getRight());
        g.setColour (cream.withAlpha (0.55f));
        g.drawText (juce::String (t) + " %", juce::Rectangle<float> (34, 14).withPosition (r.getX() - 38.0f, yThd ((float) t) - 7.0f), juce::Justification::centredRight);
    }
    for (int db : { 0, -20, -40 })
    {
        g.setColour (cream.withAlpha (0.10f)); g.drawHorizontalLine ((int) yOut ((float) db), low.getX(), low.getRight());
        g.setColour (cream.withAlpha (0.55f));
        g.drawText (juce::String (db), juce::Rectangle<float> (30, 14).withPosition (r.getX() - 35.0f, yOut ((float) db) - 7.0f), juce::Justification::centredRight);
    }
    g.setColour (cream.withAlpha (0.6f)); g.setFont (lnf.labelFont (12.0f, 0.08f));
    g.drawText ("VERZERRUNG", top.reduced (8.0f, 4.0f), juce::Justification::topLeft);
    g.drawText (juce::String::fromUTF8 ("LAUTSTÄRKE AM AUSGANG"), low.reduced (8.0f, 4.0f), juce::Justification::topLeft);

    // Eigener Pegel: hier spielst du gerade
    if (held > -47.5f)
    {
        g.setColour (gold.withAlpha (0.16f));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xForLevel (juce::jmax (-48.0f, level)), r.getY(), xForLevel (held), r.getBottom()));
        g.setColour (gold); g.fillRect (juce::Rectangle<float> (2.0f, r.getHeight()).withPosition (xForLevel (held) - 1.0f, r.getY()));
        g.setFont (lnf.labelFont (12.0f, 0.06f));
        const bool left = xForLevel (held) > r.getRight() - 110.0f;
        g.drawText ("DEIN ANSCHLAG", juce::Rectangle<float> (100, 14).withPosition (left ? xForLevel (held) - 106.0f : xForLevel (held) + 6.0f, top.getY() + 4.0f), left ? juce::Justification::centredRight : juce::Justification::centredLeft);
    }

    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (r.expanded (1.0f).toNearestInt());
    auto draw = [&] (const Measurement& m, juce::Colour c, bool dashed)
    {
        const float norm = proc.value ("normalize") > 0.5f ? -18.0f - m.lufs : 0.0f;
        juce::Path a, b;
        for (int i = 0; i < numLevels; ++i)
        {
            const float x = xForLevel (levelDb (i)), y1 = yThd (m.thd[(size_t) i]), y2 = yOut (m.out[(size_t) i] + norm);
            if (i == 0) { a.startNewSubPath (x, y1); b.startNewSubPath (x, y2); } else { a.lineTo (x, y1); b.lineTo (x, y2); }
        }
        g.setColour (c);
        const juce::PathStrokeType st (dashed ? 1.6f : 2.4f, juce::PathStrokeType::curved);
        if (dashed) { const float d[] = { 5.0f, 4.0f }; juce::Path q; st.createDashedStroke (q, a, d, 2); g.fillPath (q); st.createDashedStroke (q, b, d, 2); g.fillPath (q); }
        else { g.strokePath (a, st); g.strokePath (b, st); }
    };
    for (int s = 0; s < 2; ++s)
        if (view.slot[(size_t) s].loaded) draw (view.slot[(size_t) s].m, s == 0 ? colourA : colourB, false);
    if (preview != nullptr && preview->measured) draw (preview->m, colourHover, true);
}

void Display::paintMap (juce::Graphics& g)
{
    const auto r = plot();
    static const char* const zones[] = { "Clean", "Angezerrt", "Crunch", "Lead", "High-Gain" };
    for (int i = 0; i < 5; ++i)
    {
        const auto z = juce::Rectangle<float> (r.getX(), r.getBottom() - r.getHeight() * (float) (i + 1) / 5.0f, r.getWidth(), r.getHeight() / 5.0f);
        const float mid[] = { 0.0f, 32.0f, 60.0f, 82.0f, 100.0f };
        g.setColour (gainColour (mid[i]).withAlpha (i % 2 == 0 ? 0.075f : 0.04f)); g.fillRect (z);
        g.setColour (gainColour (mid[i]).withAlpha (0.7f)); g.setFont (lnf.labelFont (13.0f, 0.08f));
        g.drawText (zones[i], z.reduced (8.0f, 4.0f), juce::Justification::topLeft);
    }
    g.setColour (cream.withAlpha (0.08f));
    for (int i = 0; i <= 4; ++i) g.drawVerticalLine ((int) (r.getX() + r.getWidth() * (float) i / 4.0f), r.getY(), r.getBottom());
    g.setFont (lnf.labelFont (13.0f, 0.08f));
    g.setColour (cream.withAlpha (0.6f));
    const auto foot = juce::Rectangle<float> (r.getX(), r.getBottom() + 3.0f, r.getWidth(), 16.0f);
    g.drawText ("dunkel", foot, juce::Justification::centredLeft);
    g.drawText ("hell", foot, juce::Justification::centredRight);

    if (entries.empty())
    {
        g.setFont (lnf.labelFontRegular (16.0f));
        g.drawText (juce::String::fromUTF8 ("Hier erscheint jedes Profil deiner Sammlung als Punkt. Wähle links einen Ordner."), r, juce::Justification::centred);
        return;
    }
    for (auto& e : entries)
    {
        const bool fav = Library::isFavourite (e->file);
        const auto pos = dotPosition (e->m);
        const float d = fav ? 9.0f : 7.0f;
        g.setColour (gainColour (e->m.gain).withAlpha (fav ? 1.0f : 0.75f));
        // Kreis = Amp ohne Box, Quadrat = Box steckt schon im Profil
        const auto dot = juce::Rectangle<float> (d, d).withCentre (pos);
        if (e->m.cab > 0.5f) g.fillRect (dot); else g.fillEllipse (dot);
        if (fav) { g.setColour (logo); g.drawEllipse (juce::Rectangle<float> (d + 4.0f, d + 4.0f).withCentre (pos), 1.3f); }
    }
    auto label = [&] (juce::Point<float> p, const juce::String& t, juce::Colour c, float ring)
    {
        g.setColour (c);
        g.drawEllipse (juce::Rectangle<float> (ring, ring).withCentre (p), 2.2f);
        const auto f = lnf.labelFont (14.0f, 0.0f);
        g.setFont (f);
        const float w = (float) juce::GlyphArrangement::getStringWidthInt (f, t) + 14.0f;
        auto box = juce::Rectangle<float> (w, 20.0f).withPosition (p.x + ring * 0.6f + 3.0f, p.y - 10.0f);
        if (box.getRight() > r.getRight()) box.setX (p.x - ring * 0.6f - 3.0f - w);
        g.setColour (juce::Colour (0xe0110e0c)); g.fillRoundedRectangle (box, 4.0f);
        g.setColour (c); g.drawText (t, box, juce::Justification::centred);
    };
    for (int s = 0; s < 2; ++s)
        if (const auto& si = view.slot[(size_t) s]; si.loaded)
            label (dotPosition (si.m), juce::String (s == 0 ? "A  " : "B  ") + si.name, s == 0 ? colourA : colourB, 16.0f + 5.0f * (float) s);
    if (const auto h = hoverDot != nullptr ? hoverDot : preview; h != nullptr && h->measured)
        label (dotPosition (h->m), h->name, colourHover, 13.0f);
}

void Display::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1d1814), 0, 0, juce::Colour (0xff100d0b), 0, b.getBottom(), false));
    g.fillRoundedRectangle (b, 6.0f);
    g.setColour (juce::Colours::black);
    g.drawRoundedRectangle (b.reduced (1.0f), 6.0f, 2.0f);
    if (mode == curve) paintCurve (g); else if (mode == drive) paintDrive (g); else paintMap (g);
    if (mode != map && ! view.any && preview == nullptr)
    {
        g.setColour (cream.withAlpha (0.7f));
        g.setFont (lnf.labelFontRegular (17.0f));
        g.drawText (juce::String::fromUTF8 ("Noch kein Profil geladen. Wähle links eines aus oder zieh eine Datei hierher."), plot().withTrimmedTop (60.0f), juce::Justification::centredTop);
    }
}
} // namespace kompass
