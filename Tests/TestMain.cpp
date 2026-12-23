// MONOLITH — DSP test suite (no external framework).
// Every test measures real behaviour of the compiled engine.

#include "monolith/core/ChannelStrip.h"
#include "monolith/core/FdnReverb.h"
#include "monolith/core/Filters.h"
#include "monolith/core/Modulation.h"
#include "monolith/core/Spectral.h"
#include "monolith/core/CemOsc.h"
#include "monolith/core/Oversampling.h"
#include "monolith/core/Limiter.h"
#include "monolith/core/SoftClip.h"
#include "monolith/events/EventEngine.h"
#include "monolith/matter/MatterEngine.h"
#include "monolith/analog/AnalogEngine.h"
#include "monolith/analog/BodyLink.h"
#include "monolith/sample/SampleEngine.h"
#include "monolith/core/SampleFx.h"
#include "monolith/supersaw/SuperSawEngine.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <new>
#include <string>
#include <vector>

using namespace monolith;
using namespace monolith::matter;
using namespace monolith::events;

// ---------------------------------------------------------------------------
// Allocation tracking: any allocation while gInAudio is set is a failure.
// ---------------------------------------------------------------------------
static std::atomic<bool> gInAudio { false };
static std::atomic<long> gAudioAllocations { 0 };

void* operator new (std::size_t size)
{
    if (gInAudio.load (std::memory_order_relaxed))
        gAudioAllocations.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (size == 0 ? 1 : size))
        return p;
    throw std::bad_alloc();
}
void  operator delete (void* p) noexcept              { std::free (p); }
void  operator delete (void* p, std::size_t) noexcept { std::free (p); }

// ---------------------------------------------------------------------------
// Minimal harness
// ---------------------------------------------------------------------------
static int gFailures = 0, gChecks = 0;

