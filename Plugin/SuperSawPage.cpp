#include "SuperSawPage.h"

#include "MonolithLookAndFeel.h"

using namespace juce;
using IDs = MonolithProcessor::IDs;
namespace sw = monolith::supersaw;

namespace
{
void rule (Graphics& g, float x0, float x1, float y)
{
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (x0, y, x1, y, 1.0f);
}

String seconds (float v)
{
    return v < 0.0005f ? String ("0 ms") : (v < 1.0f ? String (roundToInt (v * 1000.0f)) + " ms" : String (v, 2) + " s");
}

bool same (const sw::SawParams& a, const sw::SawParams& b)
{
    auto eq = [] (float x, float y) { return std::fabs (x - y) < 1.0e-6f; };
    if (a.config != b.config || a.voiceMode != b.voiceMode || ! eq (a.density, b.density) || ! eq (a.detune, b.detune)
        || ! eq (a.spread, b.spread) || ! eq (a.mix, b.mix) || ! eq (a.width, b.width) || ! eq (a.glide, b.glide))
        return false;
    for (int k = 0; k < sw::kMaxSaws; ++k)
        if (! eq (a.custom.offset[(size_t) k], b.custom.offset[(size_t) k]) || ! eq (a.custom.level[(size_t) k], b.custom.level[(size_t) k]))
            return false;
    return true;
}
} // namespace

// ============================================================================
// UnisonView
// ============================================================================

UnisonView::UnisonView (MonolithProcessor& p) : processor (p)
{
    shown.density = -1.0f;   // forces the first refresh
}

sw::SawParams UnisonView::read() const
{
    auto raw = [this] (const char* f) { return processor.apvts.getRawParameterValue (MonolithProcessor::swId (f))->load(); };
    sw::SawParams p;
    p.config = static_cast<sw::SawConfig> (jlimit (0, (int) sw::SawConfig::Count - 1, (int) raw ("config")));
    p.density = raw ("density");
    p.detune = raw ("detune");
    p.spread = raw ("spread");
    p.mix = raw ("mix");
    p.width = raw ("stereo");
    p.voiceMode = static_cast<sw::VoiceMode> (jlimit (0, 2, (int) raw ("voicemode")));
    p.glide = raw ("glide");
    p.custom = processor.customTable();
    return p;
}

bool UnisonView::refresh()
{
    const auto p = read();
    if (same (p, shown))
        return false;
    shown = p;
    layout = sw::makeLayout (shown);
    repaint();
    return true;
}

float UnisonView::rangeCents() const
{
    if (shown.config == sw::SawConfig::Custom)
        return std::max (1.0f, sw::detuneCents (shown.detune));   // the table's -1..1 fills the field
    const float outer = layout.outerCents * 1.1f;
    return outer <= 25.0f ? 25.0f : outer <= 50.0f ? 50.0f : 100.0f;
}

int UnisonView::barAt (Point<float> pt) const
{
    const auto box = field();
    const float cx = box.getCentreX(), half = box.getWidth() * 0.45f, range = rangeCents();
    int best = -1;
    float bestDist = 9.0f;
    for (int i = 0; i < layout.count; ++i)
    {
        const float x = cx + half * monolith::clampf (layout.cents[(size_t) i] / range, -1.0f, 1.0f);
        if (std::fabs (pt.x - x) < bestDist) { bestDist = std::fabs (pt.x - x); best = i; }
    }
    return best;
}

void UnisonView::mouseDown (const MouseEvent& e)
{
    dragging = shown.config == sw::SawConfig::Custom && field().contains (e.position) ? barAt (e.position) : -1;
    if (dragging >= 0)
        dragTo (e.position);
}

void UnisonView::mouseDrag (const MouseEvent& e)
{
    if (dragging >= 0)
        dragTo (e.position);
}

void UnisonView::mouseUp (const MouseEvent&) { dragging = -1; }

