// MONOLITH — DSP Core
// Spectral module: one per engine, with an ON/OFF switch.
//
// Short-time Fourier transform (Hann window, 4x overlap, ~43 ms frames at any
// sample rate) and a phase vocoder for resynthesis:
//   FREEZE    holds the current spectrum as an endless, evolving drone
//   BLUR      smears magnitudes over time (spectral reverb / smear)
//   SHIFT     moves every partial by semitones (spectral pitch shift)
//   CONTRAST  sharpens peaks against the noise floor (harmonic enhancement)
//   TILT      spectral filter: darker or brighter, up to 6 dB per octave
//   MIX       dry / processed (the dry path is delayed to stay aligned)
//
// The processed signal is one frame late (~43 ms). The latency is not
// reported to the host: the module is a sound-design effect, and an
// instrument must stay playable live. With the module OFF there is no delay.
//
// Switching ON waits until the first full frame is ready, then crossfades in
// over 20 ms; switching OFF crossfades out. No allocation after prepare().
#pragma once

#include "Fft.h"
#include "ParamRamp.h"
#include "Random.h"
#include "Types.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace monolith
{

struct SpectralParams
{
    bool  on = false;
    bool  freeze = false;
    float mix = 1.0f;          // 0..1
    float blur = 0.0f;         // 0..1
    float shiftSemis = 0.0f;   // -24..24
    float contrast = 0.0f;     // 0..1
    float tilt = 0.0f;         // -1..1 (= -6..+6 dB per octave around 1 kHz)
};

class SpectralProcessor
{
public:
    void prepare (float sampleRate)
    {
        sr = sampleRate;
        n = sampleRate <= 50000.0f ? 2048 : (sampleRate <= 100000.0f ? 4096 : 8192);
        hop = n / 4;
        fifoStart = n - hop;
        latency = n;   // measured: a sample leaves the overlap-add one full frame after it entered
        bins = n / 2 + 1;
        fft.prepare (n);

        window.resize ((size_t) n);
        for (int i = 0; i < n; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * kPi * (float) i / (float) n);

        for (auto& c : ch)
        {
            c.inFifo.assign ((size_t) n, 0.0f);
            c.dry.assign ((size_t) n, 0.0f);
            c.outFifo.assign ((size_t) n, 0.0f);
            c.accum.assign ((size_t) (2 * n), 0.0f);
            c.lastPhase.assign ((size_t) bins, 0.0f);
            c.sumPhase.assign ((size_t) bins, 0.0f);
            c.blurMag.assign ((size_t) bins, 0.0f);
            c.frozenMag.assign ((size_t) bins, 0.0f);
            c.frozenFreq.assign ((size_t) bins, 0.0f);
            c.frozenPhase.assign ((size_t) bins, 0.0f);
        }
        frame.assign ((size_t) n, {});
        anaMag.assign ((size_t) bins, 0.0f);
        anaFreq.assign ((size_t) bins, 0.0f);
        anaPhase.assign ((size_t) bins, 0.0f);
        synMag.assign ((size_t) bins, 0.0f);
        synFreq.assign ((size_t) bins, 0.0f);
        phaseOffset.assign ((size_t) bins, 0.0f);
        peaks.assign ((size_t) bins, 0);
        owner.assign ((size_t) bins, -1);

        fadeStep = 1.0f / std::max (1.0f, 0.02f * sr);
        mixRamp.reset (params.mix);
        state = State::Idle;
        wetWeight = 0.0f;
        clearBuffers();
    }

    void setParameters (const SpectralParams& p) noexcept
    {
        params = p;
        params.mix = clampf (p.mix, 0.0f, 1.0f);
        params.blur = clampf (p.blur, 0.0f, 1.0f);
        params.shiftSemis = clampf (p.shiftSemis, -36.0f, 36.0f);
        params.contrast = clampf (p.contrast, 0.0f, 1.0f);
        params.tilt = clampf (p.tilt, -1.0f, 1.0f);
        mixRamp.setTarget (params.mix, static_cast<int> (0.02f * sr));

        if (params.on && (state == State::Idle || state == State::FadingOut))
        {
            if (state == State::Idle)
            {
                clearBuffers();
                holdCountdown = latency;   // wait for the first complete frame
                state = State::Holding;
            }
            else
                state = State::FadingIn;
        }
        else if (! params.on && (state == State::Holding || state == State::FadingIn || state == State::On))
            state = State::FadingOut;
    }

    // Jump straight to the current ON/OFF setting (use after prepare + setParameters).
    void snap() noexcept
    {
        mixRamp.reset (params.mix);
        if (params.on)
        {
            clearBuffers();
            state = State::On;
            wetWeight = 1.0f;
        }
        else
        {
            state = State::Idle;
            wetWeight = 0.0f;
        }
    }

    bool isActive() const noexcept { return state != State::Idle; }
    int  latencySamples() const noexcept { return latency; }

    void process (float* left, float* right, int numSamples) noexcept
    {
        if (state == State::Idle)
            return;   // OFF: untouched, no delay, no CPU

        float* io[2] = { left, right };
        for (int i = 0; i < numSamples; ++i)
        {
            const float mix = mixRamp.next();
            float processed[2];
            for (int c = 0; c < 2; ++c)
            {
                auto& s = ch[(size_t) c];
                const float in = io[c][i];
                const float dryDelayed = s.dry[(size_t) dryPos];   // written n samples ago
                s.dry[(size_t) dryPos] = in;
                const float wet = s.outFifo[(size_t) (rover - fifoStart)];
                s.inFifo[(size_t) rover] = in;
                processed[c] = dryDelayed + (wet - dryDelayed) * mix;
            }

            if (++dryPos >= n)
                dryPos = 0;
            if (++rover >= n)
            {
                rover = fifoStart;
                for (int c = 0; c < 2; ++c)
                    processFrame (ch[(size_t) c]);
            }

            // ON/OFF state: the bypass (undelayed input) crossfades with the processed signal.
            switch (state)
            {
                case State::Holding:
                    if (--holdCountdown <= 0) state = State::FadingIn;
                    break;
                case State::FadingIn:
                    wetWeight = std::min (1.0f, wetWeight + fadeStep);
                    if (wetWeight >= 1.0f) state = State::On;
                    break;
                case State::FadingOut:
                    wetWeight = std::max (0.0f, wetWeight - fadeStep);
                    break;
                case State::On:
                case State::Idle:
                    break;
            }

            for (int c = 0; c < 2; ++c)
                io[c][i] += (processed[c] - io[c][i]) * wetWeight;
        }

        if (state == State::FadingOut && wetWeight <= 0.0f)
            state = State::Idle;
    }

private:
    enum class State { Idle, Holding, FadingIn, On, FadingOut };

    struct Channel
    {
        std::vector<float> inFifo, dry, outFifo, accum, lastPhase, sumPhase, blurMag, frozenMag, frozenFreq, frozenPhase;
        bool frozen = false;
    };

    void clearBuffers() noexcept
    {
        for (auto& c : ch)
        {
            std::fill (c.inFifo.begin(), c.inFifo.end(), 0.0f);
            std::fill (c.dry.begin(), c.dry.end(), 0.0f);
            std::fill (c.outFifo.begin(), c.outFifo.end(), 0.0f);
            std::fill (c.accum.begin(), c.accum.end(), 0.0f);
            std::fill (c.lastPhase.begin(), c.lastPhase.end(), 0.0f);
            std::fill (c.sumPhase.begin(), c.sumPhase.end(), 0.0f);
            std::fill (c.blurMag.begin(), c.blurMag.end(), 0.0f);
            c.frozen = false;
        }
        rover = fifoStart;
        dryPos = 0;
    }

    static float wrapPi (float x) noexcept
    {
        x = std::fmod (x + kPi, 2.0f * kPi);
        if (x < 0.0f) x += 2.0f * kPi;
        return x - kPi;
    }

    void processFrame (Channel& c) noexcept
    {
        const float expct = 2.0f * kPi * (float) hop / (float) n;   // expected phase advance per bin

        for (int k = 0; k < n; ++k)
            frame[(size_t) k] = { c.inFifo[(size_t) k] * window[(size_t) k], 0.0f };
        fft.perform (frame.data(), false);

        // Analysis: magnitude and true frequency (in bins) of every bin.
        for (int k = 0; k < bins; ++k)
        {
            const auto x = frame[(size_t) k];
            const float scale = (k == 0 || k == bins - 1) ? 1.0f : 2.0f;   // one-sided spectrum
            anaMag[(size_t) k] = std::abs (x) * scale;
            const float phase = std::arg (x);
            anaPhase[(size_t) k] = phase;
            const float dphi = wrapPi (phase - c.lastPhase[(size_t) k] - (float) k * expct);
            c.lastPhase[(size_t) k] = phase;
            anaFreq[(size_t) k] = (float) k + dphi / expct;
        }

        // Freeze: capture once, then resynthesise from the captured spectrum.
        if (params.freeze && ! c.frozen)
        {
            std::copy (anaMag.begin(), anaMag.end(), c.frozenMag.begin());
            std::copy (anaFreq.begin(), anaFreq.end(), c.frozenFreq.begin());
            std::copy (anaPhase.begin(), anaPhase.end(), c.frozenPhase.begin());
        }
        c.frozen = params.freeze;
        const float* mag  = c.frozen ? c.frozenMag.data()  : anaMag.data();
        const float* freq = c.frozen ? c.frozenFreq.data() : anaFreq.data();

        // Blur: magnitudes follow slowly (up to ~1.5 s at full).
        const float b = params.blur > 0.0f ? 0.985f * std::pow (params.blur, 0.5f) : 0.0f;
        for (int k = 0; k < bins; ++k)
            c.blurMag[(size_t) k] = c.blurMag[(size_t) k] * b + mag[(size_t) k] * (1.0f - b);
        if (b > 0.0f) mag = c.blurMag.data();

        // Phase-locked vocoder (Laroche & Dolson): find the spectral peaks; each peak
        // moves to its new bin with the bins around it, which keep their phase relation
        // to the peak. Lobe shapes stay intact, so level and tone survive shifting.
        const float ratio = std::exp2 (params.shiftSemis / 12.0f);
        const bool shifting = std::fabs (params.shiftSemis) > 0.001f;
        const bool vocoder = shifting || c.frozen || b > 0.0f;
        const float* phaseSrc = c.frozen ? c.frozenPhase.data() : anaPhase.data();

        std::fill (synMag.begin(), synMag.end(), 0.0f);
        if (vocoder)
        {
            int numPeaks = 0;
            for (int k = 1; k < bins - 1; ++k)
                if (mag[(size_t) k] > mag[(size_t) (k - 1)] && mag[(size_t) k] >= mag[(size_t) (k + 1)] && mag[(size_t) k] > 1.0e-9f)
                    peaks[(size_t) numPeaks++] = k;

            std::fill (owner.begin(), owner.end(), -1);
            int pi = 0;
            for (int k = 0; k < bins && numPeaks > 0; ++k)
            {
                while (pi + 1 < numPeaks && std::abs (peaks[(size_t) (pi + 1)] - k) < std::abs (peaks[(size_t) pi] - k))
                    ++pi;
                const int pk = peaks[(size_t) pi];
                const int jp = (int) std::lround ((float) pk * ratio);
                const int jOut = jp + (k - pk);
                if (jOut < 0 || jOut >= bins || jp >= bins)
                    continue;
                synMag[(size_t) jOut] += mag[(size_t) k];
                // Blurred magnitudes no longer belong to the current frame's phases: use the
                // relation of a sinusoid centred in the window (pi between neighbouring bins).
                phaseOffset[(size_t) jOut] = b > 0.0f ? kPi * (float) (k - pk)
                                                      : phaseSrc[(size_t) k] - phaseSrc[(size_t) pk];
                owner[(size_t) jOut] = jp;
                if (k == pk)
                    synFreq[(size_t) jp] = freq[(size_t) pk] * ratio;
            }

            // Advance the phase of every moved peak once.
            for (int q = 0; q < numPeaks; ++q)
            {
                const int jp = (int) std::lround ((float) peaks[(size_t) q] * ratio);
                if (jp >= bins) break;
                // Blur also scatters the phases, so the smear sounds diffuse instead of ringing.
                const float jitter = params.blur > 0.0f ? params.blur * kPi * rng.nextBipolar() : 0.0f;
                c.sumPhase[(size_t) jp] = wrapPi (c.sumPhase[(size_t) jp] + synFreq[(size_t) jp] * expct + jitter);
            }
        }
        else
        {
            std::copy (mag, mag + bins, synMag.begin());
        }

        // Contrast (harmonic enhancement): raise magnitudes to a power, keep the energy.
        if (params.contrast > 0.0f)
        {
            double e1 = 0.0, e2 = 0.0;
            float peak = 1.0e-12f;
            for (int k = 0; k < bins; ++k) peak = std::max (peak, synMag[(size_t) k]);
            const float power = 1.0f + 3.0f * params.contrast;
            for (int k = 0; k < bins; ++k)
            {
                const float m = synMag[(size_t) k];
                e1 += (double) m * m;
                const float shaped = peak * std::pow (m / peak, power);
                synMag[(size_t) k] = shaped;
                e2 += (double) shaped * shaped;
            }
            const float norm = e2 > 1.0e-20 ? (float) std::sqrt (e1 / e2) : 0.0f;
            for (int k = 0; k < bins; ++k) synMag[(size_t) k] *= norm;
        }

        // Tilt (spectral filter around 1 kHz).
        if (std::fabs (params.tilt) > 0.001f)
        {
            const float binHz = sr / (float) n;
            for (int k = 0; k < bins; ++k)
            {
                const float f = std::max (20.0f, (float) k * binHz);
                synMag[(size_t) k] *= clampf (std::pow (f / 1000.0f, params.tilt), 0.0158f, 8.0f);
            }
        }

        // Synthesis. Without the vocoder the original phases are kept (clean
        // resynthesis) and copied into the accumulators, so switching to shift,
        // freeze or blur continues smoothly.
        for (int k = 0; k < bins; ++k)
        {
            float phase;
            if (vocoder)
                phase = owner[(size_t) k] >= 0 ? c.sumPhase[(size_t) owner[(size_t) k]] + phaseOffset[(size_t) k] : 0.0f;
            else
                phase = c.sumPhase[(size_t) k] = anaPhase[(size_t) k];
            frame[(size_t) k] = std::polar (synMag[(size_t) k], phase);
        }
        for (int k = bins; k < n; ++k)
            frame[(size_t) k] = {};
        fft.perform (frame.data(), true);

        // Overlap-add (Hann analysis + synthesis at 4x overlap sums to 1.5).
        const float olaGain = 1.0f / 1.5f;
        for (int k = 0; k < n; ++k)
            c.accum[(size_t) k] += window[(size_t) k] * frame[(size_t) k].real() * olaGain;
        for (int k = 0; k < hop; ++k)
            c.outFifo[(size_t) k] = c.accum[(size_t) k];
        std::copy (c.accum.begin() + hop, c.accum.begin() + hop + n, c.accum.begin());
        std::fill (c.accum.begin() + n, c.accum.end(), 0.0f);
        std::copy (c.inFifo.begin() + hop, c.inFifo.end(), c.inFifo.begin());
    }

    float sr = 48000.0f;
    int n = 2048, hop = 512, fifoStart = 1536, latency = 2048, bins = 1025, rover = 1536, dryPos = 0;
    Fft fft;
    std::vector<float> window;
    std::vector<std::complex<float>> frame;
    std::vector<float> anaMag, anaFreq, anaPhase, synMag, synFreq, phaseOffset;
    std::vector<int> peaks, owner;
    Channel ch[2];

    SpectralParams params;
    ParamRamp mixRamp;
    Pcg32 rng { 4711 };
    State state = State::Idle;
    float wetWeight = 0.0f, fadeStep = 0.001f;
    int holdCountdown = 0;
};

} // namespace monolith
