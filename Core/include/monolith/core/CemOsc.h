// MONOLITH — DSP Core
// CEM3340-style oscillator (original implementation, Prophet-5 Rev3 spirit).
//
// The chip is a saw core; triangle and pulse are derived from it, so all three
// share one phase and can sound at the same time (like the Prophet's wave
// switches). Every discontinuity is corrected with a table-based band-limited
// step (BLEP) or ramp (BLAMP): a 32-tap Kaiser-windowed sinc, linear phase.
// That keeps alias products below -80 dB, also for hard sync and PWM, at the
// cost of a fixed 16-sample delay per oscillator.
//
//   saw    integrator with reset            -> BLEP of -2 at the wrap
//   pulse  comparator on the saw core       -> BLEP at both edges, PW 5..95 %
//   tri    folded saw (2|saw| - 1)          -> BLAMP at both corners
//   sync   slave reset at the master's exact fractional wrap time
//
// No allocation after the tables are built (first use, on any thread that
// constructs an oscillator: do that in prepare()).
#pragma once

#include "Types.h"

#include <array>
#include <cmath>
#include <vector>

namespace monolith
{

namespace blep
{
constexpr int kTaps = 32;            // length of the correction, in samples
constexpr int kHalf = kTaps / 2;     // = delay of the oscillator output
constexpr int kRes  = 256;           // table points per sample

struct Tables
{
    // Smooth (band-limited) step and ramp. The ideal step / ramp is subtracted exactly at
    // lookup time: interpolating across the residual's jump would add an error at every edge.
    std::vector<double> step;
    std::vector<double> ramp;

    Tables()
    {
        const int n = kTaps * kRes + 1;
        std::vector<double> h ((size_t) n);
        // Kaiser-windowed sinc, cutoff 0.45 * sample rate (just below Nyquist).
        const double fc = 0.45, beta = 9.0;
        auto bessel0 = [] (double x)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 30; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
            return sum;
        };
        const double i0b = bessel0 (beta);
        double total = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / kRes - kHalf;           // samples, -kHalf..kHalf
            const double x = 2.0 * fc * t;
            const double sinc = std::fabs (x) < 1.0e-12 ? 1.0 : std::sin (3.14159265358979323846 * x) / (3.14159265358979323846 * x);
            const double r = t / kHalf;
            const double w = std::fabs (r) <= 1.0 ? bessel0 (beta * std::sqrt (1.0 - r * r)) / i0b : 0.0;
            h[(size_t) i] = 2.0 * fc * sinc * w;
            total += h[(size_t) i];
        }
        // Integrate: band-limited step, then subtract the ideal step -> residual.
        step.resize ((size_t) n);
        ramp.resize ((size_t) n);
        // Trapezoidal integration (h is sampled at the table points) keeps both curves centred.
        double acc = 0.0, accRamp = 0.0;
        step[0] = 0.0;
        ramp[0] = 0.0;
        for (int i = 1; i < n; ++i)
        {
            const double prevAcc = acc;
            acc += 0.5 * (h[(size_t) (i - 1)] + h[(size_t) i]) / total;
            step[(size_t) i] = acc;
            accRamp += 0.5 * (prevAcc + acc) / kRes;
            ramp[(size_t) i] = accRamp;
        }
        // Exact end points: the step ends at 1, the ramp at the ideal ramp's value.
        const double stepEnd = step.back();
        for (int i = 0; i < n; ++i)
            step[(size_t) i] /= stepEnd;
        accRamp = 0.0;
        for (int i = 1; i < n; ++i)
        {
            accRamp += 0.5 * (step[(size_t) (i - 1)] + step[(size_t) i]) / kRes;
            ramp[(size_t) i] = accRamp;
        }
        const double rampEnd = ramp.back(), idealEnd = (double) kHalf;
        for (int i = 0; i < n; ++i)   // remove the tiny integration drift, linearly
            ramp[(size_t) i] += (idealEnd - rampEnd) * i / (n - 1);
    }

