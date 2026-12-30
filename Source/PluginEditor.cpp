#include "PluginEditor.h"

using namespace vintage;
using kompass::EntryPtr;

namespace
{
juce::String u (const char* s) { return juce::String::fromUTF8 (s); }
enum Sort { byName = 1, cleanFirst, gainFirst, darkFirst, brightFirst, dynamicFirst, likeA, starsFirst, a2First, partnerBalanced, partnerClearer, partnerThicker };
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
    setupButton (favBtn, "STERNE", [this] { kb::RatingFilter::choose (lnf, favBtn, filter, [this] (kb::RatingFilter f) { setFilter (f); }); });
    favBtn.setTooltip (u ("Nur zeigen, was du mit Sternen oder einer Notiz versehen hast"));
    addChildComponent (ratingPopup);
    kompass::Library::ratings().reload();
    setupButton (blindBtn, "Blindtest", [this] { blind.open(); });
    blindBtn.setTooltip (u ("Zwei bis vier Profile ohne Namen vergleichen und nur nach Gehör bewerten"));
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

    const char* modes[] = { "Kurve", "Zerre", "Karte", "Gain" };
    for (int i = 0; i < 4; ++i)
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
    sortBox.addItem ("Beste zuerst", starsFirst);
    sortBox.addItem ("Clean zuerst", cleanFirst);
    sortBox.addItem ("High-Gain zuerst", gainFirst);
    sortBox.addItem (u ("Dunkel zuerst"), darkFirst);
    sortBox.addItem ("Hell zuerst", brightFirst);
    sortBox.addItem ("Dynamisch zuerst", dynamicFirst);
    sortBox.addItem (u ("Ähnlich wie A"), likeA);
    sortBox.addItem ("A2-Profile zuerst", a2First);
    sortBox.addSeparator();
    sortBox.addSectionHeading ("Partner zum Mischen");
    sortBox.addItem ("Partner: ausgewogen", partnerBalanced);
    sortBox.addItem ("Partner: mehr Klarheit", partnerClearer);
    sortBox.addItem ("Partner: mehr Druck", partnerThicker);
    sortBox.setSelectedId (byName, juce::dontSendNotification);
    sortBox.onChange = [this]
    {
        if (sortBox.getSelectedId() >= partnerBalanced)
        {
            // Gesucht wird für das freie Fach; sind beide belegt, für das gewählte
            if (view.slot[0].loaded != view.slot[1].loaded) setTarget (view.slot[0].loaded ? 1 : 0);
            else if (! view.slot[0].loaded) say (u ("Lade erst ein Profil, dann suche ich ihm einen Partner"));
        }
        updateRows(); list.scrollToEnsureRowIsOnscreen (0);
    };
    addAndMakeVisible (sortBox);

