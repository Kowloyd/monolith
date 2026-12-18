#include "monolith/sample/SampleEngine.h"
#include "TransformSlot.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace monolith::sample
{

// ============================================================================
// Names, data
// ============================================================================

const char* loopModeName (LoopMode m) noexcept
{
    switch (m)
    {
        case LoopMode::Off:                 return "Off";
        case LoopMode::Forward:             return "Forward";
        case LoopMode::PingPong:            return "Ping-Pong";
        case LoopMode::ForwardUntilRelease: return "Until Release";
        case LoopMode::Count:               break;
    }
    return "";
}

const char* playModeName (PlayMode m) noexcept
{
    switch (m)
    {
        case PlayMode::Classic:  return "Classic";
        case PlayMode::Granular: return "Granular";
        case PlayMode::Stretch:  return "Stretch";
        case PlayMode::Scan:     return "Scan";
        case PlayMode::Scrub:    return "Scrub";
        case PlayMode::Fold:     return "Fold";
        case PlayMode::Morph:    return "Morph";
        case PlayMode::Count:    break;
    }
    return "";
}

const char* grainShapeName (GrainShape g) noexcept
{
    switch (g)
    {
        case GrainShape::Smooth:     return "Smooth";
        case GrainShape::Flat:       return "Flat";
        case GrainShape::Percussive: return "Percussive";
        case GrainShape::Count:      break;
    }
    return "";
}

const char* interpolationName (Interpolation i) noexcept
{
    switch (i)
    {
        case Interpolation::Linear: return "Linear";
        case Interpolation::Cubic:  return "Cubic";
        case Interpolation::Sinc:   return "Sinc (best)";
        case Interpolation::Count:  break;
    }
    return "";
}

std::shared_ptr<SampleData> SampleData::fromChannels (const float* const* channels, int numCh, int len,
                                                      double rate, std::string name, std::string path)
{
    auto s = std::make_shared<SampleData>();
    s->name = std::move (name);
    s->path = std::move (path);
    s->sampleRate = rate;
    s->numChannels = std::clamp (numCh, 1, 2);
    s->length = std::max (0, len);
    for (int c = 0; c < s->numChannels; ++c)
    {
        s->data[c].assign ((size_t) (s->length + 2 * kPad), 0.0f);
        if (s->length > 0)
            std::memcpy (s->data[c].data() + kPad, channels[c], sizeof (float) * (size_t) s->length);
    }
    s->computeHash();
    return s;
}

void SampleData::computeHash() noexcept
{
    uint64_t h = 1469598103934665603ULL;
    auto mix = [&h] (uint64_t v)
    {
        for (int b = 0; b < 8; ++b)
        {
            h ^= (v >> (8 * b)) & 0xffu;
            h *= 1099511628211ULL;
        }
    };
    mix ((uint64_t) length);
    mix ((uint64_t) numChannels);
    for (int i = 0; i < length; ++i)
        for (int c = 0; c < numChannels; ++c)
        {
            const float v = clampf (channel (c)[i], -1.0f, 1.0f);
            const auto q = (int16_t) std::lround (v * 32767.0f);
            h ^= (uint64_t) (uint16_t) q;
            h *= 1099511628211ULL;
        }
    hash = h;
}

float SampleData::peak() const noexcept
{
    float p = 0.0f;
    for (int c = 0; c < numChannels; ++c)
        for (int i = 0; i < length; ++i)
            p = std::max (p, std::fabs (channel (c)[i]));
    return p;
}

// ============================================================================
// Windowed-sinc tables: 16 taps (-7..+8), 512 phases, cutoffs for pitching up.
// Cutoff 1.0 at phase 0 is an exact unit impulse, so integer positions return
// the source sample unchanged.
// ============================================================================

namespace
{
constexpr int kTaps = 16, kCentre = 7, kPhases = 512;
constexpr int kNumCutoffs = 9;
constexpr float kCutoffs[kNumCutoffs] = { 1.0f, 0.84f, 0.71f, 0.59f, 0.5f, 0.42f, 0.35f, 0.3f, 0.25f };

struct SincTables
{
    std::vector<float> t;   // [cutoff][phase 0..kPhases][tap]

    SincTables()
    {
        t.resize ((size_t) (kNumCutoffs * (kPhases + 1) * kTaps));
        auto bessel0 = [] (double x)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 30; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
            return sum;
        };
        const double beta = 7.0, i0b = bessel0 (beta);
        for (int ci = 0; ci < kNumCutoffs; ++ci)
            for (int ph = 0; ph <= kPhases; ++ph)
            {
                const double frac = (double) ph / kPhases;
                double row[kTaps], sum = 0.0;
                for (int j = 0; j < kTaps; ++j)
                {
                    const double x = (double) (j - kCentre) - frac;   // distance from the read position
                    const double c = kCutoffs[ci];
                    const double arg = 3.14159265358979323846 * c * x;
                    const double sinc = std::fabs (arg) < 1.0e-12 ? 1.0 : std::sin (arg) / arg;
                    const double r = x / 8.0;
                    const double w = std::fabs (r) < 1.0 ? bessel0 (beta * std::sqrt (1.0 - r * r)) / i0b : 0.0;
                    row[j] = c * sinc * w;
                    sum += row[j];
                }
                for (int j = 0; j < kTaps; ++j)
                    t[(size_t) ((ci * (kPhases + 1) + ph) * kTaps + j)] = (float) (row[j] / sum);
            }
        // Exact identity for cutoff 1.0 at the integer positions (phase 0 and the wrap at kPhases).
        for (const int ph : { 0, kPhases })
            for (int j = 0; j < kTaps; ++j)
                t[(size_t) (ph * kTaps + j)] = (j == kCentre + (ph == kPhases ? 1 : 0)) ? 1.0f : 0.0f;
    }

    const float* row (int cutoff, int phase) const noexcept
    {
        return t.data() + (size_t) ((cutoff * (kPhases + 1) + phase) * kTaps);
    }

    static const SincTables& get() { static const SincTables s; return s; }
};

int cutoffIndexFor (float step) noexcept
{
    if (step <= 1.0001f)
        return 0;
    const float c = 1.0f / step;
    for (int i = 0; i < kNumCutoffs; ++i)
        if (kCutoffs[i] <= c * 1.02f)
            return i;
    return kNumCutoffs - 1;
}
} // namespace

