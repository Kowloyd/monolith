// MONOLITH — Sample Synth: heavy per-voice processors for the TRANSFORM modes.
// Private to the sample engine. Everything is allocated in prepare(); a voice
// borrows a slot at note-on and gives it back when it ends.
#pragma once

#include "monolith/core/Fft.h"
#include "monolith/sample/SampleEngine.h"

#include "signalsmith-stretch.h"

#include <complex>
#include <vector>

namespace monolith::sample
{

struct TransformSlot
{
    // Time stretch / pitch / formant (Signalsmith Stretch, MIT).
    signalsmith::stretch::SignalsmithStretch<float> stretch;
    double inPos = 0.0, inAcc = 0.0;
    bool stretchStarted = false;

    // Spectral morph: two resampled streams, STFT, magnitude blend, overlap-add.
    static constexpr int N = 2048, H = 512;
    Fft fft;
    std::vector<float> window;
    std::vector<float> ringA[2], ringB[2], accum[2], out[2];
    std::vector<std::complex<float>> fa, fb;
    int ringPos = 0, hopCount = 0;

    // Scan: one band-limited cycle per channel, rebuilt every T samples and crossfaded.
    static constexpr int T = 4096, TableHop = 1024;
    Fft tableFft;
    std::vector<float> table[2][2];   // [current/previous][channel], T + 1 (wrap guard)
    std::vector<std::complex<float>> tableBuf;
    int tableCountdown = 0, tableFade = TableHop;
    int cur = 0;
    bool firstTable = true;

    bool inUse = false;

    void prepare (float sampleRate)
    {
        stretch.presetDefault (2, sampleRate);
        fft.prepare (N);
        window.resize ((size_t) N);
        for (int i = 0; i < N; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * kPi * (float) i / (float) N);
        for (int c = 0; c < 2; ++c)
        {
            ringA[c].assign ((size_t) N, 0.0f);
            ringB[c].assign ((size_t) N, 0.0f);
            accum[c].assign ((size_t) (2 * N), 0.0f);
            out[c].assign ((size_t) H, 0.0f);
        }
        tableFft.prepare (T);
        for (auto& set : table)
            for (auto& ch : set)
                ch.assign ((size_t) T + 1, 0.0f);
        tableBuf.assign ((size_t) T, {});
        fa.assign ((size_t) N, {});
        fb.assign ((size_t) N, {});
    }

    void resetMorph() noexcept
    {
        for (int c = 0; c < 2; ++c)
        {
            std::fill (ringA[c].begin(), ringA[c].end(), 0.0f);
            std::fill (ringB[c].begin(), ringB[c].end(), 0.0f);
            std::fill (accum[c].begin(), accum[c].end(), 0.0f);
            std::fill (out[c].begin(), out[c].end(), 0.0f);
        }
        ringPos = 0;
        hopCount = 0;
    }

    void resetScan() noexcept
    {
        tableCountdown = 0;
        tableFade = TableHop;   // the first table plays without a crossfade
        cur = 0;
        firstTable = true;
    }
};

} // namespace monolith::sample
