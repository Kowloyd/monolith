// MONOLITH — DSP Core
// Platform-independent: no JUCE, no OS headers. Allocation only in prepare().
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace monolith
{

struct ProcessSpec
{
    double sampleRate   = 48000.0;
    int    maxBlockSize = 512;
};

// Non-owning view of a stereo output region. Engines ADD into it.
struct StereoView
{
    float* left  = nullptr;
    float* right = nullptr;
    int    numSamples = 0;
};

constexpr float kPi    = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

inline float clampf (float v, float lo, float hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }

// tanh, about 4x faster than std::tanh: Lambert's continued fraction (7/6), max error 1e-4
// (-80 dB), continuous and monotonic; the input is limited first so nothing overflows.
inline float fastTanh (float x) noexcept
{
    x = x > 7.0f ? 7.0f : (x < -7.0f ? -7.0f : x);
    const float x2 = x * x;
    const float y = x * (135135.0f + x2 * (17325.0f + x2 * (378.0f + x2)))
                  / (135135.0f + x2 * (62370.0f + x2 * (3150.0f + x2 * 28.0f)));
    return y > 1.0f ? 1.0f : (y < -1.0f ? -1.0f : y);
}
inline float lerpf (float a, float b, float t) noexcept     { return a + (b - a) * t; }
inline float midiNoteToHz (float note) noexcept             { return 440.0f * std::exp2 ((note - 69.0f) / 12.0f); }
inline float dbToGain (float db) noexcept                   { return std::pow (10.0f, db / 20.0f); }

} // namespace monolith
