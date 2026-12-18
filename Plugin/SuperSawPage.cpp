#include "SuperSawPage.h"

#include "MonolithLookAndFeel.h"

using namespace juce;
using IDs = MonolithProcessor::IDs;

namespace
{
void rule (Graphics& g, float x0, float x1, float y)
{
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (x0, y, x1, y, 1.0f);
}

float raw (MonolithProcessor& p, const char* field)
{
    return p.apvts.getRawParameterValue (MonolithProcessor::swId (field))->load();
}

String seconds (float v)
{
    return v < 0.0005f ? String ("0 ms") : (v < 1.0f ? String (roundToInt (v * 1000.0f)) + " ms" : String (v, 2) + " s");
}
} // namespace

// ============================================================================
// UnisonView
// ============================================================================

UnisonView::UnisonView (MonolithProcessor& p) : processor (p) {}

bool UnisonView::refresh()
{
    const int u = roundToInt (raw (processor, "unison"));
    const float d = raw (processor, "detune"), m = raw (processor, "mix"), s = raw (processor, "stereo");
    const int vm = (int) raw (processor, "voicemode");
    const float gl = raw (processor, "glide");
    auto same = [] (float a, float b) { return std::fabs (a - b) < 1.0e-6f; };
    if (u == unison && same (d, detune) && same (m, mix) && same (s, stereo) && vm == voiceMode && same (gl, glide))
        return false;
    unison = u; detune = d; mix = m; stereo = s; voiceMode = vm; glide = gl;
    repaint();
    return true;
}

