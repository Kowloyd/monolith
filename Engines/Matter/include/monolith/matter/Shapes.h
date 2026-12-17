// MONOLITH — MATTER engine
// Mode tables for body shapes. Ratios are relative to the first mode (= 1).
#pragma once

#include "monolith/core/ModalBank.h"
#include <array>

namespace monolith::matter
{

enum class ShapeId : int
{
    Bar = 0,     // free-free beam (xylophone bar, rail, pipe struck from the side)
    Plate,       // simply supported rectangular plate (sheet, panel, door)
    Membrane,    // circular membrane (drum head, stretched skin)
    Shell,       // bell-like shell (bell, bowl, gong-like body)
    Block,       // solid 3D block (brick, rock, anvil)
    Count
};

constexpr int kNumShapes = static_cast<int> (ShapeId::Count);
constexpr int kMaxModes  = ModalBank::kMaxModes;

struct ShapeModes
{
    int count = 0;
    std::array<float, kMaxModes> ratio {};   // ascending, ratio[0] == 1
    std::array<float, kMaxModes> nodeA {};   // spatial wave numbers for strike-position gains
    std::array<float, kMaxModes> nodeB {};
};

const char* shapeName (ShapeId id) noexcept;

// Precomputed once (static tables); safe to call from the audio thread after first use.
const ShapeModes& shapeModes (ShapeId id);

// How strongly a strike at 'position' (0..1 across the body) excites mode k.
float strikeGain (const ShapeModes& s, int k, float position) noexcept;

} // namespace monolith::matter