#define CHECK(cond, ...)                                                        \
    do {                                                                        \
        ++gChecks;                                                              \
        if (! (cond)) {                                                         \
            ++gFailures;                                                        \
            std::printf ("    FAIL %s:%d: %s — ", __FILE__, __LINE__, #cond);   \
            std::printf (__VA_ARGS__);                                          \
            std::printf ("\n");                                                 \
        }                                                                       \
    } while (0)

struct Rendered { std::vector<float> l, r; };

static Rendered render (MatterEngine& e, int numSamples, int block = 256)
{
    Rendered out;
    out.l.assign ((size_t) numSamples, 0.0f);
    out.r.assign ((size_t) numSamples, 0.0f);
    for (int pos = 0; pos < numSamples; pos += block)
    {
        const int n = std::min (block, numSamples - pos);
        gInAudio = true;
        e.process ({ out.l.data() + pos, out.r.data() + pos, n });
        gInAudio = false;
    }
    return out;
}

static double goertzelPower (const std::vector<float>& x, size_t start, size_t len, double freq, double sr)
{
    const double w = 2.0 * 3.14159265358979323846 * freq / sr;
    const double c = 2.0 * std::cos (w);
    double s1 = 0.0, s2 = 0.0;
    for (size_t i = 0; i < len; ++i)
    {
        // Hann window to keep neighbouring modes apart.
        const double win = 0.5 - 0.5 * std::cos (2.0 * 3.14159265358979323846 * (double) i / (double) (len - 1));
        const double s = x[start + i] * win + c * s1 - s2;
        s2 = s1;
        s1 = s;
    }
    return s1 * s1 + s2 * s2 - c * s1 * s2;
}

static double peakFrequencyNear (const std::vector<float>& x, double expected, double sr)
{
    double best = expected, bestPow = -1.0;
    for (double f = expected * 0.97; f <= expected * 1.03; f += expected * 0.0005)
    {
        const double p = goertzelPower (x, 0, x.size(), f, sr);
        if (p > bestPow) { bestPow = p; best = f; }
    }
    return best;
}

static double rms (const std::vector<float>& x, size_t start, size_t len)
{
    double s = 0.0;
    for (size_t i = start; i < start + len && i < x.size(); ++i)
        s += (double) x[i] * x[i];
    return std::sqrt (s / (double) len);
}

static MatterParams baseParams()
{
    MatterParams p;
    p.materialA = (int) MaterialId::Steel;
    p.materialB = (int) MaterialId::Steel;
    p.shape = (int) ShapeId::Bar;
    p.hardness = 1.0f;
    p.position = 0.3f;
    p.width = 0.0f;
    p.gainDb = 0.0f;
    p.numModes = 64;
    return p;
}

static void prepared (MatterEngine& e, double sr, const MatterParams& p)
{
    e.prepare ({ sr, 512 });
    e.setParams (p);
    e.reset();
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

static void testModeFrequencies (double sr)
{
    const auto p = baseParams();
    MatterEngine e;
    prepared (e, sr, p);
    e.noteOn (57, 1.0f);                                // A3 = 220 Hz
    const auto out = render (e, (int) (2.0 * sr));

    const auto& bar = shapeModes (ShapeId::Bar);
    const auto& steel = materialTable()[(size_t) MaterialId::Steel];
    for (int k = 0; k < 4; ++k)
    {
        const double expected = 220.0 * steel.speed * std::pow (bar.ratio[(size_t) k], 1.0 + steel.inharmonicity);
        const double measured = peakFrequencyNear (out.l, expected, sr);
        const double errPct = 100.0 * std::fabs (measured - expected) / expected;
        CHECK (errPct < 1.0, "sr %.0f mode %d expected %.2f Hz measured %.2f Hz (%.3f %%)", sr, k, expected, measured, errPct);
    }
}

static void testMaterialDecay()
{
    const double sr = 48000.0;
    auto p = baseParams();

    MatterEngine steel;
    prepared (steel, sr, p);
    steel.noteOn (60, 1.0f);
    const auto s = render (steel, (int) (2.0 * sr));
    const double sPeak = rms (s.l, 0, 4800), sLate = rms (s.l, 48000, 4800);
    CHECK (sLate > sPeak * 0.05, "steel should still ring after 1 s (early %.5f late %.5f)", sPeak, sLate);

    p.materialA = p.materialB = (int) MaterialId::Wood;
    MatterEngine wood;
    prepared (wood, sr, p);
    wood.noteOn (60, 1.0f);
    const auto w = render (wood, (int) (1.5 * sr));
    const double wPeak = rms (w.l, 0, 4800), wLate = rms (w.l, 48000, 4800);
    CHECK (wLate < wPeak * 0.001, "wood should be silent after 1 s (early %.5f late %.6f)", wPeak, wLate);
    CHECK (wood.activeVoiceCount() == 0, "wood voice should free itself, active=%d", wood.activeVoiceCount());
}

static void testPassiveEnergyDecay()
{
    const double sr = 48000.0;
    MatterEngine e;
    prepared (e, sr, baseParams());
    e.noteOn (60, 0.8f);
    const auto out = render (e, (int) sr);

    const size_t win = 960; // 20 ms
    double prev = rms (out.l, 960, win);
    int rises = 0;
    for (size_t pos = 960 + win; pos + win < out.l.size(); pos += win)
    {
        const double now = rms (out.l, pos, win);
        if (now > prev * 1.06) // +0.5 dB tolerance for beating between close modes
            ++rises;
        prev = now;
    }
    CHECK (rises == 0, "a passive struck body must not gain energy; %d rising windows", rises);
}

static void testStabilityRandom()
{
    const double sr = 48000.0;
    Pcg32 rng (1234);
    int bad = 0;
    float worst = 0.0f;
    for (int t = 0; t < 300; ++t)
    {
        MatterParams p;
        p.materialA = (int) (rng.nextFloat() * kNumMaterials);
        p.materialB = (int) (rng.nextFloat() * kNumMaterials);
        p.morph = rng.nextFloat();
        p.shape = (int) (rng.nextFloat() * kNumShapes);
        p.sizeSemis = rng.nextBipolar() * 36.0f;
        p.hardness = rng.nextFloat();
        p.position = rng.nextFloat();
        p.damping = 0.1f + rng.nextFloat() * 9.9f;
        p.releaseMute = rng.nextFloat();
        p.width = rng.nextFloat();
        p.gainDb = 0.0f;
        p.numModes = 4 + (int) (rng.nextFloat() * 124.0f);

        MatterEngine e;
        prepared (e, sr, p);
        for (int n = 0; n < 8; ++n)
            e.noteOn ((int) (rng.nextFloat() * 128.0f), rng.nextFloat());
        auto out = render (e, 12000, 1 + (int) (rng.nextFloat() * 700.0f));
        for (size_t i = 0; i < out.l.size(); ++i)
        {
            const float a = std::fabs (out.l[i]), b = std::fabs (out.r[i]);
            if (! std::isfinite (out.l[i]) || ! std::isfinite (out.r[i])) { ++bad; break; }
            worst = std::max (worst, std::max (a, b));
        }
    }
    CHECK (bad == 0, "%d random parameter sets produced NaN/Inf", bad);
    CHECK (worst < 8.0f, "output must stay bounded before the safety clip, worst %.3f", worst);
}

static void testMorphIsClickFree()
{
    const double sr = 48000.0;
    auto p = baseParams();
    p.materialA = (int) MaterialId::Glass;
    p.materialB = (int) MaterialId::Stone;
    p.morph = 0.0f;

    auto maxStep = [] (const std::vector<float>& x, size_t from)
    {
        float m = 0.0f;
        for (size_t i = from + 1; i < x.size(); ++i)
            m = std::max (m, std::fabs (x[i] - x[i - 1]));
        return m;
    };

    MatterEngine still;
    prepared (still, sr, p);
    still.noteOn (64, 1.0f);
    auto a1 = render (still, 4800);
    auto a2 = render (still, 9600);

    MatterEngine moving;
    prepared (moving, sr, p);
    moving.noteOn (64, 1.0f);
    auto b1 = render (moving, 4800);
    p.morph = 1.0f;                    // full Glass -> Stone sweep, smoothed over 20 ms
    moving.setParams (p);
    auto b2 = render (moving, 9600);

    const float stillStep = maxStep (a2.l, 0);
    const float movingStep = maxStep (b2.l, 0);
    CHECK (movingStep <= std::max (stillStep * 1.5f, 1.0e-4f),
           "morph must not create steps larger than the static sound (static %.5f morph %.5f)", stillStep, movingStep);
    (void) a1; (void) b1;
}

static void testDeterminism()
{
    const double sr = 48000.0;
    auto p = baseParams();
    p.materialA = (int) MaterialId::Stone;
    p.shape = (int) ShapeId::Block;
    p.width = 0.8f;

    auto run = [&]
    {
        MatterEngine e;
        prepared (e, sr, p);
        e.setSeed (42);
        e.noteOn (50, 0.7f);
        e.noteOn (57, 0.9f);
        return render (e, 24000);
    };
    const auto x = run(), y = run();
    bool same = x.l == y.l && x.r == y.r;
    CHECK (same, "same seed and input must give identical output");
}

static void testNoAllocationInAudioPath()
{
    const double sr = 48000.0;
    MatterEngine e;
    prepared (e, sr, baseParams());
    (void) render (e, 512);           // warm-up

    gAudioAllocations = 0;
    gInAudio = true;
    for (int i = 0; i < 64; ++i)
    {
        e.noteOn (36 + i, 0.5f);
        if (i % 3 == 0) e.noteOff (36 + i - 2);
        e.setPitchBend ((float) (i % 5) - 2.0f);
        auto p = baseParams();
        p.morph = (float) (i % 10) / 10.0f;
        p.materialB = i % kNumMaterials;
        e.setParams (p);
        float l[128] = {}, r[128] = {};
        e.process ({ l, r, 128 });
    }
    gInAudio = false;
    CHECK (gAudioAllocations.load() == 0, "audio path allocated %ld times", gAudioAllocations.load());
}

static void testPolyphonyLimit()
{
    const double sr = 48000.0;
    MatterEngine e;
    prepared (e, sr, baseParams());
    e.setPolyphony (8);
    int maxActive = 0;
    bool finite = true;
    for (int i = 0; i < 50; ++i)
    {
        e.noteOn (30 + i, 0.9f);
        float l[64] = {}, r[64] = {};
        e.process ({ l, r, 64 });
        for (int s = 0; s < 64; ++s)
            finite = finite && std::isfinite (l[s]) && std::isfinite (r[s]);
        maxActive = std::max (maxActive, e.activeVoiceCount());
    }
    CHECK (maxActive <= 8, "polyphony limit 8 exceeded: %d", maxActive);
    CHECK (finite, "voice stealing produced non-finite samples");
}

static void testReleaseMuteShortensTail()
{
    const double sr = 48000.0;
    auto p = baseParams();
    p.releaseMute = 1.0f;

    MatterEngine held;
    prepared (held, sr, p);
    held.noteOn (60, 1.0f);
    auto h = render (held, 24000);

    MatterEngine muted;
    prepared (muted, sr, p);
    muted.noteOn (60, 1.0f);
    (void) render (muted, 4800);
    muted.noteOff (60);
    auto m = render (muted, 19200);

    const double heldLate = rms (h.l, 19200, 4800);
    const double mutedLate = rms (m.l, 14400, 4800);
    CHECK (mutedLate < heldLate * 0.1, "note-off damping should shorten the tail (held %.5f muted %.5f)", heldLate, mutedLate);
}

static void testSafetyClip()
{
    bool ok = true;
    float prev = safetyClip (-10.0f);
    for (float x = -10.0f; x <= 10.0f; x += 0.001f)
    {
        const float y = safetyClip (x);
        ok = ok && std::fabs (y) <= 1.0f && y >= prev - 1.0e-6f;
        prev = y;
    }
    CHECK (ok, "safety clip must be monotonic and bounded to +/-1");
    CHECK (safetyClip (0.3f) == 0.3f && safetyClip (0.85f) == 0.85f, "safety clip must be transparent below -1 dBFS");
}

// ---------------------------------------------------------------------------
// Sound Event Generator
// ---------------------------------------------------------------------------

static Rendered renderEvents (EventEngine& e, int numSamples, int block = 256)
{
    Rendered out;
    out.l.assign ((size_t) numSamples, 0.0f);
    out.r.assign ((size_t) numSamples, 0.0f);
    for (int pos = 0; pos < numSamples; pos += block)
    {
        const int n = std::min (block, numSamples - pos);
        gInAudio = true;
        e.process ({ out.l.data() + pos, out.r.data() + pos, n });
        gInAudio = false;
    }
    return out;
}

static void preparedEvents (EventEngine& e, double sr, GeneratorId id, const GeneratorMacros& m)
{
    e.prepare ({ sr, 512 });
    e.setGenerator (id);
    e.setMacros (m);
    e.setGainDb (0.0f);
    e.reset();
}

static void testEventsFiniteAndBounded()
{
    Pcg32 rng (99);
    int bad = 0;
    float worst = 0.0f;
    for (int t = 0; t < 45; ++t)
    {
        GeneratorMacros m;
        m.lengthSeconds = 0.3f + rng.nextFloat() * 6.0f;
        m.tuneSemis = rng.nextBipolar() * 24.0f;
        m.intensity = rng.nextFloat();
        m.tone = rng.nextFloat();
        m.tail = rng.nextFloat();
        m.variation = rng.nextFloat();
        m.material = (int) (rng.nextFloat() * kNumMaterials);

        EventEngine e;
        preparedEvents (e, 48000.0, (GeneratorId) (t % kNumGenerators), m);
        e.trigger (rng.nextBipolar() * 12.0f, 0.3f + 0.7f * rng.nextFloat());
        const auto out = renderEvents (e, 48000 * 4, 1 + (int) (rng.nextFloat() * 600.0f));
        for (size_t i = 0; i < out.l.size(); ++i)
        {
            if (! std::isfinite (out.l[i]) || ! std::isfinite (out.r[i])) { ++bad; break; }
            worst = std::max (worst, std::max (std::fabs (out.l[i]), std::fabs (out.r[i])));
        }
    }
    CHECK (bad == 0, "%d events produced NaN/Inf", bad);
    CHECK (worst < 8.0f, "event output must stay bounded before the safety clip, worst %.3f", worst);
}

static void testRiserRises()
{
    GeneratorMacros m;
    m.lengthSeconds = 3.0f;
    m.variation = 0.0f;
    EventEngine e;
    preparedEvents (e, 48000.0, GeneratorId::Riser, m);
    e.trigger (0.0f, 1.0f);
    const auto out = renderEvents (e, 48000 * 4);
    const double early = rms (out.l, 9600, 14400);      // 0.2 .. 0.5 s
    const double late  = rms (out.l, 115200, 14400);    // 2.4 .. 2.7 s
    CHECK (late > early * 4.0, "riser must build up (early %.5f late %.5f)", early, late);
}

static void testBoomPitchFalls()
{
    GeneratorMacros m;
    m.lengthSeconds = 3.0f;
    m.variation = 0.0f;
    m.tone = 0.0f;
    m.intensity = 0.3f;
    EventEngine e;
    preparedEvents (e, 48000.0, GeneratorId::Boom, m);
    e.trigger (0.0f, 1.0f);
    const auto out = renderEvents (e, 48000 * 3);

    auto peakHz = [&] (size_t start, size_t len)
    {
        double best = 0.0, bestPow = -1.0;
        for (double f = 20.0; f <= 200.0; f += 0.5)
        {
            const double p = goertzelPower (std::vector<float> (out.l.begin() + (long) start, out.l.begin() + (long) (start + len)), 0, len, f, 48000.0);
            if (p > bestPow) { bestPow = p; best = f; }
        }
        return best;
    };
    const double early = peakHz (2400, 4800);     // 50 .. 150 ms
    const double late  = peakHz (72000, 24000);   // 1.5 .. 2.0 s
    CHECK (early > late * 1.25, "boom pitch must fall (early %.1f Hz late %.1f Hz)", early, late);
    CHECK (late > 25.0 && late < 45.0, "boom must settle in the sub range, got %.1f Hz", late);
}

static void testImpactDecays()
{
    GeneratorMacros m;
    m.lengthSeconds = 2.0f;
    m.tail = 0.0f;
    EventEngine e;
    preparedEvents (e, 48000.0, GeneratorId::Impact, m);
    e.trigger (0.0f, 1.0f);
    const auto out = renderEvents (e, 48000 * 3);
    const double hit = rms (out.l, 0, 2400);
    const double late = rms (out.l, 96000, 9600);
    CHECK (hit > late * 10.0, "impact must hit hard and decay (hit %.5f late %.5f)", hit, late);
}

static void testEventVariationAndDeterminism()
{
    GeneratorMacros m;
    m.variation = 1.0f;
    auto run = [&] (uint64_t seed, int triggers)
    {
        EventEngine e;
        preparedEvents (e, 48000.0, GeneratorId::Impact, m);
        e.setSeed (seed);
        for (int i = 0; i < triggers - 1; ++i) e.trigger (0.0f, 0.0f);   // advance the seed sequence silently
        e.stopAll();
        (void) renderEvents (e, 4800);
        e.reset();
        e.trigger (0.0f, 1.0f);
        return renderEvents (e, 24000);
    };
    const auto a = run (7, 1), b = run (7, 1), c = run (7, 2);
    CHECK (a.l == b.l && a.r == b.r, "same seed must give identical events");
    CHECK (! (a.l == c.l), "a new trigger must vary the event");
}

static void testEventsNoAllocation()
{
    GeneratorMacros m;
    EventEngine e;
    preparedEvents (e, 48000.0, GeneratorId::Impact, m);
    (void) renderEvents (e, 512);

    gAudioAllocations = 0;
    gInAudio = true;
    for (int i = 0; i < 40; ++i)
    {
        e.setGenerator ((GeneratorId) (i % kNumGenerators));
        m.tone = (float) (i % 7) / 7.0f;
        e.setMacros (m);
        e.trigger ((float) (i % 12), 0.8f);
        float l[256] = {}, r[256] = {};
        e.process ({ l, r, 256 });
    }
    gInAudio = false;
    CHECK (gAudioAllocations.load() == 0, "event audio path allocated %ld times", gAudioAllocations.load());
}

static void testEventOverlapLimit()
{
    GeneratorMacros m;
    m.lengthSeconds = 4.0f;
    EventEngine e;
    preparedEvents (e, 48000.0, GeneratorId::Boom, m);
    int maxActive = 0;
    bool finite = true;
    for (int i = 0; i < 12; ++i)
    {
        e.trigger (0.0f, 0.9f);
        float l[512] = {}, r[512] = {};
        e.process ({ l, r, 512 });
        for (int s = 0; s < 512; ++s)
            finite = finite && std::isfinite (l[s]) && std::isfinite (r[s]);
        maxActive = std::max (maxActive, e.activeEventCount());
    }
    CHECK (maxActive <= EventEngine::kMaxEvents, "at most %d audible events, got %d", EventEngine::kMaxEvents, maxActive);
    CHECK (finite, "event stealing produced non-finite samples");
}

// ---------------------------------------------------------------------------
// Master section and mixer
// ---------------------------------------------------------------------------

static void testLimiter()
{
    const float sr = 48000.0f;
    Limiter lim;
    lim.prepare (sr);
    lim.setCeilingDb (-0.3f);

    // Loud bursts well above full scale.
    std::vector<float> l (48000), r (48000);
    for (size_t i = 0; i < l.size(); ++i)
    {
        const float env = (i / 4800) % 2 == 0 ? 4.0f : 0.2f;
        l[i] = env * std::sin (0.031f * (float) i);
        r[i] = env * std::sin (0.029f * (float) i);
    }
    lim.process (l.data(), r.data(), (int) l.size());
    float peak = 0.0f;
    for (size_t i = 0; i < l.size(); ++i)
        peak = std::max (peak, std::max (std::fabs (l[i]), std::fabs (r[i])));
    CHECK (peak <= dbToGain (-0.3f) + 1.0e-6f, "limiter must hold the ceiling, peak %.4f", peak);

    // Quiet material passes untouched (only delayed by the look-ahead).
    Limiter quiet;
    quiet.prepare (sr);
    std::vector<float> a (4800), b (4800), ref (4800);
    for (size_t i = 0; i < a.size(); ++i)
        ref[i] = a[i] = b[i] = 0.3f * std::sin (0.05f * (float) i);
    quiet.process (a.data(), b.data(), (int) a.size());
    const int lat = quiet.latencySamples();
    float err = 0.0f;
    for (size_t i = (size_t) lat; i < a.size(); ++i)
        err = std::max (err, std::fabs (a[i] - ref[i - (size_t) lat]));
    CHECK (err < 1.0e-6f, "limiter must be transparent below the ceiling, error %.7f", err);
}

static void testReverbDecay()
{
    const float sr = 48000.0f;
    FdnReverb rv;
    rv.prepare (sr);
    rv.setDecay (2.0f, 0.5f);

    std::vector<float> inL (48000 * 4, 0.0f), inR (48000 * 4, 0.0f), outL (48000 * 4, 0.0f), outR (48000 * 4, 0.0f);
    inL[0] = inR[0] = 1.0f;
    for (size_t pos = 0; pos < inL.size(); pos += 256)
        rv.process (inL.data() + pos, inR.data() + pos, outL.data() + pos, outR.data() + pos, 256);

    bool finite = true;
    for (float v : outL) finite = finite && std::isfinite (v);
    const double early = rms (outL, 4800, 4800);      // 0.1 .. 0.2 s
    const double atT60 = rms (outL, 100800, 4800);    // 2.1 .. 2.2 s
    const double dropDb = 20.0 * std::log10 (atT60 / early);
    CHECK (finite, "reverb produced non-finite samples");
    CHECK (dropDb < -45.0 && dropDb > -80.0, "reverb with T60 2 s should drop ~60 dB by 2 s, dropped %.1f dB", dropDb);
}

static void testChannelStrip()
{
    const float sr = 48000.0f;
    auto run = [&] (bool on, float volDb, float pan, float width)
    {
        ChannelStrip s;
        s.prepare (sr);
        s.setParameters (on, volDb, pan, width);
        std::vector<float> l (9600), r (9600);
        for (size_t i = 0; i < l.size(); ++i) { l[i] = 0.5f * std::sin (0.03f * (float) i); r[i] = 0.5f * std::sin (0.05f * (float) i); }
        s.process (l.data(), r.data(), (int) l.size());
        return std::make_pair (rms (l, 4800, 4800), rms (r, 4800, 4800));
    };
    const auto hardLeft = run (true, 0.0f, -1.0f, 1.0f);
    CHECK (hardLeft.second < 1.0e-6, "pan hard left must silence the right side (%.6f)", hardLeft.second);
    const auto off = run (false, 0.0f, 0.0f, 1.0f);
    CHECK (off.first < 1.0e-6 && off.second < 1.0e-6, "channel OFF must be silent after the ramp");
    const auto minus6 = run (true, -6.0f, 0.0f, 1.0f);
    const auto unity = run (true, 0.0f, 0.0f, 1.0f);
    CHECK (std::fabs (20.0 * std::log10 (minus6.first / unity.first) + 6.0) < 0.05, "volume -6 dB must be -6 dB");

    // Width 0 = mono: both sides identical.
    ChannelStrip m;
    m.prepare (sr);
    m.setParameters (true, 0.0f, 0.0f, 0.0f);
    std::vector<float> l (9600), r (9600);
    for (size_t i = 0; i < l.size(); ++i) { l[i] = std::sin (0.03f * (float) i); r[i] = -l[i]; }
    m.process (l.data(), r.data(), (int) l.size());
    float diff = 0.0f;
    for (size_t i = 4800; i < l.size(); ++i) diff = std::max (diff, std::fabs (l[i] - r[i]));
    CHECK (diff < 1.0e-6f, "width 0 must collapse to mono (%.6f)", diff);

    // Switching OFF while playing must not click: largest step stays near the signal's own.
    ChannelStrip t;
    t.prepare (sr);
    t.setParameters (true, 0.0f, 0.0f, 1.0f);
    std::vector<float> a (9600), b (9600);
    for (size_t i = 0; i < a.size(); ++i) a[i] = b[i] = 0.8f * std::sin (0.01f * (float) i);
    t.process (a.data(), b.data(), 4800);
    t.setParameters (false, 0.0f, 0.0f, 1.0f);
    t.process (a.data() + 4800, b.data() + 4800, 4800);
    float step = 0.0f;
    for (size_t i = 1; i < a.size(); ++i) step = std::max (step, std::fabs (a[i] - a[i - 1]));
    CHECK (step < 0.8f * 0.01f * 1.2f, "switching a channel off must not click (max step %.5f)", step);
}

// ---------------------------------------------------------------------------
// Filters
// ---------------------------------------------------------------------------

// Steady-state gain (dB) of a filter type for a sine at 'freq'.
static double filterGainDb (FilterType type, float cutoff, float reso, double freq, float sr = 48000.0f, float drive = 0.0f)
{
    EngineFilter f;
    f.setParameters (type, cutoff, reso, drive);
    f.prepare (sr);
    const int n = (int) sr;   // 1 s
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int i = 0; i < n; ++i)
        l[(size_t) i] = r[(size_t) i] = 0.05f * (float) std::sin (2.0 * M_PI * freq * i / sr);
    std::vector<float> in = l;
    for (int pos = 0; pos < n; pos += 256)
    {
        const int len = std::min (256, n - pos);
        f.setParameters (type, cutoff, reso, drive);
        f.process (l.data() + pos, r.data() + pos, len);
    }
    return 20.0 * std::log10 (std::max (1.0e-12, rms (l, (size_t) n / 2, (size_t) n / 2) / rms (in, (size_t) n / 2, (size_t) n / 2)));
}

static void testFilterResponses()
{
    struct Case { FilterType t; double f; double lo, hi; const char* what; };
    const Case cases[] = {
        { FilterType::LowPass12,  100.0,   -0.5,   0.5, "LP12 passes 100 Hz" },
        { FilterType::LowPass12,  1000.0,  -4.0,  -2.0, "LP12 is -3 dB at the cutoff" },
        { FilterType::LowPass12,  10000.0, -45.0, -35.0, "LP12 falls 12 dB/oct (-40 dB a decade up)" },
        { FilterType::LowPass24,  10000.0, -90.0, -70.0, "LP24 falls 24 dB/oct (-80 dB a decade up)" },
        { FilterType::LowPass24,  1000.0,  -4.0,  -2.0, "LP24 is -3 dB at the cutoff" },
        { FilterType::HighPass12, 100.0,   -45.0, -35.0, "HP12 removes a decade below" },
        { FilterType::HighPass12, 10000.0, -0.5,   0.5, "HP12 passes a decade above" },
        { FilterType::HighPass24, 100.0,   -90.0, -70.0, "HP24 removes a decade below" },
        { FilterType::BandPass,   1000.0,  -0.5,   0.5, "BP is unity at the centre" },
        { FilterType::BandPass,   10000.0, -30.0, -15.0, "BP falls away from the centre" },
        { FilterType::Notch,      1000.0, -200.0, -30.0, "Notch removes the centre" },
        { FilterType::Notch,      100.0,   -1.0,   0.5, "Notch passes far below" },
        { FilterType::Ladder24,   100.0,   -1.0,   0.5, "Ladder passes 100 Hz" },
        { FilterType::Ladder24,   10000.0, -90.0, -60.0, "Ladder falls 24 dB/oct" },
        { FilterType::Off,        10000.0, -0.01,  0.01, "Off is bit-transparent" },
    };
    for (const auto& c : cases)
    {
        const double g = filterGainDb (c.t, 1000.0f, 0.0f, c.f);
        CHECK (g >= c.lo && g <= c.hi, "%s: %.2f dB (expected %.0f..%.0f)", c.what, g, c.lo, c.hi);
    }
    const double peak = filterGainDb (FilterType::LowPass12, 1000.0f, 1.0f, 1000.0);
    CHECK (peak > 20.0, "full resonance must give a strong peak at the cutoff (%.1f dB)", peak);
    const double at96 = filterGainDb (FilterType::LowPass24, 1000.0f, 0.0f, 1000.0, 96000.0f);
    CHECK (at96 > -4.0 && at96 < -2.0, "cutoff stays in tune at 96 kHz (%.2f dB)", at96);
}

static void testFilterStableUnderModulation()
{
    // Every type, white noise, cutoff/resonance/drive jumping randomly every 16 samples.
    Pcg32 rng (77);
    bool ok = true;
    for (int t = 1; t < (int) FilterType::Count; ++t)
    {
        EngineFilter f;
        f.prepare (48000.0f);
        float peak = 0.0f;
        for (int block = 0; block < 6000; ++block)
        {
            f.setParameters ((FilterType) t, 20.0f * std::pow (1000.0f, rng.nextFloat()), rng.nextFloat(), rng.nextFloat());
            float l[16], r[16];
            for (int i = 0; i < 16; ++i) { l[i] = rng.nextBipolar(); r[i] = rng.nextBipolar(); }
            f.process (l, r, 16);
            for (int i = 0; i < 16; ++i)
            {
                if (! std::isfinite (l[i]) || ! std::isfinite (r[i])) ok = false;
                peak = std::max (peak, std::max (std::fabs (l[i]), std::fabs (r[i])));
            }
        }
        if (! ok || peak > 40.0f)
        {
            ok = false;
            std::printf ("    %s: peak %.2f\n", filterTypeName ((FilterType) t), (double) peak);
        }
    }
    CHECK (ok, "every filter type must stay finite and bounded under random modulation");
}

static void testLadderSelfOscillates()
{
    EngineFilter f;
    f.setParameters (FilterType::Ladder24, 800.0f, 1.0f, 0.0f);
    f.prepare (48000.0f);
    std::vector<float> l (96000, 0.0f), r (96000, 0.0f);
    l[0] = r[0] = 0.5f;   // a single kick, then silence
    f.process (l.data(), r.data(), (int) l.size());
    const double tail = rms (l, 72000, 24000);
    float peak = 0.0f;
    for (float v : l) peak = std::max (peak, std::fabs (v));
    CHECK (tail > 0.05 && peak < 3.0f, "ladder at full resonance must ring on by itself and stay bounded (tail %.4f peak %.2f)", tail, (double) peak);
}

static void testFilterTypeChangeIsClickFree()
{
    EngineFilter f;
    f.setParameters (FilterType::LowPass12, 2000.0f, 0.3f, 0.0f);
    f.prepare (48000.0f);
    std::vector<float> l (19200), r (19200);
    for (size_t i = 0; i < l.size(); ++i) l[i] = r[i] = 0.5f * std::sin (2.0f * kPi * 200.0f * (float) i / 48000.0f);
    const float ownStep = 0.5f * 2.0f * kPi * 200.0f / 48000.0f;
    const FilterType seq[] = { FilterType::HighPass24, FilterType::Off, FilterType::Ladder24, FilterType::Notch };
    int pos = 0;
    for (auto t : seq)
    {
        f.process (l.data() + pos, r.data() + pos, 4800);
        f.setParameters (t, 2000.0f, 0.3f, 0.0f);
        pos += 4800;
    }
    float step = 0.0f;
    for (size_t i = 1; i < l.size(); ++i) step = std::max (step, std::fabs (l[i] - l[i - 1]));
    CHECK (step < ownStep * 2.5f, "changing filter type must not click (max step %.4f, sine's own %.4f)", (double) step, (double) ownStep);
}

// ---------------------------------------------------------------------------
// Modulation
// ---------------------------------------------------------------------------

static void testLfo()
{
    const float dt = 16.0f / 48000.0f;
    Lfo lfo;
    lfo.reset();
    int crossings = 0;
    float prev = 0.0f, lo = 0.0f, hi = 0.0f;
    const int steps = (int) (10.0f / dt);
    for (int i = 0; i < steps; ++i)
    {
        const float v = lfo.tick (LfoShape::Sine, 2.0f, dt);
        if (prev < 0.0f && v >= 0.0f) ++crossings;
        prev = v; lo = std::min (lo, v); hi = std::max (hi, v);
    }
    CHECK (std::abs (crossings - 20) <= 1, "2 Hz LFO must complete 20 cycles in 10 s (%d)", crossings);
    CHECK (lo >= -1.0f && hi <= 1.0f && hi > 0.99f && lo < -0.99f, "LFO spans -1..1 exactly");

    bool bounded = true;
    for (int s = 0; s < (int) LfoShape::Count; ++s)
    {
        Lfo x (9);
        x.reset();
        for (int i = 0; i < 20000; ++i)
        {
            const float v = x.tick ((LfoShape) s, 7.3f, dt);
            if (! (v >= -1.0f && v <= 1.0f)) bounded = false;
        }
    }
    CHECK (bounded, "every LFO shape stays within -1..1");

    // Sample & hold: constant inside a cycle.
    Lfo sh (3);
    sh.reset();
    float first = sh.tick (LfoShape::SampleHold, 1.0f, dt), maxDiff = 0.0f;
    for (int i = 0; i < 1000; ++i)   // 1000 * dt = 0.33 s, inside the first cycle
        maxDiff = std::max (maxDiff, std::fabs (sh.tick (LfoShape::SampleHold, 1.0f, dt) - first));
    CHECK (maxDiff == 0.0f, "sample & hold must hold its value for a whole cycle");
}

static void testModEnvelope()
{
    const float dt = 16.0f / 48000.0f;
    ModEnvelope env;
    env.gate (true);
    float t = 0.0f;
    while (env.value() < 1.0f && t < 1.0f) { env.tick (0.1f, 0.2f, 0.5f, 0.3f, dt); t += dt; }
    CHECK (std::fabs (t - 0.1f) < 0.005f, "attack 0.1 s must reach full level in 0.1 s (%.4f)", (double) t);
    for (int i = 0; i < (int) (1.0f / dt); ++i) env.tick (0.1f, 0.2f, 0.5f, 0.3f, dt);
    CHECK (std::fabs (env.value() - 0.5f) < 0.01f, "decay must settle at the sustain level (%.3f)", (double) env.value());
    env.gate (false);
    for (int i = 0; i < (int) (0.3f / dt); ++i) env.tick (0.1f, 0.2f, 0.5f, 0.3f, dt);
    CHECK (env.value() < 0.5f * 0.02f, "release 0.3 s must fall to ~1 %% (%.4f)", (double) env.value());
    for (int i = 0; i < (int) (1.0f / dt); ++i) env.tick (0.1f, 0.2f, 0.5f, 0.3f, dt);
    CHECK (! env.isActive() && env.value() == 0.0f, "envelope must end idle at zero");
}

static void testModMatrix()
{
    ModMatrix m;
    m.sources[(size_t) ModSource::Lfo1] = 1.0f;
    m.sources[(size_t) ModSource::Velocity] = 0.5f;
    m.slots[0] = { ModSource::Lfo1, ModDest::E1Cutoff, 0.5f };
    m.slots[1] = { ModSource::Velocity, ModDest::E1Cutoff, -1.0f };
    m.slots[2] = { ModSource::None, ModDest::E1Volume, 1.0f };
    m.slots[3] = { ModSource::Lfo1, ModDest::None, 1.0f };
    m.compute();
    CHECK (std::fabs (m.offset (ModDest::E1Cutoff) - (30.0f - 30.0f)) < 1.0e-5f, "slots to one destination must add up");
    CHECK (m.offset (ModDest::E1Volume) == 0.0f, "a slot without a source does nothing");
    m.slots[1].amount = 0.0f;
    m.compute();
    CHECK (std::fabs (m.offset (ModDest::E1Cutoff) - 30.0f) < 1.0e-5f, "LFO at +1 with amount 0.5 moves the cutoff 30 semitones (2.5 octaves)");
    CHECK (m.targets (ModDest::E1Cutoff) && ! m.targets (ModDest::E1Pan), "targets() reports routed destinations");
}

static void testFilterAndModNoAllocation()
{
    EngineFilter f;
    f.prepare (48000.0f);
    ModMatrix m;
    Lfo lfo;
    ModEnvelope env;
    float l[16] {}, r[16] {};
    gAudioAllocations = 0;
    gInAudio = true;
    for (int i = 0; i < 1000; ++i)
    {
        m.sources[1] = lfo.tick (LfoShape::SmoothRandom, 3.0f, 0.001f);
        env.gate (i % 100 == 0);
        m.sources[3] = env.tick (0.01f, 0.1f, 0.5f, 0.2f, 0.001f);
        m.compute();
        f.setParameters ((FilterType) (1 + i % 7), 1000.0f * std::exp2 (m.offset (ModDest::E1Cutoff) / 12.0f), 0.5f, 0.2f);
        f.process (l, r, 16);
    }
    gInAudio = false;
    CHECK (gAudioAllocations.load() == 0, "filters and modulation must not allocate (%ld)", gAudioAllocations.load());
}

// ---------------------------------------------------------------------------
// Spectral module
// ---------------------------------------------------------------------------

static std::vector<float> sineVec (size_t len, double freq, double sr, float amp = 0.5f)
{
    std::vector<float> v (len);
    for (size_t i = 0; i < len; ++i) v[i] = amp * (float) std::sin (2.0 * M_PI * freq * (double) i / sr);
    return v;
}

// Runs a stereo copy of 'in' through the processor in 256-sample blocks; 'atBlock' may change params.
static std::vector<float> runSpectral (SpectralProcessor& sp, const std::vector<float>& in,
                                       std::function<void (int)> atBlock = {})
{
    std::vector<float> l = in, r = in;
    for (size_t pos = 0; pos < l.size(); pos += 256)
    {
        if (atBlock) atBlock ((int) pos);
        const int len = (int) std::min<size_t> (256, l.size() - pos);
        sp.process (l.data() + pos, r.data() + pos, len);
    }
    return l;
}

static void testSpectralOffAndDryAlignment()
{
    const float sr = 48000.0f;
    const auto in = sineVec (48000, 440.0, sr);

    SpectralProcessor off;
    off.prepare (sr);
    const auto a = runSpectral (off, in);
    CHECK (a == in, "OFF must be bit-transparent with no delay");

    // ON with mix 0: exactly the input, delayed by the module's latency.
    SpectralProcessor sp;
    sp.prepare (sr);
    SpectralParams p; p.on = true; p.mix = 0.0f;
    sp.setParameters (p);
    sp.snap();
    const auto b = runSpectral (sp, in);
    const int lat = sp.latencySamples();
    float err = 0.0f;
    for (size_t i = (size_t) lat; i < b.size(); ++i) err = std::max (err, std::fabs (b[i] - in[i - (size_t) lat]));
    CHECK (err < 1.0e-6f, "mix 0 must be the dry signal delayed by %d samples (err %.2e)", lat, (double) err);
}

static void testSpectralCleanResynthesis()
{
    for (const float sr : { 48000.0f, 96000.0f, 192000.0f })
    {
        const auto in = sineVec ((size_t) sr * 2, 440.0, sr);
        SpectralProcessor sp;
        sp.prepare (sr);
        SpectralParams p; p.on = true;
        sp.setParameters (p);
        sp.snap();
        const auto out = runSpectral (sp, in);
        const int lat = sp.latencySamples();
        float err = 0.0f;
        for (size_t i = (size_t) sr; i < out.size(); ++i) err = std::max (err, std::fabs (out[i] - in[i - (size_t) lat]));
        CHECK (err < 2.0e-3f, "ON with no effect must resynthesise the input at %.0f kHz (err %.2e)", sr / 1000.0, (double) err);
    }
}

static void testSpectralShift()
{
    const float sr = 48000.0f;
    const auto in = sineVec (96000, 440.0, sr);
    SpectralProcessor sp;
    sp.prepare (sr);
    SpectralParams p; p.on = true; p.shiftSemis = 12.0f;
    sp.setParameters (p);
    sp.snap();
    const auto out = runSpectral (sp, in);
    const double p880 = goertzelPower (out, 48000, 32768, 880.0, sr);
    const double p440 = goertzelPower (out, 48000, 32768, 440.0, sr);
    CHECK (10.0 * std::log10 (p880 / std::max (p440, 1.0e-30)) > 30.0, "+12 st must move 440 Hz to 880 Hz (%.1f dB above)",
           10.0 * std::log10 (p880 / std::max (p440, 1.0e-30)));
    const double level = rms (out, 48000, 32768) / rms (in, 48000, 32768);
    CHECK (level > 0.7 && level < 1.4, "shift must keep the level (ratio %.2f)", level);
}

static void testSpectralFreeze()
{
    const float sr = 48000.0f;
    auto in = sineVec (48000 * 3, 330.0, sr);
    for (size_t i = 48000; i < in.size(); ++i) in[i] = 0.0f;   // input stops after 1 s
    SpectralProcessor sp;
    sp.prepare (sr);
    SpectralParams p; p.on = true;
    sp.setParameters (p);
    sp.snap();
    const auto out = runSpectral (sp, in, [&] (int pos)
    {
        if (pos >= 24000 && ! p.freeze) { p.freeze = true; sp.setParameters (p); }
    });
    const double held = rms (out, 48000 * 2, 48000);
    CHECK (held > 0.2, "freeze must keep sounding after the input stops (rms %.3f)", held);
    CHECK (std::isfinite (held) && held < 0.6, "frozen level must stay near the original (rms %.3f)", held);
}

static void testSpectralBlurAndTilt()
{
    const float sr = 48000.0f;
    Pcg32 rng (5);
    std::vector<float> burst (48000 * 2, 0.0f);
    for (size_t i = 0; i < 9600; ++i) burst[i] = 0.5f * rng.nextBipolar();
    auto tailOf = [&] (float blur)
    {
        SpectralProcessor sp;
        sp.prepare (sr);
        SpectralParams p; p.on = true; p.blur = blur;
        sp.setParameters (p);
        sp.snap();
        const auto out = runSpectral (sp, burst);
        return rms (out, 9600 + 1536 + 24000, 24000);
    };
    const double dryTail = tailOf (0.0), blurTail = tailOf (1.0);
    CHECK (blurTail > 0.01 && blurTail > 100.0 * (dryTail + 1.0e-9), "blur must smear a burst over time (tail %.4f vs %.6f)", blurTail, dryTail);

    std::vector<float> noise (96000);
    for (auto& v : noise) v = 0.3f * rng.nextBipolar();
    auto bandRatio = [&] (float tilt)
    {
        SpectralProcessor sp;
        sp.prepare (sr);
        SpectralParams p; p.on = true; p.tilt = tilt;
        sp.setParameters (p);
        sp.snap();
        const auto out = runSpectral (sp, noise);
        return 10.0 * std::log10 (goertzelPower (out, 24000, 65536, 8000.0, sr) / goertzelPower (out, 24000, 65536, 250.0, sr));
    };
    const double flat = bandRatio (0.0), bright = bandRatio (1.0), dark = bandRatio (-1.0);
    CHECK (bright - flat > 20.0 && flat - dark > 20.0, "tilt +/-1 must move 8 kHz against 250 Hz by ~30 dB (%.1f / %.1f dB)", bright - flat, flat - dark);
}

static void testSpectralSwitchIsClickFree()
{
    const float sr = 48000.0f;
    const auto in = sineVec (48000 * 2, 200.0, sr);
    SpectralProcessor sp;
    sp.prepare (sr);
    SpectralParams p;
    const auto out = runSpectral (sp, in, [&] (int pos)
    {
        const bool want = (pos >= 12000 && pos < 48000) || pos >= 70000;
        if (want != p.on) { p.on = want; p.shiftSemis = 7.0f; sp.setParameters (p); }
    });
    float step = 0.0f;
    for (size_t i = 1; i < out.size(); ++i) step = std::max (step, std::fabs (out[i] - out[i - 1]));
    const float own = 0.5f * 2.0f * kPi * 200.0f / sr;
    CHECK (step < own * 4.0f, "switching the spectral module on and off must not click (max step %.4f, sine %.4f)", (double) step, (double) own);
}

static void testSpectralNoAllocation()
{
    SpectralProcessor sp;
    sp.prepare (48000.0f);
    std::vector<float> l (4096, 0.1f), r (4096, 0.1f);
    gAudioAllocations = 0;
    gInAudio = true;
    for (int i = 0; i < 50; ++i)
    {
        SpectralParams p; p.on = i % 10 != 9; p.freeze = i % 7 == 3; p.blur = 0.5f; p.shiftSemis = (float) (i % 5); p.contrast = 0.4f; p.tilt = -0.3f;
        sp.setParameters (p);
        sp.process (l.data(), r.data(), 4096);
    }
    gInAudio = false;
    CHECK (gAudioAllocations.load() == 0, "spectral module must not allocate (%ld)", gAudioAllocations.load());
}

// ---------------------------------------------------------------------------
// MPE in MATTER: per-note bend and pressure through note groups
// ---------------------------------------------------------------------------

static void testMpePerNoteBend()
{
    const double sr = 48000.0;
    const auto& steel = materialTable()[(size_t) MaterialId::Steel];
    const double f220 = 220.0 * steel.speed;   // fundamental of A3 on a steel bar
    const double f330 = f220 * std::pow (2.0, 7.0 / 12.0);

    // Group 2 is bent up a fifth after the strike; group 3 plays the same key unbent.
    MatterEngine e;
    prepared (e, sr, baseParams());
    e.noteOn (57, 1.0f, 2);
    e.noteOn (57, 1.0f, 3);
    render (e, 4800);
    e.setGroupBend (2, 7.0f);
    const auto out = render (e, (int) sr);
    const double pBent = goertzelPower (out.l, 4800, 32768, f330, sr);
    const double pStay = goertzelPower (out.l, 4800, 32768, f220, sr);
    const double pOff  = goertzelPower (out.l, 4800, 32768, f220 * std::pow (2.0, 3.5 / 12.0), sr);
    CHECK (pBent > 100.0 * pOff && pStay > 100.0 * pOff,
           "the bent note must move to the fifth while the other keeps its pitch (%.1f / %.1f dB above the gap)",
           10.0 * std::log10 (pBent / pOff), 10.0 * std::log10 (pStay / pOff));

    // A new note on a channel that is already bent starts at that bend.
    MatterEngine e2;
    prepared (e2, sr, baseParams());
    e2.setGroupBend (4, 7.0f);
    e2.noteOn (57, 1.0f, 4);
    const auto out2 = render (e2, (int) sr);
    const double measured = peakFrequencyNear (out2.l, f330, sr);
    CHECK (std::fabs (measured - f330) / f330 < 0.005, "a note on a bent channel starts bent (%.2f vs %.2f Hz)", measured, f330);
}

static void testMpeGroupRelease()
{
    const double sr = 48000.0;
    auto p = baseParams();
    p.releaseMute = 1.0f;   // a released note dies fast
    MatterEngine e;
    prepared (e, sr, p);
    e.noteOn (57, 1.0f, 2);
    render (e, 4800);
    e.noteOff (57, 3);      // same key, other channel: must not touch it
    const auto kept = render (e, 24000);
    e.noteOff (57, 2);
    const auto gone = render (e, 24000);
    CHECK (rms (kept.l, 12000, 12000) > 10.0 * rms (gone.l, 12000, 12000),
           "note-off on another channel must not release the note (%.5f vs %.5f)", rms (kept.l, 12000, 12000), rms (gone.l, 12000, 12000));
}

static void testMpePressureSustains()
{
    const double sr = 48000.0;
    auto tail = [&] (float pressure)
    {
        MatterEngine e;
        prepared (e, sr, baseParams());
        e.noteOn (60, 1.0f, 2);
        e.setPressure (2, -1, pressure);
        const auto out = render (e, (int) (3.0 * sr));
        return rms (out.l, (size_t) (2.0 * sr), (size_t) sr) / rms (out.l, 0, 9600);
    };
    const double loose = tail (0.0f), pressed = tail (1.0f);
    CHECK (pressed > 2.0 * loose, "full pressure must keep the note ringing longer (%.4f vs %.4f)", pressed, loose);
}

// ---------------------------------------------------------------------------
// CEM oscillator (measured as the spec asks)
// ---------------------------------------------------------------------------

// Largest non-harmonic component (20 Hz..20 kHz) relative to the fundamental, in dB.
static double worstAliasDb (const std::vector<float>& x, double f0, double sr)
{
    const int n = 65536;
    Fft fft;
    fft.prepare (n);
    std::vector<std::complex<float>> buf ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const double a = 2.0 * M_PI * i / (n - 1);   // 4-term Blackman-Harris: side lobes -92 dB
        const double w = 0.35875 - 0.48829 * std::cos (a) + 0.14128 * std::cos (2 * a) - 0.01168 * std::cos (3 * a);
        buf[(size_t) i] = { (float) (x[(size_t) i + 4096] * w), 0.0f };
    }
    fft.perform (buf.data(), false);
    const double binHz = sr / n;
    double fundamental = 0.0, worst = 0.0;
    for (int k = (int) (20.0 / binHz); k < (int) (20000.0 / binHz); ++k)
    {
        const double f = k * binHz, m = std::abs (buf[(size_t) k]);
        const double h = std::round (f / f0);
        if (std::fabs (f - f0) < 6 * binHz) fundamental = std::max (fundamental, m);
        if (h >= 1.0 && std::fabs (f - h * f0) < 6 * binHz) continue;   // a true harmonic
        worst = std::max (worst, m);
    }
    return 20.0 * std::log10 (worst / fundamental);
}

