// MONOLITH — Sound Event Generator: real-time player
//
// Event-triggered source: a note starts a whole multi-layer event in its own
// slot. Up to 4 events overlap; MIDI polyphony never limits them. Note-off is
// ignored (one-shot). Every trigger gets a new seed, so repeated hits vary.
#pragma once

#include "Generators.h"
#include "SoundEvent.h"

#include "monolith/core/FdnReverb.h"
#include "monolith/core/Oscillators.h"
#include "monolith/core/ParamRamp.h"
#include "monolith/core/Svf.h"
#include "monolith/core/Types.h"
#include "monolith/matter/MatterEngine.h"

#include <array>

namespace monolith::events
{

class LayerPlayer
{
public:
    static constexpr int kSubBlock = 32;

    void prepare (float sampleRate) noexcept;
    void start (const Layer* layer, uint64_t seed, float velocityGain) noexcept;
    void stop() noexcept { active = false; }
    bool isActive() const noexcept { return active; }

    // Adds up to kSubBlock samples of dry signal and reverb send.
    void render (float* dryL, float* dryR, float* sendL, float* sendR, int numSamples) noexcept;

private:
    float renderSample (float freqHz, float& outR) noexcept;

    const Layer* layer = nullptr;
    float sampleRate = 48000.0f;
    bool  active = false;
    bool  matterStruck = false;
    int64_t elapsed = 0, startSample = 0, durationSamples = 0;
    float velGain = 1.0f;
    float satLp = 0.0f;

    SineOsc sine;
    std::array<SawOsc, 5> saws;
    PinkNoise pinkL, pinkR;
    Pcg32 rngL, rngR;
    Svf filterL, filterR;
    matter::MatterVoice voice;
    std::array<float, kSubBlock> tmpL {}, tmpR {};
};

class EventEngine
{
public:
    static constexpr int kMaxEvents = 4;

    void prepare (const ProcessSpec& spec);
    void reset() noexcept;

    void setGenerator (GeneratorId id) noexcept       { generator = id; }
    void setMacros (const GeneratorMacros& m) noexcept { macros = m; }
    void setGainDb (float db) noexcept;
    void setSeed (uint64_t s) noexcept                { seed = s; }

    // transposeSemis: offset applied on top of the Tune macro (e.g. note - 60).
    void trigger (float transposeSemis, float velocity) noexcept;
    void stopAll() noexcept;

    void process (StereoView out) noexcept;
    int  activeEventCount() const noexcept;

    // The last built event (for display / inspection).
    const SoundEvent& lastEvent() const noexcept { return slots[(size_t) lastSlot].event; }

private:
    struct Slot
    {
        SoundEvent event;
        std::array<LayerPlayer, kMaxLayers> players;
        bool active = false;
        bool fading = false;
        float fadeGain = 1.0f;
        uint64_t order = 0;
    };

    std::array<Slot, kMaxEvents + 2> slots;   // two extra slots hold events fading after a steal
    FdnReverb reverb;
    GeneratorId generator = GeneratorId::Impact;
    GeneratorMacros macros;
    ParamRamp gainRamp;
    float sampleRate = 48000.0f;
    float fadeStep = 0.01f;
    int   gainRampSteps = 30;
    int   lastSlot = 0;
    uint64_t seed = 0x534f554e44455654ULL;   // "SOUNDEVT"
    uint64_t triggerCounter = 0;
};

} // namespace monolith::events