void UnisonView::paint (Graphics& g)
{
    g.setColour (Palette::cashmere);
    g.setFont (uiFont (12.5f, true));
    g.drawText ("UNISON", Rectangle<float> (0, 0, 260, 16), Justification::centredLeft);

    const auto lay = monolith::supersaw::makeLayout (unison, detune, mix, stereo);
    float maxGain = 0.0f;
    for (int i = 0; i < lay.count; ++i)
        maxGain = std::max (maxGain, lay.gain[(size_t) i]);

    // Detune field: the scale follows the spread (+-25, +-50 or +-100 cents), centre line.
    const float outer = monolith::supersaw::detuneCents (detune) * 1.1f;
    const float range = outer <= 25.0f ? 25.0f : outer <= 50.0f ? 50.0f : 100.0f;
    const Rectangle<float> box (0, 26, 260, 168);
    g.setColour (Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (box, 4.0f);
    g.setColour (Palette::aluminium.withAlpha (0.3f));
    g.drawRoundedRectangle (box, 4.0f, 1.0f);
    const float cx = box.getCentreX(), half = box.getWidth() * 0.45f, base = box.getBottom() - 22.0f;
    g.setColour (Palette::aluminium.withAlpha (0.2f));
    g.drawLine (cx, box.getY() + 6.0f, cx, base, 1.0f);
    g.drawLine (box.getX() + 8.0f, base, box.getRight() - 8.0f, base, 1.0f);
    g.setFont (uiFont (9.5f));
    g.setColour (Palette::aluminium.withAlpha (0.6f));
    const String r (roundToInt (range));
    g.drawText (String (CharPointer_UTF8 ("\xe2\x88\x92")) + r + " ct", Rectangle<float> (box.getX() + 4, base + 4, 60, 14), Justification::centredLeft);
    g.drawText ("0", Rectangle<float> (cx - 20, base + 4, 40, 14), Justification::centred);
    g.drawText ("+" + r + " ct", Rectangle<float> (box.getRight() - 64, base + 4, 60, 14), Justification::centredRight);

    // One bar per saw: position = detune, height = level, colour brightness = stereo side.
    const float top = box.getY() + 10.0f;
    for (int i = 0; i < lay.count; ++i)
    {
        const float x = cx + half * monolith::clampf (lay.cents[(size_t) i] / range, -1.0f, 1.0f);
        const float h = maxGain > 0.0f ? (base - top) * lay.gain[(size_t) i] / maxGain : 0.0f;
        g.setColour (Palette::amber.withAlpha (0.85f));
        g.fillRoundedRectangle (x - 3.0f, base - h, 6.0f, h, 2.0f);
    }

    // Stereo field: where each saw sits, left to right.
    const Rectangle<float> field (0, 204, 260, 28);
    g.setColour (Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (field, 4.0f);
    g.setColour (Palette::aluminium.withAlpha (0.3f));
    g.drawRoundedRectangle (field, 4.0f, 1.0f);
    g.setFont (uiFont (10.0f, true));
    g.setColour (Palette::aluminium.withAlpha (0.7f));
    g.drawText ("L", field.withWidth (16.0f).translated (4, 0), Justification::centred);
    g.drawText ("R", field.withX (field.getRight() - 20.0f).withWidth (16.0f), Justification::centred);
    for (int i = 0; i < lay.count; ++i)
    {
        const float x = field.getCentreX() + (field.getWidth() * 0.5f - 24.0f) * lay.pan[(size_t) i];
        g.setColour (Palette::amber);
        g.fillEllipse (x - 4.0f, field.getCentreY() - 4.0f, 8.0f, 8.0f);
    }

    // Summary.
    g.setColour (Palette::aluminium.withAlpha (0.85f));
    g.setFont (uiFont (12.0f));
    const String saws = String (lay.count) + (lay.count == 1 ? " saw" : " saws");
    const String spread = lay.count > 1 ? String (CharPointer_UTF8 ("  \xc2\xb7  outer \xc2\xb1")) + String (monolith::supersaw::detuneCents (detune), 1) + " ct" : String();
    g.drawText (saws + spread, Rectangle<float> (0, 244, 260, 18), Justification::centredLeft);
    const String mode = monolith::supersaw::voiceModeName (static_cast<monolith::supersaw::VoiceMode> (jlimit (0, 2, voiceMode)));
    g.drawText (String ("Voices: ") + mode + (glide > 0.0005f ? String (CharPointer_UTF8 ("  \xc2\xb7  glide ")) + seconds (glide) : String()),
                Rectangle<float> (0, 266, 260, 18), Justification::centredLeft);
    g.setColour (Palette::aluminium.withAlpha (0.6f));
    g.setFont (uiFont (11.0f));
    g.drawFittedText ("Bars: detune and level of each saw. Dots: their place in the stereo field.",
                      Rectangle<int> (0, 292, 260, 34), Justification::topLeft, 2);
}

// ============================================================================
// SuperSawPage
// ============================================================================

SuperSawPage::SuperSawPage (MonolithProcessor& p, std::function<void()> onEdit) : processor (p), unisonView (p)
{
    auto& s = p.apvts;
    addAndMakeVisible (unisonView);

    const char* names[] = { "OSC", "FILTER / AMP", "SPECTRAL" };
    for (int i = 0; i < 3; ++i)
    {
        auto* b = subTabs.add (new TextButton (names[i]));
        b->setRadioGroupId (7401);
        b->setClickingTogglesState (true);
        b->onClick = [this, i] { showSubPage (i); };
        addAndMakeVisible (b);
    }
    editButton.setClickingTogglesState (false);
    editButton.onClick = std::move (onEdit);
    addAndMakeVisible (editButton);

    auto knob = [&] (std::vector<std::unique_ptr<Component>>& v, const char* f, const char* title)
    {
        v.push_back (std::make_unique<LabeledKnob> (s, MonolithProcessor::swId (f), title));
    };

    // ---- OSC ----
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "unison", "Unison" }, { "detune", "Detune" }, { "mix", "Mix" }, { "stereo", "Stereo" },
             { "drift", "Drift" }, { "octave", "Octave" }, { "semitone", "Semitone" }, { "fine", "Fine" } })
        knob (oscControls, f, title);
    knob (oscControls, "sub", "Sub");
    oscControls.push_back (std::make_unique<LabeledChoice> (s, MonolithProcessor::swId ("sub.octave"), "Sub Octave"));
    knob (oscControls, "noise", "Noise");
    knob (oscControls, "glide", "Glide");
    oscControls.push_back (std::make_unique<LabeledChoice> (s, MonolithProcessor::swId ("voicemode"), "Voices"));
    oscControls.push_back (std::make_unique<ParamToggle> (s, MonolithProcessor::swId ("retrigger"), "Retrigger"));

    // ---- FILTER / AMP ----
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "cutoff", "Cutoff" }, { "resonance", "Resonance" }, { "drive", "Drive" }, { "keytrack", "Key Track" },
             { "envamount", "Env Amount" }, { "velocity", "Velocity" },
             { "fenv.attack", "Attack" }, { "fenv.decay", "Decay" }, { "fenv.sustain", "Sustain" }, { "fenv.release", "Release" },
             { "aenv.attack", "Attack" }, { "aenv.decay", "Decay" }, { "aenv.sustain", "Sustain" }, { "aenv.release", "Release" } })
        knob (filterControls, f, title);

    // ---- SPECTRAL ----
    spectralControls.push_back (std::make_unique<ParamToggle> (s, MonolithProcessor::specId (IDs::swSpec, "on"), "Spectral"));
    spectralControls.push_back (std::make_unique<ParamToggle> (s, MonolithProcessor::specId (IDs::swSpec, "freeze"), "Freeze"));
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "mix", "Mix" }, { "blur", "Blur" }, { "shift", "Shift" }, { "contrast", "Contrast" }, { "tilt", "Tilt" } })
        spectralControls.push_back (std::make_unique<LabeledKnob> (s, MonolithProcessor::specId (IDs::swSpec, f), title));

    for (auto* v : { &oscControls, &filterControls, &spectralControls })
        for (auto& c : *v)
            addChildComponent (*c);

    unisonView.refresh();
    showSubPage (0);
    startTimerHz (30);
}

