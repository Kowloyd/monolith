#pragma once

#include "PluginProcessor.h"
#include "Widgets.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

// SUPERSAW page: the unison display on the left (where every saw sits: detune, level,
// stereo position, from the engine's own layout); on the right the sub-pages
// OSC (layout) · TONE (pitch, sub, fatness, noise, voices) · FILTER / AMP · SPECTRAL.
// In the Custom configuration the bars can be dragged: sideways = offset, up / down = level.

class UnisonView final : public juce::Component
{
public:
    explicit UnisonView (MonolithProcessor&);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool refresh();   // re-reads the settings; true if something changed

private:
    monolith::supersaw::SawParams read() const;
    juce::Rectangle<float> field() const { return { 0.0f, 26.0f, 260.0f, 168.0f }; }
    float rangeCents() const;
    int barAt (juce::Point<float> p) const;
    void dragTo (juce::Point<float> p);

    MonolithProcessor& processor;
    monolith::supersaw::SawParams shown;
    monolith::supersaw::SawLayout layout;
    int dragging = -1;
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
    std::vector<std::unique_ptr<juce::Component>> oscControls, toneControls, filterControls, spectralControls;
};