    list.setRowHeight (42);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff15110e));
    list.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, gold.withAlpha (0.7f));
    list.addMouseListener (this, true);
    addAndMakeVisible (list);

    display.onPick = [this] (EntryPtr e) { pick (e); };
    addAndMakeVisible (display);
    gainView.onAdd = [this] { const auto& s = view.slot[(size_t) target].loaded ? view.slot[(size_t) target] : view.slot[(size_t) (1 - target)]; if (s.loaded) addStep (s.file); else say (u ("Erst ein Profil in ein Fach laden")); };
    gainView.onFind = [this] { findSeries(); };
    gainView.onSave = [this] { saveSeries(); };
    gainView.onShow = [this] (const juce::String& o) { proc.loadProfile (target, juce::File (o)); };
    addChildComponent (gainView);
    tidy.hidden = &kompass::hidden();
    tidy.getItems = [this]
    {
        tidyList.clear();
        std::vector<kb::TidyItem> list;
        for (auto& e : all)
        {
            if (! e->measured || ! e->file.existsAsFile() || gainrun::isSeriesFile (e->file)) continue;
            tidyList.push_back (e);
            kb::TidyItem t;
            t.file = e->file; t.name = e->name; t.info = e->kind() + (e->folder.isNotEmpty() ? u (" · ") + e->folder : juce::String());
            t.curve = e->m.loud; t.bright = e->m.bright; t.colour = kompass::gainColour (e->m.gain); t.favourite = kompass::Library::ratings().stars (e->file) >= 3;
            list.push_back (std::move (t));
        }
        return list;
    };
    tidy.getDistance = [this] { return [l = tidyList] (int a, int b) { return kompass::distance (l[(size_t) a]->m, l[(size_t) b]->m); }; };
    tidy.onAudition = [this] (const juce::File& f) { proc.loadProfile (target, f); };
    tidy.onChanged = [this] { updateRows(); };
    addChildComponent (tidy);
    setupBlindTest();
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
    setMode ((bool) proc.apvts.state.getProperty ("gainAn", false) ? kompass::Display::gain : kompass::Display::curve);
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
    blind.finish();                                                  // mitten im Test geschlossen: alles wie vorher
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
    display.setVisible (m != kompass::Display::gain);
    gainView.setVisible (m == kompass::Display::gain);
    proc.setGainMode (m == kompass::Display::gain);
    for (int i = 0; i < 4; ++i) modeBtns[(size_t) i].setToggleState (i == (int) m, juce::dontSendNotification);
    repaint();
}

void KompassAudioProcessorEditor::setTarget (int s) { target = s; if (sortBox.getSelectedId() >= partnerBalanced) updateRows(); repaint(); list.repaint(); }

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
    const bool series = gainrun::isSeriesFile (rows[(size_t) row]->file);
    if (series) m.addItem (4, u ("Gain-Reihe öffnen"));
    else { m.addItem (1, "In Fach A laden"); m.addItem (2, "In Fach B laden"); m.addItem (5, "Als Gain-Stufe dazunehmen"); }
    if (! series && rows[(size_t) row]->measured) m.addItem (7, blind.isPicked (rows[(size_t) row]->file) ? "Aus dem Blindtest nehmen" : "In den Blindtest");
    m.addSeparator();
    m.addItem (6, u ("Sterne und Notiz …"));
    m.addItem (3, "Im Finder zeigen");
    m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [safe = juce::Component::SafePointer<KompassAudioProcessorEditor> (this), e = rows[(size_t) row]] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1 || r == 2) { if (safe->proc.loadProfile (r - 1, e->file)) kompass::rememberAmp (e->file); }
        if (r == 3) e->file.revealToUser();
        if (r == 7 && ! safe->blind.toggle (safe->blindItem (e))) safe->say (u ("Mehr als vier passen nicht in einen Blindtest"));
        if (r == 6) for (int i = 0; i < (int) safe->rows.size(); ++i) if (safe->rows[(size_t) i]->file == e->file) { safe->rate (i); break; }
        if (r == 4) safe->openSeries (e->file);
        if (r == 5) { safe->addStep (e->file); safe->setMode (kompass::Display::gain); }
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
void KompassAudioProcessorEditor::say (const juce::String& s) { status = s; statusTicks = 420; repaint (infoArea); }

void KompassAudioProcessorEditor::openSeries (const juce::File& f)
{
    gainrun::Series s;
    if (! gainrun::Series::load (f, s)) { say ("Nicht lesbar: " + f.getFileName()); return; }
    proc.setSeries (std::move (s));
    setMode (kompass::Display::gain);
}

void KompassAudioProcessorEditor::addStep (const juce::File& f)
{
    auto s = proc.getSeries();
    if ((int) s.steps.size() >= gainrun::maxSteps) { say (u ("Mehr als sechs Stufen sind nicht vorgesehen")); return; }
    for (auto& x : s.steps) if (x.origin == f.getFullPathName()) { say (u ("Dieses Profil ist schon dabei")); return; }
    gainrun::Step st;
    if (! kompass::readStep (f.getFullPathName(), st)) { say ("Nicht lesbar: " + f.getFileName()); return; }
    if (s.name.isEmpty()) s.name = f.getFileNameWithoutExtension();
    s.steps.push_back (std::move (st));
    s.sort();
    proc.setSeries (std::move (s));
}

