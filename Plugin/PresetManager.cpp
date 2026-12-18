#include "PresetManager.h"

using namespace juce;

namespace
{
const Identifier kPresetTag  ("MONOLITH_PRESET");
const Identifier kPresetName ("presetName");
constexpr const char* kExtension = ".monolith";

struct FactoryPreset
{
    const char* name;
    const char* category;
    PresetScope scope;
    std::vector<std::pair<const char*, float>> values;   // plain values; everything else = default
};

// Index reference (see the parameter layout):
//  materials  0 Steel 1 Metal 2 Aluminium 3 Glass 4 Wood 5 Stone 6 Plastic 7 Rubber 8 Ceramic
//  shapes     0 Bar 1 Plate 2 Membrane 3 Shell 4 Block
//  filter     0 Off 1 LP12 2 LP24 3 HP12 4 HP24 5 BP 6 Notch 7 Ladder
//  lfo shape  0 Sine 1 Tri 2 SawUp 3 SawDown 4 Square 5 S&H 6 SmoothRandom
//  sync       0 Free 1 4Bars 2 2Bars 3 1Bar 4 1/2 5 1/4 6 1/8 7 1/16
//  sources    1 LFO1 2 LFO2 3 ModEnv 4 Velocity 5 Note 6 ModWheel 7 Aftertouch 8 Expression 9 Random
//  dests      1 Cutoff 2 Reso 3 Drive 4 Morph 5 Damping 6 Size 7 Position 8 E1Vol 9 E1Pan 10 EvVol
//             11 LFO1Rate 12 LFO2Rate 13 E1SpecShift 14 E1SpecBlur 15 EvSpecShift 16 EvSpecBlur
//             17 E1AnCutoff 18 E1AnPw 19 E1Osc2Pitch 20 SsCutoff 21 SsPitch 22 SsStart 23 SsVolume
//             24 SsMorph 25 SsSpeed 26 SawDetune 27 SawMix 28 SawCutoff 29 SawPitch 30 SawVolume
//             31 SawWidth 32 SawDensity 33 SawPan 34 SawRandom 35 SawSpread
//  saw config 0 Classic 1 Wide 2 Dense 3 Asymmetric 4 Experimental 5 Custom
//  play mode  0 Engine One 1 Sound Events 2 Sample Synth 3 E1+Sample 4 SuperSaw 5 E1+SuperSaw 6 All Three
//  generator  0 Impact 1 Boom 2 Riser
const std::vector<FactoryPreset>& factory()
{
    static const std::vector<FactoryPreset> presets = {
        { "Init", "Basic", PresetScope::Patch, {} },

        { "Steel Cathedral", "Metal", PresetScope::Patch, {
            { "matter.materialA", 0 }, { "matter.materialB", 3 }, { "matter.morph", 0.25f }, { "matter.shape", 1 },
            { "matter.hardness", 0.7f }, { "matter.damping", 0.5f }, { "matter.width", 0.9f },
            { "e1.filter.type", 2 }, { "e1.filter.cutoff", 9000.0f }, { "e1.filter.resonance", 0.1f },
            { "e1.spec.on", 1 }, { "e1.spec.blur", 0.45f }, { "e1.spec.mix", 0.35f } } },

        { "Glass Shimmer", "Spectral", PresetScope::Patch, {
            { "matter.materialA", 3 }, { "matter.materialB", 0 }, { "matter.hardness", 0.5f },
            { "e1.spec.on", 1 }, { "e1.spec.shift", 12.0f }, { "e1.spec.blur", 0.7f }, { "e1.spec.contrast", 0.2f },
            { "e1.spec.mix", 0.6f }, { "mix.e1.volume", 6.0f },
            { "mod.lfo2.rate", 0.12f },
            { "mod.slot1.source", 2 }, { "mod.slot1.dest", 13 }, { "mod.slot1.amount", 0.125f } } },

        { "Dark Plate Drone", "Drone", PresetScope::Patch, {
            { "matter.materialA", 1 }, { "matter.materialB", 5 }, { "matter.shape", 1 }, { "matter.hardness", 0.35f },
            { "matter.damping", 0.4f }, { "mix.e1.volume", 4.0f },
            { "e1.filter.type", 7 }, { "e1.filter.cutoff", 700.0f }, { "e1.filter.resonance", 0.55f }, { "e1.filter.drive", 0.3f },
            { "mod.lfo1.shape", 6 }, { "mod.lfo1.rate", 0.6f }, { "mod.lfo2.rate", 0.15f },
            { "mod.env.attack", 3.0f }, { "mod.env.decay", 4.0f }, { "mod.env.sustain", 0.7f }, { "mod.env.release", 3.0f },
            { "mod.slot1.source", 1 }, { "mod.slot1.dest", 1 }, { "mod.slot1.amount", 0.35f },
            { "mod.slot2.source", 3 }, { "mod.slot2.dest", 1 }, { "mod.slot2.amount", 0.45f },
            { "mod.slot3.source", 3 }, { "mod.slot3.dest", 4 }, { "mod.slot3.amount", 0.9f },
            { "mod.slot4.source", 2 }, { "mod.slot4.dest", 9 }, { "mod.slot4.amount", 0.5f } } },

        { "Wooden Pulse", "Rhythmic", PresetScope::Patch, {
            { "matter.materialA", 4 }, { "matter.hardness", 0.8f }, { "matter.damping", 0.6f },
            { "e1.filter.type", 1 }, { "e1.filter.cutoff", 3000.0f }, { "e1.filter.resonance", 0.3f },
            { "mod.lfo1.shape", 4 }, { "mod.lfo1.sync", 6 }, { "mod.lfo2.rate", 0.2f },
            { "mod.slot1.source", 1 }, { "mod.slot1.dest", 8 }, { "mod.slot1.amount", -0.5f },
            { "mod.slot2.source", 2 }, { "mod.slot2.dest", 1 }, { "mod.slot2.amount", 0.3f } } },

        { "Velocity Gong", "Metal", PresetScope::Patch, {
            { "matter.materialA", 1 }, { "matter.materialB", 8 }, { "matter.shape", 3 }, { "matter.size", -12.0f },
            { "matter.hardness", 0.5f }, { "matter.damping", 0.6f },
            { "e1.filter.type", 1 }, { "e1.filter.cutoff", 2000.0f },
            { "mod.slot1.source", 4 }, { "mod.slot1.dest", 4 }, { "mod.slot1.amount", 0.8f },
            { "mod.slot2.source", 4 }, { "mod.slot2.dest", 1 }, { "mod.slot2.amount", 0.4f } } },

        { "Impact Slam", "Impacts", PresetScope::Patch, {
            { "global.mode", 1 }, { "event.type", 0 }, { "event.material", 0 },
            { "event.intensity", 0.9f }, { "event.tone", 0.6f }, { "event.tail", 0.6f } } },

        { "Sub Drop Abyss", "Booms", PresetScope::Patch, {
            { "global.mode", 1 }, { "event.type", 1 }, { "event.length", 6.0f },
            { "event.intensity", 0.85f }, { "event.tone", 0.3f }, { "event.tail", 0.8f },
            { "events.spec.on", 1 }, { "events.spec.blur", 0.5f }, { "events.spec.mix", 0.3f }, { "events.spec.tilt", -0.3f } } },

        { "Spectral Riser", "Risers", PresetScope::Patch, {
            { "global.mode", 1 }, { "event.type", 2 }, { "event.length", 8.0f },
            { "event.intensity", 0.8f }, { "event.tone", 0.6f },
            { "events.spec.on", 1 }, { "events.spec.blur", 0.6f }, { "events.spec.mix", 0.5f },
            { "mod.slot1.source", 6 }, { "mod.slot1.dest", 15 }, { "mod.slot1.amount", 0.5f } } },

        // Engine One analog section (Phase 3). Source: 1 Analog, 2 Analog > Body, 3 Layer.
        { "Analog Brass", "Analog", PresetScope::Patch, {
            { "e1.source", 1 }, { "e1.an.osc2.level", 0.8f }, { "e1.an.osc2.fine", 7.0f },
            { "e1.an.cutoff", 900.0f }, { "e1.an.resonance", 0.15f }, { "e1.an.envamount", 0.55f },
            { "e1.an.fenv.attack", 0.04f }, { "e1.an.fenv.decay", 0.5f }, { "e1.an.fenv.sustain", 0.4f }, { "e1.an.fenv.release", 0.3f },
            { "e1.an.aenv.attack", 0.03f }, { "e1.an.aenv.decay", 0.3f }, { "e1.an.aenv.sustain", 0.9f }, { "e1.an.aenv.release", 0.3f } } },

        { "Sync Lead", "Analog", PresetScope::Patch, {
            { "e1.source", 1 }, { "e1.an.osc1.level", 0.0f }, { "e1.an.osc2.level", 1.0f }, { "e1.an.sync", 1 },
            { "e1.an.osc2.semitone", 7.0f }, { "e1.an.osc2.fine", 0.0f },
            { "e1.an.cutoff", 5000.0f }, { "e1.an.resonance", 0.2f }, { "e1.an.envamount", 0.2f }, { "e1.an.aenv.release", 0.2f },
            { "mod.env.attack", 0.001f }, { "mod.env.decay", 1.2f }, { "mod.env.sustain", 0.2f },
            { "mod.slot1.source", 3 }, { "mod.slot1.dest", 19 }, { "mod.slot1.amount", 0.5f } } },

        { "Poly-Mod Bell", "Analog", PresetScope::Patch, {
            { "e1.source", 1 }, { "e1.an.osc1.saw", 0 }, { "e1.an.osc1.tri", 1 },
            { "e1.an.osc2.octave", 3 }, { "e1.an.osc2.semitone", 7.0f }, { "e1.an.osc2.level", 0.0f },
            { "e1.an.pm.osc2.pitch", 0.35f }, { "e1.an.cutoff", 6000.0f }, { "e1.an.envamount", 0.3f },
            { "e1.an.fenv.decay", 0.8f }, { "e1.an.fenv.sustain", 0.0f },
            { "e1.an.aenv.attack", 0.001f }, { "e1.an.aenv.decay", 1.5f }, { "e1.an.aenv.sustain", 0.0f }, { "e1.an.aenv.release", 1.2f } } },

        { "Bowed Steel", "Analog > Body", PresetScope::Patch, {
            { "e1.source", 2 }, { "matter.materialA", 0 }, { "matter.materialB", 3 }, { "matter.shape", 1 }, { "matter.damping", 0.6f },
            { "e1.an.osc1.pulse", 1 }, { "e1.an.cutoff", 2500.0f }, { "e1.an.envamount", 0.1f },
            { "e1.an.aenv.attack", 0.4f }, { "e1.an.aenv.sustain", 1.0f }, { "e1.an.aenv.release", 0.8f },
            { "e1.an.body.drive", 0.3f }, { "e1.an.body.direct", 0.1f }, { "e1.an.body.strike", 0.1f },
            { "mod.slot1.source", 6 }, { "mod.slot1.dest", 17 }, { "mod.slot1.amount", 0.4f } } },

        { "Glass Bow Pad", "Analog > Body", PresetScope::Patch, {
            { "e1.source", 2 }, { "matter.materialA", 3 }, { "matter.materialB", 8 }, { "matter.shape", 3 },
            { "e1.an.osc1.tri", 1 }, { "e1.an.cutoff", 1800.0f }, { "e1.an.envamount", 0.0f },
            { "e1.an.aenv.attack", 1.2f }, { "e1.an.aenv.sustain", 1.0f }, { "e1.an.aenv.release", 2.5f },
            { "e1.an.body.drive", 0.15f }, { "e1.an.body.direct", 0.15f }, { "e1.an.body.strike", 0.0f },
            { "e1.spec.on", 1 }, { "e1.spec.blur", 0.5f }, { "e1.spec.mix", 0.4f } } },

        { "Prophet Over Bell", "Layer", PresetScope::Patch, {
            { "e1.source", 3 }, { "matter.materialA", 8 }, { "matter.hardness", 0.8f },
            { "e1.an.cutoff", 1200.0f }, { "e1.an.envamount", 0.4f }, { "e1.an.level", -4.0f },
            { "e1.an.aenv.attack", 0.3f }, { "e1.an.aenv.release", 1.0f } } },

        // SuperSaw (Phase 6). New patches go after the older ones: host program numbers stay.
        { "Supersaw Lead", "SuperSaw", PresetScope::Patch, {
            { "global.mode", 4 }, { "sw.density", 7.0f }, { "sw.detune", 0.45f }, { "sw.mix", 0.65f }, { "sw.stereo", 0.9f },
            { "sw.cutoff", 9000.0f }, { "sw.resonance", 0.15f }, { "sw.drive", 0.15f },
            { "sw.aenv.attack", 0.005f }, { "sw.aenv.decay", 0.3f }, { "sw.aenv.sustain", 0.85f }, { "sw.aenv.release", 0.35f } } },

        { "Hyper Wall", "SuperSaw", PresetScope::Patch, {
            { "global.mode", 4 }, { "sw.config", 2 }, { "sw.density", 16.0f }, { "sw.detune", 0.6f }, { "sw.mix", 0.8f }, { "sw.stereo", 1.0f },
            { "sw.drift", 0.3f }, { "sw.sub", 0.3f }, { "sw.cutoff", 2500.0f }, { "sw.envamount", 0.25f },
            { "sw.fenv.attack", 1.5f }, { "sw.fenv.decay", 3.0f }, { "sw.fenv.sustain", 0.4f }, { "sw.fenv.release", 2.0f },
            { "sw.aenv.attack", 1.2f }, { "sw.aenv.decay", 2.0f }, { "sw.aenv.sustain", 0.9f }, { "sw.aenv.release", 3.0f },
            { "sw.spec.on", 1 }, { "sw.spec.blur", 0.35f }, { "sw.spec.mix", 0.3f }, { "mix.sw.volume", -4.0f },
            { "mod.lfo2.rate", 0.1f }, { "mod.slot1.source", 2 }, { "mod.slot1.dest", 28 }, { "mod.slot1.amount", 0.15f } } },

        { "Saw Pluck", "SuperSaw", PresetScope::Patch, {
            { "global.mode", 4 }, { "sw.density", 5.0f }, { "sw.detune", 0.3f }, { "sw.mix", 0.5f },
            { "sw.cutoff", 400.0f }, { "sw.resonance", 0.3f }, { "sw.envamount", 0.55f }, { "sw.velocity", 0.7f },
            { "sw.fenv.attack", 0.0f }, { "sw.fenv.decay", 0.35f }, { "sw.fenv.sustain", 0.0f }, { "sw.fenv.release", 0.3f },
            { "sw.aenv.attack", 0.001f }, { "sw.aenv.decay", 0.5f }, { "sw.aenv.sustain", 0.0f }, { "sw.aenv.release", 0.4f } } },

        { "Glide Lead", "SuperSaw", PresetScope::Patch, {
            { "global.mode", 4 }, { "sw.voicemode", 2 }, { "sw.glide", 0.12f }, { "sw.config", 3 }, { "sw.density", 9.0f }, { "sw.fatness", 0.4f }, { "sw.detune", 0.3f },
            { "sw.sub", 0.4f }, { "sw.cutoff", 5000.0f }, { "sw.resonance", 0.25f }, { "sw.drive", 0.3f },
            { "mod.slot1.source", 6 }, { "mod.slot1.dest", 28 }, { "mod.slot1.amount", 0.3f } } },

        { "Bells Over Saws", "Layer", PresetScope::Patch, {
            { "global.mode", 5 }, { "matter.materialA", 8 }, { "matter.hardness", 0.8f },
            { "sw.config", 1 }, { "sw.density", 7.0f }, { "sw.detune", 0.4f }, { "sw.cutoff", 3000.0f },
            { "sw.aenv.attack", 0.6f }, { "sw.aenv.release", 1.5f }, { "mix.sw.volume", -6.0f } } },

        // Engine One only
        { "Analog Bass", "Engine One", PresetScope::EngineOne, {
            { "e1.source", 1 }, { "e1.an.osc1.octave", 1 }, { "e1.an.osc2.octave", 1 }, { "e1.an.sub", 0.6f },
            { "e1.an.cutoff", 400.0f }, { "e1.an.resonance", 0.35f }, { "e1.an.envamount", 0.5f },
            { "e1.an.fenv.decay", 0.25f }, { "e1.an.fenv.sustain", 0.1f },
            { "e1.an.aenv.decay", 0.4f }, { "e1.an.aenv.sustain", 0.7f }, { "e1.an.aenv.release", 0.1f } } },

        { "Ceramic Bells", "Engine One", PresetScope::EngineOne, {
            { "matter.materialA", 8 }, { "matter.materialB", 3 }, { "matter.hardness", 0.9f },
            { "matter.position", 0.15f }, { "matter.damping", 0.8f }, { "matter.width", 0.8f } } },

        { "Rubber Thud", "Engine One", PresetScope::EngineOne, {
            { "matter.materialA", 7 }, { "matter.shape", 4 }, { "matter.size", -12.0f }, { "matter.hardness", 0.3f },
            { "e1.filter.type", 2 }, { "e1.filter.cutoff", 1500.0f } } },

        // SuperSaw only
        { "Unison Bass", "SuperSaw", PresetScope::SuperSaw, {
            { "sw.octave", -1 }, { "sw.voicemode", 1 }, { "sw.density", 5.0f }, { "sw.fatness", 0.5f }, { "sw.detune", 0.2f }, { "sw.mix", 0.4f },
            { "sw.stereo", 0.3f }, { "sw.sub", 0.7f }, { "sw.cutoff", 600.0f }, { "sw.resonance", 0.2f }, { "sw.envamount", 0.35f },
            { "sw.fenv.decay", 0.4f }, { "sw.fenv.sustain", 0.2f },
            { "sw.aenv.attack", 0.002f }, { "sw.aenv.decay", 0.3f }, { "sw.aenv.sustain", 0.8f }, { "sw.aenv.release", 0.15f } } },

        { "Retrigger Stab", "SuperSaw", PresetScope::SuperSaw, {
            { "sw.retrigger", 1 }, { "sw.random", 0.15f }, { "sw.config", 1 }, { "sw.density", 9.0f }, { "sw.detune", 0.5f }, { "sw.cutoff", 1800.0f }, { "sw.envamount", 0.4f },
            { "sw.fenv.decay", 0.25f }, { "sw.fenv.sustain", 0.1f },
            { "sw.aenv.attack", 0.001f }, { "sw.aenv.decay", 0.35f }, { "sw.aenv.sustain", 0.0f }, { "sw.aenv.release", 0.25f } } },

        // Sound Events only
        { "Glass Impact", "Sound Events", PresetScope::Events, {
            { "event.type", 0 }, { "event.material", 3 }, { "event.intensity", 0.8f },
            { "event.tone", 0.8f }, { "event.tail", 0.5f } } },
    };
    return presets;
}

String legalFileName (const String& name)
{
    // Letters (any language), digits, spaces, '.', '_' and '-' only.
    String out;
    for (auto c : name)
        if (CharacterFunctions::isLetterOrDigit (c) || c == ' ' || c == '.' || c == '_' || c == '-')
            out << String::charToString (c);
    return out.trim().substring (0, 80);
}

PresetScope scopeFromTag (const String& tag)
{
    if (tag == "engine1") return PresetScope::EngineOne;
    if (tag == "events")  return PresetScope::Events;
    if (tag == "samplesynth") return PresetScope::SampleSynth;
    if (tag == "supersaw") return PresetScope::SuperSaw;
    return PresetScope::Patch;
}
} // namespace

