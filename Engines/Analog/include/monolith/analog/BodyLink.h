// MONOLITH — Engine One, ANALOG -> BODY.
//
// Every note starts an analog voice and a MATTER voice and pairs them: the
// analog voice is rendered inside the MATTER engine as the excitation of that
// voice's modal body ("a bow on metal"). DRIVE saturates the tone going into
// the body, DIRECT mixes some of the plain analog tone back in, STRIKE keeps a
// little of the body's own hit at note-on.
//
// The body's level follows the driving tone (see MatterVoice::render), and when
// the analog note ends the body rings out with its own decay.
#pragma once

#include "monolith/analog/AnalogEngine.h"
#include "monolith/matter/MatterEngine.h"

#include <cmath>

namespace monolith::analog
{

class BodyLink final : public matter::ExcitationProvider
{
public:
    BodyLink (AnalogEngine& a, matter::MatterEngine& m) : analog (a), body (m) {}

    float drive = 0.0f;    // 0..1
    float direct = 0.2f;   // 0..1
    float strike = 0.3f;   // 0..1

    void noteOn (int note, float velocity, int group) noexcept
    {
        const int m = body.noteOn (note, velocity, group, strike);
        const int a = analog.noteOn (note, velocity, group);
        if (m >= 0 && a >= 0)
        {
            analog.voice (a).bodyVoice = m;
            analog.voice (a).bodyOrder = body.voiceOrder (m);
        }
    }

    // Renders the bodies (driven by their analog voices) into 'out'.
    void process (StereoView out) noexcept
    {
        directL = out.left;
        directR = out.right;
        body.setExcitationProvider (this);
        body.process (out);
        body.setExcitationProvider (nullptr);
        dropOrphans();
    }

    // A paired analog voice whose body is gone (stolen or silent) ends with it.
    void dropOrphans() noexcept
    {
        for (int i = 0; i < AnalogEngine::kVoiceSlots; ++i)
        {
            auto& v = analog.voice (i);
            if (v.isActive() && v.bodyVoice >= 0
                && (! body.isVoiceActive (v.bodyVoice) || body.voiceOrder (v.bodyVoice) != v.bodyOrder))
                v.kill();
        }
    }

    bool excite (int voiceIndex, uint64_t voiceOrder, float* buffer, int numSamples, int offset) noexcept override
    {
        for (int i = 0; i < AnalogEngine::kVoiceSlots; ++i)
        {
            auto& v = analog.voice (i);
            if (! v.isActive() || v.bodyVoice != voiceIndex || v.bodyOrder != voiceOrder)
                continue;

            analog.renderVoice (i, buffer, numSamples);
            const float d = 0.5f * clampf (direct, 0.0f, 1.0f);
            const float k = 1.0f + 6.0f * clampf (drive, 0.0f, 1.0f);
            for (int s = 0; s < numSamples; ++s)
            {
                directL[offset + s] += buffer[s] * d;
                directR[offset + s] += buffer[s] * d;
                buffer[s] = std::tanh (k * buffer[s]) / std::sqrt (k);   // DRIVE: a rougher bow
            }
            return true;
        }
        return false;
    }

private:
    AnalogEngine& analog;
    matter::MatterEngine& body;
    float* directL = nullptr;
    float* directR = nullptr;
};

} // namespace monolith::analog
