// MONOLITH — DSP Core
// Small iterative radix-2 complex FFT. Tables are built in prepare(); perform()
// does not allocate, so it is safe on the audio thread.
#pragma once

#include "Types.h"

#include <cmath>
#include <complex>
#include <vector>

namespace monolith
{

class Fft
{
public:
    void prepare (int sizePowerOfTwo)
    {
        n = sizePowerOfTwo;
        twiddles.resize ((size_t) n / 2);
        for (int i = 0; i < n / 2; ++i)
        {
            const double a = -2.0 * 3.14159265358979323846 * i / n;
            twiddles[(size_t) i] = { (float) std::cos (a), (float) std::sin (a) };
        }
        bitReverse.resize ((size_t) n);
        int bits = 0;
        while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            bitReverse[(size_t) i] = r;
        }
    }

    int size() const noexcept { return n; }

    // In place. The inverse is scaled by 1/n, so forward + inverse returns the input.
    void perform (std::complex<float>* data, bool inverse) const noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const int j = bitReverse[(size_t) i];
            if (j > i) std::swap (data[i], data[j]);
        }
        for (int len = 2; len <= n; len <<= 1)
        {
            const int half = len / 2, step = n / len;
            for (int i = 0; i < n; i += len)
                for (int k = 0; k < half; ++k)
                {
                    auto w = twiddles[(size_t) (k * step)];
                    if (inverse) w = std::conj (w);
                    const auto t = w * data[i + k + half];
                    data[i + k + half] = data[i + k] - t;
                    data[i + k] += t;
                }
        }
        if (inverse)
        {
            const float s = 1.0f / (float) n;
            for (int i = 0; i < n; ++i) data[i] *= s;
        }
    }

private:
    int n = 0;
    std::vector<std::complex<float>> twiddles;
    std::vector<int> bitReverse;
};

} // namespace monolith
