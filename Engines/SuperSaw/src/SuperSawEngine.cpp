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

const char* sawConfigName (SawConfig c) noexcept
{
    switch (c)
    {
        case SawConfig::Classic:      return "Classic";
        case SawConfig::Wide:         return "Wide";
        case SawConfig::Dense:        return "Dense";
        case SawConfig::Asymmetric:   return "Asymmetric";
        case SawConfig::Experimental: return "Experimental";
        case SawConfig::Custom:       return "Custom";
        case SawConfig::Count:        break;
    }
    return "";
}

const char* sawFilterName (SawFilter f) noexcept
{
    switch (f)
    {
        case SawFilter::LP24: return "LP 24";
        case SawFilter::LP12: return "LP 12";
        case SawFilter::HP12: return "HP 12";
        case SawFilter::HP24: return "HP 24";
        case SawFilter::BP12: return "BP 12";
        case SawFilter::BP24: return "BP 24";
        case SawFilter::Count: break;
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

namespace
{
// Small fixed irregularities: the saws never drift back into phase all at once.
constexpr float kIrregular[kMaxSaws] = { 0.0f, 0.061f, -0.047f, 0.083f, -0.029f, 0.037f, -0.071f, 0.052f,
                                         -0.013f, 0.044f, -0.058f, 0.021f, -0.036f, 0.067f, -0.024f, 0.031f };

// Experimental: positions from a fixed seed (same sound every time).
struct ExperimentalTable
{
    std::array<float, kMaxSaws> pos {};
    ExperimentalTable()
    {
        Pcg32 r (0x5e5d5a5754ULL);
        for (int k = 1; k < kMaxSaws; ++k)
            pos[(size_t) k] = r.nextBipolar();
    }
};
const ExperimentalTable& experimental() { static const ExperimentalTable t; return t; }

int pairOf (int k) noexcept { return (k + 1) / 2; }   // 0 = centre, then 1, 1, 2, 2, ...
} // namespace

CustomTable CustomTable::makeDefault() noexcept
{
    CustomTable t;
    for (int k = 0; k < kMaxSaws; ++k)
    {
        const float mag = (float) pairOf (k) / 8.0f;
        t.offset[(size_t) k] = k == 0 ? 0.0f : ((k % 2 == 1) ? 1.0f : -1.0f) * mag;
        t.level[(size_t) k] = k == 0 ? 1.0f : 0.7f;
    }
    return t;
}

SawLayout makeLayout (const SawParams& p) noexcept
{
    SawLayout l;
    const float density = clampf (p.density + p.modDensity, 1.0f, (float) kMaxSaws);
    const int n = std::clamp ((int) std::ceil (density - 1.0e-4f), 1, kMaxSaws);
    const float frac = clampf (density - (float) (n - 1), 0.0f, 1.0f);   // weight of the newest saw (1 = full)
    l.count = n;

    const float spread = clampf (p.spread + p.modSpread, 0.0f, 1.0f);
    const float mix = clampf (p.mix + p.modMix, 0.0f, 1.0f);
    const float width = clampf (p.width + p.modWidth, 0.0f, 1.0f);
    float outer = detuneCents (p.detune + p.modDetune);
    if (p.config == SawConfig::Wide)  outer = std::min (100.0f, outer * 1.4f);
    if (p.config == SawConfig::Dense) outer *= 0.45f;

    // 1. Raw positions (-1..1 scale) per saw index.
    const float gamma = 1.0f + 1.5f * spread;   // SPREAD: linear -> concentrated near the centre
    std::array<float, kMaxSaws> pos {}, reachOf {};   // reachOf: |position| without the irregularity (stereo)
    for (int k = 1; k < n; ++k)
    {
        const float mag = std::pow ((float) pairOf (k) / 8.0f, gamma);
        float sign = (k % 2 == 1) ? 1.0f : -1.0f;
        switch (p.config)
        {
            case SawConfig::Classic:
            case SawConfig::Wide:
            case SawConfig::Dense:
                pos[(size_t) k] = sign * mag * (1.0f + kIrregular[(size_t) k]);
                reachOf[(size_t) k] = mag;
                break;
            case SawConfig::Asymmetric:
            {
                // Two of every three saws above the centre; the ones below sit closer.
                sign = (k % 3 == 0) ? -1.0f : 1.0f;
                const float m = std::pow ((float) k / 15.0f, gamma);
                pos[(size_t) k] = sign * m * (sign < 0.0f ? 0.6f : 1.0f) * (1.0f + kIrregular[(size_t) k]);
                reachOf[(size_t) k] = m;
                break;
            }
            case SawConfig::Experimental:
            {
                const float ordered = sign * std::pow ((float) pairOf (k) / 8.0f, 1.75f);
                pos[(size_t) k] = ordered + spread * (experimental().pos[(size_t) k] - ordered);
                reachOf[(size_t) k] = std::pow ((float) pairOf (k) / 8.0f, 1.75f);
                break;
            }
            case SawConfig::Custom:
                pos[(size_t) k] = clampf (p.custom.offset[(size_t) k], -1.0f, 1.0f);
                reachOf[(size_t) k] = (float) pairOf (k) / 8.0f;
                break;
            case SawConfig::Count:
                break;
        }
    }
    if (p.config == SawConfig::Custom)
        pos[0] = clampf (p.custom.offset[0], -1.0f, 1.0f);

    // 2. The outermost sounding saw sits at DETUNE (continuous as DENSITY moves).
    float scale = 1.0f, reachScale = 1.0f;
    if (p.config != SawConfig::Custom && n > 1)
    {
        float before = 0.0f;
        for (int k = 0; k < n - 1; ++k)
            before = std::max (before, std::fabs (pos[(size_t) k]));
        const float m = std::max (before, before + frac * (std::fabs (pos[(size_t) (n - 1)]) - before));
        scale = m > 1.0e-6f ? 1.0f / m : 1.0f;
        float rb = 0.0f;
        for (int k = 0; k < n - 1; ++k)
            rb = std::max (rb, reachOf[(size_t) k]);
        const float rm = std::max (rb, rb + frac * (reachOf[(size_t) (n - 1)] - rb));
        reachScale = rm > 1.0e-6f ? 1.0f / rm : 1.0f;
    }

    // 3. Levels: centre against the rest (MIX), the newest saw weighted by DENSITY's fraction.
    const float centreGain = (1.0f - 0.45f * mix) * (p.config == SawConfig::Classic ? 1.2f : 1.0f);
    const float sideGain = p.config == SawConfig::Dense ? std::max (0.5f, 0.03f + 0.97f * std::pow (mix, 0.8f))
                                                        : 0.03f + 0.97f * std::pow (mix, 0.8f);
    float energy = 0.0f;
    for (int k = 0; k < n; ++k)
    {
        float g = p.config == SawConfig::Custom ? clampf (p.custom.level[(size_t) k], 0.0f, 1.0f)
                                                : (k == 0 ? centreGain : sideGain);
        if (n == 1 && p.config != SawConfig::Custom) g = 1.0f;
        if (k == n - 1 && n > 1) g *= frac;
        l.gain[(size_t) k] = g;
        energy += g * g;
        l.cents[(size_t) k] = outer * scale * pos[(size_t) k];
        l.outerCents = std::max (l.outerCents, std::fabs (l.cents[(size_t) k]));

        // Stereo: index pairs split left / right, alternating direction from pair to pair.
        float pan = 0.0f;
        if (k > 0)
        {
            const float side = (k % 2 == 1) ? 1.0f : -1.0f;
            const float dir = (pairOf (k) % 2 == 1) ? 1.0f : -1.0f;
            const float reach = p.config == SawConfig::Wide ? 1.0f : std::min (1.0f, 0.35f + 0.8f * reachScale * reachOf[(size_t) k]);
            pan = width * side * dir * reach;
        }
        l.pan[(size_t) k] = clampf (pan + p.modPan, -1.0f, 1.0f);
    }
    const float norm = 1.0f / std::sqrt (std::max (energy, 1.0e-6f));
    for (int k = 0; k < n; ++k)
    {
        l.gain[(size_t) k] *= norm;
        const float a = (l.pan[(size_t) k] + 1.0f) * 0.25f * kPi;   // constant power, 1 / 1 in the centre
        l.gainL[(size_t) k] = l.gain[(size_t) k] * std::cos (a) * 1.41421356f;
        l.gainR[(size_t) k] = l.gain[(size_t) k] * std::sin (a) * 1.41421356f;
    }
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
    filterL.reset();
    filterR.reset();
    hpL.reset();
    hpR.reset();
    blepL.reset();
    blepR.reset();
    blepLow.reset();

    // PHASE and RANDOM: reset = all saws together (RANDOM loosens that); free = random phases.
    const float amount = clampf (p.random + p.modRandom, 0.0f, 1.0f);
    for (size_t i = 0; i < phase.size(); ++i)
    {
        phase[i] = p.phaseReset ? amount * rng.nextFloat() : rng.nextFloat();
        drift[i] = driftTarget[i] = rng.nextBipolar();
        jitter[i] = amount * rng.nextBipolar();
    }
    subPhase = p.phaseReset ? 0.0f : rng.nextFloat();
    fatPhase = p.phaseReset ? 0.0f : rng.nextFloat();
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

float SawVoice::filterSample (ChannelFilter& f, SawFilter type, float x) noexcept
{
    float band = 0.0f, high = 0.0f;
    switch (type)
    {
        case SawFilter::LP24: return f.ladder.tickLinear (x);
        case SawFilter::LP12: return f.a.tick (x, band, high);
        case SawFilter::HP12: f.a.tick (x, band, high); return high;
        case SawFilter::HP24: { f.b.tick (x, band, high); const float h = high; f.a.tick (h, band, high); return high; }
        case SawFilter::BP12: f.a.tick (x, band, high); return band * f.a.k;   // unity gain at the centre
        case SawFilter::BP24: { f.b.tick (x, band, high); const float b1 = band * f.b.k; f.a.tick (b1, band, high); return band * f.a.k; }
        case SawFilter::Count: break;
    }
    return x;
}

void SawVoice::render (float* outL, float* outR, int n, const SawParams& p, const SawLayout& lay, float globalBend) noexcept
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

    if (p.glide > 0.0005f)
        pitch += ((float) note - pitch) * (1.0f - std::exp (-4.6f * dt / p.glide));
    else
        pitch = (float) note;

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
    const float jitterCents = 3.0f + 0.15f * lay.outerCents;

    const float base = pitch + globalBend + bend + 12.0f * (float) p.octave + p.semitone + p.fine / 100.0f + p.modPitchSemis;
    const float baseHz = midiNoteToHz (base);
    const float nyq = 0.45f * sampleRate;

    std::array<float, kMaxSaws> inc {};
    for (int s = 0; s < lay.count; ++s)
    {
        const float cents = lay.cents[(size_t) s] + driftCents * drift[(size_t) s] + jitterCents * jitter[(size_t) s];
        inc[(size_t) s] = clampf (baseHz * std::exp2 (cents / 1200.0f) / sampleRate, 0.0f, 0.45f);
    }
    const float subInc = clampf (baseHz * (p.subOctaves >= 2 ? 0.25f : 0.5f) / sampleRate, 0.0f, 0.45f);
    const float fatInc = clampf (baseHz * 0.5f / sampleRate, 0.0f, 0.45f);
    const float sub = clampf (p.subLevel, 0.0f, 1.0f) * 0.7f;
    const float fat = clampf (p.fatness, 0.0f, 1.0f) * 0.5f;
    const float noise = clampf (p.noiseLevel, 0.0f, 1.0f) * 0.5f;

    if (p.keyHighPass)
    {
        const float gh = std::tan (kPi * clampf (0.5f * baseHz, 10.0f, nyq) / sampleRate);
        hpL.set (gh, 0.7071f);
        hpR.set (gh, 0.7071f);
    }

    const float cutoffSemis = p.keyTrack * (pitch + bend - 60.0f) + p.envAmount * fenv * 60.0f
                            + pressure * 24.0f + p.modCutoffSemis;
    const float g = std::tan (kPi * clampf (p.cutoffHz * std::exp2 (cutoffSemis / 12.0f), 20.0f, nyq) / sampleRate);
    const float res = clampf (p.resonance, 0.0f, 1.0f);
    if (p.filterType == SawFilter::LP24)
    {
        filterL.ladder.set (g, res * 0.92f);   // k <= 3.86: rings, never self-oscillates
        filterR.ladder.set (g, res * 0.92f);
    }
    else
    {
        const float q = 0.6f + 14.0f * res * res;
        const bool bandPass = p.filterType == SawFilter::BP24;
        for (auto* f : { &filterL, &filterR })
        {
            f->a.set (g, q);
            f->b.set (g, bandPass ? q : 0.7071f);
        }
    }

    const float velGain = 1.0f - clampf (p.velocity, 0.0f, 1.0f) * (1.0f - velocity);
    const float ampStep = (amp - ampPrev) / (float) n;

    // ---- audio rate ---------------------------------------------------------
    float a = ampPrev;
    for (int i = 0; i < n; ++i)
    {
        float nl = 0.0f, nr = 0.0f;   // naive saw sum, corrected by the shared BLEP buffers
        for (int s = 0; s < lay.count; ++s)
        {
            float& ph = phase[(size_t) s];
            ph += inc[(size_t) s];
            if (ph >= 1.0f)
            {
                ph -= 1.0f;
                const float ago = ph / inc[(size_t) s];   // samples since the wrap
                blepL.addStep (-2.0f * lay.gainL[(size_t) s], ago);
                blepR.addStep (-2.0f * lay.gainR[(size_t) s], ago);
            }
            const float v = 2.0f * ph - 1.0f;
            nl += v * lay.gainL[(size_t) s];
            nr += v * lay.gainR[(size_t) s];
        }
        float l = blepL.output (nl);
        float r = blepR.output (nr);
        if (p.keyHighPass)
        {
            float b, h;
            hpL.tick (l, b, h); l = h;
            hpR.tick (r, b, h); r = h;
        }

        // Sub and the fatness saw (mono, their own BLEP buffer).
        float low = 0.0f;
        if (sub > 0.0f)
        {
            const float before = subPhase;
            subPhase += subInc;
            if (before < 0.5f && subPhase >= 0.5f)
                blepLow.addStep (-2.0f * sub, (subPhase - 0.5f) / subInc);
            if (subPhase >= 1.0f)
            {
                subPhase -= 1.0f;
                blepLow.addStep (2.0f * sub, subPhase / subInc);
            }
            low += (subPhase < 0.5f ? 1.0f : -1.0f) * sub;
        }
        if (fat > 0.0f)
        {
            fatPhase += fatInc;
            if (fatPhase >= 1.0f)
            {
                fatPhase -= 1.0f;
                blepLow.addStep (-2.0f * fat, fatPhase / fatInc);
            }
            low += (2.0f * fatPhase - 1.0f) * fat;
        }
        if (sub > 0.0f || fat > 0.0f)
        {
            const float y = blepLow.output (low);
            l += y;
            r += y;
        }
        if (noise > 0.0f)
        {
            l += noise * rng.nextBipolar();
            r += noise * rng.nextBipolar();
        }

        const float yl = filterSample (filterL, p.filterType, 0.7f * l);
        const float yr = filterSample (filterR, p.filterType, 0.7f * r);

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
            const int back = held[(size_t) (heldCount - 1)];   // back to the previous held note, legato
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
    const float d = clampf (params.drive, 0.0f, 1.0f), f = clampf (params.fatness, 0.0f, 1.0f);
    const float dg = dbToGain (24.0f * d + 9.0f * f);      // FATNESS adds a little saturation too
    const float wet = std::min (1.0f, 20.0f * std::max (d, 0.5f * f));   // crossfades in over the first 5 %
    const float norm = 1.0f / std::sqrt (dg);               // keeps the level roughly in place
    auto shape = [dg, wet, norm] (float v) noexcept { return v + wet * (fastTanh (dg * v) * norm - v); };

    for (int pos = 0; pos < out.numSamples; pos += SawVoice::kSubBlock)
    {
        const int n = std::min (SawVoice::kSubBlock, out.numSamples - pos);
        layout = makeLayout (params);   // once per sub-block, shared by every voice
        std::fill (sumL.begin(), sumL.begin() + n, 0.0f);
        std::fill (sumR.begin(), sumR.begin() + n, 0.0f);
        for (auto& v : voices)
        {
            if (! v.isActive())
                continue;
            v.render (bufL.data(), bufR.data(), n, params, layout, globalBend);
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