static std::vector<float> runOsc (double f, CemWaves w, float pw, double sr, int len)
{
    CemOscillator o;
    o.setSampleRate ((float) sr);
    o.reset();
    std::vector<float> out ((size_t) len);
    float wrap = 0.0f;
    for (auto& v : out) v = o.process ((float) f, w, pw, -1.0f, wrap);
    return out;
}

static void testCemAlias()
{
    const double sr = 48000.0, f = 2003.0;   // near 2 kHz, off the 48 kHz grid so aliases are visible
    struct Case { const char* name; CemWaves w; float pw; };
    const Case cases[] = {
        { "saw",              { true,  false, false }, 0.5f },
        { "pulse 30 %",       { false, false, true  }, 0.3f },
        { "triangle",         { false, true,  false }, 0.5f },
        { "saw+tri+pulse",    { true,  true,  true  }, 0.2f },
    };
    for (const auto& c : cases)
    {
        const double a = worstAliasDb (runOsc (f, c.w, c.pw, sr, 75000), f, sr);
        CHECK (a < -80.0, "%s at 2 kHz: alias products %.1f dB (spec: below -80 dB)", c.name, a);
    }
}

// Frequency from the phase advance of the fundamental between two windows: sub-cent precision.
// Two steps: windows 20 ms apart give an estimate without phase ambiguity (+-25 Hz),
// windows 1 s apart then refine it.
static double measureFreq (const std::vector<float>& x, double guess, double sr)
{
    auto phaseAt = [&] (double f, size_t start, size_t len)
    {
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < len; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * M_PI * (double) i / (double) (len - 1));
            const double a = 2.0 * M_PI * f * (double) (start + i) / sr;
            re += x[start + i] * w * std::cos (a);
            im -= x[start + i] * w * std::sin (a);
        }
        return std::atan2 (im, re);
    };
    auto refine = [&] (double f, size_t gap)
    {
        const size_t len = 16384, s1 = 2000, s2 = s1 + gap;
        double d = phaseAt (f, s2, len) - phaseAt (f, s1, len);
        while (d > M_PI) d -= 2.0 * M_PI;
        while (d < -M_PI) d += 2.0 * M_PI;
        return f + d / (2.0 * M_PI * (double) gap / sr);
    };
    const double coarse = refine (guess, (size_t) (sr / 50.0));
    return refine (coarse, (size_t) sr);
}