PresetManager::PresetManager (AudioProcessorValueTreeState& state) : apvts (state)
{
    userFolder = defaultUserFolder();
}

bool PresetManager::inScope (const String& id, PresetScope scope)
{
    switch (scope)
    {
        case PresetScope::EngineOne: return id.startsWith ("matter.") || id.startsWith ("e1.");
        case PresetScope::Events:    return id.startsWith ("event.") || id.startsWith ("events.");
        case PresetScope::SampleSynth: return id.startsWith ("ss.");
        case PresetScope::SuperSaw:  return id.startsWith ("sw.");
        case PresetScope::Patch:     return id != "mix.e1.output" && id != "mix.ss.output" && id != "mix.sw.output";   // routing belongs to the session
    }
    return false;
}

String PresetManager::scopeName (PresetScope s)
{
    switch (s)
    {
        case PresetScope::EngineOne: return "Engine One";
        case PresetScope::Events:    return "Sound Events";
        case PresetScope::SampleSynth: return "Sample Synth";
        case PresetScope::SuperSaw:  return "SuperSaw";
        case PresetScope::Patch:     break;
    }
    return "Patch";
}

String PresetManager::scopeTag (PresetScope s)
{
    switch (s)
    {
        case PresetScope::EngineOne: return "engine1";
        case PresetScope::Events:    return "events";
        case PresetScope::SampleSynth: return "samplesynth";
        case PresetScope::SuperSaw:  return "supersaw";
        case PresetScope::Patch:     break;
    }
    return "patch";
}