// Derselbe Amp mit anderen Gain-Stellungen: gleicher Ordner, und der Name unterscheidet sich nur an einer Stelle.
// Von mehreren solchen Stellen zählt die, bei der sich die Zerre am meisten und der Klang am wenigsten ändert.
// Gibt es das nicht, zählen Profile, deren Name gleich anfängt und die ähnlich klingen.
void KompassAudioProcessorEditor::findSeries()
{
    const auto& a = view.slot[(size_t) target].loaded ? view.slot[(size_t) target] : view.slot[(size_t) (1 - target)];
    if (! a.loaded) { say (u ("Erst ein Profil aus der Reihe in ein Fach laden")); return; }
    auto split = [] (const juce::String& n)
    {
        juce::StringArray t; juce::String part; int kind = -1;
        for (auto c : n)
        {
            const int k = juce::CharacterFunctions::isDigit (c) ? 0 : juce::CharacterFunctions::isLetter (c) ? 1 : 2;
            if (k != kind && part.isNotEmpty()) { t.add (part); part.clear(); }
            kind = k; part << juce::String::charToString (c);
        }
        if (part.isNotEmpty()) t.add (part);
        return t;
    };
    auto byGain = [] (const EntryPtr& x, const EntryPtr& y) { return x->m.gain < y->m.gain; };
    std::vector<EntryPtr> same, best;
    for (auto& e : all)
        if (e->measured && ! gainrun::isSeriesFile (e->file) && e->file.getParentDirectory() == a.file.getParentDirectory() && (e->m.cab > 0.5f) == (a.m.cab > 0.5f)) same.push_back (e);
    const auto own = split (a.file.getFileNameWithoutExtension());
    float bestScore = 4.0f;
    for (int k = 0; k < own.size(); ++k)
    {
        std::vector<EntryPtr> hit;
        for (auto& e : same)
        {
            const auto t = split (e->name);
            bool ok = t.size() == own.size();
            for (int i = 0; ok && i < t.size(); ++i) ok = i == k || t[i].equalsIgnoreCase (own[i]);
            if (ok) hit.push_back (e);
        }
        if (hit.size() < 2) continue;
        std::sort (hit.begin(), hit.end(), byGain);
        float change = 0;
        for (size_t i = 1; i < hit.size(); ++i) change += irtools::distance (hit[i]->m.loud, hit[i - 1]->m.loud) / (float) (hit.size() - 1);
        const float score = hit.back()->m.gain - hit.front()->m.gain - 1.5f * change;
        if (score > bestScore) { bestScore = score; best = hit; }
    }
    if (best.empty())
    {
        for (auto& e : same)
        {
            const auto t = split (e->name);
            int equal = 0, letters = 0;
            while (equal < juce::jmin (t.size(), own.size()) && t[equal].equalsIgnoreCase (own[equal])) letters += t[equal++].length();
            if (e->file == a.file || (letters >= 4 && irtools::distance (e->m.loud, a.m.loud) < 6.0f)) best.push_back (e);
        }
        std::sort (best.begin(), best.end(), byGain);
    }
    // praktisch gleiche Zerre nur einmal, dann höchstens sechs Stufen, gleichmäßig verteilt
    std::vector<EntryPtr> pick;
    for (auto& e : best) if (pick.empty() || e->m.gain - pick.back()->m.gain > 2.0f) pick.push_back (e); else if (e->file == a.file) pick.back() = e;
    if (pick.size() < 2) { say (u ("Keine Reihe gefunden. Nimm die Stellungen mit STUFE DAZU von Hand auf")); return; }
    if ((int) pick.size() > gainrun::maxSteps)
    {
        std::vector<EntryPtr> p;
        for (int i = 0; i < gainrun::maxSteps; ++i) p.push_back (pick[(size_t) juce::roundToInt ((double) i * (double) (pick.size() - 1) / (gainrun::maxSteps - 1))]);
        pick = p;
    }
    gainrun::Series s;
    for (auto& e : pick) if (gainrun::Step st; kompass::readStep (e->file.getFullPathName(), st)) s.steps.push_back (std::move (st));
    if (s.steps.size() < 2) { say ("Dateien nicht lesbar"); return; }
    s.sort();
    s.name = a.file.getFileNameWithoutExtension();
    const int n = (int) s.steps.size();
    proc.setSeries (std::move (s));
    say (juce::String (n) + u (" Stellungen gefunden, von sauber nach heiß geordnet"));
}

