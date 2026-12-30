#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ScaledEditor.h"

namespace
{
using APF = juce::AudioParameterFloat;
using Attr = juce::AudioParameterFloatAttributes;

juce::String u (const char* s) { return juce::String::fromUTF8 (s); }
juce::String num (double v, int d) { return juce::String (v, d).replaceCharacter ('.', ','); }
float parse (const juce::String& s) { return s.replaceCharacter (',', '.').getFloatValue(); }

Attr text (std::function<juce::String (float)> f)
{
    return Attr().withStringFromValueFunction ([f] (float v, int) { return f (v); })
                 .withValueFromStringFunction ([] (const juce::String& s) { return parse (s) * (s.containsIgnoreCase ("k") ? 1000.0f : 1.0f); });
}
Attr dbAttr() { return text ([] (float v) { return (v > 0.0f ? "+" : "") + num (v, 1) + " dB"; }); }
Attr hzAttr() { return text ([] (float v) { return v >= 1000.0f ? num (v / 1000.0f, v >= 10000.0f ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz"; }); }

juce::NormalisableRange<float> logRange (float lo, float hi)
{
    return { lo, hi,
             [] (float a, float b, float n) { return a * std::pow (b / a, n); },
             [] (float a, float b, float v) { return std::log (v / a) / std::log (b / a); },
             [] (float a, float b, float v) { return juce::jlimit (a, b, v); } };
}

const char* bandNames[] = { "Tiefen", "Mitten", "Präsenz", "Höhen" };
const float bandFreqs[] = { 120.0f, 500.0f, 2500.0f, 5000.0f };
const char* pathIds[] = { "pathA", "pathB" };
constexpr float gateOff = -90.0f, targetLufs = -18.0f;
constexpr int maxAlign = 48;                         // 1 ms bei 48 kHz
constexpr double warmSeconds = 0.09;                 // so lange braucht ein NAM-Modell seine Vorgeschichte
}

juce::AudioProcessorValueTreeState::ParameterLayout KompassAudioProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    auto add = [&l] (const juce::String& id, const juce::String& name, juce::NormalisableRange<float> r, float def, Attr a)
    { l.add (std::make_unique<APF> (juce::ParameterID { id, 1 }, name, r, def, a)); };
    auto addBool = [&l] (const juce::String& id, const juce::String& name, bool def)
    { l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, 1 }, name, def)); };

    add ("in", "Eingang", { -20.0f, 20.0f, 0.01f }, 0.0f, dbAttr());
    add ("gate", "Noise Gate", { gateOff, -30.0f, 0.1f }, gateOff,
         Attr().withStringFromValueFunction ([] (float v, int) { return v <= gateOff + 0.05f ? juce::String ("Aus") : juce::String (v, 0) + " dB"; })
               .withValueFromStringFunction ([] (const juce::String& s) { return s.trim().startsWithIgnoreCase ("aus") ? gateOff : parse (s); }));
    add ("blend", "Mischung A/B", { 0.0f, 100.0f, 0.1f }, 50.0f,
         Attr().withStringFromValueFunction ([] (float v, int) { return "A " + juce::String (juce::roundToInt (100.0f - v)) + " / B " + juce::String (juce::roundToInt (v)); })
               .withValueFromStringFunction ([] (const juce::String& s) { return s.fromLastOccurrenceOf ("B", false, true).getFloatValue(); }));
    add ("out", "Ausgang", { -24.0f, 12.0f, 0.01f }, 0.0f, dbAttr());
    add ("gain", "Gain-Reihe", { 0.0f, 100.0f, 0.01f }, 50.0f, text ([] (float v) { return juce::String (juce::roundToInt (v)) + " %"; }));
    addBool ("edit", "EQ", true);
    addBool ("normalize", "Lautheit angleichen", true);
    addBool ("phase_b", "Phase B umkehren", false);
    for (int side = 0; side < 2; ++side)
    {
        const bool before = side == 0;
        const juce::String w = before ? "Vor-EQ " : "EQ ";
        add (cutId (before, true),  w + "Low Cut", logRange (20.0f, 400.0f), 20.0f, hzAttr());
        add (cutId (before, false), w + "High Cut", logRange (2000.0f, 20000.0f), 20000.0f, hzAttr());
        for (int b = 0; b < numBands; ++b)
        {
            const auto n = w + u (bandNames[b]);
            add (bandId (before, b, "freq"), n + " Frequenz", logRange (40.0f, 16000.0f), bandFreqs[b], hzAttr());
            add (bandId (before, b, "gain"), n + " Pegel", { -12.0f, 12.0f, 0.01f }, 0.0f, dbAttr());
            add (bandId (before, b, "q"), n + u (" Güte"), logRange (0.3f, 6.0f), b == 0 || b == 3 ? 0.7f : 1.0f, text ([] (float v) { return num (v, 2); }));
        }
    }
    return l;
}

