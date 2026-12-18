// MONOLITH — Engine One, analog section.
//
// Per voice (classic subtractive path, Prophet-5 Rev3 spirit, original code):
//   Osc 1 + Osc 2 (CEM-style, saw/tri/pulse at once, hard sync Osc 1 -> Osc 2)
//   + sub (square 1 or 2 octaves under Osc 1) + noise (white / pink)
//   -> mixer with gentle saturation
//   -> 4-pole ladder low-pass (resonance, drive, key tracking, envelope)
//   (saturation, drive and ladder run 4x oversampled: their nonlinearities add no aliasing)
//   -> amplifier (ADSR)
// Poly-Mod: Osc 2 and the filter envelope modulate Osc 1 pitch and pulse width,
// Osc 2 also the cutoff (audio rate).
// Analog character: slow random pitch drift per oscillator (0..10 cents),
// a tiny pulse-width asymmetry per voice, the mixer saturation.
//
// MPE: like MATTER, notes carry a "group" (member channel) with its own bend;
// pressure opens that voice's filter (up to 2 octaves).
//
// Voices can also be rendered one at a time (renderVoice) to excite a MATTER
// body: ANALOG -> BODY mode. Such voices are "paired" and skipped by process().
//
// Real-time rules: prepare() allocates nothing either (fixed arrays); process()
// never allocates, locks or does I/O.
#pragma once

#include "monolith/core/CemOsc.h"
#include "monolith/core/Filters.h"
#include "monolith/core/Modulation.h"
#include "monolith/core/Oscillators.h"
#include "monolith/core/Oversampling.h"
#include "monolith/core/Random.h"
#include "monolith/core/Types.h"

#include <array>
#include <cstdint>

namespace monolith::analog
{

struct OscSettings
{
    int   octave = 0;        // -2..2
    float semitone = 0.0f;   // -12..12
    float fine = 0.0f;       // cents, -50..50
    float level = 1.0f;      // 0..1
    CemWaves waves {};
    float pulseWidth = 0.5f; // 0.05..0.95
};

struct AdsrSettings { float attack = 0.005f, decay = 0.3f, sustain = 0.7f, release = 0.3f; };

struct AnalogParams
{
    OscSettings osc1 {};
    OscSettings osc2 { 0, 0.0f, 7.0f, 0.0f, {}, 0.5f };
    bool  sync = false;          // Osc 1 resets Osc 2
    float subLevel = 0.0f;
    int   subOctaves = 1;        // 1 or 2 under Osc 1
    float noiseLevel = 0.0f;
    bool  pinkNoise = false;

    // Poly-Mod (-1..1)
    float pmOsc2ToPitch = 0.0f;  // Osc 2 -> Osc 1 pitch (+-3 octaves at full)
    float pmOsc2ToPw = 0.0f;     // Osc 2 -> Osc 1 pulse width
    float pmOsc2ToCutoff = 0.0f; // Osc 2 -> cutoff (+-4 octaves, audio rate)
    float pmEnvToPitch = 0.0f;   // filter env -> Osc 1 pitch (+-2 octaves)
    float pmEnvToPw = 0.0f;      // filter env -> Osc 1 pulse width

    float cutoffHz = 8000.0f;
    float resonance = 0.1f;
    float drive = 0.0f;
    float keyTrack = 1.0f;       // 0..1 (1 = cutoff follows the keyboard exactly)
    float envAmount = 0.3f;      // -1..1 (+-5 octaves)
    AdsrSettings filterEnv { 0.005f, 0.4f, 0.3f, 0.4f };
    AdsrSettings ampEnv    { 0.003f, 0.2f, 0.8f, 0.3f };
    float velocity = 0.6f;       // velocity sensitivity 0..1
    float drift = 0.3f;          // 0..1 = 0..10 cents
    bool  retrigger = false;     // oscillator phase reset at note-on (else free running)
    float spread = 0.2f;         // stereo spread between voices 0..1
    float gainDb = -6.0f;

