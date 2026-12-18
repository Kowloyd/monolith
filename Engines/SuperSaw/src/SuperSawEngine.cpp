#include "monolith/supersaw/SuperSawEngine.h"

#include <algorithm>
#include <cmath>

namespace monolith::supersaw
{

const char* voiceModeName (VoiceMode m) noexcept
{
    switch (m)
    {
        case VoiceMode::Poly:   return "Poly";
        case VoiceMode::Mono:   return "Mono";
        case VoiceMode::Legato: return "Legato";
        case VoiceMode::Count:  break;
    }
    return "";
}

// ============================================================================
// Layout
// ============================================================================

float detuneCents (float detune) noexcept
{
    const float x = clampf (detune, 0.0f, 1.0f);
    return 100.0f * (0.02f * x + 0.98f * x * x);   // fine steps at small settings
}

SawLayout makeLayout (int unison, float detune, float mix, float stereo) noexcept
{
    // Small fixed irregularities: the saws never drift back into phase all at once.
    static constexpr float kIrregular[SawLayout::kMaxSaws] = { 0.0f, 0.061f, -0.047f, 0.083f, -0.029f, 0.037f, -0.071f, 0.052f, -0.013f };

    SawLayout l;
    l.count = std::clamp (unison, 1, SawLayout::kMaxSaws);
    const int n = l.count;
    const float outer = detuneCents (detune);
    const float m = clampf (mix, 0.0f, 1.0f);
    const float centreGain = 1.0f - 0.45f * m;
    const float sideGain = 0.03f + 0.97f * std::pow (m, 0.8f);
    const float width = clampf (stereo, 0.0f, 1.0f);

    // Positions -1..1. Index 0 is the centre; then pairs outward: (1, 2), (3, 4), ...
    // With an even count the innermost pair counts as the centre.
    float energy = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        float pos = 0.0f;
        int pair = 0;   // 0 = centre, 1 = innermost pair, ...
        if (n % 2 == 1)
        {
            pair = (i + 1) / 2;
            const float sign = (i % 2 == 1) ? 1.0f : -1.0f;
            pos = i == 0 ? 0.0f : sign * (float) pair / (float) ((n - 1) / 2);
        }
        else
        {
            pair = i / 2 + 1;
            const float sign = (i % 2 == 0) ? 1.0f : -1.0f;
            pos = sign * ((float) pair - 0.5f) / ((float) (n / 2) - 0.5f);
            if (n == 2) pos = sign;
        }
        l.cents[(size_t) i] = outer * pos * (1.0f + kIrregular[(size_t) i]);

        const bool centre = (n % 2 == 1) ? pair == 0 : pair == 1;
        const float g = n == 1 ? 1.0f : (centre ? centreGain : sideGain);
        l.gain[(size_t) i] = g;
        energy += g * g;

        // Each pair splits left / right; the direction alternates from pair to pair.
        const float dir = (pair % 2 == 1) ? 1.0f : -1.0f;
        l.pan[(size_t) i] = clampf (width * dir * (pos > 0.0f ? 1.0f : pos < 0.0f ? -1.0f : 0.0f)
                                    * std::min (1.0f, std::fabs (pos) * 1.2f), -1.0f, 1.0f);
    }
    const float norm = 1.0f / std::sqrt (std::max (energy, 1.0e-6f));
    for (int i = 0; i < n; ++i)
        l.gain[(size_t) i] *= norm;
    return l;
}

// ============================================================================
// SawVoice
// ============================================================================

void SawVoice::prepare (float sr, uint64_t seed) noexcept
{
    sampleRate = sr;
    rng.seedWith (seed);
    active = false;
    note = -1;
}

void SawVoice::start (int newNote, float newVelocity, int newGroup, const SawParams& p, uint64_t newOrder, float fromPitch) noexcept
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
    fadeGain = 1.0f;
    ampPrev = 0.0f;
    pitch = fromPitch >= 0.0f ? fromPitch : (float) newNote;

    ampEnv.reset();
    filterEnv.reset();
    ampEnv.gate (true);
    filterEnv.gate (true);
    ladderL.reset();
    ladderR.reset();
    blepL.reset();
    blepR.reset();

    for (size_t i = 0; i < phase.size(); ++i)
    {
        phase[i] = p.retrigger ? 0.0f : rng.nextFloat();
        drift[i] = driftTarget[i] = rng.nextBipolar();
    }
    subPhase = p.retrigger ? 0.0f : phase[0] * 0.5f;
    driftCountdown = 0;
}

