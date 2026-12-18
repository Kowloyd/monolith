#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "monolith/core/ChannelStrip.h"
#include "monolith/core/Filters.h"
#include "monolith/core/Modulation.h"
#include "monolith/core/Random.h"
#include "monolith/core/Spectral.h"
#include "monolith/analog/AnalogEngine.h"
#include "monolith/analog/BodyLink.h"
#include "monolith/core/Limiter.h"
#include "monolith/events/EventEngine.h"
#include "monolith/matter/MatterEngine.h"
#include "PresetManager.h"
#include "SampleLibrary.h"
#include "monolith/core/SampleFx.h"
#include "monolith/sample/SampleEngine.h"
#include "monolith/supersaw/SuperSawEngine.h"

#include <array>
#include <atomic>
#include <vector>

// ON/OFF switch. Unlike AudioParameterBool it always snaps to 0 or 1, so a host
// that writes an in-between value gets back exactly what it reads after a
// state save/restore (pluginval "Plugin state restoration").
class SwitchParameter final : public juce::AudioParameterChoice
{
public:
    SwitchParameter (const juce::ParameterID& id, const juce::String& paramName, bool defaultOn)
        : juce::AudioParameterChoice (id, paramName, juce::StringArray { "Off", "On" }, defaultOn ? 1 : 0) {}
};

class MonolithProcessor final : public juce::AudioProcessor
{
public:
    MonolithProcessor();
    ~MonolithProcessor() override = default;

    // Stable parameter IDs. Never rename after a project has been saved with them.
    struct IDs
    {
        static constexpr const char* materialA = "matter.materialA";
        static constexpr const char* materialB = "matter.materialB";
        static constexpr const char* morph     = "matter.morph";
        static constexpr const char* shape     = "matter.shape";
        static constexpr const char* size      = "matter.size";
        static constexpr const char* hardness  = "matter.hardness";
        static constexpr const char* position  = "matter.position";
        static constexpr const char* damping   = "matter.damping";
        static constexpr const char* release   = "matter.release";
        static constexpr const char* width     = "matter.width";
        static constexpr const char* quality   = "matter.quality";
        static constexpr const char* gain      = "master.gain";
        static constexpr const char* mode      = "global.mode";
        static constexpr const char* mpe       = "global.mpe";   // Off / MPE with member bend range 24, 48, 96
        static constexpr const char* evType    = "event.type";
        static constexpr const char* evLength  = "event.length";
        static constexpr const char* evTune    = "event.tune";
        static constexpr const char* evIntensity = "event.intensity";
        static constexpr const char* evTone    = "event.tone";
        static constexpr const char* evTail    = "event.tail";
        static constexpr const char* evVariation = "event.variation";
        static constexpr const char* evMaterial = "event.material";

        // Mixer (one channel per engine; SuperSaw and Sample Synth channels arrive with their engines)
        static constexpr const char* e1On      = "mix.e1.on";
        static constexpr const char* e1Volume  = "mix.e1.volume";
        static constexpr const char* e1Pan     = "mix.e1.pan";
        static constexpr const char* e1Width   = "mix.e1.width";
        static constexpr const char* e1Output  = "mix.e1.output";
        static constexpr const char* evVolume  = "mix.events.volume";

        // Engine One filter
        static constexpr const char* e1FilterType  = "e1.filter.type";
        static constexpr const char* e1Cutoff      = "e1.filter.cutoff";
        static constexpr const char* e1Resonance   = "e1.filter.resonance";
        static constexpr const char* e1Drive       = "e1.filter.drive";
        static constexpr const char* e1KeyTrack    = "e1.filter.keytrack";

        // Sample Synth ("ss." + field) and its mixer channel
        static constexpr const char* ss = "ss.";
        static constexpr const char* ssSpec = "ss.spec.";
        static constexpr const char* ssOn = "mix.ss.on";
        static constexpr const char* ssVolume = "mix.ss.volume";
        static constexpr const char* ssPan = "mix.ss.pan";
        static constexpr const char* ssWidth = "mix.ss.width";
        static constexpr const char* ssOutput = "mix.ss.output";

        // SuperSaw ("sw." + field) and its mixer channel
        static constexpr const char* sw = "sw.";
        static constexpr const char* swSpec = "sw.spec.";
        static constexpr const char* swOn = "mix.sw.on";
        static constexpr const char* swVolume = "mix.sw.volume";
        static constexpr const char* swPan = "mix.sw.pan";
        static constexpr const char* swWidth = "mix.sw.width";
        static constexpr const char* swOutput = "mix.sw.output";

        // Engine One source and analog section ("e1.an." + field)
        static constexpr const char* e1Source = "e1.source";
        static constexpr const char* an = "e1.an.";

