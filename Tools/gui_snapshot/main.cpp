// MONOLITH — gui_snapshot
// Renders the plugin editor to PNG files at 100 % and 2x, after playing a
// short phrase so the meter and activity lamp show live state.
//
// usage: gui_snapshot [output-prefix]

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::String prefix = argc > 1 ? juce::String (argv[1]) : juce::String ("monolith_gui");

    MonolithProcessor processor;
    processor.setPlayConfigDetails (0, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);

    // Play a few strikes so the meter has a real level to show.
    juce::AudioBuffer<float> buffer (2, 512);
    for (int block = 0; block < 12; ++block)
    {
        juce::MidiBuffer midi;
        if (block % 4 == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 52 + block, (juce::uint8) 110), 0);
        processor.processBlock (buffer, midi);
    }

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    auto* monolithEditor = dynamic_cast<MonolithEditor*> (editor.get());
    for (int i = 0; i < 20 && monolithEditor != nullptr; ++i)
        monolithEditor->updateIndicators();   // let the meter ballistics settle

    auto renderPage = [&] (const juce::String& name) -> bool
    {
    for (const float scale : { 1.0f, 2.0f })
    {
        const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, scale);
        const juce::File file = juce::File::getCurrentWorkingDirectory()
                                    .getChildFile (prefix + name + (scale > 1.0f ? "@2x.png" : ".png"));
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat png;
        if (! out.openedOk() || ! png.writeImageToStream (image, out))
        {
            std::fprintf (stderr, "could not write %s\n", file.getFullPathName().toRawUTF8());
            return false;
        }
        std::printf ("wrote %s (%d x %d)\n", file.getFullPathName().toRawUTF8(), image.getWidth(), image.getHeight());
    }
    return true;
    };

    if (monolithEditor != nullptr) monolithEditor->showPage (Page::EngineOne);
    if (! renderPage ("_engine_one"))
        return 1;
    if (monolithEditor != nullptr) { monolithEditor->showPage (Page::EngineOne); monolithEditor->showEngineOneView (true); }
    if (! renderPage ("_analog"))
        return 1;
    if (monolithEditor != nullptr) monolithEditor->showEngineOneView (false);
    if (monolithEditor != nullptr) monolithEditor->showPage (Page::Mixer);
    if (! renderPage ("_mixer"))
        return 1;
    if (monolithEditor != nullptr) { monolithEditor->showPage (Page::EngineOne); monolithEditor->openEdit (Page::EngineOne); }
    if (! renderPage ("_edit"))
        return 1;
    if (monolithEditor != nullptr) monolithEditor->openEdit (Page::EngineOne, 1);
    if (! renderPage ("_edit_osc"))
        return 1;
    if (monolithEditor != nullptr) monolithEditor->openEdit (Page::EngineOne, 2);
    if (! renderPage ("_edit_analog"))
        return 1;
    // MOD page with two example routings, after some audio so the source lights move.
    {
        auto set = [&] (const juce::String& id, float plain)
        {
            if (auto* prm = processor.apvts.getParameter (id))
                prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
        };
        set (MonolithProcessor::slotId (0, "source"), 1.0f);   // LFO 1
        set (MonolithProcessor::slotId (0, "dest"),   1.0f);   // E1 Cutoff
        set (MonolithProcessor::slotId (0, "amount"), 0.4f);
        set (MonolithProcessor::slotId (1, "source"), 3.0f);   // Mod Env
        set (MonolithProcessor::slotId (1, "dest"),   4.0f);   // E1 Morph
        set (MonolithProcessor::slotId (1, "amount"), -0.6f);
        for (int block = 0; block < 30; ++block)
        {
            juce::MidiBuffer midi;
            if (block == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            processor.processBlock (buffer, midi);
        }
        if (monolithEditor != nullptr) { monolithEditor->showPage (Page::Mod); monolithEditor->updateIndicators(); }
        if (! renderPage ("_mod"))
            return 1;
    }
    if (monolithEditor != nullptr) monolithEditor->showPage (Page::Events);

    // Switch to the SOUND EVENTS page, fire a riser so the meter moves, render again.
    if (auto* mode = processor.apvts.getParameter (MonolithProcessor::IDs::mode))
        mode->setValueNotifyingHost (1.0f);
    for (int block = 0; block < 40; ++block)
    {
        juce::MidiBuffer midi;
        if (block == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 120), 0);
        processor.processBlock (buffer, midi);
    }
    for (int i = 0; i < 20 && monolithEditor != nullptr; ++i)
        monolithEditor->updateIndicators();
    return renderPage ("_events") ? 0 : 1;
}
