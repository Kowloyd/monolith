// MONOLITH — DSP Core
// Output safety stage, last line of defence behind the master limiter:
// transparent below -1 dBFS, smooth saturation above, hard ceiling at +/-1.
#pragma once

#include <cmath>

namespace monolith
{

inline float safetyClip (float x) noexcept
{
    constexpr float knee = 0.891f;   // -1 dBFS
    const float ax = std::fabs (x);
    if (ax <= knee)
        return x;

    // Map (knee, inf) smoothly onto (knee, 1) with continuous slope at the knee.
    const float over = (ax - knee) / (1.0f - knee);
    const float shaped = knee + (1.0f - knee) * std::tanh (over);
    return x < 0.0f ? -shaped : shaped;
}

inline void safetyClip (float* data, int numSamples) noexcept
{
    for (int i = 0; i < numSamples; ++i)
        data[i] = safetyClip (data[i]);
}

} // namespace monolith
