// MONOLITH — renders a demo WAV through the full plugin (engines, filter,
// modulation, mixer, limiter), exactly as a DAW would play it.
// Usage: plugin_render <out.wav> [filter|spectral]

#include "PluginProcessor.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cstdio>

using namespace juce;
using IDs = MonolithProcessor::IDs;

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI init;
    const File out = File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "MONOLITH_v0.5_demo.wav");

    const bool spectralDemo = argc > 2 && String (argv[2]) == "spectral";
    const String preset = argc > 3 ? String (argv[3]) : String();   // "preset" mode: render a factory preset by name

    MonolithProcessor p;
    auto set = [&p] (const String& id, float plain)
    {
        if (auto* prm = p.apvts.getParameter (id))
            prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
    };
    // Parameter changes during the render: { time in s, id, value }.
    struct Automation { double t; String id; float value; };
    std::vector<Automation> automation;

    // A dark metal plate pad: ladder filter breathing with a slow random LFO,
    // the envelope morphing steel into glass while a chord is held.
    set (IDs::materialA, 0.0f);      // Steel
    set (IDs::materialB, 3.0f);      // Glass
    set (IDs::shape, 1.0f);          // Plate
    set (IDs::hardness, 0.35f);
    set (IDs::damping, 2.5f);
    set (IDs::e1Volume, 6.0f);
    set (IDs::e1FilterType, 7.0f);   // Ladder 24
    set (IDs::e1Cutoff, 700.0f);
    set (IDs::e1Resonance, 0.55f);
    set (IDs::e1Drive, 0.3f);
    set (IDs::lfo1Shape, 6.0f);      // Smooth Random
    set (IDs::lfo1Rate, 0.6f);
    set (IDs::lfo2Shape, 0.0f);      // Sine
    set (IDs::lfo2Rate, 0.15f);
    set (IDs::envAttack, 3.0f);
    set (IDs::envDecay, 4.0f);
    set (IDs::envSustain, 0.7f);
    set (IDs::envRelease, 3.0f);
    const float slots[][3] = {
        { 1, 1,  0.35f },   // LFO 1 -> cutoff
        { 3, 1,  0.45f },   // Mod Env -> cutoff (opens as the chord is held)
        { 3, 4,  0.9f  },   // Mod Env -> morph (steel -> glass)
        { 2, 9,  0.5f  },   // LFO 2 -> pan
        { 4, 3,  0.4f  },   // Velocity -> drive
    };
    for (int i = 0; i < (int) (sizeof (slots) / sizeof (slots[0])); ++i)
    {
        set (MonolithProcessor::slotId (i, "source"), slots[i][0]);
        set (MonolithProcessor::slotId (i, "dest"),   slots[i][1]);
        set (MonolithProcessor::slotId (i, "amount"), slots[i][2]);
    }

    if (spectralDemo)
    {
        // Glass through the spectral module: a blurred octave-up "shimmer" cloud
        // mixed with the dry hits; at 8 s FREEZE holds the cloud as a drone for 5 s.
        for (int i = 0; i < 5; ++i)
        {
            set (MonolithProcessor::slotId (i, "source"), 0.0f);
            set (MonolithProcessor::slotId (i, "amount"), 0.0f);
        }
        set (IDs::materialA, 3.0f);   // Glass
        set (IDs::materialB, 0.0f);   // Steel
        set (IDs::e1FilterType, 0.0f);
        set (IDs::e1Volume, 6.0f);
        const auto spec = [] (const char* f) { return MonolithProcessor::specId (MonolithProcessor::IDs::e1Spec, f); };
        set (spec ("on"), 1.0f);
        set (spec ("shift"), 12.0f);
        set (spec ("blur"), 0.7f);
        set (spec ("contrast"), 0.2f);
        set (spec ("tilt"), 0.0f);
        set (spec ("mix"), 0.6f);
        // LFO 2 slowly bends the spectral shift +-3 semitones.
        set (IDs::lfo2Rate, 0.12f);
        set (MonolithProcessor::slotId (0, "source"), 2.0f);
        set (MonolithProcessor::slotId (0, "dest"), (float) monolith::ModDest::E1SpecShift);
        set (MonolithProcessor::slotId (0, "amount"), 0.125f);
        automation.push_back ({ 8.0, spec ("freeze"), 1.0f });
        automation.push_back ({ 13.0, spec ("freeze"), 0.0f });
    }

    if (argc > 2 && String (argv[2]) == "preset")
    {
        for (int i = 0; i < PresetManager::numFactory(); ++i)
            if (PresetManager::factoryInfo (i).name == preset)
                p.presets.loadFactory (i);
        std::printf ("preset: %s\n", p.presets.currentName().toRawUTF8());
    }

    const double sr = 48000.0;
    const int block = 512, seconds = 18;
    p.setRateAndBufferSizeDetails (sr, block);
    p.prepareToPlay (sr, block);

    // Strikes re-excite the plate (it is a struck body), notes held for the envelope.
    struct Ev { double t; int note; int vel; bool on; };
    std::vector<Ev> evs;
    const int transpose = (spectralDemo || preset.isNotEmpty()) ? 12 : 0;   // one octave up for the glass and preset demos
    const int chordA[] = { 38, 45, 50, 57 }, chordB[] = { 36, 43, 51, 55 };
    for (int bar = 0; bar < 4; ++bar)
    {
        const int* chord = (bar % 2 == 0) ? chordA : chordB;
        const double start = bar * 4.0;
        for (int hit = 0; hit < (preset.isNotEmpty() ? 1 : 4); ++hit)   // presets: one held chord per bar
            for (int n = 0; n < 4; ++n)
                evs.push_back ({ start + hit * 1.0 + n * 0.03, chord[n] + transpose, hit == 0 ? 110 : 60 + 10 * hit, true });
        for (int n = 0; n < 4; ++n)
            evs.push_back ({ start + 3.9, chord[n] + transpose, 0, false });
    }

    AudioBuffer<float> all (2, (int) sr * seconds);
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), block);
    for (int pos = 0; pos + block <= all.getNumSamples(); pos += block)
    {
        for (const auto& a : automation)
            if ((int) (a.t * sr) >= pos && (int) (a.t * sr) < pos + block)
                set (a.id, a.value);
        MidiBuffer midi;
        for (const auto& e : evs)
        {
            const int s = (int) (e.t * sr);
            if (s >= pos && s < pos + block)
                midi.addEvent (e.on ? MidiMessage::noteOn (1, e.note, (uint8) e.vel) : MidiMessage::noteOff (1, e.note), s - pos);
        }
        buffer.clear();
        p.processBlock (buffer, midi);
        for (int c = 0; c < 2; ++c)
            all.copyFrom (c, pos, buffer, c, 0, block);
    }

    out.deleteFile();
    WavAudioFormat wav;
    std::unique_ptr<OutputStream> stream = std::make_unique<FileOutputStream> (out);
    auto writer = wav.createWriterFor (stream, AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
    if (writer == nullptr)
        return 1;
    writer->writeFromAudioSampleBuffer (all, 0, all.getNumSamples());
    std::printf ("wrote %s, peak %.3f\n", out.getFullPathName().toRawUTF8(), (double) all.getMagnitude (0, all.getNumSamples()));
    return 0;
}
