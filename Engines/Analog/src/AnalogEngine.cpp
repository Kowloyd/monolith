#include "monolith/analog/AnalogEngine.h"

#include <algorithm>
#include <cmath>

namespace monolith::analog
{

// ============================================================================
// AnalogVoice
// ============================================================================

void AnalogVoice::prepare (float sr, uint64_t seed) noexcept
{
    sampleRate = sr;
    osc1.setSampleRate (sr);
    osc2.setSampleRate (sr);
    sub.setSampleRate (sr);
    rng.seedWith (seed);
    active = false;
}

void AnalogVoice::start (int newNote, float newVelocity, int newGroup, const AnalogParams& p, uint64_t newOrder) noexcept
{
    note = newNote;
    velocity = clampf (newVelocity, 0.0f, 1.0f);
    group = newGroup;
    order = newOrder;
    bend = 0.0f;
    pressure = 0.0f;
    active = true;
    released = false;
    fading = false;
    sustainHeld = false;
    bodyVoice = -1;
    fadeGain = 1.0f;
    ampPrev = 0.0f;
    osc2Last = 0.0f;

    ampEnv.reset();
    filterEnv.reset();
    ampEnv.gate (true);
    filterEnv.gate (true);
    ladder.reset();
    oversampler.reset();
    pink = {};

    // Phase: reset at note-on, or free running (a random start, as if the oscillator never stopped).
    const float ph1 = p.retrigger ? 0.0f : rng.nextFloat();
    const float ph2 = p.retrigger ? 0.0f : rng.nextFloat();
    const float div = p.subOctaves >= 2 ? 4.0f : 2.0f;
    osc1.reset (ph1);
    osc2.reset (ph2);
    sub.reset (ph1 / div);

    // Analog character: each voice is slightly different.
    pwSkew = 0.004f * rng.nextBipolar();
    pan = (newOrder % 2 == 0) ? 1.0f : -1.0f;
    driftA = driftTargetA = rng.nextBipolar();
    driftB = driftTargetB = rng.nextBipolar();
    driftCountdown = 0;
}

void AnalogVoice::steal() noexcept
{
    if (! active || fading)
        return;
    fading = true;
    fadeStep = 1.0f / (0.005f * sampleRate);
}

void AnalogVoice::render (float* out, int n, const AnalogParams& p, float globalBend) noexcept
{
    if (! active)
    {
        std::fill (out, out + n, 0.0f);
        return;
    }

    // ---- control rate (once per sub-block) ---------------------------------
    const float dt = (float) n / sampleRate;
    const float amp = ampEnv.tick (p.ampEnv.attack, p.ampEnv.decay, p.ampEnv.sustain, p.ampEnv.release, dt);
    const float fenv = filterEnv.tick (p.filterEnv.attack, p.filterEnv.decay, p.filterEnv.sustain, p.filterEnv.release, dt);

    // Drift: a new random target every ~0.4 s, approached slowly (random walk feel).
    driftCountdown -= n;
    if (driftCountdown <= 0)
    {
        driftTargetA = rng.nextBipolar();
        driftTargetB = rng.nextBipolar();
        driftCountdown = (int) (0.4f * sampleRate);
    }
    const float driftCoeff = 1.0f - std::exp (-dt / 0.6f);
    driftA += (driftTargetA - driftA) * driftCoeff;
    driftB += (driftTargetB - driftB) * driftCoeff;
    const float driftCents = 10.0f * clampf (p.drift, 0.0f, 1.0f);

    const float base = (float) note + globalBend + bend;
    const float n1 = base + 12.0f * (float) p.osc1.octave + p.osc1.semitone + (p.osc1.fine + driftCents * driftA) / 100.0f
                   + p.pmEnvToPitch * fenv * 24.0f;
    const float n2 = base + 12.0f * (float) p.osc2.octave + p.osc2.semitone + (p.osc2.fine + driftCents * driftB) / 100.0f
                   + p.modOsc2Semis;
    const float f1 = midiNoteToHz (n1), f2 = midiNoteToHz (n2);
    const float subDiv = p.subOctaves >= 2 ? 0.25f : 0.5f;

    const float pw1 = p.osc1.pulseWidth + pwSkew + p.modPw + p.pmEnvToPw * fenv * 0.45f;
    const float pw2 = p.osc2.pulseWidth + 0.5f * pwSkew + p.modPw;

    const float cutoffSemis = p.keyTrack * ((float) note + bend - 60.0f) + p.envAmount * fenv * 60.0f
                            + pressure * 24.0f + p.modCutoffSemis;
    const float cutoffBase = p.cutoffHz * std::exp2 (cutoffSemis / 12.0f);
    const float nyq = 0.45f * sampleRate;
    const bool audioRateCutoff = std::fabs (p.pmOsc2ToCutoff) > 0.0f;
    const float osRate = 4.0f * sampleRate;   // the ladder runs at 4x
    if (! audioRateCutoff)
        ladder.set (std::tan (kPi * clampf (cutoffBase, 20.0f, nyq) / osRate), p.resonance);

    const float driveGain = dbToGain (24.0f * clampf (p.drive, 0.0f, 1.0f));
    const float driveNorm = 1.0f / std::sqrt (driveGain);
    const float velGain = 1.0f - clampf (p.velocity, 0.0f, 1.0f) * (1.0f - velocity);
    const float ampStep = (amp - ampPrev) / (float) n;
    const CemWaves pulseOnly { false, false, true };
    const bool pmPitch = std::fabs (p.pmOsc2ToPitch) > 0.0f, pmPw = std::fabs (p.pmOsc2ToPw) > 0.0f;

    // ---- audio rate ---------------------------------------------------------
    float a = ampPrev;
    for (int i = 0; i < n; ++i)
    {
        const float f1s = pmPitch ? f1 * std::exp2 (3.0f * p.pmOsc2ToPitch * osc2Last) : f1;
        const float pw1s = pmPw ? pw1 + 0.45f * p.pmOsc2ToPw * osc2Last : pw1;

        float wrap1 = -1.0f, wrap2 = -1.0f, wrapS = -1.0f;
        const float o1 = osc1.process (f1s, p.osc1.waves, pw1s, -1.0f, wrap1);
        const float o2 = osc2.process (f2, p.osc2.waves, pw2, p.sync ? wrap1 : -1.0f, wrap2);
        const float s  = p.subLevel > 0.0f ? sub.process (f1s * subDiv, pulseOnly, 0.5f, -1.0f, wrapS) : 0.0f;
        osc2Last = p.osc2.waves.saw || p.osc2.waves.tri || p.osc2.waves.pulse ? o2 : 0.0f;

        float noise = 0.0f;
        if (p.noiseLevel > 0.0f)
            noise = p.pinkNoise ? 3.0f * pink.next (rng) : rng.nextBipolar();

        const float mix = o1 * p.osc1.level + o2 * p.osc2.level + s * p.subLevel + noise * p.noiseLevel;

        if (audioRateCutoff)
        {
            const float fc = clampf (cutoffBase * std::exp2 (4.0f * p.pmOsc2ToCutoff * o2), 20.0f, nyq);
            ladder.set (std::tan (kPi * fc / osRate), p.resonance);
        }
        // Mixer saturation -> drive -> ladder, 4x oversampled.
        const bool drive = driveGain > 1.001f;
        const float y = oversampler.process (mix, [&] (float u) noexcept
        {
            u = fastTanh (0.6f * u) / 0.6f;   // gentle mixer saturation
            if (drive)
                u = fastTanh (driveGain * u) * driveNorm;
            return ladder.tick (0.7f * u);
        });

        a += ampStep;
        float g = a * velGain;
        if (fading)
        {
            fadeGain -= fadeStep;
            if (fadeGain <= 0.0f) { fadeGain = 0.0f; active = false; }
            g *= fadeGain;
        }
        out[i] = y * g;
    }
    ampPrev = amp;

    if (released && ! ampEnv.isActive())
        active = false;
    if (! active)
    {
        note = -1;
        bodyVoice = -1;
    }
}

// ============================================================================
// AnalogEngine
// ============================================================================

void AnalogEngine::prepare (float sr) noexcept
{
    sampleRate = sr;
    for (size_t i = 0; i < voices.size(); ++i)
        voices[i].prepare (sr, 0x414e414c4f47ULL + 7919ULL * i);   // "ANALOG"
    reset();
}

void AnalogEngine::reset() noexcept
{
    for (auto& v : voices)
        v.prepare (sampleRate, 0x414e414c4f47ULL + 7919ULL * (uint64_t) (&v - voices.data()));
    groupBend.fill (0.0f);
    globalBend = 0.0f;
    sustain = false;
}

int AnalogEngine::findVoice() noexcept
{
    int activeCount = 0;
    for (const auto& v : voices)
        if (v.isActive() && ! v.isFading())
            ++activeCount;

    if (activeCount >= kMaxPolyphony)
    {
        // Steal: the oldest released voice, else the oldest.
        AnalogVoice* victim = nullptr;
        for (auto& v : voices)
            if (v.isActive() && ! v.isFading() && v.isReleased() && (victim == nullptr || v.getOrder() < victim->getOrder()))
                victim = &v;
        if (victim == nullptr)
            for (auto& v : voices)
                if (v.isActive() && ! v.isFading() && (victim == nullptr || v.getOrder() < victim->getOrder()))
                    victim = &v;
        if (victim != nullptr)
            victim->steal();
    }

    for (size_t i = 0; i < voices.size(); ++i)
        if (! voices[i].isActive())
            return (int) i;

    // Every slot busy (fades included): recycle the oldest fading voice.
    int best = -1;
    for (size_t i = 0; i < voices.size(); ++i)
        if (voices[i].isFading() && (best < 0 || voices[i].getOrder() < voices[(size_t) best].getOrder()))
            best = (int) i;
    return best;
}

int AnalogEngine::noteOn (int note, float velocity, int group) noexcept
{
    if (note < 0 || note > 127)
        return -1;
    if (velocity <= 0.0f)
    {
        noteOff (note, group);
        return -1;
    }
    const int index = findVoice();
    if (index < 0)
        return -1;
    auto& v = voices[(size_t) index];
    v.start (note, velocity, group, params, ++counter);
    v.setBend (group > 0 ? groupBend[(size_t) (group & 15)] : 0.0f);
    return index;
}

void AnalogEngine::noteOff (int note, int group) noexcept
{
    for (auto& v : voices)
        if (v.isActive() && ! v.isFading() && ! v.isReleased() && v.getNote() == note && v.getGroup() == group)
        {
            if (sustain) v.sustainHeld = true;
            else         v.release();
        }
}

void AnalogEngine::setSustain (bool on) noexcept
{
    sustain = on;
    if (on)
        return;
    for (auto& v : voices)
        if (v.isActive() && v.sustainHeld)
        {
            v.sustainHeld = false;
            v.release();
        }
}

void AnalogEngine::setGroupBend (int group, float semitones) noexcept
{
    const float s = clampf (semitones, -96.0f, 96.0f);
    groupBend[(size_t) (group & 15)] = s;
    for (auto& v : voices)
        if (v.isActive() && v.getGroup() == group)
            v.setBend (s);
}

void AnalogEngine::setPressure (int group, int note, float pressure) noexcept
{
    for (auto& v : voices)
        if (v.isActive() && ! v.isFading() && v.getGroup() == group && (note < 0 || v.getNote() == note))
            v.setPressure (pressure);
}

void AnalogEngine::allNotesOff() noexcept
{
    for (auto& v : voices)
        v.steal();
    groupBend.fill (0.0f);
}

void AnalogEngine::unpairAll() noexcept
{
    for (auto& v : voices)
        v.bodyVoice = -1;
}

void AnalogEngine::process (StereoView out) noexcept
{
    gain = dbToGain (params.gainDb);
    const float spread = clampf (params.spread, 0.0f, 1.0f) * 0.5f;
    for (auto& v : voices)
    {
        if (! v.isActive() || v.bodyVoice >= 0)
            continue;
        const float pan = v.getPan() * spread;
        const float gl = gain * (pan > 0.0f ? 1.0f - pan : 1.0f);
        const float gr = gain * (pan < 0.0f ? 1.0f + pan : 1.0f);
        for (int pos = 0; pos < out.numSamples && v.isActive(); pos += AnalogVoice::kSubBlock)
        {
            const int n = std::min (AnalogVoice::kSubBlock, out.numSamples - pos);
            v.render (buf.data(), n, params, globalBend);
            for (int i = 0; i < n; ++i)
            {
                out.left[pos + i]  += buf[(size_t) i] * gl;
                out.right[pos + i] += buf[(size_t) i] * gr;
            }
        }
    }
}

void AnalogEngine::renderVoice (int index, float* out, int numSamples) noexcept
{
    auto& v = voices[(size_t) index];
    for (int pos = 0; pos < numSamples; pos += AnalogVoice::kSubBlock)
    {
        const int n = std::min (AnalogVoice::kSubBlock, numSamples - pos);
        v.render (out + pos, n, params, globalBend);
    }
    const float g = dbToGain (params.gainDb);
    for (int i = 0; i < numSamples; ++i)
        out[i] *= g;
}

int AnalogEngine::activeVoiceCount() const noexcept
{
    int c = 0;
    for (const auto& v : voices)
        if (v.isActive() && ! v.isFading())
            ++c;
    return c;
}

} // namespace monolith::analog
