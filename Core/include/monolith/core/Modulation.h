// MONOLITH — DSP Core
// Modulation: two LFOs, a modulation envelope, performance sources and an
// 8-slot matrix. Runs at control rate (one tick per control block, e.g. every
// 16 samples), which is fast enough for audible LFOs up to ~40 Hz and costs
// almost nothing.
#pragma once

#include "Random.h"
#include "Types.h"

#include <array>
#include <cmath>

namespace monolith
{

// ---------------------------------------------------------------------------
// Sources and destinations. Order is part of the saved state: append only.
// ---------------------------------------------------------------------------

enum class ModSource : int
{
    None = 0, Lfo1, Lfo2, ModEnv, Velocity, Note, ModWheel, Aftertouch, Expression, RandomPerNote,
    Timbre,   // CC74 (MPE timbre / slide)
    Count
};

enum class ModDest : int
{
    None = 0,
    E1Cutoff, E1Resonance, E1Drive,         // Engine One filter
    E1Morph, E1Damping, E1Size, E1Position, // Engine One body
    E1Volume, E1Pan,                        // Engine One channel
    EventsVolume,
    Lfo1Rate, Lfo2Rate,
    E1SpecShift, E1SpecBlur,                // spectral modules
    EventsSpecShift, EventsSpecBlur,
    E1AnCutoff, E1AnPw, E1AnOsc2Pitch,      // Engine One analog section
    SsCutoff, SsPitch, SsStart, SsVolume,   // Sample Synth
    SsMorph, SsSpeed,                       // Sample Synth TRANSFORM (append only)
    SawDetune, SawMix, SawCutoff, SawPitch, SawVolume,   // SuperSaw
    SawWidth, SawDensity, SawPan, SawRandom, SawSpread,  // SuperSaw (Phase 6b)
    Count
};

inline const char* modSourceName (ModSource s) noexcept
{
    switch (s)
    {
        case ModSource::None:          return "-";
        case ModSource::Lfo1:          return "LFO 1";
        case ModSource::Lfo2:          return "LFO 2";
        case ModSource::ModEnv:        return "Mod Env";
        case ModSource::Velocity:      return "Velocity";
        case ModSource::Note:          return "Note";
        case ModSource::ModWheel:      return "Mod Wheel";
        case ModSource::Aftertouch:    return "Aftertouch";
        case ModSource::Expression:    return "Expression";
        case ModSource::RandomPerNote: return "Random";
        case ModSource::Timbre:        return "Timbre (CC74)";
        case ModSource::Count:         break;
    }
    return "";
}

inline const char* modDestName (ModDest d) noexcept
{
    switch (d)
    {
        case ModDest::None:         return "-";
        case ModDest::E1Cutoff:     return "E1 Cutoff";
        case ModDest::E1Resonance:  return "E1 Resonance";
        case ModDest::E1Drive:      return "E1 Drive";
        case ModDest::E1Morph:      return "E1 Morph";
        case ModDest::E1Damping:    return "E1 Damping";
        case ModDest::E1Size:       return "E1 Size";
        case ModDest::E1Position:   return "E1 Position";
        case ModDest::E1Volume:     return "E1 Volume";
        case ModDest::E1Pan:        return "E1 Pan";
        case ModDest::EventsVolume: return "Events Volume";
        case ModDest::Lfo1Rate:     return "LFO 1 Rate";
        case ModDest::Lfo2Rate:     return "LFO 2 Rate";
        case ModDest::E1SpecShift:  return "E1 Spec Shift";
        case ModDest::E1SpecBlur:   return "E1 Spec Blur";
        case ModDest::EventsSpecShift: return "Events Spec Shift";
        case ModDest::EventsSpecBlur:  return "Events Spec Blur";
        case ModDest::E1AnCutoff:   return "E1 Analog Cutoff";
        case ModDest::E1AnPw:       return "E1 Analog PW";
        case ModDest::E1AnOsc2Pitch: return "E1 Osc 2 Pitch";
        case ModDest::SsCutoff:     return "Sample Cutoff";
        case ModDest::SsPitch:      return "Sample Pitch";
        case ModDest::SsStart:      return "Sample Start / Position";
        case ModDest::SsVolume:     return "Sample Volume";
        case ModDest::SsMorph:      return "Sample Morph";
        case ModDest::SsSpeed:      return "Sample Stretch Speed";
        case ModDest::SawDetune:    return "Saw Detune";
        case ModDest::SawMix:       return "Saw Mix";
        case ModDest::SawCutoff:    return "Saw Cutoff";
        case ModDest::SawPitch:     return "Saw Pitch";
        case ModDest::SawVolume:    return "Saw Volume";
        case ModDest::SawWidth:     return "Saw Width";
        case ModDest::SawDensity:   return "Saw Density";
        case ModDest::SawPan:       return "Saw Pan";
        case ModDest::SawRandom:    return "Saw Random / Phase";
        case ModDest::SawSpread:    return "Saw Spread";
        case ModDest::Count:        break;
    }
    return "";
}

// How far a full-scale (amount 1, source 1) modulation moves each destination.
// Cutoff and size in semitones, volume in dB, rates in octaves, the rest in units.
inline float modDestRange (ModDest d) noexcept
{
    switch (d)
    {
        case ModDest::E1Cutoff:
        case ModDest::E1AnCutoff:   return 60.0f;   // +-5 octaves
        case ModDest::E1AnOsc2Pitch:
        case ModDest::SsPitch:      return 24.0f;  // semitones
        case ModDest::SsCutoff:     return 60.0f;  // +-5 octaves
        case ModDest::SsVolume:     return 24.0f;  // dB
        case ModDest::SsStart:      return 1.0f;   // whole sample
        case ModDest::SsMorph:      return 1.0f;   // A to B
        case ModDest::SsSpeed:      return 2.0f;   // octaves of speed
        case ModDest::SawDetune:
        case ModDest::SawMix:       return 1.0f;   // whole range
        case ModDest::SawCutoff:    return 60.0f;  // +-5 octaves
        case ModDest::SawPitch:     return 24.0f;  // semitones
        case ModDest::SawVolume:    return 24.0f;  // dB
        case ModDest::SawWidth:
        case ModDest::SawPan:
        case ModDest::SawRandom:
        case ModDest::SawSpread:    return 1.0f;   // whole range
        case ModDest::SawDensity:   return 15.0f;  // saws
        case ModDest::E1AnPw:       return 0.45f;   // pulse width
        case ModDest::E1Size:       return 24.0f;   // +-2 octaves of pitch
        case ModDest::E1SpecShift:
        case ModDest::EventsSpecShift: return 24.0f; // semitones
        case ModDest::E1Volume:
        case ModDest::EventsVolume: return 24.0f;   // dB
        case ModDest::E1Damping:    return 2.0f;    // octaves of decay time
        case ModDest::Lfo1Rate:
        case ModDest::Lfo2Rate:     return 4.0f;    // octaves
        case ModDest::E1Resonance:
        case ModDest::E1Drive:
        case ModDest::E1Morph:
        case ModDest::E1Position:
        case ModDest::E1Pan:
        case ModDest::E1SpecBlur:
        case ModDest::EventsSpecBlur: return 1.0f;
        case ModDest::None:
        case ModDest::Count:        break;
    }
    return 0.0f;
}

// ---------------------------------------------------------------------------
// LFO: bipolar output -1..1.
// ---------------------------------------------------------------------------

enum class LfoShape : int { Sine = 0, Triangle, SawUp, SawDown, Square, SampleHold, SmoothRandom, Count };

inline const char* lfoShapeName (LfoShape s) noexcept
{
    switch (s)
    {
        case LfoShape::Sine:         return "Sine";
        case LfoShape::Triangle:     return "Triangle";
        case LfoShape::SawUp:        return "Saw Up";
        case LfoShape::SawDown:      return "Saw Down";
        case LfoShape::Square:       return "Square";
        case LfoShape::SampleHold:   return "Sample & Hold";
        case LfoShape::SmoothRandom: return "Smooth Random";
        case LfoShape::Count:        break;
    }
    return "";
}

class Lfo
{
public:
    explicit Lfo (std::uint64_t seed = 1) : rng (seed) {}