    static const Tables& get() { static const Tables t; return t; }
};
} // namespace blep

// Accumulates band-limited corrections and delays the naive waveform to match.
class BlepBuffer
{
public:
    void reset() noexcept { corr.fill (0.0f); delay.fill (0.0f); pos = 0; }

    // A step of 'height' (or a slope change of 'height' per sample, for ramps) that
    // happened 'ago' samples before the current sample (0 <= ago < 1).
    void addStep (float height, float ago) noexcept { add (blep::Tables::get().step, height, ago, false); }
    void addRamp (float height, float ago) noexcept { add (blep::Tables::get().ramp, height, ago, true); }

    // Pushes the naive value of the current sample, returns the corrected (delayed) output.
    float output (float naive) noexcept
    {
        delay[(size_t) ((pos + blep::kHalf) & kMask)] = naive;
        const float y = delay[(size_t) pos] + corr[(size_t) pos];
        corr[(size_t) pos] = 0.0f;
        pos = (pos + 1) & kMask;
        return y;
    }

private:
    static constexpr int kMask = 63;   // ring of 64 >= kTaps

    void add (const std::vector<double>& table, float height, float ago, bool isRamp) noexcept
    {
        // Output index j (from now) shows the time j - kHalf; the event happened at -ago.
        // Time relative to the event: tRel = j - kHalf + ago; table index = tRel + kHalf.
        for (int j = 0; j < blep::kTaps; ++j)
        {
            const double tRel = (double) (j - blep::kHalf) + (double) ago;
            const double fi = (tRel + blep::kHalf) * blep::kRes;
            const int i0 = (int) fi;
            if (i0 < 0 || i0 + 1 >= (int) table.size()) continue;
            const double frac = fi - (double) i0;
            const double smooth = table[(size_t) i0] + (table[(size_t) (i0 + 1)] - table[(size_t) i0]) * frac;
            const double ideal = isRamp ? (tRel > 0.0 ? tRel : 0.0) : (tRel >= 0.0 ? 1.0 : 0.0);
            corr[(size_t) ((pos + j) & kMask)] += height * (float) (smooth - ideal);
        }
    }

    std::array<float, 64> corr {}, delay {};
    int pos = 0;
};

struct CemWaves
{
    bool saw = true, tri = false, pulse = false;
};

class CemOscillator
{
public:
    CemOscillator() { (void) blep::Tables::get(); }

    void setSampleRate (float sr) noexcept { sampleRate = sr; }
    void reset (float startPhase = 0.0f) noexcept { phase = startPhase - std::floor (startPhase); blep.reset(); }
    float getPhase() const noexcept { return phase; }

    // One sample. freqHz may change every sample (FM / Poly-Mod).
    // If 'syncAgo' >= 0 the oscillator is hard-reset to phase 0 that many samples ago.
    // Returns the band-limited output (delayed by blep::kHalf samples).
    // 'wrapAgo' reports when this oscillator wrapped in this sample (-1 = no wrap), for syncing a slave.
    float process (float freqHz, const CemWaves& w, float pulseWidth, float syncAgo, float& wrapAgo) noexcept
    {
        const float dt = clampf (freqHz / sampleRate, 0.0f, 0.49f);
        const float pw = clampf (pulseWidth, 0.05f, 0.95f);
        wrapAgo = -1.0f;

        // Changes between samples act right after the previous sample (ago just under 1),
        // before the phase moves on: a wave switched on/off, or the PW threshold crossing
        // the phase. Exactly 1 would coincide with the previous sample, whose naive value
        // was computed before the change.
        constexpr float kJustAfterPrevious = 0.9999f;
        if (w.saw != lastWaves.saw || w.tri != lastWaves.tri || w.pulse != lastWaves.pulse)
        {
            const float before = naive (phase, lastWaves, lastPw), after = naive (phase, w, pw);
            blep.addStep (after - before, kJustAfterPrevious);
            lastWaves = w;
        }
        else if (w.pulse && (pw < lastPw || pw > lastPw))
        {
            const bool wasHigh = phase < lastPw, isHigh = phase < pw;
            if (wasHigh != isHigh)
                blep.addStep ((isHigh ? 2.0f : -2.0f) * scale (w), kJustAfterPrevious);
        }
        lastPw = pw;

        const float duration = syncAgo >= 0.0f ? 1.0f - syncAgo : 1.0f;   // time before a sync reset
        advance (dt, w, pw, duration, syncAgo >= 0.0f ? syncAgo : 0.0f, wrapAgo);

        if (syncAgo >= 0.0f)
        {
            // Hard reset: value and slope jump to those of phase 0.
            const float before = naive (phase, w, pw), after = naive (0.0f, w, pw);
            blep.addStep (after - before, syncAgo);
            if (w.tri)
            {
                const float sc = scale (w);
                const float slopeBefore = triSlope (phase) * dt * sc, slopeAfter = triSlope (0.0f) * dt * sc;
                blep.addRamp (slopeAfter - slopeBefore, syncAgo);
            }
            phase = 0.0f;
            advance (dt, w, pw, syncAgo, 0.0f, wrapAgo);
        }

        return blep.output (naive (phase, w, pw));
    }