static void testCemTuning()
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const double f : { 27.5, 440.0, 4186.0 })
        {
            const auto x = runOsc (f, { true, false, false }, 0.5f, sr, (int) (sr * 1.5));
            const double cents = 1200.0 * std::log2 (measureFreq (x, f * 1.0003, sr) / f);
            CHECK (std::fabs (cents) < 1.0, "%.1f Hz at %.1f kHz is %.3f cents off (spec: within 1 cent)", f, sr / 1000.0, cents);
        }
}

static void testCemSync()
{
    // Master 220.3 Hz resets a slave at ~2.37x: classic sync sweep sound.
    const double sr = 48000.0, fm = 220.3, fs = 523.0;
    CemOscillator master, slave;
    master.setSampleRate ((float) sr); slave.setSampleRate ((float) sr);
    master.reset(); slave.reset();
    std::vector<float> out (75000);
    float step = 0.0f;
    for (size_t i = 0; i < out.size(); ++i)
    {
        float wrapM = 0.0f, wrapS = 0.0f;
        (void) master.process ((float) fm, { true, false, false }, 0.5f, -1.0f, wrapM);
        out[i] = slave.process ((float) fs, { true, false, false }, 0.5f, wrapM, wrapS);
        if (i > 100) step = std::max (step, std::fabs (out[i] - out[i - 1]));
    }
    const double a = worstAliasDb (out, fm, sr);
    CHECK (a < -80.0, "hard sync: alias products %.1f dB (below -80 dB)", a);
    CHECK (step < 2.3f, "hard sync must not jump beyond a band-limited edge (max step %.3f)", (double) step);
}

static void testCemPulseWidth()
{
    // Slow PWM across the whole range: the average (DC) follows smoothly, no jumps.
    const double sr = 48000.0, f = 110.0;
    CemOscillator o;
    o.setSampleRate ((float) sr);
    o.reset();
    const int len = 96000;
    std::vector<float> y ((size_t) len);
    float wrap = 0.0f;
    for (int i = 0; i < len; ++i)
    {
        const float pw = 0.05f + 0.9f * (0.5f - 0.5f * std::cos (2.0f * kPi * (float) i / (float) len));
        y[(size_t) i] = o.process ((float) f, { false, false, true }, pw, -1.0f, wrap);
    }
    // Each cycle's average must match the ideal pulse (2 * PW - 1): no DC jumps.
    const int period = (int) (sr / f);
    double worstDcJump = 0.0;
    float worstStep = 0.0f;
    for (int i = period; i + period < len; i += period)
    {
        double m = 0.0, ideal = 0.0;
        for (int k = 0; k < period; ++k)
        {
            m += y[(size_t) (i + k)];
            const int src = i + k - blep::kHalf;   // the output is delayed by the BLEP half-length
            ideal += 2.0 * (0.05 + 0.9 * (0.5 - 0.5 * std::cos (2.0 * M_PI * src / len))) - 1.0;
        }
        worstDcJump = std::max (worstDcJump, std::fabs (m - ideal) / period);
    }
    for (int i = 1; i < len; ++i) worstStep = std::max (worstStep, std::fabs (y[(size_t) i] - y[(size_t) (i - 1)]));
    CHECK (worstDcJump < 0.02, "PW sweep 5..95 %%: every cycle's DC must follow the PW (worst error %.4f)", worstDcJump);
    CHECK (worstStep < 2.3f, "PW sweep must not produce steps beyond the band-limited edges (%.3f)", (double) worstStep);
    // Abrupt PW change in the middle of a cycle: still a band-limited step.
    const double a = worstAliasDb (runOsc (2003.0, { false, false, true }, 0.5f, sr, 75000), 2003.0, sr);
    CHECK (a < -80.0, "pulse 50 %%: alias %.1f dB", a);
}

// ---------------------------------------------------------------------------
// Analog section of Engine One
// ---------------------------------------------------------------------------

using monolith::analog::AnalogEngine;
using monolith::analog::AnalogParams;

static AnalogParams cleanAnalog()
{
    AnalogParams p;
    p.osc1.waves = { true, false, false };
    p.osc2.level = 0.0f;
    p.cutoffHz = 20000.0f;
    p.keyTrack = 0.0f;
    p.envAmount = 0.0f;
    p.resonance = 0.0f;
    p.drift = 0.0f;
    p.ampEnv = { 0.001f, 0.1f, 1.0f, 0.05f };
    p.gainDb = 0.0f;
    return p;
}

static std::vector<float> runAnalog (AnalogEngine& e, int len, std::function<void (int)> at = {})
{
    std::vector<float> l ((size_t) len, 0.0f), r ((size_t) len, 0.0f);
    for (int pos = 0; pos < len; pos += 256)
    {
        if (at) at (pos);
        const int n = std::min (256, len - pos);
        gInAudio = true;
        e.process ({ l.data() + pos, r.data() + pos, n });
        gInAudio = false;
    }
    return l;
}

static void testAnalogPlaysAndEnds()
{
    AnalogEngine e;
    e.prepare (48000.0f);
    e.setParams (cleanAnalog());
    e.noteOn (60, 0.9f);
    const auto held = runAnalog (e, 24000);
    e.noteOff (60);
    const auto after = runAnalog (e, 48000);
    CHECK (rms (held, 4800, 19000) > 0.05, "a held note must sound (rms %.4f)", rms (held, 4800, 19000));
    CHECK (rms (after, 24000, 24000) < 1.0e-6 && e.activeVoiceCount() == 0, "after the release the voice must end");
}

static void testAnalogTuningThroughVoice()
{
    for (const int note : { 33, 69, 96 })
    {
        AnalogEngine e;
        e.prepare (48000.0f);
        e.setParams (cleanAnalog());
        e.noteOn (note, 1.0f);
        const auto x = runAnalog (e, 72000);
        const double f = 440.0 * std::pow (2.0, (note - 69) / 12.0);
        const double cents = 1200.0 * std::log2 (measureFreq (x, f * 1.0003, 48000.0) / f);
        CHECK (std::fabs (cents) < 1.0, "note %d through the whole voice: %.3f cents (drift off)", note, cents);
    }
}

static void testAnalogAliasThroughVoice()
{
    // The whole voice (mixer saturation, drive, ladder) at 4x: a 2 kHz saw stays clean.
    for (const float drive : { 0.0f, 0.5f })
    {
        AnalogEngine e;
        e.prepare (48000.0f);
        auto p = cleanAnalog();
        p.osc1.fine = 24.4f;   // note 95 + 24.4 cents = 2003 Hz
        p.drive = drive;
        e.setParams (p);
        e.noteOn (95, 1.0f);
        const auto x = runAnalog (e, 75000);
        const double a = worstAliasDb (x, midiNoteToHz (95.244f), 48000.0);
        std::printf ("    analog voice, drive %.0f %%: alias %.1f dB\n", 100.0 * drive, a);
        CHECK (a < (drive > 0.0f ? -55.0 : -75.0), "analog voice, drive %.0f %%: alias %.1f dB (below %d dB)",
               100.0 * drive, a, drive > 0.0f ? -55 : -75);
    }
    // Cost: 16 voices with saw + pulse + sub.
    AnalogEngine e;
    e.prepare (48000.0f);
    auto p = cleanAnalog();
    p.osc1.waves = { true, false, true };
    p.osc2.level = 0.7f;
    p.subLevel = 0.5f;
    p.cutoffHz = 3000.0f;
    p.drive = 0.3f;
    e.setParams (p);
    for (int k = 0; k < 16; ++k) e.noteOn (40 + 2 * k, 0.9f);
    const auto t0 = std::chrono::steady_clock::now();
    runAnalog (e, 48000 * 2);
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("    analog 16 voices (4x oversampled): %.1f %% of one core\n", 100.0 * secs / 2.0);
    CHECK (secs < 2.0, "16 analog voices run faster than real time (%.2f s for 2 s)", secs);
}

static void testAnalogDriftBounded()
{
    AnalogParams p = cleanAnalog();
    p.drift = 1.0f;
    double lo = 0.0, hi = 0.0;
    for (uint64_t run = 0; run < 6; ++run)
    {
        AnalogEngine e;
        e.prepare (48000.0f);
        e.setParams (p);
        for (uint64_t k = 0; k < run; ++k) { e.noteOn (69, 1.0f); e.allNotesOff(); runAnalog (e, 512); }
        e.noteOn (69, 1.0f);
        const auto x = runAnalog (e, 48000 * 4);
        for (size_t s = 0; s + 48000 + 16384 < x.size(); s += 24000)
        {
            std::vector<float> part (x.begin() + (long) s, x.end());
            const double c = 1200.0 * std::log2 (measureFreq (part, 440.0 * 1.0003, 48000.0) / 440.0);
            lo = std::min (lo, c); hi = std::max (hi, c);
        }
    }
    CHECK (hi - lo > 1.0 && lo > -10.5 && hi < 10.5, "drift 100 %% must wander, within +-10 cents (%.2f .. %.2f)", lo, hi);
}

static void testAnalogFilter()
{
    auto highEnergy = [] (float cutoff, float reso)
    {
        AnalogParams p = cleanAnalog();
        p.cutoffHz = cutoff;
        p.resonance = reso;
        AnalogEngine e;
        e.prepare (48000.0f);
        e.setParams (p);
        e.noteOn (45, 1.0f);   // 110 Hz saw: rich harmonics
        const auto x = runAnalog (e, 48000);
        return 10.0 * std::log10 (goertzelPower (x, 8000, 32768, 3520.0, 48000.0) / goertzelPower (x, 8000, 32768, 110.0, 48000.0));
    };
    const double open = highEnergy (18000.0f, 0.0f), closed = highEnergy (400.0f, 0.0f);
    CHECK (open - closed > 60.0, "the ladder at 400 Hz must remove the 32nd harmonic (24 dB/oct: %.1f dB less)", open - closed);
}

static void testAnalogSyncLocksToOsc1()
{
    auto periodicity = [] (bool sync)
    {
        AnalogParams p = cleanAnalog();
        p.osc1.level = 0.0f;
        p.osc2.level = 1.0f;
        p.osc2.waves = { true, false, false };
        p.osc2.semitone = 7.37f;   // not a simple ratio
        p.sync = sync;
        AnalogEngine e;
        e.prepare (48000.0f);
        e.setParams (p);
        e.noteOn (57, 1.0f);       // Osc 1 = 220 Hz (silent, only the sync master)
        const auto x = runAnalog (e, 48000);
        const size_t lag = (size_t) std::lround (48000.0 / 220.0 * 5.0);   // five Osc 1 periods
        double num = 0.0, den = 0.0;
        for (size_t i = 10000; i < 30000; ++i) { num += x[i] * x[i + lag]; den += x[i] * x[i]; }
        return num / den;
    };
    const double synced = periodicity (true), free = periodicity (false);
    CHECK (synced > 0.97 && free < 0.9, "with sync Osc 2 must repeat at Osc 1's period (%.3f vs free %.3f)", synced, free);
}