void SawVoice::retarget (int newNote, float newVelocity, bool restartEnvelopes, uint64_t newOrder) noexcept
{
    note = newNote;
    velocity = clampf (newVelocity, 0.0f, 1.0f);
    order = newOrder;
    released = false;
    sustainHeld = false;
    if (restartEnvelopes)
    {
        ampEnv.gate (true);      // the attack starts from the current level: no click
        filterEnv.gate (true);
    }
}

void SawVoice::steal() noexcept
{
    if (! active || fading)
        return;
    fading = true;
    fadeStep = 1.0f / (0.005f * sampleRate);
}

void SawVoice::render (float* outL, float* outR, int n, const SawParams& p, float globalBend) noexcept
{
    if (! active)
    {
        std::fill (outL, outL + n, 0.0f);
        std::fill (outR, outR + n, 0.0f);
        return;
    }

    // ---- control rate -------------------------------------------------------
    const float dt = (float) n / sampleRate;
    const float amp = ampEnv.tick (p.ampEnv.attack, p.ampEnv.decay, p.ampEnv.sustain, p.ampEnv.release, dt);
    const float fenv = filterEnv.tick (p.filterEnv.attack, p.filterEnv.decay, p.filterEnv.sustain, p.filterEnv.release, dt);

    // Glide: exponential approach; 'glide' seconds cover ~99 % of the interval.
    if (p.glide > 0.0005f)
        pitch += ((float) note - pitch) * (1.0f - std::exp (-4.6f * dt / p.glide));
    else
        pitch = (float) note;

    // Drift: per saw, a new random target every ~0.5 s, approached slowly.
    driftCountdown -= n;
    if (driftCountdown <= 0)
    {
        for (auto& t : driftTarget) t = rng.nextBipolar();
        driftCountdown = (int) (0.5f * sampleRate);
    }
    const float driftCoeff = 1.0f - std::exp (-dt / 0.7f);
    for (size_t i = 0; i < drift.size(); ++i)
        drift[i] += (driftTarget[i] - drift[i]) * driftCoeff;
    const float driftCents = 6.0f * clampf (p.drift, 0.0f, 1.0f);

    const SawLayout lay = makeLayout (p.unison, p.detune + p.modDetune, p.mix + p.modMix, p.stereo);
    const float base = pitch + globalBend + bend + 12.0f * (float) p.octave + p.semitone + p.fine / 100.0f + p.modPitchSemis;
    const float baseHz = midiNoteToHz (base);
    const float nyq = 0.45f * sampleRate;

    std::array<float, SawLayout::kMaxSaws> inc {}, gl {}, gr {};
    for (int s = 0; s < lay.count; ++s)
    {
        const float hz = baseHz * std::exp2 ((lay.cents[(size_t) s] + driftCents * drift[(size_t) s]) / 1200.0f);
        inc[(size_t) s] = clampf (hz / sampleRate, 0.0f, 0.45f);
        const float pan = lay.pan[(size_t) s];
        // Constant power: 1 / 1 in the centre, sqrt 2 / 0 at the sides.
        gl[(size_t) s] = lay.gain[(size_t) s] * std::cos ((pan + 1.0f) * 0.25f * kPi) * 1.41421356f;
        gr[(size_t) s] = lay.gain[(size_t) s] * std::sin ((pan + 1.0f) * 0.25f * kPi) * 1.41421356f;
    }
    const float subInc = clampf (baseHz * (p.subOctaves >= 2 ? 0.25f : 0.5f) / sampleRate, 0.0f, 0.45f);
    const float sub = clampf (p.subLevel, 0.0f, 1.0f) * 0.7f;
    const float noise = clampf (p.noiseLevel, 0.0f, 1.0f) * 0.5f;

    const float cutoffSemis = p.keyTrack * (pitch + bend - 60.0f) + p.envAmount * fenv * 60.0f
                            + pressure * 24.0f + p.modCutoffSemis;
    const float g = std::tan (kPi * clampf (p.cutoffHz * std::exp2 (cutoffSemis / 12.0f), 20.0f, nyq) / sampleRate);
    const float res = clampf (p.resonance, 0.0f, 1.0f) * 0.92f;   // k <= 3.86: rings, never self-oscillates
    ladderL.set (g, res);
    ladderR.set (g, res);

    const float velGain = 1.0f - clampf (p.velocity, 0.0f, 1.0f) * (1.0f - velocity);
    const float ampStep = (amp - ampPrev) / (float) n;

    // ---- audio rate ---------------------------------------------------------
    float a = ampPrev;
    for (int i = 0; i < n; ++i)
    {
        float nl = 0.0f, nr = 0.0f;   // naive (unfiltered) sum, corrected by the shared BLEP buffers
        for (int s = 0; s < lay.count; ++s)
        {
            float& ph = phase[(size_t) s];
            ph += inc[(size_t) s];
            if (ph >= 1.0f)
            {
                ph -= 1.0f;
                const float ago = ph / inc[(size_t) s];   // samples since the wrap
                blepL.addStep (-2.0f * gl[(size_t) s], ago);
                blepR.addStep (-2.0f * gr[(size_t) s], ago);
            }
            const float v = 2.0f * ph - 1.0f;
            nl += v * gl[(size_t) s];
            nr += v * gr[(size_t) s];
        }
        if (sub > 0.0f)
        {
            const float before = subPhase;
            subPhase += subInc;
            if (before < 0.5f && subPhase >= 0.5f)
            {
                const float ago = (subPhase - 0.5f) / subInc;
                blepL.addStep (-2.0f * sub, ago);
                blepR.addStep (-2.0f * sub, ago);
            }
            if (subPhase >= 1.0f)
            {
                subPhase -= 1.0f;
                const float ago = subPhase / subInc;
                blepL.addStep (2.0f * sub, ago);
                blepR.addStep (2.0f * sub, ago);
            }
            const float sq = (subPhase < 0.5f ? 1.0f : -1.0f) * sub;
            nl += sq;
            nr += sq;
        }
        float l = blepL.output (nl);
        float r = blepR.output (nr);
        if (noise > 0.0f)
        {
            l += noise * rng.nextBipolar();
            r += noise * rng.nextBipolar();
        }
        const float yl = ladderL.tickLinear (0.7f * l);
        const float yr = ladderR.tickLinear (0.7f * r);

        a += ampStep;
        float gain = a * velGain;
        if (fading)
        {
            fadeGain -= fadeStep;
            if (fadeGain <= 0.0f) { fadeGain = 0.0f; active = false; }
            gain *= fadeGain;
        }
        outL[i] = yl * gain;
        outR[i] = yr * gain;
    }
    ampPrev = amp;

    if (released && ! ampEnv.isActive())
        active = false;
    if (! active)
        note = -1;
}

