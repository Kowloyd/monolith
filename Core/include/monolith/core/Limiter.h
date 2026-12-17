// MONOLITH — DSP Core
// Look-ahead peak limiter for the master bus.
//
// The signal is delayed by the look-ahead time while the gain computer sees
// the future peak, so gain reduction is already in place when the peak
// arrives: no overshoot, no clipping, no hard distortion. Attack follows the
// look-ahead window; release is exponential. Linked stereo (one gain for L/R)
// keeps the image stable.
#pragma once

#include "Types.h"

#include <algorithm>
#include <vector>

namespace monolith
{

class Limiter
{
public:
    void prepare (float sampleRate, float lookaheadMs = 1.5f)   // allocates
    {
        sr = sampleRate;
        lookahead = std::max (1, static_cast<int> (lookaheadMs * 0.001f * sampleRate));
        delayL.assign ((size_t) lookahead + 1, 0.0f);
        delayR.assign ((size_t) lookahead + 1, 0.0f);
        peakWindow.assign ((size_t) lookahead + 1, 0.0f);
        setCeilingDb (-1.0f);   // below the safety clip's knee, so the clip never colours the sound
        setReleaseMs (120.0f);
        reset();
    }

    void reset() noexcept
    {
        std::fill (delayL.begin(), delayL.end(), 0.0f);
        std::fill (delayR.begin(), delayR.end(), 0.0f);
        std::fill (peakWindow.begin(), peakWindow.end(), 0.0f);
        pos = 0;
        gain = 1.0f;
        lastReduction = 1.0f;
    }

    void setCeilingDb (float db) noexcept { ceiling = dbToGain (clampf (db, -24.0f, 0.0f)); }
    void setReleaseMs (float ms) noexcept { releaseCoeff = std::exp (-1.0f / (clampf (ms, 5.0f, 2000.0f) * 0.001f * sr)); }
    int  latencySamples() const noexcept { return lookahead; }

    // Smallest gain applied in the last block (1 = no reduction), for metering.
    float lastGainReduction() const noexcept { return lastReduction; }

    void process (float* left, float* right, int numSamples) noexcept
    {
        const int size = lookahead + 1;
        float minGain = 1.0f;
        const float attackStep = 1.0f / static_cast<float> (lookahead);

        for (int i = 0; i < numSamples; ++i)
        {
            const float inL = left[i], inR = right[i];
            const float peak = std::max (std::fabs (inL), std::fabs (inR));

            delayL[(size_t) pos] = inL;
            delayR[(size_t) pos] = inR;
            peakWindow[(size_t) pos] = peak;

            // Highest peak within the look-ahead window (window is short: ~70 samples at 48 kHz).
            float windowPeak = 0.0f;
            for (int k = 0; k < size; ++k)
                windowPeak = std::max (windowPeak, peakWindow[(size_t) k]);

            const float target = windowPeak > ceiling ? ceiling / windowPeak : 1.0f;

            if (target < gain)
                gain = std::max (target, gain - attackStep);      // ramp down within the look-ahead
            else
                gain = target + (gain - target) * releaseCoeff;   // smooth recovery

            const int readPos = (pos + 1) % size;                 // oldest sample = delayed by 'lookahead'
            float outL = delayL[(size_t) readPos] * gain;
            float outR = delayR[(size_t) readPos] * gain;

            // Last line of defence against rounding: never exceed the ceiling.
            outL = clampf (outL, -ceiling, ceiling);
            outR = clampf (outR, -ceiling, ceiling);
            left[i] = outL;
            right[i] = outR;

            minGain = std::min (minGain, gain);
            pos = readPos;
        }
        lastReduction = minGain;
    }

private:
    float sr = 48000.0f;
    int   lookahead = 72;
    int   pos = 0;
    std::vector<float> delayL, delayR, peakWindow;
    float ceiling = 0.891f, gain = 1.0f, releaseCoeff = 0.999f, lastReduction = 1.0f;
};

} // namespace monolith