void KompassAudioProcessorEditor::saveSeries()
{
    auto s = proc.getSeries();
    if (s.steps.size() < 2) { say (u ("Eine Reihe braucht mindestens zwei Stufen")); return; }
    const auto dir = proc.library.getRoot().isDirectory() ? proc.library.getRoot() : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    const auto name = s.name.endsWith (" Gain-Reihe") ? s.name : (s.name.isNotEmpty() ? s.name : s.steps[0].name) + " Gain-Reihe";
    chooser = std::make_unique<juce::FileChooser> ("Gain-Reihe sichern", dir.getChildFile (juce::File::createLegalFileName (name + ".kbgain")), "*.kbgain");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safe = juce::Component::SafePointer<KompassAudioProcessorEditor> (this), s] (const juce::FileChooser& fc) mutable
                          {
                              if (safe == nullptr || fc.getResult() == juce::File()) return;
                              const auto f = fc.getResult().withFileExtension ("kbgain");
                              s.name = f.getFileNameWithoutExtension();
                              safe->say (s.save (f) ? "Gesichert: " + f.getFileName() + u (". In Duo oder Kanalzug laden") : "Sichern fehlgeschlagen: " + f.getFileName());
                              if (f.isAChildOf (safe->proc.library.getRoot())) safe->proc.library.scan (safe->proc.library.getRoot());
                          });
}

// Partnersuche: Welches Profil ergänzt das im anderen Fach am besten?
void KompassAudioProcessorEditor::rankPartners()
{
    partners.clear();
    const auto& other = view.slot[(size_t) (1 - target)];
    if (sortBox.getSelectedId() < partnerBalanced || ! other.loaded) return;
    const int goal = sortBox.getSelectedId() == partnerClearer ? partner::clearer : sortBox.getSelectedId() == partnerThicker ? partner::thicker : partner::balanced;
    std::map<const kompass::Entry*, float> score;
    std::vector<float> s;
    for (auto& e : rows)
        if (e->measured)
        {
            const auto r = partner::rate (other.m, e->m, goal, true);
            score[e.get()] = r.score; s.push_back (r.score);
        }
    if (s.empty()) return;
    std::sort (s.begin(), s.end());
    for (auto& e : rows) if (e->measured) partners[e->file.getFullPathName()] = partner::rank (s, score[e.get()]);
    std::stable_sort (rows.begin(), rows.end(), [&] (const EntryPtr& a, const EntryPtr& b)
                      { return (a->measured ? score[a.get()] : 1.0e6f) < (b->measured ? score[b.get()] : 1.0e6f); });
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
        const auto& rating = kompass::Library::ratings().get (e->file);
        if (! filter.passes (rating)) continue;
        const auto hay = e->folder + " " + e->name + " " + e->gear + " " + (e->measured ? e->kind() : juce::String()) + " " + rating.note;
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
        case a2First:      sortBy ([] (const kompass::Entry& e) { return e.a2 ? 0 : 1; }); break;
        case starsFirst:   sortBy ([] (const kompass::Entry& e) { return -kompass::Library::ratings().stars (e.file); }); break;
        case likeA:        if (view.slot[0].loaded) sortBy ([this] (const kompass::Entry& e) { return e.measured ? kompass::distance (e.m, view.slot[0].m) : 1.0e6f; }); break;
        default: break;
    }
    rankPartners();
    list.updateContent();
    list.repaint();
    display.setEntries (rows);
    repaint();
}

