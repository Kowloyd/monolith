// MONOLITH — gui_snapshot
// Renders the plugin editor to PNG files at 100 % and 2x, after playing a
// short phrase so the meter and activity lamp show live state.
//
// usage: gui_snapshot [output-prefix]

#include "PluginEditor.h"

#include <juce_audio_formats/juce_audio_formats.h>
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
    // SAMPLE SYNTH with a real (generated) recording: a decaying bell-like tone, looped.
    {
        const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("monolith_snapshot_bell.wav");
        juce::AudioBuffer<float> b (2, 96000);
        for (int i = 0; i < 96000; ++i)
        {
            const float t = (float) i / 48000.0f, env = std::exp (-2.2f * t) * std::min (1.0f, t * 400.0f);
            const float v = env * (0.55f * std::sin (2.0f * 3.14159f * 220.0f * t) + 0.25f * std::sin (2.0f * 3.14159f * 553.0f * t)
                                   + 0.12f * std::sin (2.0f * 3.14159f * 1197.0f * t));
            b.setSample (0, i, v);
            b.setSample (1, i, v * 0.9f);
        }
        juce::WavAudioFormat wav;
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::FileOutputStream> (file);
        if (auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (24)))
            writer->writeFromAudioSampleBuffer (b, 0, 96000);
        auto zone = SampleLibrary::makeZone (file, 0, 127, 57);
        zone.setProperty ("name", "Bell Tone", nullptr);
        zone.setProperty ("loop", 1, nullptr);
        zone.setProperty ("loopStart", 30000, nullptr);
        zone.setProperty ("loopEnd", 70000, nullptr);
        zone.setProperty ("end", 90000, nullptr);
        processor.sampleZones().appendChild (zone, nullptr);
        processor.rebuildSampleSynth();
        processor.sampleLibrary.waitUntilIdle (10000);
        processor.applySampleFixes();
        if (monolithEditor != nullptr)
        {
            monolithEditor->showPage (Page::SampleSynth);
            monolithEditor->samplePage().addFiles ({}, false);   // refresh the zone list
        }
        if (! renderPage ("_sample"))
            return 1;
        if (auto* prm = processor.apvts.getParameter (MonolithProcessor::ssId ("mode")))
            prm->setValueNotifyingHost (prm->convertTo0to1 (1.0f));
        if (auto* prm = processor.apvts.getParameter (MonolithProcessor::ssId ("grain.spray")))
            prm->setValueNotifyingHost (prm->convertTo0to1 (0.08f));
        if (monolithEditor != nullptr) { monolithEditor->samplePage().showSubPage (1); monolithEditor->samplePage().updateNow(); }
        if (! renderPage ("_sample_granular"))
            return 1;
        if (auto* prm = processor.apvts.getParameter (MonolithProcessor::ssId ("mode")))
            prm->setValueNotifyingHost (prm->convertTo0to1 (2.0f));   // Stretch
        if (monolithEditor != nullptr) { monolithEditor->samplePage().showSubPage (2); monolithEditor->samplePage().updateNow(); }
        if (! renderPage ("_sample_transform"))
            return 1;
        if (monolithEditor != nullptr) monolithEditor->samplePage().showSubPage (4);
        if (! renderPage ("_sample_fx"))
            return 1;
        if (monolithEditor != nullptr) monolithEditor->samplePage().showSubPage (0);
    }
    if (monolithEditor != nullptr)
    {
        monolithEditor->showPage (Page::SuperSaw);
        monolithEditor->sawPage().showSubPage (0);
        monolithEditor->sawPage().updateNow();
    }
    if (! renderPage ("_supersaw"))
        return 1;
    auto setSaw = [&processor] (const char* f, float v)
    {
        if (auto* prm = processor.apvts.getParameter (MonolithProcessor::swId (f)))
            prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    };
    setSaw ("config", 2.0f);    // Dense
    setSaw ("density", 16.0f);
    setSaw ("detune", 0.7f);
    if (monolithEditor != nullptr) monolithEditor->sawPage().updateNow();
    if (! renderPage ("_supersaw_dense"))
        return 1;
    setSaw ("config", 0.0f);
    setSaw ("density", 7.0f);
    setSaw ("detune", 0.35f);
    if (monolithEditor != nullptr) { monolithEditor->sawPage().showSubPage (1); monolithEditor->sawPage().updateNow(); }
    if (! renderPage ("_supersaw_tone"))
        return 1;
    if (monolithEditor != nullptr) monolithEditor->sawPage().showSubPage (2);
    if (! renderPage ("_supersaw_filter"))
        return 1;
    if (monolithEditor != nullptr) { monolithEditor->sawPage().showSubPage (0); monolithEditor->openEdit (Page::SuperSaw); }
    if (! renderPage ("_supersaw_edit"))
        return 1;
    if (monolithEditor != nullptr) { monolithEditor->showPage (Page::Events); monolithEditor->eventsPage().showEngineLayers (true); }
    if (! renderPage ("_events_layers"))
        return 1;
    if (monolithEditor != nullptr) monolithEditor->eventsPage().showEngineLayers (false);
    if (auto* prm = processor.apvts.getParameter (MonolithProcessor::routeId (0, "hi")))
        prm->setValueNotifyingHost (prm->convertTo0to1 (59.0f));   // a split, to show the router line
    if (monolithEditor != nullptr) monolithEditor->showPage (Page::Mixer);
    if (monolithEditor != nullptr) monolithEditor->updateIndicators();   // router line under the strips
    if (! renderPage ("_mixer"))
        return 1;
    if (auto* prm = processor.apvts.getParameter (MonolithProcessor::routeId (0, "hi")))
        prm->setValueNotifyingHost (prm->convertTo0to1 (127.0f));
    if (monolithEditor != nullptr) monolithEditor->openPresetBrowser();
    if (! renderPage ("_presets"))
        return 1;
    if (monolithEditor != nullptr) monolithEditor->showPage (Page::Mixer);   // closes nothing; next page resets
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