    static float scale (const CemWaves& w) noexcept
    {
        const int n = (w.saw ? 1 : 0) + (w.tri ? 1 : 0) + (w.pulse ? 1 : 0);
        return n > 1 ? 1.0f / std::sqrt ((float) n) : 1.0f;
    }

private:
    static float naive (float p, const CemWaves& w, float pw) noexcept
    {
        const float saw = 2.0f * p - 1.0f;
        float y = 0.0f;
        if (w.saw)   y += saw;
        if (w.tri)   y += 2.0f * std::fabs (saw) - 1.0f;      // max at p = 0, min at p = 0.5
        if (w.pulse) y += p < pw ? 1.0f : -1.0f;
        return y * scale (w);
    }

    static float triSlope (float p) noexcept { return p < 0.5f ? -4.0f : 4.0f; }   // per cycle

    // Moves the phase forward by dt * duration, adding corrections for every edge passed.
    // 'endAgo' = how long before the end of the sample this segment ends.
    void advance (float dt, const CemWaves& w, float pw, float duration, float endAgo, float& wrapAgo) noexcept
    {
        if (duration <= 0.0f || dt <= 0.0f)
            return;
        const float sc = scale (w);
        const float start = phase;
        float end = phase + dt * duration;

        auto agoOf = [&] (float edgePhase)   // time from the edge to the end of the sample
        {
            return (end - edgePhase) / dt + endAgo;
        };

        // Triangle corner at 0.5 (slope -4 -> +4: change +8 per cycle).
        if (w.tri && start < 0.5f && end >= 0.5f)
            blep.addRamp (8.0f * dt * sc, agoOf (0.5f));
        // Pulse falling edge.
        if (w.pulse && start < pw && end >= pw)
            blep.addStep (-2.0f * sc, agoOf (pw));
        if (end >= 1.0f)
        {
            const float ago = agoOf (1.0f);
            if (w.saw)   blep.addStep (-2.0f * sc, ago);
            if (w.pulse) blep.addStep ( 2.0f * sc, ago);
            if (w.tri)   blep.addRamp (-8.0f * dt * sc, ago);   // corner at the top (+4 -> -4)
            end -= 1.0f;
            if (wrapAgo < 0.0f) wrapAgo = ago;
            // After the wrap within the same sample (very high notes): later edges.
            if (w.tri && end >= 0.5f)
                blep.addRamp (8.0f * dt * sc, (end - 0.5f) / dt + endAgo);
            if (w.pulse && end >= pw)
                blep.addStep (-2.0f * sc, (end - pw) / dt + endAgo);
        }
        phase = end;
    }

    float sampleRate = 48000.0f;
    float phase = 0.0f;
    float lastPw = 0.5f;
    CemWaves lastWaves {};
    BlepBuffer blep;
};

} // namespace monolith
