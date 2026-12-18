#include "PluginEditor.h"
#include "MonolithAssets.h"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace juce;
using IDs = MonolithProcessor::IDs;

namespace
{
constexpr int kPageTop = 206;      // pages start under the tab strip
constexpr int kPageHeight = 336;

void drawRule (Graphics& g, float y)
{
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (40.0f, y, 960.0f, y, 1.0f);
}

void styleEditButton (TextButton& b)
{
    b.setClickingTogglesState (false);
}

juce::StringArray spectralIds (const char* prefix)
{
    StringArray ids;
    for (const auto& f : MonolithProcessor::specFields())
        ids.add (MonolithProcessor::specId (prefix, f.toRawUTF8()));
    return ids;
}

juce::StringArray analogIds (std::initializer_list<const char*> fields)
{
    StringArray ids;
    for (const char* f : fields)
        ids.add (MonolithProcessor::anId (f));
    return ids;
}

std::vector<EditPanel::Section> engineOneSections()
{
    return {
        { "BODY",     { IDs::e1Source, IDs::materialA, IDs::materialB, IDs::morph, IDs::shape, IDs::quality, IDs::size,
                        IDs::hardness, IDs::position, IDs::damping, IDs::release, IDs::width } },
        { "OSC",      analogIds ({ "osc1.octave", "osc1.semitone", "osc1.fine", "osc1.level", "osc1.saw", "osc1.tri", "osc1.pulse", "osc1.pw",
                                   "osc2.octave", "osc2.semitone", "osc2.fine", "osc2.level", "osc2.saw", "osc2.tri", "osc2.pulse", "osc2.pw",
                                   "sync", "drift" }) },
        { "ANALOG",   analogIds ({ "sub", "sub.octave", "noise", "noise.color", "pm.osc2.pitch", "pm.osc2.pw", "pm.osc2.cutoff",
                                   "pm.env.pitch", "pm.env.pw", "cutoff", "resonance", "drive", "keytrack", "envamount",
                                   "body.drive", "body.direct", "body.strike", "level" }) },
        { "ENV",      analogIds ({ "fenv.attack", "fenv.decay", "fenv.sustain", "fenv.release",
                                   "aenv.attack", "aenv.decay", "aenv.sustain", "aenv.release",
                                   "velocity", "retrigger", "spread" }) },
        { "FILTER",   { IDs::e1FilterType, IDs::e1Cutoff, IDs::e1Resonance, IDs::e1Drive, IDs::e1KeyTrack } },
        { "SPECTRAL", spectralIds (IDs::e1Spec) },
        { "CHANNEL",  { IDs::e1On, IDs::e1Volume, IDs::e1Pan, IDs::e1Width, IDs::e1Output,
                        MonolithProcessor::routeId (0, "lo"), MonolithProcessor::routeId (0, "hi"), MonolithProcessor::routeId (0, "ch") } },
    };
}

juce::StringArray ssIds (std::initializer_list<const char*> fields)
{
    StringArray ids;
    for (const char* f : fields)
        ids.add (MonolithProcessor::ssId (f));
    return ids;
}

StringArray swIds (std::initializer_list<const char*> fields)
{
    StringArray ids;
    for (auto* f : fields) ids.add (MonolithProcessor::swId (f));
    return ids;
}

std::vector<EditPanel::Section> sawSections()
{
    return {
        { "OSC",       swIds ({ "config", "density", "detune", "spread", "mix", "stereo", "random", "drift", "retrigger" }) },
        { "TONE",      swIds ({ "octave", "semitone", "fine", "fatness", "sub", "sub.octave", "noise", "keyhp" }) },
        { "FILTER",    swIds ({ "filter.type", "cutoff", "resonance", "drive", "keytrack", "envamount" }) },
        { "ENVELOPES", swIds ({ "fenv.attack", "fenv.decay", "fenv.sustain", "fenv.release",
                                "aenv.attack", "aenv.decay", "aenv.sustain", "aenv.release", "velocity" }) },
        { "VOICES",    swIds ({ "voicemode", "glide" }) },
        { "SPECTRAL",  spectralIds (IDs::swSpec) },
        { "CHANNEL",   { IDs::swOn, IDs::swVolume, IDs::swPan, IDs::swWidth, IDs::swOutput,
                         MonolithProcessor::routeId (2, "lo"), MonolithProcessor::routeId (2, "hi"), MonolithProcessor::routeId (2, "ch") } },
    };
}

std::vector<EditPanel::Section> sampleSections()
{
    return {
        { "PLAY",      ssIds ({ "mode", "interpolation", "attack", "decay", "sustain", "release", "velocity", "transpose", "fine", "start" }) },
        { "GRANULAR",  ssIds ({ "grain.position", "grain.scan", "grain.spray", "grain.size", "grain.density", "grain.pitch",
                                "grain.pan", "grain.reverse", "grain.shape" }) },
        { "TRANSFORM", ssIds ({ "transform.speed", "transform.formant", "transform.preserve", "transform.position",
                                "transform.frame", "transform.width", "transform.inertia", "transform.morph" }) },
        { "FILTER/FX", ssIds ({ "filter.type", "filter.cutoff", "filter.resonance", "filter.drive", "filter.keytrack",
                                "fx.type", "fx.drive", "fx.mix", "fx.bits", "fx.rate" }) },
        { "SPECTRAL",  spectralIds (IDs::ssSpec) },
        { "CHANNEL",   { IDs::ssOn, IDs::ssVolume, IDs::ssPan, IDs::ssWidth, IDs::ssOutput,
                         MonolithProcessor::routeId (1, "lo"), MonolithProcessor::routeId (1, "hi"), MonolithProcessor::routeId (1, "ch") } },
    };
}

StringArray layerIds (int engine)
{
    StringArray ids;
    for (auto* f : { "on", "note", "delay", "length", "level" })
        ids.add (MonolithProcessor::evLayerId (engine, f));
    return ids;
}

std::vector<EditPanel::Section> eventsSections()
{
    return {
        { "EVENT",    { IDs::evType, IDs::evMaterial, IDs::evLength, IDs::evTune, IDs::evIntensity,
                        IDs::evTone, IDs::evTail, IDs::evVariation, IDs::evVolume } },
        { "SPECTRAL", spectralIds (IDs::evSpec) },
        { "LAYER E1", layerIds (0) },
        { "LAYER SAMPLE", layerIds (1) },
        { "LAYER SAW", layerIds (2) },
    };
}
} // namespace

// ============================================================================
// EngineOnePage
// ============================================================================

