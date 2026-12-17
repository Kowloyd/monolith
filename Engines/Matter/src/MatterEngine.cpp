#include "monolith/matter/MatterEngine.h"

#include <algorithm>
#include <cmath>

namespace monolith::matter
{

// ============================================================================
// MatterVoice
// ============================================================================

void MatterVoice::prepare (float sr) noexcept
{
    sampleRate = sr;
    active = false;
    bank.reset();
}

void MatterVoice::start (int newNote, float newVelocity, int newShape, uint64_t newSeed, int numModes, int newGroup) noexcept
{
    note = newNote;
    group = newGroup;
    bendTarget = bendCurrent = 0.0f;
    pressureTarget = pressureCurrent = 0.0f;
    sustainHeld = false;
    velocity = clampf (newVelocity, 0.0f, 1.0f);
    shape = newShape;
    seed = newSeed;
    active = true;
    released = false;
    fading = false;
    fadeGain = 1.0f;
    fadeStep = 0.0f;
    level = 1.0f;
    silentSamples = 0;
    excitationPending = true;
    extIn = extOut = 0.0f;
    extGain = 1.0f;

    bank.reset();
    bank.setNumModes (std::min (numModes, shapeModes (static_cast<ShapeId> (shape)).count));

    // Small, deterministic per-mode mistuning: real bodies are never perfect.
    Pcg32 rng (seed, 0x9e3779b97f4a7c15ULL);
    detune[0] = 1.0f;
    for (int k = 1; k < kMaxModes; ++k)
        detune[(size_t) k] = 1.0f + 0.0025f * rng.nextBipolar();
}

bool MatterVoice::smoothExpression() noexcept
{
    // ~3 ms glide per 32-sample sub-block at 48 kHz: smooth, but tracks a finger closely.
    const float db = bendTarget - bendCurrent, dp = pressureTarget - pressureCurrent;
    if (std::fabs (db) < 1.0e-4f && std::fabs (dp) < 1.0e-4f)
    {
        bendCurrent = bendTarget;
        pressureCurrent = pressureTarget;
        return false;
    }
    bendCurrent += 0.6f * db;
    pressureCurrent += 0.6f * dp;
    return true;
}

void MatterVoice::steal() noexcept
{
    if (! active)
        return;
    fading = true;
    fadeStep = 1.0f / (0.005f * sampleRate);
}

void MatterVoice::updateModes (const Material& m, float sizeSemis, float bendSemis,
                               float position, float damping, float releaseMute, float width) noexcept
{
    if (! active)
        return;

    const ShapeModes& s = shapeModes (static_cast<ShapeId> (shape));
    const int count = bank.getNumModes();

    // Per-note expression: own bend on top of the global one; pressure slows the decay (up to 4x).
    damping *= std::exp2 (-2.0f * clampf (pressureCurrent, 0.0f, 1.0f));
    const float f0 = midiNoteToHz (static_cast<float> (note)) * m.speed
                   * std::exp2 ((bendSemis + bendCurrent - sizeSemis) / 12.0f);

    const float releaseFactor = released ? (1.0f + 30.0f * releaseMute) : 1.0f;
    const float exponent = 1.0f + m.inharmonicity;
    const float nyquistGuard = 0.45f * sampleRate;

    // First pass: raw gains and normalisation over the audible modes.
    std::array<float, kMaxModes> gains {};
    std::array<float, kMaxModes> freqs {};
    float sumSq = 0.0f;
    for (int k = 0; k < count; ++k)
    {
        const float ratio = std::pow (s.ratio[(size_t) k], exponent);
        const float f = f0 * ratio * detune[(size_t) k];
        freqs[(size_t) k] = f;
        if (f >= nyquistGuard)
            continue;
        const float gk = strikeGain (s, k, position) / std::sqrt (ratio);
        gains[(size_t) k] = gk;
        sumSq += gk * gk;
    }
    const float norm = sumSq > 0.0f ? 0.5f / std::sqrt (sumSq) : 0.0f;

    // Second pass: coefficients.
    Pcg32 panRng (seed, 0x632be59bd9b4e019ULL);
    for (int k = 0; k < count; ++k)
    {
        const float f = freqs[(size_t) k];
        const float sigma = (m.dampA + m.dampB * f * f) * damping * releaseFactor;

        const float side = (k % 2 == 0 ? 1.0f : -1.0f) * (0.6f + 0.4f * panRng.nextFloat());
        const float p = clampf (width * side * (k == 0 ? 0.0f : 1.0f), -1.0f, 1.0f);
        const float angle = (p + 1.0f) * 0.25f * kPi;

        bank.setMode (k, f, sigma, gains[(size_t) k] * norm, std::cos (angle), std::sin (angle), sampleRate);
    }
}

void MatterVoice::triggerExcitation (const Material& m, float hardness, float strikeLevel) noexcept
{
    // Contact time: hard striker 0.08 ms, soft mallet 4 ms; stiff materials
    // shorten contact; harder hits are shorter (Hertz contact, t ~ v^-1/5).
    const float h = clampf (hardness, 0.0f, 1.0f);
    float contact = lerpf (0.004f, 0.00008f, std::pow (h, 0.7f));
    contact *= lerpf (2.0f, 0.6f, clampf (m.contact, 0.0f, 1.0f));
    contact *= std::pow (std::max (velocity, 0.05f), -0.2f);

    const float amplitude = std::pow (velocity, 1.5f) * clampf (strikeLevel, 0.0f, 1.0f);
    exciter.trigger (contact, amplitude, m.roughness, seed, sampleRate);
    excitationPending = false;
}

void MatterVoice::render (float* outL, float* outR, int numSamples, const float* external) noexcept
{
    if (! active)
        return;

    if (exciter.isActive())
        exciter.render (excBuf.data(), numSamples);
    else
        std::fill (excBuf.begin(), excBuf.begin() + numSamples, 0.0f);

    // External drive (ANALOG -> BODY), scaled down: the modes add the resonance.
    float inPower = 0.0f;
    if (external != nullptr)
        for (int i = 0; i < numSamples; ++i)
        {
            excBuf[(size_t) i] += 0.02f * external[i];
            inPower += external[i] * external[i];
        }

    std::fill (tmpL.begin(), tmpL.begin() + numSamples, 0.0f);
    std::fill (tmpR.begin(), tmpR.begin() + numSamples, 0.0f);

    float peak = bank.process (excBuf.data(), tmpL.data(), tmpR.data(), numSamples);

    if (external != nullptr)
    {
        // Level matching: follow input and output power (~40 ms) and steer the gain so
        // the body sounds about as loud as the tone that drives it. While the drive is
        // silent the gain holds, so the body rings out with its natural decay.
        float outPower = 0.0f;
        for (int i = 0; i < numSamples; ++i)
            outPower += 0.5f * (tmpL[(size_t) i] * tmpL[(size_t) i] + tmpR[(size_t) i] * tmpR[(size_t) i]);
        const float c = 1.0f - std::exp (-(float) numSamples / (0.04f * sampleRate));
        extIn  += (inPower / (float) numSamples - extIn) * c;
        extOut += (outPower / (float) numSamples - extOut) * c;
        if (extIn > 1.0e-8f && extOut > 1.0e-12f)
        {
            const float target = clampf (std::sqrt (extIn / extOut), 0.01f, 30.0f);
            const float gc = 1.0f - std::exp (-(float) numSamples / (0.03f * sampleRate));
            extGain += (target - extGain) * gc;
        }
    }
    if (external != nullptr || std::fabs (extGain - 1.0f) > 1.0e-6f)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            tmpL[(size_t) i] *= extGain;
            tmpR[(size_t) i] *= extGain;
        }
        peak *= extGain;
    }
    if (external != nullptr && inPower > 1.0e-10f)
        silentSamples = -numSamples;   // driven: never treated as silent

    for (int i = 0; i < numSamples; ++i)
    {
        if (fading)
        {
            fadeGain -= fadeStep;
            if (fadeGain <= 0.0f)
            {
                fadeGain = 0.0f;
                active = false;
            }
        }
        outL[i] += tmpL[(size_t) i] * fadeGain;
        outR[i] += tmpR[(size_t) i] * fadeGain;
    }

    level = peak;
    if (! exciter.isActive() && peak < 1.0e-5f)
    {
        silentSamples += numSamples;
        if (silentSamples >= 2048)
            active = false;
    }
    else
    {
        silentSamples = 0;
    }

    if (! active)
    {
        bank.reset();
        note = -1;
    }
}

