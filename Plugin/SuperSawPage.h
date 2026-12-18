#pragma once

#include "PluginProcessor.h"
#include "Widgets.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

// SUPERSAW page: the unison display on the left (where every saw sits: detune,
// level, stereo position); on the right the sub-pages OSC · FILTER / AMP · SPECTRAL.

class UnisonView final : public juce::Component
{
public:
    explicit UnisonView (MonolithProcessor&);
    void paint (juce::Graphics&) override;
    bool refresh();   // re-reads the settings; true if something changed

private:
    MonolithProcessor& processor;
    int unison = 0, voiceMode = 0;
    float detune = -1.0f, mix = -1.0f, stereo = -1.0f, glide = -1.0f;
};

class SuperSawPage final : public juce::Component, private juce::Timer
{
public:
    SuperSawPage (MonolithProcessor&, std::function<void()> onEdit);
    ~SuperSawPage() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void showSubPage (int index);
    void updateNow() { timerCallback(); }

private:
    void timerCallback() override;

    MonolithProcessor& processor;
    UnisonView unisonView;
    juce::OwnedArray<juce::TextButton> subTabs;
    juce::TextButton editButton { "EDIT" };
    int subPage = 0;
    std::vector<std::unique_ptr<juce::Component>> oscControls, filterControls, spectralControls;
};