EngineOnePage::EngineOnePage (MonolithProcessor& p, std::function<void()> onEdit)
{
    auto& s = p.apvts;
    auto an = [] (const char* f) { return MonolithProcessor::anId (f); };

    // ---- top bar ----
    source = std::make_unique<LabeledChoice> (s, IDs::e1Source, "Source");
    onSwitch = std::make_unique<ParamToggle> (s, IDs::e1On, "On");
    spectralSwitch = std::make_unique<ParamToggle> (s, MonolithProcessor::specId (IDs::e1Spec, "on"), "Spectral");
    for (auto* b : { &matterViewButton, &analogViewButton })
    {
        b->setRadioGroupId (7201);
        b->setClickingTogglesState (true);
        addAndMakeVisible (b);
    }
    matterViewButton.onClick = [this] { showView (false); };
    analogViewButton.onClick = [this] { showView (true); };
    styleEditButton (editButton);
    editButton.onClick = std::move (onEdit);
    for (Component* c : { (Component*) source.get(), (Component*) onSwitch.get(), (Component*) spectralSwitch.get(), (Component*) &editButton })
        addAndMakeVisible (c);

    // ---- MATTER view ----
    materialA = std::make_unique<LabeledChoice> (s, IDs::materialA, "Material A");
    materialB = std::make_unique<LabeledChoice> (s, IDs::materialB, "Material B");
    shape     = std::make_unique<LabeledChoice> (s, IDs::shape,     "Shape");
    quality   = std::make_unique<LabeledChoice> (s, IDs::quality,   "Quality");
    morph     = std::make_unique<LabeledKnob>   (s, IDs::morph,     "Material Morph");
    filterType = std::make_unique<LabeledChoice> (s, IDs::e1FilterType, "Filter");
    for (Component* c : { (Component*) materialA.get(), (Component*) materialB.get(), (Component*) shape.get(),
                          (Component*) quality.get(), (Component*) morph.get(), (Component*) filterType.get() })
        matterComponents.push_back (c);
    const std::pair<const char*, const char*> row[] = {
        { IDs::hardness, "Hardness" }, { IDs::position, "Position" }, { IDs::size, "Size" },
        { IDs::damping, "Damping" },   { IDs::release, "Release" },   { IDs::width, "Width" },
        { IDs::e1Cutoff, "Cutoff" },   { IDs::e1Resonance, "Resonance" }, { IDs::e1Volume, "Volume" },
    };
    for (const auto& [id, title] : row)
    {
        knobs.push_back (std::make_unique<LabeledKnob> (s, id, title));
        matterComponents.push_back (knobs.back().get());
    }

    // ---- ANALOG view ----
    const std::pair<const char*, const char*> waves1[] = { { "osc1.saw", "Saw" }, { "osc1.tri", "Tri" }, { "osc1.pulse", "Pulse" } };
    const std::pair<const char*, const char*> waves2[] = { { "osc2.saw", "Saw" }, { "osc2.tri", "Tri" }, { "osc2.pulse", "Pulse" }, { "sync", "Sync" } };
    for (const auto& [f, title] : waves1) osc1Waves.push_back (std::make_unique<ParamToggle> (s, an (f), title));
    for (const auto& [f, title] : waves2) osc2Waves.push_back (std::make_unique<ParamToggle> (s, an (f), title));
    const std::pair<const char*, const char*> top[] = {
        { "osc1.pw", "PW" }, { "osc1.level", "Level" },
        { "osc2.semitone", "Semi" }, { "osc2.fine", "Fine" }, { "osc2.level", "Level" },
        { "sub", "Sub" }, { "noise", "Noise" },
        { "pm.osc2.pitch", "Osc2>Pitch" }, { "pm.osc2.cutoff", "Osc2>Cut" }, { "pm.env.pitch", "Env>Pitch" },
    };
    for (const auto& [f, title] : top)
        anTop.push_back (std::make_unique<LabeledKnob> (s, an (f), title));
    const std::pair<const char*, const char*> bottom[] = {
        { "cutoff", "Cutoff" }, { "resonance", "Resonance" }, { "envamount", "Env Amt" }, { "drive", "Drive" },
        { "fenv.decay", "F. Decay" }, { "aenv.attack", "Attack" }, { "aenv.release", "Release" },
        { "body.drive", "Body Drive" }, { "body.direct", "Direct" }, { "level", "Level" },
    };
    for (const auto& [f, title] : bottom)
        anBottom.push_back (std::make_unique<LabeledKnob> (s, an (f), title));
    for (auto* v : { &osc1Waves, &osc2Waves })
        for (auto& t : *v) analogComponents.push_back (t.get());
    for (auto* v : { &anTop, &anBottom })
        for (auto& k : *v) analogComponents.push_back (k.get());

    for (auto* c : matterComponents)  addChildComponent (c);
    for (auto* c : analogComponents)  addChildComponent (c);

    // Open on the view that fits the current source.
    showView (p.getSource() == MonolithProcessor::Source::Analog || p.getSource() == MonolithProcessor::Source::AnalogBody);
}

void EngineOnePage::showView (bool analog)
{
    analogView = analog;
    (analog ? analogViewButton : matterViewButton).setToggleState (true, dontSendNotification);
    for (auto* c : matterComponents)  c->setVisible (! analog);
    for (auto* c : analogComponents)  c->setVisible (analog);
    repaint();
}

void EngineOnePage::resized()
{
    // Top bar
    source->setBounds (40, 0, 190, 48);
    matterViewButton.setBounds (248, 20, 104, 28);
    analogViewButton.setBounds (356, 20, 104, 28);
    onSwitch->setBounds (590, 20, 90, 28);
    spectralSwitch->setBounds (684, 20, 110, 28);
    editButton.setBounds (852, 20, 108, 28);

    // MATTER view
    materialA->setBounds (40, 76, 200, 48);
    morph->setBounds (290, 58, 160, 136);
    materialB->setBounds (500, 76, 200, 48);
    filterType->setBounds (500, 140, 200, 48);
    shape->setBounds (760, 76, 200, 48);
    quality->setBounds (760, 140, 200, 48);
    for (size_t i = 0; i < knobs.size(); ++i)
        knobs[i]->setBounds (37 + (int) i * 103, 210, 96, 122);

    // ANALOG view: wave switches, then two rows of knobs
    for (size_t i = 0; i < osc1Waves.size(); ++i)
        osc1Waves[i]->setBounds (40 + (int) i * 64, 82, 62, 24);
    for (size_t i = 0; i < osc2Waves.size(); ++i)
        osc2Waves[i]->setBounds (252 + (int) i * 64, 82, 62, 24);
    const int topX[] = { 40, 124, 252, 336, 420, 520, 604, 704, 788, 872 };
    for (size_t i = 0; i < anTop.size(); ++i)
        anTop[i]->setBounds (topX[i], 110, 84, 96);
    for (size_t i = 0; i < anBottom.size(); ++i)
        anBottom[i]->setBounds (40 + (int) i * 92, 226, 88, 108);
}

void EngineOnePage::paint (Graphics& g)
{
    drawRule (g, 56.0f);
    if (! analogView)
    {
        g.setColour (Palette::amber.withAlpha (0.7f));
        g.drawArrow (Line<float> (300, 110, 248, 110), 1.4f, 7.0f, 7.0f);
        g.drawArrow (Line<float> (440, 110, 492, 110), 1.4f, 7.0f, 7.0f);
        drawRule (g, 202.0f);
        return;
    }
    g.setFont (uiFont (12.5f, true));
    g.setColour (Palette::cashmere);
    g.drawText ("OSC 1", Rectangle<float> (40, 62, 180, 16), Justification::centredLeft);
    g.drawText ("OSC 2", Rectangle<float> (252, 62, 240, 16), Justification::centredLeft);
    g.drawText (CharPointer_UTF8 ("SUB \xc2\xb7 NOISE"), Rectangle<float> (520, 62, 170, 16), Justification::centredLeft);
    g.drawText ("POLY-MOD", Rectangle<float> (704, 62, 250, 16), Justification::centredLeft);
    g.drawText (CharPointer_UTF8 ("FILTER \xc2\xb7 ENVELOPES \xc2\xb7 BODY"), Rectangle<float> (40, 208, 400, 14), Justification::centredLeft);
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    for (const float x : { 236.0f, 508.0f, 692.0f })
        g.drawLine (x, 64.0f, x, 200.0f, 1.0f);
    drawRule (g, 206.0f);
}

// ============================================================================
// EventsPage
// ============================================================================

