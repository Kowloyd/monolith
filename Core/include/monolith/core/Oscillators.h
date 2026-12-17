// MONOLITH — DSP Core
// Band-limited oscillators and noise sources.
#pragma once

#include "Random.h"
#include "Types.h"

namespace monolith
{

// PolyBLEP correction for a discontinuity at phase 0 (t = phase, dt = increment).
inline float polyBlep (float t, float dt) noexcept
{
    if (t < dt)
    {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt)
    {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

struct SawOsc
{
    float phase = 0.0f;

    float next (float freqHz, float sampleRate) noexcept
    {
        const float dt = clampf (freqHz / sampleRate, 0.0f, 0.45f);
        float v = 2.0f * phase - 1.0f;
        v -= polyBlep (phase, dt);
        phase += dt;
        if (phase >= 1.0f) phase -= 1.0f;
        return v;
    }
};

struct SineOsc
{
    double phase = 0.0;   // double: long sub-bass sweeps must not drift

    float next (float freqHz, float sampleRate) noexcept
    {
        const float v = static_cast<float> (std::sin (2.0 * 3.14159265358979323846 * phase));
        phase += static_cast<double> (freqHz) / static_cast<double> (sampleRate);
        if (phase >= 1.0) phase -= 1.0;
        return v;
    }
};

// Pink noise (Paul Kellet's economy filter on white noise), roughly -3 dB/octave.
struct PinkNoise
{
    float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;

    float next (Pcg32& rng) noexcept
    {
        const float w = rng.nextBipolar();
        b0 = 0.99765f * b0 + w * 0.0990460f;
        b1 = 0.96300f * b1 + w * 0.2965164f;
        b2 = 0.57000f * b2 + w * 1.0526913f;
        return (b0 + b1 + b2 + w * 0.1848f) * 0.25f;
    }
};

// Smooth saturation normalised so that drive changes colour, not level.
inline float driveSaturate (float x, float drive) noexcept
{
    const float k = 1.0f + 6.0f * clampf (drive, 0.0f, 1.0f);
    return std::tanh (x * k) / std::tanh (k);
}

} // namespace monolith