    void reset (float startPhase = 0.0f) noexcept
    {
        phase = startPhase;
        held = next = rng.nextBipolar();
        out = 0.0f;
    }

    // dt in seconds (control block length). Returns the new output.
    float tick (LfoShape shape, float rateHz, float dt) noexcept
    {
        phase += clampf (rateHz, 0.0f, 200.0f) * dt;
        bool wrapped = false;
        while (phase >= 1.0f) { phase -= 1.0f; wrapped = true; }
        if (wrapped)
        {
            held = next;
            next = rng.nextBipolar();
        }

        switch (shape)
        {
            case LfoShape::Sine:         out = std::sin (2.0f * kPi * phase); break;
            case LfoShape::Triangle:     out = 1.0f - 4.0f * std::fabs (phase - 0.5f); break;
            case LfoShape::SawUp:        out = 2.0f * phase - 1.0f; break;
            case LfoShape::SawDown:      out = 1.0f - 2.0f * phase; break;
            case LfoShape::Square:       out = phase < 0.5f ? 1.0f : -1.0f; break;
            case LfoShape::SampleHold:   out = held; break;
            case LfoShape::SmoothRandom:
            {
                const float t = phase * phase * (3.0f - 2.0f * phase);   // smoothstep between random points
                out = held + (next - held) * t;
                break;
            }
            case LfoShape::Count:        break;
        }
        return out;
    }

