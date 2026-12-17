#include "monolith/events/Generators.h"
#include "monolith/core/Random.h"
#include "monolith/core/Types.h"

#include <cmath>

namespace monolith::events
{

const char* generatorName (GeneratorId id) noexcept
{
    switch (id)
    {
        case GeneratorId::Impact: return "Impact";
        case GeneratorId::Boom:   return "Boom / Sub Drop";
        case GeneratorId::Riser:  return "Riser";
        default:                  return "?";
    }
}

namespace
{
struct Variation
{
    Pcg32 rng;
    float amount;
    // Random deviation in [-range, range] scaled by the variation macro.
    float operator() (float range) noexcept { return rng.nextBipolar() * range * amount; }
};

// --------------------------------------------------------------------------
// IMPACT: physical hit + sub thump + debris + transient click + noise tail
// --------------------------------------------------------------------------
void buildImpact (const GeneratorMacros& m, Variation& v, SoundEvent& e) noexcept
{
    const float L = clampf (m.lengthSeconds, 0.3f, 12.0f);
    const float tf = std::exp2 (m.tuneSemis / 12.0f);
    const float I = m.intensity, B = m.tone, R = m.tail;

    {
        Layer& l = e.add (LayerKind::Matter, "Hit");
        l.durationSeconds = L + 1.0f;
        l.matterMaterial = m.material;
        l.matterShape = 1;   // plate
        l.matterNote = static_cast<int> (std::lround (38.0f + m.tuneSemis + v (3.0f)));
        l.matterHardness = clampf (0.55f + 0.45f * B + v (0.1f), 0.0f, 1.0f);
        l.matterDamping = clampf (2.5f / L, 0.4f, 4.0f);
        l.volume = Curve::constant (1.0f);
        l.gain = 1.6f;
        l.pan = v (0.25f);
        l.reverbSend = 0.1f + 0.35f * R;
    }
    {
        Layer& l = e.add (LayerKind::Sine, "Sub");
        l.baseHz = 50.0f * tf * (1.0f + v (0.08f));
        l.durationSeconds = L * 0.7f;
        l.pitch = Curve { { 0.0f, 14.0f, 0.0f }, { 0.06f, 3.0f, -1.0f }, { 1.0f, -4.0f, -0.5f } };
        l.volume = Curve { { 0.0f, 0.0f, 0.0f }, { 0.006f, 1.0f, 0.0f }, { 0.3f, 0.5f, -1.0f }, { 1.0f, 0.0f, -1.5f } };
        l.drive = 0.25f + 0.5f * I;
        l.gain = 0.35f + 0.35f * I;
        l.reverbSend = 0.1f;
    }
    {
        Layer& l = e.add (LayerKind::Noise, "Debris");
        l.pinkNoise = true;
        l.filter = FilterMode::BandPass;
        l.resonance = 1.2f;
        l.startSeconds = 0.004f + std::fabs (v (0.01f));
        l.durationSeconds = 0.6f + 0.25f * L;
        l.cutoff = cutoffCurve ({ { 0.0f, 1800.0f + 5000.0f * B, 0.0f }, { 0.25f, 600.0f, -1.0f }, { 1.0f, 200.0f, -1.0f } });
        l.volume = Curve { { 0.0f, 0.0f, 0.0f }, { 0.01f, 1.0f, 0.0f }, { 0.2f, 0.35f, -1.0f }, { 1.0f, 0.0f, -1.0f } };
        l.gain = 0.6f + 0.6f * B;
        l.width = 0.9f;
        l.reverbSend = 0.5f;
    }
    {
        Layer& l = e.add (LayerKind::Noise, "Click");
        l.filter = FilterMode::HighPass;
        l.resonance = 0.7f;
        l.durationSeconds = 0.015f;
        l.cutoff = cutoffCurve ({ { 0.0f, 2500.0f, 0.0f }, { 1.0f, 2500.0f, 0.0f } });
        l.volume = Curve { { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, -2.0f } };
        l.gain = 0.4f + 0.6f * B;
        l.width = 0.3f;
    }
    {
        Layer& l = e.add (LayerKind::Noise, "Tail");
        l.pinkNoise = true;
        l.filter = FilterMode::LowPass;
        l.startSeconds = 0.02f;
        l.durationSeconds = L;
        l.cutoff = cutoffCurve ({ { 0.0f, 1500.0f, 0.0f }, { 1.0f, 120.0f, -1.0f } });
        l.volume = Curve { { 0.0f, 0.0f, 0.0f }, { 0.08f, 0.35f, -1.0f }, { 1.0f, 0.0f, -1.0f } };
        l.gain = 0.05f + 0.3f * R;
        l.width = 1.0f;
        l.reverbSend = 0.9f;
    }
    e.reverbT60 = 1.5f + 5.0f * R;
    e.reverbTone = 0.3f + 0.5f * B;
}

// --------------------------------------------------------------------------
// BOOM / SUB DROP: falling sine body + harmonic + rumble + crack
// --------------------------------------------------------------------------
void buildBoom (const GeneratorMacros& m, Variation& v, SoundEvent& e) noexcept
{
    const float L = clampf (m.lengthSeconds, 0.3f, 12.0f);
    const float tf = std::exp2 (m.tuneSemis / 12.0f);
    const float I = m.intensity, B = m.tone, R = m.tail;
    const float base = 32.0f * tf * (1.0f + v (0.06f));
    const Curve drop { { 0.0f, 20.0f, 0.0f }, { 0.05f, 6.0f, -1.0f }, { 1.0f, 0.0f, -1.0f } };

    {
        Layer& l = e.add (LayerKind::Sine, "Sub");
        l.baseHz = base;
        l.durationSeconds = L;
        l.pitch = drop;
        l.volume = Curve { { 0.0f, 0.0f, 0.0f }, { 0.004f, 1.0f, 0.0f }, { 0.4f, 0.6f, -1.0f }, { 1.0f, 0.0f, -1.0f } };
        l.drive = 0.4f + 0.5f * I;
        l.gain = 0.9f;
        l.reverbSend = 0.08f;
    }
    {
        Layer& l = e.add (LayerKind::Sine, "Harmonic");
        l.baseHz = base * 2.0f;
        l.durationSeconds = 0.45f * L;
        l.pitch = drop;
        l.volume = Curve { { 0.0f, 0.0f, 0.0f }, { 0.004f, 1.0f, 0.0f }, { 1.0f, 0.0f, -2.0f } };
        l.drive = 0.6f;
        l.gain = 0.25f + 0.3f * B;
        l.reverbSend = 0.15f;
    }
    {
        Layer& l = e.add (LayerKind::Noise, "Rumble");
        l.pinkNoise = true;
        l.filter = FilterMode::LowPass;
        l.resonance = 0.8f;
        l.durationSeconds = L;
        l.cutoff = cutoffCurve ({ { 0.0f, 260.0f, 0.0f }, { 1.0f, 70.0f, -1.0f } });
        l.volume = Curve { { 0.0f, 0.0f, 0.0f }, { 0.02f, 1.0f, 0.0f }, { 1.0f, 0.0f, -1.0f } };
        l.gain = 0.1f + 0.35f * I;
        l.width = 0.8f;
        l.reverbSend = 0.4f;
    }
    {
        Layer& l = e.add (LayerKind::Noise, "Crack");
        l.filter = FilterMode::BandPass;
        l.resonance = 0.9f;
        l.durationSeconds = 0.12f;
        l.cutoff = cutoffCurve ({ { 0.0f, 1200.0f + 2500.0f * B + v (300.0f), 0.0f }, { 1.0f, 600.0f, -1.0f } });
        l.volume = Curve { { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, -2.0f } };
        l.gain = 0.15f + 0.35f * B;
        l.width = 0.5f;
        l.reverbSend = 0.5f;
    }
    e.reverbT60 = 2.0f + 5.0f * R;
    e.reverbTone = 0.25f + 0.4f * B;
}

// --------------------------------------------------------------------------
// RISER: swept noise + rising saw stacks + sub swell, hard stop at the peak
// --------------------------------------------------------------------------
void buildRiser (const GeneratorMacros& m, Variation& v, SoundEvent& e) noexcept
{
    const float L = clampf (m.lengthSeconds, 0.5f, 12.0f);
    const float tf = std::exp2 (m.tuneSemis / 12.0f);
    const float I = m.intensity, B = m.tone, R = m.tail;
    const float rise = 12.0f + v (2.0f);
    const Curve swell { { 0.0f, 0.0f, 0.0f }, { 0.9f, 0.8f, 1.2f }, { 0.985f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } };
    const Curve climb { { 0.0f, 0.0f, 0.0f }, { 1.0f, rise, 1.3f } };

    {
        Layer& l = e.add (LayerKind::Noise, "Air");
        l.filter = FilterMode::BandPass;
        l.resonance = 1.3f;
        l.durationSeconds = L;
        l.cutoff = cutoffCurve ({ { 0.0f, 300.0f, 0.0f }, { 1.0f, 5000.0f + 7000.0f * B, 1.5f } });
        l.volume = swell;
        l.gain = 0.75f;
        l.width = 1.0f;
        l.reverbSend = 0.6f;
    }
    {
        Layer& l = e.add (LayerKind::SawStack, "Tone");
        l.baseHz = 110.0f * tf;
        l.durationSeconds = L;
        l.pitch = climb;
        l.cutoff = cutoffCurve ({ { 0.0f, 250.0f, 0.0f }, { 1.0f, 3500.0f + 6000.0f * B, 1.4f } });
        l.resonance = 0.9f;
        l.volume = swell;
        l.detuneSemis = 0.15f;
        l.gain = 0.35f + 0.3f * B;
        l.width = 0.9f;
        l.reverbSend = 0.5f;
    }
    {
        Layer& l = e.add (LayerKind::SawStack, "Tone High");
        l.baseHz = 220.0f * tf;
        l.durationSeconds = L;
        l.pitch = climb;
        l.cutoff = cutoffCurve ({ { 0.0f, 400.0f, 0.0f }, { 1.0f, 6000.0f + 6000.0f * B, 1.4f } });
        l.resonance = 0.8f;
        l.volume = swell;
        l.detuneSemis = 0.2f;
        l.gain = 0.2f + 0.16f * B;
        l.width = 1.0f;
        l.reverbSend = 0.6f;
    }
    {
        Layer& l = e.add (LayerKind::Sine, "Sub Swell");
        l.baseHz = 55.0f * tf;
        l.durationSeconds = L;
        l.pitch = climb;
        l.volume = Curve { { 0.0f, 0.0f, 0.0f }, { 0.95f, 1.0f, 1.5f }, { 1.0f, 0.0f, 0.0f } };
        l.drive = 0.3f;
        l.gain = 0.35f * I;
    }
    e.reverbT60 = 2.0f + 4.0f * R;
    e.reverbTone = 0.6f;
}
} // namespace

void buildEvent (GeneratorId id, const GeneratorMacros& m, uint64_t seed, SoundEvent& out) noexcept
{
    out = SoundEvent {};
    out.seed = seed;
    Variation v { Pcg32 (seed, 0x5851f42d4c957f2dULL), clampf (m.variation, 0.0f, 1.0f) };

    switch (id)
    {
        case GeneratorId::Boom:  buildBoom (m, v, out);   break;
        case GeneratorId::Riser: buildRiser (m, v, out);  break;
        case GeneratorId::Impact:
        default:                 buildImpact (m, v, out); break;
    }
}

} // namespace monolith::events
