// MONOLITH — Sample Synth TRANSFORM modes (Phase 5):
//   Stretch  speed independent of pitch, formant shift / preservation (Signalsmith Stretch)
//   Scan     one frame of the recording becomes a wavetable, played at the note's pitch
//   Scrub    the playhead follows the position with inertia, like a tape under a finger
//   Fold     the playhead reflects back and forth around the position
//   Morph    spectral blend between this zone and the next zone of the instrument
#include "TransformSlot.h"

#include <algorithm>
#include <cmath>

namespace monolith::sample
{

namespace
{
// Signalsmith reads inputs[channel][index]: this view maps an index onto the
// recording (zeros outside, wrapping inside a loop).
struct SourceInput
{
    const SampleData* s = nullptr;
    double start = 0.0;
    bool loop = false;
    int ls = 0, le = 0, end = 0;

    float at (int c, int i) const noexcept
    {
        long idx = (long) start + i;
        if (loop && idx >= le && le - ls > 1)
            idx = ls + (idx - le) % (le - ls);
        if (idx < 0 || idx >= end)
            return 0.0f;
        return s->channel (c)[idx];
    }
    struct Channel
    {
        const SourceInput* src;
        int c;
        float operator[] (int i) const noexcept { return src->at (c, i); }
    };
    Channel operator[] (int c) const noexcept { return { this, c }; }
};

struct Outputs
{
    float* ch[2];
    float* operator[] (int c) const noexcept { return ch[c]; }
};

float cubicAt (const float* d, double position) noexcept
{
    const int i = (int) std::floor (position);
    const float f = (float) (position - (double) i);
    const float y0 = d[i - 1], y1 = d[i], y2 = d[i + 1], y3 = d[i + 2];
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * f + c2) * f + c1) * f + y1;
}

double wrapInto (double x, double lo, double hi) noexcept
{
    const double len = hi - lo;
    if (len <= 1.0) return lo;
    x = std::fmod (x - lo, len);
    if (x < 0.0) x += len;
    return lo + x;
}
} // namespace

float SampleVoice::shapeGain (float& a, float ampStep) noexcept
{
    float g = a;
    a += ampStep;
    if (fading)
    {
        fadeGain -= fadeStep;
        if (fadeGain <= 0.0f) { fadeGain = 0.0f; active = false; }
        g *= fadeGain;
    }
    return g;
}