    // From the global modulation matrix (whole section).
    float modCutoffSemis = 0.0f;
    float modPw = 0.0f;
    float modOsc2Semis = 0.0f;
};

class AnalogVoice
{
public:
    static constexpr int kSubBlock = 16;

    void prepare (float sampleRate, uint64_t seed) noexcept;
    void start (int note, float velocity, int group, const AnalogParams& p, uint64_t order) noexcept;
    void release() noexcept { if (active && ! released) { released = true; ampEnv.gate (false); filterEnv.gate (false); } }
    void steal() noexcept;
    void kill() noexcept { active = false; note = -1; bodyVoice = -1; }   // silent end (body gone)

    bool isActive() const noexcept   { return active; }
    bool isReleased() const noexcept { return released; }
    bool isFading() const noexcept   { return fading; }
    int  getNote() const noexcept    { return note; }
    int  getGroup() const noexcept   { return group; }
    uint64_t getOrder() const noexcept { return order; }

    void setBend (float semis) noexcept     { bend = semis; }
    void setPressure (float p) noexcept     { pressure = clampf (p, 0.0f, 1.0f); }
    bool sustainHeld = false;

    // Body pairing (ANALOG -> BODY): which MATTER voice this one excites.
    int bodyVoice = -1;
    uint64_t bodyOrder = 0;

    // Renders up to kSubBlock samples, mono, written (not added) into 'out'.
    void render (float* out, int numSamples, const AnalogParams& p, float globalBendSemis) noexcept;
    float getPan() const noexcept { return pan; }

private:
    float sampleRate = 48000.0f;
    CemOscillator osc1, osc2, sub;
    LadderSection ladder;
    Oversampler4x oversampler;
    ModEnvelope ampEnv, filterEnv;
    PinkNoise pink;
    Pcg32 rng { 1 };

    int note = -1, group = 0;
    uint64_t order = 0;
    float velocity = 0.0f, bend = 0.0f, pressure = 0.0f, pan = 0.0f;
    bool active = false, released = false, fading = false;
    float fadeGain = 1.0f, fadeStep = 0.0f;
    float ampPrev = 0.0f, osc2Last = 0.0f, pwSkew = 0.0f;
    float driftA = 0.0f, driftB = 0.0f, driftTargetA = 0.0f, driftTargetB = 0.0f;
    int driftCountdown = 0;
};

class AnalogEngine
{
public:
    static constexpr int kMaxPolyphony = 16;
    static constexpr int kVoiceSlots = kMaxPolyphony + 4;

    void prepare (float sampleRate) noexcept;
    void reset() noexcept;
    void setParams (const AnalogParams& p) noexcept { params = p; }
    const AnalogParams& getParams() const noexcept { return params; }

    // Returns the voice index used (or -1).
    int  noteOn (int note, float velocity, int group = 0) noexcept;
    void noteOff (int note, int group = 0) noexcept;
    void setSustain (bool on) noexcept;
    void setPitchBend (float semitones) noexcept { globalBend = semitones; }
    void setGroupBend (int group, float semitones) noexcept;
    void setPressure (int group, int note, float pressure) noexcept;
    void allNotesOff() noexcept;

    // Adds every unpaired voice into the stereo view.
    void process (StereoView out) noexcept;

    // Renders one paired voice (mono, written into 'out', up to AnalogVoice::kSubBlock samples).
    void renderVoice (int index, float* out, int numSamples) noexcept;
    AnalogVoice& voice (int index) noexcept { return voices[(size_t) index]; }
    void unpairAll() noexcept;

    int activeVoiceCount() const noexcept;

private:
    int findVoice() noexcept;

    std::array<AnalogVoice, kVoiceSlots> voices;
    std::array<float, 16> groupBend {};
    AnalogParams params;
    float sampleRate = 48000.0f, globalBend = 0.0f, gain = 0.5f;
    bool sustain = false;
    uint64_t counter = 0;
    std::array<float, AnalogVoice::kSubBlock> buf {};
};

} // namespace monolith::analog
