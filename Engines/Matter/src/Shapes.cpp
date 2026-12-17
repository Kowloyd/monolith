#include "monolith/matter/Shapes.h"
#include "monolith/core/Types.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace monolith::matter
{

namespace
{
struct Candidate { float ratio; float a; float b; };

ShapeModes finalise (std::vector<Candidate> c)
{
    std::sort (c.begin(), c.end(), [] (const Candidate& x, const Candidate& y) { return x.ratio < y.ratio; });

    ShapeModes s;
    s.count = std::min<int> ((int) c.size(), kMaxModes);
    const float first = c.front().ratio;
    for (int k = 0; k < s.count; ++k)
    {
        s.ratio[(size_t) k] = c[(size_t) k].ratio / first;
        s.nodeA[(size_t) k] = c[(size_t) k].a;
        s.nodeB[(size_t) k] = c[(size_t) k].b;
    }
    return s;
}

// Free-free beam: f_n ~ beta_n^2, beta_n = roots of cos(b)cosh(b) = 1.
ShapeModes makeBar()
{
    const float exact[] = { 4.7300408f, 7.8532046f, 10.9956078f, 14.1371655f, 17.2787596f };
    std::vector<Candidate> c;
    for (int n = 1; n <= kMaxModes; ++n)
    {
        const float beta = n <= 5 ? exact[n - 1] : (static_cast<float> (n) + 0.5f) * kPi;
        c.push_back ({ beta * beta, static_cast<float> (n) + 0.5f, 0.0f });
    }
    return finalise (std::move (c));
}

// Simply supported rectangular plate, aspect 1 : 1.37: f_mn ~ m^2 + (n / 1.37)^2.
ShapeModes makePlate()
{
    std::vector<Candidate> c;
    constexpr float aspect = 1.37f;
    for (int m = 1; m <= 20; ++m)
        for (int n = 1; n <= 20; ++n)
        {
            const float fm = static_cast<float> (m), fn = static_cast<float> (n) / aspect;
            c.push_back ({ fm * fm + fn * fn, static_cast<float> (m), static_cast<float> (n) });
        }
    return finalise (std::move (c));
}

// Ideal circular membrane: f_mn ~ j_mn (zeros of Bessel functions J_m).
ShapeModes makeMembrane()
{
    struct Z { float j; int m; int n; };
    const Z zeros[] = {
        { 2.4048f, 0, 1 }, { 3.8317f, 1, 1 }, { 5.1356f, 2, 1 }, { 5.5201f, 0, 2 }, { 6.3802f, 3, 1 },
        { 7.0156f, 1, 2 }, { 7.5883f, 4, 1 }, { 8.4172f, 2, 2 }, { 8.6537f, 0, 3 }, { 8.7715f, 5, 1 },
        { 9.7610f, 3, 2 }, { 9.9361f, 6, 1 }, { 10.1735f, 1, 3 }, { 11.0647f, 4, 2 }, { 11.0864f, 7, 1 },
        { 11.6198f, 2, 3 }, { 11.7915f, 0, 4 }, { 12.2251f, 8, 1 }, { 12.3386f, 5, 2 }, { 13.0152f, 3, 3 },
        { 13.3237f, 1, 4 }, { 13.3543f, 9, 1 }, { 13.5893f, 6, 2 }, { 14.3725f, 4, 3 }, { 14.4755f, 10, 1 },
        { 14.7960f, 2, 4 }, { 14.8213f, 7, 2 }, { 14.9309f, 0, 5 },
    };

    std::vector<Candidate> c;
    for (const auto& z : zeros)
        c.push_back ({ z.j, static_cast<float> (z.m + 1), static_cast<float> (z.n) });

    // Beyond the table the mode density of a membrane keeps rising; continue smoothly.
    float r = zeros[std::size (zeros) - 1].j;
    int k = 0;
    while ((int) c.size() < kMaxModes)
    {
        r *= 1.035f;
        c.push_back ({ r, static_cast<float> (1 + (k % 11)), static_cast<float> (1 + (k % 5)) });
        ++k;
    }
    return finalise (std::move (c));
}

// Bell-like shell: classic partial structure (hum, prime, tierce, quint, nominal, ...),
// continuing with a widening spacing above the nominal region.
ShapeModes makeShell()
{
    const float partials[] = { 1.0f, 2.0f, 2.366f, 3.012f, 4.0f, 5.028f, 5.324f, 6.022f, 8.332f, 10.866f, 13.592f, 16.43f };
    std::vector<Candidate> c;
    int k = 0;
    for (float p : partials)
        c.push_back ({ p, static_cast<float> (++k), 0.0f });

    float r = partials[std::size (partials) - 1];
    while ((int) c.size() < kMaxModes)
    {
        r *= 1.17f;
        c.push_back ({ r, static_cast<float> (++k), 0.0f });
    }
    return finalise (std::move (c));
}

// Solid rectangular block 1 : 0.8 : 0.6: f_lmn ~ sqrt(l^2 + (m/0.8)^2 + (n/0.6)^2).
ShapeModes makeBlock()
{
    std::vector<Candidate> c;
    for (int l = 0; l <= 8; ++l)
        for (int m = 0; m <= 8; ++m)
            for (int n = 0; n <= 8; ++n)
            {
                if (l == 0 && m == 0 && n == 0)
                    continue;
                const float fl = static_cast<float> (l), fm = static_cast<float> (m) / 0.8f, fn = static_cast<float> (n) / 0.6f;
                c.push_back ({ std::sqrt (fl * fl + fm * fm + fn * fn), static_cast<float> (l + 1), static_cast<float> (m + n + 1) });
            }
    return finalise (std::move (c));
}
} // namespace

const char* shapeName (ShapeId id) noexcept
{
    switch (id)
    {
        case ShapeId::Bar:      return "Bar";
        case ShapeId::Plate:    return "Plate";
        case ShapeId::Membrane: return "Membrane";
        case ShapeId::Shell:    return "Shell";
        case ShapeId::Block:    return "Block";
        default:                return "?";
    }
}

const ShapeModes& shapeModes (ShapeId id)
{
    static const ShapeModes bar      = makeBar();
    static const ShapeModes plate    = makePlate();
    static const ShapeModes membrane = makeMembrane();
    static const ShapeModes shell    = makeShell();
    static const ShapeModes block    = makeBlock();

    switch (id)
    {
        case ShapeId::Plate:    return plate;
        case ShapeId::Membrane: return membrane;
        case ShapeId::Shell:    return shell;
        case ShapeId::Block:    return block;
        case ShapeId::Bar:
        default:                return bar;
    }
}

float strikeGain (const ShapeModes& s, int k, float position) noexcept
{
    // Real strikes cover an area, not a point, so no mode is ever fully silent.
    constexpr float floorGain = 0.15f;
    const float x = clampf (position, 0.02f, 0.98f);
    const float a = s.nodeA[(size_t) k];
    const float b = s.nodeB[(size_t) k];

    float shapeTerm;
    if (b > 0.0f)
    {
        // Two-dimensional bodies: second coordinate follows the first along a diagonal.
        const float y = 0.38f + 0.24f * x;
        shapeTerm = std::fabs (std::sin (kPi * a * x) * std::sin (kPi * b * y));
    }
    else
    {
        shapeTerm = std::fabs (std::sin (kPi * a * x));
    }
    return floorGain + (1.0f - floorGain) * shapeTerm;
}

} // namespace monolith::matter