// ============================================================================
// SampleVoice
// ============================================================================

void SampleVoice::start (const SampleInstrument* inst, const Zone* z, int newNote, float vel, int newGroup,
                         const SampleParams& p, uint64_t newOrder, TransformSlot* newSlot, const Zone* newZoneB) noexcept
{
    slot = newSlot;
    zoneB = newZoneB;
    (void) SincTables::get();
    instrument = inst;
    zone = z;
    note = newNote;
    velocity = clampf (vel, 0.0f, 1.0f);
    group = newGroup;
    order = newOrder;
    bend = 0.0f;
    active = true;
    released = false;
    fading = false;
    sustainHeld = false;
    fadeGain = 1.0f;
    dir = 1;

    const int s = std::clamp (z->start, 0, std::max (0, z->endSample() - 1));
    const int e = z->endSample();
    const float offset = clampf (p.startOffset + p.modStart, 0.0f, 0.999f);
    pos = (double) s + (double) offset * (double) (e - s);

    env.reset();
    env.gate (true);
    ampPrev = p.attack <= 0.0f ? 1.0f : 0.0f;   // instant attack: full level from the first sample

    // Granular state: an empty cloud; the first grain starts at once.
    for (auto& g : grains) g.active = false;
    playhead = 0.0;
    grainCountdown = 0.0f;
    rng.seedWith (0x6772616eULL + newOrder * 2654435761ULL);

    // Transform state.
    phase = 0.0;
    scrubPos = 0.0;
    smoothedCentre = -1.0;
    foldDir = 1;
    dcInL = dcInR = dcOutL = dcOutR = 0.0f;
    scrubGain = 0.0f;
    if (p.mode == PlayMode::Fold)
        pos = (double) z->start + (double) clampf (p.transform.position + p.modStart, 0.0f, 1.0f) * (double) std::max (1, e - s - 1);
    if (p.mode == PlayMode::Morph)
    {
        pos = (double) z->start;
        phase = newZoneB != nullptr ? (double) newZoneB->start : (double) z->start;
    }
    if (slot != nullptr)
    {
        slot->stretchStarted = false;
        if (p.mode == PlayMode::Morph)
            slot->resetMorph();
        if (p.mode == PlayMode::Scan)
            slot->resetScan();
    }
}