void UnisonView::dragTo (Point<float> pt)
{
    const auto box = field();
    const float cx = box.getCentreX(), half = box.getWidth() * 0.45f;
    const float base = box.getBottom() - 22.0f, top = box.getY() + 10.0f;
    auto t = processor.sawCustom();
    t.setProperty ("o" + String (dragging), jlimit (-1.0f, 1.0f, (pt.x - cx) / half), nullptr);
    t.setProperty ("l" + String (dragging), jlimit (0.0f, 1.0f, (base - pt.y) / (base - top)), nullptr);
    processor.sawCustomChanged();
    refresh();
}

void UnisonView::paint (Graphics& g)
{
    g.setColour (Palette::cashmere);
    g.setFont (uiFont (12.5f, true));
    g.drawText ("UNISON", Rectangle<float> (0, 0, 260, 16), Justification::centredLeft);
    g.setColour (Palette::aluminium.withAlpha (0.8f));
    g.setFont (uiFont (11.5f));
    g.drawText (sw::sawConfigName (shown.config), Rectangle<float> (0, 0, 260, 16), Justification::centredRight);

    // Raw level of each bar (before power normalisation) so the shape reads clearly.
    float maxGain = 0.0f;
    for (int i = 0; i < layout.count; ++i)
        maxGain = std::max (maxGain, layout.gain[(size_t) i]);

    const auto box = field();
    const float range = rangeCents();
    g.setColour (Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (box, 4.0f);
    g.setColour (Palette::aluminium.withAlpha (shown.config == sw::SawConfig::Custom ? 0.6f : 0.3f));
    g.drawRoundedRectangle (box, 4.0f, 1.0f);
    const float cx = box.getCentreX(), half = box.getWidth() * 0.45f, base = box.getBottom() - 22.0f;
    g.setColour (Palette::aluminium.withAlpha (0.2f));
    g.drawLine (cx, box.getY() + 6.0f, cx, base, 1.0f);
    g.drawLine (box.getX() + 8.0f, base, box.getRight() - 8.0f, base, 1.0f);
    g.setFont (uiFont (9.5f));
    g.setColour (Palette::aluminium.withAlpha (0.6f));
    const String r (range, range < 10.0f ? 1 : 0);
    g.drawText (String (CharPointer_UTF8 ("\xe2\x88\x92")) + r + " ct", Rectangle<float> (box.getX() + 4, base + 4, 60, 14), Justification::centredLeft);
    g.drawText ("0", Rectangle<float> (cx - 20, base + 4, 40, 14), Justification::centred);
    g.drawText ("+" + r + " ct", Rectangle<float> (box.getRight() - 64, base + 4, 60, 14), Justification::centredRight);

    // One bar per saw: position = detune, height = level.
    const float top = box.getY() + 10.0f;
    for (int i = 0; i < layout.count; ++i)
    {
        const float x = cx + half * monolith::clampf (layout.cents[(size_t) i] / range, -1.0f, 1.0f);
        const float h = maxGain > 0.0f ? (base - top) * layout.gain[(size_t) i] / maxGain : 0.0f;
        g.setColour (Palette::amber.withAlpha (i == dragging ? 1.0f : 0.85f));
        g.fillRoundedRectangle (x - 2.5f, base - h, 5.0f, h, 2.0f);
    }

    // Stereo field.
    const Rectangle<float> stereo (0, 204, 260, 28);
    g.setColour (Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (stereo, 4.0f);
    g.setColour (Palette::aluminium.withAlpha (0.3f));
    g.drawRoundedRectangle (stereo, 4.0f, 1.0f);
    g.setFont (uiFont (10.0f, true));
    g.setColour (Palette::aluminium.withAlpha (0.7f));
    g.drawText ("L", stereo.withWidth (16.0f).translated (4, 0), Justification::centred);
    g.drawText ("R", stereo.withX (stereo.getRight() - 20.0f).withWidth (16.0f), Justification::centred);
    for (int i = 0; i < layout.count; ++i)
    {
        const float x = stereo.getCentreX() + (stereo.getWidth() * 0.5f - 24.0f) * layout.pan[(size_t) i];
        g.setColour (Palette::amber.withAlpha (layout.gain[(size_t) i] > 1.0e-3f ? 1.0f : 0.3f));
        g.fillEllipse (x - 3.5f, stereo.getCentreY() - 3.5f, 7.0f, 7.0f);
    }

    // Summary.
    g.setColour (Palette::aluminium.withAlpha (0.85f));
    g.setFont (uiFont (12.0f));
    const float d = shown.density;
    const String saws = (std::fabs (d - std::round (d)) < 0.01f ? String (roundToInt (d)) : String (d, 2)) + " saws";
    g.drawText (saws + String (CharPointer_UTF8 ("  \xc2\xb7  outer \xc2\xb1")) + String (layout.outerCents, 1) + " ct",
                Rectangle<float> (0, 244, 260, 18), Justification::centredLeft);
    g.drawText (String ("Voices: ") + sw::voiceModeName (shown.voiceMode)
                    + (shown.glide > 0.0005f ? String (CharPointer_UTF8 ("  \xc2\xb7  glide ")) + seconds (shown.glide) : String()),
                Rectangle<float> (0, 266, 260, 18), Justification::centredLeft);
    g.setColour (Palette::aluminium.withAlpha (0.6f));
    g.setFont (uiFont (11.0f));
    g.drawFittedText (shown.config == sw::SawConfig::Custom
                          ? String ("Custom: drag a bar sideways for its detune, up or down for its level.")
                          : String ("Bars: detune and level of each saw. Dots: their place in the stereo field."),
                      Rectangle<int> (0, 292, 260, 34), Justification::topLeft, 2);
}

// ============================================================================
// SuperSawPage
// ============================================================================

SuperSawPage::SuperSawPage (MonolithProcessor& p, std::function<void()> onEdit) : processor (p), unisonView (p)
{
    auto& s = p.apvts;
    addAndMakeVisible (unisonView);

    const char* names[] = { "OSC", "TONE", "FILTER / AMP", "SPECTRAL" };
    for (int i = 0; i < 4; ++i)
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
    auto choice = [&] (std::vector<std::unique_ptr<Component>>& v, const char* f, const char* title)
    {
        v.push_back (std::make_unique<LabeledChoice> (s, MonolithProcessor::swId (f), title));
    };
    auto toggle = [&] (std::vector<std::unique_ptr<Component>>& v, const char* f, const char* title)
    {
        v.push_back (std::make_unique<ParamToggle> (s, MonolithProcessor::swId (f), title));
    };

    // ---- OSC: the layout ----
    choice (oscControls, "config", "Config");
    toggle (oscControls, "retrigger", "Phase Reset");
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "density", "Density" }, { "detune", "Detune" }, { "spread", "Spread" }, { "mix", "Mix" },
             { "stereo", "Width" }, { "random", "Random" }, { "drift", "Drift" } })
        knob (oscControls, f, title);

    // ---- TONE ----
    for (const auto& [f, title] : std::initializer_list<std::pair<const char*, const char*>> {
             { "octave", "Octave" }, { "semitone", "Semitone" }, { "fine", "Fine" }, { "fatness", "Fatness" },
             { "sub", "Sub" }, { "noise", "Noise" }, { "glide", "Glide" } })
        knob (toneControls, f, title);
    choice (toneControls, "sub.octave", "Sub Octave");
    choice (toneControls, "voicemode", "Voices");
    toggle (toneControls, "keyhp", "Key High-Pass");

    // ---- FILTER / AMP ----
    choice (filterControls, "filter.type", "Filter");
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

    for (auto* v : { &oscControls, &toneControls, &filterControls, &spectralControls })
        for (auto& c : *v)
            addChildComponent (*c);

    unisonView.refresh();
    showSubPage (0);
    startTimerHz (30);
}