EventsPage::EventsPage (MonolithProcessor& p, std::function<void()> onEdit) : processor (p)
{
    auto& s = p.apvts;
    generator      = std::make_unique<LabeledChoice> (s, IDs::evType,     "Generator");
    impactMaterial = std::make_unique<LabeledChoice> (s, IDs::evMaterial, "Impact Material");
    length         = std::make_unique<LabeledKnob>   (s, IDs::evLength,   "Length");
    addAndMakeVisible (*generator);
    addAndMakeVisible (*impactMaterial);
    addAndMakeVisible (*length);
    spectralSwitch = std::make_unique<ParamToggle> (s, MonolithProcessor::specId (IDs::evSpec, "on"), "Spectral");
    addAndMakeVisible (*spectralSwitch);

    const std::pair<const char*, const char*> row[] = {
        { IDs::evTune, "Tune" }, { IDs::evIntensity, "Intensity" }, { IDs::evTone, "Tone" },
        { IDs::evTail, "Tail" }, { IDs::evVariation, "Variation" }, { IDs::evVolume, "Volume" },
    };
    for (const auto& [id, title] : row)
    {
        knobs.push_back (std::make_unique<LabeledKnob> (s, id, title));
        addAndMakeVisible (*knobs.back());
    }

    styleEditButton (editButton);
    editButton.onClick = std::move (onEdit);
    addAndMakeVisible (editButton);

    // Engine layers: each event can also play a note on Engine One, the Sample Synth and the SuperSaw.
    const char* engineNames[3] = { "Engine One", "Sample Synth", "SuperSaw" };
    for (int e = 0; e < 3; ++e)
    {
        engineLayerControls.push_back (std::make_unique<ParamToggle> (s, MonolithProcessor::evLayerId (e, "on"), engineNames[e]));
        engineLayerControls.push_back (std::make_unique<ParamBar> (s, MonolithProcessor::evLayerId (e, "note"), "Note"));
        engineLayerControls.push_back (std::make_unique<ParamBar> (s, MonolithProcessor::evLayerId (e, "delay"), "Delay"));
        engineLayerControls.push_back (std::make_unique<ParamBar> (s, MonolithProcessor::evLayerId (e, "length"), "Length"));
        engineLayerControls.push_back (std::make_unique<ParamBar> (s, MonolithProcessor::evLayerId (e, "level"), "Velocity"));
    }
    for (auto& c : engineLayerControls)
        addChildComponent (*c);
    for (auto* b : { &macrosTab, &layersTab })
    {
        b->setRadioGroupId (7501);
        b->setClickingTogglesState (true);
        addAndMakeVisible (b);
    }
    macrosTab.onClick = [this] { showEngineLayers (false); };
    layersTab.onClick = [this] { showEngineLayers (true); };
    showEngineLayers (false);
    refreshLayers();
}

void EventsPage::showEngineLayers (bool show)
{
    showingLayers = show;
    (show ? layersTab : macrosTab).setToggleState (true, dontSendNotification);
    for (auto& k : knobs) k->setVisible (! show);
    for (auto& c : engineLayerControls) c->setVisible (show);
    repaint();
}

void EventsPage::refreshLayers()
{
    const int gen = jlimit (0, monolith::events::kNumGenerators - 1,
                            static_cast<int> (processor.apvts.getRawParameterValue (IDs::evType)->load()));
    if (gen == shownGenerator)
        return;

    shownGenerator = gen;
    monolith::events::SoundEvent preview;
    monolith::events::buildEvent (static_cast<monolith::events::GeneratorId> (gen), {}, 1, preview);
    layerNames.clear();
    layerKinds.clear();
    for (int i = 0; i < preview.numLayers; ++i)
    {
        const auto& l = preview.layers[(size_t) i];
        layerNames.add (l.name);
        switch (l.kind)
        {
            case monolith::events::LayerKind::Sine:     layerKinds.add ("sine, pitch curve"); break;
            case monolith::events::LayerKind::Noise:    layerKinds.add (l.pinkNoise ? "pink noise, swept filter" : "noise, swept filter"); break;
            case monolith::events::LayerKind::SawStack: layerKinds.add ("saw stack, rising filter"); break;
            case monolith::events::LayerKind::Matter:   layerKinds.add ("MATTER strike"); break;
            case monolith::events::LayerKind::Off:
            default:                                    layerKinds.add ("-"); break;
        }
    }
    repaint();
}

void EventsPage::resized()
{
    generator->setBounds (40, 2, 200, 48);
    impactMaterial->setBounds (40, 62, 200, 48);
    editButton.setBounds (40, 120, 98, 30);
    spectralSwitch->setBounds (142, 120, 98, 30);
    length->setBounds (290, 2, 160, 156);

    macrosTab.setBounds (40, 180, 110, 24);
    layersTab.setBounds (156, 180, 160, 24);
    const int knobW = 120, startX = 50, gap = 36;
    for (size_t i = 0; i < knobs.size(); ++i)
        knobs[i]->setBounds (startX + (int) i * (knobW + gap), 208, knobW, 124);

    for (int e = 0; e < 3; ++e)
    {
        const int y = 214 + e * 40;
        engineLayerControls[(size_t) (e * 5)]->setBounds (40, y + 10, 170, 28);
        for (int f = 1; f < 5; ++f)
            engineLayerControls[(size_t) (e * 5 + f)]->setBounds (226 + (f - 1) * 184, y, 172, 38);
    }
}

void EventsPage::paint (Graphics& g)
{
    const Rectangle<float> panel (500, 2, 460, 158);
    g.setColour (Colours::black.withAlpha (0.3f));
    g.fillRoundedRectangle (panel, 6.0f);
    g.setColour (Palette::aluminium.withAlpha (0.35f));
    g.drawRoundedRectangle (panel, 6.0f, 1.0f);

    g.setColour (Palette::cashmere);
    g.setFont (uiFont (12.5f, true));
    g.drawText ("LAYERS  " + String (layerNames.size()) + " / 16", panel.reduced (14, 10).removeFromTop (18), Justification::centredLeft);

    for (int i = 0; i < layerNames.size(); ++i)
    {
        const float y = panel.getY() + 34.0f + 23.0f * (float) i;
        g.setColour (Palette::amber);
        g.fillEllipse (panel.getX() + 16.0f, y + 6.0f, 7.0f, 7.0f);
        g.setColour (Palette::cashmere);
        g.setFont (uiFont (13.0f, true));
        g.drawText (layerNames[i], Rectangle<float> (panel.getX() + 32.0f, y, 130.0f, 20.0f), Justification::centredLeft);
        g.setColour (Palette::aluminium);
        g.setFont (uiFont (12.0f));
        g.drawText (layerKinds[i], Rectangle<float> (panel.getX() + 168.0f, y, 280.0f, 20.0f), Justification::centredLeft);
    }
    drawRule (g, 172.0f);
    if (showingLayers)
    {
        g.setColour (Palette::aluminium.withAlpha (0.75f));
        g.setFont (uiFont (11.5f));
        g.drawText ("Each event can also play the engines' current sounds: note relative to the key you play.",
                    Rectangle<float> (330, 180, 630, 24), Justification::centredLeft);
    }
}

// ============================================================================
// MixerPage
// ============================================================================

namespace
{
constexpr int kStripX[5] = { 40, 222, 404, 586, 768 };
constexpr int kStripW = 170;
}