void SampleVoice::steal() noexcept
{
    if (! active || fading)
        return;
    fading = true;
    fadeStep = 1.0f / (0.005f * outRate);
}

float SampleVoice::read (const float* d, double position, Interpolation mode, float step) const noexcept
{
    const int i = (int) std::floor (position);
    const float f = (float) (position - (double) i);
    switch (mode)
    {
        case Interpolation::Linear:
            return d[i] + (d[i + 1] - d[i]) * f;
        case Interpolation::Cubic:
        {
            // Catmull-Rom (Hermite): exact at the sample points.
            const float y0 = d[i - 1], y1 = d[i], y2 = d[i + 1], y3 = d[i + 2];
            const float c1 = 0.5f * (y2 - y0);
            const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((c3 * f + c2) * f + c1) * f + y1;
        }
        case Interpolation::Sinc:
        case Interpolation::Count:
        {
            const auto& tables = SincTables::get();
            const int ci = cutoffIndexFor (step);
            const float pf = f * (float) kPhases;
            const int p0 = std::min ((int) pf, kPhases - 1);
            const float w = pf - (float) p0;
            const float* r0 = tables.row (ci, p0);
            const float* r1 = tables.row (ci, p0 + 1);
            const float* x = d + i - kCentre;
            float acc = 0.0f;
            if (w <= 0.0f)
                for (int j = 0; j < kTaps; ++j) acc += x[j] * r0[j];
            else
                for (int j = 0; j < kTaps; ++j) acc += x[j] * (r0[j] + w * (r1[j] - r0[j]));
            return acc;
        }
    }
    return 0.0f;
}

