#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

// Presets with engine subtrees.
//
//   Patch       every parameter except output routing (a DAW multi-out setup
//               is session work and must survive loading a sound)
//   Engine One  only Engine One's sound: matter.*, e1.* (body, filter, spectral)
//   Events      only the Sound Events: event.*, events.*
//
// Loading a preset sets every parameter of its scope: values the file holds,
// defaults for the rest, so an older preset sounds as it did when it was saved.
// Unknown IDs (from a newer version) are ignored.
//
// Factory presets live in the code; user presets are XML files (.monolith) in
// Documents/MONOLITH/Presets. Factory patch presets are also the host's programs.
enum class PresetScope { Patch = 0, EngineOne, Events };

struct PresetInfo
{
    juce::String name, category;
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
    juce::Result save (const juce::String& name, const juce::String& category, PresetScope scope, bool overwrite);
    juce::File fileFor (const juce::String& name) const;

    juce::String currentName() const;
    int indexOfCurrent() const;

    // Serialisation (also used by the tests).
    juce::ValueTree capture (const juce::String& name, const juce::String& category, PresetScope scope) const;
    void apply (const juce::ValueTree& preset);

private:
    void setCurrentName (const juce::String& name);

    juce::AudioProcessorValueTreeState& apvts;
    juce::File userFolder;
    juce::Array<PresetInfo> list;
};
