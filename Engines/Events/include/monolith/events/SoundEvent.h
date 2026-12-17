// MONOLITH — Sound Event Generator: data model
//
// A Sound Event is a score, not a recording: up to 16 independent layers, each
// with its own source, timing, volume / pitch / filter curves, pan, reverb send
// and random variation. Generators (IMPACT, BOOM, RISER, ...) are templates that
// fill this model; every layer stays editable.
#pragma once

#include "monolith/core/Curve.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace monolith::events
{

constexpr int kMaxLayers = 16;

enum class LayerKind : int
{
    Off = 0,
    Sine,     // pure sine with pitch curve (sub drops, booms, swells)
    Noise,    // white or pink noise through a swept state-variable filter
    SawStack, // 5 detuned band-limited saws through a swept low-pass (risers, braams)
    Matter    // one physically modelled MATTER strike
};

enum class FilterMode : int { LowPass = 0, BandPass, HighPass };

struct Layer
{
    LayerKind kind = LayerKind::Off;
    char      name[16] = "Layer";   // also the stem name for export

    float startSeconds    = 0.0f;
    float durationSeconds = 1.0f;

    Curve volume;                   // linear gain over the layer's duration
    Curve pitch;                    // semitones relative to baseHz
    Curve cutoff;                   // log2(Hz) — interpolates musically

    float baseHz     = 55.0f;
    float resonance  = 0.7f;        // filter Q
    FilterMode filter = FilterMode::LowPass;
    bool  pinkNoise  = false;
    float drive      = 0.0f;        // 0..1 saturation
    float detuneSemis = 0.12f;      // SawStack spread
    float gain       = 1.0f;
    float pan        = 0.0f;        // -1..1
    float width      = 0.0f;        // 0 mono .. 1 decorrelated stereo
    float reverbSend = 0.0f;

    // MATTER layers
    int   matterMaterial = 1;
    int   matterShape    = 1;
    int   matterNote     = 40;
    float matterHardness = 0.8f;
    float matterDamping  = 1.0f;
};

struct SoundEvent
{
    std::array<Layer, kMaxLayers> layers {};
    int      numLayers   = 0;
    uint64_t seed        = 1;
    float    reverbT60   = 3.0f;
    float    reverbTone  = 0.5f;

    Layer& add (LayerKind kind, const char* name) noexcept
    {
        Layer& l = layers[(size_t) (numLayers < kMaxLayers ? numLayers++ : kMaxLayers - 1)];
        l = Layer {};
        l.kind = kind;
        int i = 0;
        for (; name[i] != '\0' && i < 15; ++i)
            l.name[i] = name[i];
        l.name[i] = '\0';
        return l;
    }

    float endSeconds() const noexcept
    {
        float e = 0.0f;
        for (int i = 0; i < numLayers; ++i)
            if (layers[(size_t) i].kind != LayerKind::Off)
                e = std::max (e, layers[(size_t) i].startSeconds + layers[(size_t) i].durationSeconds);
        return e;
    }
};

inline float hzToLog2 (float hz) noexcept { return std::log2 (hz); }

// Cutoff curve helper: points given in Hz, stored as log2(Hz).
inline Curve cutoffCurve (std::initializer_list<CurvePoint> hzPoints) noexcept
{
    Curve c;
    std::array<CurvePoint, Curve::kMaxPoints> tmp {};
    int n = 0;
    for (const auto& p : hzPoints)
        if (n < Curve::kMaxPoints)
            tmp[(size_t) n++] = { p.time, hzToLog2 (p.value), p.shape };

    switch (n)
    {
        case 1:  c.set ({ tmp[0] }); break;
        case 2:  c.set ({ tmp[0], tmp[1] }); break;
        case 3:  c.set ({ tmp[0], tmp[1], tmp[2] }); break;
        case 4:  c.set ({ tmp[0], tmp[1], tmp[2], tmp[3] }); break;
        case 5:  c.set ({ tmp[0], tmp[1], tmp[2], tmp[3], tmp[4] }); break;
        case 6:  c.set ({ tmp[0], tmp[1], tmp[2], tmp[3], tmp[4], tmp[5] }); break;
        case 7:  c.set ({ tmp[0], tmp[1], tmp[2], tmp[3], tmp[4], tmp[5], tmp[6] }); break;
        default: c.set ({ tmp[0], tmp[1], tmp[2], tmp[3], tmp[4], tmp[5], tmp[6], tmp[7] }); break;
    }
    return c;
}

} // namespace monolith::events