void SampleVoice::render (float* outL, float* outR, int n, const SampleParams& p, float globalBend) noexcept
{
    if (! active || zone == nullptr || ! zone->sample)
    {
        active = false;
        return;
    }
    const SampleData& s = *zone->sample;

    const float dt = (float) n / outRate;
    const float amp = env.tick (p.attack, p.decay, p.sustain, p.release, dt);
    const float semis = (float) note + bend + globalBend + p.transpose + p.modPitchSemis - (float) zone->root
                      + (zone->tuneCents + p.fine) / 100.0f;
    const float step = std::exp2 (semis / 12.0f) * (float) (s.sampleRate / (double) outRate);

    const float velGain = 1.0f - clampf (p.velocity, 0.0f, 1.0f) * (1.0f - velocity);
    const float gain = dbToGain (zone->gainDb + p.gainDb) * velGain;
    const float pan = clampf (zone->pan, -1.0f, 1.0f);
    const float gl = gain * (pan > 0.0f ? 1.0f - pan : 1.0f), gr = gain * (pan < 0.0f ? 1.0f + pan : 1.0f);

    const int end = zone->endSample();
    const int ls = std::clamp (zone->loopStart, zone->start, std::max (zone->start, end - 1));
    const int le = std::clamp (zone->loopEndSample(), ls, end);
    const bool hasLoop = zone->loop != LoopMode::Off && le - ls >= 2;
    const int xf = std::clamp (zone->crossfade, 0, std::min (le - ls, ls - zone->start));
    if (p.mode != PlayMode::Classic && p.mode != PlayMode::Granular)
    {
        renderTransform (outL, outR, n, p, semis, ampPrev, (amp - ampPrev) / (float) n, gl, gr);
        ampPrev = amp;
        if (released && ! env.isActive())
            active = false;
        return;
    }
    if (p.mode == PlayMode::Granular)
    {
        renderGranular (outL, outR, n, p, semis, ampPrev, (amp - ampPrev) / (float) n, gl, gr);
        ampPrev = amp;
        if (released && ! env.isActive())
            active = false;
        return;
    }

    const bool endIsCut = end < s.length;
    const float* dl = s.channel (0);
    const float* dr = s.channel (1);
    const bool stereo = s.numChannels > 1;
    const float ampStep = (amp - ampPrev) / (float) n;
    float a = ampPrev;

    for (int i = 0; i < n && active; ++i)
    {
        float l = read (dl, pos, p.interpolation, step);
        float r = stereo ? read (dr, pos, p.interpolation, step) : l;

        const bool looping = hasLoop && (zone->loop != LoopMode::ForwardUntilRelease || ! released);
        if (looping && xf > 0 && zone->loop != LoopMode::PingPong && pos >= (double) (le - xf))
        {
            // Equal-power crossfade into the loop start region.
            const float t = (float) ((pos - (double) (le - xf)) / (double) xf);
            const double other = pos - (double) (le - ls);
            const float ca = std::cos (0.5f * kPi * t), cb = std::sin (0.5f * kPi * t);
            l = l * ca + read (dl, other, p.interpolation, step) * cb;
            r = r * ca + (stereo ? read (dr, other, p.interpolation, step) : read (dl, other, p.interpolation, step)) * cb;
        }

        float g = a;
        a += ampStep;
        if (! looping && endIsCut)
        {
            const double remaining = (double) end - pos;   // short fade before a cut end marker
            if (remaining < 64.0)
                g *= (float) std::max (0.0, remaining / 64.0);
        }
        if (fading)
        {
            fadeGain -= fadeStep;
            if (fadeGain <= 0.0f) { fadeGain = 0.0f; active = false; }
            g *= fadeGain;
        }
        outL[i] += l * g * gl;
        outR[i] += r * g * gr;

        pos += (double) step * dir;
        if (looping)
        {
            if (zone->loop == LoopMode::PingPong)
            {
                if (dir > 0 && pos >= (double) le) { pos = 2.0 * le - pos - 1.0e-6; dir = -1; }
                else if (dir < 0 && pos < (double) ls) { pos = 2.0 * ls - pos; dir = 1; }
            }
            else if (pos >= (double) le)
                pos -= (double) (le - ls);
        }
        else if (dir < 0 && pos < (double) zone->start)
            dir = 1;   // a ping-pong loop that was left (release): carry on forward
        else if (pos >= (double) end)
            active = false;
    }
    ampPrev = amp;

    if (released && ! env.isActive())
        active = false;
}