    float value() const noexcept { return out; }

private:
    Pcg32 rng;
    float phase = 0.0f, held = 0.0f, next = 0.0f, out = 0.0f;
};

// ---------------------------------------------------------------------------
// Modulation envelope (ADSR), 0..1. Attack is linear; decay and release are
// exponential, like an analog envelope. Re-gating starts the attack from the
// current level, so fast repeated notes never jump.
// ---------------------------------------------------------------------------

class ModEnvelope
{
public:
    void reset() noexcept { stage = Stage::Idle; level = 0.0f; }

    void gate (bool on) noexcept
    {
        if (on) stage = Stage::Attack;
        else if (stage != Stage::Idle) stage = Stage::Release;
    }

    float tick (float attackS, float decayS, float sustain, float releaseS, float dt) noexcept
    {
        sustain = clampf (sustain, 0.0f, 1.0f);
        switch (stage)
        {
            case Stage::Idle: level = 0.0f; break;
            case Stage::Attack:
                if (attackS <= 0.0f) { level = 1.0f; stage = Stage::Decay; break; }   // instant (sample playback)
                level += dt / std::max (attackS, 0.0005f);
                if (level >= 1.0f) { level = 1.0f; stage = Stage::Decay; }
                break;
            case Stage::Decay:
                // Time constant chosen so 'decayS' reaches ~1 % of the distance.
                level = sustain + (level - sustain) * std::exp (-4.6f * dt / std::max (decayS, 0.0005f));
                break;
            case Stage::Release:
                level *= std::exp (-4.6f * dt / std::max (releaseS, 0.0005f));
                if (level < 1.0e-4f) { level = 0.0f; stage = Stage::Idle; }
                break;
        }
        return level;
    }

    float value() const noexcept { return level; }
    bool isActive() const noexcept { return stage != Stage::Idle; }

private:
    enum class Stage { Idle, Attack, Decay, Release };
    Stage stage = Stage::Idle;
    float level = 0.0f;
};

// ---------------------------------------------------------------------------
// Matrix
// ---------------------------------------------------------------------------

struct ModSlot
{
    ModSource source = ModSource::None;
    ModDest   dest   = ModDest::None;
    float     amount = 0.0f;   // -1..1
};

class ModMatrix
{
public:
    static constexpr int kNumSlots = 8;
    static constexpr int kNumSources = static_cast<int> (ModSource::Count);
    static constexpr int kNumDests = static_cast<int> (ModDest::Count);

    std::array<ModSlot, kNumSlots> slots {};
    std::array<float, kNumSources> sources {};   // current source values

    // Sums every slot into per-destination offsets, already scaled to the
    // destination's units (see modDestRange).
    void compute() noexcept
    {
        offsets.fill (0.0f);
        sources[0] = 0.0f;
        for (const auto& s : slots)
        {
            const int src = static_cast<int> (s.source), dst = static_cast<int> (s.dest);
            if (src <= 0 || dst <= 0 || src >= kNumSources || dst >= kNumDests)
                continue;
            offsets[(size_t) dst] += sources[(size_t) src] * clampf (s.amount, -1.0f, 1.0f)
                                     * modDestRange (s.dest);
        }
    }

    float offset (ModDest d) const noexcept { return offsets[(size_t) d]; }
    bool targets (ModDest d) const noexcept
    {
        for (const auto& s : slots)
            if (s.dest == d && s.source != ModSource::None && std::fabs (s.amount) > 0.0f)
                return true;
        return false;
    }

private:
    std::array<float, kNumDests> offsets {};
};

} // namespace monolith