void KompassAudioProcessorEditor::pick (int row) { if (juce::isPositiveAndBelow (row, (int) rows.size())) pick (rows[(size_t) row]); }
void KompassAudioProcessorEditor::pick (EntryPtr e)
{
    if (gainrun::isSeriesFile (e->file)) { openSeries (e->file); return; }
    if (proc.loadProfile (target, e->file)) kompass::rememberAmp (e->file);
}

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

void KompassAudioProcessorEditor::rate (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size())) return;
    const auto at = list.getRowPosition (row, true).translated (list.getX(), list.getY());
    ratingPopup.open (kompass::Library::ratings(), rows[(size_t) row]->file, rows[(size_t) row]->name, { at.getX() + 34, at.getY() - 20 },
                      [this] { if (filter.isOn() || sortBox.getSelectedId() == starsFirst) updateRows(); else { list.repaint(); display.repaint(); } });
}

kb::BlindItem KompassAudioProcessorEditor::blindItem (const EntryPtr& e) const { return { e->file, e->name, e->kind() + (e->folder.isNotEmpty() ? u (" · ") + e->folder : juce::String()), kompass::gainColour (e->m.gain), e->m.loud }; }
void KompassAudioProcessorEditor::updateBlindButton()
{
    const int n = blind.numPicks();
    blindBtn.setButtonText (n > 0 ? "BLINDTEST " + juce::String (n) : juce::String ("BLINDTEST"));
    blindBtn.setToggleState (n > 0, juce::dontSendNotification);
}