int PresetManager::numFactory() { return (int) factory().size(); }

PresetInfo PresetManager::factoryInfo (int index)
{
    PresetInfo info;
    if (! isPositiveAndBelow (index, numFactory()))
        return info;
    const auto& f = factory()[(size_t) index];
    info.name = f.name;
    info.category = f.category;
    info.scope = f.scope;
    info.factory = true;
    info.factoryIndex = index;
    info.bank = "Factory";
    return info;
}

int PresetManager::numFactoryPatches()
{
    int n = 0;
    for (const auto& f : factory())
        if (f.scope == PresetScope::Patch) ++n;
    return n;
}

int PresetManager::factoryIndexOfProgram (int program)
{
    int n = 0;
    for (int i = 0; i < numFactory(); ++i)
        if (factory()[(size_t) i].scope == PresetScope::Patch && n++ == program)
            return i;
    return -1;
}

File PresetManager::defaultUserFolder()
{
    return File::getSpecialLocation (File::userDocumentsDirectory).getChildFile ("MONOLITH").getChildFile ("Presets");
}

void PresetManager::setUserFolder (const File& folder)
{
    userFolder = folder;
    refresh();
}

void PresetManager::refresh()
{
    list.clearQuick();
    for (int i = 0; i < numFactory(); ++i)
        list.add (factoryInfo (i));

    if (! userFolder.isDirectory())
        return;

    // Bank = the sub-folder (one level), or "User" for files directly in the preset folder.
    Array<PresetInfo> user;
    for (const auto& entry : RangedDirectoryIterator (userFolder, true, String ("*") + kExtension, File::findFiles))
    {
        const auto file = entry.getFile();
        const auto parent = file.getParentDirectory();
        if (parent != userFolder && parent.getParentDirectory() != userFolder)
            continue;   // deeper folders are not banks
        const auto xml = parseXML (file);
        if (xml == nullptr || ! xml->hasTagName (kPresetTag.toString()))
            continue;
        PresetInfo info;
        info.name = xml->getStringAttribute ("name", file.getFileNameWithoutExtension());
        info.category = xml->getStringAttribute ("category", "User");
        info.scope = scopeFromTag (xml->getStringAttribute ("scope"));
        info.factory = false;
        info.bank = parent == userFolder ? String ("User") : parent.getFileName();
        info.file = file;
        user.add (info);
    }
    std::sort (user.begin(), user.end(), [] (const PresetInfo& a, const PresetInfo& b)
    {
        if (a.bank != b.bank) return a.bank == "User" || (b.bank != "User" && a.bank.compareNatural (b.bank) < 0);
        return a.name.compareNatural (b.name) < 0;
    });
    list.addArray (user);
}

