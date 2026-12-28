#pragma once

#include "PluginProcessor.h"
#include "VintageUI.h"

namespace kompass
{
// Gain-Reihe bauen und anhören: mehrere Profile desselben Amps, dazwischen wandert die Zerre stufenlos
class GainView : public juce::Component, private juce::Timer
{
public:
    GainView (KompassAudioProcessor&, VintageLookAndFeel&);
    ~GainView() override { stopTimer(); }

    std::function<void()> onAdd, onFind, onSave;                     // Profil aus dem Fach dazu, Reihe suchen, sichern
    std::function<void (const juce::String& origin)> onShow;         // Stufe ins Fach laden
    void refresh();
    void setInputLevel (float peakDb);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void visibilityChanged() override { if (isVisible()) { refresh(); startTimerHz (30); } else stopTimer(); }
    static juce::StringArray shortNames (const std::vector<gainrun::Step>&);

private:
    void timerCallback() override;
    void setPosition (float x);
    void stepMenu (int);
    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (12.0f).withTrimmedTop (42.0f).withTrimmedBottom (118.0f).withTrimmedLeft (34.0f); }
    juce::Rectangle<float> track() const { return getLocalBounds().toFloat().reduced (70.0f, 12.0f).removeFromBottom (78.0f); }
    float stepX (int i) const { const auto t = track(); const int n = (int) series.steps.size(); return n < 2 ? t.getCentreX() : t.getX() + t.getWidth() * (float) i / (float) (n - 1); }

    KompassAudioProcessor& proc;
    VintageLookAndFeel& lnf;
    gainrun::Series series;                                          // ohne die Profile selbst, nur Namen und Messwerte
    juce::StringArray names;
    std::vector<bool> rough;                                         // passen zwei Nachbarn schlecht zusammen?
    juce::TextButton addBtn, findBtn, clearBtn, saveBtn;
    int seen = -1;
    float shown = -1, level = -100, held = -100;
    bool dragging = false;
};
} // namespace kompass