KompassAudioProcessor::KompassAudioProcessor()
    : AudioProcessor (BusesProperties().withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "KlangbildKompass", createLayout())
{
    pIn = apvts.getRawParameterValue ("in"); pOut = apvts.getRawParameterValue ("out"); pGate = apvts.getRawParameterValue ("gate");
    pGain = apvts.getRawParameterValue ("gain");
    pBlend = apvts.getRawParameterValue ("blend"); pPhase = apvts.getRawParameterValue ("phase_b");
    pNorm = apvts.getRawParameterValue ("normalize"); pEdit = apvts.getRawParameterValue ("edit");
    for (int side = 0; side < 2; ++side)
    {
        auto& p = chainParams[(size_t) side];
        p[0] = apvts.getRawParameterValue (cutId (side == 0, true));
        p[1] = apvts.getRawParameterValue (cutId (side == 0, false));
        for (int b = 0; b < numBands; ++b)
        {
            p[(size_t) (2 + 3 * b)] = apvts.getRawParameterValue (bandId (side == 0, b, "freq"));
            p[(size_t) (3 + 3 * b)] = apvts.getRawParameterValue (bandId (side == 0, b, "gain"));
            p[(size_t) (4 + 3 * b)] = apvts.getRawParameterValue (bandId (side == 0, b, "q"));
        }
    }
    view.curve.fill (-90.0f);
    startTimerHz (30);
}

KompassAudioProcessor::~KompassAudioProcessor() { stopTimer(); }

bool KompassAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    return (in == mono || in == stereo) && (out == mono || out == stereo) && in.size() <= out.size();
}

//==============================================================================
bool KompassAudioProcessor::loadProfile (int s, const juce::File& file)
{
    const juce::ScopedLock sl (viewLock);
    auto& info = view.slot[(size_t) s];
    juce::String error;
    std::unique_ptr<NamSlot> nam;
    kompass::Cache::Item item;
    if (! file.existsAsFile()) error = "Nicht gefunden: " + file.getFileName();
    else
    {
        item = kompass::measureFile (file);          // meist schon gemerkt, sonst dauert es hier einen Moment
        if (item.broken) error = "Nicht lesbar: " + file.getFileName();
        else nam = NamSlot::load (file, sr, maxBlock, error);
    }
    if (nam == nullptr)
    {
        info.error = error;
        viewVersion++;
        return false;
    }

    // „Gleich laut“ heißt: gleich laut bei deinem Anschlag. Bis genug gespielt wurde, gilt ein üblicher Gitarrenpegel
    playLevel = juce::jlimit (-45.0f, -12.0f, recorder.level (playLevel - pIn->load()) + pIn->load());
    auto v = std::make_unique<Voice>();
    v->norm = juce::Decibels::decibelsToGain (juce::jlimit (-30.0f, 30.0f, targetLufs - kompass::loudnessAt (item.m, playLevel)));
    v->gain = isNormalised() ? v->norm : 1.0f;
    v->hold.assign (4096, 0.0);
    info = {};
    info.loaded = true;
    info.name = file.getFileNameWithoutExtension();
    info.file = file;
    info.m = item.m;
    info.details = juce::String (kompass::gainName (item.m.gain)) + " " + juce::String (juce::roundToInt (item.m.gain))
                 + u (" · Dynamik ") + juce::String (juce::roundToInt (item.m.dynamics)) + " %" + u (item.m.cab > 0.5f ? " · mit Box" : " · ohne Box");
    if (nam->a2) info.details << u (" · A2");
    if (nam->isResampling()) info.details << u (" · ") << num (nam->modelRate / 1000.0, 1) << " kHz";
    v->nam = std::move (nam);

    auto& c = channels[(size_t) s];
    c.queued = std::move (v);
    c.wanted = true; c.clearTicks = 0;
    apvts.state.setProperty (pathIds[s], file.getFullPathName(), nullptr);
    pump();
    updateAlignment();
    updateView (true);
    return true;
}

