// MONOLITH — Sound Event Generator: generator templates
#pragma once

#include "SoundEvent.h"

namespace monolith::events
{

enum class GeneratorId : int { Impact = 0, Boom, Riser, Count };
constexpr int kNumGenerators = static_cast<int> (GeneratorId::Count);

const char* generatorName (GeneratorId id) noexcept;

// Macro controls shared by all generators.
struct GeneratorMacros
{
    float lengthSeconds = 3.0f;   // main body length (riser: time to the peak)
    float tuneSemis     = 0.0f;   // transposition of every pitched layer
    float intensity     = 0.7f;   // 0..1: weight, drive, sub level
    float tone          = 0.5f;   // 0..1: dark .. bright
    float tail          = 0.5f;   // 0..1: reverb amount and decay
    float variation     = 0.3f;   // 0..1: per-trigger random deviation
    int   material      = 1;      // MATTER material for IMPACT hit layer
};

// Fills 'out' with a complete multi-layer event. Deterministic for a given seed.
void buildEvent (GeneratorId id, const GeneratorMacros& m, uint64_t seed, SoundEvent& out) noexcept;

} // namespace monolith::events
