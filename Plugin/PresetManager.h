#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>

// Presets with engine subtrees.
//
//   Patch       every parameter except output routing (a DAW multi-out setup
//               is session work and must survive loading a sound)
//   Engine One  only Engine One's sound: matter.*, e1.* (body, filter, spectral)
//   Events      only the Sound Events: event.*, events.*
//   SampleSynth only the Sample Synth: ss.* and its zones (samples by path + hash)
//   SuperSaw    only the SuperSaw: sw.* (oscillators, filter, envelopes, spectral) and its Custom table
//
// The Sample Synth's zones are a ValueTree (SAMPLE_SYNTH), saved with Patch and
// SampleSynth presets. A preset without zones (all factory presets) leaves the
// loaded samples alone.
//
// Loading a preset sets every parameter of its scope: values the file holds,
// defaults for the rest, so an older preset sounds as it did when it was saved.
// Unknown IDs (from a newer version) are ignored.
//
// Factory presets live in the code (bank "Factory"); user presets are XML files (.monolith) in
// Documents/MONOLITH/Presets (bank "User") or in its sub-folders (one bank per folder).
// Every preset has a category. Factory patch presets are also the host's programs.
enum class PresetScope { Patch = 0, EngineOne, Events, SampleSynth, SuperSaw };

struct PresetInfo
{
    juce::String name, category, bank;
    PresetScope scope = PresetScope::Patch;
    bool factory = true;
    int factoryIndex = -1;   // factory presets
    juce::File file;         // user presets
};

class PresetManager
{
public:
    explicit PresetManager (juce::AudioProcessorValueTreeState& state);

    static bool inScope (const juce::String& paramId, PresetScope scope);
    static juce::String scopeName (PresetScope scope);
    static juce::String scopeTag (PresetScope scope);   // "patch", "engine1", "events"

    // Factory presets (static, usable from any thread).
    static int numFactory();
    static PresetInfo factoryInfo (int index);
    static int numFactoryPatches();                     // host programs: the patch presets, in order
    static int factoryIndexOfProgram (int program);

    void setUserFolder (const juce::File& folder);
    juce::File getUserFolder() const { return userFolder; }
    static juce::File defaultUserFolder();

    // Message thread: rebuilds the list (factory first, then user files sorted by name).
    void refresh();
    const juce::Array<PresetInfo>& presets() const { return list; }

    bool load (int index);
    bool loadFactory (int factoryIndex);
    bool loadFile (const juce::File& file);
    juce::Result save (const juce::String& name, const juce::String& category, PresetScope scope, bool overwrite,
                       const juce::String& bank = "User");
    juce::File fileFor (const juce::String& name, const juce::String& bank = "User") const;

    // Banks and categories present in the list ("Factory" and "User" always exist).
    juce::StringArray banks() const;
    juce::StringArray categories (const juce::String& bank = {}) const;   // empty bank = all banks

    juce::String currentName() const;
    int indexOfCurrent() const;

    // Serialisation (also used by the tests).
    juce::ValueTree capture (const juce::String& name, const juce::String& category, PresetScope scope) const;
    void apply (const juce::ValueTree& preset);

    // Called after a preset replaced the Sample Synth's zones (message thread).
    std::function<void()> onSampleZonesLoaded;
    std::function<void()> onSawCustomLoaded;   // a preset brought a SuperSaw Custom table

private:
    void setCurrentName (const juce::String& name);

    juce::AudioProcessorValueTreeState& apvts;
    juce::File userFolder;
    juce::Array<PresetInfo> list;
};
