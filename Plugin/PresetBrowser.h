#pragma once

#include "PresetManager.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

// PRESETS window (opened from BROWSE in the preset bar): banks, categories and presets
// in three columns, a filter by preset type (Patch, Engine One, Sound Events, Sample Synth,
// SuperSaw), LOAD (or double-click). Banks are folders in the preset folder; "Factory" is built in.
class PresetBrowser final : public juce::Component
{
public:
    PresetBrowser (PresetManager&, std::function<void()> onClose);
    ~PresetBrowser() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    // Rebuilds the columns from the manager's list (also after a save or a refresh).
    void rebuild();

private:
    class Column;
    void rebuildCategories();
    void rebuildPresets();
    void loadSelected();

    PresetManager& manager;
    std::function<void()> onClose;
    std::unique_ptr<Column> bankColumn, categoryColumn, presetColumn;
    juce::ComboBox typeFilter;
    juce::TextButton loadButton { "LOAD" }, refreshButton { "REFRESH" }, folderButton { "FOLDER" }, closeButton { "CLOSE" };
    juce::StringArray bankNames, categoryNames;
    juce::Array<int> shownPresets;   // indices into manager.presets()
};