static void testAnalogStressAndAllocation()
{
    Pcg32 rng (99);
    bool finite = true;
    float peak = 0.0f;
    gAudioAllocations = 0;
    for (int set = 0; set < 60; ++set)
    {
        AnalogParams p;
        p.osc1.waves = { rng.nextFloat() < 0.6f, rng.nextFloat() < 0.4f, rng.nextFloat() < 0.5f };
        p.osc2.waves = { rng.nextFloat() < 0.6f, rng.nextFloat() < 0.4f, rng.nextFloat() < 0.5f };
        p.osc1.octave = (int) (rng.nextFloat() * 5) - 2;  p.osc2.octave = (int) (rng.nextFloat() * 5) - 2;
        p.osc1.pulseWidth = rng.nextFloat(); p.osc2.pulseWidth = rng.nextFloat();
        p.osc2.level = rng.nextFloat(); p.subLevel = rng.nextFloat(); p.noiseLevel = rng.nextFloat(); p.pinkNoise = rng.nextFloat() < 0.5f;
        p.sync = rng.nextFloat() < 0.5f;
        p.pmOsc2ToPitch = rng.nextBipolar(); p.pmOsc2ToPw = rng.nextBipolar(); p.pmOsc2ToCutoff = rng.nextBipolar();
        p.pmEnvToPitch = rng.nextBipolar(); p.pmEnvToPw = rng.nextBipolar();
        p.cutoffHz = 20.0f * std::pow (1000.0f, rng.nextFloat()); p.resonance = rng.nextFloat(); p.drive = rng.nextFloat();
        p.envAmount = rng.nextBipolar(); p.drift = rng.nextFloat(); p.retrigger = rng.nextFloat() < 0.5f;
        AnalogEngine e;
        e.prepare (48000.0f);
        e.setParams (p);
        auto x = runAnalog (e, 9600, [&] (int pos)
        {
            if (pos % 1024 == 0)
            {
                gInAudio = true;
                e.noteOn (24 + (int) (rng.nextFloat() * 90), 0.2f + 0.8f * rng.nextFloat(), (int) (rng.nextFloat() * 3));
                e.setGroupBend (1, 24.0f * rng.nextBipolar());
                e.setPressure (2, -1, rng.nextFloat());
                gInAudio = false;
            }
        });
        for (float v : x) { finite = finite && std::isfinite (v); peak = std::max (peak, std::fabs (v)); }
        CHECK (e.activeVoiceCount() <= AnalogEngine::kMaxPolyphony, "polyphony limit");
    }
    CHECK (finite && peak < 20.0f, "60 random analog patches with notes, bends and pressure stay finite (peak %.2f)", (double) peak);
    CHECK (gAudioAllocations.load() == 0, "the analog engine must not allocate on the audio thread (%ld)", gAudioAllocations.load());
}

// ---------------------------------------------------------------------------
// ANALOG -> BODY
// ---------------------------------------------------------------------------

struct BodyRig
{
    AnalogEngine analog;
    MatterEngine body;
    monolith::analog::BodyLink link { analog, body };

    BodyRig (MaterialId material, float strike = 0.0f, float direct = 0.0f)
    {
        analog.prepare (48000.0f);
        AnalogParams a = cleanAnalog();
        a.osc1.waves = { true, false, true };   // saw + pulse: a rich drive
        a.cutoffHz = 6000.0f;
        a.ampEnv = { 0.01f, 0.2f, 1.0f, 0.15f };
        analog.setParams (a);
        auto m = baseParams();
        m.materialA = m.materialB = (int) material;
        m.gainDb = -6.0f;
        prepared (body, 48000.0, m);
        link.strike = strike;
        link.direct = direct;
    }

    std::vector<float> run (int len, std::function<void (int)> at = {})
    {
        std::vector<float> l ((size_t) len, 0.0f), r ((size_t) len, 0.0f);
        for (int pos = 0; pos < len; pos += 256)
        {
            if (at) at (pos);
            const int n = std::min (256, len - pos);
            gInAudio = true;
            link.process ({ l.data() + pos, r.data() + pos, n });
            analog.process ({ l.data() + pos, r.data() + pos, n });
            gInAudio = false;
        }
        return l;
    }
};

static void testBodyLevelAndColour()
{
    // The analog tone alone, as the reference level.
    AnalogEngine ref;
    ref.prepare (48000.0f);
    { AnalogParams a = cleanAnalog(); a.osc1.waves = { true, false, true }; a.cutoffHz = 6000.0f; a.ampEnv = { 0.01f, 0.2f, 1.0f, 0.15f }; ref.setParams (a); }
    ref.noteOn (57, 0.9f);
    const auto dry = runAnalog (ref, 48000);
    const double dryRms = rms (dry, 24000, 24000);

    for (const auto material : { MaterialId::Steel, MaterialId::Glass, MaterialId::Wood })
    {
        BodyRig rig (material);
        rig.link.noteOn (57, 0.9f, 0);
        gAudioAllocations = 0;
        const auto wet = rig.run (48000);
        const double wetRms = rms (wet, 24000, 24000);
        const double levelDb = 20.0 * std::log10 (wetRms / dryRms);
        double num = 0.0, da = 0.0, db = 0.0;
        for (size_t i = 24000; i < 48000; ++i) { num += dry[i] * wet[i]; da += dry[i] * dry[i]; db += wet[i] * wet[i]; }
        const double similarity = std::fabs (num) / std::sqrt (da * db);
        CHECK (std::fabs (levelDb) < 9.0, "%s body driven by the analog tone stays near its level (%.1f dB)",
               materialTable()[(size_t) material].name, levelDb);
        CHECK (similarity < 0.9, "%s body must colour the tone (similarity %.2f)", materialTable()[(size_t) material].name, similarity);
        CHECK (gAudioAllocations.load() == 0, "ANALOG -> BODY must not allocate");
    }
}

static void testBodyRingsOnAndEnds()
{
    BodyRig rig (MaterialId::Steel);
    rig.link.noteOn (57, 0.9f, 0);
    rig.run (24000);
    rig.analog.noteOff (57, 0);
    rig.body.noteOff (57, 0);
    const auto tail = rig.run (24000);
    CHECK (rig.analog.activeVoiceCount() == 0, "the analog voice ends after its release");
    CHECK (rms (tail, 12000, 12000) > 1.0e-3, "the steel body rings on after the analog note (rms %.5f)", rms (tail, 12000, 12000));
    rig.run (48000 * 12);
    CHECK (rig.body.activeVoiceCount() == 0, "and finally falls silent");
}

static void testBodyNoStuckVoices()
{
    // More notes than voices: stolen bodies must take their analog voices with them.
    BodyRig rig (MaterialId::Glass, 0.3f, 0.2f);
    const auto out = rig.run (48000 * 3, [&] (int pos)
    {
        if (pos < 48000 && pos % 1024 == 0)
            rig.link.noteOn (40 + (pos / 1024) % 40, 0.8f, 0);
        if (pos >= 48000 && pos < 48000 + 256)   // blocks are 256 samples
            for (int n = 0; n < 128; ++n) { rig.analog.noteOff (n, 0); rig.body.noteOff (n, 0); }
    });
    bool finite = true;
    for (float v : out) finite = finite && std::isfinite (v);
    CHECK (finite, "47 overlapping body notes stay finite");
    rig.run (48000 * 15);
    CHECK (rig.analog.activeVoiceCount() == 0 && rig.body.activeVoiceCount() == 0,
           "no stuck voices after stealing (analog %d, body %d)", rig.analog.activeVoiceCount(), rig.body.activeVoiceCount());
}

// ---------------------------------------------------------------------------
// Sample Synth (Engine Three)
// ---------------------------------------------------------------------------

namespace ss = monolith::sample;

static std::shared_ptr<ss::SampleData> makeSample (std::vector<float> l, std::vector<float> r, double rate)
{
    const float* ch[2] = { l.data(), r.empty() ? l.data() : r.data() };
    return ss::SampleData::fromChannels (ch, r.empty() ? 1 : 2, (int) l.size(), rate, "test");
}

static ss::SampleParams exactParams (ss::Interpolation mode)
{
    ss::SampleParams p;
    p.interpolation = mode;
    p.attack = 0.0f; p.sustain = 1.0f; p.velocity = 0.0f; p.gainDb = 0.0f; p.release = 0.05f;
    return p;
}

// Renders the engine in 256-sample blocks; 'at' runs before each block.
static std::pair<std::vector<float>, std::vector<float>> runSample (ss::SampleEngine& e, int len, std::function<void (int)> at = {})
{
    std::vector<float> l ((size_t) len, 0.0f), r ((size_t) len, 0.0f);
    for (int pos = 0; pos < len; pos += 256)
    {
        if (at) at (pos);
        gInAudio = true;
        e.process ({ l.data() + pos, r.data() + pos, std::min (256, len - pos) });
        gInAudio = false;
    }
    return { l, r };
}

static ss::SampleInstrument* oneZone (std::shared_ptr<const ss::SampleData> s, int root = 60)
{
    auto* inst = new ss::SampleInstrument();
    ss::Zone z;
    z.sample = std::move (s);
    z.root = root;
    inst->zones.push_back (z);
    return inst;
}

static void testSampleRootIdentity()
{
    // The spec's criterion: playback at the root note is identical to the source.
    Pcg32 rng (3);
    std::vector<float> l (30000), r (30000);
    for (size_t i = 0; i < l.size(); ++i) { l[i] = 0.8f * rng.nextBipolar(); r[i] = 0.5f * rng.nextBipolar(); }
    for (int m = 0; m < (int) ss::Interpolation::Count; ++m)
        for (const bool stereo : { false, true })
        {
            ss::SampleEngine e;
            e.prepare (48000.0f);
            e.setParams (exactParams ((ss::Interpolation) m));
            e.submit (oneZone (makeSample (l, stereo ? r : std::vector<float> {}, 48000.0)));
            auto out = runSample (e, 32768, [&] (int pos) { if (pos == 0) { e.process ({ nullptr, nullptr, 0 }); e.noteOn (60, 1.0f); } });
            bool same = true;
            for (size_t i = 0; i < l.size(); ++i)
                if (out.first[i] != l[i] || out.second[i] != (stereo ? r[i] : l[i])) { same = false; break; }
            const bool silentAfter = rms (out.first, l.size() + 16, 1000) == 0.0;
            CHECK (same && silentAfter, "%s, %s: root-note playback must be bit-identical to the source",
                   ss::interpolationName ((ss::Interpolation) m), stereo ? "stereo" : "mono");
        }
}

static void testSamplePitchAndRate()
{
    // A 44.1 kHz recording of 1 kHz, played at 48 kHz: root = 1 kHz exactly, +12 = 2 kHz, -7 = a fifth down.
    std::vector<float> tone (44100 * 3);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.5f * (float) std::sin (2.0 * M_PI * 1000.0 * (double) i / 44100.0);
    for (const auto& [semis, expect] : { std::pair<int, double> { 0, 1000.0 }, { 12, 2000.0 }, { -7, 1000.0 * std::pow (2.0, -7.0 / 12.0) } })
    {
        ss::SampleEngine e;
        e.prepare (48000.0f);
        e.setParams (exactParams (ss::Interpolation::Sinc));
        e.submit (oneZone (makeSample (tone, {}, 44100.0)));
        auto out = runSample (e, 72000, [&] (int pos) { if (pos == 0) { e.process ({ nullptr, nullptr, 0 }); e.noteOn (60 + semis, 1.0f); } });
        const double cents = 1200.0 * std::log2 (measureFreq (out.first, expect * 1.0003, 48000.0) / expect);
        CHECK (std::fabs (cents) < 0.5, "%+d st from a 44.1 kHz file at 48 kHz: %.3f cents off", semis, cents);
    }
}

static void testSampleSincAntiAlias()
{
    // 15 kHz played two octaves up (60 kHz): nothing may fold back into the audio band.
    std::vector<float> tone (48000 * 2);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.5f * (float) std::sin (2.0 * M_PI * 15000.0 * (double) i / 48000.0);
    auto levelDb = [&] (ss::Interpolation m)
    {
        ss::SampleEngine e;
        e.prepare (48000.0f);
        e.setParams (exactParams (m));
        e.submit (oneZone (makeSample (tone, {}, 48000.0)));
        auto out = runSample (e, 20000, [&] (int pos) { if (pos == 0) { e.process ({ nullptr, nullptr, 0 }); e.noteOn (84, 1.0f); } });
        return 20.0 * std::log10 (rms (out.first, 2000, 16000) / (0.5 / std::sqrt (2.0)) + 1.0e-12);
    };
    const double sinc = levelDb (ss::Interpolation::Sinc), linear = levelDb (ss::Interpolation::Linear);
    CHECK (sinc < -45.0, "sinc: a 60 kHz partial must not alias into the band (%.1f dB)", sinc);
    CHECK (linear > sinc + 20.0, "linear interpolation aliases clearly more (%.1f dB) - sinc is doing its job", linear);
}

static void testSampleLoops()
{
    // Exactly 100-sample periods; a loop over 10 periods must continue the sine seamlessly.
    std::vector<float> tone (5000);
    for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.5f * (float) std::sin (2.0 * M_PI * (double) i / 100.0);
    auto make = [&] (ss::LoopMode mode)
    {
        auto* inst = oneZone (makeSample (tone, {}, 48000.0));
        auto& z = inst->zones[0];
        z.loop = mode; z.loopStart = 1000; z.loopEnd = 2000;
        return inst;
    };
    {
        ss::SampleEngine e;
        e.prepare (48000.0f);
        e.setParams (exactParams (ss::Interpolation::Sinc));
        e.submit (make (ss::LoopMode::Forward));
        auto out = runSample (e, 48000, [&] (int pos) { if (pos == 0) { e.process ({ nullptr, nullptr, 0 }); e.noteOn (60, 1.0f); } });
        float err = 0.0f;
        for (size_t i = 0; i < out.first.size(); ++i)
            err = std::max (err, std::fabs (out.first[i] - 0.5f * (float) std::sin (2.0 * M_PI * (double) i / 100.0)));
        CHECK (err < 1.0e-3f, "forward loop over whole periods must be seamless for 1 s (err %.2e)", (double) err);
    }
    {
        ss::SampleEngine e;
        e.prepare (48000.0f);
        e.setParams (exactParams (ss::Interpolation::Cubic));
        e.submit (make (ss::LoopMode::PingPong));
        auto out = runSample (e, 48000, [&] (int pos) { if (pos == 0) { e.process ({ nullptr, nullptr, 0 }); e.noteOn (60, 1.0f); } });
        CHECK (rms (out.first, 40000, 8000) > 0.2 && e.activeVoiceCount() == 1, "ping-pong keeps the note alive past the sample's end");
    }
    {
        // Until release: loops while held, then plays out to the end and stops.
        ss::SampleEngine e;
        e.prepare (48000.0f);
        auto p = exactParams (ss::Interpolation::Sinc);
        p.release = 5.0f;   // a long release: the end of the sample must end the voice first
        e.setParams (p);
        e.submit (make (ss::LoopMode::ForwardUntilRelease));
        runSample (e, 24000, [&] (int pos) { if (pos == 0) { e.process ({ nullptr, nullptr, 0 }); e.noteOn (60, 1.0f); } });
        CHECK (e.activeVoiceCount() == 1, "held: still looping after 0.5 s");
        e.noteOff (60);
        runSample (e, 9600);
        CHECK (e.activeVoiceCount() == 0, "released: plays to the end of the sample, then stops");
    }
}

static ss::SampleInstrument* dcZones (std::initializer_list<std::tuple<int, int, int, int, int, float>> spec)
{
    // (keyLo, keyHi, velLo, velHi, rrGroup, dc value)
    auto* inst = new ss::SampleInstrument();
    for (const auto& [klo, khi, vlo, vhi, rr, value] : spec)
    {
        ss::Zone z;
        z.sample = makeSample (std::vector<float> (4800, value), {}, 48000.0);
        z.keyLo = klo; z.keyHi = khi; z.velLo = vlo; z.velHi = vhi; z.rrGroup = rr; z.root = 60;
        inst->zones.push_back (z);
    }
    return inst;
}

static float levelOfNote (ss::SampleEngine& e, int note, float vel)
{
    auto out = runSample (e, 512, [&] (int pos) { if (pos == 0) e.noteOn (note, vel); });
    const float v = out.first[300];
    e.allNotesOff();
    runSample (e, 1024);
    return v;
}

static void testSampleZonesAndRoundRobin()
{
    ss::SampleEngine e;
    e.prepare (48000.0f);
    e.setParams (exactParams (ss::Interpolation::Linear));
    e.submit (dcZones ({ { 0, 59, 1, 127, 0, 0.1f }, { 60, 127, 1, 63, 0, 0.2f }, { 60, 127, 64, 127, 0, 0.3f },
                         { 100, 100, 1, 127, 1, 0.01f }, { 100, 100, 1, 127, 1, 0.02f }, { 100, 100, 1, 127, 1, 0.03f } }));
    runSample (e, 256);
    CHECK (std::fabs (levelOfNote (e, 40, 1.0f) - 0.1f) < 1.0e-5f, "key 40 plays the low zone");
    CHECK (std::fabs (levelOfNote (e, 70, 0.3f) - 0.2f) < 1.0e-5f, "key 70 soft plays the soft layer");
    CHECK (std::fabs (levelOfNote (e, 70, 0.9f) - 0.3f) < 1.0e-5f, "key 70 hard plays the hard layer");
    float seq[4];
    for (auto& v : seq) v = levelOfNote (e, 100, 0.3f) - 0.2f;   // key 100 also hits the soft layer (0.2)
    CHECK (std::fabs (seq[0] - 0.01f) < 1.0e-5f && std::fabs (seq[1] - 0.02f) < 1.0e-5f
           && std::fabs (seq[2] - 0.03f) < 1.0e-5f && std::fabs (seq[3] - 0.01f) < 1.0e-5f,
           "round-robin takes turns (%.3f %.3f %.3f %.3f)", (double) seq[0], (double) seq[1], (double) seq[2], (double) seq[3]);
}

