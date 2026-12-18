#pragma once

#include "PluginProcessor.h"
#include "Widgets.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

// SAMPLE SYNTH page: browser on the left; on the right the sub-pages
// PLAY (waveform with markers, zones, playback) · GRANULAR · TRANSFORM (Stretch, Scan, Scrub, Fold, Morph)
// · SPECTRAL · FILTER/FX. Audio files can also be dropped onto the page.
//
// Zone edits change the zones ValueTree (message thread) and ask the loader to
// rebuild the instrument; marker drags are coalesced so the audio keeps running.

class WaveformView final : public juce::Component
{
public:
    explicit WaveformView (MonolithProcessor&);
    void setZone (const juce::ValueTree& zone);   // invalid tree = nothing to show
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    std::function<void()> onEdited;
    float playhead = -1.0f;   // 0..1, or < 0 for none
    juce::String status;      // "loading..." or the last error
    float grainPosition = -1.0f, grainSpray = 0.0f;   // granular overlay (0..1), or < 0 for none

private:
    int lengthOf() const;
    float xOf (int sample) const;
    int sampleAt (float x) const;
    int markerNear (float x) const;   // index into kMarkers, or -1

    MonolithProcessor& processor;
    juce::ValueTree zone;
    int dragging = -1;
};

class SampleBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    explicit SampleBrowser (MonolithProcessor&);
    void resized() override;
    void paint (juce::Graphics&) override;
    void rescan();
    std::function<void (const juce::File&, bool replace)> onLoad;

private:
    int getNumRows() override { return files.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    juce::File selectedFile() const;
    void editTags();

    MonolithProcessor& processor;
    juce::TextEditor search;
    juce::ListBox list { "samples", this };
    juce::TextButton addFolder { "FOLDER +" }, tagsButton { "TAGS" }, auditionButton { "PLAY" },
                     stopButton { "STOP" }, loadButton { "LOAD" }, addButton { "ADD ZONE" };
    juce::Array<juce::File> files;
    std::unique_ptr<juce::FileChooser> chooser;
};

class ZoneField final : public juce::Component
{
public:
    ZoneField (const juce::String& caption, double lo, double hi, double step, const juce::String& suffix = {});
    void resized() override;
    void paint (juce::Graphics&) override;
    void setValue (double v) { slider.setValue (v, juce::dontSendNotification); }
    std::function<void (double)> onChange;

private:
    juce::String caption;
    juce::Slider slider;
};

class SampleSynthPage final : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    SampleSynthPage (MonolithProcessor&, std::function<void()> onEdit);
    ~SampleSynthPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void showSubPage (int index);   // 0 PLAY, 3 SPECTRAL, 4 FILTER/FX (1, 2 come in Phase 5)

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    void updateNow() { timerCallback(); }   // what the timer does, at once (snapshots, tests)

    // Loads files as zones: one file covers the keyboard, several go on consecutive keys from C2.
    void addFiles (const juce::Array<juce::File>& files, bool replace);

private:
    void timerCallback() override;
    void refreshZones();
    void selectZone (int index);
    juce::ValueTree selectedZone();
    void zoneChanged();               // schedule a rebuild
    void normalise();
    void trim();

    MonolithProcessor& processor;
    SampleBrowser browser;
    WaveformView waveform;
    juce::OwnedArray<juce::TextButton> subTabs;
    juce::TextButton editButton { "EDIT" };
    int subPage = 0, selected = 0, shownMode = -1;

    // PLAY
    juce::ComboBox zoneBox, loopBox;
    juce::TextButton normaliseButton { "NORMALISE" }, trimButton { "TRIM" }, removeButton { "REMOVE" };
    juce::OwnedArray<ZoneField> fields;
    std::vector<std::unique_ptr<juce::Component>> playControls, granularControls, transformControls, spectralControls, fxControls;

    bool rebuildPending = false;
    double lastEdit = 0.0;
    juce::String status;
};
