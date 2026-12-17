// MONOLITH — MATTER engine
// Material = how a body vibrates (wave speed, damping law, stiffness of contact).
// Shape    = which modes it has (frequency ratios and how a strike excites them).
// The two are independent, so MATERIAL MORPH moves through physical parameters.
#pragma once

#include <array>

namespace monolith::matter
{

enum class MaterialId : int
{
    Steel = 0, Metal, Aluminium, Glass, Wood, Stone, Plastic, Rubber, Ceramic,
    Count
};

constexpr int kNumMaterials = static_cast<int> (MaterialId::Count);

struct Material
{
    const char* name;
    float speed;          // relative wave speed (sqrt(E/rho)), scales all mode frequencies
    float dampA;          // decay rate sigma(f) = (dampA + dampB * f^2) [1/s]
    float dampB;
    float inharmonicity;  // stretches mode ratios: ratio^(1 + inharmonicity)
    float contact;        // 0 soft .. 1 stiff contact surface (shortens the strike)
    float roughness;      // surface noise at the moment of contact (0..1)
};

// Starting values chosen from the typical behaviour of each material
// (metals ring for seconds, wood and plastic decay in tens of milliseconds,
// rubber is heavily damped). They are tuning targets for the sound designer.
inline const std::array<Material, kNumMaterials>& materialTable()
{
    static const std::array<Material, kNumMaterials> table {{
        { "Steel",     1.00f,   0.6f, 1.0e-8f, 0.010f, 1.00f, 0.05f },
        { "Metal",     0.92f,   2.5f, 5.0e-8f, 0.015f, 0.90f, 0.10f },
        { "Aluminium", 1.02f,   1.4f, 3.0e-8f, 0.008f, 0.85f, 0.06f },
        { "Glass",     0.95f,   2.0f, 2.0e-7f, 0.004f, 0.95f, 0.03f },
        { "Wood",      0.55f,  28.0f, 4.0e-6f, 0.030f, 0.55f, 0.35f },
        { "Stone",     0.75f,  22.0f, 1.2e-6f, 0.050f, 0.90f, 0.45f },
        { "Plastic",   0.40f,  55.0f, 1.0e-5f, 0.020f, 0.45f, 0.20f },
        { "Rubber",    0.12f, 180.0f, 5.0e-5f, 0.060f, 0.05f, 0.15f },
        { "Ceramic",   0.88f,   6.0f, 3.0e-7f, 0.012f, 0.95f, 0.12f },
    }};
    return table;
}

// Material interpolated in physically meaningful spaces:
// log for speed and damping (they span orders of magnitude), linear otherwise.
Material morphMaterials (const Material& a, const Material& b, float t) noexcept;

} // namespace monolith::matter
