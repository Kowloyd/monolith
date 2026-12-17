#include "MonolithLookAndFeel.h"

#include <cmath>

using namespace juce;

MonolithLookAndFeel::MonolithLookAndFeel()
{
    setColour (Slider::textBoxTextColourId,       Palette::cashmere);
    setColour (Slider::textBoxBackgroundColourId, Palette::darkGraphite);
    setColour (Slider::textBoxOutlineColourId,    Colours::transparentBlack);
    setColour (Slider::textBoxHighlightColourId,  Palette::petrolBlue);
    setColour (Label::textColourId,               Palette::cashmere);
    setColour (ComboBox::backgroundColourId,      Palette::darkGraphite);
    setColour (ComboBox::textColourId,            Palette::cashmere);
    setColour (ComboBox::outlineColourId,         Palette::aluminium.withAlpha (0.4f));
    setColour (ComboBox::arrowColourId,           Palette::amber);
    setColour (PopupMenu::backgroundColourId,     Palette::darkGraphite);
    setColour (PopupMenu::textColourId,           Palette::cashmere);
    setColour (PopupMenu::highlightedBackgroundColourId, Palette::petrolBlue);
    setColour (PopupMenu::highlightedTextColourId, Colours::white);
}

static Point<float> onCircle (Point<float> centre, float radius, float angle)
{
    // JUCE rotary angles: 0 = 12 o'clock, increasing clockwise.
    return { centre.x + radius * std::sin (angle), centre.y - radius * std::cos (angle) };
}

void MonolithLookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int width, int height,
                                            float sliderPos, float startAngle, float endAngle, Slider&)
{
    const auto bounds = Rectangle<int> (x, y, width, height).toFloat().reduced (4.0f);
    const float radius = jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const float angle = startAngle + sliderPos * (endAngle - startAngle);

    // Printed scale: 11 tick marks around the knob.
    for (int i = 0; i <= 10; ++i)
    {
        const float a = startAngle + (endAngle - startAngle) * static_cast<float> (i) / 10.0f;
        const bool major = (i % 5) == 0;
        g.setColour (Palette::cashmere.withAlpha (major ? 0.9f : 0.5f));
        g.drawLine (Line<float> (onCircle (centre, radius * 0.86f, a), onCircle (centre, radius * (major ? 1.0f : 0.95f), a)),
                    major ? 1.6f : 1.0f);
    }

    // Value arc (amber), just inside the scale.
    {
        Path arc;
        arc.addCentredArc (centre.x, centre.y, radius * 0.80f, radius * 0.80f, 0.0f, startAngle, angle, true);
        g.setColour (Palette::amber.withAlpha (0.85f));
        g.strokePath (arc, PathStrokeType (2.0f, PathStrokeType::curved, PathStrokeType::rounded));
    }

    // Skirt: dark machined base.
    const float skirtR = radius * 0.72f;
    g.setGradientFill (ColourGradient (Colour (0xff3a3d3e), centre.x, centre.y - skirtR,
                                       Colour (0xff0d0f10), centre.x, centre.y + skirtR, false));
    g.fillEllipse (centre.x - skirtR, centre.y - skirtR, skirtR * 2.0f, skirtR * 2.0f);

    // Cap: brushed aluminium, light from the top left.
    const float capR = radius * 0.56f;
    g.setGradientFill (ColourGradient (Colour (0xfff4f4f3), centre.x - capR * 0.7f, centre.y - capR * 0.7f,
                                       Colour (0xff7d8081), centre.x + capR * 0.8f, centre.y + capR * 0.8f, false));
    g.fillEllipse (centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f);

    // Knurled edge.
    g.setColour (Colours::black.withAlpha (0.25f));
    for (int i = 0; i < 48; ++i)
    {
        const float a = MathConstants<float>::twoPi * static_cast<float> (i) / 48.0f;
        g.drawLine (Line<float> (onCircle (centre, capR * 0.90f, a), onCircle (centre, capR, a)), 0.8f);
    }
    g.setColour (Colours::black.withAlpha (0.5f));
    g.drawEllipse (centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f, 1.0f);

    // Pointer line.
    g.setColour (Colour (0xff141617));
    g.drawLine (Line<float> (onCircle (centre, capR * 0.18f, angle), onCircle (centre, capR * 0.92f, angle)), 3.0f);
}