void KompassAudioProcessor::clearProfile (int s)
{
    const juce::ScopedLock sl (viewLock);
    auto& c = channels[(size_t) s];
    c.queued = nullptr;
    c.wanted = false;
    c.clearTicks = 6;                                // erst ausblenden, dann freigeben
    view.slot[(size_t) s] = {};
    apvts.state.setProperty (pathIds[s], juce::String(), nullptr);
    updateAlignment();
    updateView (true);
}

void KompassAudioProcessor::setSeries (gainrun::Series s)
{
    const juce::ScopedLock sl (viewLock);
    auto& c = channels[2];
    std::unique_ptr<NamSlot> nam;
    juce::String error;
    if (! s.isEmpty()) nam = gainrun::GainSlot::create (s, {}, sr, maxBlock, error);
    if (nam != nullptr)
    {
        playLevel = juce::jlimit (-45.0f, -12.0f, recorder.level (playLevel - pIn->load()) + pIn->load());
        auto v = std::make_unique<Voice>();
        v->norm = juce::Decibels::decibelsToGain (juce::jlimit (-30.0f, 30.0f, targetLufs - kompass::loudnessAt (s.steps[(size_t) s.middle()].m, playLevel)));
        v->gain = isNormalised() ? v->norm : 1.0f;
        v->hold.assign (4096, 0.0);
        v->nam = std::move (nam);
        c.queued = std::move (v); c.wanted = true; c.clearTicks = 0;
    }
    else { s = {}; c.queued = nullptr; c.wanted = false; c.clearTicks = 6; }
    juce::StringArray from;                          // gemerkt wird nur, woher die Stufen kommen
    for (auto& st : s.steps) from.add (st.origin);
    apvts.state.setProperty ("gainreihe", from.joinIntoString ("\n"), nullptr);
    apvts.state.setProperty ("gainreiheName", s.name, nullptr);
    series = std::move (s);
    pump();
    seriesVersion++;
}

void KompassAudioProcessor::setGainMode (bool on)
{
    gainMode = on;
    apvts.state.setProperty ("gainAn", on, nullptr);
}

void KompassAudioProcessor::pump()
{
    const juce::ScopedLock sl (viewLock);
    for (auto& c : channels)
    {
        std::unique_ptr<Voice> old, old2;            // Freigeben erst außerhalb der Sperre
        const bool drop = c.clearTicks > 0 && --c.clearTicks == 0;
        {
            const juce::SpinLock::ScopedLockType spin (voiceLock);
            if (c.swapped.exchange (false)) { old = std::move (c.cur); c.cur = std::move (c.next); c.fade = 0; }
            if (drop) { old = std::move (c.cur); old2 = std::move (c.next); }
            // immer nur ein Fach zugleich einspielen, das hält die Rechenlast klein
            if (c.queued != nullptr && channels[0].next == nullptr && channels[1].next == nullptr && channels[2].next == nullptr)
            {
                c.next = std::move (c.queued);
                c.warm = (int) (warmSeconds * sr); c.fade = 0;
            }
        }
    }
    updateLatency();
}

void KompassAudioProcessor::updateLatency()
{
    int lat = 0;
    for (auto& c : channels)                         // nur der Message-Thread tauscht die Zeiger, Lesen ist hier sicher
        for (auto* v : { c.cur.get(), c.next.get() })
            if (v != nullptr) lat = juce::jmax (lat, v->nam->getLatency());
    reserve.store (juce::jmin (lat, 4000));
    if (lat != getLatencySamples()) setLatencySamples (lat);
}

