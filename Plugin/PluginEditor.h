#pragma once

#include "PluginProcessor.h"
#include "SampleSynthPage.h"
#include "SuperSawPage.h"
#include "PresetBrowser.h"
#include "Widgets.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

// Page indices of the tab strip. Pages for engines that are not built yet are
// shown as disabled tabs with the phase they arrive in; they hold no controls.
enum class Page : int { EngineOne = 0, SampleSynth, SuperSaw, Mixer, Mod, Events, Count };

// ---------------------------------------------------------------------------
// Pages (each fills the area under the tab strip: 1000 x 336)
// ---------------------------------------------------------------------------

class EngineOnePage final : public juce::Component
{
public:
    EngineOnePage (MonolithProcessor&, std::function<void()> onEdit);
    void paint (juce::Graphics&) override;
    void resized() override;
    void showView (bool analogView);

private:
    // Top bar
    std::unique_ptr<LabeledChoice> source;
    juce::TextButton matterViewButton { "MATTER" }, analogViewButton { "ANALOG" };
    std::unique_ptr<ParamToggle> onSwitch, spectralSwitch;
    juce::TextButton editButton { "EDIT" };
    bool analogView = false;

    // MATTER view
    std::unique_ptr<LabeledChoice> materialA, materialB, shape, quality, filterType;
    std::unique_ptr<LabeledKnob> morph;
    std::vector<std::unique_ptr<LabeledKnob>> knobs;

    // ANALOG view
    std::vector<std::unique_ptr<ParamToggle>> osc1Waves, osc2Waves;
    std::vector<std::unique_ptr<LabeledKnob>> anTop, anBottom;
    std::vector<juce::Component*> matterComponents, analogComponents;
};

class EventsPage final : public juce::Component
{
public:
    EventsPage (MonolithProcessor&, std::function<void()> onEdit);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshLayers();
    void showEngineLayers (bool show);

private:
    MonolithProcessor& processor;
    std::unique_ptr<LabeledChoice> generator, impactMaterial;
    std::unique_ptr<LabeledKnob> length;
    std::vector<std::unique_ptr<LabeledKnob>> knobs;
    std::unique_ptr<ParamToggle> spectralSwitch;
    juce::TextButton editButton { "EDIT" };
    juce::TextButton macrosTab { "MACROS" }, layersTab { "ENGINE LAYERS" };
    std::vector<std::unique_ptr<juce::Component>> engineLayerControls;   // per engine: on, note, delay, length, level
    bool showingLayers = false;
    int shownGenerator = -1;
    juce::StringArray layerNames, layerKinds;
};

class ModPage final : public juce::Component
{
public:
    explicit ModPage (MonolithProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void updateIndicators();

private:
    MonolithProcessor& processor;
    std::unique_ptr<LabeledChoice> lfoShape[2], lfoSync[2];
    std::unique_ptr<LabeledKnob> lfoRate[2];
    std::vector<std::unique_ptr<LabeledKnob>> envKnobs;
    std::vector<std::unique_ptr<MatrixRow>> rows;
    float shown[3] { 0.0f, 0.0f, 0.0f };
};

class MixerPage final : public juce::Component
{
public:
    explicit MixerPage (MonolithProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void updateMeters (float dt);

private:
    MonolithProcessor& processor;
    std::unique_ptr<ParamToggle> e1On, ssOn, swOn;
    std::unique_ptr<LabeledFader> e1Fader, ssFader, swFader, evFader, masterFader;
    std::unique_ptr<LabeledKnob> e1Pan, e1Width, ssPan, ssWidth, swPan, swWidth;
    std::unique_ptr<LabeledChoice> e1Output, ssOutput, swOutput;
    LevelBar e1Meter, ssMeter, swMeter, evMeter, masterMeter;
    juce::String routeText[3];   // "C-2 - G8 · Omni" under each engine strip
};

// ---------------------------------------------------------------------------
// Preset bar (footer): browse, step, save.
// ---------------------------------------------------------------------------

class PresetBar final : public juce::Component
{
public:
    explicit PresetBar (PresetManager&);
    void resized() override;
    void refreshList();
    void updateName();   // called from the editor timer
    std::function<void()> onBrowse;

private:
    void step (int delta);
    void openSaveDialog();
    void doSave (const juce::String& name, const juce::String& category, PresetScope scope, bool overwrite);

