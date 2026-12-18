// MONOLITH — DSP Core
// Filter library: state-variable 12/24 dB (low, high, band, notch) and a
// four-pole ladder low-pass, with drive and smooth, click-free control.
//
// All filters are zero-delay-feedback (topology-preserving transform), so they
// stay stable and in tune while the cutoff is modulated fast.
#pragma once

#include "Types.h"

#include <algorithm>
#include <cmath>

namespace monolith
{

enum class FilterType : int
{
    Off = 0, LowPass12, LowPass24, HighPass12, HighPass24, BandPass, Notch, Ladder24, Count
};

inline const char* filterTypeName (FilterType t) noexcept
{
    switch (t)
    {
        case FilterType::Off:        return "Off";
        case FilterType::LowPass12:  return "Low Pass 12";
        case FilterType::LowPass24:  return "Low Pass 24";
        case FilterType::HighPass12: return "High Pass 12";
        case FilterType::HighPass24: return "High Pass 24";
        case FilterType::BandPass:   return "Band Pass";
        case FilterType::Notch:      return "Notch";
        case FilterType::Ladder24:   return "Ladder 24";
        case FilterType::Count:      break;
    }
    return "";
}

// One TPT state-variable section; outputs low, band and high at once.
struct SvfSection
{
    float g = 0.0f, k = 1.414f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    float ic1 = 0.0f, ic2 = 0.0f;

    void set (float gIn, float q) noexcept
    {
        g  = gIn;
        k  = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    void reset() noexcept { ic1 = ic2 = 0.0f; }

    // Returns low; band and high through the references.
    float tick (float x, float& band, float& high) noexcept
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        band = v1;
        high = x - k * v1 - v2;
        return v2;
    }
};

// Four-pole ladder (Zavalishin TPT form) with a saturating input stage.
// Resonance near 1.0 self-oscillates (a sine at the cutoff); the saturation keeps it bounded.
struct LadderSection
{
    float G = 0.0f, beta = 1.0f, k = 0.0f;
    float s[4] { 0.0f, 0.0f, 0.0f, 0.0f };

    void set (float g, float resonance) noexcept
    {
        G    = g / (1.0f + g);
        beta = 1.0f / (1.0f + g);
        k    = 4.2f * clampf (resonance, 0.0f, 1.0f);   // just past 4.0: self-oscillation at the top
    }

    void reset() noexcept { s[0] = s[1] = s[2] = s[3] = 0.0f; }

    float tick (float x) noexcept
    {
        const float G2 = G * G, G4 = G2 * G2;
        const float S = beta * (G2 * G * s[0] + G2 * s[1] + G * s[2] + s[3]);
        // Partial pass-band compensation: a ladder loses low end as resonance rises.
        float u = (x * (1.0f + 0.5f * k) - k * S) / (1.0f + k * G4);
        u = std::tanh (u);

        float in = u;
        for (int i = 0; i < 4; ++i)
        {
            const float v = (in - s[i]) * G;
            const float y = v + s[i];
            s[i] = y + v;
            in = y;
        }
        return in;
    }

    // Same filter without the input saturation: exactly linear, so it adds no aliasing.
    // Keep resonance below self-oscillation (k < 4, i.e. resonance < 0.95).
    float tickLinear (float x) noexcept
    {
        const float G2 = G * G, G4 = G2 * G2;
        const float S = beta * (G2 * G * s[0] + G2 * s[1] + G * s[2] + s[3]);
        float in = (x * (1.0f + 0.5f * k) - k * S) / (1.0f + k * G4);
        for (int i = 0; i < 4; ++i)
        {
            const float v = (in - s[i]) * G;
            const float y = v + s[i];
            s[i] = y + v;
            in = y;
        }
        return in;
    }
};

// Stereo filter for one engine. Call setParameters() once per control block
// (any rate), then process() for that block. Cutoff is smoothed in octaves,
// coefficients are refreshed every kSubBlock samples, and changing the type
// fades out and back in over a few milliseconds, so nothing clicks.
class EngineFilter
{
public:
    static constexpr int kSubBlock = 16;

    void prepare (float sampleRate) noexcept
    {
        sr = sampleRate;
        // Smoothing per sub-block: ~8 ms for cutoff/resonance/drive.
        smooth = 1.0f - std::exp (-static_cast<float> (kSubBlock) / (0.008f * sr));
        fadeStep = 1.0f / std::max (1.0f, 0.004f * sr);   // 4 ms fade on type change
        reset();
    }

    void reset() noexcept
    {
        for (int c = 0; c < 2; ++c)
        {
            stage1[c].reset();
            stage2[c].reset();
            ladder[c].reset();
        }
        curOct = tgtOct;
        curRes = tgtRes;
        curDrive = tgtDrive;
        active = pending;
        fade = 1.0f;
        fadingOut = false;
        countdown = 0;
    }

    // cutoffHz is the final cutoff (after key tracking and modulation).
    void setParameters (FilterType type, float cutoffHz, float resonance, float drive) noexcept
    {
        pending  = type;
        tgtOct   = std::log2 (clampf (cutoffHz, 16.0f, 22000.0f));
        tgtRes   = clampf (resonance, 0.0f, 1.0f);
        tgtDrive = clampf (drive, 0.0f, 1.0f);
        if (pending != active && ! fadingOut)
            fadingOut = true;
    }