// Beide Profile zeitlich und in der Polarität aufeinander legen, damit sich beim Mischen nichts auslöscht
void KompassAudioProcessor::updateAlignment()
{
    const juce::ScopedLock sl (viewLock);
    int dA = 0, dB = 0; float sign = 1.0f;
    view.alignment = {};
    const auto& a = view.slot[0]; const auto& b = view.slot[1];
    if (a.loaded && b.loaded)
    {
        const irtools::Buf ia (a.m.impulse.begin(), a.m.impulse.end()), ib (b.m.impulse.begin(), b.m.impulse.end());
        const auto al = irtools::findAlignment (ia, ib, maxAlign);
        if (al.lag > 0) dA = al.lag; else dB = -al.lag;
        if (al.inverted) sign = -1.0f;
        view.alignment = al.lag == 0 ? u ("A und B zeitgleich")
                                     : juce::String (al.lag > 0 ? "A um " : "B um ") + num (std::abs (al.lag) / 48.0, 2) + u (" ms verzögert");
        if (al.inverted) view.alignment << u (" · Phase B gedreht");
    }
    channels[0].wantDelay = juce::roundToInt (dA * sr / 48000.0);
    channels[1].wantDelay = juce::roundToInt (dB * sr / 48000.0);
    channels[1].wantSign = sign;
}

//==============================================================================
std::vector<eq::Coeffs> KompassAudioProcessor::editFilters (bool before, double rate) const
{
    std::vector<eq::Coeffs> f;
    if (pEdit->load() < 0.5f) return f;
    const double top = rate * 0.45;
    const float lo = value (cutId (before, true)), hi = value (cutId (before, false));
    if (lo > 20.5f)     f.push_back (eq::makeHighPass (rate, lo, 0.7071));
    if (hi < 19900.0f)  f.push_back (eq::makeLowPass (rate, juce::jmin ((double) hi, top), 0.7071));
    for (int b = 0; b < numBands; ++b)
    {
        const double gain = value (bandId (before, b, "gain"));
        if (std::abs (gain) < 0.05) continue;
        const double freq = juce::jmin ((double) value (bandId (before, b, "freq")), top), q = value (bandId (before, b, "q"));
        f.push_back (b == 0 ? eq::makeLowShelf (rate, freq, q, gain) : b == 3 ? eq::makeHighShelf (rate, freq, q, gain) : eq::makePeak (rate, freq, q, gain));
    }
    return f;
}

void KompassAudioProcessor::timerCallback() { pump(); updateView (false); }

void KompassAudioProcessor::updateView (bool force)
{
    const juce::ScopedLock sl (viewLock);
    std::vector<float> snap { pBlend->load(), pPhase->load(), pEdit->load(), isNormalised() ? 1.0f : 0.0f };
    for (auto& side : chainParams) for (auto* p : side) snap.push_back (p->load());
    if (! force && snap == lastSnapshot) return;
    lastSnapshot = snap;

    // Kurve der Mischung aus den gemessenen Impulsantworten (lautes Spiel), dazu beide EQs
    const auto& a = view.slot[0]; const auto& b = view.slot[1];
    view.any = a.loaded || b.loaded;
    if (view.any)
    {
        irtools::Buf ir (kompass::impulseLength + maxAlign, 0.0f);
        const float bl = pBlend->load() * 0.01f, half = juce::MathConstants<float>::halfPi;
        const bool norm = isNormalised();
        auto add = [&] (const SlotInfo& s, float w, int delay)
        {
            if (norm) w *= juce::Decibels::decibelsToGain (targetLufs - kompass::loudnessAt (s.m, playLevel));
            for (int i = 0; i < kompass::impulseLength; ++i) ir[(size_t) (i + delay)] += w * s.m.impulse[(size_t) i];
        };
        const auto toRef = [this] (int d) { return juce::jlimit (0, maxAlign, juce::roundToInt (d * 48000.0 / sr)); };
        if (a.loaded) add (a, b.loaded ? std::cos (bl * half) : 1.0f, toRef (channels[0].wantDelay));
        if (b.loaded) add (b, (a.loaded ? std::sin (bl * half) : 1.0f) * channels[1].wantSign * (pPhase->load() > 0.5f ? -1.0f : 1.0f), toRef (channels[1].wantDelay));
        for (bool before : { true, false })
            for (auto& c : editFilters (before, 48000.0)) irtools::filter (ir, c);
        view.curve = irtools::analyse (ir, 48000.0);
    }
    else view.curve.fill (-90.0f);
    viewVersion++;
}