ValueTree PresetManager::capture (const String& name, const String& category, PresetScope scope) const
{
    ValueTree tree (kPresetTag);
    tree.setProperty ("name", name, nullptr);
    tree.setProperty ("category", category, nullptr);
    tree.setProperty ("scope", scopeTag (scope), nullptr);
    tree.setProperty ("schemaVersion", 4, nullptr);
    for (auto* p : apvts.processor.getParameters())
        if (auto* rp = dynamic_cast<RangedAudioParameter*> (p))
            if (inScope (rp->getParameterID(), scope))
            {
                ValueTree child ("PARAM");
                child.setProperty ("id", rp->getParameterID(), nullptr);
                child.setProperty ("value", rp->convertFrom0to1 (rp->getValue()), nullptr);
                tree.appendChild (child, nullptr);
            }
    if (scope == PresetScope::Patch || scope == PresetScope::SampleSynth)
    {
        const auto zones = apvts.state.getChildWithName ("SAMPLE_SYNTH");
        tree.appendChild (zones.isValid() ? zones.createCopy() : ValueTree ("SAMPLE_SYNTH"), nullptr);
    }
    if (scope == PresetScope::Patch || scope == PresetScope::SuperSaw)
    {
        const auto custom = apvts.state.getChildWithName ("SAW_CUSTOM");
        if (custom.isValid())
            tree.appendChild (custom.createCopy(), nullptr);
    }
    return tree;
}

