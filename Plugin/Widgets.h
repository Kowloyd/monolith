#pragma once

#include "MonolithLookAndFeel.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

// Shared UI font helper (FontOptions-based, JUCE 8+).
juce::Font uiFont (float height, bool bold = false);

// Engraved uppercase label in the panel style.
void styleEngravedLabel (juce::Label& l, const juce::String& text);

// Knob with an engraved label above and a value read-out below.
class LabeledKnob final : public juce::Component
{
public:
    LabeledKnob (juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& title);
    void resized() override;

private:
    juce::Slider slider;
    juce::Label  label;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

// One modulation-matrix slot: source, destination and a bipolar amount.
class MatrixRow final : public juce::Component
{
public:
    MatrixRow (juce::AudioProcessorValueTreeState& state, const juce::String& sourceId,
               const juce::String& destId, const juce::String& amountId);
    void resized() override;

private:
    juce::ComboBox source, dest;
    juce::Slider amount;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> sourceAttachment, destAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> amountAttachment;
};

// Choice selector with an engraved label above.
class LabeledChoice final : public juce::Component
{
public:
    LabeledChoice (juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& title);
    void resized() override;

private:
    juce::ComboBox box;
    juce::Label    label;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
};

// Vertical mixer fader with label above and value below.
class LabeledFader final : public juce::Component
{
public:
    LabeledFader (juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& title);
    void resized() override;

private:
    juce::Slider slider;
    juce::Label  label;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

// Lit push button bound to a bool parameter (ON/OFF switches).
class ParamToggle final : public juce::Component
{
public:
    ParamToggle (juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& text);
    void resized() override { button.setBounds (getLocalBounds()); }

private:
    juce::TextButton button;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
};

// Backlit needle meter with VU ballistics (0 VU = -18 dBFS RMS).
class VuMeter final : public juce::Component
{
public:
    void setLevel (float rmsLinear, float dtSeconds);
    void paint (juce::Graphics&) override;

private:
    float vu = -20.0f;
};

// Compact horizontal parameter bar: a caption above, the value inside the bar.
class ParamBar final : public juce::Component
{
public:
    ParamBar (juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& caption);
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    juce::String caption;
    juce::Slider slider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

// Vertical segmented level bar for mixer channels (-60..0 dBFS, RMS with 300 ms ballistics).
class LevelBar final : public juce::Component
{
public:
    void setLevel (float rmsLinear, float dtSeconds);
    void paint (juce::Graphics&) override;

private:
    float db = -60.0f;
};

// Small round indicator lamp.
class IndicatorLed final : public juce::Component
{
public:
    void setOn (bool shouldBeOn);
    void paint (juce::Graphics&) override;

private:
    bool on = false;
};
