// MONOLITH — DSP Core
// Breakpoint curve with per-segment shape. Used for every volume, pitch and
// filter automation inside a Sound Event layer. Fixed capacity: no allocation.
#pragma once

#include "Types.h"
#include <array>
#include <initializer_list>

namespace monolith
{

struct CurvePoint
{
    float time;   // normalised 0..1 along the owner's duration
    float value;
    float shape;  // 0 = linear, > 0 = slow start / fast end, < 0 = fast start / slow end
};

class Curve
{
public:
    static constexpr int kMaxPoints = 8;

    Curve() = default;
    Curve (std::initializer_list<CurvePoint> pts) noexcept { set (pts); }

    void set (std::initializer_list<CurvePoint> pts) noexcept
    {
        count = 0;
        for (const auto& p : pts)
            if (count < kMaxPoints)
                points[(size_t) count++] = p;
    }

    static Curve constant (float v) noexcept { return Curve { { 0.0f, v, 0.0f }, { 1.0f, v, 0.0f } }; }

    // Adds 'offset' to every value (used for random variation and transposition).
    void offsetValues (float offset) noexcept
    {
        for (int i = 0; i < count; ++i)
            points[(size_t) i].value += offset;
    }

    void scaleValues (float factor) noexcept
    {
        for (int i = 0; i < count; ++i)
            points[(size_t) i].value *= factor;
    }

    float evaluate (float t) const noexcept
    {
        if (count == 0) return 0.0f;
        if (t <= points[0].time) return points[0].value;
        if (t >= points[(size_t) count - 1].time) return points[(size_t) count - 1].value;

        for (int i = 1; i < count; ++i)
        {
            const auto& b = points[(size_t) i];
            if (t <= b.time)
            {
                const auto& a = points[(size_t) i - 1];
                const float span = b.time - a.time;
                const float u = span > 1.0e-9f ? (t - a.time) / span : 1.0f;
                return a.value + (b.value - a.value) * shaped (u, b.shape);
            }
        }
        return points[(size_t) count - 1].value;
    }

private:
    static float shaped (float u, float s) noexcept
    {
        if (s > 0.0f) return std::pow (u, 1.0f + s);
        if (s < 0.0f) return 1.0f - std::pow (1.0f - u, 1.0f - s);
        return u;
    }

    std::array<CurvePoint, kMaxPoints> points {};
    int count = 0;
};

} // namespace monolith