void KompassAudioProcessorEditor::setupBlindTest()
{
    blind.word = "Profile";
    blind.ratings = &kompass::Library::ratings();
    blind.onPicksChanged = [this] { updateBlindButton(); updateRows(); };
    blind.propose = [this] (kb::BlindTest::Source source, int count, juce::String& problem)
    {
        refresh();
        const auto& a = view.slot[0];
        std::vector<EntryPtr> list;
        for (auto& e : source == kb::BlindTest::random ? rows : all)
        {
            if (! e->measured || gainrun::isSeriesFile (e->file) || kompass::hidden().has (e->file)) continue;
            if (source == kb::BlindTest::favourites && kompass::Library::ratings().stars (e->file) == 0) continue;
            list.push_back (e);
        }
        std::vector<kb::BlindItem> r;
        if (source == kb::BlindTest::similar && ! a.loaded) { problem = u ("Lade erst ein Profil in Fach A"); return r; }
        if (list.size() < 2) { problem = source == kb::BlindTest::favourites ? u ("Vergib erst ein paar Sterne, dann treten deine Lieblinge an") : u ("Dafür stehen zu wenige in der Liste"); return r; }

        std::vector<int> order ((size_t) list.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = (int) i;
        juce::Random rng { juce::Time::currentTimeMillis() };
        for (size_t i = order.size() - 1; i > 0; --i) std::swap (order[i], order[(size_t) rng.nextInt ((int) i + 1)]);
        const auto apart = [&list] (int x, int y) { return kompass::distance (list[(size_t) x]->m, list[(size_t) y]->m); };
        if (source == kb::BlindTest::favourites)
            std::stable_sort (order.begin(), order.end(), [&] (int x, int y) { return kompass::Library::ratings().stars (list[(size_t) x]->file) > kompass::Library::ratings().stars (list[(size_t) y]->file); });
        if (source == kb::BlindTest::similar)
        {
            int own = -1;
            for (size_t i = 0; i < list.size(); ++i) if (list[i]->file == a.file) own = (int) i;
            if (own < 0) { problem = u ("A liegt nicht in der Sammlung"); return r; }
            std::stable_sort (order.begin(), order.end(), [&] (int x, int y) { return (x == own ? -1.0f : apart (own, x)) < (y == own ? -1.0f : apart (own, y)); });
        }
        // Nur Vergleichbares: Profile mit Box gegen Profile mit Box, solche ohne unter sich
        const bool cab = list[(size_t) order[0]]->m.cab > 0.5f;
        order.erase (std::remove_if (order.begin(), order.end(), [&] (int i) { return (list[(size_t) i]->m.cab > 0.5f) != cab; }), order.end());
        for (int i : kb::pickDistinct (order, count, 0.8f, apart)) r.push_back (blindItem (list[(size_t) i]));
        return r;
    };
    blind.onBegin = [this]
    {
        refresh();
        for (size_t s = 0; s < 2; ++s) blindBefore[s] = view.slot[s].loaded ? view.slot[s].file : juce::File();
        blindMode = (int) display.getMode() == kompass::Display::gain || proc.isGainMode() ? (int) kompass::Display::gain : (int) display.getMode();
        proc.blindTest = true;
        if (blindMode == kompass::Display::gain) setMode (kompass::Display::curve);
        proc.clearProfile (1);
    };
    blind.onEnd = [this]
    {
        proc.blindTest = false;
        for (int s = 0; s < 2; ++s)
            if (blindBefore[(size_t) s] != juce::File()) proc.loadProfile (s, blindBefore[(size_t) s]); else proc.clearProfile (s);
        setMode ((kompass::Display::Mode) blindMode);
        setTarget (0);
    };
    blind.onPlay = [this] (const juce::File& f) { proc.loadProfile (0, f); };
    blind.onChoose = [this] (const juce::File& f) { proc.loadProfile (0, f); kompass::rememberAmp (f); };
    blind.onLoop = [this] { proc.setLoop (! proc.isLooping()); updateLoopButton(); };
    blind.isLooping = [this] { return proc.isLooping(); };
    addChildComponent (blind);
    updateBlindButton();
}

void KompassAudioProcessorEditor::setFilter (kb::RatingFilter f)
{
    filter = f;
    favBtn.setButtonText (f.text());
    favBtn.setToggleState (f.isOn(), juce::dontSendNotification);
    updateRows();
}

void KompassAudioProcessorEditor::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size())) return;
    if (e.mods.isPopupMenu()) { rowMenu (row); return; }
    if (dragging) return;
    if (e.x < 30)
    {
        rate (row);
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

    const auto& rating = kompass::Library::ratings().get (e.file);
    kb::paintRating (g, lnf, { 16.0f, (float) h * 0.5f }, rating);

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
    const auto title = (isA ? "A  " : isB ? "B  " : "") + e.name;
    const int room = e.a2 ? tw - 30 : tw;
    g.drawText (title, tx, 3, room, 20, juce::Justification::centredLeft, true);
    if (e.a2)                                                        // neuere Bauart, braucht weniger Rechenleistung
    {
        const auto badge = juce::Rectangle<float> (24.0f, 14.0f).withPosition ((float) (tx + juce::jmin (room, juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), title)) + 6), 6.0f);
        g.setColour (gold); g.fillRoundedRectangle (badge, 3.0f);
        g.setColour (ink); g.setFont (lnf.labelFont (10.5f, 0.06f)); g.drawText ("A2", badge, juce::Justification::centred);
    }
    g.setColour (cream.withAlpha (0.5f));
    g.setFont (lnf.labelFontRegular (12.0f));
    juce::String sub = e.broken ? u ("nicht lesbar") : ! e.measured ? u ("wird noch gemessen …") : juce::String();
    int x = tx;
    if (e.measured)
    {
        const auto p = partners.find (e.file.getFullPathName());
        const auto kind = p != partners.end() ? u (partner::rankName (p->second)) + u (" · ") + e.kind() : e.kind();
        g.setColour (p != partners.end() ? partner::rankColour (p->second) : kompass::gainColour (e.m.gain));
        g.fillEllipse ((float) tx, 25.0f, 8.0f, 8.0f);
        g.drawText (kind, tx + 13, 21, tw - 13, 16, juce::Justification::centredLeft, true);
        x += 13 + juce::GlyphArrangement::getStringWidthInt (lnf.labelFontRegular (12.0f), kind) + 6;
        for (auto& t : { e.gear, e.folder }) if (t.isNotEmpty()) sub << (sub.isEmpty() ? "" : u (" · ")) << t;
        if (sub.isNotEmpty()) sub = u ("· ") + sub;
    }
    if (rating.note.isNotEmpty()) sub = (x > tx ? u ("· ") : juce::String()) + rating.note;
    g.setColour (rating.note.isNotEmpty() ? gold : cream.withAlpha (0.5f));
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
        if (sortBox.getSelectedId() >= partnerBalanced && partnerFile != view.slot[(size_t) (1 - target)].file) { partnerFile = view.slot[(size_t) (1 - target)].file; updateRows(); }
        list.repaint();
        repaint();
    }
}