    // Jump straight to the targets (use after prepare, before the first block).
    void snap() noexcept { reset(); }

    FilterType currentType() const noexcept { return active; }

    void process (float* left, float* right, int numSamples) noexcept
    {
        if (active == FilterType::Off && ! fadingOut && fade >= 1.0f)
        {
            // Fully bypassed: keep the smoothed values on target for when it is switched on.
            curOct = tgtOct;
            curRes = tgtRes;
            curDrive = tgtDrive;
            return;
        }

        for (int i = 0; i < numSamples; ++i)
        {
            if (countdown <= 0)
            {
                updateCoefficients();
                countdown = kSubBlock;
            }
            --countdown;

            // Type change: fade out, switch (clearing the new filter's state), fade in.
            if (fadingOut)
            {
                fade -= fadeStep;
                if (fade <= 0.0f)
                {
                    fade = 0.0f;
                    fadingOut = false;
                    active = pending;
                    for (int c = 0; c < 2; ++c) { stage1[c].reset(); stage2[c].reset(); ladder[c].reset(); }
                    updateCoefficients();
                }
            }
            else if (fade < 1.0f)
            {
                fade = std::min (1.0f, fade + fadeStep);
            }

            const float l = left[i], r = right[i];
            const bool wet = active != FilterType::Off;
            const float fl = wet ? tick (0, l) : l;
            const float fr = wet ? tick (1, r) : r;
            // Off takes part in the fade too, so switching to or from Off is smooth.
            left[i]  = l + (fl - l) * fade;
            right[i] = r + (fr - r) * fade;
        }
    }

private:
    void updateCoefficients() noexcept
    {
        curOct   += (tgtOct - curOct) * smooth;
        curRes   += (tgtRes - curRes) * smooth;
        curDrive += (tgtDrive - curDrive) * smooth;

        const float fc = clampf (std::exp2 (curOct), 16.0f, 0.45f * sr);
        const float g = std::tan (kPi * fc / sr);
        const float shaped = curRes * std::sqrt (curRes);   // more resolution at low settings

        switch (active)
        {
            case FilterType::LowPass12:
            case FilterType::HighPass12:
            case FilterType::BandPass:
                for (auto& s : stage1) s.set (g, 0.707f * std::pow (25.0f / 0.707f, shaped));
                break;
            case FilterType::LowPass24:
            case FilterType::HighPass24:
                // Butterworth pair; resonance raises the second section's Q.
                for (auto& s : stage1) s.set (g, 0.541f);
                for (auto& s : stage2) s.set (g, 1.307f * std::pow (20.0f / 1.307f, shaped));
                break;
            case FilterType::Notch:
                for (auto& s : stage1) s.set (g, 0.5f * std::pow (16.0f, shaped));
                break;
            case FilterType::Ladder24:
                for (auto& s : ladder) s.set (g, curRes);
                break;
            case FilterType::Off:
            case FilterType::Count:
                break;
        }

        driveGain = dbToGain (24.0f * curDrive);
        driveMix  = clampf (4.0f * curDrive, 0.0f, 1.0f);
        driveNorm = 1.0f / std::sqrt (driveGain);
    }

    float tick (int c, float x) noexcept
    {
        if (driveMix > 0.0f)
            x += (std::tanh (driveGain * x) * driveNorm - x) * driveMix;

        float band = 0.0f, high = 0.0f;
        switch (active)
        {
            case FilterType::LowPass12:  return stage1[c].tick (x, band, high);
            case FilterType::HighPass12: stage1[c].tick (x, band, high); return high;
            case FilterType::BandPass:   stage1[c].tick (x, band, high); return stage1[c].k * band;   // unity at the peak
            case FilterType::Notch:      stage1[c].tick (x, band, high); return x - stage1[c].k * band;
            case FilterType::LowPass24:
            {
                const float y = stage1[c].tick (x, band, high);
                return stage2[c].tick (y, band, high);
            }
            case FilterType::HighPass24:
            {
                stage1[c].tick (x, band, high);
                float b2 = 0.0f, h2 = 0.0f;
                stage2[c].tick (high, b2, h2);
                return h2;
            }
            case FilterType::Ladder24:   return ladder[c].tick (x);
            case FilterType::Off:
            case FilterType::Count:      break;
        }
        return x;
    }

    float sr = 48000.0f, smooth = 1.0f, fadeStep = 0.01f;
    FilterType active = FilterType::Off, pending = FilterType::Off;
    float tgtOct = 14.0f, curOct = 14.0f, tgtRes = 0.0f, curRes = 0.0f, tgtDrive = 0.0f, curDrive = 0.0f;
    float driveGain = 1.0f, driveMix = 0.0f, driveNorm = 1.0f;
    float fade = 1.0f;
    bool fadingOut = false;
    int countdown = 0;
    SvfSection stage1[2], stage2[2];
    LadderSection ladder[2];
};

} // namespace monolith
