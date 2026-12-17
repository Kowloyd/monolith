// MONOLITH — DSP Core
// Excitation signal for struck bodies.
//
// Contact force: a half-sine pulse whose duration is the contact time
// (hard strikers: ~0.1 ms, soft mallets: several ms). Its spectrum falls off
// above ~1/contactTime, so hardness controls brightness physically.
// Surface noise: a short high-passed noise burst for rough materials.
#pragma once

#include "Random.h"
#include "Types.h"

namespace monolith
{

class ContactExciter
{
public:
    // contactSeconds: pulse length; amplitude: low-mode response amplitude;
    // noiseLevel: 0..1 surface noise; seed: deterministic noise.
    void trigger (float contactSeconds, float amplitude, float noiseLevel, uint64_t seed, float sampleRate) noexcept
    {
        pulseLength = contactSeconds * sampleRate;
        if (pulseLength < 1.0f)
            pulseLength = 1.0f;

        // Normalised so the pulse integrates to 'amplitude' (sum of samples).
        pulseScale = amplitude * kPi / (2.0f * pulseLength);
        pulsePos = 0.0f;

        noiseLength = static_cast<int> (2.0f * pulseLength + 0.003f * sampleRate);
        noisePos = 0;
        noiseDecay = std::exp (-5.0f / static_cast<float> (noiseLength));
        noiseEnv = 1.0f;
        noiseAmp = amplitude * noiseLevel * 0.6f / std::sqrt (static_cast<float> (noiseLength));
        hpState = 0.0f;
        lastNoise = 0.0f;
        rng.seedWith (seed);
        active = true;
    }

    bool isActive() const noexcept { return active; }

    // Overwrites 'out' with the excitation for the next numSamples.
    void render (float* out, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            float v = 0.0f;

            if (pulsePos < pulseLength)
            {
                v += pulseScale * std::sin (kPi * pulsePos / pulseLength);
                pulsePos += 1.0f;
            }

            if (noisePos < noiseLength)
            {
                const float n = rng.nextBipolar();
                hpState = 0.6f * (hpState + n - lastNoise);   // one-pole high-pass
                lastNoise = n;
                v += hpState * noiseAmp * noiseEnv;
                noiseEnv *= noiseDecay;
                ++noisePos;
            }

            out[i] = v;
        }

        if (pulsePos >= pulseLength && noisePos >= noiseLength)
            active = false;
    }

private:
    Pcg32 rng;
    float pulseLength = 1.0f, pulseScale = 0.0f, pulsePos = 1.0e9f;
    int   noiseLength = 0, noisePos = 0;
    float noiseDecay = 0.0f, noiseEnv = 0.0f, noiseAmp = 0.0f;
    float hpState = 0.0f, lastNoise = 0.0f;
    bool  active = false;
};

} // namespace monolith