void PresetManager::apply (const ValueTree& preset)
{
    const auto scope = scopeFromTag (preset.getProperty ("scope").toString());
    for (auto* p : apvts.processor.getParameters())
    {
        auto* rp = dynamic_cast<RangedAudioParameter*> (p);
        if (rp == nullptr || ! inScope (rp->getParameterID(), scope))
            continue;

        float normalised = rp->getDefaultValue();
        const auto child = preset.getChildWithProperty ("id", rp->getParameterID());
        if (child.isValid() && child.hasProperty ("value"))
            normalised = rp->convertTo0to1 ((float) child.getProperty ("value"));

        if (std::abs (normalised - rp->getValue()) > 1.0e-7f)
        {
            rp->beginChangeGesture();
            rp->setValueNotifyingHost (normalised);
            rp->endChangeGesture();
        }
    }
    // Samples: only when the preset carries zones (user presets do; factory presets don't).
    const auto zones = preset.getChildWithName ("SAMPLE_SYNTH");
    if (zones.isValid() && (scope == PresetScope::Patch || scope == PresetScope::SampleSynth))
    {
        auto target = apvts.state.getOrCreateChildWithName ("SAMPLE_SYNTH", nullptr);
        target.copyPropertiesAndChildrenFrom (zones, nullptr);
        if (onSampleZonesLoaded)
            onSampleZonesLoaded();
    }
    // SuperSaw Custom table: only when the preset carries one.
    const auto custom = preset.getChildWithName ("SAW_CUSTOM");
    if (custom.isValid() && (scope == PresetScope::Patch || scope == PresetScope::SuperSaw))
    {
        auto target = apvts.state.getOrCreateChildWithName ("SAW_CUSTOM", nullptr);
        target.copyPropertiesAndChildrenFrom (custom, nullptr);
        if (onSawCustomLoaded)
            onSawCustomLoaded();
    }
    setCurrentName (preset.getProperty ("name").toString());
}

