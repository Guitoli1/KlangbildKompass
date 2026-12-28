#include "PluginEditor.h"

using namespace vintage;
using kompass::EntryPtr;

namespace
{
juce::String u (const char* s) { return juce::String::fromUTF8 (s); }
enum Sort { byName = 1, cleanFirst, gainFirst, darkFirst, brightFirst, dynamicFirst, likeA };
}

KompassAudioProcessorEditor::KompassAudioProcessorEditor (KompassAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p), display (p, lnf)
{
    setLookAndFeel (&lnf);

    setupButton (folderBtn, "Ordner", [this] { chooseFolder(); });
    folderBtn.setTooltip (u ("Ordner mit deinen NAM-Profilen wählen, Unterordner werden mitgelesen"));
    setupButton (tidyBtn, "", [this] { tidy.open(); });
    tidyBtn.setButtonText (u ("AUFRÄUMEN"));
    tidyBtn.setTooltip (u ("Doppelte und fast gleiche Profile finden und ausblenden"));
    setupButton (favBtn, "Favoriten", [this] { favBtn.setToggleState (! favBtn.getToggleState(), juce::dontSendNotification); updateRows(); });
    setupButton (prevBtn, "Vorige", [this] { step (-1); });
    setupButton (nextBtn, "", [this] { step (1); });
    nextBtn.setButtonText (u ("NÄCHSTE"));
    setupButton (loopBtn, "", [this] { proc.setLoop (! proc.isLooping()); updateLoopButton(); });
    loopBtn.setTooltip (u ("Spielt deine letzten Takte in Schleife, damit du beim Vergleichen die Hände frei hast"));
    setupButton (sideBtn, "", [this] { setSide (! before); });
    sideBtn.setTooltip (u ("Die EQ-Punkte wirken vor dem Amp (formt die Zerre) oder dahinter (formt den Klang)"));
    setupButton (resetBtn, "", [this] { resetEdits(); });
    resetBtn.setButtonText (u ("ZURÜCKSETZEN"));
    resetBtn.setTooltip (u ("Beide EQs auf neutral stellen"));

    const char* modes[] = { "Kurve", "Zerre", "Karte" };
    for (int i = 0; i < 3; ++i)
        setupButton (modeBtns[(size_t) i], modes[i], [this, i] { setMode ((kompass::Display::Mode) i); });
    for (int s = 0; s < 2; ++s)
        setupButton (clearBtns[(size_t) s], "Leeren", [this, s] { proc.clearProfile (s); refresh(); });

    search.setTextToShowWhenEmpty (u ("Suchen …"), cream.withAlpha (0.45f));
    search.setFont (lnf.labelFontRegular (16.0f));
    search.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff1d1814));
    search.setColour (juce::TextEditor::textColourId, cream);
    search.setColour (juce::TextEditor::outlineColourId, juce::Colours::black);
    search.setColour (juce::TextEditor::focusedOutlineColourId, gold);
    search.setColour (juce::CaretComponent::caretColourId, gold);
    search.setIndents (8, 6);
    search.onTextChange = [this] { updateRows(); };
    search.onEscapeKey = [this] { search.clear(); updateRows(); };
    addAndMakeVisible (search);

    sortBox.addItem ("Name", byName);
    sortBox.addItem ("Clean zuerst", cleanFirst);
    sortBox.addItem ("High-Gain zuerst", gainFirst);
    sortBox.addItem (u ("Dunkel zuerst"), darkFirst);
    sortBox.addItem ("Hell zuerst", brightFirst);
    sortBox.addItem ("Dynamisch zuerst", dynamicFirst);
    sortBox.addItem (u ("Ähnlich wie A"), likeA);
    sortBox.setSelectedId (byName, juce::dontSendNotification);
    sortBox.onChange = [this] { updateRows(); list.scrollToEnsureRowIsOnscreen (0); };
    addAndMakeVisible (sortBox);

    list.setRowHeight (42);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff15110e));
    list.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, gold.withAlpha (0.7f));
    list.addMouseListener (this, true);
    addAndMakeVisible (list);

    display.onPick = [this] (EntryPtr e) { pick (e); };
    addAndMakeVisible (display);
    tidy.hidden = &kompass::hidden();
    tidy.getItems = [this]
    {
        tidyList.clear();
        std::vector<kb::TidyItem> list;
        for (auto& e : all)
        {
            if (! e->measured || ! e->file.existsAsFile()) continue;
            tidyList.push_back (e);
            kb::TidyItem t;
            t.file = e->file; t.name = e->name; t.info = e->kind() + (e->folder.isNotEmpty() ? u (" · ") + e->folder : juce::String());
            t.curve = e->m.loud; t.bright = e->m.bright; t.colour = kompass::gainColour (e->m.gain); t.favourite = kompass::Library::isFavourite (e->file);
            list.push_back (std::move (t));
        }
        return list;
    };
    tidy.getDistance = [this] { return [l = tidyList] (int a, int b) { return kompass::distance (l[(size_t) a]->m, l[(size_t) b]->m); }; };
    tidy.onAudition = [this] (const juce::File& f) { proc.loadProfile (target, f); };
    tidy.onChanged = [this] { updateRows(); };
    addChildComponent (tidy);
    kompass::hidden().reload();

    addKnob ("in", "EINGANG");
    addKnob ("gate", "NOISE GATE");
    addKnob ("blend", "A / B");
    knobs.back()->slider.getProperties().set ("abScale", true);
    addKnob ("lowcut", "LOW CUT");
    addKnob ("highcut", "HIGH CUT");
    addKnob ("out", "AUSGANG");
    setupSwitch (editSwitch, "edit", "AN", "AUS");
    setupSwitch (normSwitch, "normalize", "GLEICH", "ORIGINAL");
    setupSwitch (phaseSwitch, "phase_b", "GEDREHT", "NORMAL");

    addAndMakeVisible (vuLeft);
    addAndMakeVisible (vuRight);
    setTarget (0);
    setMode (kompass::Display::curve);
    setSide ((bool) proc.apvts.state.getProperty ("eqVorAmp", false));
    updateLoopButton();

    if (proc.library.getRoot() == juce::File())
        if (const juce::File f (kompass::Library::settings().getValue ("ordner")); f.isDirectory())
            proc.library.scan (f);

    setSize (1200, 800);
    refresh();
    startTimerHz (60);
}