MixerPage::MixerPage (MonolithProcessor& p) : processor (p)
{
    auto& s = p.apvts;
    e1On        = std::make_unique<ParamToggle>   (s, IDs::e1On,     "On");
    e1Fader     = std::make_unique<LabeledFader>  (s, IDs::e1Volume, "Volume");
    e1Pan       = std::make_unique<LabeledKnob>   (s, IDs::e1Pan,    "Pan");
    e1Width     = std::make_unique<LabeledKnob>   (s, IDs::e1Width,  "Width");
    e1Output    = std::make_unique<LabeledChoice> (s, IDs::e1Output, "Output");
    ssOn        = std::make_unique<ParamToggle>   (s, IDs::ssOn,     "On");
    ssFader     = std::make_unique<LabeledFader>  (s, IDs::ssVolume, "Volume");
    ssPan       = std::make_unique<LabeledKnob>   (s, IDs::ssPan,    "Pan");
    ssWidth     = std::make_unique<LabeledKnob>   (s, IDs::ssWidth,  "Width");
    ssOutput    = std::make_unique<LabeledChoice> (s, IDs::ssOutput, "Output");
    for (Component* c : { (Component*) ssOn.get(), (Component*) ssFader.get(), (Component*) ssPan.get(),
                          (Component*) ssWidth.get(), (Component*) ssOutput.get(), (Component*) &ssMeter })
        addAndMakeVisible (c);
    swOn        = std::make_unique<ParamToggle>   (s, IDs::swOn,     "On");
    swFader     = std::make_unique<LabeledFader>  (s, IDs::swVolume, "Volume");
    swPan       = std::make_unique<LabeledKnob>   (s, IDs::swPan,    "Pan");
    swWidth     = std::make_unique<LabeledKnob>   (s, IDs::swWidth,  "Width");
    swOutput    = std::make_unique<LabeledChoice> (s, IDs::swOutput, "Output");
    for (Component* c : { (Component*) swOn.get(), (Component*) swFader.get(), (Component*) swPan.get(),
                          (Component*) swWidth.get(), (Component*) swOutput.get(), (Component*) &swMeter })
        addAndMakeVisible (c);
    evFader     = std::make_unique<LabeledFader>  (s, IDs::evVolume, "Volume");
    masterFader = std::make_unique<LabeledFader>  (s, IDs::gain,     "Volume");

    for (Component* c : { (Component*) e1On.get(), (Component*) e1Fader.get(), (Component*) e1Pan.get(),
                          (Component*) e1Width.get(), (Component*) e1Output.get(), (Component*) evFader.get(),
                          (Component*) masterFader.get(), (Component*) &e1Meter, (Component*) &evMeter,
                          (Component*) &masterMeter })
        addAndMakeVisible (c);
}

void MixerPage::resized()
{
    // ENGINE ONE strip
    {
        const int x = kStripX[0];
        e1On->setBounds (x + 14, 28, 142, 26);
        e1Fader->setBounds (x + 6, 62, 66, 194);
        e1Meter.setBounds (x + 76, 82, 14, 152);
        e1Pan->setBounds (x + 96, 60, 70, 96);
        e1Width->setBounds (x + 96, 160, 70, 96);
        e1Output->setBounds (x + 10, 260, 150, 48);
    }
    // SAMPLE SYNTH strip
    {
        const int x = kStripX[1];
        ssOn->setBounds (x + 14, 28, 142, 26);
        ssFader->setBounds (x + 6, 62, 66, 194);
        ssMeter.setBounds (x + 76, 82, 14, 152);
        ssPan->setBounds (x + 96, 60, 70, 96);
        ssWidth->setBounds (x + 96, 160, 70, 96);
        ssOutput->setBounds (x + 10, 260, 150, 48);
    }
    // SUPERSAW strip
    {
        const int x = kStripX[2];
        swOn->setBounds (x + 14, 28, 142, 26);
        swFader->setBounds (x + 6, 62, 66, 194);
        swMeter.setBounds (x + 76, 82, 14, 152);
        swPan->setBounds (x + 96, 60, 70, 96);
        swWidth->setBounds (x + 96, 160, 70, 96);
        swOutput->setBounds (x + 10, 260, 150, 48);
    }
    // SOUND EVENTS strip
    {
        const int x = kStripX[3];
        evFader->setBounds (x + 30, 62, 66, 194);
        evMeter.setBounds (x + 102, 82, 14, 152);
    }
    // MASTER strip
    {
        const int x = kStripX[4];
        masterFader->setBounds (x + 30, 62, 66, 194);
        masterMeter.setBounds (x + 102, 82, 14, 152);
    }
}

void MixerPage::paint (Graphics& g)
{
    const char* titles[5] = { "ENGINE ONE", "SAMPLE SYNTH", "SUPERSAW", "SOUND EVENTS", "MASTER" };
    for (int i = 0; i < 5; ++i)
    {
        const auto strip = Rectangle<float> ((float) kStripX[i], 0.0f, (float) kStripW, 326.0f);
        const bool built = true;

        g.setColour (Colours::black.withAlpha (built ? 0.25f : 0.12f));
        g.fillRoundedRectangle (strip, 6.0f);
        g.setColour (Palette::aluminium.withAlpha (built ? 0.35f : 0.15f));
        g.drawRoundedRectangle (strip, 6.0f, 1.0f);

        g.setColour (built ? Palette::cashmere : Palette::aluminium.withAlpha (0.45f));
        g.setFont (uiFont (13.0f, true));
        g.drawText (titles[i], strip.withHeight (24.0f).translated (0, 2), Justification::centred);

    }

    g.setFont (uiFont (10.5f));
    g.setColour (Palette::aluminium.withAlpha (0.75f));
    for (int e = 0; e < 3; ++e)
        g.drawText (routeText[e], Rectangle<float> ((float) kStripX[e], 312.0f, (float) kStripW, 14.0f), Justification::centred);

    g.setColour (Palette::aluminium.withAlpha (0.7f));
    g.setFont (uiFont (11.5f));
    g.drawText ("Output: Main", Rectangle<float> ((float) kStripX[3], 280.0f, (float) kStripW, 18.0f), Justification::centred);
    g.drawText (String (CharPointer_UTF8 ("Limiter \xe2\x88\x92" "1 dBFS")), Rectangle<float> ((float) kStripX[4], 280.0f, (float) kStripW, 18.0f), Justification::centred);
}

void MixerPage::updateMeters (float dt)
{
    // Router summary under each engine strip (repainted only when it changes).
    for (int e = 0; e < 3; ++e)
    {
        auto raw = [this, e] (const char* f) { return processor.apvts.getRawParameterValue (MonolithProcessor::routeId (e, f))->load(); };
        const int lo = (int) raw ("lo"), hi = (int) raw ("hi"), ch = (int) raw ("ch");
        const String text = MidiMessage::getMidiNoteName (std::min (lo, hi), true, true, 3) + String (CharPointer_UTF8 (" \xe2\x80\x93 "))
                          + MidiMessage::getMidiNoteName (std::max (lo, hi), true, true, 3)
                          + String (CharPointer_UTF8 ("  \xc2\xb7  ")) + (ch == 0 ? String ("Omni") : "Ch " + String (ch));
        if (text != routeText[e])
        {
            routeText[e] = text;
            repaint();
        }
    }
    e1Meter.setLevel (processor.engineOneRms.load(), dt);
    ssMeter.setLevel (processor.sampleRms.load(), dt);
    swMeter.setLevel (processor.superSawRms.load(), dt);
    evMeter.setLevel (processor.eventsRms.load(), dt);
    masterMeter.setLevel (processor.outputRms.load(), dt);
}

// ============================================================================
// ModPage: two LFOs, the modulation envelope and the 8-slot matrix
// ============================================================================

