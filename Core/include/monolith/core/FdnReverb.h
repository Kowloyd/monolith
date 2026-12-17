// MONOLITH — DSP Core
// Cinematic reverb: input diffusion + modulated 8-line feedback delay network.
//
//  * Four series all-pass diffusers smear the input before it enters the
//    network, so transients become a dense wash instead of audible echoes.
//  * Each delay line is read with a slowly moving, fractional offset (sub-ms,
//    different rate per line). This breaks up fixed resonances: the tail no
//    longer "rings" metallically.
//  * Householder feedback matrix (lossless mixing) with per-line gains set from
//    the requested T60 and one-pole damping for natural HF decay. Loop gain is
//    always < 1, so the network is unconditionally stable.
#pragma once

#include "Types.h"

#include <algorithm>
#include <array>
#include <vector>

namespace monolith
{

class FdnReverb
{
public:
    static constexpr int kLines = 8;
    static constexpr int kDiffusers = 4;

    void prepare (float sr)   // allocates; call off the audio thread
    {
        sampleRate = sr;
        static constexpr float lengthsMs[kLines] = { 31.7f, 37.1f, 41.9f, 47.3f, 53.3f, 61.1f, 67.9f, 76.1f };
        static constexpr float rates[kLines]     = { 0.11f, 0.17f, 0.23f, 0.29f, 0.37f, 0.41f, 0.47f, 0.53f };
        for (int i = 0; i < kLines; ++i)
        {
            const float scaled = lengthsMs[i] * 0.001f * sr * 1.4f;
            baseDelay[(size_t) i] = scaled;
            const int size = static_cast<int> (scaled + modDepth (sr) + 4.0f);
            buffer[(size_t) i].assign ((size_t) size, 0.0f);
            writePos[(size_t) i] = 0;
            lfoPhase[(size_t) i] = static_cast<float> (i) / static_cast<float> (kLines);
            lfoInc[(size_t) i] = rates[i] / sr;
        }

        static constexpr float diffMs[kDiffusers] = { 4.7f, 3.6f, 12.7f, 9.3f };
        for (int d = 0; d < kDiffusers; ++d)
        {
            const int len = std::max (2, static_cast<int> (diffMs[d] * 0.001f * sr));
            diffBufL[(size_t) d].assign ((size_t) len, 0.0f);
            diffBufR[(size_t) d].assign ((size_t) len, 0.0f);
            diffPos[(size_t) d] = 0;
        }

        setDecay (3.0f, 0.5f);
        reset();
    }

    void reset() noexcept
    {
        for (int i = 0; i < kLines; ++i)
        {
            std::fill (buffer[(size_t) i].begin(), buffer[(size_t) i].end(), 0.0f);
            damp[(size_t) i] = 0.0f;
        }
        for (int d = 0; d < kDiffusers; ++d)
        {
            std::fill (diffBufL[(size_t) d].begin(), diffBufL[(size_t) d].end(), 0.0f);
            std::fill (diffBufR[(size_t) d].begin(), diffBufR[(size_t) d].end(), 0.0f);
        }
    }

    // t60Seconds: decay time; brightness 0 (dark) .. 1 (bright)
    void setDecay (float t60Seconds, float brightness) noexcept
    {
        const float t60 = clampf (t60Seconds, 0.2f, 20.0f);
        for (int i = 0; i < kLines; ++i)
            gain[(size_t) i] = std::pow (10.0f, -3.0f * baseDelay[(size_t) i] / (t60 * sampleRate));
        const float cutoff = lerpf (1800.0f, 11000.0f, clampf (brightness, 0.0f, 1.0f));
        dampCoeff = std::exp (-kTwoPi * cutoff / sampleRate);
    }

    // Adds the wet signal of (inL, inR) into (outL, outR).
    void process (const float* inL, const float* inR, float* outL, float* outR, int numSamples) noexcept
    {
        std::array<float, kLines> y {};
        const float depth = modDepth (sampleRate);

        for (int n = 0; n < numSamples; ++n)
        {
            // 1. Input diffusion (Schroeder all-passes, g = 0.6).
            float dl = inL[n], dr = inR[n];
            for (int d = 0; d < kDiffusers; ++d)
            {
                auto& bl = diffBufL[(size_t) d];
                auto& br = diffBufR[(size_t) d];
                const int p = diffPos[(size_t) d];
                const float zl = bl[(size_t) p], zr = br[(size_t) p];
                const float vl = dl + 0.6f * zl, vr = dr + 0.6f * zr;
                bl[(size_t) p] = vl;
                br[(size_t) p] = vr;
                dl = zl - 0.6f * vl;
                dr = zr - 0.6f * vr;
                diffPos[(size_t) d] = (p + 1) % static_cast<int> (bl.size());
            }

            // 2. Read every line at a slowly modulated, fractional delay.
            float sum = 0.0f;
            for (int i = 0; i < kLines; ++i)
            {
                auto& buf = buffer[(size_t) i];
                const int size = static_cast<int> (buf.size());

                float& ph = lfoPhase[(size_t) i];
                ph += lfoInc[(size_t) i];
                if (ph >= 1.0f) ph -= 1.0f;
                // Triangle LFO: cheap and smooth enough at sub-Hz rates.
                const float tri = 4.0f * std::fabs (ph - 0.5f) - 1.0f;
                const float delay = baseDelay[(size_t) i] + depth * 0.5f * (tri + 1.0f);

                float readPos = static_cast<float> (writePos[(size_t) i]) - delay;
                while (readPos < 0.0f) readPos += static_cast<float> (size);
                const int i0 = static_cast<int> (readPos);
                const int i1 = (i0 + 1) % size;
                const float frac = readPos - static_cast<float> (i0);
                const float v = buf[(size_t) i0] + (buf[(size_t) i1] - buf[(size_t) i0]) * frac;

                damp[(size_t) i] = v + dampCoeff * (damp[(size_t) i] - v);   // one-pole low-pass
                y[(size_t) i] = damp[(size_t) i] * gain[(size_t) i];
                sum += y[(size_t) i];
            }

            // 3. Householder feedback + diffused input, alternating polarity for stereo.
            const float householder = sum * (2.0f / static_cast<float> (kLines));
            float wetL = 0.0f, wetR = 0.0f;
            for (int i = 0; i < kLines; ++i)
            {
                const bool odd = (i & 1) != 0;
                const float in = (odd ? dr : dl) * 0.5f;
                float fb = y[(size_t) i] - householder + in;
                if (std::fabs (fb) < 1.0e-18f) fb = 0.0f;

                auto& buf = buffer[(size_t) i];
                buf[(size_t) writePos[(size_t) i]] = fb;
                if (++writePos[(size_t) i] >= static_cast<int> (buf.size())) writePos[(size_t) i] = 0;

                if (odd) wetR += y[(size_t) i];
                else     wetL += y[(size_t) i];
            }

            outL[n] += wetL * 0.5f;
            outR[n] += wetR * 0.5f;
        }
    }

private:
    static float modDepth (float sr) noexcept { return 0.0006f * sr; }   // 0.6 ms peak-to-peak

    float sampleRate = 48000.0f;
    std::array<std::vector<float>, kLines> buffer;
    std::array<int, kLines> writePos {};
    std::array<float, kLines> baseDelay {}, gain {}, damp {}, lfoPhase {}, lfoInc {};
    std::array<std::vector<float>, kDiffusers> diffBufL, diffBufR;
    std::array<int, kDiffusers> diffPos {};
    float dampCoeff = 0.5f;
};

} // namespace monolith