        // MIDI router: key range and channel per engine ("route.e1.lo", ".hi", ".ch"; also ss, sw).
        // Sound Events engine layers: "event.eng.e1.on", ".note", ".delay", ".length", ".level" (also ss, sw).

        // Spectral modules (one per engine). Prefix + field, e.g. "e1.spec.shift".
        static constexpr const char* e1Spec = "e1.spec.";
        static constexpr const char* evSpec = "events.spec.";

        // Modulation
        static constexpr const char* lfo1Shape = "mod.lfo1.shape";
        static constexpr const char* lfo1Rate  = "mod.lfo1.rate";
        static constexpr const char* lfo1Sync  = "mod.lfo1.sync";
        static constexpr const char* lfo2Shape = "mod.lfo2.shape";
        static constexpr const char* lfo2Rate  = "mod.lfo2.rate";
        static constexpr const char* lfo2Sync  = "mod.lfo2.sync";
        static constexpr const char* envAttack  = "mod.env.attack";
        static constexpr const char* envDecay   = "mod.env.decay";
        static constexpr const char* envSustain = "mod.env.sustain";
        static constexpr const char* envRelease = "mod.env.release";
    };

    // Matrix slot parameter IDs: "mod.slot1.source", "mod.slot1.dest", "mod.slot1.amount" ... slot 8.
    static juce::String slotId (int slot, const char* field) { return "mod.slot" + juce::String (slot + 1) + "." + field; }

    static juce::String specId (const char* prefix, const char* field) { return juce::String (prefix) + field; }
    static juce::String anId (const char* field) { return juce::String (IDs::an) + field; }
    static juce::String ssId (const char* field) { return juce::String (IDs::ss) + field; }
    static juce::String swId (const char* field) { return juce::String (IDs::sw) + field; }
    // Engines in router / event-layer order: 0 Engine One, 1 Sample Synth, 2 SuperSaw.
    static constexpr const char* kEngineKeys[3] = { "e1", "ss", "sw" };
    static juce::String routeId (int engine, const char* field) { return juce::String ("route.") + kEngineKeys[engine] + "." + field; }
    static juce::String evLayerId (int engine, const char* field) { return juce::String ("event.eng.") + kEngineKeys[engine] + "." + field; }
    // Notes started by Sound Events engine layers carry this group, so they never
    // touch notes played from the keyboard (MPE member groups are 2..16, plain MIDI 0).
    static constexpr int kEventLayerGroup = 1;

    enum class Source { Matter = 0, Analog, AnalogBody, Layer };
    Source getSource() const noexcept { return static_cast<Source> (juce::jlimit (0, 3, (int) pSource->load())); }
    static const juce::StringArray& specFields();   // on, freeze, mix, blur, shift, contrast, tilt

    static constexpr int kControlBlock = 16;   // modulation runs once every 16 samples

    // Output buses: 0 = Main, then one stereo output per engine (enable them in the DAW for multi-out).
    enum Bus { MainBus = 0, EngineOneBus = 1, SuperSawBus = 2, SampleSynthBus = 3 };

    // MIDI TO. New choices are appended, so older projects keep their meaning.
    enum class PlayMode { Matter = 0, SoundEvents = 1, SampleSynth = 2, EngineOneAndSample = 3,
                          SuperSaw = 4, EngineOneAndSuperSaw = 5, AllThree = 6 };
    PlayMode getPlayMode() const noexcept { return static_cast<PlayMode> (juce::jlimit (0, 6, (int) pMode->load())); }

    // Sample Synth: engines (the instrument and the browser's audition) and the library.
    monolith::sample::SampleEngine sampler, auditionSampler;
    SampleLibrary sampleLibrary { sampler, auditionSampler };
    // The zones (message thread only). Lives in the plugin state.
    juce::ValueTree sampleZones();
    void rebuildSampleSynth();               // message thread: hand the zones to the loader
    void applySampleFixes();                 // message thread: paths / hashes the loader found
    std::atomic<float> sampleRms { 0.0f };

    // SuperSaw (Engine Three in the panel order: ENGINE ONE, SAMPLE SYNTH, SUPERSAW).
    monolith::supersaw::SuperSawEngine supersaw;
    std::atomic<float> superSawRms { 0.0f };
    // Custom configuration table (offset and level per saw). Lives in the state as SAW_CUSTOM;
    // the message thread edits the tree and calls sawCustomChanged(), the audio thread reads the copy.
    juce::ValueTree sawCustom();
    void sawCustomChanged();
    monolith::supersaw::CustomTable customTable() const noexcept;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MONOLITH"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 20.0; }