KompassAudioProcessorEditor::~KompassAudioProcessorEditor()
{
    stopTimer();
    list.removeMouseListener (this);
    setLookAndFeel (nullptr);
}

void KompassAudioProcessorEditor::addKnob (const juce::String& id, const juce::String& name)
{
    auto k = std::make_unique<Knob>();
    k->name = name;
    k->slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    k->slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    k->slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f, juce::MathConstants<float>::pi * 2.8f, true);
    k->slider.setMouseDragSensitivity (220);
    addAndMakeVisible (k->slider);
    k->attachment = std::make_unique<SliderAttachment> (proc.apvts, id, k->slider);
    if (auto* rp = proc.apvts.getParameter (id))
        k->slider.setDoubleClickReturnValue (true, rp->convertFrom0to1 (rp->getDefaultValue()));
    k->slider.onValueChange = [this] { display.repaint(); };
    knobs.push_back (std::move (k));
}

void KompassAudioProcessorEditor::setupSwitch (juce::ToggleButton& b, const juce::String& id, const juce::String& on, const juce::String& off)
{
    b.setButtonText ("x");
    b.getProperties().set ("onText", on);
    b.getProperties().set ("offText", off);
    b.getProperties().set ("lamp", (int) lampAmber.getARGB());
    addAndMakeVisible (b);
    attachments.push_back (std::make_unique<ButtonAttachment> (proc.apvts, id, b));
}

void KompassAudioProcessorEditor::setupButton (juce::TextButton& b, const juce::String& text, std::function<void()> f)
{
    b.setButtonText (text);
    b.getProperties().set ("noLamp", true);
    b.setColour (juce::TextButton::buttonOnColourId, gold);
    b.onClick = std::move (f);
    addAndMakeVisible (b);
}

void KompassAudioProcessorEditor::setMode (kompass::Display::Mode m)
{
    display.setMode (m);
    for (int i = 0; i < 3; ++i) modeBtns[(size_t) i].setToggleState (i == (int) m, juce::dontSendNotification);
    repaint();
}

void KompassAudioProcessorEditor::setTarget (int s) { target = s; repaint(); list.repaint(); }

