// MONOLITH — Engine Two: SUPERSAW.
//
// Per voice:
//   up to 16 detuned saws -> key-tracking high-pass (optional, keeps the low end clean)
//   + sub (square, 1 or 2 octaves down) + FATNESS saw one octave down + noise
//   -> stereo filter: LP 24 (linear ladder), LP 12, HP 12, HP 24, BP 12, BP 24 (all linear,
//      so they add no aliasing; resonance up to just below self-oscillation)
//   -> amplifier (ADSR)
// Engine: sum of the voices -> DRIVE + FATNESS saturation (tanh, 4x oversampled, always in the
// path so turning it on or off never shifts the timing; at 0 it is a clean pass).
//
// What makes it a supersaw is the layout, so every control changes one part of it:
//   CONFIG   Classic (dense around the centre, strong centre saw), Wide (wider detune, full
//            stereo), Dense (narrow detune, many saws: a wall), Asymmetric (more saws above
//            than below), Experimental (positions from a seed; SPREAD = how random),
//            Custom (your own table of offset and level per saw)
//   DENSITY  how many saws, 1..16, fractional: the newest saw fades in, nothing clicks
//   DETUNE   width of the curve (outer saws up to +-100 cents)
//   SPREAD   shape of the curve, from linear to concentrated around the centre
//   MIX      centre saw against the others (power-normalised: colour, not level)
//   WIDTH    stereo spread (pairs alternate left / right)
//   PHASE    free running (random phases) or reset at each note; RANDOM adds per-note
//            randomness to the phases and the detune
//
// Band-limiting: all saws of a voice share one minBLEP correction buffer per channel
// (each edge is added with that saw's gain and pan); the sub and the fatness saw share a third.
//
// Voice modes: Poly (16 voices), Mono (envelopes restart on every note), Legato (envelopes keep
// running while notes overlap). GLIDE slides the pitch. MPE: per-note bend and pressure.
//
// Real-time rules: fixed arrays only; process() never allocates, locks or does I/O.
#pragma once

#include "monolith/core/CemOsc.h"
#include "monolith/core/Filters.h"
#include "monolith/core/Modulation.h"
#include "monolith/core/Oversampling.h"
#include "monolith/core/Random.h"
#include "monolith/core/Types.h"

#include <array>
#include <cstdint>

namespace monolith::supersaw
{

constexpr int kMaxSaws = 16;

enum class VoiceMode : int { Poly = 0, Mono, Legato, Count };
const char* voiceModeName (VoiceMode m) noexcept;

enum class SawConfig : int { Classic = 0, Wide, Dense, Asymmetric, Experimental, Custom, Count };
const char* sawConfigName (SawConfig c) noexcept;

enum class SawFilter : int { LP24 = 0, LP12, HP12, HP24, BP12, BP24, Count };
const char* sawFilterName (SawFilter f) noexcept;

struct Adsr { float attack = 0.01f, decay = 0.4f, sustain = 0.8f, release = 0.4f; };

// Custom configuration: offset (-1..1 of DETUNE) and level (0..1) per saw.
struct CustomTable
{
    std::array<float, kMaxSaws> offset {}, level {};
    static CustomTable makeDefault() noexcept;   // a classic-like starting point
};

struct SawParams
{
    SawConfig config = SawConfig::Classic;
    float density = 7.0f;       // 1..16 saws per voice (fractional)
    float detune = 0.35f;       // 0..1 (curve: 1 = +-100 cents for the outer saws)
    float spread = 0.5f;        // 0 = linear .. 1 = concentrated around the centre (Experimental: randomness)
    float mix = 0.6f;           // 0 = centre only .. 1 = outer saws as loud as the centre
    float width = 0.8f;         // 0..1 stereo spread
    float drift = 0.15f;        // 0..1 = 0..6 cents slow random movement per saw
    bool  phaseReset = false;   // all saws start at phase 0 at each note (else free running)
    float random = 0.0f;        // 0..1 per-note randomness of phase and detune
    CustomTable custom = CustomTable::makeDefault();

    int   octave = 0;           // -3..3
    float semitone = 0.0f;      // -12..12
    float fine = 0.0f;          // cents

    float subLevel = 0.0f;      // 0..1
    int   subOctaves = 1;       // 1 or 2 below
    float noiseLevel = 0.0f;    // 0..1
    float fatness = 0.0f;       // 0..1: saw one octave down + saturation
    bool  keyHighPass = true;   // high-pass on the saws that follows the note

    SawFilter filterType = SawFilter::LP24;
    float cutoffHz = 12000.0f;
    float resonance = 0.1f;
    float drive = 0.0f;         // 0..1 (engine saturation after the filter, 4x oversampled)
    float keyTrack = 0.5f;      // 0..1
    float envAmount = 0.0f;     // -1..1 = +-5 octaves
    Adsr  filterEnv { 0.005f, 0.5f, 0.0f, 0.4f };
    Adsr  ampEnv    { 0.01f, 0.4f, 0.8f, 0.4f };
    float velocity = 0.5f;      // velocity sensitivity 0..1

    VoiceMode voiceMode = VoiceMode::Poly;
    float glide = 0.0f;         // seconds (time to cover most of the interval)

