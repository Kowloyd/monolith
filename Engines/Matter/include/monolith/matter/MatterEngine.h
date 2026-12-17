// MONOLITH — MATTER engine (physical material simulation, IMPACT + RESONANCE)
//
// Voice-based: one MIDI note = one excitation of a modal body.
//   note      -> body size (fundamental)
//   velocity  -> contact force (level and, via shorter contact, brightness)
//   pitch bend-> body size glide
//   note-off  -> optional hand damping (releaseMute)
//   MPE       -> per-note pitch bend and pressure through a note "group"
//                (the MIDI member channel); pressure lets the body ring up to 4x longer
//
// Real-time rules: prepare() is the only place that touches memory; process()
// never allocates, locks or performs I/O.
#pragma once

#include "monolith/core/ContactExciter.h"
#include "monolith/core/ModalBank.h"
#include "monolith/core/ParamRamp.h"
#include "monolith/core/Types.h"
#include "monolith/matter/Materials.h"
#include "monolith/matter/Shapes.h"

#include <array>
#include <cstdint>

namespace monolith::matter
{

struct MatterParams
{
    int   materialA   = static_cast<int> (MaterialId::Steel);
    int   materialB   = static_cast<int> (MaterialId::Glass);
    float morph       = 0.0f;   // 0 = material A, 1 = material B
    int   shape       = static_cast<int> (ShapeId::Bar);
    float sizeSemis   = 0.0f;   // +12 = body twice as large (one octave lower)
    float hardness    = 0.6f;   // striker hardness 0..1
    float position    = 0.3f;   // strike position 0..1 across the body
    float damping     = 1.0f;   // decay multiplier 0.25..4
    float releaseMute = 0.3f;   // extra damping after note-off 0..1
    float width       = 0.6f;   // stereo spread of modes 0..1
    float gainDb      = -6.0f;
    int   numModes    = 64;     // 16..128 (quality)
};

// ANALOG -> BODY: something outside the engine (the analog section) can drive a
// voice's body directly. Called once per voice and sub-block; return false when
// there is nothing to add (the voice then rings on by itself).
struct ExcitationProvider
{
    virtual ~ExcitationProvider() = default;
    virtual bool excite (int voiceIndex, uint64_t voiceOrder, float* buffer, int numSamples, int offset) noexcept = 0;
};

class MatterVoice
{
public:
    static constexpr int kSubBlock = 32;

    void prepare (float sampleRate) noexcept;
    void start (int note, float velocity, int shape, uint64_t seed, int numModes, int group = 0) noexcept;
    void release() noexcept           { released = true; }
    void steal() noexcept;            // fast 5 ms fade-out, then free

    bool isActive() const noexcept    { return active; }
    bool isReleased() const noexcept  { return released; }
    bool isFading() const noexcept    { return fading; }
    int  getNote() const noexcept     { return note; }
    int  getGroup() const noexcept    { return group; }

    // Per-note expression (MPE). Smoothed once per sub-block; true when the modes need an update.
    void setExpressionTargets (float bendSemis, float pressure) noexcept { bendTarget = bendSemis; pressureTarget = pressure; }
    void setBendTarget (float semis) noexcept     { bendTarget = semis; }
    void setPressureTarget (float p) noexcept     { pressureTarget = p; }
    bool smoothExpression() noexcept;
    bool sustainHeld = false;   // group note released while the sustain pedal is down
    uint64_t getAge() const noexcept  { return startOrder; }
    float getLevel() const noexcept   { return level; }

    // Recomputes mode coefficients from the current (smoothed) controls.
    void updateModes (const Material& material, float sizeSemis, float bendSemis,
                      float position, float damping, float releaseMute, float width) noexcept;

    // Renders up to kSubBlock samples, adding into outL/outR. 'external' (may be null)
    // drives the body as well; its level is matched automatically (see render).
    void render (float* outL, float* outR, int numSamples, const float* external = nullptr) noexcept;

    void triggerExcitation (const Material& material, float hardness, float level = 1.0f) noexcept;

    uint64_t startOrder = 0;

private:
    ModalBank bank;
    ContactExciter exciter;
    std::array<float, kMaxModes> detune {};
    float sampleRate = 48000.0f;

    int   note = -1;
    int   group = 0;
    int   shape = 0;
    float bendTarget = 0.0f, bendCurrent = 0.0f, pressureTarget = 0.0f, pressureCurrent = 0.0f;
    float velocity = 0.0f;
    uint64_t seed = 0;
    bool  active = false, released = false, fading = false, excitationPending = false;
    float fadeGain = 1.0f, fadeStep = 0.0f;
    float level = 0.0f;
    int   silentSamples = 0;

    std::array<float, kSubBlock> excBuf {}, tmpL {}, tmpR {};
    // Level matching for an external drive: a resonant body can multiply a tone at
    // one of its modes a thousand times; the gain keeps the output near the input level.
    float extIn = 0.0f, extOut = 0.0f, extGain = 1.0f;
};

class MatterEngine
{
public:
    static constexpr int kMaxPolyphony = 32;
    static constexpr int kVoiceSlots   = kMaxPolyphony + 8;   // extra slots hold voices fading after a steal

    void prepare (const ProcessSpec& spec);
    void reset() noexcept;

    void setParams (const MatterParams& p) noexcept;
    void setPolyphony (int voices) noexcept;
    void setSeed (uint64_t s) noexcept  { seed = s; }

    // group 0 = ordinary MIDI; group > 0 = an MPE member channel (per-note expression).
    // Returns the voice index (or -1). strike scales the body's own hit (0 = no hit,
    // the voice only rings when an ExcitationProvider drives it).
    int  noteOn (int note, float velocity, int group = 0, float strike = 1.0f) noexcept;   // velocity 0..1
    void noteOff (int note, int group = 0) noexcept;
    void setGroupBend (int group, float semitones) noexcept;          // per-note bend (already scaled)
    void setPressure (int group, int note, float pressure) noexcept;   // 0..1; note -1 = every note of the group
    void setSustain (bool on) noexcept;
    void setPitchBend (float semitones) noexcept;      // already scaled by bend range
    void allNotesOff() noexcept;

    // Adds the engine output into the view.
    void process (StereoView out) noexcept;

    int activeVoiceCount() const noexcept;

    void setExcitationProvider (ExcitationProvider* p) noexcept { provider = p; }
    bool isVoiceActive (int index) const noexcept { return index >= 0 && index < kVoiceSlots && voices[(size_t) index].isActive(); }
    uint64_t voiceOrder (int index) const noexcept { return voices[(size_t) index].startOrder; }

private:
    MatterVoice* findVoiceToUse() noexcept;
    Material currentMaterial() const noexcept;

    std::array<MatterVoice, kVoiceSlots> voices;
    std::array<bool, 128> keyDown {};
    std::array<bool, 128> heldBySustain {};
    std::array<float, 16> groupBend {};
    std::array<bool, kVoiceSlots> expressionMoved {};
    std::array<float, MatterVoice::kSubBlock> extBuf {};
    ExcitationProvider* provider = nullptr;

    MatterParams params;
    ParamRamp morphRamp, sizeRamp, dampRamp, posRamp, widthRamp, bendRamp, gainRamp;
    float sampleRate = 48000.0f;
    int   rampSteps = 30;
    int   polyphony = kMaxPolyphony;
    bool  sustain = false;
    bool  controlsDirty = true;
    uint64_t seed = 0x4d4f4e4f4c495448ULL;   // "MONOLITH"
    uint64_t noteCounter = 0;
};

} // namespace monolith::matter