//==============================================================================
void KompassAudioProcessorEditor::chooseFolder()
{
    auto start = proc.library.getRoot();
    if (! start.isDirectory()) start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    chooser = std::make_unique<juce::FileChooser> (u ("Ordner mit deinen NAM-Profilen wählen"), start);
    juce::Component::SafePointer<KompassAudioProcessorEditor> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [safe] (const juce::FileChooser& fc) { if (safe != nullptr && fc.getResult().isDirectory()) safe->setFolder (fc.getResult()); });
}

void KompassAudioProcessorEditor::setFolder (const juce::File& f)
{
    kompass::Library::settings().setValue ("ordner", f.getFullPathName());
    kompass::Library::settings().saveIfNeeded();
    proc.library.scan (f);
}

void KompassAudioProcessorEditor::updateLoopButton()
{
    const bool on = proc.isLooping();
    loopBtn.setButtonText (on ? u ("STOPP") : u ("HÖRPROBE"));
    loopBtn.setToggleState (on, juce::dontSendNotification);
    if (on) { status = proc.loopIsOwnPlaying() ? u ("Hörprobe mit deinen letzten Takten") : u ("Hörprobe mit Testgitarre – spiel ein paar Takte, dann nimmt sie dich"); statusTicks = 300; }
    repaint (infoArea);
}

void KompassAudioProcessorEditor::setSide (bool b)
{
    before = b;
    sideBtn.setButtonText (b ? "EQ VOR AMP" : "EQ HINTER AMP");
    proc.apvts.state.setProperty ("eqVorAmp", b, nullptr);
    display.setBefore (b);
}

void KompassAudioProcessorEditor::rowMenu (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size())) return;
    juce::PopupMenu m; m.setLookAndFeel (&lnf);
    m.addItem (1, "In Fach A laden"); m.addItem (2, "In Fach B laden"); m.addSeparator();
    m.addItem (3, "Im Finder zeigen");
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [safe = juce::Component::SafePointer<KompassAudioProcessorEditor> (this), e = rows[(size_t) row]] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1 || r == 2) { if (safe->proc.loadProfile (r - 1, e->file)) kompass::rememberAmp (e->file); }
        if (r == 3) e->file.revealToUser();
    });
}

void KompassAudioProcessorEditor::resetEdits()
{
    juce::StringArray ids;
    for (bool side : { true, false })
    {
        ids.add (KompassAudioProcessor::cutId (side, true)); ids.add (KompassAudioProcessor::cutId (side, false));
        for (int b = 0; b < KompassAudioProcessor::numBands; ++b)
            for (auto* w : { "freq", "gain", "q" }) ids.add (KompassAudioProcessor::bandId (side, b, w));
    }
    for (auto& id : ids)
    {
        auto* p = proc.apvts.getParameter (id);
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getDefaultValue());
        p->endChangeGesture();
    }
    display.repaint();
}

//==============================================================================
void KompassAudioProcessorEditor::updateRows()
{
    hiddenCount = 0;
    const auto words = juce::StringArray::fromTokens (search.getText().trim(), true);
    rows.clear();
    for (auto& e : all)
    {
        if (kompass::hidden().has (e->file)) { ++hiddenCount; continue; }
        if (favBtn.getToggleState() && ! kompass::Library::isFavourite (e->file)) continue;
        const auto hay = e->folder + " " + e->name + " " + e->gear + " " + (e->measured ? e->kind() : juce::String());
        bool ok = true;
        for (auto& w : words) ok = ok && hay.containsIgnoreCase (w.unquoted());
        if (ok) rows.push_back (e);
    }
    auto sortBy = [this] (auto key) { std::stable_sort (rows.begin(), rows.end(), [&] (const EntryPtr& a, const EntryPtr& b) { return key (*a) < key (*b); }); };
    std::sort (rows.begin(), rows.end(), [] (const EntryPtr& a, const EntryPtr& b)
               { const int c = a->name.compareNatural (b->name); return c != 0 ? c < 0 : a->file.getFullPathName() < b->file.getFullPathName(); });
    switch (sortBox.getSelectedId())
    {
        case cleanFirst:   sortBy ([] (const kompass::Entry& e) { return e.measured ? e.m.gain : 1.0e6f; }); break;
        case gainFirst:    sortBy ([] (const kompass::Entry& e) { return e.measured ? -e.m.gain : 1.0e6f; }); break;
        case darkFirst:    sortBy ([] (const kompass::Entry& e) { return e.measured ? e.m.bright : 1.0e6f; }); break;
        case brightFirst:  sortBy ([] (const kompass::Entry& e) { return e.measured ? -e.m.bright : 1.0e6f; }); break;
        case dynamicFirst: sortBy ([] (const kompass::Entry& e) { return e.measured ? -e.m.dynamics : 1.0e6f; }); break;
        case likeA:        if (view.slot[0].loaded) sortBy ([this] (const kompass::Entry& e) { return e.measured ? kompass::distance (e.m, view.slot[0].m) : 1.0e6f; }); break;
        default: break;
    }
    list.updateContent();
    list.repaint();
    display.setEntries (rows);
    repaint();
}

