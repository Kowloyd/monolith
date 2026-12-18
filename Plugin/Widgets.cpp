#include "Widgets.h"

#include <algorithm>
#include <cmath>

using namespace juce;

Font uiFont (float height, bool bold)
{
    Font f { FontOptions (height) };
    return bold ? f.boldened() : f;
}

void styleEngravedLabel (Label& l, const String& text)
{
    l.setText (text.toUpperCase(), dontSendNotification);
    l.setJustificationType (Justification::centred);
    l.setFont (uiFont (12.5f, true));
    l.setColour (Label::textColourId, Palette::cashmere);
    l.setInterceptsMouseClicks (false, false);
}

// ============================================================================
// LabeledKnob / LabeledChoice
// ============================================================================

LabeledKnob::LabeledKnob (AudioProcessorValueTreeState& state, const String& paramId, const String& title)
{
    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (Slider::TextBoxBelow, false, 84, 18);
    slider.setRotaryParameters (MathConstants<float>::pi * 1.2f, MathConstants<float>::pi * 2.8f, true);
    slider.setColour (Slider::textBoxOutlineColourId,    Colours::transparentBlack);
    slider.setColour (Slider::textBoxBackgroundColourId, Colours::black.withAlpha (0.35f));
    slider.setColour (Slider::textBoxTextColourId,       Palette::cashmere);
    addAndMakeVisible (slider);

    styleEngravedLabel (label, title);
    addAndMakeVisible (label);

    attachment = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (state, paramId, slider);
}

void LabeledKnob::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (18));
    slider.setBounds (r);
}

LabeledChoice::LabeledChoice (AudioProcessorValueTreeState& state, const String& paramId, const String& title)
{
    if (auto* choice = dynamic_cast<AudioParameterChoice*> (state.getParameter (paramId)))
        box.addItemList (choice->choices, 1);
    box.setJustificationType (Justification::centred);
    addAndMakeVisible (box);

    styleEngravedLabel (label, title);
    addAndMakeVisible (label);

    attachment = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (state, paramId, box);
}

void LabeledChoice::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (20));
    box.setBounds (r.removeFromTop (28));
}

// ============================================================================
// MatrixRow
// ============================================================================

MatrixRow::MatrixRow (AudioProcessorValueTreeState& state, const String& sourceId, const String& destId, const String& amountId)
{
    for (auto [box, id] : { std::pair<ComboBox*, const String*> { &source, &sourceId }, { &dest, &destId } })
    {
        if (auto* choice = dynamic_cast<AudioParameterChoice*> (state.getParameter (*id)))
            box->addItemList (choice->choices, 1);
        box->setJustificationType (Justification::centred);
        addAndMakeVisible (*box);
    }

    amount.setSliderStyle (Slider::LinearHorizontal);
    amount.setTextBoxStyle (Slider::TextBoxRight, false, 46, 20);
    amount.setColour (Slider::textBoxOutlineColourId,    Colours::transparentBlack);
    amount.setColour (Slider::textBoxBackgroundColourId, Colours::black.withAlpha (0.35f));
    amount.setColour (Slider::textBoxTextColourId,       Palette::cashmere);
    amount.setDoubleClickReturnValue (true, 0.0);
    addAndMakeVisible (amount);

    sourceAttachment = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (state, sourceId, source);
    destAttachment   = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (state, destId, dest);
    amountAttachment = std::make_unique<AudioProcessorValueTreeState::SliderAttachment>   (state, amountId, amount);
}

void MatrixRow::resized()
{
    auto r = getLocalBounds();
    source.setBounds (r.removeFromLeft (124));
    r.removeFromLeft (6);
    dest.setBounds (r.removeFromLeft (136));
    r.removeFromLeft (6);
    amount.setBounds (r);
}

// ============================================================================
// VuMeter
// ============================================================================

namespace
{
constexpr float kVuMin = -20.0f, kVuMax = 3.0f;
constexpr float kSweep = 0.85f; // radians either side of vertical

float vuToPosition (float vu)
{
    // Classic VU scale: position proportional to voltage, not to dB.
    const auto lin = [] (float db) { return std::pow (10.0f, db / 20.0f); };
    return (lin (jlimit (kVuMin, kVuMax, vu)) - lin (kVuMin)) / (lin (kVuMax) - lin (kVuMin));
}
} // namespace