void MonolithLookAndFeel::drawComboBox (Graphics& g, int width, int height, bool,
                                        int, int, int, int, ComboBox& box)
{
    const auto r = Rectangle<int> (0, 0, width, height).toFloat().reduced (0.5f);
    g.setColour (box.findColour (ComboBox::backgroundColourId));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (box.findColour (ComboBox::outlineColourId));
    g.drawRoundedRectangle (r, 4.0f, 1.0f);

    Path arrow;
    const float cx = static_cast<float> (width) - 14.0f, cy = static_cast<float> (height) * 0.5f;
    arrow.addTriangle (cx - 4.0f, cy - 2.0f, cx + 4.0f, cy - 2.0f, cx, cy + 3.0f);
    g.setColour (box.findColour (ComboBox::arrowColourId));
    g.fillPath (arrow);
}

// Rectangular push button with a lit lamp strip, like hardware switches.
void MonolithLookAndFeel::drawButtonBackground (Graphics& g, Button& b, const Colour&, bool isMouseOver, bool isButtonDown)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState();

    g.setGradientFill (ColourGradient (Colour (0xff3b3e3f), r.getX(), r.getY(), Colour (0xff1c1f20), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle (r, 3.0f);
    if (isButtonDown || isMouseOver)
    {
        g.setColour (Colours::white.withAlpha (isButtonDown ? 0.08f : 0.04f));
        g.fillRoundedRectangle (r, 3.0f);
    }
    g.setColour (Palette::aluminium.withAlpha (0.5f));
    g.drawRoundedRectangle (r, 3.0f, 1.0f);

    // Lamp on the left (momentary action buttons have none).
    if ((bool) b.getProperties()["noLamp"])
        return;
    const auto lamp = Rectangle<float> (r.getX() + 8.0f, r.getCentreY() - 4.0f, 8.0f, 8.0f);
    if (on)
    {
        g.setColour (Palette::amber.withAlpha (0.35f));
        g.fillEllipse (lamp.expanded (2.0f));
        g.setColour (Palette::amber);
    }
    else
    {
        g.setColour (Colour (0xff4a3e2c));
    }
    g.fillEllipse (lamp);
}

void MonolithLookAndFeel::drawButtonText (Graphics& g, TextButton& b, bool, bool)
{
    auto area = (bool) b.getProperties()["noLamp"] ? b.getLocalBounds()
                                                   : b.getLocalBounds().withTrimmedLeft (b.getWidth() < 80 ? 16 : 22);
    const String phase = b.getProperties()["phase"].toString();

    if (! b.isEnabled() && phase.isNotEmpty())
    {
        // Page not built yet: dimmed name plus the phase it arrives in.
        g.setFont (Font (FontOptions (12.5f)).boldened());
        g.setColour (Palette::aluminium.withAlpha (0.35f));
        g.drawText (b.getButtonText(), area.withTrimmedRight (34), Justification::centred);
        g.setFont (Font (FontOptions (10.5f)));
        g.setColour (Palette::amber.withAlpha (0.55f));
        g.drawText (phase, area.removeFromRight (36), Justification::centred);
        return;
    }

    g.setFont (Font (FontOptions (12.5f)).boldened());
    g.setColour (b.getToggleState() || (bool) b.getProperties()["noLamp"] ? Palette::cashmere : Palette::aluminium.withAlpha (0.7f));
    g.drawText (b.getButtonText(), area, Justification::centred);
}

// Vertical mixer fader: dark groove, amber level from the bottom, machined cap.
void MonolithLookAndFeel::drawLinearSlider (Graphics& g, int x, int y, int width, int height,
                                            float sliderPos, float minSliderPos, float maxSliderPos,
                                            Slider::SliderStyle style, Slider& slider)
{
    if (style == Slider::LinearHorizontal)
    {
        // Thin groove; the amber fill starts at zero (the centre for bipolar ranges).
        const auto b = Rectangle<int> (x, y, width, height).toFloat();
        const float cy = b.getCentreY();
        const auto groove = Rectangle<float> (b.getX() + 4.0f, cy - 2.0f, b.getWidth() - 8.0f, 4.0f);
        g.setColour (Colours::black.withAlpha (0.7f));
        g.fillRoundedRectangle (groove, 2.0f);

        const double zeroValue = jlimit (slider.getMinimum(), slider.getMaximum(), 0.0);
        const float zeroX = (float) slider.getPositionOfValue (zeroValue);
        g.setColour (Palette::amber.withAlpha (0.8f));
        g.fillRect (Rectangle<float>::leftTopRightBottom (jmin (zeroX, sliderPos), cy - 2.0f, jmax (zeroX, sliderPos), cy + 2.0f));
        g.setColour (Palette::cashmere.withAlpha (0.5f));
        g.drawLine (zeroX, cy - 6.0f, zeroX, cy + 6.0f, 1.0f);

        const auto cap = Rectangle<float> (sliderPos - 5.0f, cy - 9.0f, 10.0f, 18.0f);
        g.setGradientFill (ColourGradient (Colour (0xffeeeeed), cap.getX(), cap.getY(), Colour (0xff7d8081), cap.getX(), cap.getBottom(), false));
        g.fillRoundedRectangle (cap, 2.5f);
        g.setColour (Colours::black.withAlpha (0.55f));
        g.drawRoundedRectangle (cap, 2.5f, 1.0f);
        return;
    }

    if (style != Slider::LinearVertical)
    {
        LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, minSliderPos, maxSliderPos, style, slider);
        return;
    }

    const auto bounds = Rectangle<int> (x, y, width, height).toFloat();
    const float cx = bounds.getCentreX();

    // Scale marks.
    g.setColour (Palette::cashmere.withAlpha (0.35f));
    for (int i = 0; i <= 10; ++i)
    {
        const float ty = bounds.getY() + 8.0f + (bounds.getHeight() - 16.0f) * (float) i / 10.0f;
        const float len = (i % 5 == 0) ? 10.0f : 6.0f;
        g.drawLine (cx - 12.0f - len, ty, cx - 12.0f, ty, 1.0f);
    }

    // Groove and level.
    const auto groove = Rectangle<float> (cx - 2.5f, bounds.getY() + 6.0f, 5.0f, bounds.getHeight() - 12.0f);
    g.setColour (Colours::black.withAlpha (0.7f));
    g.fillRoundedRectangle (groove, 2.5f);
    g.setColour (Palette::amber.withAlpha (0.75f));
    g.fillRoundedRectangle (groove.withTop (sliderPos), 2.5f);

    // Cap.
    const auto cap = Rectangle<float> (cx - 13.0f, sliderPos - 9.0f, 26.0f, 18.0f);
    g.setGradientFill (ColourGradient (Colour (0xffeeeeed), cap.getX(), cap.getY(), Colour (0xff7d8081), cap.getX(), cap.getBottom(), false));
    g.fillRoundedRectangle (cap, 3.0f);
    g.setColour (Colours::black.withAlpha (0.55f));
    g.drawRoundedRectangle (cap, 3.0f, 1.0f);
    g.setColour (Colour (0xff141617));
    g.drawLine (cap.getX() + 3.0f, cap.getCentreY(), cap.getRight() - 3.0f, cap.getCentreY(), 2.0f);
}

Font MonolithLookAndFeel::getComboBoxFont (ComboBox&)
{
    return Font (FontOptions (14.0f));
}

Font MonolithLookAndFeel::getLabelFont (Label& label)
{
    return label.getFont();
}