void SampleVoice::renderTransform (float* outL, float* outR, int n, const SampleParams& p, float semis, float a,
                                   float ampStep, float gl, float gr) noexcept
{
    const SampleData& s = *zone->sample;
    const auto& t = p.transform;
    const int zs = zone->start, ze = zone->endSample();
    const int len = std::max (2, ze - zs);
    const double srRatio = s.sampleRate / (double) outRate;
    const bool stereo = s.numChannels > 1;
    const float* dl = s.channel (0);
    const float* dr = s.channel (1);

    // A smoothed centre position for Scan / Scrub / Fold (knob and modulation move it without jumps).
    const double target = (double) zs + (double) clampf (t.position + p.modStart, 0.0f, 1.0f) * (double) (len - 1);
    if (smoothedCentre < 0.0)
        smoothedCentre = target;

    switch (p.mode)
    {
        case PlayMode::Stretch:
        {
            if (slot == nullptr) { active = false; return; }
            auto& st = slot->stretch;
            const double rate = (double) clampf (t.speed, 0.05f, 4.0f) * srRatio;   // input samples per output sample
            st.setTransposeFactor ((float) (std::exp2 (semis / 12.0f) * srRatio));
            st.setFormantSemitones (clampf (t.formant, -24.0f, 24.0f), t.formantPreserve);

            const int ls = std::clamp (zone->loopStart, zs, std::max (zs, ze - 1));
            const int le = std::clamp (zone->loopEndSample(), ls, ze);
            const bool looping = zone->loop != LoopMode::Off && le - ls > 1
                              && (zone->loop != LoopMode::ForwardUntilRelease || ! released);
            SourceInput in { &s, 0.0, looping, ls, le, ze };

            if (! slot->stretchStarted)
            {
                // Pre-roll so the first output sample is the start of the sound (no latency at note-on).
                in.start = pos;
                const int seekLen = st.outputSeekLength ((float) rate);
                st.outputSeek (in, seekLen);
                slot->inPos = pos + seekLen;
                slot->inAcc = 0.0;
                slot->stretchStarted = true;
            }

            float tmpL[kSubBlock], tmpR[kSubBlock];
            slot->inAcc += rate * n;
            const int need = (int) slot->inAcc;
            slot->inAcc -= need;
            in.start = slot->inPos;
            st.process (in, need, Outputs { { tmpL, tmpR } }, n);
            slot->inPos += need;
            if (looping && slot->inPos >= le)
                slot->inPos = ls + std::fmod (slot->inPos - le, (double) (le - ls));

            for (int i = 0; i < n; ++i)
            {
                const float g = shapeGain (a, ampStep);
                outL[i] += tmpL[i] * g * gl;
                outR[i] += (stereo ? tmpR[i] : tmpL[i]) * g * gr;
            }
            pos = slot->inPos;
            // Past the end (plus the stretcher's own latency): the note is over.
            if (! looping && slot->inPos > (double) ze + st.inputLatency() + st.outputLatency() * rate)
                active = false;
            return;
        }

        case PlayMode::Scan:
        {
            // One frame of the recording becomes a single cycle (with a crossfaded loop point).
            // The cycle is band-limited with an
            // FFT (only harmonics below Nyquist at this pitch) so high notes do not alias.
            if (slot == nullptr) { active = false; return; }
            auto& sl = *slot;
            constexpr int T = TransformSlot::T;
            const int frame = std::clamp ((int) (clampf (t.frameMs, 5.0f, 200.0f) * 0.001 * s.sampleRate), 8, std::max (8, len / 2 - 4));
            // A wavetable plays at the key's own pitch (the zone's root does not matter here).
            const double freq = (double) midiNoteToHz (semis + (float) zone->root - zone->tuneCents / 100.0f);
            const double inc = freq / (double) outRate;
            const double smooth = 1.0 - std::exp (-(double) TransformSlot::TableHop / (0.02 * outRate));

            for (int i = 0; i < n; ++i)
            {
                if (sl.tableCountdown <= 0)
                {
                    smoothedCentre += (target - smoothedCentre) * smooth;
                    const double frameStart = std::clamp (smoothedCentre - frame, (double) zs, (double) std::max (zs, ze - 2 * frame - 2));
                    const int maxHarmonic = std::min (T / 2 - 1, (int) (0.45 * outRate / std::max (1.0, freq)));
                    const int next = 1 - sl.cur;
                    for (int c = 0; c < 2; ++c)
                    {
                        const float* d = stereo ? s.channel (c) : dl;
                        for (int j = 0; j < T; ++j)
                        {
                            // Loop closure: the frame crossfades into the segment that follows it, so
                            // the end of the cycle meets its start exactly (one true period).
                            const double ph = (double) j / T;
                            const float cf = std::sin (0.5f * kPi * (float) ph);
                            const float v = cubicAt (d, frameStart + ph * frame) * cf * cf
                                          + cubicAt (d, frameStart + (ph + 1.0) * frame) * (1.0f - cf * cf);
                            sl.tableBuf[(size_t) j] = { v, 0.0f };
                        }
                        sl.tableFft.perform (sl.tableBuf.data(), false);
                        sl.tableBuf[0] = {};   // no DC
                        for (int k = maxHarmonic + 1; k <= T - maxHarmonic - 1; ++k)
                            sl.tableBuf[(size_t) k] = {};
                        sl.tableFft.perform (sl.tableBuf.data(), true);
                        auto& tab = sl.table[next][c];
                        for (int j = 0; j < T; ++j)
                            tab[(size_t) j] = sl.tableBuf[(size_t) j].real();
                        tab[(size_t) T] = tab[0];
                    }
                    sl.cur = next;
                    if (sl.firstTable)
                    {
                        for (int c = 0; c < 2; ++c)
                            sl.table[1 - next][c] = sl.table[next][c];   // same size: no allocation
                        sl.firstTable = false;
                        sl.tableFade = TransformSlot::TableHop;
                    }
                    else
                        sl.tableFade = 0;
                    sl.tableCountdown = TransformSlot::TableHop;
                }
                --sl.tableCountdown;

                phase += inc;
                phase -= std::floor (phase);
                const double x = phase * T;
                const int j = (int) x;
                const float f = (float) (x - j);
                const float fade = (float) std::min (sl.tableFade, TransformSlot::TableHop) / (float) TransformSlot::TableHop;
                if (sl.tableFade < TransformSlot::TableHop) ++sl.tableFade;
                float v[2];
                for (int c = 0; c < 2; ++c)
                {
                    const auto& tn = sl.table[sl.cur][c];
                    const auto& to = sl.table[1 - sl.cur][c];
                    const float yn = tn[(size_t) j] + f * (tn[(size_t) j + 1] - tn[(size_t) j]);
                    const float yo = to[(size_t) j] + f * (to[(size_t) j + 1] - to[(size_t) j]);
                    v[c] = yo + fade * (yn - yo);
                }
                const float g = shapeGain (a, ampStep);
                outL[i] += v[0] * g * gl;
                outR[i] += v[1] * g * gr;
            }
            pos = smoothedCentre;
            return;
        }

        case PlayMode::Scrub:
        {
            // The playhead chases the position; the sound is the movement (silent when it stops).
            const double follow = 1.0 - std::exp (-1.0 / (clampf (t.inertiaMs, 5.0f, 3000.0f) * 0.001 * outRate));
            const float dcC = 1.0f - 2.0f * kPi * 10.0f / outRate;
            if (scrubPos <= 0.0) scrubPos = target;
            for (int i = 0; i < n; ++i)
            {
                const double prev = scrubPos;
                scrubPos += (target - scrubPos) * follow;
                const float speed = (float) std::fabs (scrubPos - prev);
                scrubGain += (clampf (speed / 0.25f, 0.0f, 1.0f) - scrubGain) * 0.002f;   // fades with the motion
                const float xl = cubicAt (dl, std::clamp (scrubPos, (double) zs, (double) (ze - 2)));
                const float xr = stereo ? cubicAt (dr, std::clamp (scrubPos, (double) zs, (double) (ze - 2))) : xl;
                // DC blocker: a resting playhead must not leave a constant offset.
                const float ol = xl - dcInL + dcC * dcOutL, orr = xr - dcInR + dcC * dcOutR;
                dcInL = xl; dcInR = xr; dcOutL = ol; dcOutR = orr;
                const float g = shapeGain (a, ampStep) * scrubGain;
                outL[i] += ol * g * gl;
                outR[i] += orr * g * gr;
            }
            pos = scrubPos;
            return;
        }

        case PlayMode::Fold:
        {
            // Plays at the note's pitch and reflects at centre +- width (value-continuous turns).
            const double step = (double) std::exp2 (semis / 12.0f) * srRatio;
            const double width = std::max (4.0, (double) clampf (t.widthMs, 5.0f, 2000.0f) * 0.001 * s.sampleRate);
            const double smooth = 1.0 - std::exp (-1.0 / (0.02 * outRate));
            for (int i = 0; i < n; ++i)
            {
                smoothedCentre += (target - smoothedCentre) * smooth;
                const double lo = std::max ((double) zs, smoothedCentre - width);
                const double hi = std::min ((double) (ze - 2), smoothedCentre + width);
                pos += step * foldDir;
                if (pos > hi) { pos = std::max (lo, 2.0 * hi - pos); foldDir = -1; }
                if (pos < lo) { pos = std::min (hi, 2.0 * lo - pos); foldDir = 1; }
                const float xl = cubicAt (dl, pos);
                const float xr = stereo ? cubicAt (dr, pos) : xl;
                const float g = shapeGain (a, ampStep);
                outL[i] += xl * g * gl;
                outR[i] += xr * g * gr;
            }
            return;
        }

        case PlayMode::Morph:
        {
            if (slot == nullptr) { active = false; return; }
            const Zone* zb = zoneB != nullptr && zoneB->sample ? zoneB : zone;
            const SampleData& sb = *zb->sample;
            const int bs = zb->start, be = zb->endSample();
            const double stepA = (double) std::exp2 (semis / 12.0f) * srRatio;
            const float semisB = semis + (float) (zone->root - zb->root) + (zb->tuneCents - zone->tuneCents) / 100.0f;
            const double stepB = (double) std::exp2 (semisB / 12.0f) * (sb.sampleRate / (double) outRate);
            const float m = clampf (t.morph + p.modMorph, 0.0f, 1.0f);
            auto& sl = *slot;
            constexpr int N = TransformSlot::N, H = TransformSlot::H;

            for (int i = 0; i < n; ++i)
            {
                // Both recordings loop over their whole zone, resampled to the note.
                for (int c = 0; c < 2; ++c)
                {
                    sl.ringA[c][(size_t) sl.ringPos] = cubicAt (s.channel (c), pos);
                    sl.ringB[c][(size_t) sl.ringPos] = cubicAt (sb.channel (c), phase);
                }
                pos = wrapInto (pos + stepA, (double) zs, (double) (ze - 2));
                phase = wrapInto (phase + stepB, (double) bs, (double) (be - 2));
                sl.ringPos = (sl.ringPos + 1) % N;

                const float yl = sl.out[0][(size_t) sl.hopCount], yr = sl.out[1][(size_t) sl.hopCount];
                if (++sl.hopCount >= H)
                {
                    sl.hopCount = 0;
                    for (int c = 0; c < 2; ++c)
                    {
                        for (int k = 0; k < N; ++k)
                        {
                            const size_t idx = (size_t) ((sl.ringPos + k) % N);   // oldest first
                            sl.fa[(size_t) k] = { sl.ringA[c][idx] * sl.window[(size_t) k], 0.0f };
                            sl.fb[(size_t) k] = { sl.ringB[c][idx] * sl.window[(size_t) k], 0.0f };
                        }
                        sl.fft.perform (sl.fa.data(), false);
                        sl.fft.perform (sl.fb.data(), false);
                        for (int k = 0; k <= N / 2; ++k)
                        {
                            const float ma = std::abs (sl.fa[(size_t) k]), mb = std::abs (sl.fb[(size_t) k]);
                            const float mag = (1.0f - m) * ma + m * mb;
                            // Phase from whichever recording contributes more in this bin.
                            const float ph = (1.0f - m) * ma >= m * mb ? std::arg (sl.fa[(size_t) k]) : std::arg (sl.fb[(size_t) k]);
                            sl.fa[(size_t) k] = std::polar (mag, ph);
                            if (k > 0 && k < N / 2)
                                sl.fa[(size_t) (N - k)] = std::conj (sl.fa[(size_t) k]);
                        }
                        sl.fft.perform (sl.fa.data(), true);
                        auto& acc = sl.accum[c];
                        for (int k = 0; k < N; ++k)
                            acc[(size_t) k] += sl.fa[(size_t) k].real() * sl.window[(size_t) k] / 1.5f;
                        std::copy (acc.begin(), acc.begin() + H, sl.out[c].begin());
                        std::copy (acc.begin() + H, acc.end(), acc.begin());
                        std::fill (acc.end() - H, acc.end(), 0.0f);
                    }
                }
                const float g = shapeGain (a, ampStep);
                outL[i] += yl * g * gl;
                outR[i] += (stereo || sb.numChannels > 1 ? yr : yl) * g * gr;
            }
            return;
        }

        case PlayMode::Classic:
        case PlayMode::Granular:
        case PlayMode::Count:
            break;
    }
}

TransformSlot* SampleEngine::acquireSlot() noexcept
{
    for (auto& s : transformPool)
        if (! s->inUse)
        {
            s->inUse = true;
            return s.get();
        }
    return nullptr;
}

} // namespace monolith::sample