void SampleVoice::renderGranular (float* outL, float* outR, int n, const SampleParams& p, float semis, float a,
                                  float ampStep, float gl, float gr) noexcept
{
    const SampleData& s = *zone->sample;
    const auto& g = p.granular;
    const int zs = zone->start, ze = zone->endSample();
    const int len = std::max (2, ze - zs);
    const double srRatio = s.sampleRate / (double) outRate;
    const float baseStep = std::exp2 (semis / 12.0f) * (float) srRatio;
    const int grainLen = std::max (16, (int) (clampf (g.sizeMs, 5.0f, 1000.0f) * 0.001f * outRate));
    const float density = clampf (g.density, 0.5f, 500.0f);
    const float interval = outRate / density;
    const double scanStep = (double) clampf (g.scan, -4.0f, 4.0f) * srRatio;
    const float spray = clampf (g.spray, 0.0f, 1.0f);
    const float pitchRand = clampf (g.pitchRandom, 0.0f, 2400.0f) / 1200.0f;
    const float panSpread = clampf (g.panSpread, 0.0f, 1.0f);
    const float reverse = clampf (g.reverse, 0.0f, 1.0f);

    // Level: grains add up roughly like uncorrelated signals, so divide by the square root of
    // the overlap (scaled by the window's mean square); sparse clouds keep their peaks.
    const float meanSquare = g.shape == GrainShape::Flat ? 0.8f : g.shape == GrainShape::Percussive ? 0.25f : 0.375f;
    const float overlap = density * (float) grainLen / outRate;
    const float norm = std::min (1.0f, 1.0f / std::sqrt (std::max (1.0e-3f, overlap * meanSquare)));

    auto window = [&g] (float t)
    {
        switch (g.shape)
        {
            case GrainShape::Flat:
                if (t < 0.125f) return 0.5f - 0.5f * std::cos (kPi * t / 0.125f);
                if (t > 0.875f) return 0.5f - 0.5f * std::cos (kPi * (1.0f - t) / 0.125f);
                return 1.0f;
            case GrainShape::Percussive:
                return t < 0.03f ? t / 0.03f : std::exp (-4.0f * (t - 0.03f) / 0.97f) * (1.0f - std::pow (t, 8.0f));
            case GrainShape::Smooth:
            case GrainShape::Count:
                break;
        }
        return 0.5f - 0.5f * std::cos (2.0f * kPi * t);
    };

    const float* dl = s.channel (0);
    const float* dr = s.channel (1);
    const bool stereo = s.numChannels > 1;
    const float centre = clampf (g.position + p.modStart, 0.0f, 1.0f);

    for (int i = 0; i < n; ++i)
    {
        // The position travels (scan) and wraps inside the zone.
        playhead += scanStep;
        if (playhead >= (double) len) playhead -= (double) len;
        if (playhead < 0.0) playhead += (double) len;

        grainCountdown -= 1.0f;
        if (grainCountdown <= 0.0f)
        {
            grainCountdown += interval * (0.8f + 0.4f * rng.nextFloat());   // a little jitter avoids a buzz
            for (auto& gr0 : grains)
                if (! gr0.active)
                {
                    double at = (double) zs + std::fmod ((double) centre * len + playhead, (double) len)
                              + (double) (spray * (float) len * rng.nextBipolar());
                    at = std::clamp (at, (double) zs, (double) (ze - 1));
                    float step = baseStep * (pitchRand > 0.0f ? std::exp2 (pitchRand * rng.nextBipolar()) : 1.0f);
                    if (reverse > 0.0f && rng.nextFloat() < reverse)
                        step = -step;
                    const float pan = panSpread * rng.nextBipolar();
                    gr0 = { at, (double) step, 0, grainLen, pan > 0.0f ? 1.0f - pan : 1.0f, pan < 0.0f ? 1.0f + pan : 1.0f, true };
                    break;
                }
        }

        float l = 0.0f, r = 0.0f;
        for (auto& gr0 : grains)
        {
            if (! gr0.active)
                continue;
            if (gr0.pos >= (double) zs && gr0.pos < (double) (ze - 1))
            {
                const float w = window ((float) gr0.age / (float) gr0.length);
                const float xl = read (dl, gr0.pos, Interpolation::Cubic, 1.0f);
                const float xr = stereo ? read (dr, gr0.pos, Interpolation::Cubic, 1.0f) : xl;
                l += xl * w * gr0.gainL;
                r += xr * w * gr0.gainR;
            }
            gr0.pos += gr0.step;
            if (++gr0.age >= gr0.length)
                gr0.active = false;
        }

        float gain = a * norm;
        a += ampStep;
        if (fading)
        {
            fadeGain -= fadeStep;
            if (fadeGain <= 0.0f) { fadeGain = 0.0f; active = false; }
            gain *= fadeGain;
        }
        outL[i] += l * gain * gl;
        outR[i] += r * gain * gr;
    }
    pos = (double) zs + std::fmod ((double) centre * len + playhead, (double) len);   // for the waveform's playhead
}

// ============================================================================
// SampleEngine
// ============================================================================

