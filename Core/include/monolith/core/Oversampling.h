// MONOLITH — DSP Core
// Oversampling with linear-phase half-band FIR filters (Kaiser windowed sinc).
// Use it around a nonlinearity (saturation, a ladder filter's tanh): products above
// Nyquist are removed instead of folding back into the audible range.
//
//   Upsampler2x<Half>    one sample -> two samples at twice the rate
//   Downsampler2x<Half>  two samples -> one sample
//   Oversampler4x        48 -> 192 kHz -> 48 kHz around a function, per channel:
//                        stage 1 has 63 taps (pass band to ~19.6 kHz at 48 kHz, -90 dB),
//                        stage 2 only needs 23 taps (wide transition band).
//
// 'Half' = (number of taps - 1) / 2, odd; only the odd taps and the centre (0.5) are non-zero.
// Header-only, no allocation (the taps are computed once into static arrays).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace monolith
{

template <int Half>
struct HalfbandTaps
{
    static_assert (Half % 2 == 1, "Half must be odd");
    static constexpr int kOdd = (Half + 1) / 2;
    std::array<float, kOdd> odd {};   // h[1], h[3], ... h[Half]

    HalfbandTaps()
    {
        auto bessel0 = [] (double x)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
            return sum;
        };
        const double beta = 9.0, i0b = bessel0 (beta);
        for (int k = 0; k < kOdd; ++k)
        {
            const int n = 2 * k + 1;
            const double x = 3.14159265358979323846 * n / 2.0;
            const double r = (double) n / (Half + 1);
            const double w = bessel0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0b;
            odd[(size_t) k] = (float) (0.5 * std::sin (x) / x * w);
        }
        // Exact unity gain at DC: the odd taps (both sides) must add up to 0.5.
        double sum = 0.0;
        for (const float v : odd) sum += 2.0 * v;
        for (auto& v : odd) v = (float) (v * 0.5 / sum);
    }

    static const HalfbandTaps& get() { static const HalfbandTaps t; return t; }
};

namespace detail
{
constexpr int ringSize (int n) { int s = 1; while (s < n) s *= 2; return s; }
}

// Latency: (Half + 1) / 2 input samples.
template <int Half>
class Upsampler2x
{
public:
    Upsampler2x() { (void) HalfbandTaps<Half>::get(); }
    void reset() noexcept { ring.fill (0.0f); pos = 0; }

    void process (float x, float& first, float& second) noexcept
    {
        pos = (pos + 1) & kMask;
        ring[(size_t) pos] = x;
        const auto& h = HalfbandTaps<Half>::get().odd;
        constexpr int c = (Half + 1) / 2;
        float acc = 0.0f;
        for (int k = 0; k < HalfbandTaps<Half>::kOdd; ++k)
            acc += h[(size_t) k] * (at (c + k) + at (c - 1 - k));
        first = at (c);
        second = 2.0f * acc;
    }

private:
    static constexpr int kSize = detail::ringSize (Half + 1), kMask = kSize - 1;
    float at (int ago) const noexcept { return ring[(size_t) ((pos - ago) & kMask)]; }
    std::array<float, (size_t) kSize> ring {};
    int pos = 0;
};

// Latency: Half samples at the high rate = Half / 2 output samples.
template <int Half>
class Downsampler2x
{
public:
    Downsampler2x() { (void) HalfbandTaps<Half>::get(); }
    void reset() noexcept { ring.fill (0.0f); pos = 0; }

    float process (float first, float second) noexcept
    {
        pos = (pos + 1) & kMask;
        ring[(size_t) pos] = first;
        pos = (pos + 1) & kMask;
        ring[(size_t) pos] = second;
        const auto& h = HalfbandTaps<Half>::get().odd;
        float acc = 0.5f * at (Half);
        for (int k = 0; k < HalfbandTaps<Half>::kOdd; ++k)
        {
            const int n = 2 * k + 1;
            acc += h[(size_t) k] * (at (Half - n) + at (Half + n));
        }
        return acc;
    }

private:
    static constexpr int kSize = detail::ringSize (2 * Half + 1), kMask = kSize - 1;
    float at (int ago) const noexcept { return ring[(size_t) ((pos - ago) & kMask)]; }
    std::array<float, (size_t) kSize> ring {};
    int pos = 0;
};

// One channel, 4x around 'f' (called four times per input sample, in order).
// Latency: about 34 samples at the base rate (16 + 3 + 15.5).
class Oversampler4x
{
public:
    void reset() noexcept { up1.reset(); up2.reset(); down2.reset(); down1.reset(); }

    template <typename F>
    float process (float x, F&& f) noexcept
    {
        float a, b, a1, a2, b1, b2;
        up1.process (x, a, b);
        up2.process (a, a1, a2);
        up2.process (b, b1, b2);
        const float ya = down2.process (f (a1), f (a2));
        const float yb = down2.process (f (b1), f (b2));
        return down1.process (ya, yb);
    }

private:
    Upsampler2x<31> up1;
    Upsampler2x<11> up2;
    Downsampler2x<11> down2;
    Downsampler2x<31> down1;
};

} // namespace monolith