void VuMeter::setLevel (float rmsLinear, float dt)
{
    const float dbfs = rmsLinear > 1.0e-6f ? 20.0f * std::log10 (rmsLinear) : -120.0f;
    const float target = jlimit (kVuMin - 2.0f, kVuMax + 1.0f, dbfs + 18.0f);
    const float coeff = 1.0f - std::exp (-dt / 0.065f);   // ~300 ms to 99 %
    vu += (target - vu) * coeff;
    repaint();
}

void VuMeter::paint (Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    // Bezel.
    g.setColour (Colour (0xff0a0b0c));
    g.fillRoundedRectangle (bounds, 8.0f);
    g.setColour (Palette::aluminium.withAlpha (0.5f));
    g.drawRoundedRectangle (bounds.reduced (1.0f), 8.0f, 1.2f);

    // Backlit face.
    const auto face = bounds.reduced (10.0f);
    g.setGradientFill (ColourGradient (Colour (0xfff3dca5), face.getCentreX(), face.getY(),
                                       Palette::amber, face.getCentreX(), face.getBottom(), false));
    g.fillRoundedRectangle (face, 4.0f);

    Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (face.toNearestInt());

    const Point<float> pivot { face.getCentreX(), face.getBottom() + face.getHeight() * 0.45f };
    const float radius = face.getHeight() * 1.12f;
    auto angleFor = [] (float vuValue) { return -kSweep + 2.0f * kSweep * vuToPosition (vuValue); };
    auto pointAt = [&] (float r, float a) { return Point<float> (pivot.x + r * std::sin (a), pivot.y - r * std::cos (a)); };

    // Red zone above 0 VU.
    {
        Path red;
        red.addCentredArc (pivot.x, pivot.y, radius * 0.93f, radius * 0.93f, 0.0f, angleFor (0.0f), angleFor (kVuMax), true);
        g.setColour (Palette::terracotta);
        g.strokePath (red, PathStrokeType (5.0f));
    }

    // Scale arc, ticks and numbers.
    {
        Path scale;
        scale.addCentredArc (pivot.x, pivot.y, radius * 0.90f, radius * 0.90f, 0.0f, angleFor (kVuMin), angleFor (kVuMax), true);
        g.setColour (Colour (0xff2a2016));
        g.strokePath (scale, PathStrokeType (1.2f));

        const int ticks[] = { -20, -10, -7, -5, -3, -2, -1, 0, 1, 2, 3 };
        const int labelled[] = { -20, -10, -7, -5, -3, 0, 3 };
        g.setFont (uiFont (11.0f, true));
        for (int t : ticks)
        {
            const float a = angleFor ((float) t);
            g.drawLine (Line<float> (pointAt (radius * 0.90f, a), pointAt (radius * 0.97f, a)), 1.2f);

            if (std::find (std::begin (labelled), std::end (labelled), t) != std::end (labelled))
            {
                const auto p = pointAt (radius * 1.04f, a);
                const String txt = t > 0 ? "+" + String (t) : String (t);
                g.drawText (txt, Rectangle<float> (p.x - 16.0f, p.y - 8.0f, 32.0f, 14.0f), Justification::centred);
            }
        }
    }

    g.setColour (Colour (0xff2a2016));
    g.setFont (uiFont (13.0f, true));
    g.drawText ("LEVEL", face.withTrimmedTop (face.getHeight() * 0.52f).withHeight (18.0f), Justification::centred);

    // Needle.
    const float a = angleFor (vu);
    g.setColour (Colour (0xff151515));
    g.drawLine (Line<float> (pointAt (radius * 0.35f, a), pointAt (radius * 0.99f, a)), 1.8f);
}

// ============================================================================
// IndicatorLed
// ============================================================================

void IndicatorLed::setOn (bool shouldBeOn)
{
    if (on != shouldBeOn)
    {
        on = shouldBeOn;
        repaint();
    }
}