bool SampleEngine::PtrQueue::push (SampleInstrument* p) noexcept
{
    const int h = head.load (std::memory_order_relaxed);
    const int next = (h + 1) % kSize;
    if (next == tail.load (std::memory_order_acquire))
        return false;
    slots[(size_t) h] = p;
    head.store (next, std::memory_order_release);
    return true;
}

SampleInstrument* SampleEngine::PtrQueue::pop() noexcept
{
    const int t = tail.load (std::memory_order_relaxed);
    if (t == head.load (std::memory_order_acquire))
        return nullptr;
    SampleInstrument* p = slots[(size_t) t];
    tail.store ((t + 1) % kSize, std::memory_order_release);
    return p;
}

SampleEngine::SampleEngine()
{
    (void) SincTables::get();
}

SampleEngine::~SampleEngine()
{
    // Audio has stopped by now: everything left can go.
    delete current;
    for (auto* r : retiring) delete r;
    while (auto* p = incoming.pop()) delete p;
    while (auto* p = outgoing.pop()) delete p;
}

void SampleEngine::prepare (float sr)
{
    // The transform pool (time stretch, spectral morph) is built here, never on the audio thread.
    if (transformPool.empty() || sr != sampleRate)
    {
        transformPool.clear();
        for (int i = 0; i < kTransformSlots; ++i)
        {
            transformPool.push_back (std::make_unique<TransformSlot>());
            transformPool.back()->prepare (sr);
        }
    }
    for (auto& slotPtr : transformPool)
        slotPtr->inUse = false;
    sampleRate = sr;
    for (auto& v : voices)
        v.prepare (sr);
    groupBend.fill (0.0f);
    rrCounter.fill (0);
    globalBend = 0.0f;
    sustain = false;
}

bool SampleEngine::submit (SampleInstrument* instrument) noexcept
{
    return instrument != nullptr && incoming.push (instrument);
}

void SampleEngine::collectGarbage()
{
    while (auto* p = outgoing.pop())
        delete p;
}

void SampleEngine::pickUpNewInstrument() noexcept
{
    for (;;)
    {
        auto free = std::find (retiring.begin(), retiring.end(), nullptr);
        if (free == retiring.end())
            return;   // the previous instruments are still playing: wait
        SampleInstrument* next = incoming.pop();
        if (next == nullptr)
            return;
        *free = current;   // may be null: harmless
        current = next;
    }
}

void SampleEngine::retireUnused() noexcept
{
    for (auto& r : retiring)
    {
        if (r == nullptr)
            continue;
        bool used = false;
        for (const auto& v : voices)
            if (v.isActive() && v.getInstrument() == r) { used = true; break; }
        if (! used && outgoing.push (r))
            r = nullptr;
    }
}