void KompassAudioProcessorEditor::pick (int row) { if (juce::isPositiveAndBelow (row, (int) rows.size())) pick (rows[(size_t) row]); }
void KompassAudioProcessorEditor::pick (EntryPtr e) { if (proc.loadProfile (target, e->file)) kompass::rememberAmp (e->file); }

void KompassAudioProcessorEditor::step (int delta)
{
    if (rows.empty()) return;
    int cur = delta > 0 ? -1 : (int) rows.size();
    for (size_t i = 0; i < rows.size(); ++i)
        if (view.slot[(size_t) target].loaded && rows[i]->file == view.slot[(size_t) target].file) cur = (int) i;
    const int next = juce::jlimit (0, (int) rows.size() - 1, cur + delta);
    pick (next);
    list.scrollToEnsureRowIsOnscreen (next);
}

void KompassAudioProcessorEditor::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size())) return;
    if (e.mods.isPopupMenu()) { rowMenu (row); return; }
    if (dragging) return;
    if (e.x < 30)
    {
        kompass::Library::toggleFavourite (rows[(size_t) row]->file);
        if (favBtn.getToggleState()) updateRows(); else { list.repaintRow (row); display.repaint(); }
        return;
    }
    pick (row);
}

void KompassAudioProcessorEditor::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size())) return;
    const auto& e = *rows[(size_t) row];
    const bool isA = view.slot[0].loaded && view.slot[0].file == e.file, isB = view.slot[1].loaded && view.slot[1].file == e.file;
    const auto mark = isA ? kompass::colourA : kompass::colourB;
    if (isA || isB) { g.setColour (mark.withAlpha (0.20f)); g.fillRect (0, 0, w, h); }
    g.setColour (cream.withAlpha (0.08f));
    g.drawHorizontalLine (h - 1, 0.0f, (float) w);

    juce::Path star;
    star.addStar ({ 16.0f, (float) h * 0.5f }, 5, 3.4f, 8.0f);
    if (kompass::Library::isFavourite (e.file)) { g.setColour (gold); g.fillPath (star); }
    else { g.setColour (cream.withAlpha (0.35f)); g.strokePath (star, juce::PathStrokeType (1.0f)); }

    // Kleine Kurve, 60 Hz – 12 kHz
    const juce::Rectangle<float> mini ((float) w - 88.0f, 5.0f, 80.0f, (float) h - 11.0f);
    if (e.measured)
    {
        juce::Path p;
        bool first = true;
        for (int i = 0; i < irtools::numPoints; i += 2)
        {
            const double f = irtools::pointFreq (i);
            if (f < 60 || f > 12000) continue;
            const float x = mini.getX() + mini.getWidth() * (float) (std::log (f / 60.0) / std::log (200.0));
            const float y = mini.getY() + mini.getHeight() * (14.0f - juce::jlimit (-26.0f, 14.0f, e.m.loud[(size_t) i])) / 40.0f;
            if (first) p.startNewSubPath (x, y); else p.lineTo (x, y);
            first = false;
        }
        g.setColour (isA || isB ? mark : cream.withAlpha (0.75f));
        g.strokePath (p, juce::PathStrokeType (1.4f));
    }

    const int tx = 32, tw = w - 88 - tx - 8;
    g.setColour (cream);
    g.setFont (lnf.labelFontRegular (15.0f));
    g.drawText ((isA ? "A  " : isB ? "B  " : "") + e.name, tx, 3, tw, 20, juce::Justification::centredLeft, true);
    g.setColour (cream.withAlpha (0.5f));
    g.setFont (lnf.labelFontRegular (12.0f));
    juce::String sub = e.broken ? u ("nicht lesbar") : ! e.measured ? u ("wird noch gemessen …") : juce::String();
    int x = tx;
    if (e.measured)
    {
        g.setColour (kompass::gainColour (e.m.gain));
        g.fillEllipse ((float) tx, 25.0f, 8.0f, 8.0f);
        g.drawText (e.kind(), tx + 13, 21, tw - 13, 16, juce::Justification::centredLeft, true);
        x += 13 + juce::GlyphArrangement::getStringWidthInt (lnf.labelFontRegular (12.0f), e.kind()) + 6;
        for (auto& t : { e.gear, e.folder }) if (t.isNotEmpty()) sub << (sub.isEmpty() ? "" : u (" · ")) << t;
        if (sub.isNotEmpty()) sub = u ("· ") + sub;
    }
    g.setColour (cream.withAlpha (0.5f));
    g.drawText (sub, x, 21, juce::jmax (0, tx + tw - x), 16, juce::Justification::centredLeft, true);
}