static void testSampleInstrumentSwapIsSafe()
{
    ss::SampleEngine e;
    e.prepare (48000.0f);
    e.setParams (exactParams (ss::Interpolation::Sinc));
    auto a = makeSample (std::vector<float> (48000 * 2, 0.25f), {}, 48000.0);
    std::weak_ptr<ss::SampleData> watchA = a;
    e.submit (oneZone (a));
    a.reset();
    runSample (e, 256);
    e.noteOn (60, 1.0f);
    gAudioAllocations = 0;
    runSample (e, 2048);

    // Swap while the note plays: the old instrument must outlive its voice.
    e.submit (oneZone (makeSample (std::vector<float> (4800, 0.5f), {}, 48000.0)));
    auto during = runSample (e, 4096);
    e.collectGarbage();
    CHECK (! watchA.expired() && std::fabs (during.first[4000] - 0.25f) < 1.0e-5f, "the playing note keeps its sample after the swap");
    CHECK (gAudioAllocations.load() == 0, "swapping instruments must not allocate on the audio thread (%ld)", gAudioAllocations.load());
    e.noteOff (60);
    runSample (e, 48000);
    e.collectGarbage();
    CHECK (watchA.expired(), "once no voice uses it, the old instrument is freed (on the message thread)");
    e.noteOn (60, 1.0f);
    auto after = runSample (e, 512);
    CHECK (std::fabs (after.first[300] - 0.5f) < 1.0e-5f, "new notes play the new instrument");
}

static void testSampleFx()
{
    std::vector<float> x (4800), y;
    for (size_t i = 0; i < x.size(); ++i) x[i] = 0.7f * (float) std::sin (2.0 * M_PI * 220.0 * (double) i / 48000.0);
    auto run = [&] (SampleFxParams p)
    {
        SampleFx fx;
        fx.prepare (48000.0f);
        fx.setParameters (p);
        std::vector<float> l = x, r = x;
        fx.process (l.data(), r.data(), (int) l.size());
        return l;
    };
    CHECK (run ({}) == x, "all effects off: untouched");
    SampleFxParams bits; bits.bits = 3.0f;
    const auto b = run (bits);
    std::vector<float> levels;
    for (float v : b) if (std::find (levels.begin(), levels.end(), v) == levels.end()) levels.push_back (v);
    CHECK (levels.size() <= 9, "3 bits leave at most 9 levels (%zu)", levels.size());
    SampleFxParams rate; rate.rateHz = 4800.0f;
    const auto d = run (rate);
    int changes = 0;
    for (size_t i = 1; i < d.size(); ++i) if (d[i] != d[i - 1]) ++changes;
    CHECK (std::abs (changes - 480) <= 2, "4.8 kHz decimation changes value 4800 times a second (%d in 0.1 s)", changes);
    bool bounded = true;
    for (int t = 0; t < (int) DistortionType::Count; ++t)
    {
        SampleFxParams dist; dist.type = (DistortionType) t; dist.drive = 1.0f;
        for (float v : run (dist)) bounded = bounded && std::isfinite (v) && std::fabs (v) < 1.5f;
    }
    CHECK (bounded, "every distortion type at full drive stays finite and bounded");
}

// ---------------------------------------------------------------------------
// Sample Synth, granular (Phase 5)
// ---------------------------------------------------------------------------

static std::shared_ptr<ss::SampleData> twoToneSample()
{
    // First second 440 Hz, second second 880 Hz.
    std::vector<float> x (96000);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = 0.5f * (float) std::sin (2.0 * M_PI * (i < 48000 ? 440.0 : 880.0) * (double) i / 48000.0);
    return makeSample (x, {}, 48000.0);
}

static std::vector<float> runGranular (ss::GranularParams g, int note, int len, uint64_t seedSalt = 0)
{
    ss::SampleEngine e;
    e.prepare (48000.0f);
    auto p = exactParams (ss::Interpolation::Cubic);
    p.mode = ss::PlayMode::Granular;
    p.granular = g;
    e.setParams (p);
    e.submit (oneZone (twoToneSample()));
    for (uint64_t k = 0; k < seedSalt; ++k) { e.process ({ nullptr, nullptr, 0 }); e.noteOn (60, 1.0f); e.allNotesOff(); }
    return runSample (e, len, [&] (int pos) { if (pos == 0) { e.process ({ nullptr, nullptr, 0 }); e.noteOn (note, 1.0f); } }).first;
}

static double toneRatioDb (const std::vector<float>& x, size_t start, size_t len, double fa, double fb)
{
    return 10.0 * std::log10 (goertzelPower (x, start, len, fa, 48000.0) / std::max (1.0e-30, goertzelPower (x, start, len, fb, 48000.0)));
}

static void testGranularPositionAndPitch()
{
    ss::GranularParams g;
    g.spray = 0.02f; g.sizeMs = 60.0f; g.density = 40.0f; g.panSpread = 0.0f;
    g.position = 0.25f;
    const auto early = runGranular (g, 60, 48000);
    g.position = 0.75f;
    const auto late = runGranular (g, 60, 48000);
    g.position = 0.25f;
    const auto up = runGranular (g, 72, 48000);
    CHECK (toneRatioDb (early, 8000, 32768, 440.0, 880.0) > 20.0, "position 25 %% plays the 440 Hz part (%.1f dB)", toneRatioDb (early, 8000, 32768, 440.0, 880.0));
    CHECK (toneRatioDb (late, 8000, 32768, 880.0, 440.0) > 20.0, "position 75 %% plays the 880 Hz part (%.1f dB)", toneRatioDb (late, 8000, 32768, 880.0, 440.0));
    CHECK (toneRatioDb (up, 8000, 32768, 880.0, 440.0) > 20.0, "+12 st grains of the 440 Hz part sound at 880 Hz (%.1f dB)", toneRatioDb (up, 8000, 32768, 880.0, 440.0));
    const double level = 20.0 * std::log10 (rms (early, 8000, 32768) / (0.5 / std::sqrt (2.0)));
    CHECK (std::fabs (level) < 6.0, "the cloud stays near the source level (%.1f dB)", level);
}

static void testGranularScan()
{
    ss::GranularParams g;
    g.spray = 0.0f; g.sizeMs = 50.0f; g.density = 50.0f; g.panSpread = 0.0f;
    g.position = 0.05f;
    g.scan = 1.0f;   // real time: after ~1 s the position reaches the 880 Hz half
    const auto x = runGranular (g, 60, 72000);
    CHECK (toneRatioDb (x, 2000, 16384, 440.0, 880.0) > 15.0 && toneRatioDb (x, 52000, 16384, 880.0, 440.0) > 15.0,
           "scan carries the position through the recording (%.1f / %.1f dB)",
           toneRatioDb (x, 2000, 16384, 440.0, 880.0), toneRatioDb (x, 52000, 16384, 880.0, 440.0));
}

static void testGranularStress()
{
    Pcg32 rng (12);
    bool finite = true;
    float peak = 0.0f;
    gAudioAllocations = 0;
    for (int set = 0; set < 20; ++set)
    {
        ss::GranularParams g;
        g.position = rng.nextFloat(); g.scan = 4.0f * rng.nextBipolar(); g.spray = rng.nextFloat();
        g.sizeMs = 5.0f + 995.0f * rng.nextFloat(); g.density = 1.0f + 199.0f * rng.nextFloat();
        g.pitchRandom = 1200.0f * rng.nextFloat(); g.panSpread = rng.nextFloat(); g.reverse = rng.nextFloat();
        g.shape = (ss::GrainShape) (set % 3);
        ss::SampleEngine e;
        e.prepare (48000.0f);
        auto p = exactParams (ss::Interpolation::Cubic);
        p.mode = ss::PlayMode::Granular;
        p.granular = g;
        e.setParams (p);
        e.submit (oneZone (twoToneSample()));
        auto out = runSample (e, 24000, [&] (int pos)
        {
            if (pos == 0) e.process ({ nullptr, nullptr, 0 });
            if (pos % 2048 == 0) { gInAudio = true; e.noteOn (36 + (int) (rng.nextFloat() * 60), 1.0f); gInAudio = false; }
        });
        for (float v : out.first) { finite = finite && std::isfinite (v); peak = std::max (peak, std::fabs (v)); }
    }
    CHECK (finite && peak < 8.0f, "20 random granular settings with chords stay finite and bounded (peak %.2f)", (double) peak);
    CHECK (gAudioAllocations.load() == 0, "granular playback must not allocate (%ld)", gAudioAllocations.load());
}

// ---------------------------------------------------------------------------
// Sample Synth TRANSFORM modes (Phase 5)
// ---------------------------------------------------------------------------

static std::vector<float> sineSamples (double freq, int len, float amp = 0.5f)
{
    std::vector<float> x ((size_t) len);
    for (size_t i = 0; i < x.size(); ++i) x[i] = amp * (float) std::sin (2.0 * M_PI * freq * (double) i / 48000.0);
    return x;
}

struct ModeRig
{
    ss::SampleEngine e;
    ss::SampleParams p = exactParams (ss::Interpolation::Cubic);

    ModeRig (ss::PlayMode mode, ss::SampleInstrument* inst)
    {
        e.prepare (48000.0f);
        p.mode = mode;
        p.release = 0.05f;
        e.setParams (p);
        e.submit (inst);
        e.process ({ nullptr, nullptr, 0 });
    }
    std::vector<float> play (int note, int len, std::function<void (int)> at = {})
    {
        return runSample (e, len, [&] (int pos)
        {
            if (at) at (pos);
            if (pos == 0) { gInAudio = true; e.noteOn (note, 1.0f); gInAudio = false; }
        }).first;
    }
};

static void testStretchSpeedAndPitch()
{
    {
        ModeRig r (ss::PlayMode::Stretch, oneZone (makeSample (sineSamples (440.0, 48000), {}, 48000.0)));
        r.p.transform.speed = 0.5f;
        r.e.setParams (r.p);
        gAudioAllocations = 0;
        const auto x = r.play (60, 48000 * 3);
        CHECK (gAudioAllocations.load() == 0, "stretch must not allocate on the audio thread, note-on included (%ld)", gAudioAllocations.load());
        CHECK (rms (x, 0, 960) > 0.05, "the stretched note starts at once (first 20 ms rms %.4f)", rms (x, 0, 960));
        CHECK (rms (x, 80000, 9600) > 0.1 && rms (x, 110000, 9600) < 0.01,
               "half speed lasts twice as long (1.7 s: %.3f, 2.3 s: %.4f)", rms (x, 80000, 9600), rms (x, 110000, 9600));
        const double cents = 1200.0 * std::log2 (measureFreq (x, 440.0 * 1.0003, 48000.0) / 440.0);
        CHECK (std::fabs (cents) < 5.0, "and keeps its pitch (%.2f cents)", cents);
    }
    {
        ModeRig r (ss::PlayMode::Stretch, oneZone (makeSample (sineSamples (440.0, 96000), {}, 48000.0)));
        const auto x = r.play (72, 48000 * 2);
        const double cents = 1200.0 * std::log2 (measureFreq (x, 880.0 * 1.0003, 48000.0) / 880.0);
        CHECK (std::fabs (cents) < 5.0, "+12 st at normal speed sounds an octave up (%.2f cents)", cents);
    }
}

static void testStretchPoolLimit()
{
    ModeRig r (ss::PlayMode::Stretch, oneZone (makeSample (sineSamples (220.0, 48000), {}, 48000.0)));
    runSample (r.e, 256, [&] (int) { for (int k = 0; k < 12; ++k) r.e.noteOn (48 + k, 1.0f); });
    CHECK (r.e.activeVoiceCount() == ss::SampleEngine::kTransformSlots,
           "at most %d stretching voices at once (%d)", ss::SampleEngine::kTransformSlots, r.e.activeVoiceCount());
    r.e.allNotesOff();
    runSample (r.e, 4800);
    runSample (r.e, 256, [&] (int) { r.e.noteOn (60, 1.0f); });
    CHECK (r.e.activeVoiceCount() == 1, "processors return to the pool when their voices end");
}

static void testScanIsAWavetable()
{
    // A frame of noise played as a wavetable: periodic at the key's frequency.
    Pcg32 rng (8);
    std::vector<float> noise (48000);
    for (auto& v : noise) v = 0.5f * rng.nextBipolar();
    ModeRig r (ss::PlayMode::Scan, oneZone (makeSample (noise, {}, 48000.0)));
    const auto x = r.play (69, 48000);   // A4
    const double h1 = toneRatioDb (x, 8000, 32768, 440.0, 415.0), h2 = toneRatioDb (x, 8000, 32768, 880.0, 850.0);
    CHECK (h1 > 20.0 && h2 > 20.0, "scan turns a frame into a 440 Hz wave for A4 (%.1f / %.1f dB above the gaps)", h1, h2);
}

static void testScrubFollowsMotion()
{
    ModeRig r (ss::PlayMode::Scrub, oneZone (makeSample (sineSamples (300.0, 96000), {}, 48000.0)));
    r.p.transform.inertiaMs = 50.0f;
    r.e.setParams (r.p);
    const auto still = r.play (60, 48000);
    CHECK (rms (still, 24000, 24000) < 0.005, "a resting playhead is silent (%.5f)", rms (still, 24000, 24000));
    const auto moving = runSample (r.e, 48000, [&] (int pos)
    {
        r.p.transform.position = 0.3f + 0.4f * (float) pos / 48000.0f;   // a slow sweep: about real speed
        r.e.setParams (r.p);
    }).first;
    CHECK (rms (moving, 12000, 24000) > 0.05, "moving it plays the recording (%.4f)", rms (moving, 12000, 24000));
}

static void testFoldStaysAroundPosition()
{
    std::vector<float> ramp (96000);
    for (size_t i = 0; i < ramp.size(); ++i) ramp[i] = (float) i / 96000.0f;   // the value tells where the playhead is
    ModeRig r (ss::PlayMode::Fold, oneZone (makeSample (ramp, {}, 48000.0)));
    r.p.transform.position = 0.5f;
    r.p.transform.widthMs = 50.0f;   // +-2400 samples = +-0.025
    r.e.setParams (r.p);
    const auto x = r.play (60, 48000 * 3);
    float lo = 1.0f, hi = 0.0f;
    for (size_t i = 2000; i < x.size(); ++i) { lo = std::min (lo, x[i]); hi = std::max (hi, x[i]); }
    CHECK (lo > 0.474f && hi < 0.526f && hi - lo > 0.04f, "fold keeps the playhead within +-50 ms of the position (%.4f..%.4f)", (double) lo, (double) hi);
    CHECK (r.e.activeVoiceCount() == 1, "and keeps playing past the recording's length");
}

static void testMorphBetweenZones()
{
    auto level = [] (float morph, double f)
    {
        auto* inst = new ss::SampleInstrument();
        for (const double hz : { 440.0, 880.0 })
        {
            ss::Zone z;
            z.sample = makeSample (sineSamples (hz, 48000), {}, 48000.0);
            z.root = 60;
            z.keyLo = z.keyHi = hz < 500.0 ? 60 : 61;   // C4 plays zone A, its neighbour is B
            inst->zones.push_back (z);
        }
        ModeRig r (ss::PlayMode::Morph, inst);
        r.p.transform.morph = morph;
        r.e.setParams (r.p);
        const auto x = r.play (60, 48000);
        return std::make_pair (toneRatioDb (x, 12000, 32768, f, f * 1.1), rms (x, 12000, 32768));
    };
    const auto a = level (0.0f, 440.0), b = level (1.0f, 880.0);
    CHECK (a.first > 20.0 && b.first > 20.0, "morph 0 plays zone A (440 Hz), 1 plays zone B (880 Hz) (%.1f / %.1f dB)", a.first, b.first);
    auto* inst = new ss::SampleInstrument();
    for (const double hz : { 440.0, 880.0 })
    {
        ss::Zone z;
        z.sample = makeSample (sineSamples (hz, 48000), {}, 48000.0);
        z.root = 60; z.keyLo = z.keyHi = hz < 500.0 ? 60 : 61;
        inst->zones.push_back (z);
    }
    ModeRig r (ss::PlayMode::Morph, inst);
    r.p.transform.morph = 0.5f;
    r.e.setParams (r.p);
    const auto x = r.play (60, 48000);
    const double balance = 10.0 * std::log10 (goertzelPower (x, 12000, 32768, 440.0, 48000.0) / goertzelPower (x, 12000, 32768, 880.0, 48000.0));
    CHECK (std::fabs (balance) < 6.0, "morph 0.5 holds both (440 vs 880 Hz: %.1f dB)", balance);
    CHECK (a.second > 0.1 && b.second > 0.1, "morph keeps the level (%.3f / %.3f rms)", a.second, b.second);
}