// ============================================================================
// MatterEngine
// ============================================================================

void MatterEngine::prepare (const ProcessSpec& spec)
{
    sampleRate = static_cast<float> (spec.sampleRate);

    // Build the static shape tables here, never on the audio thread.
    for (int s = 0; s < kNumShapes; ++s)
        (void) shapeModes (static_cast<ShapeId> (s));

    for (auto& v : voices)
        v.prepare (sampleRate);

    // ~20 ms parameter smoothing at control rate.
    rampSteps = std::max (1, static_cast<int> (0.02f * sampleRate / MatterVoice::kSubBlock));
    reset();
}

void MatterEngine::reset() noexcept
{
    for (auto& v : voices)
        v.prepare (sampleRate);
    keyDown.fill (false);
    heldBySustain.fill (false);
    groupBend.fill (0.0f);
    sustain = false;

    morphRamp.reset (params.morph);
    sizeRamp.reset (params.sizeSemis);
    dampRamp.reset (params.damping);
    posRamp.reset (params.position);
    widthRamp.reset (params.width);
    gainRamp.reset (dbToGain (params.gainDb));
    bendRamp.reset (0.0f);
    controlsDirty = true;
}

void MatterEngine::setParams (const MatterParams& p) noexcept
{
    MatterParams c = p;
    c.materialA = std::clamp (c.materialA, 0, kNumMaterials - 1);
    c.materialB = std::clamp (c.materialB, 0, kNumMaterials - 1);
    c.shape     = std::clamp (c.shape, 0, kNumShapes - 1);
    c.morph     = clampf (c.morph, 0.0f, 1.0f);
    c.sizeSemis = clampf (c.sizeSemis, -36.0f, 36.0f);
    c.hardness  = clampf (c.hardness, 0.0f, 1.0f);
    c.position  = clampf (c.position, 0.0f, 1.0f);
    c.damping   = clampf (c.damping, 0.1f, 10.0f);
    c.releaseMute = clampf (c.releaseMute, 0.0f, 1.0f);
    c.width     = clampf (c.width, 0.0f, 1.0f);
    c.gainDb    = clampf (c.gainDb, -60.0f, 12.0f);
    c.numModes  = std::clamp (c.numModes, 4, kMaxModes);

    if (c.materialA != params.materialA || c.materialB != params.materialB || c.releaseMute != params.releaseMute)
        controlsDirty = true;

    params = c;
    morphRamp.setTarget (c.morph, rampSteps);
    sizeRamp.setTarget (c.sizeSemis, rampSteps);
    dampRamp.setTarget (c.damping, rampSteps);
    posRamp.setTarget (c.position, rampSteps);
    widthRamp.setTarget (c.width, rampSteps);
    gainRamp.setTarget (dbToGain (c.gainDb), rampSteps);
}

