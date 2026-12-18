#include "PresetBrowser.h"

#include "MonolithLookAndFeel.h"
#include "Widgets.h"

using namespace juce;

// One column: a heading and a list of rows (text left, optional note right).
class PresetBrowser::Column final : public Component, private ListBoxModel
{
public:
    explicit Column (const String& t) : title (t)
    {
        list.setModel (this);
        list.setRowHeight (22);
        list.setColour (ListBox::backgroundColourId, Colours::black.withAlpha (0.35f));
        list.setColour (ListBox::outlineColourId, Palette::aluminium.withAlpha (0.3f));
        list.setOutlineThickness (1);
        addAndMakeVisible (list);
    }

    void setRows (const StringArray& texts, const StringArray& notes, int selected)
    {
        rows = texts;
        rowNotes = notes;
        list.updateContent();
        list.selectRow (jlimit (-1, rows.size() - 1, selected), false, true);
        list.repaint();
    }
    int selected() const { return list.getSelectedRow(); }

    std::function<void (int)> onSelect, onDoubleClick;

    void resized() override { list.setBounds (getLocalBounds().withTrimmedTop (22)); }
    void paint (Graphics& g) override
    {
        g.setColour (Palette::cashmere);
        g.setFont (uiFont (12.5f, true));
        g.drawText (title, getLocalBounds().removeFromTop (18), Justification::centredLeft);
        g.setColour (Palette::aluminium.withAlpha (0.7f));
        g.setFont (uiFont (10.5f));
        g.drawText (String (rows.size()), getLocalBounds().removeFromTop (18), Justification::centredRight);
    }

private:
    int getNumRows() override { return rows.size(); }
    void paintListBoxItem (int row, Graphics& g, int w, int h, bool isSelected) override
    {
        if (! isPositiveAndBelow (row, rows.size()))
            return;
        if (isSelected)
        {
            g.setColour (Palette::amber.withAlpha (0.25f));
            g.fillRect (0, 0, w, h);
        }
        g.setColour (Palette::cashmere);
        g.setFont (uiFont (12.5f));
        g.drawText (rows[row], 8, 0, w - 16, h, Justification::centredLeft, true);
        if (rowNotes[row].isNotEmpty())
        {
            g.setColour (Palette::aluminium.withAlpha (0.75f));
            g.setFont (uiFont (10.5f));
            g.drawText (rowNotes[row], 8, 0, w - 16, h, Justification::centredRight, true);
        }
    }
    void selectedRowsChanged (int row) override { if (onSelect) onSelect (row); }
    void listBoxItemDoubleClicked (int row, const MouseEvent&) override { if (onDoubleClick) onDoubleClick (row); }

    String title;
    ListBox list;
    StringArray rows, rowNotes;
};

namespace
{
constexpr PresetScope kScopes[] = { PresetScope::Patch, PresetScope::EngineOne, PresetScope::Events,
                                    PresetScope::SampleSynth, PresetScope::SuperSaw };
}

PresetBrowser::PresetBrowser (PresetManager& m, std::function<void()> close) : manager (m), onClose (std::move (close))
{
    bankColumn = std::make_unique<Column> ("BANK");
    categoryColumn = std::make_unique<Column> ("CATEGORY");
    presetColumn = std::make_unique<Column> ("PRESETS");
    for (auto* c : { bankColumn.get(), categoryColumn.get(), presetColumn.get() })
        addAndMakeVisible (*c);

    bankColumn->onSelect = [this] (int) { rebuildCategories(); };
    categoryColumn->onSelect = [this] (int) { rebuildPresets(); };
    presetColumn->onDoubleClick = [this] (int) { loadSelected(); };

    typeFilter.addItem ("All types", 1);
    for (int i = 0; i < (int) std::size (kScopes); ++i)
        typeFilter.addItem (PresetManager::scopeName (kScopes[i]), i + 2);
    typeFilter.setSelectedId (1, dontSendNotification);
    typeFilter.onChange = [this] { rebuildPresets(); };
    addAndMakeVisible (typeFilter);

    loadButton.onClick = [this] { loadSelected(); };
    refreshButton.onClick = [this] { manager.refresh(); rebuild(); };
    folderButton.onClick = [this] { manager.getUserFolder().createDirectory(); manager.getUserFolder().revealToUser(); };
    closeButton.onClick = [this] { if (onClose) onClose(); };
    for (auto* b : { &loadButton, &refreshButton, &folderButton, &closeButton })
        addAndMakeVisible (b);

    rebuild();
}