    PresetManager& manager;
    juce::ComboBox box;
    juce::TextButton prev { "<" }, next { ">" }, save { "SAVE" }, browse { "BROWSE" };
    juce::String shownName;
    juce::ScopedMessageBox messageBox;
    juce::String pendingBank { "User" };   // bank chosen in the save dialog
    static constexpr int kOpenFolderId = 100000, kRefreshId = 100001;
};

// ---------------------------------------------------------------------------
// EDIT panel: every parameter of one engine, opened over the faceplate.
// ---------------------------------------------------------------------------

class EditPanel final : public juce::Component
{
public:
    struct Section { juce::String name; juce::StringArray ids; };

    EditPanel (juce::AudioProcessorValueTreeState& state, const juce::String& title,
               std::vector<Section> sections, std::function<void()> onClose);
    void paint (juce::Graphics&) override;
    void resized() override;
    void showSection (int index);

private:
    juce::AudioProcessorValueTreeState& state;
    juce::String title;
    std::vector<Section> sections;
    int current = 0;
    juce::OwnedArray<juce::TextButton> sectionButtons;
    std::vector<std::unique_ptr<juce::Component>> controls;
    std::vector<int> kinds;   // 0 knob, 1 choice, 2 toggle
    juce::TextButton closeButton { "CLOSE" };
    std::function<void()> onClose;
};

// ---------------------------------------------------------------------------
// Faceplate: fixed 1000 x 600 design canvas; the editor scales it for zoom.
// ---------------------------------------------------------------------------

class Faceplate final : public juce::Component
{
public:
    explicit Faceplate (MonolithProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;

    void setPage (Page p);
    void openEdit (Page p, int section = 0);
    void closeEdit();
    void openPresetBrowser();
    void showEngineOneView (bool analogView);
    SampleSynthPage& getSamplePage() { return *samplePage; }
    SuperSawPage& getSawPage() { return *sawPage; }
    EventsPage& getEventsPage() { return *eventsPage; }
    void updateIndicators (float dt);

    static constexpr int kWidth = 1000, kHeight = 600;

private:
    MonolithProcessor& processor;
    juce::Image logo;
    Page page = Page::EngineOne;
    int lastMode = -1;

    std::unique_ptr<LabeledChoice> midiTo;
    std::unique_ptr<LabeledKnob> master;
    juce::ComboBox mpeBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> mpeAttachment;
    int lastMpe = -1;
    VuMeter meter;
    IndicatorLed activeLed;
    std::array<juce::TextButton, (size_t) Page::Count> tabs;

    std::unique_ptr<EngineOnePage> engineOnePage;
    std::unique_ptr<EventsPage> eventsPage;
    std::unique_ptr<MixerPage> mixerPage;
    std::unique_ptr<ModPage> modPage;
    std::unique_ptr<SampleSynthPage> samplePage;
    std::unique_ptr<SuperSawPage> sawPage;
    std::unique_ptr<EditPanel> editPanel;
    std::unique_ptr<PresetBrowser> presetBrowser;
    PresetBar presetBar;
};

class MonolithEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit MonolithEditor (MonolithProcessor&);
    ~MonolithEditor() override;

    void resized() override;

    // Also used by the GUI snapshot tool.
    void updateIndicators() { faceplate.updateIndicators (1.0f / 30.0f); }
    void showPage (Page p)  { faceplate.setPage (p); }
    void openEdit (Page p, int section = 0) { faceplate.openEdit (p, section); }
    void showEngineOneView (bool analogView) { faceplate.showEngineOneView (analogView); }
    SampleSynthPage& samplePage() { return faceplate.getSamplePage(); }
    SuperSawPage& sawPage() { return faceplate.getSawPage(); }
    EventsPage& eventsPage() { return faceplate.getEventsPage(); }
    void openPresetBrowser() { faceplate.openPresetBrowser(); }

private:
    void timerCallback() override { updateIndicators(); }

    MonolithProcessor& processor;
    MonolithLookAndFeel lookAndFeel;
    Faceplate faceplate;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MonolithEditor)
};
