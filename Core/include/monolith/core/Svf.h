// MONOLITH — DSP Core
// Topology-preserving-transform state-variable filter (Zavalishin / Simper).
// Stable under fast cutoff modulation, which sweeps and risers rely on.
#pragma once

#include "Types.h"

namespace monolith
{

class Svf
{
public:
    enum class Mode { LowPass, BandPass, HighPass };

    void reset() noexcept { ic1 = ic2 = 0.0f; }

    // q: 0.5 (soft) .. 20 (very resonant)
    void setCoefficients (float cutoffHz, float q, float sampleRate) noexcept
    {
        const float fc = clampf (cutoffHz, 10.0f, 0.49f * sampleRate);
        g  = std::tan (kPi * fc / sampleRate);
        k  = 1.0f / clampf (q, 0.3f, 40.0f);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    float process (float x, Mode mode) noexcept
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;

        switch (mode)
        {
            case Mode::LowPass:  return v2;
            case Mode::BandPass: return v1;
            case Mode::HighPass: return x - k * v1 - v2;
        }
        return v2;
    }

private:
    float g = 0.0f, k = 1.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    float ic1 = 0.0f, ic2 = 0.0f;
};

} // namespace monolith