//==============================================================================
void KompassAudioProcessor::setLoop (bool on)
{
    const juce::ScopedLock sl (viewLock);
    if (on == looping.load()) return;
    if (on)
    {
        auto p = recorder.latest();
        ownLoop = p.getNumSamples() > 0;
        if (! ownLoop) p = live::testGuitar (sr);
        std::vector<float> fresh (p.getReadPointer (0), p.getReadPointer (0) + p.getNumSamples());
        const int f = juce::jmin ((int) (0.01 * sr), (int) fresh.size() / 2);
        for (int i = 0; i < f; ++i) { const float g = (float) i / (float) f; fresh[(size_t) i] *= g; fresh[fresh.size() - 1 - (size_t) i] *= g; }
        const juce::SpinLock::ScopedLockType spin (loopLock);
        loop.swap (fresh); loopPos = 0;
    }
    looping = on;
    viewVersion++;
}

//==============================================================================
void KompassAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const juce::ScopedLock sl (viewLock);
    const bool rateChanged = std::abs (sampleRate - sr) > 0.5;
    sr = sampleRate;
    maxBlock = juce::jmax (32, samplesPerBlock);
    if (rateChanged && looping.load()) { looping = false; }
    {
        const juce::SpinLock::ScopedLockType spin (voiceLock);
        for (auto& c : channels)
        {
            // Es läuft gerade kein Ton: das jeweils neueste Profil gilt sofort
            if (c.queued != nullptr) { c.cur = std::move (c.queued); c.next = nullptr; }
            else if (c.next != nullptr) c.cur = std::move (c.next);
            c.swapped = false; c.fade = 0; c.warm = 0;
            if (c.cur != nullptr)
            {
                c.cur->nam->prepare (sr, maxBlock);
                c.cur->gain = isNormalised() ? c.cur->norm : 1.0f;
                std::fill (c.cur->hold.begin(), c.cur->hold.end(), 0.0);
            }
            c.out.assign ((size_t) maxBlock, 0.0); c.tmp.assign ((size_t) maxBlock, 0.0);
            c.line.assign ((size_t) (sr * 0.004) + 8, 0.0); c.linePos = 0;
            c.idle = c.wake = 0; c.asleep = false; c.shift = 1.0f;
        }
    }
    updateAlignment();
    for (auto& c : channels) { c.delay = c.oldDelay = c.wantDelay; c.sign = c.oldSign = c.wantSign; }
    inD.assign ((size_t) maxBlock, 0.0);
    updateLatency();

    const bool g = gainMode && channels[2].cur != nullptr && channels[2].wanted;
    const bool a = ! g && channels[0].cur != nullptr && channels[0].wanted, b = ! g && channels[1].cur != nullptr && channels[1].wanted;
    const float bl = pBlend->load() * 0.01f * juce::MathConstants<float>::halfPi;
    auto init = [this] (juce::SmoothedValue<float>& s, float v) { s.reset (sr, 0.02); s.setCurrentAndTargetValue (v); };
    init (channels[0].weight, a ? (b ? std::cos (bl) : 1.0f) : 0.0f);
    init (channels[1].weight, b ? (a ? std::sin (bl) : 1.0f) * (pPhase->load() > 0.5f ? -1.0f : 1.0f) : 0.0f);
    init (channels[2].weight, g ? 1.0f : 0.0f);
    init (smDry, a || b || g ? 0.0f : 1.0f);
    init (smIn, juce::Decibels::decibelsToGain (pIn->load()));
    init (smOut, juce::Decibels::decibelsToGain (pOut->load()));
    init (smLoop, looping.load() ? 1.0f : 0.0f);
    for (auto& c : chains) { c.fresh = true; for (auto& s : c.s) s.reset(); }
    recorder.prepare (sr);
    gateEnv = 0; gateGain = 1; gateHold = 0; gateIsOpen = true;
    vuCoef = (float) (1.0 - std::exp (-1.0 / (0.01 * sr)));
    vuStateL = 0;
}

