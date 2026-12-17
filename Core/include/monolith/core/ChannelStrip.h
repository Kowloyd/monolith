// MONOLITH — DSP Core
// Mixer channel for one engine: ON/OFF, volume, pan, stereo width.
// Every change is ramped (~20 ms), so switching an engine off or moving a
// fader never clicks.
#pragma once

#include "ParamRamp.h"
#include "Types.h"

#include <algorithm>

namespace monolith
{

class ChannelStrip
{
public:
    void prepare (float sampleRate) noexcept
    {
        rampSamples = std::max (1, static_cast<int> (0.02f * sampleRate));
        gainRamp.reset (target);
        panRamp.reset (0.0f);
        widthRamp.reset (1.0f);
    }

    // snap = true jumps straight to the values (use right after prepare, so a
    // restored project starts at its saved settings instead of ramping to them).
    void setParameters (bool on, float volumeDb, float pan, float width, bool snap = false) noexcept
    {
        target = on ? dbToGain (clampf (volumeDb, -80.0f, 12.0f)) : 0.0f;
        if (volumeDb <= -79.9f) target = 0.0f;
        const float p = clampf (pan, -1.0f, 1.0f), w = clampf (width, 0.0f, 2.0f);
        if (snap)
        {
            gainRamp.reset (target);
            panRamp.reset (p);
            widthRamp.reset (w);
            return;
        }
        gainRamp.setTarget (target, rampSamples);
        panRamp.setTarget (p, rampSamples);
        widthRamp.setTarget (w, rampSamples);
    }

    // True when the channel is fully off and silent: the engine can skip rendering.
    bool isMuted() const noexcept { return gainRamp.value() <= 0.0f && ! gainRamp.isRamping(); }

    // In place. Width: 0 = mono, 1 = unchanged, 2 = extra wide (mid/side).
    void process (float* left, float* right, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = gainRamp.next();
            const float p = panRamp.next();
            const float w = widthRamp.next();

            const float mid = 0.5f * (left[i] + right[i]);
            const float side = 0.5f * (left[i] - right[i]) * w;
            float l = mid + side, r = mid - side;

            // Balance-style pan: centre leaves both sides at unity.
            const float lGain = p > 0.0f ? 1.0f - p : 1.0f;
            const float rGain = p < 0.0f ? 1.0f + p : 1.0f;
            l *= lGain * g;
            r *= rGain * g;
            left[i] = l;
            right[i] = r;
        }
    }

private:
    ParamRamp gainRamp, panRamp, widthRamp;
    float target = 1.0f;
    int rampSamples = 960;
};

} // namespace monolith