    // Host programs = the factory patch presets. Re-selecting the current program does
    // nothing, so a host that re-sends it after restoring a project cannot reset the sound.
    int getNumPrograms() override { return PresetManager::numFactoryPatches(); }
    int getCurrentProgram() override { return currentProgram.load(); }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;
    PresetManager presets { apvts };

    // Read by the GUI (meter, activity LED). Written once per block by the audio thread.
    std::atomic<float> outputRms { 0.0f };
    std::atomic<int>   activeVoices { 0 };
    std::atomic<float> engineOneRms { 0.0f };
    std::atomic<float> eventsRms { 0.0f };
    std::atomic<int>   uiPage { 0 };      // last page shown in the editor (UI state only)
    std::atomic<float> lfo1Out { 0.0f }, lfo2Out { 0.0f }, envOut { 0.0f };   // for the MOD page lights

private:
    std::atomic<int> currentProgram { 0 };
    monolith::matter::MatterParams readParams() const noexcept;
    void handleMidi (const juce::MidiMessage& m) noexcept;
    void engineNote (int engineIndex, bool on, int note, float velocity, int group) noexcept;
    bool routeAccepts (int engineIndex, int note, int channel, bool checkRange) const noexcept;

    // Sound Events engine layers: notes scheduled at a trigger, fired from renderRange.
    struct ScheduledNote
    {
        int engine = 0, note = 60, samplesLeft = 0;
        float velocity = 0.0f;
        bool on = true, active = false;
        uint32_t id = 0;        // a note-on and its note-off share the id
        bool sounding = false;  // note-offs: their note-on has fired
    };
    uint32_t nextScheduleId = 0;
    std::array<ScheduledNote, 96> scheduled {};
    void scheduleEngineLayers (int triggerNote, float velocity) noexcept;
    void fireScheduled() noexcept;
    void advanceScheduled (int samples) noexcept;
    std::atomic<float>* pRoute[3][3] {};    // [engine][lo, hi, ch]
    std::atomic<float>* pEvLayer[3][5] {};  // [engine][on, note, delay, length, level]
    void renderRange (int start, int end) noexcept;
    void controlTick() noexcept;
    float lfoRateHz (int index, float rateMod) const noexcept;

    monolith::events::GeneratorMacros readMacros() const noexcept;

    monolith::matter::MatterEngine engine;
    monolith::analog::AnalogEngine analog;
    monolith::analog::BodyLink bodyLink { analog, engine };
    monolith::analog::AnalogParams readAnalog() const noexcept;
    std::atomic<float>* pSource = nullptr;
    std::vector<std::atomic<float>*> pAn;   // analog parameters, in the order of the layout's field table
    int lastSource = 0;
    monolith::events::EventEngine events;

    // Mixer and master section
    monolith::ChannelStrip engineOneStrip, eventsStrip, masterStrip;
    monolith::Limiter masterLimiter, engineOneLimiter;
    juce::AudioBuffer<float> engineOneScratch, eventsScratch;

    // Engine One filter and modulation
    monolith::EngineFilter e1Filter;
    monolith::SpectralProcessor e1Spectral, evSpectral, ssSpectral;
    monolith::EngineFilter ssFilter;
    monolith::SampleFx ssFx;
    monolith::ChannelStrip ssStrip;
    monolith::Limiter ssLimiter;
    juce::AudioBuffer<float> sampleScratch;
    bool sampleSeparate = false;
    float* ssOutL = nullptr;
    float* ssOutR = nullptr;
    double ssSumSq = 0.0;
    float ssModGainPrev = 1.0f, ssModGain = 1.0f;
    std::vector<std::atomic<float>*> pSs;   // Sample Synth parameters, see kSsFields
    std::atomic<float>* pSsOn = nullptr;
    std::atomic<float>* pSsVolume = nullptr;
    std::atomic<float>* pSsPan = nullptr;
    std::atomic<float>* pSsWidth = nullptr;
    std::atomic<float>* pSsOutput = nullptr;
    monolith::sample::SampleParams readSample() const noexcept;

