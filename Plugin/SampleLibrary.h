#pragma once

#include "monolith/sample/SampleEngine.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_data_structures/juce_data_structures.h>

#include <functional>
#include <map>
#include <memory>

// Sample Synth, plugin side: files, the library, and the hand-over to the engine.
//
//  * Formats: WAV, AIFF, FLAC (and Ogg); 16 / 24-bit and 32-bit float; mono or stereo
//    (the first two channels of anything wider).
//  * The instrument is described by a ValueTree (SAMPLE_SYNTH with ZONE children):
//    for every zone the file's path, content hash, length and name, plus key / velocity
//    ranges, root, tuning, gain, pan, markers, loop and round-robin group. It lives in
//    the plugin state, so DAW projects and presets keep it.
//  * One background thread loads files and builds instruments; it is the only thread
//    that hands instruments to the engine and collects the old ones. The audio thread
//    never waits for it.
//  * A file that moved is found again by its content hash: same name first, then any
//    file of the same length in the library folders (and the old folder).
class SampleLibrary : private juce::Thread
{
public:
    struct Entry
    {
        std::shared_ptr<const monolith::sample::SampleData> data;
        std::vector<float> peakMin, peakMax;   // waveform overview (kOverview buckets per channel 0)
    };
    static constexpr int kOverview = 1024;

    explicit SampleLibrary (monolith::sample::SampleEngine& engine, monolith::sample::SampleEngine& audition);
    ~SampleLibrary() override;

    // ---- files (any non-audio thread) --------------------------------------
    juce::AudioFormatManager& formats() noexcept { return formatManager; }
    static bool isAudioFile (const juce::File& f);
    std::shared_ptr<const monolith::sample::SampleData> readFile (const juce::File& f, juce::String& error);
    juce::File relocate (const juce::String& path, juce::uint64 hash, int length);

    // ---- library folders and tags (message thread) -------------------------
    juce::Array<juce::File> getFolders() const;
    void setFolders (const juce::Array<juce::File>& folders, bool persist = true);   // persist = save to library.json
    static juce::File defaultFolder();
    juce::Array<juce::File> scan (const juce::String& filter = {}) const;   // name or tag filter
    juce::StringArray getTags (const juce::File& f) const;
    void setTags (const juce::File& f, const juce::StringArray& tags);

    // ---- instrument (message thread) ----------------------------------------
    // Rebuilds the engine's instrument from this description (in the background).
    void requestBuild (const juce::ValueTree& description);
    // Adds a zone for a file (loads it in the background, then rebuilds).
    static juce::ValueTree makeZone (const juce::File& file, int keyLo, int keyHi, int root);
    void audition (const juce::File& file);
    void stopAudition();

    // Cached data for a zone (waveform display, normalise, trim). Null while loading.
    std::shared_ptr<const Entry> entryFor (juce::uint64 hash) const;
    std::shared_ptr<const Entry> entryForPath (const juce::String& path) const;

    // After loading, the description can be completed: a hash that was unknown (a zone
    // just added) or a new path (a file found again by its hash). The loader cannot
    // touch the ValueTree, so it records the fixes; the message thread applies them.
    struct ZoneFix { juce::String oldPath, newPath, name; juce::uint64 hash = 0; int length = 0; };
    std::vector<ZoneFix> takeFixes();
    static void applyFixes (juce::ValueTree& description, const std::vector<ZoneFix>& fixes);

    // Hashes travel as hex strings in the ValueTree (no sign trouble in XML).
    static juce::String hashToString (juce::uint64 h) { return juce::String::toHexString ((juce::int64) h).paddedLeft ('0', 16); }
    static juce::uint64 hashFromString (const juce::String& s) { return (juce::uint64) s.getHexValue64(); }

    // Status for the GUI.
    std::atomic<int> pendingJobs { 0 };
    juce::String lastError() const;

    // Waits until all queued work is done (tests, offline rendering).
    bool waitUntilIdle (int timeoutMs);

    // Audition requests for the audio thread.
    std::atomic<int> auditionRequest { 0 };   // 1 = start, 2 = stop

private:
    void run() override;
    std::shared_ptr<const Entry> load (const juce::String& path, juce::uint64 hash, int length, juce::String& resolvedPath);
    monolith::sample::SampleInstrument* build (const juce::ValueTree& description);
    juce::File tagsFile() const;
    void loadTags();
    void saveTags() const;

    monolith::sample::SampleEngine& engine;
    monolith::sample::SampleEngine& auditionEngine;
    juce::AudioFormatManager formatManager;

    mutable juce::CriticalSection lock;   // jobs, cache, error, folders, tags (never the audio thread)
    std::map<juce::uint64, std::shared_ptr<const Entry>> cache;
    std::map<juce::String, juce::uint64> pathToHash;
    juce::Array<juce::ValueTree> buildJobs;
    juce::Array<juce::File> auditionJobs;
    juce::Array<monolith::sample::SampleInstrument*> waitingSubmit;
    juce::String error;
    std::vector<ZoneFix> fixes;
    juce::Array<juce::File> folders;
    std::map<juce::String, juce::StringArray> tags;
    juce::WaitableEvent wake;
    std::atomic<bool> busy { false };
};