// Zeile unter der Maus: ihre Kurve gestrichelt im Sichtfenster zeigen
void KompassAudioProcessorEditor::mouseMove (const juce::MouseEvent& e)
{
    if (e.eventComponent == this || ! list.isParentOf (e.eventComponent)) return;
    const auto p = e.getEventRelativeTo (&list).getPosition();
    const int r = list.getRowContainingPosition (p.x, p.y);
    display.setPreview (juce::isPositiveAndBelow (r, (int) rows.size()) ? rows[(size_t) r] : nullptr);
}
void KompassAudioProcessorEditor::mouseExit (const juce::MouseEvent& e) { if (e.eventComponent != this) display.setPreview (nullptr); }

// Zeile herausziehen: Profil in Klangbild Duo, den Kanalzug oder den Finder legen
void KompassAudioProcessorEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || e.eventComponent == this || ! list.isParentOf (e.eventComponent) || e.mods.isPopupMenu()) return;
    const auto p = e.getEventRelativeTo (&list);
    if (std::abs (p.getDistanceFromDragStartX()) < 14 || std::abs (p.getDistanceFromDragStartX()) < std::abs (p.getDistanceFromDragStartY())) return;
    const auto from = p.getMouseDownPosition();
    const int r = list.getRowContainingPosition (from.x, from.y);
    if (! juce::isPositiveAndBelow (r, (int) rows.size())) return;
    dragging = true;
    juce::DragAndDropContainer::performExternalDragDropOfFiles ({ rows[(size_t) r]->file.getFullPathName() }, false, this,
        [safe = juce::Component::SafePointer<KompassAudioProcessorEditor> (this)] { if (safe != nullptr) safe->dragging = false; });
}

void KompassAudioProcessorEditor::mouseDown (const juce::MouseEvent& e)
{
    if (e.eventComponent != this) dragging = false;
    if (e.eventComponent != this) return;
    for (int s = 0; s < 2; ++s)
        if (plates[(size_t) s].contains (e.getPosition())) setTarget (s);
}

//==============================================================================
void KompassAudioProcessorEditor::refresh()
{
    const bool scanning = proc.library.isScanning();
    if (const int v = proc.library.version.load(); v != libVersion || scanning != wasScanning)
    {
        libVersion = v; wasScanning = scanning;
        all = proc.library.snapshot();
        updateRows();
    }
    if (const int v = proc.viewVersion.load(); v != viewVersion)
    {
        viewVersion = v;
        const auto oldA = view.slot[0].file;
        view = proc.getView();
        sideBtn.setButtonText (before ? "EQ VOR AMP" : "EQ HINTER AMP");
        display.setView (view);
        if (sortBox.getSelectedId() == likeA && oldA != view.slot[0].file && target == 1) updateRows();
        list.repaint();
        repaint();
    }
}

void KompassAudioProcessorEditor::timerCallback()
{
    vuLeft.update (proc.vuL.load(), proc.meterL.exchange (0.0f), 1.0f / 60.0f);
    vuRight.update (proc.vuR.load(), proc.meterR.exchange (0.0f), 1.0f / 60.0f);
    refresh();
    display.setInputLevel (juce::Decibels::gainToDecibels (proc.ampInput.exchange (0.0f), -100.0f), proc.gateOpen.load());
    if (loopBtn.getToggleState() != proc.isLooping()) updateLoopButton();
    if (statusTicks > 0 && --statusTicks == 0) { status = {}; repaint (infoArea); }
}

bool KompassAudioProcessorEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).isDirectory() || kompass::Library::isNamFile (juce::File (f))) return true;
    return false;
}