static void testTransformRealtime()
{
    // Every transform mode: chords, parameter sweeps and note offs with no allocation;
    // plus the cost of 8 stretching voices.
    Pcg32 rng (21);
    std::vector<float> noise (96000);
    for (auto& v : noise) v = 0.3f * rng.nextBipolar();
    for (int m = (int) ss::PlayMode::Stretch; m < (int) ss::PlayMode::Count; ++m)
    {
        auto* inst = new ss::SampleInstrument();
        for (int k = 0; k < 2; ++k)
        {
            ss::Zone z;
            z.sample = makeSample (noise, {}, 44100.0);
            z.keyLo = k == 0 ? 0 : 64; z.keyHi = k == 0 ? 63 : 127;
            inst->zones.push_back (z);
        }
        ModeRig r ((ss::PlayMode) m, inst);
        gAudioAllocations = 0;
        const auto x = runSample (r.e, 48000 * 2, [&] (int pos)
        {
            if (pos % 4800 == 0)
            {
                gInAudio = true;
                r.e.noteOn (36 + (int) (rng.nextFloat() * 60.0f), 1.0f);
                if (pos % 9600 == 0) r.e.noteOff (36 + (int) (rng.nextFloat() * 60.0f));
                gInAudio = false;
            }
            r.p.transform.speed = 0.25f + 2.0f * rng.nextFloat();
            r.p.transform.formant = 24.0f * rng.nextBipolar();
            r.p.transform.position = rng.nextFloat();
            r.p.transform.morph = rng.nextFloat();
            r.p.transform.frameMs = 5.0f + 195.0f * rng.nextFloat();
            r.p.transform.widthMs = 5.0f + 500.0f * rng.nextFloat();
            r.e.setParams (r.p);
        }).first;
        float peak = 0.0f; bool finite = true;
        for (const float v : x) { peak = std::max (peak, std::fabs (v)); finite = finite && std::isfinite (v); }
        CHECK (gAudioAllocations.load() == 0 && finite && peak < 8.0f, "%s: no allocation, finite, bounded (alloc %ld, peak %.2f)",
               ss::playModeName ((ss::PlayMode) m), gAudioAllocations.load(), (double) peak);
    }

    ModeRig r (ss::PlayMode::Stretch, oneZone (makeSample (noise, {}, 48000.0)));
    r.p.transform.speed = 0.5f;
    r.p.transform.formant = 3.0f;
    r.e.setParams (r.p);
    runSample (r.e, 256, [&] (int) { for (int k = 0; k < 8; ++k) r.e.noteOn (48 + 3 * k, 1.0f); });
    const auto t0 = std::chrono::steady_clock::now();
    runSample (r.e, 48000 * 2);
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("    8 stretch voices: %.1f %% of one core\n", 100.0 * secs / 2.0);
    CHECK (secs < 2.0, "8 stretching voices run faster than real time (%.2f s for 2 s)", secs);
}

// ---------------------------------------------------------------------------
// SUPERSAW (Phase 6)
// ---------------------------------------------------------------------------
namespace sw = monolith::supersaw;

static sw::SawParams openSaw()
{
    sw::SawParams p;
    p.cutoffHz = 20000.0f;
    p.keyTrack = 0.0f;
    p.resonance = 0.0f;
    p.ampEnv = { 0.001f, 0.1f, 1.0f, 0.05f };
    p.velocity = 0.0f;
    p.drift = 0.0f;
    return p;
}

struct SawRun { std::vector<float> l, r; };

static SawRun runSaw (sw::SuperSawEngine& e, int len, const std::function<void (int)>& at = {})
{
    SawRun out { std::vector<float> ((size_t) len, 0.0f), std::vector<float> ((size_t) len, 0.0f) };
    constexpr int kBlock = 64;
    for (int pos = 0; pos < len; pos += kBlock)
    {
        if (at) { gInAudio = true; at (pos); gInAudio = false; }
        const int n = std::min (kBlock, len - pos);
        gInAudio = true;
        e.process ({ out.l.data() + pos, out.r.data() + pos, n });
        gInAudio = false;
    }
    return out;
}

static void testSawLayout()
{
    for (int c = 0; c < (int) sw::SawConfig::Count; ++c)
        for (const float d : { 1.0f, 3.5f, 7.0f, 16.0f })
            for (const float mix : { 0.0f, 1.0f })
            {
                sw::SawParams p;
                p.config = (sw::SawConfig) c;
                p.density = d;
                p.mix = mix;
                const auto l = sw::makeLayout (p);
                double e = 0.0;
                for (int i = 0; i < l.count; ++i) e += (double) l.gain[(size_t) i] * l.gain[(size_t) i];
                CHECK (std::fabs (e - 1.0) < 1.0e-4, "%s, density %.1f, mix %.0f: power-normalised (%.5f)",
                       sw::sawConfigName ((sw::SawConfig) c), (double) d, (double) mix, e);
            }

    auto layout = [] (sw::SawConfig c, float density, float detune = 1.0f)
    {
        sw::SawParams p;
        p.config = c; p.density = density; p.detune = detune; p.width = 1.0f;
        return sw::makeLayout (p);
    };
    const auto classic = layout (sw::SawConfig::Classic, 7.0f);
    float lo = 0.0f, hi = 0.0f, panSum = 0.0f;
    for (int i = 0; i < classic.count; ++i) { lo = std::min (lo, classic.cents[(size_t) i]); hi = std::max (hi, classic.cents[(size_t) i]); panSum += classic.pan[(size_t) i]; }
    CHECK (classic.cents[0] == 0.0f && std::max (hi, -lo) > 99.0f && std::max (hi, -lo) < 101.0f && hi > 85.0f && lo < -85.0f,
           "Classic 7 at full detune: centre 0, outer saw at 100 cents (%.1f / %.1f)", (double) lo, (double) hi);
    CHECK (std::fabs (panSum) < 1.0e-4f, "pairs split left / right evenly (pan sum %.5f)", (double) panSum);

    // SPREAD: the inner pair moves toward the centre as the curve concentrates.
    {
        sw::SawParams a; a.density = 7.0f; a.detune = 1.0f; a.spread = 0.0f;
        sw::SawParams b = a; b.spread = 1.0f;
        const float linear = std::fabs (sw::makeLayout (a).cents[1]), concentrated = std::fabs (sw::makeLayout (b).cents[1]);
        CHECK (concentrated < 0.5f * linear, "SPREAD 1 pulls the inner saws toward the centre (%.1f vs %.1f cents linear)",
               (double) concentrated, (double) linear);
    }
    const auto dense = layout (sw::SawConfig::Dense, 16.0f), wide = layout (sw::SawConfig::Wide, 7.0f, 0.6f), classic6 = layout (sw::SawConfig::Classic, 7.0f, 0.6f);
    CHECK (dense.count == 16 && dense.outerCents < 0.5f * classic.outerCents, "Dense: 16 saws in a narrow spread (%.1f cents)", (double) dense.outerCents);
    CHECK (wide.outerCents > 1.3f * classic6.outerCents, "Wide: wider than Classic at the same DETUNE (%.1f vs %.1f cents)",
           (double) wide.outerCents, (double) classic6.outerCents);
    const auto asym = layout (sw::SawConfig::Asymmetric, 11.0f);
    int above = 0, below = 0;
    for (int i = 1; i < asym.count; ++i) (asym.cents[(size_t) i] > 0.0f ? above : below)++;
    CHECK (above > below + 2, "Asymmetric: more saws above than below (%d / %d)", above, below);

    sw::SawParams cp;
    cp.config = sw::SawConfig::Custom; cp.density = 4.0f; cp.detune = 1.0f;
    cp.custom.offset[3] = 0.5f; cp.custom.level[3] = 0.0f;
    const auto custom = sw::makeLayout (cp);
    CHECK (std::fabs (custom.cents[3] - 50.0f) < 0.01f && custom.gain[3] == 0.0f, "Custom: your table decides offset and level");

    // DENSITY is continuous: just below and just above a whole number give (nearly) the same layout.
    for (const auto c : { sw::SawConfig::Classic, sw::SawConfig::Asymmetric, sw::SawConfig::Experimental })
    {
        const auto x = layout (c, 4.999f), y = layout (c, 5.001f);
        float worstCents = 0.0f, worstGain = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            worstCents = std::max (worstCents, std::fabs (x.cents[(size_t) i] - y.cents[(size_t) i]));
            worstGain = std::max (worstGain, std::fabs (x.gain[(size_t) i] - y.gain[(size_t) i]));
        }
        CHECK (worstCents < 0.5f && worstGain < 0.01f && y.gain[5] < 0.002f, "%s: DENSITY 4.999 -> 5.001 changes nothing audible (%.3f ct, %.4f)",
               sw::sawConfigName (c), (double) worstCents, (double) worstGain);
    }
}

static void testSawLevelAndPitch()
{
    // The level stays put whatever DENSITY / DETUNE / MIX do.
    // (Random start phases: at very small detune the saws beat slowly, so the level is
    // measured over 2 s at settings where the beating averages out.)
    double ref = 0.0;
    for (const float d : { 1.0f, 3.0f, 7.0f, 16.0f })
        for (const float det : { 0.5f, 1.0f })
        {
            sw::SuperSawEngine e;
            e.prepare (48000.0f);
            auto p = openSaw();
            p.density = d; p.detune = det; p.width = 0.0f;
            e.setParams (p);
            const auto x = runSaw (e, 48000 * 2, [&] (int pos) { if (pos == 0) e.noteOn (57, 1.0f); });
            const double r = rms (x.l, 4800, 91000);
            if (ref == 0.0) ref = r;
            CHECK (std::fabs (20.0 * std::log10 (r / ref)) < 1.5, "density %.0f detune %.1f: level within 1.5 dB (%+.2f dB)",
                   (double) d, (double) det, 20.0 * std::log10 (r / ref));
        }

    sw::SuperSawEngine e;
    e.prepare (48000.0f);
    auto p = openSaw();
    p.density = 1.0f;
    e.setParams (p);
    const auto x = runSaw (e, 96000, [&] (int pos) { if (pos == 0) e.noteOn (69, 1.0f); });
    const double cents = 1200.0 * std::log2 (measureFreq (x.l, 440.0 * 1.0003, 48000.0) / 440.0);
    CHECK (std::fabs (cents) < 0.5, "A4 sounds at 440 Hz (%.3f cents)", cents);
}

static void testSawAlias()
{
    sw::SuperSawEngine e;
    e.prepare (48000.0f);
    auto p = openSaw();
    p.density = 1.0f;
    p.fine = 24.4f;   // note 95 + 24.4 cents = 2003 Hz, off the 48 kHz grid
    e.setParams (p);
    const auto x = runSaw (e, 75000, [&] (int pos) { if (pos == 0) e.noteOn (95, 1.0f); });
    const double a = worstAliasDb (x.l, midiNoteToHz (95.244f), 48000.0);
    CHECK (a < -80.0, "saw at 2 kHz through the whole voice: alias products %.1f dB (below -80 dB)", a);

    p.drive = 0.5f;
    e.setParams (p);
    e.allNotesOff();
    runSaw (e, 4800);
    const auto y = runSaw (e, 75000, [&] (int pos) { if (pos == 0) e.noteOn (95, 1.0f); });
    const double ad = worstAliasDb (y.l, midiNoteToHz (95.244f), 48000.0);
    CHECK (ad < -60.0, "with drive 50 %% (4x oversampled): alias %.1f dB (below -60 dB)", ad);
}

static void testSawStereo()
{
    for (const float st : { 0.0f, 1.0f })
    {
        sw::SuperSawEngine e;
        e.prepare (48000.0f);
        auto p = openSaw();
        p.width = st;
        p.detune = 0.5f;
        e.setParams (p);
        const auto x = runSaw (e, 48000, [&] (int pos) { if (pos == 0) e.noteOn (48, 1.0f); });
        double lr = 0.0, ll = 0.0, rr = 0.0;
        for (size_t i = 4800; i < x.l.size(); ++i) { lr += x.l[i] * x.r[i]; ll += x.l[i] * x.l[i]; rr += x.r[i] * x.r[i]; }
        const double corr = lr / std::sqrt (ll * rr);
        if (st == 0.0f)
            CHECK (corr > 0.9999, "width 0: left = right (correlation %.5f)", corr);
        else
            CHECK (corr < 0.8 && std::fabs (10.0 * std::log10 (ll / rr)) < 1.5, "width 1: wide and balanced (correlation %.3f, L/R %.2f dB)",
                   corr, 10.0 * std::log10 (ll / rr));
    }
}

static void testSawDensitySweep()
{
    // DENSITY swept 1 -> 16 under a held chord: the steps between samples stay as small as at a fixed setting.
    auto worstStep = [] (bool sweep, float fixedDensity = 1.0f)
    {
        sw::SuperSawEngine e;
        e.prepare (48000.0f);
        auto p = openSaw();
        p.density = sweep ? 1.0f : fixedDensity;
        p.detune = 0.6f;
        e.setParams (p);
        const auto x = runSaw (e, 48000 * 2, [&] (int pos)
        {
            if (pos == 0) for (int n : { 48, 55, 60 }) e.noteOn (n, 1.0f);
            if (sweep) { p.density = 1.0f + 15.0f * (float) pos / 96000.0f; e.setParams (p); }
        });
        // Second difference (curvature) catches clicks better than the first.
        float worst = 0.0f;
        for (size_t i = 4802; i < x.l.size(); ++i)
            worst = std::max (worst, std::fabs (x.l[i] - 2.0f * x.l[i - 1] + x.l[i - 2]));
        return worst;
    };
    const float swept = worstStep (true), fixed = std::max (worstStep (false, 1.0f), worstStep (false, 16.0f));
    CHECK (swept < 1.1f * fixed, "DENSITY sweep 1 -> 16 without clicks (worst curvature %.4f, fixed settings %.4f)", (double) swept, (double) fixed);
}

static void testSawFilterTypes()
{
    // Cutoff 1 kHz on a low saw: LP keeps the lows, HP the highs, BP the middle.
    // Each band is measured against the unfiltered saw (LP 24 wide open), so the numbers are the filter's own.
    auto bands = [] (sw::SawFilter type, float cutoff = 1000.0f)
    {
        sw::SuperSawEngine e;
        e.prepare (48000.0f);
        auto p = openSaw();
        p.density = 1.0f; p.filterType = type; p.cutoffHz = cutoff; p.keyHighPass = false; p.phaseReset = true;
        e.setParams (p);
        const auto x = runSaw (e, 48000, [&] (int pos) { if (pos == 0) e.noteOn (33, 1.0f); });   // 55 Hz
        const double low = goertzelPower (x.l, 8000, 32768, 110.0, 48000.0);
        const double mid = goertzelPower (x.l, 8000, 32768, 990.0, 48000.0);
        const double high = goertzelPower (x.l, 8000, 32768, 7975.0, 48000.0);   // harmonic 145
        return std::array<double, 3> { 10.0 * std::log10 (low), 10.0 * std::log10 (mid), 10.0 * std::log10 (high) };
    };
    const auto ref = bands (sw::SawFilter::LP24, 20000.0f);
    auto att = [&] (sw::SawFilter t)
    {
        const auto b = bands (t);
        return std::array<double, 3> { b[0] - ref[0], b[1] - ref[1], b[2] - ref[2] };   // dB, 0 = untouched
    };
    for (const auto t : { sw::SawFilter::LP24, sw::SawFilter::LP12 })
    {
        const auto a = att (t);
        const double need = t == sw::SawFilter::LP24 ? -55.0 : -30.0;   // 3 octaves above: 24 or 12 dB per octave
        CHECK (a[0] > -3.0 && a[2] < need, "%s: lows kept (%.1f dB), highs cut (%.1f dB)", sw::sawFilterName (t), a[0], a[2]);
    }
    for (const auto t : { sw::SawFilter::HP12, sw::SawFilter::HP24 })
    {
        const auto a = att (t);
        CHECK (a[2] > -3.0 && a[0] < -30.0, "%s: highs kept (%.1f dB), lows cut (%.1f dB)", sw::sawFilterName (t), a[2], a[0]);
    }
    for (const auto t : { sw::SawFilter::BP12, sw::SawFilter::BP24 })
    {
        const auto a = att (t);
        CHECK (a[1] > -3.0 && a[0] < -12.0 && a[2] < -12.0, "%s: middle kept (%.1f dB), lows %.1f dB, highs %.1f dB",
               sw::sawFilterName (t), a[1], a[0], a[2]);
    }
}