namespace
{
constexpr int kLfoX[2] = { 40, 300 };
constexpr int kMatrixX = 590;

Rectangle<float> indicatorRect (int which)
{
    if (which < 2) return { (float) kLfoX[which], 136.0f, 246.0f, 5.0f };
    return { 40.0f, 318.0f, 506.0f, 5.0f };
}
} // namespace

ModPage::ModPage (MonolithProcessor& p) : processor (p)
{
    auto& s = p.apvts;
    const char* ids[2][3] = { { IDs::lfo1Shape, IDs::lfo1Sync, IDs::lfo1Rate }, { IDs::lfo2Shape, IDs::lfo2Sync, IDs::lfo2Rate } };
    for (int i = 0; i < 2; ++i)
    {
        lfoShape[i] = std::make_unique<LabeledChoice> (s, ids[i][0], "Shape");
        lfoSync[i]  = std::make_unique<LabeledChoice> (s, ids[i][1], "Sync");
        lfoRate[i]  = std::make_unique<LabeledKnob>   (s, ids[i][2], "Rate");
        addAndMakeVisible (*lfoShape[i]);
        addAndMakeVisible (*lfoSync[i]);
        addAndMakeVisible (*lfoRate[i]);
    }

    const std::pair<const char*, const char*> env[] = {
        { IDs::envAttack, "Attack" }, { IDs::envDecay, "Decay" }, { IDs::envSustain, "Sustain" }, { IDs::envRelease, "Release" }
    };
    for (const auto& [id, title] : env)
    {
        envKnobs.push_back (std::make_unique<LabeledKnob> (s, id, title));
        addAndMakeVisible (*envKnobs.back());
    }

    for (int i = 0; i < monolith::ModMatrix::kNumSlots; ++i)
    {
        rows.push_back (std::make_unique<MatrixRow> (s, MonolithProcessor::slotId (i, "source"),
                                                     MonolithProcessor::slotId (i, "dest"),
                                                     MonolithProcessor::slotId (i, "amount")));
        addAndMakeVisible (*rows.back());
    }
}

void ModPage::resized()
{
    for (int i = 0; i < 2; ++i)
    {
        lfoShape[i]->setBounds (kLfoX[i], 26, 150, 48);
        lfoSync[i]->setBounds  (kLfoX[i], 80, 150, 48);
        lfoRate[i]->setBounds  (kLfoX[i] + 156, 20, 90, 112);
    }
    for (size_t i = 0; i < envKnobs.size(); ++i)
        envKnobs[i]->setBounds (40 + (int) i * 130, 176, 116, 134);
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i]->setBounds (kMatrixX, 34 + (int) i * 37, 370, 30);
}

void ModPage::updateIndicators()
{
    const float now[3] = { processor.lfo1Out.load(), processor.lfo2Out.load(), processor.envOut.load() };
    for (int i = 0; i < 3; ++i)
        if (std::abs (now[i] - shown[i]) > 0.01f)
        {
            shown[i] = now[i];
            repaint (indicatorRect (i).expanded (2.0f).getSmallestIntegerContainer());
        }
}

void ModPage::paint (Graphics& g)
{
    g.setFont (uiFont (13.0f, true));
    g.setColour (Palette::cashmere);
    g.drawText ("LFO 1", Rectangle<float> ((float) kLfoX[0], 2, 246, 18), Justification::centredLeft);
    g.drawText ("LFO 2", Rectangle<float> ((float) kLfoX[1], 2, 246, 18), Justification::centredLeft);
    g.drawText ("MOD ENVELOPE", Rectangle<float> (40, 154, 300, 18), Justification::centredLeft);
    g.drawText ("MATRIX", Rectangle<float> ((float) kMatrixX, 2, 200, 18), Justification::centredLeft);

    g.setFont (uiFont (11.0f, true));
    g.setColour (Palette::aluminium);
    g.drawText ("SOURCE", Rectangle<float> ((float) kMatrixX, 16, 124, 16), Justification::centred);
    g.drawText ("DESTINATION", Rectangle<float> ((float) kMatrixX + 130, 16, 136, 16), Justification::centred);
    g.drawText ("AMOUNT", Rectangle<float> ((float) kMatrixX + 272, 16, 98, 16), Justification::centred);

    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (40.0f, 148.0f, 546.0f, 148.0f, 1.0f);
    g.drawLine (568.0f, 6.0f, 568.0f, 326.0f, 1.0f);

    // Live source indicators: bipolar for the LFOs (from the centre), unipolar for the envelope.
    for (int i = 0; i < 3; ++i)
    {
        const auto r = indicatorRect (i);
        g.setColour (Colours::black.withAlpha (0.6f));
        g.fillRoundedRectangle (r, 2.0f);
        g.setColour (Palette::amber.withAlpha (0.85f));
        const float v = jlimit (-1.0f, 1.0f, shown[i]);
        if (i < 2)
        {
            const float cx = r.getCentreX(), x1 = cx + v * r.getWidth() * 0.5f;
            g.fillRect (Rectangle<float>::leftTopRightBottom (jmin (cx, x1), r.getY(), jmax (cx, x1), r.getBottom()));
        }
        else
            g.fillRect (r.withWidth (r.getWidth() * jlimit (0.0f, 1.0f, v)));
    }
}

// ============================================================================
// EditPanel
// ============================================================================

EditPanel::EditPanel (AudioProcessorValueTreeState& st, const String& t, std::vector<Section> secs, std::function<void()> close)
    : state (st), title (t), sections (std::move (secs)), onClose (std::move (close))
{
    for (size_t i = 0; i < sections.size(); ++i)
    {
        auto* b = sectionButtons.add (new TextButton (sections[i].name));
        b->setRadioGroupId (7101);
        b->setClickingTogglesState (true);
        b->onClick = [this, i] { showSection ((int) i); };
        addAndMakeVisible (b);
    }
    closeButton.setClickingTogglesState (false);
    closeButton.onClick = [this] { if (onClose) onClose(); };
    addAndMakeVisible (closeButton);
    showSection (0);
}

void EditPanel::showSection (int index)
{
    current = jlimit (0, (int) sections.size() - 1, index);
    if (auto* b = sectionButtons[current])
        b->setToggleState (true, dontSendNotification);

    controls.clear();
    kinds.clear();
    for (const auto& id : sections[(size_t) current].ids)
    {
        auto* param = state.getParameter (id);
        if (param == nullptr)
            continue;
        String name = param->getName (40);
        // Shorter captions inside a section: the engine name is already in the title.
        for (const char* prefix : { "Engine One Spectral ", "Events Spectral ", "Sample Synth Spectral ", "Engine One ", "Event ",
                                    "Sound Events ", "Analog ", "Sample Synth ", "Sample ", "Grain " })
            if (name.startsWith (prefix) && name.length() > (int) strlen (prefix))
            {
                name = name.substring ((int) strlen (prefix));
                break;
            }

        if (dynamic_cast<SwitchParameter*> (param) != nullptr || dynamic_cast<AudioParameterBool*> (param) != nullptr)
        {
            controls.push_back (std::make_unique<ParamToggle> (state, id, name));
            kinds.push_back (2);
        }
        else if (dynamic_cast<AudioParameterChoice*> (param) != nullptr)
        {
            controls.push_back (std::make_unique<LabeledChoice> (state, id, name));
            kinds.push_back (1);
        }
        else
        {
            controls.push_back (std::make_unique<LabeledKnob> (state, id, name));
            kinds.push_back (0);
        }
        addAndMakeVisible (*controls.back());
    }
    resized();
}