void KompassAudioProcessorEditor::filesDropped (const juce::StringArray& files, int x, int y)
{
    int s = target;
    for (int i = 0; i < 2; ++i) if (plates[(size_t) i].contains (x, y)) s = i;
    int n = 0;
    for (auto& path : files)
    {
        const juce::File f (path);
        if (f.isDirectory()) { setFolder (f); return; }
        if (kompass::Library::isNamFile (f) && n++ < 2) { if (proc.loadProfile (s, f)) kompass::rememberAmp (f); s = 1 - s; }
    }
}

//==============================================================================
void KompassAudioProcessorEditor::renderTextures()
{
    tolexImage = juce::Image (juce::Image::RGB, juce::jmax (1, getWidth()), juce::jmax (1, getHeight()), false);
    {
        juce::Image::BitmapData data (tolexImage, juce::Image::BitmapData::writeOnly);
        juce::Random rnd (7);
        for (int y = 0; y < tolexImage.getHeight(); ++y)
            for (int x = 0; x < tolexImage.getWidth(); ++x)
            {
                const int n = rnd.nextInt (13) - 6 + (((x + y) % 4 == 0 || (x - y + 4096) % 4 == 0) ? -5 : 0);
                data.setPixelColour (x, y, juce::Colour ((juce::uint8) (34 + n), (juce::uint8) (28 + n), (juce::uint8) (24 + n)));
            }
    }
    faceplateImage = juce::Image (juce::Image::ARGB, faceplate.getWidth(), faceplate.getHeight(), true);
    juce::Graphics g (faceplateImage);
    const auto r = faceplateImage.getBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (cream.brighter (0.06f), 0, 0, creamDark, 0, r.getHeight(), false));
    g.fillRoundedRectangle (r, 6.0f);
    juce::Random rnd (3);
    for (int y = 0; y < faceplate.getHeight(); ++y)
    {
        g.setColour ((rnd.nextBool() ? juce::Colours::white : juce::Colour (0xff6b5534)).withAlpha (0.015f + rnd.nextFloat() * 0.035f));
        g.drawHorizontalLine (y, 0.0f, r.getWidth());
    }
    g.setGradientFill (juce::ColourGradient (juce::Colours::transparentBlack, r.getCentreX(), r.getCentreY(), juce::Colour (0x30694a1c), 0, 0, true));
    g.fillRoundedRectangle (r, 6.0f);
}

void KompassAudioProcessorEditor::drawEngraved (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Font f, juce::Justification j)
{
    g.setFont (f);
    g.setColour (juce::Colours::white.withAlpha (0.55f));
    g.drawText (text, r.translated (0.0f, 1.0f), j);
    g.setColour (ink);
    g.drawText (text, r, j);
}