static void testSawPhaseRandomFatness()
{
    auto attack = [] (bool reset, float random)
    {
        sw::SuperSawEngine e;
        e.prepare (48000.0f);
        auto p = openSaw();
        p.phaseReset = reset; p.random = random;
        e.setParams (p);
        std::vector<std::vector<float>> notes;
        for (int k = 0; k < 2; ++k)
        {
            const auto x = runSaw (e, 4800, [&] (int pos) { if (pos == 0) e.noteOn (57, 1.0f); });
            notes.push_back (x.l);
            e.allNotesOff();
            runSaw (e, 4800);
        }
        double ab = 0.0, aa = 0.0, bb = 0.0;
        for (size_t i = 0; i < 2400; ++i) { ab += notes[0][i] * notes[1][i]; aa += notes[0][i] * notes[0][i]; bb += notes[1][i] * notes[1][i]; }
        return ab / std::sqrt (aa * bb);
    };
    const double resetSame = attack (true, 0.0f), resetRandom = attack (true, 0.6f), free = attack (false, 0.0f);
    CHECK (resetSame > 0.999, "PHASE reset: every note starts the same (correlation %.4f)", resetSame);
    CHECK (resetRandom < 0.9 && free < 0.9, "RANDOM / free phases: notes differ (%.3f / %.3f)", resetRandom, free);

    // FATNESS adds the octave below.
    auto octaveBelow = [] (float fat)
    {
        sw::SuperSawEngine e;
        e.prepare (48000.0f);
        auto p = openSaw();
        p.density = 1.0f; p.fatness = fat;
        e.setParams (p);
        const auto x = runSaw (e, 48000, [&] (int pos) { if (pos == 0) e.noteOn (57, 1.0f); });
        return 10.0 * std::log10 (goertzelPower (x.l, 8000, 32768, 110.0, 48000.0) / goertzelPower (x.l, 8000, 32768, 220.0, 48000.0));
    };
    const double without = octaveBelow (0.0f), with = octaveBelow (1.0f);
    CHECK (with - without > 30.0, "FATNESS brings in the octave below (%.1f -> %.1f dB against the note)", without, with);
}

static void testSawMonoLegatoGlide()
{
    sw::SuperSawEngine e;
    e.prepare (48000.0f);
    auto p = openSaw();
    p.voiceMode = sw::VoiceMode::Mono;
    p.glide = 0.2f;
    e.setParams (p);
    float mid = 0.0f, end = 0.0f, back = 0.0f;
    int voicesAfter = 0;
    runSaw (e, 48000 * 2, [&] (int pos)
    {
        if (pos == 0) e.noteOn (60, 1.0f);
        if (pos == 9600) e.noteOn (72, 1.0f);
        if (pos == 9600 + 2368) mid = e.currentPitch();     // ~50 ms into the glide
        if (pos == 9600 + 24000) { end = e.currentPitch(); voicesAfter = e.activeVoiceCount(); e.noteOff (72); }
        if (pos == 9600 + 48000) back = e.currentPitch();
    });
    CHECK (mid > 62.0f && mid < 71.0f, "mono glide: half-way after 50 ms (%.2f)", (double) mid);
    CHECK (std::fabs (end - 72.0f) < 0.05f && voicesAfter == 1, "arrives at the new note, one voice (%.3f, %d voices)", (double) end, voicesAfter);
    CHECK (std::fabs (back - 60.0f) < 0.05f, "releasing the top note returns to the held one (%.3f)", (double) back);

    // Mono restarts the envelope on each note, Legato keeps it.
    for (const auto mode : { sw::VoiceMode::Mono, sw::VoiceMode::Legato })
    {
        sw::SuperSawEngine m;
        m.prepare (48000.0f);
        auto q = openSaw();
        q.voiceMode = mode;
        q.density = 1.0f;   // one saw: no beating in the short windows
        q.ampEnv = { 0.05f, 0.05f, 0.2f, 0.1f };
        m.setParams (q);
        const auto x = runSaw (m, 48000, [&] (int pos)
        {
            if (pos == 0) m.noteOn (60, 1.0f);
            if (pos == 24000) m.noteOn (64, 1.0f);
        });
        const double before = rms (x.l, 19200, 4800), after = rms (x.l, 24000 + 1920, 960);
        const double rise = 20.0 * std::log10 (after / before);
        if (mode == sw::VoiceMode::Mono)
            CHECK (rise > 6.0, "Mono: the second note attacks again (%+.1f dB)", rise);
        else
            CHECK (std::fabs (rise) < 1.5, "Legato: the second note continues the envelope (%+.1f dB)", rise);
    }
}

static void testSawPolyRealtime()
{
    sw::SuperSawEngine e;
    e.prepare (48000.0f);
    auto p = openSaw();
    p.density = 16.0f;
    p.subLevel = 0.5f;
    p.noiseLevel = 0.1f;
    p.fatness = 0.5f;
    p.drive = 0.4f;
    p.ampEnv.release = 0.02f;
    e.setParams (p);
    Pcg32 rng (5);
    gAudioAllocations = 0;
    runSaw (e, 256, [&] (int) { for (int k = 0; k < 24; ++k) e.noteOn (36 + 2 * k, 1.0f); });
    CHECK (e.activeVoiceCount() == sw::SuperSawEngine::kMaxPolyphony, "16 voices at most (%d)", e.activeVoiceCount());

    const auto x = runSaw (e, 48000 * 2, [&] (int pos)
    {
        auto q = p;
        q.config = (sw::SawConfig) (int) (rng.nextFloat() * 5.99f);
        q.filterType = (sw::SawFilter) (int) (rng.nextFloat() * 5.99f);
        q.detune = rng.nextFloat(); q.mix = rng.nextFloat(); q.width = rng.nextFloat(); q.spread = rng.nextFloat();
        q.density = 1.0f + 15.0f * rng.nextFloat();
        q.cutoffHz = 200.0f + 15000.0f * rng.nextFloat(); q.resonance = rng.nextFloat();
        q.modPitchSemis = 2.0f * rng.nextBipolar();
        e.setParams (q);
        if (pos % 9600 == 0) e.noteOn (40 + (int) (40.0f * rng.nextFloat()), 1.0f);
    });
    float peak = 0.0f; bool finite = true;
    for (const float v : x.l) { peak = std::max (peak, std::fabs (v)); finite = finite && std::isfinite (v); }
    CHECK (gAudioAllocations.load() == 0 && finite && peak < 8.0f, "16 voices x 16 saws, every config and filter: no allocation, finite (alloc %ld, peak %.2f)",
           gAudioAllocations.load(), (double) peak);

    e.allNotesOff();
    runSaw (e, 4800);
    CHECK (e.activeVoiceCount() == 0, "all notes off ends every voice");

    // The plan's target: an 8-note chord in Dense (16 saws) below 10 % of one core.
    sw::SuperSawEngine d;
    d.prepare (48000.0f);
    auto q = openSaw();
    q.config = sw::SawConfig::Dense;
    q.density = 16.0f;
    q.cutoffHz = 6000.0f;
    d.setParams (q);
    runSaw (d, 256, [&] (int) { for (int n : { 36, 43, 48, 52, 55, 60, 64, 67 }) d.noteOn (n, 1.0f); });
    const auto t0 = std::chrono::steady_clock::now();
    runSaw (d, 48000 * 4);
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    // The plan's budget is for your own machine. Shared CI runners (environment variable CI set) are
    // slower and noisy, so there the check only fails above twice the budget; the value is always printed.
    const bool ci = std::getenv ("CI") != nullptr;
    const double budget = ci ? 0.20 : 0.10;
    std::printf ("    8-note chord, Dense, 16 saws: %.1f %% of one core%s\n", 100.0 * secs / 4.0, ci ? " (CI runner)" : "");
    CHECK (secs / 4.0 < budget, "8-note chord in Dense under %.0f %% of one core (%.1f %%)", 100.0 * budget, 100.0 * secs / 4.0);
}

static void testFastTanh()
{
    double worst = 0.0;
    float prev = -2.0f;
    bool monotonic = true;
    for (float x = -20.0f; x <= 20.0f; x += 1.0e-3f)
    {
        const float y = fastTanh (x);
        worst = std::max (worst, std::fabs ((double) y - std::tanh ((double) x)));
        monotonic = monotonic && y >= prev;
        prev = y;
    }
    CHECK (worst < 1.5e-4 && monotonic, "fastTanh: within 1.5e-4 of tanh and monotonic (max error %.2e)", worst);
}

static void testOversampler4x()
{
    // Pass band flat to 20 kHz, unity at DC, and a saturating ladder at 4x stays clean.
    for (const double fr : { 1000.0, 18000.0, 20000.0 })
    {
        Oversampler4x os;
        double e = 0.0;
        for (int i = 0; i < 48000; ++i)
        {
            const float y = os.process ((float) std::sin (2.0 * M_PI * fr * i / 48000.0), [] (float u) { return u; });
            if (i > 1000) e += (double) y * y;
        }
        const double db = 10.0 * std::log10 (e / (0.5 * 46999.0));
        CHECK (std::fabs (db) < 0.05, "4x oversampler pass band at %.0f Hz: %.3f dB", fr, db);
    }
    CemOscillator o;
    o.setSampleRate (48000.0f);
    LadderSection lad;
    lad.set (std::tan (kPi * 18000.0f / 192000.0f), 0.0f);
    Oversampler4x os;
    std::vector<float> x (75000);
    float w = 0.0f;
    for (auto& v : x)
    {
        const float s = o.process (2003.0f, { true, false, false }, 0.5f, -1.0f, w);
        v = os.process (0.7f * s, [&] (float u) { return lad.tick (u); });
    }
    const double a = worstAliasDb (x, 2003.0, 48000.0);
    CHECK (a < -80.0, "saturating ladder at 4x: alias %.1f dB (below -80 dB)", a);
}

int main()
{
    struct T { const char* name; std::function<void()> fn; };
    const std::vector<T> tests = {
        { "mode frequencies @ 44.1 kHz", [] { testModeFrequencies (44100.0); } },
        { "mode frequencies @ 48 kHz",   [] { testModeFrequencies (48000.0); } },
        { "mode frequencies @ 96 kHz",   [] { testModeFrequencies (96000.0); } },
        { "mode frequencies @ 192 kHz",  [] { testModeFrequencies (192000.0); } },
        { "material decay (steel rings, wood dies)", testMaterialDecay },
        { "passive body never gains energy",          testPassiveEnergyDecay },
        { "300 random parameter sets stay finite",    testStabilityRandom },
        { "material morph is click-free",             testMorphIsClickFree },
        { "deterministic output",                     testDeterminism },
        { "no allocation in the audio path",          testNoAllocationInAudioPath },
        { "polyphony limit and voice stealing",       testPolyphonyLimit },
        { "note-off damping",                         testReleaseMuteShortensTail },
        { "safety clip",                              testSafetyClip },
        { "events: random macros stay finite",        testEventsFiniteAndBounded },
        { "events: riser builds up",                  testRiserRises },
        { "events: boom pitch falls into sub range",  testBoomPitchFalls },
        { "events: impact hits and decays",           testImpactDecays },
        { "events: variation and determinism",        testEventVariationAndDeterminism },
        { "events: no allocation in the audio path",  testEventsNoAllocation },
        { "events: overlap limit and stealing",       testEventOverlapLimit },
        { "master: limiter ceiling and transparency", testLimiter },
        { "master: reverb is stable and decays",      testReverbDecay },
        { "mixer: volume, pan, width, click-free OFF", testChannelStrip },
        { "filters: frequency responses",             testFilterResponses },
        { "filters: stable under random modulation",  testFilterStableUnderModulation },
        { "filters: ladder self-oscillation",         testLadderSelfOscillates },
        { "filters: type change is click-free",       testFilterTypeChangeIsClickFree },
        { "mod: LFO rate, range, sample & hold",      testLfo },
        { "mod: envelope stages",                     testModEnvelope },
        { "mod: matrix sums and scaling",             testModMatrix },
        { "mod + filters: no allocation",             testFilterAndModNoAllocation },
        { "spectral: OFF transparent, dry aligned",   testSpectralOffAndDryAlignment },
        { "spectral: clean resynthesis 48-192 kHz",   testSpectralCleanResynthesis },
        { "spectral: shift +12 st",                   testSpectralShift },
        { "spectral: freeze holds the sound",         testSpectralFreeze },
        { "spectral: blur and tilt",                  testSpectralBlurAndTilt },
        { "spectral: ON/OFF is click-free",           testSpectralSwitchIsClickFree },
        { "spectral: no allocation",                  testSpectralNoAllocation },
        { "mpe: per-note bend",                       testMpePerNoteBend },
        { "mpe: release only the channel's note",     testMpeGroupRelease },
        { "mpe: pressure sustains",                   testMpePressureSustains },
        { "cem osc: alias below -80 dB at 2 kHz",     testCemAlias },
        { "cem osc: tuning within 1 cent",            testCemTuning },
        { "cem osc: hard sync",                       testCemSync },
        { "cem osc: PW 5-95 %% without DC jumps",     testCemPulseWidth },
        { "analog: plays and ends",                   testAnalogPlaysAndEnds },
        { "analog: tuning through the voice",         testAnalogTuningThroughVoice },
        { "analog: drift wanders within 10 cents",    testAnalogDriftBounded },
        { "analog: no aliasing through the voice",    testAnalogAliasThroughVoice },
        { "analog: ladder filter",                    testAnalogFilter },
        { "analog: hard sync locks to Osc 1",         testAnalogSyncLocksToOsc1 },
        { "analog: random patches, no allocation",    testAnalogStressAndAllocation },
        { "analog->body: level and colour",           testBodyLevelAndColour },
        { "analog->body: rings on, then ends",        testBodyRingsOnAndEnds },
        { "analog->body: no stuck voices",            testBodyNoStuckVoices },
        { "sample: root note bit-identical (spec)",   testSampleRootIdentity },
        { "sample: pitch and sample-rate exact",      testSamplePitchAndRate },
        { "sample: sinc anti-aliasing",               testSampleSincAntiAlias },
        { "sample: loops (forward, ping-pong, rel.)", testSampleLoops },
        { "sample: key/velocity zones, round-robin",  testSampleZonesAndRoundRobin },
        { "sample: instrument swap is RT-safe",       testSampleInstrumentSwapIsSafe },
        { "sample fx: bits, rate, distortion",        testSampleFx },
        { "granular: position, pitch, level",         testGranularPositionAndPitch },
        { "granular: scan through the recording",     testGranularScan },
        { "granular: random settings, no allocation", testGranularStress },
        { "stretch: speed, pitch, instant start",     testStretchSpeedAndPitch },
        { "stretch: processor pool limit",            testStretchPoolLimit },
        { "scan: a frame becomes a wavetable",        testScanIsAWavetable },
        { "scrub: sound follows motion",              testScrubFollowsMotion },
        { "fold: reflects around the position",       testFoldStaysAroundPosition },
        { "morph: spectral blend of two zones",       testMorphBetweenZones },
        { "transform: real-time safety and cost",     testTransformRealtime },
        { "supersaw: unison layout",                  testSawLayout },
        { "supersaw: constant level, exact pitch",    testSawLevelAndPitch },
        { "supersaw: no aliasing",                    testSawAlias },
        { "oversampler 4x",                           testOversampler4x },
        { "fast tanh",                                testFastTanh },
        { "supersaw: stereo spread",                  testSawStereo },
        { "supersaw: density sweep without clicks",   testSawDensitySweep },
        { "supersaw: filter types",                   testSawFilterTypes },
        { "supersaw: phase, random, fatness",         testSawPhaseRandomFatness },
        { "supersaw: mono, legato, glide",            testSawMonoLegatoGlide },
        { "supersaw: polyphony, real time, cost",     testSawPolyRealtime },
    };

    for (const auto& t : tests)
    {
        const int before = gFailures;
        t.fn();
        std::printf ("%s  %s\n", gFailures == before ? "PASS" : "FAIL", t.name);
    }
    std::printf ("\n%d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