void EditPanel::resized()
{
    closeButton.setBounds (790, 74, 120, 28);
    for (int i = 0; i < sectionButtons.size(); ++i)
        sectionButtons[i]->setBounds (92 + i * 117, 124, 112, 28);

    constexpr int cols = 6, cellW = 136, x0 = 92, y0 = 172;
    const int rows = jmax (1, ((int) controls.size() + cols - 1) / cols);
    const int cellH = jmin (150, (530 - y0) / rows);
    for (size_t i = 0; i < controls.size(); ++i)
    {
        const int col = (int) i % cols, row = (int) i / cols;
        const auto cell = Rectangle<int> (x0 + col * cellW, y0 + row * cellH, cellW - 12, cellH - 6);
        switch (kinds[i])
        {
            case 1:  controls[i]->setBounds (cell.withSizeKeepingCentre (cell.getWidth(), 48)); break;
            case 2:  controls[i]->setBounds (cell.withSizeKeepingCentre (cell.getWidth(), 30)); break;
            default: controls[i]->setBounds (cell.withSizeKeepingCentre (cell.getWidth(), jmin (cell.getHeight(), 132))); break;
        }
    }
}

void EditPanel::paint (Graphics& g)
{
    g.fillAll (Colours::black.withAlpha (0.55f));

    const auto panel = Rectangle<float> (70.0f, 56.0f, 860.0f, 488.0f);
    g.setGradientFill (ColourGradient (Palette::anthracite, panel.getX(), panel.getY(),
                                       Palette::darkGraphite, panel.getX(), panel.getBottom(), false));
    g.fillRoundedRectangle (panel, 10.0f);
    g.setColour (Palette::aluminium.withAlpha (0.6f));
    g.drawRoundedRectangle (panel, 10.0f, 2.0f);

    g.setColour (Palette::cashmere);
    g.setFont (uiFont (22.0f, true));
    g.drawText (title, Rectangle<float> (92.0f, 70.0f, 600.0f, 34.0f), Justification::centredLeft);
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (92.0f, 112.0f, 908.0f, 112.0f, 1.0f);
}

// ============================================================================
// PresetBar
// ============================================================================

PresetBar::PresetBar (PresetManager& m) : manager (m)
{
    box.setJustificationType (Justification::centred);
    box.setTextWhenNothingSelected ("Init");
    box.onChange = [this]
    {
        const int id = box.getSelectedId();
        if (id == kOpenFolderId)
        {
            manager.getUserFolder().createDirectory();
            manager.getUserFolder().revealToUser();
            updateName();
        }
        else if (id == kRefreshId)
        {
            manager.refresh();
            refreshList();
        }
        else if (id > 0)
            manager.load (id - 1);
        updateName();
    };
    prev.onClick = [this] { step (-1); };
    next.onClick = [this] { step (1); };
    save.onClick = [this] { openSaveDialog(); };
    browse.onClick = [this] { if (onBrowse) onBrowse(); };
    for (auto* b : { &prev, &next, &save, &browse })
        b->getProperties().set ("noLamp", true);
    for (auto* c : { (Component*) &box, (Component*) &prev, (Component*) &next, (Component*) &save, (Component*) &browse })
        addAndMakeVisible (c);
    refreshList();
}

void PresetBar::refreshList()
{
    box.clear (dontSendNotification);
    const auto& list = manager.presets();
    auto addGroup = [&] (const String& heading, bool factory, PresetScope scope)
    {
        bool headed = false;
        for (int i = 0; i < list.size(); ++i)
        {
            const auto& p = list.getReference (i);
            if (p.factory != factory || p.scope != scope)
                continue;
            if (! headed) { box.addSectionHeading (heading); headed = true; }
            box.addItem (p.name + (p.factory ? String() : "   (" + p.category + ")"), i + 1);
        }
    };
    addGroup ("FACTORY  -  PATCH", true, PresetScope::Patch);
    addGroup ("FACTORY  -  ENGINE ONE", true, PresetScope::EngineOne);
    addGroup ("FACTORY  -  SOUND EVENTS", true, PresetScope::Events);
    addGroup ("FACTORY  -  SUPERSAW", true, PresetScope::SuperSaw);
    // User presets: one group per bank and type ("USER", then the bank folders).
    for (const auto& bank : manager.banks())
    {
        if (bank == "Factory")
            continue;
        for (const auto sc : { PresetScope::Patch, PresetScope::EngineOne, PresetScope::Events, PresetScope::SampleSynth, PresetScope::SuperSaw })
        {
            bool headed = false;
            for (int i = 0; i < list.size(); ++i)
            {
                const auto& p = list.getReference (i);
                if (p.factory || p.scope != sc || p.bank != bank)
                    continue;
                if (! headed) { box.addSectionHeading (bank.toUpperCase() + "  -  " + PresetManager::scopeName (sc).toUpperCase()); headed = true; }
                box.addItem (p.name + "   (" + p.category + ")", i + 1);
            }
        }
    }
    box.addSeparator();
    box.addItem (CharPointer_UTF8 ("Open preset folder\xe2\x80\xa6"), kOpenFolderId);
    box.addItem ("Refresh list", kRefreshId);
    shownName = {};
    updateName();
}

void PresetBar::updateName()
{
    const auto name = manager.currentName();
    if (name == shownName && box.getSelectedId() < kOpenFolderId)
        return;
    shownName = name;
    const int index = manager.indexOfCurrent();
    if (index >= 0)
        box.setSelectedId (index + 1, dontSendNotification);
    else
        box.setText (name, dontSendNotification);
}

void PresetBar::step (int delta)
{
    const int count = manager.presets().size();
    if (count == 0)
        return;
    const int current = manager.indexOfCurrent();
    const int target = current < 0 ? 0 : (current + delta + count) % count;
    manager.load (target);
    updateName();
}

