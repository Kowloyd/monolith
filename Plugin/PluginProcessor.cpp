#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "monolith/core/SoftClip.h"

#include <cmath>

using namespace monolith::matter;
using namespace monolith::events;

namespace
{
juce::StringArray materialNames()
{
    juce::StringArray s;
    for (const auto& m : materialTable())
        s.add (m.name);
    return s;
}

// LFO sync divisions, length in beats (0 = free running).
struct SyncDivision { const char* name; double beats; };
constexpr SyncDivision kSyncDivisions[] = {
    { "Free", 0.0 }, { "4 Bars", 16.0 }, { "2 Bars", 8.0 }, { "1 Bar", 4.0 }, { "1/2", 2.0 }, { "1/4", 1.0 },
    { "1/8", 0.5 }, { "1/16", 0.25 }, { "1/4 T", 2.0 / 3.0 }, { "1/8 T", 1.0 / 3.0 }, { "1/16 T", 1.0 / 6.0 },
    { "1/4 D", 1.5 }, { "1/8 D", 0.75 },
};
constexpr int kNumSyncDivisions = (int) (sizeof (kSyncDivisions) / sizeof (kSyncDivisions[0]));

template <typename Enum, typename NameFn>
juce::StringArray enumNames (Enum count, NameFn nameOf)
{
    juce::StringArray s;
    for (int i = 0; i < static_cast<int> (count); ++i)
        s.add (nameOf (static_cast<Enum> (i)));
    return s;
}

// Analog section parameters: id suffix (after "e1.an."), in a fixed order used by readAnalog().
enum AnField
{
    O1Oct, O1Semi, O1Fine, O1Level, O1Saw, O1Tri, O1Pulse, O1Pw,
    O2Oct, O2Semi, O2Fine, O2Level, O2Saw, O2Tri, O2Pulse, O2Pw,
    Sync, Sub, SubOct, Noise, NoiseColor,
    PmO2Pitch, PmO2Pw, PmO2Cutoff, PmEnvPitch, PmEnvPw,
    Cutoff, Reso, Drive, KeyTrack, EnvAmt,
    FA, FD, FS, FR, AA, AD, AS, AR,
    Velocity, Drift, Retrigger, Spread, Level,
    BodyDrive, Direct, Strike,
    AnFieldCount
};

const char* const kAnFields[AnFieldCount] = {
    "osc1.octave", "osc1.semitone", "osc1.fine", "osc1.level", "osc1.saw", "osc1.tri", "osc1.pulse", "osc1.pw",
    "osc2.octave", "osc2.semitone", "osc2.fine", "osc2.level", "osc2.saw", "osc2.tri", "osc2.pulse", "osc2.pw",
    "sync", "sub", "sub.octave", "noise", "noise.color",
    "pm.osc2.pitch", "pm.osc2.pw", "pm.osc2.cutoff", "pm.env.pitch", "pm.env.pw",
    "cutoff", "resonance", "drive", "keytrack", "envamount",
    "fenv.attack", "fenv.decay", "fenv.sustain", "fenv.release", "aenv.attack", "aenv.decay", "aenv.sustain", "aenv.release",
    "velocity", "drift", "retrigger", "spread", "level",
    "body.drive", "body.direct", "body.strike",
};

// Sample Synth parameters: id suffix after "ss.", fixed order used by readSample().
enum SsField
{
    SsInterp, SsAttack, SsDecay, SsSustain, SsRelease, SsVelocity, SsTranspose, SsFine, SsStart,
    SsFilterType, SsCutoff, SsResonance, SsFilterDrive, SsKeyTrack,
    SsFxType, SsFxDrive, SsFxMix, SsBits, SsRate,
    SsMode, SsGrPos, SsGrScan, SsGrSpray, SsGrSize, SsGrDensity, SsGrPitch, SsGrPan, SsGrReverse, SsGrShape,
    SsTrSpeed, SsTrFormant, SsTrPreserve, SsTrPos, SsTrFrame, SsTrWidth, SsTrInertia, SsTrMorph,
    SsFieldCount
};
const char* const kSsFields[SsFieldCount] = {
    "interpolation", "attack", "decay", "sustain", "release", "velocity", "transpose", "fine", "start",
    "filter.type", "filter.cutoff", "filter.resonance", "filter.drive", "filter.keytrack",
    "fx.type", "fx.drive", "fx.mix", "fx.bits", "fx.rate",
    "mode", "grain.position", "grain.scan", "grain.spray", "grain.size", "grain.density", "grain.pitch", "grain.pan",
    "grain.reverse", "grain.shape",
    "transform.speed", "transform.formant", "transform.preserve", "transform.position", "transform.frame",
    "transform.width", "transform.inertia", "transform.morph",
};

// SuperSaw parameters: id suffix after "sw.", fixed order used by readSaw().
enum SwField
{
    SwDensity, SwDetune, SwMix, SwStereo, SwDrift, SwRetrigger, SwOctave, SwSemitone, SwFine,
    SwSub, SwSubOctave, SwNoise,
    SwCutoff, SwResonance, SwDrive, SwKeyTrack, SwEnvAmount,
    SwFenvA, SwFenvD, SwFenvS, SwFenvR, SwAenvA, SwAenvD, SwAenvS, SwAenvR, SwVelocity,
    SwVoiceMode, SwGlide,
    SwConfig, SwSpread, SwRandom, SwFat, SwKeyHp, SwFilterType,
    SwFieldCount
};
const char* const kSwFields[SwFieldCount] = {
    "density", "detune", "mix", "stereo", "drift", "retrigger", "octave", "semitone", "fine",
    "sub", "sub.octave", "noise",
    "cutoff", "resonance", "drive", "keytrack", "envamount",
    "fenv.attack", "fenv.decay", "fenv.sustain", "fenv.release", "aenv.attack", "aenv.decay", "aenv.sustain", "aenv.release", "velocity",
    "voicemode", "glide",
    "config", "spread", "random", "fatness", "keyhp", "filter.type",
};

juce::StringArray shapeNames()
{
    juce::StringArray s;
    for (int i = 0; i < kNumShapes; ++i)
        s.add (shapeName (static_cast<ShapeId> (i)));
    return s;
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout MonolithProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    auto pct = [] (float v, int) { return String (juce::roundToInt (v * 100.0f)) + " %"; };

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::materialA, 1 }, "Material A", materialNames(), 0));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::materialB, 1 }, "Material B", materialNames(), 3));
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { IDs::morph, 1 }, "Material Morph",
                     NormalisableRange<float> (0.0f, 1.0f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::shape, 1 }, "Shape", shapeNames(), 0));
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { IDs::size, 1 }, "Size",
                     NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f,
                     AudioParameterFloatAttributes().withLabel ("st")));
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { IDs::hardness, 1 }, "Hardness",
                     NormalisableRange<float> (0.0f, 1.0f), 0.6f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { IDs::position, 1 }, "Strike Position",
                     NormalisableRange<float> (0.0f, 1.0f), 0.3f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));

    NormalisableRange<float> dampRange (0.25f, 4.0f);
    dampRange.setSkewForCentre (1.0f);
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { IDs::damping, 1 }, "Damping", dampRange, 1.0f,
                     AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + " x"; })));
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { IDs::release, 1 }, "Release Mute",
                     NormalisableRange<float> (0.0f, 1.0f), 0.3f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { IDs::width, 1 }, "Width",
                     NormalisableRange<float> (0.0f, 1.0f), 0.6f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::quality, 1 }, "Quality",
                     StringArray { "Realtime (32 modes)", "High Quality (64 modes)", "Ultra (128 modes)" }, 1));
    p.push_back (std::make_unique<AudioParameterFloat>  (ParameterID { IDs::gain, 1 }, "Master Volume",
                     NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f, AudioParameterFloatAttributes().withLabel ("dB")));

    // Sound Event Generator
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::mode, 1 }, "Play Mode",
                     StringArray { "Engine One", "Sound Events", "Sample Synth", "Engine One + Sample Synth",
                                   "SuperSaw", "Engine One + SuperSaw", "All Three Engines" }, 0));

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::mpe, 1 }, "MPE",
                     StringArray { "MPE Off", CharPointer_UTF8 ("MPE \xc2\xb1" "24"), CharPointer_UTF8 ("MPE \xc2\xb1" "48"),
                                   CharPointer_UTF8 ("MPE \xc2\xb1" "96") }, 0));

    StringArray generators;
    for (int i = 0; i < kNumGenerators; ++i)
        generators.add (generatorName (static_cast<GeneratorId> (i)));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::evType, 1 }, "Event Generator", generators, 0));

    NormalisableRange<float> lengthRange (0.3f, 12.0f, 0.01f);
    lengthRange.setSkewForCentre (3.0f);
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::evLength, 1 }, "Event Length", lengthRange, 3.0f,
                     AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + " s"; })));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::evTune, 1 }, "Event Tune",
                     NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f, AudioParameterFloatAttributes().withLabel ("st")));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::evIntensity, 1 }, "Event Intensity",
                     NormalisableRange<float> (0.0f, 1.0f), 0.7f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::evTone, 1 }, "Event Tone",
                     NormalisableRange<float> (0.0f, 1.0f), 0.5f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::evTail, 1 }, "Event Tail",
                     NormalisableRange<float> (0.0f, 1.0f), 0.5f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::evVariation, 1 }, "Event Variation",
                     NormalisableRange<float> (0.0f, 1.0f), 0.3f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::evMaterial, 1 }, "Impact Material", materialNames(), 1));

    // Mixer: Engine One channel and the Sound Events channel
    NormalisableRange<float> volumeRange (-60.0f, 6.0f, 0.1f);
    volumeRange.setSkewForCentre (-12.0f);
    p.push_back (std::make_unique<SwitchParameter>  (ParameterID { IDs::e1On, 1 }, "Engine One On", true));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::e1Volume, 1 }, "Engine One Volume", volumeRange, 0.0f,
                     AudioParameterFloatAttributes().withLabel ("dB")));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::e1Pan, 1 }, "Engine One Pan",
                     NormalisableRange<float> (-1.0f, 1.0f), 0.0f,
                     AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                         { return std::abs (v) < 0.005f ? String ("C") : (v < 0 ? "L" : "R") + String (juce::roundToInt (std::abs (v) * 100.0f)); })));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::e1Width, 1 }, "Engine One Width",
                     NormalisableRange<float> (0.0f, 2.0f), 1.0f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::e1Output, 1 }, "Engine One Output",
                     StringArray { "Main", "Engine One Out" }, 0));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::evVolume, 1 }, "Sound Events Volume", volumeRange, 0.0f,
                     AudioParameterFloatAttributes().withLabel ("dB")));

    // Engine One filter (Off by default: an old project sounds exactly as before)
    auto hz = [] (float v, int) { return v < 1000.0f ? String (juce::roundToInt (v)) + " Hz" : String (v / 1000.0f, 2) + " kHz"; };
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::e1FilterType, 1 }, "Filter Type",
                     enumNames (monolith::FilterType::Count, monolith::filterTypeName), 0));
    NormalisableRange<float> cutoffRange (20.0f, 20000.0f);
    cutoffRange.setSkewForCentre (1000.0f);
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::e1Cutoff, 1 }, "Cutoff", cutoffRange, 5000.0f,
                     AudioParameterFloatAttributes().withStringFromValueFunction (hz)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::e1Resonance, 1 }, "Resonance",
                     NormalisableRange<float> (0.0f, 1.0f), 0.2f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::e1Drive, 1 }, "Drive",
                     NormalisableRange<float> (0.0f, 1.0f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::e1KeyTrack, 1 }, "Key Track",
                     NormalisableRange<float> (0.0f, 1.0f), 0.5f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));

    // Engine One source: MATTER keeps every older project exactly as it was.
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::e1Source, 1 }, "Engine One Source",
                     StringArray { "Matter", "Analog", "Analog > Body", "Layer" }, 0));

    // Engine One analog section
    {
        auto an = [] (int f) { return ParameterID { MonolithProcessor::anId (kAnFields[f]), 1 }; };
        auto cents = [] (float v, int) { return (v > 0.0f ? "+" : "") + String (juce::roundToInt (v)) + " ct"; };
        auto semis = [] (float v, int) { return (v > 0.0f ? "+" : "") + String (juce::roundToInt (v)) + " st"; };
        auto bip = [] (float v, int) { return (v > 0.0f ? "+" : "") + String (juce::roundToInt (v * 100.0f)) + " %"; };
        auto secs = [] (float v, int) { return v < 1.0f ? String (juce::roundToInt (v * 1000.0f)) + " ms" : String (v, 2) + " s"; };
        auto timeRange = [] (float maxS, float centre) { NormalisableRange<float> r (0.001f, maxS); r.setSkewForCentre (centre); return r; };
        const StringArray octaves { "-2", "-1", "0", "+1", "+2" };
        for (int o = 0; o < 2; ++o)
        {
            const String n = "Osc " + String (o + 1) + " ";
            const int b = o == 0 ? O1Oct : O2Oct;
            p.push_back (std::make_unique<AudioParameterChoice> (an (b + 0), n + "Octave", octaves, 2));
            p.push_back (std::make_unique<AudioParameterFloat> (an (b + 1), n + "Semitone", NormalisableRange<float> (-12.0f, 12.0f, 1.0f), 0.0f,
                             AudioParameterFloatAttributes().withStringFromValueFunction (semis)));
            p.push_back (std::make_unique<AudioParameterFloat> (an (b + 2), n + "Fine", NormalisableRange<float> (-50.0f, 50.0f, 0.1f), o == 0 ? 0.0f : 7.0f,
                             AudioParameterFloatAttributes().withStringFromValueFunction (cents)));
            p.push_back (std::make_unique<AudioParameterFloat> (an (b + 3), n + "Level", NormalisableRange<float> (0.0f, 1.0f), o == 0 ? 1.0f : 0.7f,
                             AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
            p.push_back (std::make_unique<SwitchParameter> (an (b + 4), n + "Saw", true));
            p.push_back (std::make_unique<SwitchParameter> (an (b + 5), n + "Triangle", false));
            p.push_back (std::make_unique<SwitchParameter> (an (b + 6), n + "Pulse", false));
            p.push_back (std::make_unique<AudioParameterFloat> (an (b + 7), n + "Pulse Width", NormalisableRange<float> (0.05f, 0.95f), 0.5f,
                             AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        }
        p.push_back (std::make_unique<SwitchParameter> (an (Sync), "Sync", false));
        p.push_back (std::make_unique<AudioParameterFloat> (an (Sub), "Sub Level", NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (an (SubOct), "Sub Octave", StringArray { "-1 Oct", "-2 Oct" }, 0));
        p.push_back (std::make_unique<AudioParameterFloat> (an (Noise), "Noise Level", NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (an (NoiseColor), "Noise Colour", StringArray { "White", "Pink" }, 0));
        const char* pmNames[] = { "Osc 2 > Pitch 1", "Osc 2 > PW 1", "Osc 2 > Cutoff", "Env > Pitch 1", "Env > PW 1" };
        for (int i = 0; i < 5; ++i)
            p.push_back (std::make_unique<AudioParameterFloat> (an (PmO2Pitch + i), String ("Poly-Mod ") + pmNames[i],
                             NormalisableRange<float> (-1.0f, 1.0f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (bip)));
        NormalisableRange<float> anCutoff (20.0f, 20000.0f);
        anCutoff.setSkewForCentre (1000.0f);
        p.push_back (std::make_unique<AudioParameterFloat> (an (Cutoff), "Analog Cutoff", anCutoff, 3000.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (hz)));
        p.push_back (std::make_unique<AudioParameterFloat> (an (Reso), "Analog Resonance", NormalisableRange<float> (0.0f, 1.0f), 0.2f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (an (Drive), "Analog Drive", NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (an (KeyTrack), "Analog Key Track", NormalisableRange<float> (0.0f, 1.0f), 0.5f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (an (EnvAmt), "Filter Env Amount", NormalisableRange<float> (-1.0f, 1.0f), 0.35f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (bip)));
        const float envDefaults[8] = { 0.005f, 0.4f, 0.3f, 0.4f, 0.003f, 0.2f, 0.8f, 0.3f };
        const char* envNames[8] = { "Filter Attack", "Filter Decay", "Filter Sustain", "Filter Release",
                                    "Amp Attack", "Amp Decay", "Amp Sustain", "Amp Release" };
        for (int i = 0; i < 8; ++i)
        {
            if (i % 4 == 2)
                p.push_back (std::make_unique<AudioParameterFloat> (an (FA + i), envNames[i], NormalisableRange<float> (0.0f, 1.0f), envDefaults[i],
                                 AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
            else
                p.push_back (std::make_unique<AudioParameterFloat> (an (FA + i), envNames[i], timeRange (i % 4 == 3 ? 20.0f : 10.0f, 0.5f), envDefaults[i],
                                 AudioParameterFloatAttributes().withStringFromValueFunction (secs)));
        }
        p.push_back (std::make_unique<AudioParameterFloat> (an (Velocity), "Velocity", NormalisableRange<float> (0.0f, 1.0f), 0.6f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (an (Drift), "Drift", NormalisableRange<float> (0.0f, 1.0f), 0.3f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<SwitchParameter> (an (Retrigger), "Phase Retrigger", false));
        p.push_back (std::make_unique<AudioParameterFloat> (an (Spread), "Spread", NormalisableRange<float> (0.0f, 1.0f), 0.2f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (an (Level), "Analog Level", NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f,
                         AudioParameterFloatAttributes().withLabel ("dB")));
        p.push_back (std::make_unique<AudioParameterFloat> (an (BodyDrive), "Body Drive", NormalisableRange<float> (0.0f, 1.0f), 0.2f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (an (Direct), "Body Direct", NormalisableRange<float> (0.0f, 1.0f), 0.2f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (an (Strike), "Body Strike", NormalisableRange<float> (0.0f, 1.0f), 0.3f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    }

    // Sample Synth (Engine Three)
    {
        auto sp = [] (int f) { return ParameterID { MonolithProcessor::ssId (kSsFields[f]), 1 }; };
        auto secs = [] (float v, int) { return v < 0.0005f ? String ("0 ms") : (v < 1.0f ? String (juce::roundToInt (v * 1000.0f)) + " ms" : String (v, 2) + " s"); };
        auto timeRange = [] (float maxS, float centre) { NormalisableRange<float> r (0.0f, maxS); r.setSkewForCentre (centre); return r; };
        p.push_back (std::make_unique<AudioParameterChoice> (sp (SsInterp), "Sample Interpolation",
                         enumNames (monolith::sample::Interpolation::Count, monolith::sample::interpolationName), 2));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsAttack), "Sample Attack", timeRange (10.0f, 0.3f), 0.002f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (secs)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsDecay), "Sample Decay", timeRange (10.0f, 0.5f), 0.5f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (secs)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsSustain), "Sample Sustain", NormalisableRange<float> (0.0f, 1.0f), 1.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsRelease), "Sample Release", timeRange (20.0f, 0.5f), 0.25f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (secs)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsVelocity), "Sample Velocity", NormalisableRange<float> (0.0f, 1.0f), 0.7f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsTranspose), "Sample Transpose", NormalisableRange<float> (-48.0f, 48.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withLabel ("st")));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsFine), "Sample Fine", NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 0.0f,
                         AudioParameterFloatAttributes().withLabel ("ct")));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsStart), "Sample Start", NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (sp (SsFilterType), "Sample Filter",
                         enumNames (monolith::FilterType::Count, monolith::filterTypeName), 0));
        NormalisableRange<float> ssCut (20.0f, 20000.0f);
        ssCut.setSkewForCentre (1000.0f);
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsCutoff), "Sample Cutoff", ssCut, 8000.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (hz)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsResonance), "Sample Resonance", NormalisableRange<float> (0.0f, 1.0f), 0.2f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsFilterDrive), "Sample Filter Drive", NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsKeyTrack), "Sample Key Track", NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (sp (SsFxType), "Sample Distortion",
                         enumNames (monolith::DistortionType::Count, monolith::distortionTypeName), 0));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsFxDrive), "Sample Drive", NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsFxMix), "Sample Drive Mix", NormalisableRange<float> (0.0f, 1.0f), 1.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsBits), "Sample Bits", NormalisableRange<float> (1.0f, 24.0f, 0.1f), 24.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return v >= 23.99f ? String ("Off") : String (v, 1) + " bit"; })));
        NormalisableRange<float> rateRange (0.0f, 48000.0f);
        rateRange.setSkewForCentre (8000.0f);
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsRate), "Sample Rate Reduce", rateRange, 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return v < 1.0f ? String ("Off") : String (juce::roundToInt (v)) + " Hz"; })));

        // Play mode and granular (Phase 5)
        p.push_back (std::make_unique<AudioParameterChoice> (sp (SsMode), "Sample Mode",
                         enumNames (monolith::sample::PlayMode::Count, monolith::sample::playModeName), 0));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsGrPos), "Grain Position", NormalisableRange<float> (0.0f, 1.0f), 0.3f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsGrScan), "Grain Scan", NormalisableRange<float> (-2.0f, 2.0f, 0.01f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + "x"; })));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsGrSpray), "Grain Spray", NormalisableRange<float> (0.0f, 1.0f, 0.0f, 0.5f), 0.05f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        NormalisableRange<float> sizeRange (5.0f, 1000.0f);
        sizeRange.setSkewForCentre (80.0f);
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsGrSize), "Grain Size", sizeRange, 80.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (juce::roundToInt (v)) + " ms"; })));
        NormalisableRange<float> densityRange (1.0f, 200.0f);
        densityRange.setSkewForCentre (20.0f);
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsGrDensity), "Grain Density", densityRange, 20.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " /s"; })));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsGrPitch), "Grain Pitch Random", NormalisableRange<float> (0.0f, 1200.0f, 0.0f, 0.5f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (juce::roundToInt (v)) + " ct"; })));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsGrPan), "Grain Pan Spread", NormalisableRange<float> (0.0f, 1.0f), 0.3f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsGrReverse), "Grain Reverse", NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (sp (SsGrShape), "Grain Shape",
                         enumNames (monolith::sample::GrainShape::Count, monolith::sample::grainShapeName), 0));

        // TRANSFORM (Phase 5b): Stretch, Scan, Scrub, Fold, Morph
        NormalisableRange<float> speedRange (0.05f, 4.0f);
        speedRange.setSkewForCentre (1.0f);
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsTrSpeed), "Stretch Speed", speedRange, 1.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + "x"; })));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsTrFormant), "Formant Shift", NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return (v > 0.0f ? "+" : "") + String (v, 1) + " st"; })));
        p.push_back (std::make_unique<SwitchParameter> (sp (SsTrPreserve), "Formant Preserve", true));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsTrPos), "Transform Position", NormalisableRange<float> (0.0f, 1.0f), 0.3f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        auto msRange = [] (float lo, float hi, float centre) { NormalisableRange<float> r (lo, hi); r.setSkewForCentre (centre); return r; };
        auto ms = [] (float v, int) { return String (juce::roundToInt (v)) + " ms"; };
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsTrFrame), "Scan Frame", msRange (5.0f, 200.0f, 30.0f), 20.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (ms)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsTrWidth), "Fold Width", msRange (5.0f, 2000.0f, 150.0f), 150.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (ms)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsTrInertia), "Scrub Inertia", msRange (5.0f, 3000.0f, 150.0f), 150.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (ms)));
        p.push_back (std::make_unique<AudioParameterFloat> (sp (SsTrMorph), "Morph", NormalisableRange<float> (0.0f, 1.0f), 0.5f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));

        // Mixer channel
        NormalisableRange<float> ssVol (-60.0f, 6.0f, 0.1f);
        ssVol.setSkewForCentre (-12.0f);
        p.push_back (std::make_unique<SwitchParameter> (ParameterID { IDs::ssOn, 1 }, "Sample Synth On", true));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::ssVolume, 1 }, "Sample Synth Volume", ssVol, 0.0f,
                         AudioParameterFloatAttributes().withLabel ("dB")));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::ssPan, 1 }, "Sample Synth Pan", NormalisableRange<float> (-1.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                             { return std::abs (v) < 0.005f ? String ("C") : (v < 0 ? "L" : "R") + String (juce::roundToInt (std::abs (v) * 100.0f)); })));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::ssWidth, 1 }, "Sample Synth Width", NormalisableRange<float> (0.0f, 2.0f), 1.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::ssOutput, 1 }, "Sample Synth Output",
                         StringArray { "Main", "Sample Synth Out" }, 0));
    }

    // SuperSaw
    {
        auto sw = [] (int f) { return ParameterID { MonolithProcessor::swId (kSwFields[f]), 1 }; };
        auto secs = [] (float v, int) { return v < 0.0005f ? String ("0 ms") : (v < 1.0f ? String (juce::roundToInt (v * 1000.0f)) + " ms" : String (v, 2) + " s"); };
        auto timeRange = [] (float maxS, float centre) { NormalisableRange<float> r (0.0f, maxS); r.setSkewForCentre (centre); return r; };
        auto addPct = [&] (int f, const char* name, float def)
        {
            p.push_back (std::make_unique<AudioParameterFloat> (sw (f), name, NormalisableRange<float> (0.0f, 1.0f), def,
                             AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        };
        p.push_back (std::make_unique<AudioParameterChoice> (sw (SwConfig), "Saw Config",
                         enumNames (monolith::supersaw::SawConfig::Count, monolith::supersaw::sawConfigName), 0));
        p.push_back (std::make_unique<AudioParameterFloat> (sw (SwDensity), "Saw Density", NormalisableRange<float> (1.0f, 16.0f, 0.01f), 7.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                             { return std::abs (v - std::round (v)) < 0.005f ? String (juce::roundToInt (v)) + " saws" : String (v, 2) + " saws"; })));
        p.push_back (std::make_unique<AudioParameterFloat> (sw (SwDetune), "Saw Detune", NormalisableRange<float> (0.0f, 1.0f), 0.35f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                             { return String (juce::roundToInt (v * 100.0f)) + " %  (" + String (monolith::supersaw::detuneCents (v), 1) + " ct)"; })));
        addPct (SwMix, "Saw Mix", 0.6f);
        addPct (SwStereo, "Saw Width", 0.8f);
        addPct (SwSpread, "Saw Spread", 0.5f);
        addPct (SwRandom, "Saw Random", 0.0f);
        addPct (SwFat, "Saw Fatness", 0.0f);
        p.push_back (std::make_unique<SwitchParameter> (sw (SwKeyHp), "Saw Key High-Pass", true));
        p.push_back (std::make_unique<AudioParameterChoice> (sw (SwFilterType), "Saw Filter Type",
                         enumNames (monolith::supersaw::SawFilter::Count, monolith::supersaw::sawFilterName), 0));
        addPct (SwDrift, "Saw Drift", 0.15f);
        p.push_back (std::make_unique<SwitchParameter> (sw (SwRetrigger), "Saw Phase Reset", false));
        p.push_back (std::make_unique<AudioParameterInt> (sw (SwOctave), "Saw Octave", -3, 3, 0));
        p.push_back (std::make_unique<AudioParameterInt> (sw (SwSemitone), "Saw Semitone", -12, 12, 0));
        p.push_back (std::make_unique<AudioParameterFloat> (sw (SwFine), "Saw Fine", NormalisableRange<float> (-50.0f, 50.0f, 0.1f), 0.0f,
                         AudioParameterFloatAttributes().withLabel ("ct")));
        addPct (SwSub, "Saw Sub", 0.0f);
        p.push_back (std::make_unique<AudioParameterChoice> (sw (SwSubOctave), "Saw Sub Octave", StringArray { "-1 oct", "-2 oct" }, 0));
        addPct (SwNoise, "Saw Noise", 0.0f);
        NormalisableRange<float> cutRange (20.0f, 20000.0f);
        cutRange.setSkewForCentre (1000.0f);
        p.push_back (std::make_unique<AudioParameterFloat> (sw (SwCutoff), "Saw Cutoff", cutRange, 12000.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                             { return v < 1000.0f ? String (juce::roundToInt (v)) + " Hz" : String (v / 1000.0f, 1) + " kHz"; })));
        addPct (SwResonance, "Saw Resonance", 0.1f);
        addPct (SwDrive, "Saw Drive", 0.0f);
        addPct (SwKeyTrack, "Saw Key Track", 0.5f);
        p.push_back (std::make_unique<AudioParameterFloat> (sw (SwEnvAmount), "Saw Filter Env", NormalisableRange<float> (-1.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                             { return (v > 0.0f ? "+" : "") + String (juce::roundToInt (v * 100.0f)) + " %"; })));
        const float fenvDef[4] = { 0.005f, 0.5f, 0.0f, 0.4f }, aenvDef[4] = { 0.01f, 0.4f, 0.8f, 0.4f };
        const char* fenvNames[4] = { "Saw Filter Attack", "Saw Filter Decay", "Saw Filter Sustain", "Saw Filter Release" };
        const char* aenvNames[4] = { "Saw Attack", "Saw Decay", "Saw Sustain", "Saw Release" };
        for (int k = 0; k < 4; ++k)
        {
            if (k == 2)
            {
                addPct (SwFenvA + k, fenvNames[k], fenvDef[k]);
                continue;
            }
            p.push_back (std::make_unique<AudioParameterFloat> (sw (SwFenvA + k), fenvNames[k], timeRange (k == 0 ? 10.0f : 20.0f, 0.5f), fenvDef[k],
                             AudioParameterFloatAttributes().withStringFromValueFunction (secs)));
        }
        for (int k = 0; k < 4; ++k)
        {
            if (k == 2)
            {
                addPct (SwAenvA + k, aenvNames[k], aenvDef[k]);
                continue;
            }
            p.push_back (std::make_unique<AudioParameterFloat> (sw (SwAenvA + k), aenvNames[k], timeRange (k == 0 ? 10.0f : 20.0f, 0.5f), aenvDef[k],
                             AudioParameterFloatAttributes().withStringFromValueFunction (secs)));
        }
        addPct (SwVelocity, "Saw Velocity", 0.5f);
        p.push_back (std::make_unique<AudioParameterChoice> (sw (SwVoiceMode), "Saw Voice Mode",
                         enumNames (monolith::supersaw::VoiceMode::Count, monolith::supersaw::voiceModeName), 0));
        p.push_back (std::make_unique<AudioParameterFloat> (sw (SwGlide), "Saw Glide", timeRange (2.0f, 0.2f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (secs)));

        // Mixer channel
        NormalisableRange<float> swVol (-60.0f, 6.0f, 0.1f);
        swVol.setSkewForCentre (-12.0f);
        p.push_back (std::make_unique<SwitchParameter> (ParameterID { IDs::swOn, 1 }, "SuperSaw On", true));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::swVolume, 1 }, "SuperSaw Volume", swVol, 0.0f,
                         AudioParameterFloatAttributes().withLabel ("dB")));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::swPan, 1 }, "SuperSaw Pan", NormalisableRange<float> (-1.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                             { return std::abs (v) < 0.005f ? String ("C") : (v < 0 ? "L" : "R") + String (juce::roundToInt (std::abs (v) * 100.0f)); })));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::swWidth, 1 }, "SuperSaw Width", NormalisableRange<float> (0.0f, 2.0f), 1.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { IDs::swOutput, 1 }, "SuperSaw Output",
                         StringArray { "Main", "SuperSaw Out" }, 0));
    }

    // MIDI router (Phase 7): key range and channel per engine. Full range + Omni = as before.
    {
        StringArray channels { "Omni" };
        for (int c = 1; c <= 16; ++c) channels.add ("Ch " + String (c));
        auto noteText = [] (int v, int) { return MidiMessage::getMidiNoteName (v, true, true, 3); };
        const char* names[3] = { "Engine One", "Sample Synth", "SuperSaw" };
        for (int e = 0; e < 3; ++e)
        {
            const String n (names[e]);
            p.push_back (std::make_unique<AudioParameterInt> (ParameterID { MonolithProcessor::routeId (e, "lo"), 1 }, n + " Key Low", 0, 127, 0,
                             AudioParameterIntAttributes().withStringFromValueFunction (noteText)));
            p.push_back (std::make_unique<AudioParameterInt> (ParameterID { MonolithProcessor::routeId (e, "hi"), 1 }, n + " Key High", 0, 127, 127,
                             AudioParameterIntAttributes().withStringFromValueFunction (noteText)));
            p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { MonolithProcessor::routeId (e, "ch"), 1 }, n + " MIDI Channel", channels, 0));
        }
    }

    // Sound Events engine layers (Phase 7): each event can also play a note on the three engines.
    {
        const char* names[3] = { "Engine One", "Sample Synth", "SuperSaw" };
        auto secs = [] (float v, int) { return v < 1.0f ? String (juce::roundToInt (v * 1000.0f)) + " ms" : String (v, 2) + " s"; };
        for (int e = 0; e < 3; ++e)
        {
            const String n = String ("Event Layer ") + names[e];
            p.push_back (std::make_unique<SwitchParameter> (ParameterID { MonolithProcessor::evLayerId (e, "on"), 1 }, n + " On", false));
            p.push_back (std::make_unique<AudioParameterInt> (ParameterID { MonolithProcessor::evLayerId (e, "note"), 1 }, n + " Note", -48, 48, 0,
                             AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return (v > 0 ? "+" : "") + String (v) + " st"; })));
            NormalisableRange<float> delay (0.0f, 4.0f);
            delay.setSkewForCentre (0.5f);
            p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { MonolithProcessor::evLayerId (e, "delay"), 1 }, n + " Delay", delay, 0.0f,
                             AudioParameterFloatAttributes().withStringFromValueFunction (secs)));
            NormalisableRange<float> len (0.05f, 10.0f);
            len.setSkewForCentre (1.0f);
            p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { MonolithProcessor::evLayerId (e, "length"), 1 }, n + " Length", len, 1.0f,
                             AudioParameterFloatAttributes().withStringFromValueFunction (secs)));
            p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { MonolithProcessor::evLayerId (e, "level"), 1 }, n + " Velocity",
                             NormalisableRange<float> (0.0f, 1.0f), 0.8f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        }
    }

    // Spectral module per engine (OFF by default)
    for (const auto& [prefix, engineName] : { std::pair<const char*, const char*> { IDs::e1Spec, "Engine One" },
                                              std::pair<const char*, const char*> { IDs::evSpec, "Events" },
                                              std::pair<const char*, const char*> { IDs::ssSpec, "Sample Synth" },
                                              std::pair<const char*, const char*> { IDs::swSpec, "SuperSaw" } })
    {
        const String n = String (engineName) + " Spectral";
        p.push_back (std::make_unique<SwitchParameter> (ParameterID { specId (prefix, "on"), 1 }, n + " On", false));
        p.push_back (std::make_unique<SwitchParameter> (ParameterID { specId (prefix, "freeze"), 1 }, n + " Freeze", false));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { specId (prefix, "mix"), 1 }, n + " Mix",
                         NormalisableRange<float> (0.0f, 1.0f), 1.0f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { specId (prefix, "blur"), 1 }, n + " Blur",
                         NormalisableRange<float> (0.0f, 1.0f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { specId (prefix, "shift"), 1 }, n + " Shift",
                         NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f, AudioParameterFloatAttributes().withLabel ("st")));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { specId (prefix, "contrast"), 1 }, n + " Contrast",
                         NormalisableRange<float> (0.0f, 1.0f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { specId (prefix, "tilt"), 1 }, n + " Tilt",
                         NormalisableRange<float> (-1.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                             { return (v > 0.0f ? "+" : "") + String (v * 6.0f, 1) + " dB/oct"; })));
    }

    // Modulation sources
    StringArray syncNames;
    for (const auto& d : kSyncDivisions) syncNames.add (d.name);
    auto rateText = [] (float v, int) { return v < 1.0f ? String (v, 3) + " Hz" : String (v, 2) + " Hz"; };
    const char* lfoIds[2][3] = { { IDs::lfo1Shape, IDs::lfo1Rate, IDs::lfo1Sync }, { IDs::lfo2Shape, IDs::lfo2Rate, IDs::lfo2Sync } };
    for (int i = 0; i < 2; ++i)
    {
        const String n = "LFO " + String (i + 1);
        NormalisableRange<float> rateRange (0.02f, 40.0f);
        rateRange.setSkewForCentre (2.0f);
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { lfoIds[i][0], 1 }, n + " Shape",
                         enumNames (monolith::LfoShape::Count, monolith::lfoShapeName), 0));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { lfoIds[i][1], 1 }, n + " Rate", rateRange, i == 0 ? 1.0f : 0.25f,
                         AudioParameterFloatAttributes().withStringFromValueFunction (rateText)));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { lfoIds[i][2], 1 }, n + " Sync", syncNames, 0));
    }

    auto seconds = [] (float v, int) { return v < 1.0f ? String (juce::roundToInt (v * 1000.0f)) + " ms" : String (v, 2) + " s"; };
    auto timeRange = [] (float maxS, float centre) { NormalisableRange<float> r (0.001f, maxS); r.setSkewForCentre (centre); return r; };
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::envAttack, 1 }, "Env Attack", timeRange (10.0f, 0.3f), 0.01f,
                     AudioParameterFloatAttributes().withStringFromValueFunction (seconds)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::envDecay, 1 }, "Env Decay", timeRange (10.0f, 0.5f), 0.5f,
                     AudioParameterFloatAttributes().withStringFromValueFunction (seconds)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::envSustain, 1 }, "Env Sustain",
                     NormalisableRange<float> (0.0f, 1.0f), 0.6f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { IDs::envRelease, 1 }, "Env Release", timeRange (20.0f, 0.8f), 0.8f,
                     AudioParameterFloatAttributes().withStringFromValueFunction (seconds)));

    // Matrix: 8 slots, all empty by default
    const auto sources = enumNames (monolith::ModSource::Count, monolith::modSourceName);
    const auto dests   = enumNames (monolith::ModDest::Count, monolith::modDestName);
    for (int i = 0; i < monolith::ModMatrix::kNumSlots; ++i)
    {
        const String n = "Mod " + String (i + 1);
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { slotId (i, "source"), 1 }, n + " Source", sources, 0));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { slotId (i, "dest"), 1 }, n + " Destination", dests, 0));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { slotId (i, "amount"), 1 }, n + " Amount",
                         NormalisableRange<float> (-1.0f, 1.0f), 0.0f,
                         AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                             { return (v > 0.0f ? "+" : "") + String (juce::roundToInt (v * 100.0f)) + " %"; })));
    }

    // The DAW sees the parameters grouped by engine. IDs do not change (VST3 and AU automation
    // are keyed by ID), only the folders the host shows.
    struct GroupDef { const char* id; const char* name; };
    static constexpr GroupDef kGroups[] = {
        { "global", "Global" }, { "engine1", "Engine One" }, { "events", "Sound Events" },
        { "sample", "Sample Synth" }, { "supersaw", "SuperSaw" }, { "mod", "Modulation" },
    };
    auto groupOf = [] (const String& id) -> int
    {
        if (id.startsWith ("event.") || id.startsWith ("events.") || id.startsWith ("mix.events.")) return 2;
        if (id.startsWith ("matter.") || id.startsWith ("e1.") || id.startsWith ("mix.e1.") || id.startsWith ("route.e1.")) return 1;
        if (id.startsWith ("ss.") || id.startsWith ("mix.ss.") || id.startsWith ("route.ss.")) return 3;
        if (id.startsWith ("sw.") || id.startsWith ("mix.sw.") || id.startsWith ("route.sw.")) return 4;
        if (id.startsWith ("mod.")) return 5;
        return 0;   // global.*, master.*
    };
    std::vector<std::unique_ptr<AudioProcessorParameterGroup>> groups;
    for (const auto& g : kGroups)
        groups.push_back (std::make_unique<AudioProcessorParameterGroup> (g.id, g.name, "|"));
    std::vector<bool> used (groups.size(), false);
    for (auto& prm : p)
    {
        const int g = groupOf (prm->getParameterID());
        used[(size_t) g] = true;
        groups[(size_t) g]->addChild (std::move (prm));
    }
    AudioProcessorValueTreeState::ParameterLayout layout;
    for (size_t g = 0; g < groups.size(); ++g)
        if (used[g])
            layout.add (std::move (groups[g]));
    return layout;
}