SuperSawPage::~SuperSawPage() { stopTimer(); }

void SuperSawPage::showSubPage (int index)
{
    subPage = jlimit (0, 3, index);
    subTabs[subPage]->setToggleState (true, dontSendNotification);
    for (auto& c : oscControls) c->setVisible (subPage == 0);
    for (auto& c : toneControls) c->setVisible (subPage == 1);
    for (auto& c : filterControls) c->setVisible (subPage == 2);
    for (auto& c : spectralControls) c->setVisible (subPage == 3);
    repaint();
}

void SuperSawPage::timerCallback()
{
    unisonView.refresh();
}

void SuperSawPage::resized()
{
    unisonView.setBounds (40, 0, 260, 336);
    const int tabX[] = { 316, 402, 498, 654 }, tabW[] = { 80, 90, 150, 120 };
    for (int i = 0; i < subTabs.size(); ++i)
        subTabs[i]->setBounds (tabX[i], 0, tabW[i], 26);
    editButton.setBounds (874, 0, 86, 26);

    // OSC: config + phase reset, then the seven layout knobs.
    oscControls[0]->setBounds (316, 40, 170, 48);
    oscControls[1]->setBounds (500, 58, 140, 28);
    for (int i = 0; i < 7; ++i)
        oscControls[(size_t) (2 + i)]->setBounds (316 + i * 92, 180, 88, 124);

    // TONE: pitch + colour knobs, then the choices.
    for (int i = 0; i < 7; ++i)
        toneControls[(size_t) i]->setBounds (316 + i * 92, 36, 88, 124);
    toneControls[7]->setBounds (316, 220, 150, 48);   // Sub Octave
    toneControls[8]->setBounds (486, 220, 150, 48);   // Voices
    toneControls[9]->setBounds (660, 238, 150, 28);   // Key High-Pass

    // FILTER / AMP: type + filter row, then the two envelopes.
    filterControls[0]->setBounds (316, 72, 120, 48);
    for (int i = 0; i < 6; ++i)
        filterControls[(size_t) (1 + i)]->setBounds (446 + i * 86, 36, 82, 124);
    for (int i = 0; i < 8; ++i)
        filterControls[(size_t) (7 + i)]->setBounds (316 + i * 81 + (i >= 4 ? 4 : 0), 204, 78, 124);

    spectralControls[0]->setBounds (316, 60, 120, 28);
    spectralControls[1]->setBounds (316, 100, 120, 28);
    for (size_t i = 2; i < spectralControls.size(); ++i)
        spectralControls[i]->setBounds (460 + (int) (i - 2) * 100, 40, 96, 130);
}