void KompassAudioProcessorEditor::drawPlate (juce::Graphics& g, int s)
{
    const auto r = plates[(size_t) s].toFloat();
    const auto& si = view.slot[(size_t) s];
    const bool sel = s == target;
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (r.translated (1.0f, 2.0f), 4.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2c2520), 0, r.getY(), juce::Colour (0xff120f0c), 0, r.getBottom(), false));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (sel ? gold : juce::Colours::black);
    g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, sel ? 2.4f : 1.0f);
    VintageLookAndFeel::drawJewel (g, juce::Rectangle<float> (20, 20).withCentre ({ r.getX() + 20.0f, r.getCentreY() }), s == 0 ? lampRed : lampGreen, si.loaded);

    auto t = r.withTrimmedLeft (40.0f).withTrimmedRight (88.0f);
    g.setColour (logo.withAlpha (si.loaded ? 1.0f : 0.5f));
    g.setFont (lnf.labelFont (16.0f, 0.02f));
    g.drawFittedText (juce::String (s == 0 ? "A   " : "B   ") + (si.loaded ? si.name : juce::String ("kein Profil")), t.removeFromTop (26.0f).withTrimmedTop (4.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
    g.setFont (lnf.labelFontRegular (12.5f));
    g.setColour (si.error.isNotEmpty() ? kompass::colourA : logo.withAlpha (0.6f));
    g.drawText (si.error.isNotEmpty() ? si.error : (sel ? u ("Auswahl lädt hierher") + (si.loaded ? u ("  ·  ") + si.details : juce::String())
                                                          : (si.loaded ? si.details : u ("Zum Wählen anklicken"))), t.withTrimmedBottom (3.0f), juce::Justification::centredLeft);
}

void KompassAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.drawImageAt (tolexImage, 0, 0);
    const auto scriptF = lnf.scriptFont (64.0f);
    const juce::Rectangle<float> logoArea (40.0f, 8.0f, 400.0f, 84.0f);
    g.setFont (scriptF);
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.drawText ("Klangbild", logoArea.translated (2.0f, 3.0f), juce::Justification::centredLeft);
    g.setColour (logo);
    g.drawText ("Klangbild", logoArea, juce::Justification::centredLeft);
    const float sw = (float) juce::GlyphArrangement::getStringWidthInt (scriptF, "Klangbild");
    g.setColour (gold);
    g.setFont (lnf.labelFont (26.0f, 0.35f));
    g.drawText ("KOMPASS", juce::Rectangle<float> (logoArea.getX() + sw + 14.0f, 38.0f, 230.0f, 40.0f), juce::Justification::centredLeft);
    g.setColour (logo.withAlpha (0.55f));
    g.setFont (lnf.labelFont (12.0f, 0.3f));
    g.drawText (u ("AMP-SAMMLUNG SEHEN · WÄHLEN · FORMEN"), juce::Rectangle<float> (44.0f, 96.0f, 460.0f, 16.0f), juce::Justification::centredLeft);

    const auto fp = faceplate.toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.fillRoundedRectangle (fp.expanded (4.0f).translated (0, 2.0f), 9.0f);
    g.setGradientFill (juce::ColourGradient (gold.brighter (0.3f), 0, fp.getY(), gold.darker (0.6f), 0, fp.getBottom(), false));
    g.fillRoundedRectangle (fp.expanded (3.0f), 8.0f);
    g.drawImageAt (faceplateImage, faceplate.getX(), faceplate.getY());
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.drawRoundedRectangle (fp, 6.0f, 1.0f);
    for (auto [x, y, a] : { std::tuple { fp.getX() + 11.0f, fp.getY() + 11.0f, 0.4f }, std::tuple { fp.getRight() - 11.0f, fp.getY() + 11.0f, 1.3f },
                            std::tuple { fp.getX() + 11.0f, fp.getBottom() - 11.0f, 2.2f }, std::tuple { fp.getRight() - 11.0f, fp.getBottom() - 11.0f, 0.9f } })
        VintageLookAndFeel::drawScrew (g, { x, y }, 5.0f, a);

    drawEngraved (g, "BIBLIOTHEK", libArea.toFloat().withHeight (32.0f), lnf.labelFont (18.0f, 0.2f), juce::Justification::centredLeft);
    const float dx = (float) (libArea.getRight() + workArea.getX()) * 0.5f;
    g.setColour (ink.withAlpha (0.35f));
    g.drawVerticalLine ((int) dx, (float) libArea.getY(), (float) libArea.getBottom());
    g.setColour (juce::Colours::white.withAlpha (0.45f));
    g.drawVerticalLine ((int) dx + 1, (float) libArea.getY(), (float) libArea.getBottom());

    juce::String count;
    if (proc.library.getRoot() == juce::File()) count = u ("Wähle einen Ordner oder zieh ihn hierher");
    else if (proc.library.isScanning())         count = "Messe " + juce::String (proc.library.done.load()) + " von " + juce::String (proc.library.total.load()) + u (" …");
    else
    {
        const int n = (int) all.size() - hiddenCount;
        count = juce::String ((int) rows.size()) + ((int) rows.size() != n ? " von " + juce::String (n) : juce::String()) + " Profile";
        if (hiddenCount > 0) count << u (" · ") << hiddenCount << " ausgeblendet";
        if (proc.library.broken > 0) count << u (" · ") << proc.library.broken.load() << " nicht lesbar";
    }
    g.setColour (ink);
    g.setFont (lnf.labelFontRegular (13.0f));
    g.drawFittedText (count, countArea, juce::Justification::centredLeft, 1, 0.8f);

    for (int s = 0; s < 2; ++s) drawPlate (g, s);

    juce::String info = status;
    if (info.isEmpty())
        switch (display.getMode())
        {
            case kompass::Display::map:     info = u ("Punkt anklicken lädt · Kreis: ohne Box · Quadrat: mit Box"); break;
            case kompass::Display::drive:   info = u ("Spiel etwas: Der goldene Streifen zeigt, wo dein Anschlag liegt"); break;
            case kompass::Display::curve:
            default:                      info = view.alignment.isNotEmpty() ? view.alignment : u ("Punkte ziehen · durchgezogen: lautes Spiel · gepunktet: leises Spiel"); break;
        }
    g.setColour (ink);
    g.drawFittedText (info, infoArea, juce::Justification::centredRight, 1, 0.8f);

    for (auto& k : knobs)
    {
        const auto sb = k->slider.getBounds().toFloat();
        drawEngraved (g, k->name, { sb.getX() - 10.0f, sb.getBottom() - 4.0f, sb.getWidth() + 20.0f, 18.0f }, lnf.labelFont (13.0f, 0.1f), juce::Justification::centred);
        g.setColour (inkLight.darker (0.3f));
        g.setFont (lnf.labelFontRegular (12.5f));
        g.drawText (k->slider.getTextFromValue (k->slider.getValue()), juce::Rectangle<float> (sb.getX(), sb.getBottom() + 13.0f, sb.getWidth(), 15.0f), juce::Justification::centred);
    }
    const std::pair<juce::ToggleButton*, const char*> sws[] = { { &editSwitch, "EQ" }, { &normSwitch, "PEGEL" }, { &phaseSwitch, "PHASE B" } };
    for (auto& [b, name] : sws)
        drawEngraved (g, name, b->getBounds().toFloat().withWidth (62.0f).translated (-62.0f, 0.0f), lnf.labelFont (12.0f, 0.08f), juce::Justification::centredLeft);
}