void MatterEngine::setPolyphony (int v) noexcept
{
    polyphony = std::clamp (v, 1, kMaxPolyphony);
}

Material MatterEngine::currentMaterial() const noexcept
{
    const auto& table = materialTable();
    return morphMaterials (table[(size_t) params.materialA], table[(size_t) params.materialB], morphRamp.value());
}

MatterVoice* MatterEngine::findVoiceToUse() noexcept
{
    int audible = 0;
    MatterVoice* freeSlot = nullptr;
    for (auto& v : voices)
    {
        if (! v.isActive())
        {
            if (freeSlot == nullptr)
                freeSlot = &v;
        }
        else if (! v.isFading())
        {
            ++audible;
        }
    }

    if (audible >= polyphony)
    {
        // Steal order: released and quietest first, then quietest, then oldest.
        MatterVoice* victim = nullptr;
        for (auto& v : voices)
        {
            if (! v.isActive() || v.isFading())
                continue;
            if (victim == nullptr)
            {
                victim = &v;
                continue;
            }
            const bool vRel = v.isReleased(), bestRel = victim->isReleased();
            if (vRel != bestRel)
            {
                if (vRel) victim = &v;
                continue;
            }
            if (v.getLevel() < victim->getLevel() * 0.5f
                || (v.getLevel() < victim->getLevel() * 2.0f && v.getAge() < victim->getAge()))
                victim = &v;
        }
        if (victim != nullptr)
            victim->steal();
    }

    if (freeSlot == nullptr)
    {
        // Every slot busy (including fades): hard-recycle the oldest fading voice.
        for (auto& v : voices)
            if (v.isFading() && (freeSlot == nullptr || v.getAge() < freeSlot->getAge()))
                freeSlot = &v;
    }
    return freeSlot;
}

int MatterEngine::noteOn (int note, float velocity, int group, float strike) noexcept
{
    if (note < 0 || note > 127)
        return -1;
    if (velocity <= 0.0f)
    {
        noteOff (note, group);
        return -1;
    }

    if (group == 0)
    {
        keyDown[(size_t) note] = true;
        heldBySustain[(size_t) note] = false;
    }

    MatterVoice* v = findVoiceToUse();
    if (v == nullptr)
        return -1;

    ++noteCounter;
    v->start (note, velocity, params.shape, seed + noteCounter * 0x9e3779b97f4a7c15ULL, params.numModes, group);
    if (group > 0)
        v->setExpressionTargets (groupBend[(size_t) (group & 15)], 0.0f);   // the channel's bend applies from the start
    v->smoothExpression();
    v->smoothExpression();
    v->startOrder = noteCounter;

    const Material m = currentMaterial();
    v->updateModes (m, sizeRamp.value(), bendRamp.value(), posRamp.value(), dampRamp.value(),
                    params.releaseMute, widthRamp.value());
    if (strike > 0.0f)
        v->triggerExcitation (m, params.hardness, strike);
    return (int) (v - voices.data());
}