void SuperSawPage::paint (Graphics& g)
{
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (306.0f, 4.0f, 306.0f, 330.0f, 1.0f);
    g.setColour (Palette::cashmere);
    g.setFont (uiFont (12.5f, true));

    if (subPage == 0)
    {
        g.setColour (Palette::aluminium.withAlpha (0.8f));
        g.setFont (uiFont (11.5f));
        g.drawFittedText (CharPointer_UTF8 ("Classic: dense around the centre. Wide: wider, full stereo. Dense: narrow, many saws. "
                                            "Asymmetric: more saws above. Experimental: positions from a seed (Spread = how random). "
                                            "Custom: drag the bars."),
                          Rectangle<int> (656, 38, 304, 74), Justification::topLeft, 5);
        rule (g, 316.0f, 960.0f, 150.0f);
        g.setColour (Palette::cashmere);
        g.setFont (uiFont (12.5f, true));
        g.drawText (CharPointer_UTF8 ("LAYOUT  \xc2\xb7  DENSITY  \xc2\xb7  DETUNE CURVE  \xc2\xb7  STEREO"), Rectangle<float> (316, 156, 500, 16), Justification::centredLeft);
    }
    else if (subPage == 1)
    {
        rule (g, 316.0f, 960.0f, 176.0f);
        g.setColour (Palette::cashmere);
        g.drawText (CharPointer_UTF8 ("SUB OCTAVE  \xc2\xb7  VOICES  \xc2\xb7  KEY HIGH-PASS"), Rectangle<float> (316, 184, 500, 16), Justification::centredLeft);
    }
    else if (subPage == 2)
    {
        rule (g, 316.0f, 960.0f, 176.0f);
        g.setColour (Palette::cashmere);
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
