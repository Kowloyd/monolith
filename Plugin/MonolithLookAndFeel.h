#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

// MONOLITH visual identity: dark hardware faceplate, machined metal knobs,
// engraved Cashmere labels, Amber indicators. All drawn as vectors so every
// zoom level and High-DPI screen stays sharp.
namespace Palette
{
    const juce::Colour anthracite   { 0xff292c2d };
    const juce::Colour darkGraphite { 0xff191c1d };
    const juce::Colour cashmere     { 0xffc4b8a5 };
    const juce::Colour terracotta   { 0xffb66a4c };
    const juce::Colour petrolBlue   { 0xff24545d };
    const juce::Colour aluminium    { 0xffa7aaab };
    const juce::Colour amber        { 0xffd5a04b };
}

class MonolithLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    MonolithLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                           juce::Slider&) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOver, bool isButtonDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool isMouseOver, bool isButtonDown) override;

    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;

    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getLabelFont (juce::Label&) override;
};