void KompassAudioProcessor::updateChain (int which, int n)
{
    auto& c = chains[(size_t) which];
    const auto& p = chainParams[(size_t) which];
    const bool on = pEdit->load() > 0.5f;
    const float k = c.fresh ? 1.0f : 1.0f - std::exp (-(float) n / (0.02f * (float) sr));
    const double top = sr * 0.45;
    auto glide = [k] (float& now, float target, bool log)
    {
        const float before = now;
        if (log) now = now <= 0 ? target : now * std::pow (target / now, k); else now += (target - now) * k;
        if (std::abs (now - target) < 1.0e-3f * juce::jmax (1.0f, std::abs (target))) now = target;
        return ! juce::exactlyEqual (before, now);
    };
    const bool lo = glide (c.now[0], on ? p[0]->load() : 20.0f, true) || c.fresh, hi = glide (c.now[1], on ? p[1]->load() : 20000.0f, true) || c.fresh;
    if (lo) { const bool act = c.now[0] > 20.5f; if (act && ! c.on[0]) c.s[0].reset(); c.on[0] = act; if (act) c.c[0] = eq::makeHighPass (sr, c.now[0], 0.7071); }
    if (hi) { const bool act = c.now[1] < 19900.0f; if (act && ! c.on[1]) c.s[1].reset(); c.on[1] = act; if (act) c.c[1] = eq::makeLowPass (sr, juce::jmin ((double) c.now[1], top), 0.7071); }
    for (int b = 0; b < numBands; ++b)
    {
        auto* v = &c.now[(size_t) (2 + 3 * b)];
        bool ch = glide (v[0], p[(size_t) (2 + 3 * b)]->load(), true);
        ch = glide (v[1], on ? p[(size_t) (3 + 3 * b)]->load() : 0.0f, false) || ch;
        ch = glide (v[2], p[(size_t) (4 + 3 * b)]->load(), true) || ch || c.fresh;
        if (! ch) continue;
        const size_t i = (size_t) (2 + b);
        const double f = juce::jmin ((double) v[0], top);
        c.on[i] = std::abs (v[1]) > 0.005f;
        if (! c.on[i]) { c.s[i].reset(); continue; }
        c.c[i] = b == 0 ? eq::makeLowShelf (sr, f, v[2], v[1]) : b == 3 ? eq::makeHighShelf (sr, f, v[2], v[1]) : eq::makePeak (sr, f, v[2], v[1]);
    }
    c.fresh = false;
}

double KompassAudioProcessor::runChain (int which, double x)
{
    auto& c = chains[(size_t) which];
    for (size_t i = 0; i < c.c.size(); ++i)
        if (c.on[i]) x = c.s[i].process (c.c[i], x);
    return x;
}

void KompassAudioProcessor::runVoice (Voice& v, double* in, double* out, int n, bool normalise)
{
    v.nam->process (in, out, n);
    const int late = juce::jlimit (0, (int) v.hold.size() - 1, reserve.load (std::memory_order_relaxed) - v.nam->getLatency()), size = (int) v.hold.size();
    const float target = normalise ? v.norm : 1.0f, k = 1.0f / (0.02f * (float) sr);
    for (int i = 0; i < n; ++i)
    {
        v.gain += (target - v.gain) * k * 4.0f;
        double x = out[i] * v.gain;
        v.hold[(size_t) v.holdPos] = x;
        if (late > 0) x = v.hold[(size_t) ((v.holdPos - late + size) % size)];
        v.holdPos = (v.holdPos + 1) % size;
        out[i] = x;
    }
}

void KompassAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int inCh = getTotalNumInputChannels(), outCh = getTotalNumOutputChannels(), total = buffer.getNumSamples();
    if (inCh == 0 || outCh == 0 || total == 0) return;

    float* L = buffer.getWritePointer (0);
    float* R = outCh > 1 ? buffer.getWritePointer (1) : nullptr;
    const float* inR = inCh > 1 ? buffer.getReadPointer (1) : nullptr;
    const bool loopOn = looping.load();
    if (! loopOn) recorder.feed (L, inR != nullptr ? inR : L, total);

    smIn.setTargetValue (juce::Decibels::decibelsToGain (pIn->load()));
    smOut.setTargetValue (juce::Decibels::decibelsToGain (pOut->load()));
    smLoop.setTargetValue (loopOn ? 1.0f : 0.0f);
    const bool normalise = isNormalised();
    const float gain = pGain->load() * 0.01f;
    const float gateDb = pGate->load(), gateThr = juce::Decibels::decibelsToGain (gateDb);
    const bool gateOn = gateDb > gateOff + 0.05f;
    const float gateRel = std::exp (-1.0f / (0.05f * (float) sr)), gainAtt = 1.0f - std::exp (-1.0f / (0.001f * (float) sr)), gainRel = 1.0f - std::exp (-1.0f / (0.08f * (float) sr));

    const juce::SpinLock::ScopedTryLockType vl (voiceLock);
    const juce::SpinLock::ScopedTryLockType ll (loopLock);
    float peak = 0, inPeak = 0;

    for (int pos = 0; pos < total;)
    {
        const int n = juce::jmin (maxBlock, total - pos, 128);
        updateChain (0, n); updateChain (1, n);

        // 1. Eingang: Gitarre oder Hörprobe, Pegel, EQ vor dem Amp
        for (int i = 0; i < n; ++i)
        {
            float x = inR != nullptr ? 0.5f * (L[pos + i] + inR[pos + i]) : L[pos + i];
            const float lp = smLoop.getNextValue();
            if (lp > 0.0f)
            {
                float y = 0;
                if (ll.isLocked() && ! loop.empty()) { y = loop[loopPos]; if (++loopPos >= loop.size()) loopPos = 0; }
                x += lp * (y - x);
            }
            const double v = runChain (0, (double) (x * smIn.getNextValue()));
            inD[(size_t) i] = v;
            inPeak = juce::jmax (inPeak, (float) std::abs (v));
        }

        // 2. Welche Fächer sind zu hören? Ein neues Profil zählt, sobald es sich eingespielt hat
        std::array<bool, 3> here {};
        for (size_t s = 0; s < 3; ++s)
        {
            auto& c = channels[s];
            here[s] = vl.isLocked() && c.wanted.load() && (c.cur != nullptr || (c.next != nullptr && c.warm <= 0));
        }
        if (! gainMode.load()) here[2] = false;
        if (here[2]) here[0] = here[1] = false;                      // die Gain-Reihe spielt statt A und B
        if (vl.isLocked())
        {
            const float bl = pBlend->load() * 0.01f * juce::MathConstants<float>::halfPi;
            const float wA = here[0] ? (here[1] ? std::cos (bl) : 1.0f) : 0.0f, wB = here[1] ? (here[0] ? std::sin (bl) : 1.0f) : 0.0f;
            const std::array<float, 3> want { wA < 1.0e-4f ? 0.0f : wA, wB < 1.0e-4f ? 0.0f : wB, here[2] ? 1.0f : 0.0f };
            bool wait = false;
            for (size_t s = 0; s < 3; ++s)
            {
                // Ein Profil, das der Mischregler ganz ausblendet, schläft nach 2 s; zum Aufwachen spielt es sich erst still ein
                auto& c = channels[s];
                if (want[s] > 0.0f || c.weight.isSmoothing() || std::abs (c.weight.getCurrentValue()) > 0.0f || c.next != nullptr)
                {
                    if (c.asleep) { c.asleep = false; c.wake = (int) (warmSeconds * sr); }
                    c.idle = 0;
                }
                else if ((c.idle += n) > (int) (2.0 * sr)) { c.asleep = true; c.idle = (int) (2.0 * sr); }
                if (c.wake > 0) { c.wake -= n; wait = wait || want[s] > 0.0f; }
            }
            if (! wait)
            {
                channels[0].weight.setTargetValue (want[0]);
                channels[1].weight.setTargetValue (want[1] * (pPhase->load() > 0.5f ? -1.0f : 1.0f));
                channels[2].weight.setTargetValue (want[2]);
                smDry.setTargetValue (here[0] || here[1] || here[2] ? 0.0f : 1.0f);
            }
        }

        // 3. Profile rechnen, beim Wechsel überblenden, A und B ausrichten
        for (size_t s = 0; s < 3; ++s)
        {
            auto& c = channels[s];
            if (s == 2 && vl.isLocked()) for (auto* v : { c.cur.get(), c.next.get() }) if (v != nullptr) v->nam->setGain (gain);
            std::fill (c.out.begin(), c.out.begin() + n, 0.0);
            if (! vl.isLocked() || c.asleep) continue;
            if (c.cur != nullptr && c.fade < 1.0f) runVoice (*c.cur, inD.data(), c.out.data(), n, normalise);
            if (c.next != nullptr)
            {
                runVoice (*c.next, inD.data(), c.tmp.data(), n, normalise);
                if (c.warm > 0) c.warm -= n;
                else
                {
                    const float step = c.cur != nullptr ? 1.0f / (0.02f * (float) sr) : 1.0f;
                    for (int i = 0; i < n; ++i)
                    {
                        c.fade = juce::jmin (1.0f, c.fade + step);
                        c.out[(size_t) i] += c.fade * (c.tmp[(size_t) i] - c.out[(size_t) i]);
                    }
                    if (c.fade >= 1.0f) c.swapped.store (true);
                }
            }
            if (c.shift >= 1.0f && (c.next == nullptr || c.warm <= 0))
                if (const int d = c.wantDelay.load(); d != c.delay || ! juce::exactlyEqual (c.wantSign.load(), c.sign))
                {
                    c.oldDelay = c.delay; c.oldSign = c.sign;
                    c.delay = juce::jlimit (0, (int) c.line.size() - 1, d); c.sign = c.wantSign.load(); c.shift = 0.0f;
                }
            const int size = (int) c.line.size();
            for (int i = 0; i < n; ++i)
            {
                c.line[(size_t) c.linePos] = c.out[(size_t) i];
                double y = c.sign * c.line[(size_t) ((c.linePos - c.delay + size) % size)];
                if (c.shift < 1.0f)
                {
                    c.shift = juce::jmin (1.0f, c.shift + 1.0f / (0.02f * (float) sr));
                    y = c.shift * y + (1.0f - c.shift) * c.oldSign * c.line[(size_t) ((c.linePos - c.oldDelay + size) % size)];
                }
                c.linePos = (c.linePos + 1) % size;
                c.out[(size_t) i] = y;
            }
        }

        // 4. Mischen, Gate, EQ hinter dem Amp, Ausgang
        for (int i = 0; i < n; ++i)
        {
            const double x = inD[(size_t) i];
            double y = channels[0].out[(size_t) i] * channels[0].weight.getNextValue() + channels[1].out[(size_t) i] * channels[1].weight.getNextValue()
                     + channels[2].out[(size_t) i] * channels[2].weight.getNextValue()
                     + x * smDry.getNextValue();
            if (gateOn)
            {
                gateEnv = juce::jmax ((float) std::abs (x), gateEnv * gateRel);
                if (gateEnv > gateThr) { gateIsOpen = true; gateHold = (int) (0.05 * sr); }
                else if (gateEnv < gateThr * 0.5f && --gateHold <= 0) gateIsOpen = false;
                const float t = gateIsOpen ? 1.0f : 0.0f;
                gateGain += (t - gateGain) * (t > gateGain ? gainAtt : gainRel);
                y *= gateGain;
            }
            const float o = (float) runChain (1, y) * smOut.getNextValue();
            L[pos + i] = o;
            if (R != nullptr) R[pos + i] = o;
            vuStateL += (std::abs (o) - vuStateL) * vuCoef;
            peak = juce::jmax (peak, std::abs (o));
        }
        pos += n;
    }
    vuL = vuStateL; vuR = vuStateL;
    meterL = juce::jmax (peak, meterL.load());
    meterR = juce::jmax (peak, meterR.load());
    ampInput = juce::jmax (inPeak, ampInput.load());
    gateOpen = ! gateOn || gateIsOpen;
}