    float gainDb = -6.0f;

    // From the global modulation matrix.
    float modDetune = 0.0f, modMix = 0.0f, modWidth = 0.0f, modDensity = 0.0f, modSpread = 0.0f;   // added
    float modPan = 0.0f;        // -1..1, moves every saw
    float modRandom = 0.0f;     // added to RANDOM (sampled at note-on)
    float modCutoffSemis = 0.0f;
    float modPitchSemis = 0.0f;
};

// Where the saws sit: detune (cents), gain (power-normalised) and pan (-1..1) per saw.
// Used by the voices, the GUI's unison display and the tests.
struct SawLayout
{
    int count = 1;              // saws that sound (the last one may be fading in)
    std::array<float, kMaxSaws> cents {}, gain {}, pan {};
    std::array<float, kMaxSaws> gainL {}, gainR {};   // gain with constant-power pan applied
    float outerCents = 0.0f;                           // largest |cents| (for RANDOM's detune jitter)
};
SawLayout makeLayout (const SawParams& p) noexcept;   // includes the mod offsets
float detuneCents (float detune) noexcept;   // outer saw offset in cents for a DETUNE setting

class SawVoice
{
public:
    static constexpr int kSubBlock = 16;

    void prepare (float sampleRate, uint64_t seed) noexcept;
    void start (int note, float velocity, int group, const SawParams& p, uint64_t order, float fromPitch) noexcept;
    void retarget (int note, float velocity, bool restartEnvelopes, uint64_t order) noexcept;   // mono / legato
    void release() noexcept { if (active && ! released) { released = true; ampEnv.gate (false); filterEnv.gate (false); } }
    void steal() noexcept;

    bool isActive() const noexcept   { return active; }
    bool isReleased() const noexcept { return released; }
    bool isFading() const noexcept   { return fading; }
    int  getNote() const noexcept    { return note; }
    int  getGroup() const noexcept   { return group; }
    uint64_t getOrder() const noexcept { return order; }
    float getPitch() const noexcept  { return pitch; }

    void setBend (float semis) noexcept     { bend = semis; }
    void setPressure (float pr) noexcept    { pressure = clampf (pr, 0.0f, 1.0f); }
    bool sustainHeld = false;

    // Renders up to kSubBlock samples, written (not added) into outL / outR.
    void render (float* outL, float* outR, int numSamples, const SawParams& p, const SawLayout& lay, float globalBend) noexcept;

private:
    struct ChannelFilter
    {
        LadderSection ladder;
        SvfSection a, b;
        void reset() noexcept { ladder.reset(); a.reset(); b.reset(); }
    };
    static float filterSample (ChannelFilter& f, SawFilter type, float x) noexcept;

    float sampleRate = 48000.0f;
    BlepBuffer blepL, blepR, blepLow;
    std::array<float, kMaxSaws> phase {}, drift {}, driftTarget {}, jitter {};
    float subPhase = 0.0f, fatPhase = 0.0f;
    SvfSection hpL, hpR;
    ChannelFilter filterL, filterR;
    ModEnvelope ampEnv, filterEnv;
    Pcg32 rng { 1 };

    int note = -1, group = 0;
    uint64_t order = 0;
    float velocity = 0.0f, bend = 0.0f, pressure = 0.0f;
    float pitch = 60.0f;   // current (gliding) note, without bends
    bool active = false, released = false, fading = false;
    float fadeGain = 1.0f, fadeStep = 0.0f, ampPrev = 0.0f;
    int driftCountdown = 0;
};

class SuperSawEngine
{
public:
    static constexpr int kMaxPolyphony = 16;
    static constexpr int kVoiceSlots = kMaxPolyphony + 4;

    void prepare (float sampleRate) noexcept;
    void reset() noexcept;
    void setParams (const SawParams& p) noexcept;
    const SawParams& getParams() const noexcept { return params; }

    void noteOn (int note, float velocity, int group = 0) noexcept;
    void noteOff (int note, int group = 0) noexcept;
    void setSustain (bool on) noexcept;
    void setPitchBend (float semitones) noexcept { globalBend = semitones; }
    void setGroupBend (int group, float semitones) noexcept;
    void setPressure (int group, int note, float pressure) noexcept;
    void allNotesOff() noexcept;

    // Adds every voice into the stereo view.
    void process (StereoView out) noexcept;

    int activeVoiceCount() const noexcept;
    float currentPitch() const noexcept;   // newest voice's pitch (mono glide, tests)

private:
    SawVoice* monoVoice() noexcept;
    int findVoice() noexcept;
    void pushHeld (int note) noexcept;
    void removeHeld (int note) noexcept;

    std::array<SawVoice, kVoiceSlots> voices;
    std::array<float, 16> groupBend {};
    std::array<int, 16> held {};   // mono note stack, newest last
    int heldCount = 0;
    SawParams params;
    SawLayout layout;
    float sampleRate = 48000.0f, globalBend = 0.0f, lastPitch = -1.0f;
    bool sustain = false;
    uint64_t counter = 0;
    std::array<float, SawVoice::kSubBlock> bufL {}, bufR {}, sumL {}, sumR {};
    Oversampler4x driveL, driveR;
};

} // namespace monolith::supersaw
