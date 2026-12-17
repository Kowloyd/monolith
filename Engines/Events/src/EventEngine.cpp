#include "monolith/events/EventEngine.h"

#include <algorithm>
#include <cmath>

namespace monolith::events
{

// ============================================================================
// LayerPlayer
// ============================================================================

void LayerPlayer::prepare (float sr) noexcept
{
    sampleRate = sr;
    voice.prepare (sr);
    active = false;
}

void LayerPlayer::start (const Layer* l, uint64_t s, float vg) noexcept
{
    layer = l;
    active = l != nullptr && l->kind != LayerKind::Off;
    if (! active)
        return;

    velGain = vg;
    elapsed = 0;
    startSample = static_cast<int64_t> (std::max (0.0f, l->startSeconds) * sampleRate);
    durationSamples = std::max<int64_t> (1, static_cast<int64_t> (l->durationSeconds * sampleRate));
    matterStruck = false;

    sine = SineOsc {};
    for (size_t i = 0; i < saws.size(); ++i)
        saws[i].phase = static_cast<float> (i) * 0.193f;   // spread start phases
    pinkL = PinkNoise {};
    pinkR = PinkNoise {};
    rngL.seedWith (s, 0x1d);
    rngR.seedWith (s, 0x2f);
    filterL.reset();
    filterR.reset();
    satLp = 0.0f;

    if (l->kind == LayerKind::Matter)
    {
        const int material = std::clamp (l->matterMaterial, 0, matter::kNumMaterials - 1);
        const int shape = std::clamp (l->matterShape, 0, matter::kNumShapes - 1);
        voice.start (std::clamp (l->matterNote, 0, 127), std::min (1.0f, velGain), shape, s, 96);
        voice.updateModes (matter::materialTable()[(size_t) material], 0.0f, 0.0f, 0.33f,
                           l->matterDamping, 0.0f, std::max (0.3f, l->width));
    }
}

float LayerPlayer::renderSample (float freqHz, float& outR) noexcept
{
    const Layer& l = *layer;
    switch (l.kind)
    {
        case LayerKind::Sine:
        {
            // Clean sine + parallel saturation. Only the added harmonics are
            // saturated, and they are low-passed a few octaves above the
            // fundamental: weight and audibility on small speakers, no buzz.
            const float clean = sine.next (freqHz, sampleRate);
            const float harmonics = driveSaturate (clean, l.drive) - clean;
            const float cutoff = std::min (6.0f * freqHz, 2500.0f);
            const float c = std::exp (-kTwoPi * cutoff / sampleRate);
            satLp = harmonics + c * (satLp - harmonics);
            const float s = clean + 1.5f * l.drive * satLp;
            outR = s;
            return s;
        }
        case LayerKind::Noise:
        {
            const float a = l.pinkNoise ? pinkL.next (rngL) : rngL.nextBipolar();
            const float b = l.pinkNoise ? pinkR.next (rngR) : rngR.nextBipolar();
            const auto mode = static_cast<Svf::Mode> (l.filter);
            const float fl = filterL.process (a, mode);
            const float fr = filterR.process (lerpf (a, b, l.width), mode);
            outR = fr;
            return fl;
        }
        case LayerKind::SawStack:
        {
            static constexpr float spread[5] = { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f };
            float left = 0.0f, right = 0.0f;
            for (size_t i = 0; i < saws.size(); ++i)
            {
                const float f = freqHz * std::exp2 (spread[i] * l.detuneSemis / 12.0f);
                const float s = saws[i].next (f, sampleRate);
                const float p = spread[i] * l.width;               // -1..1
                left  += s * (1.0f - std::max (0.0f, p));
                right += s * (1.0f + std::min (0.0f, p));
            }
            const float fl = filterL.process (left * 0.3f, Svf::Mode::LowPass);
            const float fr = filterR.process (right * 0.3f, Svf::Mode::LowPass);
            outR = driveSaturate (fr, l.drive);
            return driveSaturate (fl, l.drive);
        }
        default:
            outR = 0.0f;
            return 0.0f;
    }
}

void LayerPlayer::render (float* dryL, float* dryR, float* sendL, float* sendR, int numSamples) noexcept
{
    if (! active)
        return;

    const Layer& l = *layer;
    const int64_t blockStart = elapsed;
    elapsed += numSamples;

    // Not started yet?
    if (elapsed <= startSample)
        return;
    const int offset = static_cast<int> (std::max<int64_t> (0, startSample - blockStart));
    const int n = numSamples - offset;

    // Equal-power pan for the layer as a whole.
    const float angle = (clampf (l.pan, -1.0f, 1.0f) + 1.0f) * 0.25f * kPi;
    const float panL = std::cos (angle) * 1.41421356f, panR = std::sin (angle) * 1.41421356f;
    const float g = l.gain * velGain;

    if (l.kind == LayerKind::Matter)
    {
        if (! matterStruck)
        {
            const int material = std::clamp (l.matterMaterial, 0, matter::kNumMaterials - 1);
            voice.triggerExcitation (matter::materialTable()[(size_t) material], l.matterHardness);
            matterStruck = true;
        }
        std::fill (tmpL.begin(), tmpL.begin() + n, 0.0f);
        std::fill (tmpR.begin(), tmpR.begin() + n, 0.0f);
        voice.render (tmpL.data(), tmpR.data(), n);
        for (int i = 0; i < n; ++i)
        {
            const float a = tmpL[(size_t) i] * g * panL, b = tmpR[(size_t) i] * g * panR;
            dryL[offset + i] += a;   dryR[offset + i] += b;
            sendL[offset + i] += a * l.reverbSend;
            sendR[offset + i] += b * l.reverbSend;
        }
        if (! voice.isActive())
            active = false;
        return;
    }

    // Normalised positions at the start and end of the rendered part.
    const float local0 = static_cast<float> (blockStart + offset - startSample);
    const float dur = static_cast<float> (durationSamples);
    const float u0 = local0 / dur;
    const float u1 = (local0 + static_cast<float> (n)) / dur;

    const float v0 = l.volume.evaluate (u0), v1 = l.volume.evaluate (u1);
    const float p0 = l.pitch.evaluate (u0),  p1 = l.pitch.evaluate (u1);
    const float f0 = l.baseHz * std::exp2 (p0 / 12.0f);
    const float f1 = l.baseHz * std::exp2 (p1 / 12.0f);

    if (l.kind == LayerKind::Noise || l.kind == LayerKind::SawStack)
    {
        const float cutoffHz = std::exp2 (l.cutoff.evaluate (0.5f * (u0 + u1)));
        filterL.setCoefficients (cutoffHz, l.resonance, sampleRate);
        filterR.setCoefficients (cutoffHz, l.resonance, sampleRate);
    }

    const float inv = 1.0f / static_cast<float> (n);
    for (int i = 0; i < n; ++i)
    {
        const float t = static_cast<float> (i) * inv;
        const float vol = lerpf (v0, v1, t) * g;
        float right = 0.0f;
        const float left = renderSample (lerpf (f0, f1, t), right);
        const float a = left * vol * panL, b = right * vol * panR;
        dryL[offset + i] += a;   dryR[offset + i] += b;
        sendL[offset + i] += a * l.reverbSend;
        sendR[offset + i] += b * l.reverbSend;
    }

    if (u1 >= 1.0f)
        active = false;
}

// ============================================================================
// EventEngine
// ============================================================================

void EventEngine::prepare (const ProcessSpec& spec)
{
    sampleRate = static_cast<float> (spec.sampleRate);
    for (int s = 0; s < matter::kNumShapes; ++s)
        (void) matter::shapeModes (static_cast<matter::ShapeId> (s));   // build tables off the audio thread

    for (auto& slot : slots)
        for (auto& p : slot.players)
            p.prepare (sampleRate);

    reverb.prepare (sampleRate);
    fadeStep = 1.0f / (0.01f * sampleRate);   // 10 ms steal fade
    gainRampSteps = std::max (1, static_cast<int> (0.02f * sampleRate / LayerPlayer::kSubBlock));
    reset();
}

void EventEngine::reset() noexcept
{
    for (auto& slot : slots)
    {
        slot.active = false;
        slot.fading = false;
        for (auto& p : slot.players)
            p.stop();
    }
    reverb.reset();
    gainRamp.reset (gainRamp.targetValue() > 0.0f ? gainRamp.targetValue() : dbToGain (-6.0f));
}

void EventEngine::setGainDb (float db) noexcept
{
    gainRamp.setTarget (dbToGain (clampf (db, -60.0f, 12.0f)), gainRampSteps);
}

void EventEngine::trigger (float transposeSemis, float velocity) noexcept
{
    // At most kMaxEvents audible events: the oldest fades out (10 ms) in its own
    // slot while the new event starts in a free one, so stealing never clicks.
    int audible = 0;
    for (const auto& s : slots)
        if (s.active && ! s.fading)
            ++audible;

    if (audible >= kMaxEvents)
    {
        Slot* oldest = nullptr;
        for (auto& s : slots)
            if (s.active && ! s.fading && (oldest == nullptr || s.order < oldest->order))
                oldest = &s;
        if (oldest != nullptr)
            oldest->fading = true;
    }

    Slot* target = nullptr;
    for (auto& s : slots)
        if (! s.active) { target = &s; break; }

    if (target == nullptr)   // every slot busy fading: reuse the quietest fade
        for (auto& s : slots)
            if (s.fading && (target == nullptr || s.fadeGain < target->fadeGain))
                target = &s;
    if (target == nullptr)
        return;

    GeneratorMacros m = macros;
    m.tuneSemis += transposeSemis;
    ++triggerCounter;
    const uint64_t eventSeed = seed + triggerCounter * 0x9e3779b97f4a7c15ULL;
    buildEvent (generator, m, eventSeed, target->event);

    const float velGain = std::pow (clampf (velocity, 0.0f, 1.0f), 1.2f);
    for (int i = 0; i < kMaxLayers; ++i)
    {
        auto& p = target->players[(size_t) i];
        if (i < target->event.numLayers)
            p.start (&target->event.layers[(size_t) i], eventSeed + (uint64_t) i * 7919u, velGain);
        else
            p.stop();
    }

    reverb.setDecay (target->event.reverbT60, target->event.reverbTone);
    target->active = true;
    target->fading = false;
    target->fadeGain = 1.0f;
    target->order = triggerCounter;
    lastSlot = static_cast<int> (target - slots.data());
}

void EventEngine::stopAll() noexcept
{
    for (auto& s : slots)
        if (s.active)
            s.fading = true;
}

void EventEngine::process (StereoView out) noexcept
{
    constexpr int kSub = LayerPlayer::kSubBlock;
    std::array<float, kSub> dryL {}, dryR {}, sendL {}, sendR {}, slotL {}, slotR {}, slotSL {}, slotSR {};

    int done = 0;
    while (done < out.numSamples)
    {
        const int n = std::min (kSub, out.numSamples - done);
        std::fill (dryL.begin(), dryL.begin() + n, 0.0f);
        std::fill (dryR.begin(), dryR.begin() + n, 0.0f);
        std::fill (sendL.begin(), sendL.begin() + n, 0.0f);
        std::fill (sendR.begin(), sendR.begin() + n, 0.0f);

        for (auto& s : slots)
        {
            if (! s.active)
                continue;

            std::fill (slotL.begin(), slotL.begin() + n, 0.0f);
            std::fill (slotR.begin(), slotR.begin() + n, 0.0f);
            std::fill (slotSL.begin(), slotSL.begin() + n, 0.0f);
            std::fill (slotSR.begin(), slotSR.begin() + n, 0.0f);

            bool anyActive = false;
            for (auto& p : s.players)
            {
                if (! p.isActive())
                    continue;
                p.render (slotL.data(), slotR.data(), slotSL.data(), slotSR.data(), n);
                anyActive = anyActive || p.isActive();
            }

            for (int i = 0; i < n; ++i)
            {
                if (s.fading)
                    s.fadeGain = std::max (0.0f, s.fadeGain - fadeStep);
                const float fg = s.fadeGain;
                dryL[(size_t) i] += slotL[(size_t) i] * fg;
                dryR[(size_t) i] += slotR[(size_t) i] * fg;
                sendL[(size_t) i] += slotSL[(size_t) i] * fg;
                sendR[(size_t) i] += slotSR[(size_t) i] * fg;
            }

            if (! anyActive || (s.fading && s.fadeGain <= 0.0f))
            {
                s.active = false;
                s.fading = false;
                for (auto& p : s.players)
                    p.stop();
            }
        }

        reverb.process (sendL.data(), sendR.data(), dryL.data(), dryR.data(), n);

        const float g0 = gainRamp.value();
        const float g1 = gainRamp.next();
        const float step = (g1 - g0) / static_cast<float> (n);
        float g = g0;
        for (int i = 0; i < n; ++i)
        {
            g += step;
            out.left[done + i]  += dryL[(size_t) i] * g;
            out.right[done + i] += dryR[(size_t) i] * g;
        }
        done += n;
    }
}

int EventEngine::activeEventCount() const noexcept
{
    int c = 0;
    for (const auto& s : slots)
        if (s.active && ! s.fading)
            ++c;
    return c;
}

} // namespace monolith::events
