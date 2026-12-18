// MONOLITH — Engine Three: Sample Synth (part 1: zones and playback).
//
// Recordings are raw material: an instrument is a set of zones, each a sample
// with a key range, a velocity range, a root note, start / end / loop markers
// and a round-robin group.
//
// Thread model (no locks, no allocation on the audio thread):
//   message thread  builds a SampleInstrument and hands it over with submit();
//   audio thread    picks it up at the next block; the previous instrument is
//                   kept until no voice plays it any more, then handed back;
//   message thread  deletes handed-back instruments in collectGarbage().
// Sample data is shared between instruments (shared_ptr), so editing a marker
// does not copy audio, and nothing is freed on the audio thread.
//
// Playback at the root note, at the sample's own rate, with no tuning and an
// instant attack, is bit-identical to the source (every interpolator returns
// the exact sample at integer positions).
#pragma once

#include "monolith/core/Modulation.h"
#include "monolith/core/Random.h"
#include "monolith/core/Types.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace monolith::sample
{

constexpr int kPad = 16;   // silent samples before and after the data, for the interpolators

struct SampleData
{
    std::string name, path;
    double sampleRate = 48000.0;
    int numChannels = 1;
    int length = 0;
    uint64_t hash = 0;                 // content fingerprint (see computeHash)
    std::vector<float> data[2];        // padded by kPad on both sides

    // Builds padded storage from plain channel pointers (message thread).
    static std::shared_ptr<SampleData> fromChannels (const float* const* channels, int numChannels, int length,
                                                     double sampleRate, std::string name = {}, std::string path = {});

    const float* channel (int c) const noexcept { return data[c < numChannels ? c : 0].data() + kPad; }
    float* channelForWrite (int c) noexcept     { return data[c < numChannels ? c : 0].data() + kPad; }

    // FNV-1a over the length, the channel count and the 16-bit-rounded samples:
    // the same audio gives the same value whatever the file name or format.
    void computeHash() noexcept;
    float peak() const noexcept;
};

enum class LoopMode : int { Off = 0, Forward, PingPong, ForwardUntilRelease, Count };
const char* loopModeName (LoopMode m) noexcept;

struct Zone
{
    std::shared_ptr<const SampleData> sample;
    int keyLo = 0, keyHi = 127, velLo = 1, velHi = 127, root = 60;
    float tuneCents = 0.0f, gainDb = 0.0f, pan = 0.0f;
    int start = 0, end = -1;             // end -1 = sample length
    int loopStart = 0, loopEnd = -1;     // loopEnd -1 = end
    LoopMode loop = LoopMode::Off;
    int crossfade = 0;                   // loop crossfade in samples
    int rrGroup = 0;                     // 0 = always plays; 1..15 = round-robin with the others of the group

    int endSample() const noexcept       { return end < 0 || end > length() ? length() : end; }
    int loopEndSample() const noexcept   { return loopEnd < 0 || loopEnd > endSample() ? endSample() : loopEnd; }
    int length() const noexcept          { return sample ? sample->length : 0; }
};

struct SampleInstrument
{
    std::vector<Zone> zones;
};

enum class Interpolation : int { Linear = 0, Cubic, Sinc, Count };
const char* interpolationName (Interpolation i) noexcept;

// How a voice turns the recording into sound. Append only (saved in projects).
enum class PlayMode : int { Classic = 0, Granular, Stretch, Scan, Scrub, Fold, Morph, Count };
const char* playModeName (PlayMode m) noexcept;

enum class GrainShape : int { Smooth = 0, Flat, Percussive, Count };   // Hann, Tukey, fast attack
const char* grainShapeName (GrainShape s) noexcept;

struct GranularParams
{
    float position = 0.3f;      // 0..1 of the zone's start..end
    float scan = 0.0f;          // how fast the position travels, x real time (-2..2; 0 = frozen)
    float spray = 0.05f;        // random position spread, 0..1 of the zone
    float sizeMs = 80.0f;       // grain length, 5..1000 ms
    float density = 20.0f;      // grains per second, 1..200
    float pitchRandom = 0.0f;   // cents of random detune per grain, 0..1200
    float panSpread = 0.3f;     // 0..1
    float reverse = 0.0f;       // probability a grain plays backwards, 0..1
    GrainShape shape = GrainShape::Smooth;
};

// TRANSFORM modes (Phase 5).
struct TransformParams
{
    float speed = 1.0f;           // Stretch: playback speed, independent of pitch (0.05..4)
    float formant = 0.0f;         // Stretch: formant shift in semitones (-24..24)
    bool  formantPreserve = true; // Stretch: keep the formants when the pitch moves
    float position = 0.3f;        // Scan / Scrub / Fold: 0..1 of the zone
    float frameMs = 20.0f;        // Scan: one wavetable frame (5..200 ms)
    float widthMs = 150.0f;       // Fold: reflection half-width (5..2000 ms)
    float inertiaMs = 150.0f;     // Scrub: how slowly the playhead follows (5..3000 ms)
    float morph = 0.5f;           // Morph: 0 = this zone, 1 = the next zone of the instrument
};

// Heavy per-voice processors (time stretch, spectral morph) come from a pool made in prepare().
struct TransformSlot;

struct SampleParams
{
    PlayMode mode = PlayMode::Classic;
    GranularParams granular {};
    TransformParams transform {};
    Interpolation interpolation = Interpolation::Sinc;
    float attack = 0.002f, decay = 0.5f, sustain = 1.0f, release = 0.25f;   // seconds; attack 0 = instant
    float velocity = 0.7f;         // sensitivity 0..1
    float transpose = 0.0f;        // semitones
    float fine = 0.0f;             // cents
    float startOffset = 0.0f;      // 0..1 of the zone's start..end
    float gainDb = 0.0f;
    // From the modulation matrix
    float modPitchSemis = 0.0f;
    float modStart = 0.0f;
    float modMorph = 0.0f;
};

class SampleVoice
{
public:
    static constexpr int kSubBlock = 16;

    void prepare (float sampleRate) noexcept { outRate = sampleRate; active = false; }
    void start (const SampleInstrument* inst, const Zone* zone, int note, float velocity, int group,
                const SampleParams& p, uint64_t order, TransformSlot* slot = nullptr, const Zone* zoneB = nullptr) noexcept;
    TransformSlot* getSlot() const noexcept { return slot; }
    void dropSlot() noexcept { slot = nullptr; }
    void release() noexcept { if (active && ! released) { released = true; env.gate (false); } }
    void steal() noexcept;

    bool isActive() const noexcept   { return active; }
    bool isReleased() const noexcept { return released; }
    bool isFading() const noexcept   { return fading; }
    int  getNote() const noexcept    { return note; }
    int  getGroup() const noexcept   { return group; }
    uint64_t getOrder() const noexcept { return order; }
    const SampleInstrument* getInstrument() const noexcept { return instrument; }
    const Zone* getZone() const noexcept { return zone; }
    double getPosition() const noexcept { return pos; }
    void setBend (float s) noexcept { bend = s; }
    bool sustainHeld = false;

    // Adds up to kSubBlock samples into out.
    void render (float* outL, float* outR, int n, const SampleParams& p, float globalBend) noexcept;

private:
    float read (const float* d, double position, Interpolation mode, float cutoffStep) const noexcept;
    void renderGranular (float* outL, float* outR, int n, const SampleParams& p, float semis, float amp, float ampStep,
                         float gl, float gr) noexcept;
    void renderTransform (float* outL, float* outR, int n, const SampleParams& p, float semis, float amp, float ampStep,
                          float gl, float gr) noexcept;
    float shapeGain (float& a, float ampStep) noexcept;   // envelope step + steal fade, per sample

    TransformSlot* slot = nullptr;
    const Zone* zoneB = nullptr;
    double phase = 0.0, scrubPos = 0.0, smoothedCentre = -1.0;
    int foldDir = 1;
    float dcInL = 0.0f, dcInR = 0.0f, dcOutL = 0.0f, dcOutR = 0.0f, scrubGain = 0.0f;

    // Granular: a cloud of short windowed reads around a travelling position.
    struct Grain
    {
        double pos = 0.0, step = 1.0;
        int age = 0, length = 0;
        float gainL = 1.0f, gainR = 1.0f;
        bool active = false;
    };
    static constexpr int kMaxGrains = 48;
    std::array<Grain, kMaxGrains> grains {};
    double playhead = 0.0;
    float grainCountdown = 0.0f;
    Pcg32 rng { 7 };

    float outRate = 48000.0f;
    const SampleInstrument* instrument = nullptr;
    const Zone* zone = nullptr;
    ModEnvelope env;
    double pos = 0.0;
    int dir = 1;
    int note = 60, group = 0;
    uint64_t order = 0;
    float velocity = 1.0f, bend = 0.0f, ampPrev = 0.0f, fadeGain = 1.0f, fadeStep = 0.0f;
    bool active = false, released = false, fading = false;
};

class SampleEngine
{
public:
    static constexpr int kMaxPolyphony = 32;
    static constexpr int kVoiceSlots = kMaxPolyphony + 8;

    SampleEngine();
    ~SampleEngine();

    void prepare (float sampleRate);   // message thread: also builds the transform pool
    void setParams (const SampleParams& p) noexcept { params = p; }
    static constexpr int kTransformSlots = 8;   // voices that can stretch or morph at once
    const SampleParams& getParams() const noexcept { return params; }

    // ---- message thread ----------------------------------------------------
    // Hands an instrument to the audio thread (ownership passes on success).
    // Returns false when the hand-over queue is full; try again later.
    bool submit (SampleInstrument* instrument) noexcept;
    // Deletes instruments the audio thread no longer uses. Call regularly.
    void collectGarbage();

    // ---- audio thread ------------------------------------------------------
    int  noteOn (int note, float velocity, int group = 0) noexcept;   // returns the number of voices started
    void noteOff (int note, int group = 0) noexcept;
    void setSustain (bool on) noexcept;
    void setPitchBend (float semitones) noexcept { globalBend = semitones; }
    void setGroupBend (int group, float semitones) noexcept;
    void allNotesOff() noexcept;
    void process (StereoView out) noexcept;   // adds into out

    int activeVoiceCount() const noexcept;
    const SampleInstrument* currentInstrument() const noexcept { return current; }

    // For the GUI (any thread): where the newest voice is, as a fraction of its sample.
    std::atomic<float> uiPlayPosition { -1.0f };
    std::atomic<int>   uiZoneIndex { -1 };

private:
    // Single-producer / single-consumer ring of pointers.
    struct PtrQueue
    {
        static constexpr int kSize = 16;
        std::array<SampleInstrument*, kSize> slots {};
        std::atomic<int> head { 0 }, tail { 0 };
        bool push (SampleInstrument* p) noexcept;
        SampleInstrument* pop() noexcept;
    };

    void pickUpNewInstrument() noexcept;
    void retireUnused() noexcept;
    int findVoice() noexcept;

    std::array<SampleVoice, kVoiceSlots> voices;
    std::array<float, 16> groupBend {};
    std::array<int, 16> rrCounter {};
    SampleParams params;
    float sampleRate = 48000.0f, globalBend = 0.0f;
    bool sustain = false;
    uint64_t counter = 0;

    SampleInstrument* current = nullptr;
    static constexpr int kRetiring = 8;
    std::array<SampleInstrument*, kRetiring> retiring {};
    PtrQueue incoming, outgoing;
    std::vector<std::unique_ptr<TransformSlot>> transformPool;
    TransformSlot* acquireSlot() noexcept;
};

} // namespace monolith::sample
