// MONOLITH — DSP Core
// Bank of decaying complex resonators (one per vibrational mode).
//
// Each mode is a one-pole complex resonator  z[n] = p * z[n-1] + g * x[n],
// p = r * e^{jw}. Its impulse response is g * r^n * sin(n w) (imag part):
// a sinusoid of amplitude g that decays exponentially. Because the state is
// a rotating phasor, changing frequency or decay while the mode rings does
// NOT change its amplitude, so material morphing is click-free.
#pragma once

#include "Types.h"
#include <array>

namespace monolith
{

class ModalBank
{
public:
    static constexpr int kMaxModes = 128;

    void reset() noexcept
    {
        zr.fill (0.0f);
        zi.fill (0.0f);
    }

    void setNumModes (int n) noexcept { numModes = n < 0 ? 0 : (n > kMaxModes ? kMaxModes : n); }
    int  getNumModes() const noexcept { return numModes; }

    // freqHz: mode frequency; decayPerSecond: sigma in e^{-sigma t};
    // gain: amplitude for a unit impulse; panL/panR: output weights.
    void setMode (int i, float freqHz, float decayPerSecond, float gain,
                  float panL, float panR, float sampleRate) noexcept
    {
        const float nyquistGuard = 0.45f * sampleRate;
        if (freqHz <= 0.0f || freqHz >= nyquistGuard)
        {
            cr[(size_t) i] = ci[(size_t) i] = 0.0f;
            g[(size_t) i] = 0.0f;
            gl[(size_t) i] = gr[(size_t) i] = 0.0f;
            return;
        }

        const float w = kTwoPi * freqHz / sampleRate;
        const float r = std::exp (-decayPerSecond / sampleRate);
        cr[(size_t) i] = r * std::cos (w);
        ci[(size_t) i] = r * std::sin (w);
        g[(size_t) i]  = gain;
        gl[(size_t) i] = panL;
        gr[(size_t) i] = panR;
    }

    // Adds the bank's response to the excitation into outL/outR.
    // Returns the peak absolute value written (for silence detection).
    float process (const float* excitation, float* outL, float* outR, int numSamples) noexcept
    {
        float peak = 0.0f;
        const int m = numModes;

        for (int n = 0; n < numSamples; ++n)
        {
            const float x = excitation[n];
            float l = 0.0f, r = 0.0f;

            for (int k = 0; k < m; ++k)
            {
                const float a = zr[(size_t) k], b = zi[(size_t) k];
                // Input enters the real part, output is the imaginary part:
                // impulse response g * r^n * sin(n w), starting at zero.
                const float nr = cr[(size_t) k] * a - ci[(size_t) k] * b + g[(size_t) k] * x;
                const float ni = ci[(size_t) k] * a + cr[(size_t) k] * b;
                zr[(size_t) k] = nr;
                zi[(size_t) k] = ni;
                l += ni * gl[(size_t) k];
                r += ni * gr[(size_t) k];
            }

            outL[n] += l;
            outR[n] += r;
            const float a = std::fabs (l) > std::fabs (r) ? std::fabs (l) : std::fabs (r);
            peak = a > peak ? a : peak;
        }

        flushTinyStates();
        return peak;
    }

private:
    // Keeps decayed states out of the denormal range on every platform.
    void flushTinyStates() noexcept
    {
        for (int k = 0; k < numModes; ++k)
        {
            if (std::fabs (zr[(size_t) k]) < 1.0e-15f) zr[(size_t) k] = 0.0f;
            if (std::fabs (zi[(size_t) k]) < 1.0e-15f) zi[(size_t) k] = 0.0f;
        }
    }

    int numModes = 0;
    std::array<float, kMaxModes> cr {}, ci {}, g {}, gl {}, gr {};
    std::array<float, kMaxModes> zr {}, zi {};
};

} // namespace monolith