void PresetBar::openSaveDialog()
{
    auto* w = new AlertWindow ("SAVE PRESET", "Patch saves everything; Engine One, Sound Events, Sample Synth and SuperSaw save only that engine.",
                               MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("name", manager.currentName(), "Name");
    w->addTextEditor ("category", "User", "Category");
    w->addComboBox ("scope", { "Patch", "Engine One", "Sound Events", "Sample Synth", "SuperSaw" }, "Save");
    StringArray banks;
    for (const auto& b : manager.banks())
        if (b != "Factory") banks.add (b);
    w->addComboBox ("bank", banks, "Bank (type a new name for a new bank)");
    if (auto* bankBox = w->getComboBoxComponent ("bank"))
    {
        bankBox->setEditableText (true);
        bankBox->setText ("User", dontSendNotification);
    }
    w->addButton ("SAVE", 1, KeyPress (KeyPress::returnKey));
    w->addButton ("CANCEL", 0, KeyPress (KeyPress::escapeKey));
    w->enterModalState (true, ModalCallbackFunction::create ([safe = SafePointer<PresetBar> (this), w] (int result)
    {
        if (result != 1 || safe == nullptr)
            return;
        const auto scope = static_cast<PresetScope> (jlimit (0, 4, w->getComboBoxComponent ("scope")->getSelectedItemIndex()));
        auto* bankBox = w->getComboBoxComponent ("bank");
        safe->pendingBank = bankBox != nullptr && bankBox->getText().trim().isNotEmpty() ? bankBox->getText().trim() : String ("User");
        safe->doSave (w->getTextEditorContents ("name"), w->getTextEditorContents ("category"), scope, false);
    }), true);
}

void PresetBar::doSave (const String& name, const String& category, PresetScope scope, bool overwrite)
{
    const auto result = manager.save (name, category, scope, overwrite, pendingBank);
    if (result.getErrorMessage() == "exists")
    {
        messageBox = AlertWindow::showScopedAsync (
            MessageBoxOptions{}.withIconType (MessageBoxIconType::QuestionIcon)
                               .withTitle ("SAVE PRESET")
                               .withMessage ("A preset with this name already exists. Replace it?")
                               .withButton ("REPLACE", 1)
                               .withButton ("CANCEL", 0)
                               .withAssociatedComponent (this),
            [safe = SafePointer<PresetBar> (this), name, category, scope] (int ok)
            {
                if (ok == 1 && safe != nullptr)
                    safe->doSave (name, category, scope, true);
            });
        return;
    }
    if (result.failed())
    {
        AlertWindow::showMessageBoxAsync (MessageBoxIconType::WarningIcon, "SAVE PRESET", result.getErrorMessage(), {}, this);
        return;
    }
    refreshList();
}

void PresetBar::resized()
{
    auto r = getLocalBounds();
    prev.setBounds (r.removeFromLeft (26));
    browse.setBounds (r.removeFromRight (76));
    r.removeFromRight (4);
    save.setBounds (r.removeFromRight (62));
    r.removeFromRight (4);
    next.setBounds (r.removeFromRight (26));
    r.reduce (4, 0);
    box.setBounds (r);
}

// ============================================================================
// Faceplate
// ============================================================================

namespace
{
const char* tabName (Page p)
{
    switch (p)
    {
        case Page::EngineOne:   return "ENGINE ONE";
        case Page::SampleSynth: return "SAMPLE SYNTH";
        case Page::SuperSaw:    return "SUPERSAW";
        case Page::Mixer:       return "MIXER";
        case Page::Mod:         return "MOD";
        case Page::Events:      return "EVENTS";
        case Page::Count:
        default:                return "";
    }
}

// Phase in which a not-yet-built page arrives (empty = available now).
const char* tabPhase (Page p)
{
    switch (p)
    {
        case Page::EngineOne: case Page::SampleSynth: case Page::SuperSaw: case Page::Mixer: case Page::Mod: case Page::Events: case Page::Count:
        default:                return "";
    }
}
} // namespace

Faceplate::Faceplate (MonolithProcessor& p) : processor (p), presetBar (p.presets)
{
    addAndMakeVisible (presetBar);
    presetBar.onBrowse = [this] { openPresetBrowser(); };
    logo = ImageCache::getFromMemory (MonolithAssets::logo_png, MonolithAssets::logo_pngSize);
    auto& s = p.apvts;

    midiTo = std::make_unique<LabeledChoice> (s, IDs::mode, "MIDI To");
    master = std::make_unique<LabeledKnob> (s, IDs::gain, "Master");
    addAndMakeVisible (*midiTo);
    addAndMakeVisible (*master);
    addAndMakeVisible (meter);
    addAndMakeVisible (activeLed);

    if (auto* choice = dynamic_cast<AudioParameterChoice*> (s.getParameter (IDs::mpe)))
        mpeBox.addItemList (choice->choices, 1);
    mpeBox.setJustificationType (Justification::centred);
    mpeBox.setTooltip ("MPE: per-note pitch bend (member range), pressure and timbre. Lower zone, master channel 1.");
    addAndMakeVisible (mpeBox);
    mpeAttachment = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (s, IDs::mpe, mpeBox);

    for (int i = 0; i < (int) Page::Count; ++i)
    {
        auto& t = tabs[(size_t) i];
        const auto pg = static_cast<Page> (i);
        t.setButtonText (tabName (pg));
        t.getProperties().set ("phase", String (tabPhase (pg)));
        t.setRadioGroupId (7001);
        t.setClickingTogglesState (true);
        t.setEnabled (String (tabPhase (pg)).isEmpty());
        t.onClick = [this, pg] { setPage (pg); };
        addAndMakeVisible (t);
    }

    engineOnePage = std::make_unique<EngineOnePage> (p, [this] { openEdit (Page::EngineOne); });
    eventsPage    = std::make_unique<EventsPage>    (p, [this] { openEdit (Page::Events); });
    mixerPage     = std::make_unique<MixerPage>     (p);
    modPage       = std::make_unique<ModPage>       (p);
    samplePage    = std::make_unique<SampleSynthPage> (p, [this] { openEdit (Page::SampleSynth); });
    sawPage       = std::make_unique<SuperSawPage> (p, [this] { openEdit (Page::SuperSaw); });
    addChildComponent (*sawPage);
    addChildComponent (*modPage);
    addChildComponent (*samplePage);
    addChildComponent (*engineOnePage);
    addChildComponent (*eventsPage);
    addChildComponent (*mixerPage);

    setPage (static_cast<Page> (jlimit (0, (int) Page::Count - 1, p.uiPage.load())));
}

void Faceplate::setPage (Page p)
{
    if (! tabs[(size_t) p].isEnabled())
        p = Page::EngineOne;

    page = p;
    editPanel.reset();   // switching pages closes an open EDIT panel (and the preset browser)
    presetBrowser.reset();
    processor.uiPage.store ((int) p);
    tabs[(size_t) p].setToggleState (true, dontSendNotification);
    engineOnePage->setVisible (p == Page::EngineOne);
    eventsPage->setVisible (p == Page::Events);
    mixerPage->setVisible (p == Page::Mixer);
    modPage->setVisible (p == Page::Mod);
    samplePage->setVisible (p == Page::SampleSynth);
    sawPage->setVisible (p == Page::SuperSaw);
    repaint();
}

void Faceplate::openEdit (Page p, int section)
{
    const bool events = p == Page::Events, sampler = p == Page::SampleSynth, saw = p == Page::SuperSaw;
    editPanel = std::make_unique<EditPanel> (processor.apvts,
                                             saw ? String (CharPointer_UTF8 ("SUPERSAW  \xc2\xb7  EDIT"))
                                                 : sampler ? String (CharPointer_UTF8 ("SAMPLE SYNTH  \xc2\xb7  EDIT"))
                                                 : events ? String (CharPointer_UTF8 ("SOUND EVENTS  \xc2\xb7  EDIT")) : String (CharPointer_UTF8 ("ENGINE ONE  \xc2\xb7  EDIT")),
                                             saw ? sawSections() : sampler ? sampleSections() : events ? eventsSections() : engineOneSections(),
                                             [this] { MessageManager::callAsync ([safe = SafePointer<Faceplate> (this)] { if (safe) safe->closeEdit(); }); });
    addAndMakeVisible (*editPanel);
    editPanel->setBounds (getLocalBounds());
    editPanel->showSection (section);
}

void Faceplate::showEngineOneView (bool analogView)
{
    engineOnePage->showView (analogView);
}

void Faceplate::closeEdit()
{
    editPanel.reset();
}

void Faceplate::openPresetBrowser()
{
    editPanel.reset();
    presetBrowser = std::make_unique<PresetBrowser> (processor.presets, [this]
    {
        MessageManager::callAsync ([safe = SafePointer<Faceplate> (this)] { if (safe) safe->presetBrowser.reset(); });
    });
    addAndMakeVisible (*presetBrowser);
    presetBrowser->setBounds (getLocalBounds());
}

void Faceplate::updateIndicators (float dt)
{
    const int mode = (int) processor.getPlayMode();
    const int mpe = (int) processor.apvts.getRawParameterValue (IDs::mpe)->load();
    if (mode != lastMode || mpe != lastMpe)
    {
        lastMode = mode;
        lastMpe = mpe;
        repaint();
    }
    meter.setLevel (processor.outputRms.load(), dt);
    presetBar.updateName();
    activeLed.setOn (processor.activeVoices.load() > 0);
    eventsPage->refreshLayers();
    if (mixerPage->isVisible())
        mixerPage->updateMeters (dt);
    if (modPage->isVisible())
        modPage->updateIndicators();
}

void Faceplate::resized()
{
    midiTo->setBounds (440, 24, 160, 48);
    activeLed.setBounds (448, 92, 14, 14);
    mpeBox.setBounds (520, 86, 84, 24);
    master->setBounds (610, 20, 84, 104);
    meter.setBounds (704, 24, 258, 122);
    presetBar.setBounds (300, 546, 460, 26);

    for (int i = 0; i < (int) Page::Count; ++i)
        tabs[(size_t) i].setBounds (40 + i * 155, 158, 145, 32);

    const Rectangle<int> pageArea (0, kPageTop, kWidth, kPageHeight);
    engineOnePage->setBounds (pageArea);
    eventsPage->setBounds (pageArea);
    mixerPage->setBounds (pageArea);
    modPage->setBounds (pageArea);
    samplePage->setBounds (pageArea);
    sawPage->setBounds (pageArea);
    if (editPanel != nullptr)
        editPanel->setBounds (getLocalBounds());
    if (presetBrowser != nullptr)
        presetBrowser->setBounds (getLocalBounds());
}

void Faceplate::paint (Graphics& g)
{
    const auto all = getLocalBounds().toFloat();

    // Outer frame and faceplate.
    g.fillAll (Palette::darkGraphite);
    const auto plate = all.reduced (12.0f);
    g.setGradientFill (ColourGradient (Palette::anthracite, plate.getX(), plate.getY(),
                                       Palette::darkGraphite, plate.getX(), plate.getBottom(), false));
    g.fillRoundedRectangle (plate, 10.0f);
    g.setColour (Palette::aluminium.withAlpha (0.55f));
    g.drawRoundedRectangle (plate, 10.0f, 2.0f);

    // Rack screws.
    for (const auto& c : { Point<float> (30, 30), Point<float> (970, 30), Point<float> (30, 570), Point<float> (970, 570) })
    {
        g.setGradientFill (ColourGradient (Colour (0xffd9dadb), c.x - 3, c.y - 3, Colour (0xff5d6061), c.x + 4, c.y + 4, false));
        g.fillEllipse (c.x - 6, c.y - 6, 12, 12);
        g.setColour (Colour (0xff202324));
        g.drawLine (c.x - 4, c.y + 4, c.x + 4, c.y - 4, 1.4f);
    }

    // Header: logo + wordmark + page subtitle.
    if (logo.isValid())
        g.drawImage (logo, Rectangle<float> (46, 26, 96, 70), RectanglePlacement::centred);

    g.setColour (Palette::cashmere);
    g.setFont (uiFont (40.0f, true));
    g.drawText ("MONOLITH", Rectangle<float> (158, 26, 280, 46), Justification::centredLeft);

    String subtitle;
    switch (page)
    {
        case Page::EngineOne: subtitle = CharPointer_UTF8 ("ENGINE ONE  \xc2\xb7  MATTER + ANALOG"); break;
        case Page::Events:    subtitle = CharPointer_UTF8 ("SOUND EVENTS  \xc2\xb7  IMPACT  \xc2\xb7  BOOM  \xc2\xb7  RISER"); break;
        case Page::Mixer:     subtitle = CharPointer_UTF8 ("MIXER  \xc2\xb7  ENGINE CHANNELS AND OUTPUTS"); break;
        case Page::Mod:       subtitle = CharPointer_UTF8 ("MOD  \xc2\xb7  LFO  \xc2\xb7  ENVELOPE  \xc2\xb7  MATRIX"); break;
        case Page::SampleSynth: subtitle = CharPointer_UTF8 ("SAMPLE SYNTH  \xc2\xb7  ZONES  \xc2\xb7  PLAYBACK"); break;
        case Page::SuperSaw:  subtitle = CharPointer_UTF8 ("SUPERSAW  \xc2\xb7  UNISON  \xc2\xb7  FILTER  \xc2\xb7  VOICES"); break;
        case Page::Count: default: break;
    }
    g.setColour (Palette::aluminium);
    g.setFont (uiFont (13.0f));
    g.drawText (subtitle, Rectangle<float> (160, 72, 280, 20), Justification::centredLeft);

    g.setColour (Palette::cashmere);
    g.setFont (uiFont (11.5f, true));
    g.drawText ("ACTIVE", Rectangle<float> (468, 90, 50, 18), Justification::centredLeft);

    g.setColour (Palette::aluminium.withAlpha (0.7f));
    g.setFont (uiFont (11.5f));
    auto playsWhat = [this]
    {
        using PM = MonolithProcessor::PlayMode;
        switch (processor.getPlayMode())
        {
            case PM::Matter:               return String ("notes play Engine One");
            case PM::SoundEvents:          return String (CharPointer_UTF8 ("notes fire events  \xc2\xb7  C3 = original"));
            case PM::SampleSynth:          return String ("notes play the Sample Synth");
            case PM::EngineOneAndSample:   return String ("notes play Engine One + Samples");
            case PM::SuperSaw:             return String ("notes play the SuperSaw");
            case PM::EngineOneAndSuperSaw: return String ("notes play Engine One + SuperSaw");
            case PM::AllThree:             return String ("notes play all three engines");
        }
        return String();
    };
    g.drawText (processor.getPlayMode() != MonolithProcessor::PlayMode::SoundEvents && lastMpe > 0
                    ? String ("MPE: bend + pressure per note") : playsWhat(),
                Rectangle<float> (440, 112, 250, 18), Justification::centredLeft);

    drawRule (g, 200.0f);

    // Footer: version left, signature bottom right ("fifty" + bold "ONE" + superscript three).
    g.setColour (Palette::aluminium.withAlpha (0.6f));
    g.setFont (uiFont (11.0f));
    g.drawText ("v0.13", Rectangle<float> (40, 552, 60, 20), Justification::centredLeft);
    g.setFont (uiFont (11.5f, true));
    g.setColour (Palette::cashmere.withAlpha (0.8f));
    g.drawText ("PRESET", Rectangle<float> (236, 549, 60, 20), Justification::centredRight);

    AttributedString signature;
    signature.append ("fifty", uiFont (20.0f), Palette::aluminium);
    signature.append ("ONE", uiFont (20.0f, true), Palette::aluminium);
    signature.append (String (CharPointer_UTF8 ("\xc2\xb3")), uiFont (20.0f), Palette::aluminium);
    signature.setJustification (Justification::bottomRight);
    signature.draw (g, Rectangle<float> (700, 542, 262, 30));
}

// ============================================================================
// MonolithEditor
// ============================================================================

MonolithEditor::MonolithEditor (MonolithProcessor& p)
    : AudioProcessorEditor (&p), processor (p), faceplate (p)
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (faceplate);
    faceplate.setBounds (0, 0, Faceplate::kWidth, Faceplate::kHeight);

    // Zoom 50 %..150 % with a fixed aspect ratio.
    setResizable (true, true);
    setResizeLimits (Faceplate::kWidth / 2, Faceplate::kHeight / 2, Faceplate::kWidth * 3 / 2, Faceplate::kHeight * 3 / 2);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio ((double) Faceplate::kWidth / (double) Faceplate::kHeight);
    setSize (Faceplate::kWidth, Faceplate::kHeight);

    startTimerHz (30);
}

MonolithEditor::~MonolithEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void MonolithEditor::resized()
{
    const float scale = (float) getWidth() / (float) Faceplate::kWidth;
    faceplate.setTransform (AffineTransform::scale (scale));
}