//==============================================================================
void KompassAudioProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, dest);
}

void KompassAudioProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    const auto tree = juce::ValueTree::fromXml (*xml);
    apvts.replaceState (tree);
    {
        gainrun::Series g;
        const auto from = tree.getProperty ("gainreihe").toString();
        for (auto& o : juce::StringArray::fromLines (from)) if (gainrun::Step st; o.isNotEmpty() && kompass::readStep (o, st)) g.steps.push_back (std::move (st));
        g.name = tree.getProperty ("gainreiheName").toString();
        const bool on = tree.getProperty ("gainAn", false);
        setSeries (std::move (g));
        apvts.state.setProperty ("gainreihe", from, nullptr);        // auch dann behalten, wenn eine Datei gerade fehlt
        setGainMode (on);
    }
    for (int s = 0; s < 2; ++s)
    {
        const auto path = tree.getProperty (pathIds[s]).toString();
        if (path.isEmpty()) { clearProfile (s); continue; }
        if (! loadProfile (s, juce::File (path)))
        {
            const auto err = view.slot[(size_t) s].error;
            clearProfile (s);
            view.slot[(size_t) s].error = err;
        }
        apvts.state.setProperty (pathIds[s], path, nullptr);   // Pfad auch dann behalten, wenn die Datei gerade fehlt
    }
}

juce::AudioProcessorEditor* KompassAudioProcessor::createEditor() { return new kb::ScaledEditor (*this, new KompassAudioProcessorEditor (*this)); }
#ifndef KB_EMBEDDED
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new KompassAudioProcessor(); }
#endif
