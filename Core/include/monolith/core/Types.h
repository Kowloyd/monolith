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
inline float lerpf (float a, float b, float t) noexcept     { return a + (b - a) * t; }
inline float midiNoteToHz (float note) noexcept             { return 440.0f * std::exp2 ((note - 69.0f) / 12.0f); }
inline float dbToGain (float db) noexcept                   { return std::pow (10.0f, db / 20.0f); }

} // namespace monolith