int SampleEngine::findVoice() noexcept
{
    int activeCount = 0;
    for (const auto& v : voices)
        if (v.isActive() && ! v.isFading())
            ++activeCount;

    if (activeCount >= kMaxPolyphony)
    {
        SampleVoice* victim = nullptr;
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

int SampleEngine::noteOn (int note, float velocity, int group) noexcept
{
    pickUpNewInstrument();   // a note in the very block an instrument arrives plays it
    if (current == nullptr || note < 0 || note > 127)
        return 0;
    if (velocity <= 0.0f)
    {
        noteOff (note, group);
        return 0;
    }
    const int vel = std::clamp ((int) std::lround (velocity * 127.0f), 1, 127);
    auto matches = [&] (const Zone& z)
    {
        return z.sample && z.sample->length > 0 && note >= z.keyLo && note <= z.keyHi && vel >= z.velLo && vel <= z.velHi;
    };
    auto startZone = [&] (const Zone& z)
    {
        const int index = findVoice();
        if (index < 0)
            return false;
        auto& v = voices[(size_t) index];
        if (auto* old = v.getSlot()) { old->inUse = false; v.dropSlot(); }   // a recycled fading voice

        // Stretch and Morph borrow a heavy processor; without a free one the note is skipped.
        TransformSlot* borrowed = nullptr;
        if (params.mode == PlayMode::Stretch || params.mode == PlayMode::Morph || params.mode == PlayMode::Scan)
        {
            borrowed = acquireSlot();
            if (borrowed == nullptr)
                return false;
        }
        // Morph blends with the next zone of the instrument (itself when it is the only one).
        const Zone* next = &z;
        if (current->zones.size() > 1)
        {
            const size_t i = (size_t) (&z - current->zones.data());
            next = &current->zones[(i + 1) % current->zones.size()];
        }
        v.start (current, &z, note, velocity, group, params, ++counter, borrowed, next);
        v.setBend (group > 0 ? groupBend[(size_t) (group & 15)] : 0.0f);
        return true;
    };

    int started = 0;
    // Layers: zones outside any round-robin group always play.
    for (const auto& z : current->zones)
        if (z.rrGroup == 0 && matches (z) && startZone (z))
            ++started;
    // Round-robin: one zone per group, taking turns.
    for (int g = 1; g < 16; ++g)
    {
        int count = 0;
        for (const auto& z : current->zones)
            if (z.rrGroup == g && matches (z)) ++count;
        if (count == 0)
            continue;
        const int pick = rrCounter[(size_t) g]++ % count;
        int k = 0;
        for (const auto& z : current->zones)
            if (z.rrGroup == g && matches (z) && k++ == pick)
            {
                if (startZone (z)) ++started;
                break;
            }
    }
    return started;
}

void SampleEngine::noteOff (int note, int group) noexcept
{
    for (auto& v : voices)
        if (v.isActive() && ! v.isFading() && ! v.isReleased() && v.getNote() == note && v.getGroup() == group)
        {
            if (sustain) v.sustainHeld = true;
            else         v.release();
        }
}

void SampleEngine::setSustain (bool on) noexcept
{
    sustain = on;
    if (on) return;
    for (auto& v : voices)
        if (v.isActive() && v.sustainHeld)
        {
            v.sustainHeld = false;
            v.release();
        }
}

void SampleEngine::setGroupBend (int group, float semitones) noexcept
{
    const float s = clampf (semitones, -96.0f, 96.0f);
    groupBend[(size_t) (group & 15)] = s;
    for (auto& v : voices)
        if (v.isActive() && v.getGroup() == group)
            v.setBend (s);
}

void SampleEngine::allNotesOff() noexcept
{
    for (auto& v : voices)
        v.steal();
    groupBend.fill (0.0f);
}

void SampleEngine::process (StereoView out) noexcept
{
    pickUpNewInstrument();

    for (auto& v : voices)
        for (int pos = 0; pos < out.numSamples && v.isActive(); pos += SampleVoice::kSubBlock)
        {
            const int n = std::min (SampleVoice::kSubBlock, out.numSamples - pos);
            v.render (out.left + pos, out.right + pos, n, params, globalBend);
        }

    // Voices that ended give their transform processor back.
    for (auto& v : voices)
        if (! v.isActive() && v.getSlot() != nullptr)
        {
            v.getSlot()->inUse = false;
            v.dropSlot();
        }

    retireUnused();

    // Newest voice for the waveform's playhead.
    const SampleVoice* newest = nullptr;
    for (const auto& v : voices)
        if (v.isActive() && ! v.isFading() && (newest == nullptr || v.getOrder() > newest->getOrder()))
            newest = &v;
    if (newest != nullptr && newest->getZone() != nullptr && newest->getInstrument() == current && current != nullptr)
    {
        const auto* z = newest->getZone();
        uiZoneIndex.store ((int) (z - current->zones.data()));
        uiPlayPosition.store (z->length() > 0 ? (float) (newest->getPosition() / (double) z->length()) : -1.0f);
    }
    else
        uiPlayPosition.store (-1.0f);
}

int SampleEngine::activeVoiceCount() const noexcept
{
    int c = 0;
    for (const auto& v : voices)
        if (v.isActive() && ! v.isFading())
            ++c;
    return c;
}

} // namespace monolith::sample
