// MONOLITH — DSP Core
// PCG32: small, fast, deterministic on every platform. Never seeded from time.
#pragma once

#include <cstdint>

namespace monolith
{

class Pcg32
{
public:
    explicit Pcg32 (uint64_t seed = 0x853c49e6748fea9bULL, uint64_t stream = 0xda3e39cb94b95bdbULL) noexcept
    {
        seedWith (seed, stream);
    }

    void seedWith (uint64_t seed, uint64_t stream = 0xda3e39cb94b95bdbULL) noexcept
    {
        state = 0u;
        inc   = (stream << 1u) | 1u;
        nextU32();
        state += seed;
        nextU32();
    }

    uint32_t nextU32() noexcept
    {
        const uint64_t old = state;
        state = old * 6364136223846793005ULL + inc;
        const uint32_t xorshifted = static_cast<uint32_t> (((old >> 18u) ^ old) >> 27u);
        const uint32_t rot        = static_cast<uint32_t> (old >> 59u);
        return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
    }

    // [0, 1)
    float nextFloat() noexcept { return static_cast<float> (nextU32() >> 8) * (1.0f / 16777216.0f); }

    // [-1, 1)
    float nextBipolar() noexcept { return nextFloat() * 2.0f - 1.0f; }

private:
    uint64_t state = 0, inc = 0;
};

} // namespace monolith
