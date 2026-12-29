#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "NamSlot.h"
#include "NamLibrary.h"
#include "Phrase.h"

class KompassAudioProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    static constexpr int numBands = 4;

    KompassAudioProcessor();
    ~KompassAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==========================================================================
    // Profile (Message-Thread). Beim Wechseln spielt das alte weiter, bis sich das neue eingespielt hat
    bool loadProfile (int slot, const juce::File&);
    void clearProfile (int slot);

    struct SlotInfo { bool loaded = false; juce::String name, details, error; juce::File file; kompass::Measurement m; };
    struct View
    {
        std::array<SlotInfo, 2> slot;
        irtools::Curve curve {};                     // Mischung samt EQ
        bool any = false;
        juce::String alignment;
    };
    View getView() const { const juce::ScopedLock sl (viewLock); return view; }
    std::atomic<int> viewVersion { 0 };

    // Gain-Reihe: mehrere Profile desselben Amps auf einem Regler. Im Gain-Modus ist sie statt Fach A und B zu hören
    void setSeries (gainrun::Series);                // leer = keine
    gainrun::Series getSeries() const { const juce::ScopedLock sl (viewLock); return series; }
    bool hasSeries() const { const juce::ScopedLock sl (viewLock); return ! series.isEmpty(); }
    void setGainMode (bool);
    bool isGainMode() const { return gainMode.load(); }
    std::atomic<bool> blindTest { false };           // im Blindtest immer gleich laut, egal wie der Schalter steht
    std::atomic<int> seriesVersion { 0 };

    // Hörprobe: die zuletzt gespielten Takte in Schleife
    void setLoop (bool on);
    bool isLooping() const { return looping.load(); }
    bool loopIsOwnPlaying() const { return ownLoop; }

    // EQ: "p" = vor dem Amp, "b" = dahinter
    std::vector<eq::Coeffs> editFilters (bool before, double rate) const;
    float value (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }
    static juce::String bandId (bool before, int band, const char* what) { return (before ? "p" : "b") + juce::String (band + 1) + "_" + what; }
    static juce::String cutId (bool before, bool low) { return juce::String (before ? "pre" : "") + (low ? "lowcut" : "highcut"); }

    juce::AudioProcessorValueTreeState apvts;
    kompass::Library library;
    std::atomic<float> vuL { 0 }, vuR { 0 }, meterL { 0 }, meterR { 0 };
    std::atomic<float> ampInput { 0 };               // Spitze am Eingang des Amps, für den Pegelzeiger
    std::atomic<bool> gateOpen { true };

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void timerCallback() override;
    bool isNormalised() const { return blindTest.load() || pNorm->load() > 0.5f; }
    void pump();                                     // geladene Profile an den Audio-Thread geben, alte abholen
    void updateView (bool force);
    void updateAlignment();
    void updateLatency();

    // Ein Profil im Einsatz
    struct Voice
    {
        std::unique_ptr<NamSlot> nam;
        float norm = 1.0f;                           // Ausgleich auf −18 LUFS
        std::vector<double> hold;                    // gleicht unterschiedliche Umrechnungszeiten aus
        int holdPos = 0;
        float gain = 1.0f;
    };
    struct Channel
    {
        std::unique_ptr<Voice> cur, next;            // geschützt durch voiceLock
        std::unique_ptr<Voice> queued;               // Message-Thread
        std::atomic<bool> wanted { false }, swapped { false };
        int clearTicks = 0;
        // Audio-Thread
        int warm = 0, idle = 0, wake = 0;
        bool asleep = false;
        float fade = 0;
        std::vector<double> line;                    // zeitliche Ausrichtung von A und B
        int linePos = 0, delay = 0, oldDelay = 0;
        float sign = 1, oldSign = 1, shift = 1;
        std::atomic<int> wantDelay { 0 };
        std::atomic<float> wantSign { 1.0f };
        juce::SmoothedValue<float> weight;
        std::vector<double> out, tmp;
    };
    std::array<Channel, 3> channels;                 // Fach A, Fach B, Gain-Reihe
    std::atomic<bool> gainMode { false };
    gainrun::Series series;
    juce::SpinLock voiceLock;
    juce::SmoothedValue<float> smDry, smIn, smOut;
    void runVoice (Voice&, double* in, double* out, int n, bool normalise);
    std::atomic<int> reserve { 0 };

    // EQ vor und hinter dem Amp
    struct Chain
    {
        std::array<float, 2 + 3 * numBands> now {};
        std::array<eq::Coeffs, 2 + numBands> c;
        std::array<eq::BiquadState, 2 + numBands> s;
        std::array<bool, 2 + numBands> on {};
        bool fresh = true;
    };
    std::array<Chain, 2> chains;                     // 0 = vor, 1 = hinter
    std::array<std::array<std::atomic<float>*, 2 + 3 * numBands>, 2> chainParams {};
    void updateChain (int which, int n);
    double runChain (int which, double x);

    live::PhraseRecorder recorder;
    juce::SpinLock loopLock;
    std::vector<float> loop;
    size_t loopPos = 0;
    std::atomic<bool> looping { false };
    bool ownLoop = false;
    float playLevel = -24.0f;                        // Spielpegel am Amp-Eingang (Effektivwert), Maß für „gleich laut“
    juce::SmoothedValue<float> smLoop;

    float gateEnv = 0, gateGain = 1;
    int gateHold = 0;
    bool gateIsOpen = true;

    mutable juce::CriticalSection viewLock;          // wird nie im Audio-Thread benutzt
    View view;
    std::vector<float> lastSnapshot;
    std::vector<double> inD;
    std::atomic<float>* pIn = nullptr; std::atomic<float>* pOut = nullptr; std::atomic<float>* pGate = nullptr;
    std::atomic<float>* pGain = nullptr;
    std::atomic<float>* pBlend = nullptr; std::atomic<float>* pPhase = nullptr; std::atomic<float>* pNorm = nullptr; std::atomic<float>* pEdit = nullptr;
    float vuStateL = 0, vuCoef = 0.001f;
    double sr = 48000.0;
    int maxBlock = 512;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KompassAudioProcessor)
};