void KompassAudioProcessorEditor::timerCallback()
{
    vuLeft.update (proc.vuL.load(), proc.meterL.exchange (0.0f), 1.0f / 60.0f);
    vuRight.update (proc.vuR.load(), proc.meterR.exchange (0.0f), 1.0f / 60.0f);
    refresh();
    const float peak = juce::Decibels::gainToDecibels (proc.ampInput.exchange (0.0f), -100.0f);
    display.setInputLevel (peak, proc.gateOpen.load());
    gainView.setInputLevel (peak);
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
        if (gainrun::isSeriesFile (f)) { openSeries (f); return; }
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
    const bool sel = s == target, series = display.getMode() == kompass::Display::gain && proc.hasSeries();
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (r.translated (1.0f, 2.0f), 4.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2c2520), 0, r.getY(), juce::Colour (0xff120f0c), 0, r.getBottom(), false));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (sel ? gold : juce::Colours::black);
    g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, sel ? 2.4f : 1.0f);
    VintageLookAndFeel::drawJewel (g, juce::Rectangle<float> (20, 20).withCentre ({ r.getX() + 20.0f, r.getCentreY() }), s == 0 ? lampRed : lampGreen, si.loaded && ! series);

    auto t = r.withTrimmedLeft (40.0f).withTrimmedRight (88.0f);
    g.setColour (logo.withAlpha (si.loaded ? 1.0f : 0.5f));
    g.setFont (lnf.labelFont (16.0f, 0.02f));
    g.drawFittedText (juce::String (s == 0 ? "A   " : "B   ") + (si.loaded ? si.name : juce::String ("kein Profil")), t.removeFromTop (26.0f).withTrimmedTop (4.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
    g.setFont (lnf.labelFontRegular (12.5f));
    g.setColour (si.error.isNotEmpty() ? kompass::colourA : logo.withAlpha (0.6f));
    g.drawText (si.error.isNotEmpty() ? si.error : series ? u (sel ? "Auswahl lädt hierher  ·  zu hören ist die Gain-Reihe" : "Zu hören ist die Gain-Reihe") : (sel ? u ("Auswahl lädt hierher") + (si.loaded ? u ("  ·  ") + si.details : juce::String())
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
            case kompass::Display::gain:    info = u ("Knopf ziehen · Doppelklick: genau auf die Stufe · Rechtsklick: entfernen"); break;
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
    nextBtn.setBounds (foot.removeFromRight (94));
    prevBtn.setBounds (foot.removeFromLeft (94));
    blindBtn.setBounds (foot.reduced (6, 0));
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
    for (auto& b : modeBtns) { b.setBounds (bar.removeFromLeft (76)); bar.removeFromLeft (5); }
    sideBtn.setBounds (bar.removeFromLeft (120)); bar.removeFromLeft (6);
    infoArea = bar.withTrimmedLeft (8);
    w.removeFromTop (6);

    auto bottom = w.removeFromBottom (166);
    display.setBounds (w);
    gainView.setBounds (w);
    tidy.setBounds (faceplate.reduced (8));
    blind.setBounds (faceplate.reduced (8));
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