// ============================================================================
// SuperSawEngine
// ============================================================================

void SuperSawEngine::prepare (float sr) noexcept
{
    sampleRate = sr;
    reset();
}

void SuperSawEngine::reset() noexcept
{
    for (size_t i = 0; i < voices.size(); ++i)
        voices[i].prepare (sampleRate, 0x5355504552534157ULL + 104729ULL * i);   // "SUPERSAW"
    groupBend.fill (0.0f);
    globalBend = 0.0f;
    sustain = false;
    heldCount = 0;
    lastPitch = -1.0f;
    driveL.reset();
    driveR.reset();
}

void SuperSawEngine::setParams (const SawParams& p) noexcept
{
    // Leaving Poly: keep only the newest voice.
    if (p.voiceMode != VoiceMode::Poly && params.voiceMode == VoiceMode::Poly)
    {
        SawVoice* newest = nullptr;
        for (auto& v : voices)
            if (v.isActive() && ! v.isFading() && (newest == nullptr || v.getOrder() > newest->getOrder()))
                newest = &v;
        for (auto& v : voices)
            if (&v != newest)
                v.steal();
    }
    params = p;
}

int SuperSawEngine::findVoice() noexcept
{
    int activeCount = 0;
    for (const auto& v : voices)
        if (v.isActive() && ! v.isFading())
            ++activeCount;

    if (activeCount >= kMaxPolyphony)
    {
        SawVoice* victim = nullptr;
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

    int best = -1;
    for (size_t i = 0; i < voices.size(); ++i)
        if (voices[i].isFading() && (best < 0 || voices[i].getOrder() < voices[(size_t) best].getOrder()))
            best = (int) i;
    return best;
}

SawVoice* SuperSawEngine::monoVoice() noexcept
{
    SawVoice* newest = nullptr;
    for (auto& v : voices)
        if (v.isActive() && ! v.isFading() && (newest == nullptr || v.getOrder() > newest->getOrder()))
            newest = &v;
    return newest;
}

void SuperSawEngine::pushHeld (int note) noexcept
{
    removeHeld (note);
    if (heldCount == (int) held.size())
    {
        std::move (held.begin() + 1, held.end(), held.begin());
        --heldCount;
    }
    held[(size_t) heldCount++] = note;
}

void SuperSawEngine::removeHeld (int note) noexcept
{
    for (int i = 0; i < heldCount; ++i)
        if (held[(size_t) i] == note)
        {
            std::move (held.begin() + i + 1, held.begin() + heldCount, held.begin() + i);
            --heldCount;
            return;
        }
}

void SuperSawEngine::noteOn (int note, float velocity, int group) noexcept
{
    if (note < 0 || note > 127)
        return;
    if (velocity <= 0.0f)
    {
        noteOff (note, group);
        return;
    }
    const bool glide = params.glide > 0.0005f;

    if (params.voiceMode != VoiceMode::Poly)
    {
        pushHeld (note);
        if (auto* v = monoVoice(); v != nullptr && ! v->isReleased())
        {
            // A note is still held: move to the new one (glide), restart envelopes in Mono.
            v->retarget (note, velocity, params.voiceMode == VoiceMode::Mono, ++counter);
            if (group > 0) v->setBend (groupBend[(size_t) (group & 15)]);
            lastPitch = (float) note;
            return;
        }
        for (auto& v : voices)   // a releasing voice ends quickly; the new note starts fresh
            v.steal();
    }

    const int index = findVoice();
    if (index < 0)
        return;
    auto& v = voices[(size_t) index];
    v.start (note, velocity, group, params, ++counter, glide ? lastPitch : -1.0f);
    v.setBend (group > 0 ? groupBend[(size_t) (group & 15)] : 0.0f);
    lastPitch = (float) note;
}

void SuperSawEngine::noteOff (int note, int group) noexcept
{
    if (params.voiceMode != VoiceMode::Poly)
    {
        removeHeld (note);
        auto* v = monoVoice();
        if (v == nullptr || v->getNote() != note || v->isReleased())
            return;
        if (heldCount > 0)
        {
            // Back to the previous held note, legato.
            const int back = held[(size_t) (heldCount - 1)];
            v->retarget (back, 1.0f, false, ++counter);
            lastPitch = (float) back;
            return;
        }
        if (sustain) v->sustainHeld = true;
        else         v->release();
        return;
    }

    for (auto& v : voices)
        if (v.isActive() && ! v.isFading() && ! v.isReleased() && v.getNote() == note && v.getGroup() == group)
        {
            if (sustain) v.sustainHeld = true;
            else         v.release();
        }
}

void SuperSawEngine::setSustain (bool on) noexcept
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

void SuperSawEngine::setGroupBend (int group, float semitones) noexcept
{
    const float s = clampf (semitones, -96.0f, 96.0f);
    groupBend[(size_t) (group & 15)] = s;
    for (auto& v : voices)
        if (v.isActive() && v.getGroup() == group)
            v.setBend (s);
}

void SuperSawEngine::setPressure (int group, int note, float pressure) noexcept
{
    for (auto& v : voices)
        if (v.isActive() && ! v.isFading() && v.getGroup() == group && (note < 0 || v.getNote() == note))
            v.setPressure (pressure);
}

void SuperSawEngine::allNotesOff() noexcept
{
    for (auto& v : voices)
        v.steal();
    groupBend.fill (0.0f);
    heldCount = 0;
}

void SuperSawEngine::process (StereoView out) noexcept
{
    const float gain = dbToGain (params.gainDb);
    const float d = clampf (params.drive, 0.0f, 1.0f);
    const float dg = dbToGain (24.0f * d);
    const float wet = std::min (1.0f, 20.0f * d);          // crossfade in over the first 5 %
    const float norm = 1.0f / std::sqrt (dg);               // keeps the level roughly in place
    auto shape = [dg, wet, norm] (float v) noexcept { return v + wet * (std::tanh (dg * v) * norm - v); };

    for (int pos = 0; pos < out.numSamples; pos += SawVoice::kSubBlock)
    {
        const int n = std::min (SawVoice::kSubBlock, out.numSamples - pos);
        std::fill (sumL.begin(), sumL.begin() + n, 0.0f);
        std::fill (sumR.begin(), sumR.begin() + n, 0.0f);
        for (auto& v : voices)
        {
            if (! v.isActive())
                continue;
            v.render (bufL.data(), bufR.data(), n, params, globalBend);
            for (int i = 0; i < n; ++i)
            {
                sumL[(size_t) i] += bufL[(size_t) i];
                sumR[(size_t) i] += bufR[(size_t) i];
            }
        }
        for (int i = 0; i < n; ++i)
        {
            out.left[pos + i]  += driveL.process (sumL[(size_t) i] * gain, shape);
            out.right[pos + i] += driveR.process (sumR[(size_t) i] * gain, shape);
        }
    }
}

int SuperSawEngine::activeVoiceCount() const noexcept
{
    int c = 0;
    for (const auto& v : voices)
        if (v.isActive() && ! v.isFading())
            ++c;
    return c;
}

float SuperSawEngine::currentPitch() const noexcept
{
    const SawVoice* newest = nullptr;
    for (const auto& v : voices)
        if (v.isActive() && ! v.isFading() && (newest == nullptr || v.getOrder() > newest->getOrder()))
            newest = &v;
    return newest != nullptr ? newest->getPitch() : -1.0f;
}

} // namespace monolith::supersaw