bool PresetManager::loadFactory (int index)
{
    if (! isPositiveAndBelow (index, numFactory()))
        return false;
    const auto& f = factory()[(size_t) index];
    ValueTree tree (kPresetTag);
    tree.setProperty ("name", f.name, nullptr);
    tree.setProperty ("scope", scopeTag (f.scope), nullptr);
    for (const auto& [id, value] : f.values)
    {
        ValueTree child ("PARAM");
        child.setProperty ("id", id, nullptr);
        child.setProperty ("value", value, nullptr);
        tree.appendChild (child, nullptr);
    }
    apply (tree);
    return true;
}

bool PresetManager::loadFile (const File& file)
{
    const auto xml = parseXML (file);
    if (xml == nullptr || ! xml->hasTagName (kPresetTag.toString()))
        return false;
    apply (ValueTree::fromXml (*xml));
    return true;
}

bool PresetManager::load (int index)
{
    if (! isPositiveAndBelow (index, list.size()))
        return false;
    const auto& info = list.getReference (index);
    return info.factory ? loadFactory (info.factoryIndex) : loadFile (info.file);
}

File PresetManager::fileFor (const String& name, const String& bank) const
{
    const auto b = legalFileName (bank);
    const auto folder = b.isEmpty() || b == "User" ? userFolder : userFolder.getChildFile (b);
    return folder.getChildFile (legalFileName (name) + kExtension);
}