    // SuperSaw chain: engine -> spectral -> channel -> (main or its own output)
    monolith::SpectralProcessor swSpectral;
    monolith::ChannelStrip swStrip;
    monolith::Limiter swLimiter;
    juce::AudioBuffer<float> sawScratch;
    bool sawSeparate = false;
    float* swOutL = nullptr;
    float* swOutR = nullptr;
    double swSumSq = 0.0;
    float swModGainPrev = 1.0f, swModGain = 1.0f;
    std::vector<std::atomic<float>*> pSw;   // SuperSaw parameters, see kSwFields
    std::array<std::atomic<float>, 2 * monolith::supersaw::kMaxSaws> customAtoms {};
    std::atomic<float>* pSwOn = nullptr;
    std::atomic<float>* pSwVolume = nullptr;
    std::atomic<float>* pSwPan = nullptr;
    std::atomic<float>* pSwWidth = nullptr;
    std::atomic<float>* pSwOutput = nullptr;
    monolith::supersaw::SawParams readSaw() const noexcept;
    monolith::Lfo lfo1 { 11 }, lfo2 { 23 };
    monolith::ModEnvelope modEnv;
    monolith::ModMatrix matrix;
    monolith::Pcg32 noteRng { 2027 };
    float sampleRateF = 48000.0f;
    double hostBpm = 120.0;
    int controlCountdown = 0, controlIndex = 0;
    int heldNotes = 0, lastNote = 60;
    float lastVelocity = 0.0f, modWheel = 0.0f, aftertouch = 0.0f, expression = 1.0f, noteRandom = 0.0f, timbre = 0.0f;
    std::atomic<float>* pMpe = nullptr;
    int mpeBendRange() const noexcept;   // 0 = MPE off
    // Volume / pan modulation, interpolated across each control block.
    float e1ModGainPrev = 1.0f, e1ModGain = 1.0f, e1ModPanPrev = 0.0f, e1ModPan = 0.0f;
    float evModGainPrev = 1.0f, evModGain = 1.0f;
    int scratchCapacity = 0;

    // Per-block routing targets (set at the start of processBlock).
    float* mainL = nullptr;
    float* mainR = nullptr;
    float* e1OutL = nullptr;
    float* e1OutR = nullptr;
    bool   engineOneSeparate = false;
    double e1SumSq = 0.0, evSumSq = 0.0;

    std::atomic<float>* pMaterialA = nullptr;
    std::atomic<float>* pMaterialB = nullptr;
    std::atomic<float>* pMorph     = nullptr;
    std::atomic<float>* pShape     = nullptr;
    std::atomic<float>* pSize      = nullptr;
    std::atomic<float>* pHardness  = nullptr;
    std::atomic<float>* pPosition  = nullptr;
    std::atomic<float>* pDamping   = nullptr;
    std::atomic<float>* pRelease   = nullptr;
    std::atomic<float>* pWidth     = nullptr;
    std::atomic<float>* pQuality   = nullptr;
    std::atomic<float>* pGain      = nullptr;
    std::atomic<float>* pMode      = nullptr;
    std::atomic<float>* pEvType    = nullptr;
    std::atomic<float>* pEvLength  = nullptr;
    std::atomic<float>* pEvTune    = nullptr;
    std::atomic<float>* pEvIntensity = nullptr;
    std::atomic<float>* pEvTone    = nullptr;
    std::atomic<float>* pEvTail    = nullptr;
    std::atomic<float>* pEvVariation = nullptr;
    std::atomic<float>* pEvMaterial = nullptr;
    std::atomic<float>* pE1On      = nullptr;
    std::atomic<float>* pE1Volume  = nullptr;
    std::atomic<float>* pE1Pan     = nullptr;
    std::atomic<float>* pE1Width   = nullptr;
    std::atomic<float>* pE1Output  = nullptr;
    std::atomic<float>* pEvVolume  = nullptr;
    std::atomic<float>* pE1FilterType = nullptr;
    std::atomic<float>* pE1Cutoff  = nullptr;
    std::atomic<float>* pE1Resonance = nullptr;
    std::atomic<float>* pE1Drive   = nullptr;
    std::atomic<float>* pE1KeyTrack = nullptr;
    std::atomic<float>* pLfoShape[2] {};
    std::atomic<float>* pLfoRate[2] {};
    std::atomic<float>* pLfoSync[2] {};
    struct SpecParams { std::atomic<float>* on {}; std::atomic<float>* freeze {}; std::atomic<float>* mix {};
                        std::atomic<float>* blur {}; std::atomic<float>* shift {}; std::atomic<float>* contrast {}; std::atomic<float>* tilt {}; };
    SpecParams e1SpecP, evSpecP, ssSpecP, swSpecP;
    monolith::SpectralParams readSpectral (const SpecParams& sp, float shiftMod, float blurMod) const noexcept;
    std::atomic<float>* pEnvA = nullptr;
    std::atomic<float>* pEnvD = nullptr;
    std::atomic<float>* pEnvS = nullptr;
    std::atomic<float>* pEnvR = nullptr;
    std::atomic<float>* pSlotSrc[monolith::ModMatrix::kNumSlots] {};
    std::atomic<float>* pSlotDst[monolith::ModMatrix::kNumSlots] {};
    std::atomic<float>* pSlotAmt[monolith::ModMatrix::kNumSlots] {};

    static constexpr float kPitchBendRange = 2.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MonolithProcessor)
};