void MatterEngine::noteOff (int note, int group) noexcept
{
    if (note < 0 || note > 127)
        return;

    if (group > 0)
    {
        // MPE: release only this channel's note; the same key on another channel keeps ringing.
        for (auto& v : voices)
            if (v.isActive() && ! v.isFading() && v.getGroup() == group && v.getNote() == note && ! v.isReleased())
            {
                if (sustain) v.sustainHeld = true;
                else         v.release();
            }
        controlsDirty = true;
        return;
    }

    keyDown[(size_t) note] = false;

    if (sustain)
    {
        heldBySustain[(size_t) note] = true;
        return;
    }

    for (auto& v : voices)
        if (v.isActive() && ! v.isFading() && v.getNote() == note && ! v.isReleased())
            v.release();
    controlsDirty = true;
}

void MatterEngine::setSustain (bool on) noexcept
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

    for (int n = 0; n < 128; ++n)
    {
        if (heldBySustain[(size_t) n] && ! keyDown[(size_t) n])
        {
            heldBySustain[(size_t) n] = false;
            for (auto& v : voices)
                if (v.isActive() && ! v.isFading() && v.getNote() == n)
                    v.release();
        }
    }
    controlsDirty = true;
}

void MatterEngine::setPitchBend (float semitones) noexcept
{
    bendRamp.setTarget (clampf (semitones, -48.0f, 48.0f), std::max (1, rampSteps / 4));
}

void MatterEngine::setGroupBend (int group, float semitones) noexcept
{
    const float s = clampf (semitones, -96.0f, 96.0f);
    groupBend[(size_t) (group & 15)] = s;
    for (auto& v : voices)
        if (v.isActive() && v.getGroup() == group)
            v.setBendTarget (s);
}

void MatterEngine::setPressure (int group, int note, float pressure) noexcept
{
    const float p = clampf (pressure, 0.0f, 1.0f);
    for (auto& v : voices)
        if (v.isActive() && ! v.isFading() && v.getGroup() == group && (note < 0 || v.getNote() == note))
            v.setPressureTarget (p);
}

void MatterEngine::allNotesOff() noexcept
{
    for (auto& v : voices)
        v.steal();
    keyDown.fill (false);
    heldBySustain.fill (false);
    groupBend.fill (0.0f);
}

void MatterEngine::process (StereoView out) noexcept
{
    std::array<float, MatterVoice::kSubBlock> mixL {}, mixR {};

    int done = 0;
    while (done < out.numSamples)
    {
        const int n = std::min (MatterVoice::kSubBlock, out.numSamples - done);

        const bool ramping = morphRamp.isRamping() || sizeRamp.isRamping() || dampRamp.isRamping()
                          || posRamp.isRamping() || widthRamp.isRamping() || bendRamp.isRamping();
        morphRamp.next(); sizeRamp.next(); dampRamp.next(); posRamp.next(); widthRamp.next(); bendRamp.next();
        const float gainStart = gainRamp.value();
        const float gainEnd   = gainRamp.next();

        // Voices whose own expression moved need new modes even when nothing global changed.
        bool anyExpression = false;
        for (size_t i = 0; i < voices.size(); ++i)
        {
            expressionMoved[i] = voices[i].isActive() && voices[i].smoothExpression();
            anyExpression = anyExpression || expressionMoved[i];
        }

        if (ramping || controlsDirty || anyExpression)
        {
            const Material m = currentMaterial();
            const bool all = ramping || controlsDirty;
            for (size_t i = 0; i < voices.size(); ++i)
                if (auto& v = voices[i]; v.isActive() && (all || expressionMoved[i]))
                    v.updateModes (m, sizeRamp.value(), bendRamp.value(), posRamp.value(), dampRamp.value(),
                                   params.releaseMute, widthRamp.value());
            controlsDirty = false;
        }

        std::fill (mixL.begin(), mixL.begin() + n, 0.0f);
        std::fill (mixR.begin(), mixR.begin() + n, 0.0f);
        for (size_t i = 0; i < voices.size(); ++i)
        {
            auto& v = voices[i];
            if (! v.isActive())
                continue;
            const bool driven = provider != nullptr
                             && provider->excite ((int) i, v.startOrder, extBuf.data(), n, done);
            v.render (mixL.data(), mixR.data(), n, driven ? extBuf.data() : nullptr);
        }

        const float gainStep = (gainEnd - gainStart) / static_cast<float> (n);
        float g = gainStart;
        for (int i = 0; i < n; ++i)
        {
            g += gainStep;
            out.left[done + i]  += mixL[(size_t) i] * g;
            out.right[done + i] += mixR[(size_t) i] * g;
        }

        done += n;
    }
}

int MatterEngine::activeVoiceCount() const noexcept
{
    int c = 0;
    for (const auto& v : voices)
        if (v.isActive() && ! v.isFading())
            ++c;
    return c;
}

} // namespace monolith::matter