void KompassAudioProcessorEditor::resized()
{
    const int W = getWidth();
    vuRight.setBounds (W - 36 - 200, 14, 200, 122);
    vuLeft.setBounds (W - 36 - 416, 14, 200, 122);
    faceplate = { 24, 152, W - 48, getHeight() - 170 };
    auto inner = faceplate.reduced (24, 16);
    libArea = inner.removeFromLeft (310);
    inner.removeFromLeft (28);
    workArea = inner;

    auto l = libArea;
    auto head = l.removeFromTop (34);
    folderBtn.setBounds (head.removeFromRight (84));
    head.removeFromRight (6);
    tidyBtn.setBounds (head.removeFromRight (100));
    l.removeFromTop (8);
    search.setBounds (l.removeFromTop (32));
    l.removeFromTop (6);
    auto tools = l.removeFromTop (32);
    favBtn.setBounds (tools.removeFromRight (100));
    tools.removeFromRight (6);
    sortBox.setBounds (tools);
    l.removeFromTop (8);
    auto foot = l.removeFromBottom (34);
    nextBtn.setBounds (foot.removeFromRight (150));
    prevBtn.setBounds (foot.removeFromLeft (150));
    countArea = l.removeFromBottom (24);
    list.setBounds (l);

    auto w = workArea;
    auto top = w.removeFromTop (52);
    for (int s = 0; s < 2; ++s)
    {
        plates[(size_t) s] = s == 0 ? top.removeFromLeft ((workArea.getWidth() - 14) / 2) : top.withTrimmedLeft (14);
        clearBtns[(size_t) s].setBounds (plates[(size_t) s].withTrimmedLeft (plates[(size_t) s].getWidth() - 80).reduced (4, 10));
    }
    w.removeFromTop (8);
    auto bar = w.removeFromTop (32);
    for (auto& b : modeBtns) { b.setBounds (bar.removeFromLeft (92)); bar.removeFromLeft (6); }
    sideBtn.setBounds (bar.removeFromLeft (124)); bar.removeFromLeft (6);
    infoArea = bar.withTrimmedLeft (8);
    w.removeFromTop (6);

    auto bottom = w.removeFromBottom (166);
    display.setBounds (w);
    tidy.setBounds (faceplate.reduced (8));
    auto right = bottom.removeFromRight (190).withTrimmedTop (8);
    for (auto* b : { &editSwitch, &normSwitch, &phaseSwitch }) b->setBounds (right.removeFromTop (36).withTrimmedLeft (62));
    right.removeFromTop (8);
    auto btns = right.removeFromTop (36);
    resetBtn.setBounds (btns.removeFromLeft (94));
    loopBtn.setBounds (btns.withTrimmedLeft (4));
    bottom.removeFromRight (8);
    const int kw = bottom.getWidth() / (int) knobs.size();
    for (auto& k : knobs) k->slider.setBounds (bottom.removeFromLeft (kw).withTrimmedTop (8).withHeight (124));
    renderTextures();
}