void IndicatorLed::paint (Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (2.0f);
    if (on)
    {
        g.setColour (Palette::amber.withAlpha (0.35f));
        g.fillEllipse (r.expanded (1.5f));
        g.setGradientFill (ColourGradient (Colour (0xffffe2a0), r.getCentreX() - 2.0f, r.getCentreY() - 2.0f,
                                           Palette::amber, r.getRight(), r.getBottom(), true));
    }
    else
    {
        g.setGradientFill (ColourGradient (Colour (0xff5a4a32), r.getCentreX() - 2.0f, r.getCentreY() - 2.0f,
                                           Colour (0xff2a2218), r.getRight(), r.getBottom(), true));
    }
    g.fillEllipse (r);
    g.setColour (Colours::black.withAlpha (0.6f));
    g.drawEllipse (r, 1.0f);
}


// ============================================================================
// LabeledFader / ParamToggle
// ============================================================================

LabeledFader::LabeledFader (AudioProcessorValueTreeState& state, const String& paramId, const String& title)
{
    slider.setSliderStyle (Slider::LinearVertical);
    slider.setTextBoxStyle (Slider::TextBoxBelow, false, 76, 18);
    slider.setColour (Slider::textBoxOutlineColourId,    Colours::transparentBlack);
    slider.setColour (Slider::textBoxBackgroundColourId, Colours::black.withAlpha (0.35f));
    slider.setColour (Slider::textBoxTextColourId,       Palette::cashmere);
    addAndMakeVisible (slider);

    styleEngravedLabel (label, title);
    addAndMakeVisible (label);

    attachment = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (state, paramId, slider);
}

void LabeledFader::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (18));
    slider.setBounds (r);
}

ParamToggle::ParamToggle (AudioProcessorValueTreeState& state, const String& paramId, const String& text)
{
    button.setButtonText (text.toUpperCase());
    button.setClickingTogglesState (true);
    addAndMakeVisible (button);
    attachment = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (state, paramId, button);
}

// ============================================================================
// LevelBar
// ============================================================================

void LevelBar::setLevel (float rmsLinear, float dt)
{
    const float target = rmsLinear > 1.0e-6f ? jlimit (-60.0f, 0.0f, 20.0f * std::log10 (rmsLinear)) : -60.0f;
    db += (target - db) * (1.0f - std::exp (-dt / 0.065f));
    repaint();
}

void LevelBar::paint (Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour (Colours::black.withAlpha (0.55f));
    g.fillRoundedRectangle (r, 2.0f);

    constexpr int segments = 24;
    const float segH = (r.getHeight() - 4.0f) / (float) segments;
    const int lit = roundToInt ((db + 60.0f) / 60.0f * (float) segments);
    for (int i = 0; i < segments; ++i)
    {
        const float y = r.getBottom() - 2.0f - segH * (float) (i + 1);
        const auto seg = Rectangle<float> (r.getX() + 2.0f, y + 1.0f, r.getWidth() - 4.0f, segH - 2.0f);
        const Colour c = i >= segments - 3 ? Palette::terracotta : (i >= segments - 8 ? Palette::amber : Palette::cashmere);
        g.setColour (i < lit ? c : c.withAlpha (0.12f));
        g.fillRect (seg);
    }
}


// ============================================================================
// ParamBar
// ============================================================================

ParamBar::ParamBar (AudioProcessorValueTreeState& state, const String& paramId, const String& c) : caption (c)
{
    slider.setSliderStyle (Slider::LinearBar);
    slider.setColour (Slider::trackColourId, Palette::petrolBlue.withAlpha (0.6f));
    slider.setColour (Slider::backgroundColourId, Colours::black.withAlpha (0.45f));
    slider.setColour (Slider::textBoxTextColourId, Palette::cashmere);
    slider.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    slider.setVelocityBasedMode (true);
    addAndMakeVisible (slider);
    attachment = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (state, paramId, slider);
    slider.updateText();
}

void ParamBar::resized() { slider.setBounds (getLocalBounds().withTrimmedTop (16)); }

void ParamBar::paint (Graphics& g)
{
    g.setColour (Palette::cashmere.withAlpha (0.85f));
    g.setFont (uiFont (10.5f, true));
    g.drawText (caption.toUpperCase(), getLocalBounds().removeFromTop (14), Justification::centredLeft);
}