PresetBrowser::~PresetBrowser() = default;

void PresetBrowser::rebuild()
{
    const String previous = bankNames[bankColumn->selected()];
    bankNames = StringArray { "All banks" };
    bankNames.addArray (manager.banks());
    StringArray counts;
    for (const auto& b : bankNames)
    {
        int n = 0;
        for (const auto& p : manager.presets())
            n += (b == "All banks" || p.bank == b) ? 1 : 0;
        counts.add (String (n));
    }
    bankColumn->setRows (bankNames, counts, std::max (0, bankNames.indexOf (previous)));
    rebuildCategories();
}

void PresetBrowser::rebuildCategories()
{
    const int b = bankColumn->selected();
    const String bank = b > 0 ? bankNames[b] : String();
    const String previous = categoryNames[categoryColumn->selected()];
    categoryNames = StringArray { "All categories" };
    categoryNames.addArray (manager.categories (bank));
    categoryColumn->setRows (categoryNames, {}, std::max (0, categoryNames.indexOf (previous)));
    rebuildPresets();
}

void PresetBrowser::rebuildPresets()
{
    const int b = bankColumn->selected(), c = categoryColumn->selected(), t = typeFilter.getSelectedId();
    shownPresets.clearQuick();
    StringArray names, notes;
    const auto& all = manager.presets();
    for (int i = 0; i < all.size(); ++i)
    {
        const auto& p = all.getReference (i);
        if (b > 0 && p.bank != bankNames[b]) continue;
        if (c > 0 && p.category != categoryNames[c]) continue;
        if (t > 1 && p.scope != kScopes[t - 2]) continue;
        shownPresets.add (i);
        names.add (p.name);
        notes.add (PresetManager::scopeName (p.scope) + String (CharPointer_UTF8 ("  \xc2\xb7  ")) + p.category
                   + (b == 0 ? String (CharPointer_UTF8 ("  \xc2\xb7  ")) + p.bank : String()));
    }
    presetColumn->setRows (names, notes, shownPresets.indexOf (manager.indexOfCurrent()));
}

void PresetBrowser::loadSelected()
{
    const int row = presetColumn->selected();
    if (isPositiveAndBelow (row, shownPresets.size()))
        manager.load (shownPresets[row]);
}

void PresetBrowser::resized()
{
    closeButton.setBounds (790, 74, 120, 28);
    bankColumn->setBounds (92, 124, 170, 360);
    categoryColumn->setBounds (274, 124, 170, 360);
    presetColumn->setBounds (456, 124, 452, 360);
    typeFilter.setBounds (92, 496, 200, 28);
    folderButton.setBounds (560, 496, 104, 28);
    refreshButton.setBounds (670, 496, 112, 28);
    loadButton.setBounds (788, 496, 120, 28);
}

void PresetBrowser::paint (Graphics& g)
{
    g.fillAll (Colours::black.withAlpha (0.55f));
    const auto panel = Rectangle<float> (70.0f, 56.0f, 860.0f, 488.0f);
    g.setGradientFill (ColourGradient (Palette::anthracite, panel.getX(), panel.getY(),
                                       Palette::darkGraphite, panel.getX(), panel.getBottom(), false));
    g.fillRoundedRectangle (panel, 10.0f);
    g.setColour (Palette::aluminium.withAlpha (0.6f));
    g.drawRoundedRectangle (panel, 10.0f, 2.0f);

    g.setColour (Palette::cashmere);
    g.setFont (uiFont (22.0f, true));
    g.drawText (CharPointer_UTF8 ("PRESETS  \xc2\xb7  BANKS  \xc2\xb7  CATEGORIES"), Rectangle<float> (92.0f, 70.0f, 600.0f, 34.0f), Justification::centredLeft);
    g.setColour (Palette::aluminium.withAlpha (0.25f));
    g.drawLine (92.0f, 112.0f, 908.0f, 112.0f, 1.0f);
    g.setColour (Palette::aluminium.withAlpha (0.7f));
    g.setFont (uiFont (11.0f));
    g.drawFittedText ("Double-click to load. A bank is a folder in the preset folder.",
                      Rectangle<int> (302, 494, 252, 32), Justification::centredLeft, 2);
}