StringArray PresetManager::banks() const
{
    StringArray b { "Factory", "User" };
    for (const auto& p : list)
        b.addIfNotAlreadyThere (p.bank);
    return b;
}

StringArray PresetManager::categories (const String& bank) const
{
    StringArray c;
    for (const auto& p : list)
        if (bank.isEmpty() || p.bank == bank)
            c.addIfNotAlreadyThere (p.category);
    c.sortNatural();
    return c;
}

Result PresetManager::save (const String& name, const String& category, PresetScope scope, bool overwrite, const String& bank)
{
    const auto clean = legalFileName (name);
    if (clean.isEmpty())
        return Result::fail ("The preset needs a name.");
    const auto bankName = legalFileName (bank);
    if (bankName.equalsIgnoreCase ("Factory"))
        return Result::fail ("\"Factory\" is the built-in bank; choose another bank name.");
    const auto folder = bankName.isEmpty() || bankName == "User" ? userFolder : userFolder.getChildFile (bankName);
    if (! folder.createDirectory())
        return Result::fail ("Could not create the preset folder: " + folder.getFullPathName());

    const auto file = fileFor (clean, bankName);
    if (file.existsAsFile() && ! overwrite)
        return Result::fail ("exists");

    const auto xml = capture (clean, category.isNotEmpty() ? category : String ("User"), scope).createXml();
    if (xml == nullptr || ! xml->writeTo (file))
        return Result::fail ("Could not write " + file.getFullPathName());

    setCurrentName (clean);
    refresh();
    return Result::ok();
}

void PresetManager::setCurrentName (const String& name)
{
    // The name lives in the plugin state, so the DAW project remembers it.
    if (MessageManager::existsAndIsCurrentThread() || ! MessageManager::getInstanceWithoutCreating())
        apvts.state.setProperty (kPresetName, name, nullptr);
    else
        MessageManager::callAsync ([state = apvts.state, name]() mutable { state.setProperty (kPresetName, name, nullptr); });   // ValueTree copies share the same tree
}

String PresetManager::currentName() const
{
    return apvts.state.getProperty (kPresetName, "Init").toString();
}

int PresetManager::indexOfCurrent() const
{
    const auto name = currentName();
    for (int i = 0; i < list.size(); ++i)
        if (list.getReference (i).name == name)
            return i;
    return -1;
}