SuperSawPage::~SuperSawPage() { stopTimer(); }

void SuperSawPage::showSubPage (int index)
{
    subPage = jlimit (0, 2, index);
    subTabs[subPage]->setToggleState (true, dontSendNotification);
    for (auto& c : oscControls) c->setVisible (subPage == 0);
    for (auto& c : filterControls) c->setVisible (subPage == 1);
    for (auto& c : spectralControls) c->setVisible (subPage == 2);
    repaint();
}

void SuperSawPage::timerCallback()
{
    unisonView.refresh();
}

void SuperSawPage::resized()
{
    unisonView.setBounds (40, 0, 260, 336);
    const int tabX[] = { 316, 420, 580 }, tabW[] = { 96, 152, 132 };
    for (int i = 0; i < subTabs.size(); ++i)
        subTabs[i]->setBounds (tabX[i], 0, tabW[i], 26);
    editButton.setBounds (874, 0, 86, 26);

    // OSC: 8 knobs, then sub / noise / glide knobs and the choices.
    for (int i = 0; i < 8; ++i)
        oscControls[(size_t) i]->setBounds (316 + i * 81, 36, 78, 124);
    oscControls[8]->setBounds (316, 200, 78, 124);    // Sub
    oscControls[9]->setBounds (400, 236, 118, 48);    // Sub Octave
    oscControls[10]->setBounds (528, 200, 78, 124);   // Noise
    oscControls[11]->setBounds (612, 200, 78, 124);   // Glide
    oscControls[12]->setBounds (700, 236, 140, 48);   // Voices
    oscControls[13]->setBounds (850, 252, 110, 28);   // Retrigger

    // FILTER / AMP: filter row, then the two envelopes.
    for (int i = 0; i < 6; ++i)
        filterControls[(size_t) i]->setBounds (316 + i * 92, 36, 88, 124);
    for (int i = 0; i < 8; ++i)
        filterControls[(size_t) (6 + i)]->setBounds (316 + i * 81 + (i >= 4 ? 4 : 0), 204, 78, 124);

    spectralControls[0]->setBounds (316, 60, 120, 28);
    spectralControls[1]->setBounds (316, 100, 120, 28);
    for (size_t i = 2; i < spectralControls.size(); ++i)
        spectralControls[i]->setBounds (460 + (int) (i - 2) * 100, 40, 96, 130);
}

void SuperSawPage::paint (Graphics& g)
{
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (306.0f, 4.0f, 306.0f, 330.0f, 1.0f);

    if (subPage == 0)
    {
        rule (g, 316.0f, 960.0f, 176.0f);
        g.setColour (Palette::cashmere);
        g.setFont (uiFont (12.5f, true));
        g.drawText (CharPointer_UTF8 ("SUB  \xc2\xb7  NOISE  \xc2\xb7  VOICES"), Rectangle<float> (316, 182, 400, 16), Justification::centredLeft);
    }
    else if (subPage == 1)
    {
        rule (g, 316.0f, 960.0f, 176.0f);
        g.setColour (Palette::cashmere);
        g.setFont (uiFont (12.5f, true));
        g.drawText ("FILTER ENVELOPE", Rectangle<float> (316, 184, 300, 16), Justification::centredLeft);
        g.drawText ("AMP ENVELOPE", Rectangle<float> (644, 184, 300, 16), Justification::centredLeft);
        g.setColour (Palette::aluminium.withAlpha (0.25f));
        g.drawLine (638.0f, 190.0f, 638.0f, 326.0f, 1.0f);
    }
    else
    {
        g.setColour (Palette::aluminium.withAlpha (0.8f));
        g.setFont (uiFont (12.0f));
        g.drawFittedText (CharPointer_UTF8 ("The SuperSaw's own spectral module: freeze, blur, shift, contrast and tilt, "
                                            "with its own ON switch (as on every engine)."),
                          Rectangle<int> (316, 200, 640, 60), Justification::topLeft, 3);
    }
}
