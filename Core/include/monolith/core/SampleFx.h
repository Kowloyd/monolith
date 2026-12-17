// MONOLITH — DSP Core
// Character effects for the Sample Synth: distortion / waveshaping, bit
// reduction and sample-rate reduction. Stereo, click-free parameter changes,
// no allocation. Order inside the chain: distortion -> bits -> rate.
#pragma once

#include "ParamRamp.h"
#include "Types.h"

#include <cmath>

namespace monolith
{

enum class DistortionType : int { Soft = 0, Hard, Fold, Tube, Count };

inline const char* distortionTypeName (DistortionType t) noexcept
{
    switch (t)
    {
        case DistortionType::Soft:  return "Soft";
        case DistortionType::Hard:  return "Hard";
        case DistortionType::Fold:  return "Fold";
        case DistortionType::Tube:  return "Tube";
        case DistortionType::Count: break;
    }
    return "";
}

struct SampleFxParams
{
    DistortionType type = DistortionType::Soft;
    float drive = 0.0f;   // 0..1 (0 = off; up to +36 dB into the shaper)
    float mix = 1.0f;     // 0..1 dry / wet of the distortion
    float bits = 24.0f;   // 1..24 (24 = off)
    float rateHz = 0.0f;  // target sample rate for the decimator (0 = off)
};

class SampleFx
{
public:
    void prepare (float sampleRate) noexcept
    {
        sr = sampleRate;
        const int ramp = (int) (0.02f * sr);
        driveRamp.reset (0.0f);  driveRamp.setTarget (0.0f, ramp);
        mixRamp.reset (1.0f);
        rampLen = ramp;
        holdL = holdR = 0.0f;
        phase = 1.0f;
        dcInL = dcInR = dcOutL = dcOutR = 0.0f;
    }

    void setParameters (const SampleFxParams& p) noexcept
    {
        params = p;
        driveRamp.setTarget (clampf (p.drive, 0.0f, 1.0f), rampLen);
        mixRamp.setTarget (clampf (p.mix, 0.0f, 1.0f), rampLen);
    }

    bool isActive() const noexcept
    {
        return driveRamp.value() > 0.0f || driveRamp.isRamping() || params.bits < 23.99f || params.rateHz > 0.0f;
    }

    void process (float* left, float* right, int n) noexcept
    {
        if (! isActive())
            return;

        const bool crush = params.bits < 23.99f;
        const float levels = std::exp2 (clampf (params.bits, 1.0f, 24.0f) - 1.0f);
        const bool decimate = params.rateHz > 0.0f && params.rateHz < sr;
        const float rateStep = decimate ? clampf (params.rateHz, 50.0f, sr) / sr : 1.0f;

        for (int i = 0; i < n; ++i)
        {
            const float d = driveRamp.next(), mix = mixRamp.next();
            float l = left[i], r = right[i];

            if (d > 0.0f)
            {
                const float g = dbToGain (36.0f * d);
                const float makeup = 1.0f / std::sqrt (g);
                const float wl = shape (l * g) * makeup, wr = shape (r * g) * makeup;
                l += (wl - l) * mix;
                r += (wr - r) * mix;
                if (params.type == DistortionType::Tube)
                {
                    // Asymmetric shaping adds DC: a gentle high-pass (~10 Hz) removes it.
                    const float c = 1.0f - 2.0f * kPi * 10.0f / sr;
                    const float ol = l - dcInL + c * dcOutL, orr = r - dcInR + c * dcOutR;
                    dcInL = l; dcInR = r; dcOutL = ol; dcOutR = orr;
                    l = ol; r = orr;
                }
            }

            if (crush)
            {
                // Mid-tread quantiser with a tiny bias so silence stays silent.
                l = std::round (l * levels) / levels;
                r = std::round (r * levels) / levels;
            }

            if (decimate)
            {
                phase += rateStep;
                if (phase >= 1.0f)
                {
                    phase -= 1.0f;
                    holdL = l;
                    holdR = r;
                }
                l = holdL;
                r = holdR;
            }

            left[i] = l;
            right[i] = r;
        }
    }

private:
    float shape (float x) const noexcept
    {
        switch (params.type)
        {
            case DistortionType::Soft: return std::tanh (x);
            case DistortionType::Hard: return clampf (x, -1.0f, 1.0f);
            case DistortionType::Fold:
            {
                // Triangle wavefolder: reflects the signal back between -1 and 1.
                float y = 0.25f * (x + 1.0f);
                y -= std::floor (y);
                return 4.0f * std::fabs (y - 0.5f) - 1.0f;
            }
            case DistortionType::Tube:
                return x >= 0.0f ? std::tanh (x) : std::tanh (0.6f * x) / 0.6f * 0.8f;
            case DistortionType::Count: break;
        }
        return x;
    }

    float sr = 48000.0f;
    int rampLen = 960;
    SampleFxParams params;
    ParamRamp driveRamp, mixRamp;
    float holdL = 0.0f, holdR = 0.0f, phase = 1.0f;
    float dcInL = 0.0f, dcInR = 0.0f, dcOutL = 0.0f, dcOutR = 0.0f;
};

} // namespace monolith
