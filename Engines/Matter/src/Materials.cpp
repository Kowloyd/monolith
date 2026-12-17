#include "monolith/matter/Materials.h"
#include "monolith/core/Types.h"

#include <cmath>

namespace monolith::matter
{

namespace
{
float logLerp (float a, float b, float t) noexcept
{
    return std::exp (lerpf (std::log (a), std::log (b), t));
}
} // namespace

Material morphMaterials (const Material& a, const Material& b, float t) noexcept
{
    t = clampf (t, 0.0f, 1.0f);
    Material m {};
    m.name          = t < 0.5f ? a.name : b.name;
    m.speed         = logLerp (a.speed, b.speed, t);
    m.dampA         = logLerp (a.dampA, b.dampA, t);
    m.dampB         = logLerp (a.dampB, b.dampB, t);
    m.inharmonicity = lerpf (a.inharmonicity, b.inharmonicity, t);
    m.contact       = lerpf (a.contact, b.contact, t);
    m.roughness     = lerpf (a.roughness, b.roughness, t);
    return m;
}

} // namespace monolith::matter