MonolithProcessor::MonolithProcessor()
    : AudioProcessor (BusesProperties()
                          .withOutput ("Main",         juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Engine One",   juce::AudioChannelSet::stereo(), false)
                          .withOutput ("SuperSaw",     juce::AudioChannelSet::stereo(), false)
                          .withOutput ("Sample Synth", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "MONOLITH", createLayout())
{
    pMaterialA = apvts.getRawParameterValue (IDs::materialA);
    pMaterialB = apvts.getRawParameterValue (IDs::materialB);
    pMorph     = apvts.getRawParameterValue (IDs::morph);
    pShape     = apvts.getRawParameterValue (IDs::shape);
    pSize      = apvts.getRawParameterValue (IDs::size);
    pHardness  = apvts.getRawParameterValue (IDs::hardness);
    pPosition  = apvts.getRawParameterValue (IDs::position);
    pDamping   = apvts.getRawParameterValue (IDs::damping);
    pRelease   = apvts.getRawParameterValue (IDs::release);
    pWidth     = apvts.getRawParameterValue (IDs::width);
    pQuality   = apvts.getRawParameterValue (IDs::quality);
    pGain      = apvts.getRawParameterValue (IDs::gain);
    pMode      = apvts.getRawParameterValue (IDs::mode);
    pMpe       = apvts.getRawParameterValue (IDs::mpe);
    pEvType    = apvts.getRawParameterValue (IDs::evType);
    pEvLength  = apvts.getRawParameterValue (IDs::evLength);
    pEvTune    = apvts.getRawParameterValue (IDs::evTune);
    pEvIntensity = apvts.getRawParameterValue (IDs::evIntensity);
    pEvTone    = apvts.getRawParameterValue (IDs::evTone);
    pEvTail    = apvts.getRawParameterValue (IDs::evTail);
    pEvVariation = apvts.getRawParameterValue (IDs::evVariation);
    pEvMaterial = apvts.getRawParameterValue (IDs::evMaterial);
    pE1On      = apvts.getRawParameterValue (IDs::e1On);
    pE1Volume  = apvts.getRawParameterValue (IDs::e1Volume);
    pE1Pan     = apvts.getRawParameterValue (IDs::e1Pan);
    pE1Width   = apvts.getRawParameterValue (IDs::e1Width);
    pE1Output  = apvts.getRawParameterValue (IDs::e1Output);
    pEvVolume  = apvts.getRawParameterValue (IDs::evVolume);
    pE1FilterType = apvts.getRawParameterValue (IDs::e1FilterType);
    pE1Cutoff  = apvts.getRawParameterValue (IDs::e1Cutoff);
    pE1Resonance = apvts.getRawParameterValue (IDs::e1Resonance);
    pE1Drive   = apvts.getRawParameterValue (IDs::e1Drive);
    pE1KeyTrack = apvts.getRawParameterValue (IDs::e1KeyTrack);
    pLfoShape[0] = apvts.getRawParameterValue (IDs::lfo1Shape);
    pLfoRate[0]  = apvts.getRawParameterValue (IDs::lfo1Rate);
    pLfoSync[0]  = apvts.getRawParameterValue (IDs::lfo1Sync);
    pLfoShape[1] = apvts.getRawParameterValue (IDs::lfo2Shape);
    pLfoRate[1]  = apvts.getRawParameterValue (IDs::lfo2Rate);
    pLfoSync[1]  = apvts.getRawParameterValue (IDs::lfo2Sync);
    for (auto [sp, prefix] : { std::pair<SpecParams*, const char*> { &e1SpecP, IDs::e1Spec }, { &evSpecP, IDs::evSpec }, { &ssSpecP, IDs::ssSpec }, { &swSpecP, IDs::swSpec } })
    {
        sp->on       = apvts.getRawParameterValue (specId (prefix, "on"));
        sp->freeze   = apvts.getRawParameterValue (specId (prefix, "freeze"));
        sp->mix      = apvts.getRawParameterValue (specId (prefix, "mix"));
        sp->blur     = apvts.getRawParameterValue (specId (prefix, "blur"));
        sp->shift    = apvts.getRawParameterValue (specId (prefix, "shift"));
        sp->contrast = apvts.getRawParameterValue (specId (prefix, "contrast"));
        sp->tilt     = apvts.getRawParameterValue (specId (prefix, "tilt"));
    }
    presets.refresh();
    presets.onSampleZonesLoaded = [this] { rebuildSampleSynth(); };
    pSs.resize (SsFieldCount);
    for (int f = 0; f < SsFieldCount; ++f)
        pSs[(size_t) f] = apvts.getRawParameterValue (ssId (kSsFields[f]));
    pSsOn = apvts.getRawParameterValue (IDs::ssOn);
    pSsVolume = apvts.getRawParameterValue (IDs::ssVolume);
    pSsPan = apvts.getRawParameterValue (IDs::ssPan);
    pSsWidth = apvts.getRawParameterValue (IDs::ssWidth);
    pSsOutput = apvts.getRawParameterValue (IDs::ssOutput);
    pSw.resize (SwFieldCount);
    for (int f = 0; f < SwFieldCount; ++f)
        pSw[(size_t) f] = apvts.getRawParameterValue (swId (kSwFields[f]));
    for (int e = 0; e < 3; ++e)
    {
        const char* rf[3] = { "lo", "hi", "ch" };
        const char* lf[5] = { "on", "note", "delay", "length", "level" };
        for (int f = 0; f < 3; ++f) pRoute[e][f] = apvts.getRawParameterValue (routeId (e, rf[f]));
        for (int f = 0; f < 5; ++f) pEvLayer[e][f] = apvts.getRawParameterValue (evLayerId (e, lf[f]));
    }
    sawCustomChanged();
    presets.onSawCustomLoaded = [this] { sawCustomChanged(); };
    pSwOn = apvts.getRawParameterValue (IDs::swOn);
    pSwVolume = apvts.getRawParameterValue (IDs::swVolume);
    pSwPan = apvts.getRawParameterValue (IDs::swPan);
    pSwWidth = apvts.getRawParameterValue (IDs::swWidth);
    pSwOutput = apvts.getRawParameterValue (IDs::swOutput);
    pSource = apvts.getRawParameterValue (IDs::e1Source);
    pAn.resize (AnFieldCount);
    for (int f = 0; f < AnFieldCount; ++f)
        pAn[(size_t) f] = apvts.getRawParameterValue (anId (kAnFields[f]));
    pEnvA = apvts.getRawParameterValue (IDs::envAttack);
    pEnvD = apvts.getRawParameterValue (IDs::envDecay);
    pEnvS = apvts.getRawParameterValue (IDs::envSustain);
    pEnvR = apvts.getRawParameterValue (IDs::envRelease);
    for (int i = 0; i < monolith::ModMatrix::kNumSlots; ++i)
    {
        pSlotSrc[i] = apvts.getRawParameterValue (slotId (i, "source"));
        pSlotDst[i] = apvts.getRawParameterValue (slotId (i, "dest"));
        pSlotAmt[i] = apvts.getRawParameterValue (slotId (i, "amount"));
    }
}

const juce::StringArray& MonolithProcessor::specFields()
{
    static const juce::StringArray f { "on", "freeze", "mix", "blur", "shift", "contrast", "tilt" };
    return f;
}

monolith::SpectralParams MonolithProcessor::readSpectral (const SpecParams& sp, float shiftMod, float blurMod) const noexcept
{
    monolith::SpectralParams r;
    r.on         = sp.on->load() >= 0.5f;
    r.freeze     = sp.freeze->load() >= 0.5f;
    r.mix        = sp.mix->load();
    r.blur       = sp.blur->load() + blurMod;
    r.shiftSemis = sp.shift->load() + shiftMod;
    r.contrast   = sp.contrast->load();
    r.tilt       = sp.tilt->load();
    return r;
}

bool MonolithProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Main output must be stereo; each engine output is stereo or disabled. No audio inputs.
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo() || ! layouts.getMainInputChannelSet().isDisabled())
        return false;
    for (int bus = 1; bus < layouts.outputBuses.size(); ++bus)
    {
        const auto set = layouts.getChannelSet (false, bus);
        if (! set.isDisabled() && set != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void MonolithProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    for (auto& sn : scheduled)
        sn.active = false;
    engine.prepare ({ sampleRate, samplesPerBlock });
    engine.setParams (readParams());
    engine.reset();
    analog.prepare (static_cast<float> (sampleRate));
    analog.setParams (readAnalog());
    sampler.prepare (static_cast<float> (sampleRate));
    auditionSampler.prepare (static_cast<float> (sampleRate));
    {
        monolith::sample::SampleParams a;
        a.attack = 0.0f; a.sustain = 1.0f; a.release = 0.05f; a.velocity = 0.0f;
        auditionSampler.setParams (a);
    }
    ssFilter.prepare (static_cast<float> (sampleRate));
    ssFx.prepare (static_cast<float> (sampleRate));
    ssSpectral.prepare (static_cast<float> (sampleRate));
    ssStrip.prepare (static_cast<float> (sampleRate));
    ssLimiter.prepare (static_cast<float> (sampleRate));
    supersaw.prepare (static_cast<float> (sampleRate));
    supersaw.setParams (readSaw());
    swSpectral.prepare (static_cast<float> (sampleRate));
    swStrip.prepare (static_cast<float> (sampleRate));
    swLimiter.prepare (static_cast<float> (sampleRate));
    lastSource = (int) getSource();

    events.prepare ({ sampleRate, samplesPerBlock });
    events.setMacros (readMacros());
    events.setGainDb (-3.0f);   // internal headroom; level is set by the mixer channel
    events.reset();

    scratchCapacity = juce::jmax (32, samplesPerBlock);
    engineOneScratch.setSize (2, scratchCapacity, false, true, false);
    eventsScratch.setSize (2, scratchCapacity, false, true, false);
    sampleScratch.setSize (2, scratchCapacity, false, true, false);
    sawScratch.setSize (2, scratchCapacity, false, true, false);

    const auto sr = static_cast<float> (sampleRate);
    engineOneStrip.prepare (sr);
    eventsStrip.prepare (sr);
    masterStrip.prepare (sr);
    masterLimiter.prepare (sr);
    engineOneLimiter.prepare (sr);
    // Start from the saved mixer settings, not from a ramp out of the defaults.
    engineOneStrip.setParameters (pE1On->load() >= 0.5f, pE1Volume->load(), pE1Pan->load(), pE1Width->load(), true);
    eventsStrip.setParameters (true, pEvVolume->load(), 0.0f, 1.0f, true);
    masterStrip.setParameters (true, pGain->load(), 0.0f, 1.0f, true);
    ssStrip.setParameters (pSsOn->load() >= 0.5f, pSsVolume->load(), pSsPan->load(), pSsWidth->load(), true);
    swStrip.setParameters (pSwOn->load() >= 0.5f, pSwVolume->load(), pSwPan->load(), pSwWidth->load(), true);

    // Modulation and filter start from the saved settings as well.
    sampleRateF = sr;
    e1Filter.prepare (sr);
    e1Spectral.prepare (sr);
    evSpectral.prepare (sr);
    lfo1.reset();
    lfo2.reset();
    modEnv.reset();
    heldNotes = 0;
    controlIndex = 0;
    controlTick();
    controlCountdown = kControlBlock;
    e1Filter.snap();
    e1Spectral.snap();
    evSpectral.snap();
    ssSpectral.snap();
    ssFilter.snap();
    swSpectral.snap();
    e1ModGainPrev = e1ModGain;
    e1ModPanPrev = e1ModPan;
    evModGainPrev = evModGain;
    ssModGainPrev = ssModGain;
    swModGainPrev = swModGain;
    setLatencySamples (masterLimiter.latencySamples());
}

monolith::sample::SampleParams MonolithProcessor::readSample() const noexcept
{
    auto v = [this] (int f) { return pSs[(size_t) f]->load(); };
    monolith::sample::SampleParams p;
    p.interpolation = static_cast<monolith::sample::Interpolation> (juce::jlimit (0, 2, (int) v (SsInterp)));
    p.attack = v (SsAttack);
    p.decay = std::max (0.001f, v (SsDecay));
    p.sustain = v (SsSustain);
    p.release = std::max (0.002f, v (SsRelease));
    p.velocity = v (SsVelocity);
    p.transpose = v (SsTranspose);
    p.fine = v (SsFine);
    p.startOffset = v (SsStart);
    p.mode = static_cast<monolith::sample::PlayMode> (juce::jlimit (0, (int) monolith::sample::PlayMode::Count - 1, (int) v (SsMode)));
    p.granular.position = v (SsGrPos);
    p.granular.scan = v (SsGrScan);
    p.granular.spray = v (SsGrSpray);
    p.granular.sizeMs = v (SsGrSize);
    p.granular.density = v (SsGrDensity);
    p.granular.pitchRandom = v (SsGrPitch);
    p.granular.panSpread = v (SsGrPan);
    p.granular.reverse = v (SsGrReverse);
    p.granular.shape = static_cast<monolith::sample::GrainShape> (juce::jlimit (0, 2, (int) v (SsGrShape)));
    p.transform.speed = v (SsTrSpeed);
    p.transform.formant = v (SsTrFormant);
    p.transform.formantPreserve = v (SsTrPreserve) >= 0.5f;
    p.transform.position = v (SsTrPos);
    p.transform.frameMs = v (SsTrFrame);
    p.transform.widthMs = v (SsTrWidth);
    p.transform.inertiaMs = v (SsTrInertia);
    p.transform.morph = v (SsTrMorph);
    return p;
}

monolith::supersaw::SawParams MonolithProcessor::readSaw() const noexcept
{
    auto v = [this] (int f) { return pSw[(size_t) f]->load(); };
    monolith::supersaw::SawParams p;
    p.config = static_cast<monolith::supersaw::SawConfig> (juce::jlimit (0, (int) monolith::supersaw::SawConfig::Count - 1, (int) v (SwConfig)));
    p.density = v (SwDensity);
    p.spread = v (SwSpread);
    p.random = v (SwRandom);
    p.fatness = v (SwFat);
    p.keyHighPass = v (SwKeyHp) >= 0.5f;
    p.filterType = static_cast<monolith::supersaw::SawFilter> (juce::jlimit (0, (int) monolith::supersaw::SawFilter::Count - 1, (int) v (SwFilterType)));
    p.custom = customTable();
    p.detune = v (SwDetune);
    p.mix = v (SwMix);
    p.width = v (SwStereo);
    p.drift = v (SwDrift);
    p.phaseReset = v (SwRetrigger) >= 0.5f;
    p.octave = juce::roundToInt (v (SwOctave));
    p.semitone = (float) juce::roundToInt (v (SwSemitone));
    p.fine = v (SwFine);
    p.subLevel = v (SwSub);
    p.subOctaves = v (SwSubOctave) >= 0.5f ? 2 : 1;
    p.noiseLevel = v (SwNoise);
    p.cutoffHz = v (SwCutoff);
    p.resonance = v (SwResonance);
    p.drive = v (SwDrive);
    p.keyTrack = v (SwKeyTrack);
    p.envAmount = v (SwEnvAmount);
    p.filterEnv = { v (SwFenvA), std::max (0.001f, v (SwFenvD)), v (SwFenvS), std::max (0.002f, v (SwFenvR)) };
    p.ampEnv = { v (SwAenvA), std::max (0.001f, v (SwAenvD)), v (SwAenvS), std::max (0.002f, v (SwAenvR)) };
    p.velocity = v (SwVelocity);
    p.voiceMode = static_cast<monolith::supersaw::VoiceMode> (juce::jlimit (0, 2, (int) v (SwVoiceMode)));
    p.glide = v (SwGlide);
    return p;
}

juce::ValueTree MonolithProcessor::sawCustom()
{
    auto t = apvts.state.getOrCreateChildWithName ("SAW_CUSTOM", nullptr);
    if (! t.hasProperty ("o0"))
    {
        const auto d = monolith::supersaw::CustomTable::makeDefault();
        for (int k = 0; k < monolith::supersaw::kMaxSaws; ++k)
        {
            t.setProperty ("o" + juce::String (k), d.offset[(size_t) k], nullptr);
            t.setProperty ("l" + juce::String (k), d.level[(size_t) k], nullptr);
        }
    }
    return t;
}

void MonolithProcessor::sawCustomChanged()
{
    const auto t = sawCustom();
    for (int k = 0; k < monolith::supersaw::kMaxSaws; ++k)
    {
        customAtoms[(size_t) k].store (juce::jlimit (-1.0f, 1.0f, (float) t.getProperty ("o" + juce::String (k), 0.0f)));
        customAtoms[(size_t) (monolith::supersaw::kMaxSaws + k)].store (juce::jlimit (0.0f, 1.0f, (float) t.getProperty ("l" + juce::String (k), 0.7f)));
    }
}

monolith::supersaw::CustomTable MonolithProcessor::customTable() const noexcept
{
    monolith::supersaw::CustomTable t;
    for (int k = 0; k < monolith::supersaw::kMaxSaws; ++k)
    {
        t.offset[(size_t) k] = customAtoms[(size_t) k].load();
        t.level[(size_t) k] = customAtoms[(size_t) (monolith::supersaw::kMaxSaws + k)].load();
    }
    return t;
}

juce::ValueTree MonolithProcessor::sampleZones()
{
    return apvts.state.getOrCreateChildWithName ("SAMPLE_SYNTH", nullptr);
}

void MonolithProcessor::rebuildSampleSynth()
{
    sampleLibrary.requestBuild (sampleZones());
}

void MonolithProcessor::applySampleFixes()
{
    const auto fixes = sampleLibrary.takeFixes();
    if (! fixes.empty())
    {
        auto zones = sampleZones();
        SampleLibrary::applyFixes (zones, fixes);
    }
}

monolith::analog::AnalogParams MonolithProcessor::readAnalog() const noexcept
{
    auto v = [this] (int f) { return pAn[(size_t) f]->load(); };
    auto on = [&] (int f) { return v (f) >= 0.5f; };
    monolith::analog::AnalogParams a;
    for (int o = 0; o < 2; ++o)
    {
        const int b = o == 0 ? O1Oct : O2Oct;
        auto& osc = o == 0 ? a.osc1 : a.osc2;
        osc.octave = juce::jlimit (0, 4, (int) v (b)) - 2;
        osc.semitone = v (b + 1);
        osc.fine = v (b + 2);
        osc.level = v (b + 3);
        osc.waves = { on (b + 4), on (b + 5), on (b + 6) };
        osc.pulseWidth = v (b + 7);
    }
    a.sync = on (Sync);
    a.subLevel = v (Sub);
    a.subOctaves = v (SubOct) >= 0.5f ? 2 : 1;
    a.noiseLevel = v (Noise);
    a.pinkNoise = v (NoiseColor) >= 0.5f;
    a.pmOsc2ToPitch = v (PmO2Pitch);
    a.pmOsc2ToPw = v (PmO2Pw);
    a.pmOsc2ToCutoff = v (PmO2Cutoff);
    a.pmEnvToPitch = v (PmEnvPitch);
    a.pmEnvToPw = v (PmEnvPw);
    a.cutoffHz = v (Cutoff);
    a.resonance = v (Reso);
    a.drive = v (Drive);
    a.keyTrack = v (KeyTrack);
    a.envAmount = v (EnvAmt);
    a.filterEnv = { v (FA), v (FD), v (FS), v (FR) };
    a.ampEnv = { v (AA), v (AD), v (AS), v (AR) };
    a.velocity = v (Velocity);
    a.drift = v (Drift);
    a.retrigger = on (Retrigger);
    a.spread = v (Spread);
    a.gainDb = -10.0f + v (Level);   // internal headroom: chords of two saws per voice stay off the limiter
    return a;
}

GeneratorMacros MonolithProcessor::readMacros() const noexcept
{
    GeneratorMacros m;
    m.lengthSeconds = pEvLength->load();
    m.tuneSemis     = pEvTune->load();
    m.intensity     = pEvIntensity->load();
    m.tone          = pEvTone->load();
    m.tail          = pEvTail->load();
    m.variation     = pEvVariation->load();
    m.material      = static_cast<int> (pEvMaterial->load());
    return m;
}

MatterParams MonolithProcessor::readParams() const noexcept
{
    static constexpr int modesForQuality[] = { 32, 64, 128 };

    MatterParams p;
    p.materialA   = static_cast<int> (pMaterialA->load());
    p.materialB   = static_cast<int> (pMaterialB->load());
    p.morph       = pMorph->load();
    p.shape       = static_cast<int> (pShape->load());
    p.sizeSemis   = pSize->load();
    p.hardness    = pHardness->load();
    p.position    = pPosition->load();
    p.damping     = pDamping->load();
    p.releaseMute = pRelease->load();
    p.width       = pWidth->load();
    p.gainDb      = -6.0f;   // internal headroom; level is set by the mixer channel
    p.numModes    = modesForQuality[juce::jlimit (0, 2, static_cast<int> (pQuality->load()))];
    return p;
}

int MonolithProcessor::mpeBendRange() const noexcept
{
    static constexpr int ranges[] = { 0, 24, 48, 96 };
    return ranges[juce::jlimit (0, 3, (int) pMpe->load())];
}

bool MonolithProcessor::routeAccepts (int e, int note, int channel, bool checkRange) const noexcept
{
    // With MPE on, notes arrive on member channels 2-16: the channel filter would break that, so it is skipped.
    const int ch = (int) pRoute[e][2]->load();
    if (ch > 0 && mpeBendRange() == 0 && ch != channel)
        return false;
    if (! checkRange)
        return true;
    const int lo = (int) pRoute[e][0]->load(), hi = (int) pRoute[e][1]->load();
    return note >= std::min (lo, hi) && note <= std::max (lo, hi);
}

void MonolithProcessor::engineNote (int e, bool on, int note, float velocity, int group) noexcept
{
    if (e == 1)
    {
        if (on) sampler.noteOn (note, velocity, group);
        else    sampler.noteOff (note, group);
        return;
    }
    if (e == 2)
    {
        if (on) supersaw.noteOn (note, velocity, group);
        else    supersaw.noteOff (note, group);
        return;
    }
    if (! on)
    {
        engine.noteOff (note, group);
        analog.noteOff (note, group);
        return;
    }
    switch (getSource())
    {
        case Source::Matter:     engine.noteOn (note, velocity, group); break;
        case Source::Analog:     analog.noteOn (note, velocity, group); break;
        case Source::AnalogBody: bodyLink.noteOn (note, velocity, group); break;
        case Source::Layer:
            engine.noteOn (note, velocity, group);
            analog.noteOn (note, velocity, group);
            break;
    }
}

void MonolithProcessor::scheduleEngineLayers (int triggerNote, float velocity) noexcept
{
    for (int e = 0; e < 3; ++e)
    {
        if (pEvLayer[e][0]->load() < 0.5f)
            continue;
        const int note = juce::jlimit (0, 127, triggerNote + (int) pEvLayer[e][1]->load());
        const int delay = (int) (pEvLayer[e][2]->load() * sampleRateF);
        const int length = std::max (1, (int) (pEvLayer[e][3]->load() * sampleRateF));
        const float vel = juce::jlimit (0.01f, 1.0f, pEvLayer[e][4]->load() * (0.4f + 0.6f * velocity));
        // Both halves or nothing: a note-on without its note-off would hang.
        int free = 0;
        for (const auto& sn : scheduled) free += sn.active ? 0 : 1;
        if (free < 2)
            continue;
        const uint32_t id = ++nextScheduleId;
        int placed = 0;
        for (auto& sn : scheduled)
            if (! sn.active && placed < 2)
            {
                sn = placed == 0 ? ScheduledNote { e, note, delay, vel, true, true, id, false }
                                 : ScheduledNote { e, note, delay + length, 0.0f, false, true, id, false };
                ++placed;
            }
    }
    fireScheduled();   // a layer without delay starts at once
}

void MonolithProcessor::fireScheduled() noexcept
{
    for (auto& sn : scheduled)
    {
        if (! sn.active || sn.samplesLeft > 0 || ! sn.on)
            continue;
        // Retrigger: an earlier layer note on the same engine and key, still sounding, ends first.
        for (auto& off : scheduled)
            if (off.active && ! off.on && off.sounding && off.id != sn.id && off.engine == sn.engine && off.note == sn.note)
            {
                engineNote (off.engine, false, off.note, 0.0f, kEventLayerGroup);
                off.active = false;
            }
        engineNote (sn.engine, true, sn.note, sn.velocity, kEventLayerGroup);
        sn.active = false;
        for (auto& off : scheduled)
            if (off.active && ! off.on && off.id == sn.id)
                off.sounding = true;
    }
    for (auto& sn : scheduled)
        if (sn.active && ! sn.on && sn.samplesLeft <= 0)
        {
            engineNote (sn.engine, false, sn.note, 0.0f, kEventLayerGroup);
            sn.active = false;
        }
}

void MonolithProcessor::advanceScheduled (int samples) noexcept
{
    for (auto& sn : scheduled)
        if (sn.active)
            sn.samplesLeft -= samples;
}

// MPE (lower zone): channel 1 is the master channel (global bend, pedals, wheel),
// channels 2-16 carry one note each with its own bend, pressure and timbre.
// Engine One keeps those notes apart by "group" = member channel.
void MonolithProcessor::handleMidi (const juce::MidiMessage& m) noexcept
{
    const auto playMode = getPlayMode();
    const bool eventMode = playMode == PlayMode::SoundEvents;
    const bool toEngineOne = playMode == PlayMode::Matter || playMode == PlayMode::EngineOneAndSample
                          || playMode == PlayMode::EngineOneAndSuperSaw || playMode == PlayMode::AllThree;
    const bool toSampler = playMode == PlayMode::SampleSynth || playMode == PlayMode::EngineOneAndSample || playMode == PlayMode::AllThree;
    const bool toSaw = playMode == PlayMode::SuperSaw || playMode == PlayMode::EngineOneAndSuperSaw || playMode == PlayMode::AllThree;
    const int mpeRange = mpeBendRange();
    const int channel = m.getChannel();
    const bool member = mpeRange > 0 && channel >= 2;
    const int group = member ? channel : 0;

    if (m.isNoteOn())
    {
        lastNote = m.getNoteNumber();
        lastVelocity = m.getFloatVelocity();
        noteRandom = noteRng.nextBipolar();
        ++heldNotes;
        modEnv.gate (true);

        // Each engine gets the note if MIDI TO includes it and its router (key range, channel) accepts it.
        const int note = m.getNoteNumber();
        const float vel = m.getFloatVelocity();
        if (toSampler && routeAccepts (1, note, channel, true))
            engineNote (1, true, note, vel, group);
        if (toSaw && routeAccepts (2, note, channel, true))
            engineNote (2, true, note, vel, group);
        if (eventMode)
        {
            // Sound Events: every note starts a new variation; C3 (60) = original pitch.
            events.trigger (static_cast<float> (note - 60), vel);
            scheduleEngineLayers (note, vel);
        }
        else if (toEngineOne && routeAccepts (0, note, channel, true))
            engineNote (0, true, note, vel, group);
    }
    else if (m.isNoteOff())
    {
        // Note-offs follow the channel filter but not the key range (a range changed
        // while a note is held must not leave it hanging). Events are one-shots.
        const int note = m.getNoteNumber();
        for (int e = 0; e < 3; ++e)
            if (routeAccepts (e, note, channel, false))
                engineNote (e, false, note, 0.0f, group);
        heldNotes = juce::jmax (0, heldNotes - 1);
        if (heldNotes == 0)
            modEnv.gate (false);
    }
    else if (m.isPitchWheel())
    {
        const float v = static_cast<float> (m.getPitchWheelValue() - 8192) / 8192.0f;
        if (member)
        {
            engine.setGroupBend (channel, v * (float) mpeRange);
            analog.setGroupBend (channel, v * (float) mpeRange);
            sampler.setGroupBend (channel, v * (float) mpeRange);
            supersaw.setGroupBend (channel, v * (float) mpeRange);
        }
        else
        {
            engine.setPitchBend (v * kPitchBendRange);
            analog.setPitchBend (v * kPitchBendRange);
            sampler.setPitchBend (v * kPitchBendRange);
            supersaw.setPitchBend (v * kPitchBendRange);
        }
    }
    else if (m.isChannelPressure())
    {
        aftertouch = (float) m.getChannelPressureValue() / 127.0f;
        if (member)
        {
            engine.setPressure (channel, -1, aftertouch);
            analog.setPressure (channel, -1, aftertouch);
            supersaw.setPressure (channel, -1, aftertouch);
        }
    }
    else if (m.isAftertouch())
    {
        // Polyphonic aftertouch: the pressed note rings longer, in any mode.
        aftertouch = (float) m.getAfterTouchValue() / 127.0f;
        engine.setPressure (group, m.getNoteNumber(), aftertouch);
        analog.setPressure (group, m.getNoteNumber(), aftertouch);
        supersaw.setPressure (group, m.getNoteNumber(), aftertouch);
    }
    else if (m.isSustainPedalOn())
    {
        engine.setSustain (true);
        analog.setSustain (true);
        sampler.setSustain (true);
        supersaw.setSustain (true);
    }
    else if (m.isSustainPedalOff())
    {
        engine.setSustain (false);
        analog.setSustain (false);
        sampler.setSustain (false);
        supersaw.setSustain (false);
    }
    else if (m.isController() && m.getControllerNumber() == 1)
        modWheel = (float) m.getControllerValue() / 127.0f;
    else if (m.isController() && m.getControllerNumber() == 11)
        expression = (float) m.getControllerValue() / 127.0f;
    else if (m.isController() && m.getControllerNumber() == 74)
        timbre = (float) m.getControllerValue() / 127.0f;
    else if (m.isAllNotesOff() || m.isAllSoundOff())
    {
        engine.allNotesOff();
        analog.allNotesOff();
        sampler.allNotesOff();
        supersaw.allNotesOff();
        events.stopAll();
        for (auto& sn : scheduled) sn.active = false;
        heldNotes = 0;
        modEnv.gate (false);
    }
}

float MonolithProcessor::lfoRateHz (int index, float rateModOctaves) const noexcept
{
    const int sync = juce::jlimit (0, kNumSyncDivisions - 1, (int) pLfoSync[index]->load());
    const double base = sync == 0 ? (double) pLfoRate[index]->load()
                                  : hostBpm / 60.0 / kSyncDivisions[sync].beats;
    return (float) base * std::exp2 (rateModOctaves);
}

// Once per control block (16 samples): advance the modulation sources, run the
// matrix and push the modulated values into Engine One, its filter and the mixer.
void MonolithProcessor::controlTick() noexcept
{
    using namespace monolith;
    const float dt = (float) kControlBlock / sampleRateF;

    for (int i = 0; i < ModMatrix::kNumSlots; ++i)
    {
        matrix.slots[(size_t) i].source = static_cast<ModSource> (juce::jlimit (0, ModMatrix::kNumSources - 1, (int) pSlotSrc[i]->load()));
        matrix.slots[(size_t) i].dest   = static_cast<ModDest>   (juce::jlimit (0, ModMatrix::kNumDests - 1,   (int) pSlotDst[i]->load()));
        matrix.slots[(size_t) i].amount = pSlotAmt[i]->load();
    }

    // LFO rates use the previous tick's rate modulation (an LFO can modulate the other one).
    auto shapeOf = [this] (int i) { return static_cast<LfoShape> (juce::jlimit (0, (int) LfoShape::Count - 1, (int) pLfoShape[i]->load())); };
    auto& src = matrix.sources;
    src[(size_t) ModSource::Lfo1] = lfo1.tick (shapeOf (0), lfoRateHz (0, matrix.offset (ModDest::Lfo1Rate)), dt);
    src[(size_t) ModSource::Lfo2] = lfo2.tick (shapeOf (1), lfoRateHz (1, matrix.offset (ModDest::Lfo2Rate)), dt);
    src[(size_t) ModSource::ModEnv] = modEnv.tick (pEnvA->load(), pEnvD->load(), pEnvS->load(), pEnvR->load(), dt);
    src[(size_t) ModSource::Velocity] = lastVelocity;
    src[(size_t) ModSource::Note] = (float) (lastNote - 60) / 60.0f;
    src[(size_t) ModSource::ModWheel] = modWheel;
    src[(size_t) ModSource::Aftertouch] = aftertouch;
    src[(size_t) ModSource::Expression] = expression;
    src[(size_t) ModSource::RandomPerNote] = noteRandom;
    src[(size_t) ModSource::Timbre] = timbre;
    matrix.compute();

    // Engine One body
    auto p = readParams();
    p.morph     = clampf (p.morph + matrix.offset (ModDest::E1Morph), 0.0f, 1.0f);
    p.damping   = p.damping * std::exp2 (matrix.offset (ModDest::E1Damping));
    p.sizeSemis = p.sizeSemis + matrix.offset (ModDest::E1Size);
    p.position  = clampf (p.position + matrix.offset (ModDest::E1Position), 0.0f, 1.0f);
    engine.setParams (p);

    // Engine One analog section (+ matrix) and the body link
    auto a = readAnalog();
    a.modCutoffSemis = matrix.offset (ModDest::E1AnCutoff);
    a.modPw = matrix.offset (ModDest::E1AnPw);
    a.modOsc2Semis = matrix.offset (ModDest::E1AnOsc2Pitch);
    analog.setParams (a);
    bodyLink.drive  = pAn[(size_t) BodyDrive]->load();
    bodyLink.direct = pAn[(size_t) Direct]->load();
    bodyLink.strike = pAn[(size_t) Strike]->load();
    const int source = (int) getSource();
    if (source != lastSource)
    {
        // Leaving ANALOG > BODY: the analog notes still sounding continue as plain analog voices.
        if (lastSource == (int) Source::AnalogBody)
            analog.unpairAll();
        lastSource = source;
    }

    // Engine One filter: cutoff follows the last played note (C3 = no change), then modulation.
    const float keySemis = pE1KeyTrack->load() * (float) (lastNote - 60);
    const float cutoff = pE1Cutoff->load() * std::exp2 ((keySemis + matrix.offset (ModDest::E1Cutoff)) / 12.0f);
    e1Filter.setParameters (static_cast<FilterType> (juce::jlimit (0, (int) FilterType::Count - 1, (int) pE1FilterType->load())),
                            cutoff,
                            pE1Resonance->load() + matrix.offset (ModDest::E1Resonance),
                            pE1Drive->load() + matrix.offset (ModDest::E1Drive));

    // Sample Synth
    {
        auto sp = readSample();
        sp.modPitchSemis = matrix.offset (ModDest::SsPitch);
        sp.modStart = matrix.offset (ModDest::SsStart);
        sp.modMorph = matrix.offset (ModDest::SsMorph);
        sp.transform.speed = juce::jlimit (0.05f, 4.0f, sp.transform.speed * std::exp2 (matrix.offset (ModDest::SsSpeed)));
        sampler.setParams (sp);
        auto v = [this] (int f) { return pSs[(size_t) f]->load(); };
        const float ssKeySemis = v (SsKeyTrack) * (float) (lastNote - 60);
        ssFilter.setParameters (static_cast<FilterType> (juce::jlimit (0, (int) FilterType::Count - 1, (int) v (SsFilterType))),
                                v (SsCutoff) * std::exp2 ((ssKeySemis + matrix.offset (ModDest::SsCutoff)) / 12.0f),
                                v (SsResonance), v (SsFilterDrive));
        monolith::SampleFxParams fx;
        fx.type = static_cast<monolith::DistortionType> (juce::jlimit (0, (int) monolith::DistortionType::Count - 1, (int) v (SsFxType)));
        fx.drive = v (SsFxDrive);
        fx.mix = v (SsFxMix);
        fx.bits = v (SsBits);
        fx.rateHz = v (SsRate) >= 1.0f ? v (SsRate) : 0.0f;
        ssFx.setParameters (fx);
        ssSpectral.setParameters (readSpectral (ssSpecP, 0.0f, 0.0f));
        ssModGainPrev = ssModGain;
        ssModGain = dbToGain (juce::jlimit (-80.0f, 12.0f, matrix.offset (ModDest::SsVolume)));
    }

    // SuperSaw
    {
        auto sp = readSaw();
        sp.modDetune = matrix.offset (ModDest::SawDetune);
        sp.modMix = matrix.offset (ModDest::SawMix);
        sp.modCutoffSemis = matrix.offset (ModDest::SawCutoff);
        sp.modPitchSemis = matrix.offset (ModDest::SawPitch);
        sp.modWidth = matrix.offset (ModDest::SawWidth);
        sp.modDensity = matrix.offset (ModDest::SawDensity);
        sp.modPan = matrix.offset (ModDest::SawPan);
        sp.modRandom = matrix.offset (ModDest::SawRandom);
        sp.modSpread = matrix.offset (ModDest::SawSpread);
        supersaw.setParams (sp);
        swSpectral.setParameters (readSpectral (swSpecP, 0.0f, 0.0f));
        swModGainPrev = swModGain;
        swModGain = dbToGain (juce::jlimit (-80.0f, 12.0f, matrix.offset (ModDest::SawVolume)));
    }

    // Spectral modules
    e1Spectral.setParameters (readSpectral (e1SpecP, matrix.offset (ModDest::E1SpecShift), matrix.offset (ModDest::E1SpecBlur)));
    evSpectral.setParameters (readSpectral (evSpecP, matrix.offset (ModDest::EventsSpecShift), matrix.offset (ModDest::EventsSpecBlur)));

    // Channel modulation (on top of the mixer settings)
    e1ModGainPrev = e1ModGain;
    e1ModPanPrev  = e1ModPan;
    evModGainPrev = evModGain;
    e1ModGain = dbToGain (juce::jlimit (-80.0f, 12.0f, matrix.offset (ModDest::E1Volume)));
    e1ModPan  = juce::jlimit (-1.0f, 1.0f, matrix.offset (ModDest::E1Pan));
    evModGain = dbToGain (juce::jlimit (-80.0f, 12.0f, matrix.offset (ModDest::EventsVolume)));
}

void MonolithProcessor::renderRange (int start, int end) noexcept
{
    // Rendered in pieces that never cross a control-block boundary, so modulation
    // is updated every 16 samples whatever the host block size or MIDI timing.
    for (int pos = start; pos < end;)
    {
        if (controlCountdown <= 0)
        {
            controlTick();
            controlCountdown = kControlBlock;
            controlIndex = 0;
        }

        int n = juce::jmin (controlCountdown, end - pos, scratchCapacity);
        // Scheduled event-layer notes: stop the chunk at the next one so it starts on time.
        fireScheduled();
        for (const auto& sn : scheduled)
            if (sn.active && sn.samplesLeft > 0)
                n = std::min (n, sn.samplesLeft);
        engineOneScratch.clear (0, n);
        eventsScratch.clear (0, n);

        float* e1L = engineOneScratch.getWritePointer (0);
        float* e1R = engineOneScratch.getWritePointer (1);
        float* evL = eventsScratch.getWritePointer (0);
        float* evR = eventsScratch.getWritePointer (1);

        // Engines always run, so tails continue when a channel is switched off or the play mode changes.
        // Engine One: MATTER (bodies driven by their analog voices in ANALOG > BODY) + analog voices.
        if (lastSource == (int) Source::AnalogBody)
            bodyLink.process ({ e1L, e1R, n });
        else
            engine.process ({ e1L, e1R, n });
        analog.process ({ e1L, e1R, n });
        bodyLink.dropOrphans();
        events.process ({ evL, evR, n });

        // Sample Synth: playback -> character FX -> filter -> spectral -> channel.
        sampleScratch.clear (0, n);
        float* ssL = sampleScratch.getWritePointer (0);
        float* ssR = sampleScratch.getWritePointer (1);
        sampler.process ({ ssL, ssR, n });
        ssFx.process (ssL, ssR, n);
        ssFilter.process (ssL, ssR, n);
        ssSpectral.process (ssL, ssR, n);
        ssStrip.process (ssL, ssR, n);
        for (int i = 0; i < n; ++i)
        {
            const float t = (float) (controlIndex + i + 1) / (float) kControlBlock;
            const float g = ssModGainPrev + (ssModGain - ssModGainPrev) * t;
            ssL[i] *= g;
            ssR[i] *= g;
            ssSumSq += 0.5 * ((double) ssL[i] * ssL[i] + (double) ssR[i] * ssR[i]);
        }
        float* ssDestL = sampleSeparate ? ssOutL : mainL;
        float* ssDestR = sampleSeparate ? ssOutR : mainR;
        for (int i = 0; i < n; ++i)
        {
            ssDestL[pos + i] += ssL[i];
            ssDestR[pos + i] += ssR[i];
        }

        // SuperSaw: engine (voices, drive) -> spectral -> channel.
        sawScratch.clear (0, n);
        float* swL = sawScratch.getWritePointer (0);
        float* swR = sawScratch.getWritePointer (1);
        supersaw.process ({ swL, swR, n });
        swSpectral.process (swL, swR, n);
        swStrip.process (swL, swR, n);
        float* swDestL = sawSeparate ? swOutL : mainL;
        float* swDestR = sawSeparate ? swOutR : mainR;
        for (int i = 0; i < n; ++i)
        {
            const float t = (float) (controlIndex + i + 1) / (float) kControlBlock;
            const float g = swModGainPrev + (swModGain - swModGainPrev) * t;
            const float l = swL[i] * g, r = swR[i] * g;
            swSumSq += 0.5 * ((double) l * l + (double) r * r);
            swDestL[pos + i] += l;
            swDestR[pos + i] += r;
        }

        e1Filter.process (e1L, e1R, n);
        e1Spectral.process (e1L, e1R, n);
        evSpectral.process (evL, evR, n);
        engineOneStrip.process (e1L, e1R, n);
        eventsStrip.process (evL, evR, n);

        // Modulated volume / pan, interpolated linearly across the control block.
        for (int i = 0; i < n; ++i)
        {
            const float t = (float) (controlIndex + i + 1) / (float) kControlBlock;
            const float g  = e1ModGainPrev + (e1ModGain - e1ModGainPrev) * t;
            const float pn = e1ModPanPrev + (e1ModPan - e1ModPanPrev) * t;
            e1L[i] *= g * (pn > 0.0f ? 1.0f - pn : 1.0f);
            e1R[i] *= g * (pn < 0.0f ? 1.0f + pn : 1.0f);
            const float ge = evModGainPrev + (evModGain - evModGainPrev) * t;
            evL[i] *= ge;
            evR[i] *= ge;
        }

        for (int i = 0; i < n; ++i)
        {
            e1SumSq += 0.5 * ((double) e1L[i] * e1L[i] + (double) e1R[i] * e1R[i]);
            evSumSq += 0.5 * ((double) evL[i] * evL[i] + (double) evR[i] * evR[i]);
        }

        for (int i = 0; i < n; ++i)
        {
            mainL[pos + i] += evL[i];
            mainR[pos + i] += evR[i];
        }

        float* e1DestL = engineOneSeparate ? e1OutL : mainL;
        float* e1DestR = engineOneSeparate ? e1OutR : mainR;
        for (int i = 0; i < n; ++i)
        {
            e1DestL[pos + i] += e1L[i];
            e1DestR[pos + i] += e1R[i];
        }

        pos += n;
        controlCountdown -= n;
        controlIndex += n;
        advanceScheduled (n);
    }
}

void MonolithProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();

    auto mainBus = getBusBuffer (buffer, false, MainBus);
    if (mainBus.getNumChannels() < 2)
        return;
    const int numSamples = buffer.getNumSamples();

    mainL = mainBus.getWritePointer (0);
    mainR = mainBus.getWritePointer (1);

    // Engine One goes to its own output only when that output is enabled in the host.
    const bool e1BusActive = getBusCount (false) > EngineOneBus
                          && getBus (false, EngineOneBus)->isEnabled()
                          && getBusBuffer (buffer, false, EngineOneBus).getNumChannels() >= 2;
    engineOneSeparate = e1BusActive && pE1Output->load() >= 0.5f;
    if (engineOneSeparate)
    {
        auto e1Bus = getBusBuffer (buffer, false, EngineOneBus);
        e1OutL = e1Bus.getWritePointer (0);
        e1OutR = e1Bus.getWritePointer (1);
    }

    // Sample Synth to its own output, like Engine One.
    const bool ssBusActive = getBusCount (false) > SampleSynthBus
                          && getBus (false, SampleSynthBus)->isEnabled()
                          && getBusBuffer (buffer, false, SampleSynthBus).getNumChannels() >= 2;
    sampleSeparate = ssBusActive && pSsOutput->load() >= 0.5f;
    if (sampleSeparate)
    {
        auto ssBus = getBusBuffer (buffer, false, SampleSynthBus);
        ssOutL = ssBus.getWritePointer (0);
        ssOutR = ssBus.getWritePointer (1);
    }
    ssStrip.setParameters (pSsOn->load() >= 0.5f, pSsVolume->load(), pSsPan->load(), pSsWidth->load());

    // SuperSaw to its own output, like the others.
    const bool swBusActive = getBusCount (false) > SuperSawBus
                          && getBus (false, SuperSawBus)->isEnabled()
                          && getBusBuffer (buffer, false, SuperSawBus).getNumChannels() >= 2;
    sawSeparate = swBusActive && pSwOutput->load() >= 0.5f;
    if (sawSeparate)
    {
        auto swBus = getBusBuffer (buffer, false, SuperSawBus);
        swOutL = swBus.getWritePointer (0);
        swOutR = swBus.getWritePointer (1);
    }
    swStrip.setParameters (pSwOn->load() >= 0.5f, pSwVolume->load(), pSwPan->load(), pSwWidth->load());

    // Browser audition (a separate little sampler on the main output).
    if (const int req = sampleLibrary.auditionRequest.exchange (0); req == 1)
    {
        auditionSampler.allNotesOff();
        auditionSampler.process ({ nullptr, nullptr, 0 });   // picks up the new file
        auditionSampler.noteOn (60, 1.0f);
    }
    else if (req == 2)
        auditionSampler.allNotesOff();

    if (auto* head = getPlayHead())
        if (auto position = head->getPosition())
            if (auto bpm = position->getBpm())
                hostBpm = juce::jlimit (20.0, 999.0, *bpm);

    events.setGenerator (static_cast<GeneratorId> (juce::jlimit (0, kNumGenerators - 1, static_cast<int> (pEvType->load()))));
    events.setMacros (readMacros());
    engineOneStrip.setParameters (pE1On->load() >= 0.5f, pE1Volume->load(), pE1Pan->load(), pE1Width->load());
    eventsStrip.setParameters (true, pEvVolume->load(), 0.0f, 1.0f);
    masterStrip.setParameters (true, pGain->load(), 0.0f, 1.0f);

    e1SumSq = evSumSq = ssSumSq = swSumSq = 0.0;

    // Sample-accurate MIDI: render up to each event, then apply it.
    int pos = 0;
    for (const auto metadata : midi)
    {
        const int eventPos = juce::jlimit (0, numSamples, metadata.samplePosition);
        renderRange (pos, eventPos);
        handleMidi (metadata.getMessage());
        pos = eventPos;
    }
    renderRange (pos, numSamples);
    auditionSampler.process ({ mainL, mainR, numSamples });

    // Master: volume, look-ahead limiter (-1 dBFS), then the safety clip as a last resort (never reached).
    masterStrip.process (mainL, mainR, numSamples);
    masterLimiter.process (mainL, mainR, numSamples);
    monolith::safetyClip (mainL, numSamples);
    monolith::safetyClip (mainR, numSamples);

    if (engineOneSeparate)
    {
        // Same look-ahead as the main bus keeps the outputs time-aligned.
        engineOneLimiter.process (e1OutL, e1OutR, numSamples);
        monolith::safetyClip (e1OutL, numSamples);
        monolith::safetyClip (e1OutR, numSamples);
    }
    if (sampleSeparate)
    {
        ssLimiter.process (ssOutL, ssOutR, numSamples);
        monolith::safetyClip (ssOutL, numSamples);
        monolith::safetyClip (ssOutR, numSamples);
    }
    if (sawSeparate)
    {
        swLimiter.process (swOutL, swOutR, numSamples);
        monolith::safetyClip (swOutL, numSamples);
        monolith::safetyClip (swOutR, numSamples);
    }

    const float rmsL = mainBus.getRMSLevel (0, 0, numSamples);
    const float rmsR = mainBus.getRMSLevel (1, 0, numSamples);
    outputRms.store (std::sqrt (0.5f * (rmsL * rmsL + rmsR * rmsR)));
    activeVoices.store (engine.activeVoiceCount() + analog.activeVoiceCount() + sampler.activeVoiceCount()
                        + supersaw.activeVoiceCount() + events.activeEventCount());
    if (numSamples > 0)
    {
        engineOneRms.store ((float) std::sqrt (e1SumSq / numSamples));
        eventsRms.store ((float) std::sqrt (evSumSq / numSamples));
        sampleRms.store ((float) std::sqrt (ssSumSq / numSamples));
        superSawRms.store ((float) std::sqrt (swSumSq / numSamples));
    }
    lfo1Out.store (lfo1.value());
    lfo2Out.store (lfo2.value());
    envOut.store (modEnv.value());
}

void MonolithProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()) || index == currentProgram.load())
        return;
    currentProgram.store (index);
    presets.loadFactory (PresetManager::factoryIndexOfProgram (index));
}

const juce::String MonolithProcessor::getProgramName (int index)
{
    return PresetManager::factoryInfo (PresetManager::factoryIndexOfProgram (index)).name;
}

juce::AudioProcessorEditor* MonolithProcessor::createEditor()
{
    return new MonolithEditor (*this);
}

void MonolithProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    // Paths or hashes the sample loader found since the last save go into the zones first.
    if (juce::MessageManager::existsAndIsCurrentThread())
        applySampleFixes();
    auto state = apvts.copyState();
    state.setProperty ("schemaVersion", 5, nullptr);   // 2: mixer, multi-out; 3: E1 filter, modulation; 4: spectral; 5: Sample Synth
    state.setProperty ("program", currentProgram.load(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void MonolithProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
        {
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
            currentProgram.store (juce::jlimit (0, getNumPrograms() - 1, (int) apvts.state.getProperty ("program", 0)));
            rebuildSampleSynth();   // loads the project's samples in the background (by path, else by hash)
            sawCustomChanged();
        }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MonolithProcessor();
}
