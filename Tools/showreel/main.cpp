// MONOLITH — showreel: short sections through the full plugin, mixed on one timeline.
// Usage: showreel <out.wav> [supersaw]   (with "supersaw": only the SuperSaw sections)
#include "PluginProcessor.h"

#include "monolith/core/Limiter.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cstdio>
#include <functional>

using namespace juce;
using IDs = MonolithProcessor::IDs;

namespace
{
constexpr double kRate = 48000.0;
constexpr int kBlock = 512;

struct Note { double t; int note; int vel; double dur; };

void set (MonolithProcessor& p, const String& id, float plain)
{
    if (auto* prm = p.apvts.getParameter (id))
        prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
}

void loadPreset (MonolithProcessor& p, const String& name)
{
    for (int i = 0; i < PresetManager::numFactory(); ++i)
        if (PresetManager::factoryInfo (i).name == name)
            p.presets.loadFactory (i);
}

AudioBuffer<float> render (std::function<void (MonolithProcessor&)> setup, const std::vector<Note>& notes, double seconds)
{
    MonolithProcessor p;
    setup (p);
    p.setRateAndBufferSizeDetails (kRate, kBlock);
    p.prepareToPlay (kRate, kBlock);
    p.sampleLibrary.waitUntilIdle (20000);

    const int total = (int) (seconds * kRate);
    AudioBuffer<float> out (2, total + kBlock);
    out.clear();
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), kBlock);
    for (int pos = 0; pos < total; pos += kBlock)
    {
        MidiBuffer midi;
        for (const auto& n : notes)
        {
            const int on = (int) (n.t * kRate), off = (int) ((n.t + n.dur) * kRate);
            if (on >= pos && on < pos + kBlock)  midi.addEvent (MidiMessage::noteOn (1, n.note, (uint8) n.vel), on - pos);
            if (off >= pos && off < pos + kBlock) midi.addEvent (MidiMessage::noteOff (1, n.note), off - pos);
        }
        buffer.clear();
        p.processBlock (buffer, midi);
        for (int c = 0; c < 2; ++c)
            out.copyFrom (c, pos, buffer, c, 0, kBlock);
    }
    out.setSize (2, total, true);
    return out;
}

AudioBuffer<float> preset (const String& name, const std::vector<Note>& notes, double seconds)
{
    return render ([name] (MonolithProcessor& p) { loadPreset (p, name); }, notes, seconds);
}

std::vector<Note> chord (double t, std::initializer_list<int> keys, int vel, double dur, double strum = 0.0)
{
    std::vector<Note> v;
    int i = 0;
    for (int k : keys) v.push_back ({ t + strum * i++, k, vel, dur });
    return v;
}

void append (std::vector<Note>& a, const std::vector<Note>& b) { a.insert (a.end(), b.begin(), b.end()); }

bool writeWav (const File& file, const AudioBuffer<float>& b, int bits)
{
    file.deleteFile();
    WavAudioFormat wav;
    std::unique_ptr<OutputStream> stream = std::make_unique<FileOutputStream> (file);
    auto writer = wav.createWriterFor (stream, AudioFormatWriterOptions{}.withSampleRate (kRate).withNumChannels (2).withBitsPerSample (bits));
    return writer != nullptr && writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
}
} // namespace

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI init;
    const File out = File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "MONOLITH_showreel.wav");

    struct Part { double at; AudioBuffer<float> audio; const char* label; };
    std::vector<Part> parts;

    if (argc > 2 && String (argv[2]) == "supersaw")
    {
        auto sawOnly = [] (const String& name)
        {
            return [name] (MonolithProcessor& p) { loadPreset (p, name); set (p, IDs::mode, 4.0f); };
        };
        // 1. Lead: a rising arpeggio and a held top note.
        {
            std::vector<Note> n;
            const int line[] = { 57, 60, 64, 69, 72, 69, 64, 60, 57, 62, 65, 69, 74, 69, 65, 62 };
            for (int i = 0; i < 16; ++i) n.push_back ({ i * 0.19, line[i], 100, 0.17 });
            n.push_back ({ 3.1, 76, 110, 1.6 });
            parts.push_back ({ 0.0, preset ("Supersaw Lead", n, 5.4), "SuperSaw - Supersaw Lead (Classic, 7 saws)" });
        }
        // 2. Hyper Wall: slow cinematic chords, 9 saws, spectral blur.
        {
            std::vector<Note> n;
            append (n, chord (0.0, { 38, 50, 57, 62, 65 }, 100, 3.6));
            append (n, chord (3.8, { 34, 46, 53, 58, 62 }, 100, 3.6));
            parts.push_back ({ 5.6, preset ("Hyper Wall", n, 10.5), "SuperSaw - Hyper Wall (Dense, 16 saws, spectral)" });
        }
        // 3. Plucks.
        {
            std::vector<Note> n;
            const int roots[] = { 57, 53, 60, 55 };
            for (int bar = 0; bar < 4; ++bar)
                for (int k = 0; k < 6; ++k)
                    append (n, chord (bar * 1.2 + k * 0.2, { roots[bar], roots[bar] + 4 - (bar % 2), roots[bar] + 7 }, 70 + 8 * (k % 3), 0.12));
            parts.push_back ({ 16.4, preset ("Saw Pluck", n, 5.6), "SuperSaw - Saw Pluck" });
        }
        // 4. Legato glide lead: overlapping notes slide.
        {
            std::vector<Note> n { { 0.0, 64, 100, 0.9 }, { 0.8, 67, 100, 0.5 }, { 1.2, 72, 100, 0.9 }, { 2.0, 71, 100, 0.4 },
                                  { 2.3, 69, 100, 0.5 }, { 2.7, 67, 100, 0.6 }, { 3.2, 64, 100, 1.4 } };
            parts.push_back ({ 22.2, preset ("Glide Lead", n, 5.2), "SuperSaw - Glide Lead (Asymmetric, legato, glide)" });
        }
        // 5. Mono unison bass.
        {
            std::vector<Note> n;
            const int bass[] = { 33, 33, 45, 33, 36, 36, 48, 36, 31, 31, 43, 31, 29, 41, 29, 40 };
            for (int i = 0; i < 16; ++i) n.push_back ({ i * 0.25, bass[i], 110, 0.2 });
            parts.push_back ({ 27.6, render (sawOnly ("Unison Bass"), n, 4.6), "SuperSaw - Unison Bass (mono, sub)" });
        }
        // 6. Layer: Engine One bells over a saw pad.
        {
            std::vector<Note> n;
            append (n, chord (0.0, { 48, 55, 60, 64, 67 }, 100, 3.0, 0.03));
            append (n, chord (3.2, { 45, 52, 57, 60, 64 }, 100, 3.0, 0.03));
            parts.push_back ({ 32.4, preset ("Bells Over Saws", n, 8.5), "Layer - Bells Over Saws (Engine One + SuperSaw)" });
        }
        // 7. Retrigger stabs.
        {
            std::vector<Note> n;
            for (int i = 0; i < 6; ++i) append (n, chord (i * 0.45 + (i >= 3 ? 0.3 : 0.0), { 50, 57, 62, 65 }, 115, 0.15));
            parts.push_back ({ 41.0, render (sawOnly ("Retrigger Stab"), n, 4.0), "SuperSaw - Retrigger Stab (Wide, phase reset + random)" });
        }
    }
    else
    {

    // 1. MATTER: struck steel and glass body.
    {
        std::vector<Note> n { { 0.0, 48, 110, 1.0 }, { 0.7, 55, 90, 1.0 }, { 1.4, 60, 95, 1.0 }, { 2.1, 64, 85, 1.0 } };
        append (n, chord (3.2, { 36, 43, 48, 55 }, 120, 2.5, 0.02));
        parts.push_back ({ 0.0, preset ("Steel Cathedral", n, 7.5), "Engine One / MATTER - Steel Cathedral" });
    }
    // 2. Analog section: brass chords.
    {
        std::vector<Note> n;
        append (n, chord (0.0, { 48, 55, 60, 64 }, 100, 1.8));
        append (n, chord (2.0, { 45, 52, 57, 60 }, 100, 1.8));
        append (n, chord (4.0, { 41, 48, 53, 57 }, 105, 2.2));
        parts.push_back ({ 8.0, preset ("Analog Brass", n, 7.5), "Engine One / Analog - Analog Brass" });
    }
    // 3. Analog: hard-sync lead.
    {
        std::vector<Note> n;
        const int mel[] = { 60, 63, 67, 70, 72, 70, 67, 63, 65, 67 };
        for (int i = 0; i < 10; ++i) n.push_back ({ 0.28 * i, mel[i], 100, 0.26 });
        parts.push_back ({ 16.0, preset ("Sync Lead", n, 4.0), "Engine One / Analog - Sync Lead" });
    }
    // 4. Analog > Body: a bowed steel plate.
    parts.push_back ({ 20.5, preset ("Bowed Steel", chord (0.0, { 43, 50, 55 }, 100, 4.5, 0.15), 7.5), "Engine One / Analog > Body - Bowed Steel" });
    // 5. Spectral module: glass with an octave-up shimmer.
    {
        std::vector<Note> n { { 0.0, 72, 100, 2.0 }, { 0.5, 76, 90, 2.0 }, { 1.0, 79, 90, 2.0 }, { 1.5, 84, 95, 3.0 } };
        parts.push_back ({ 28.5, preset ("Glass Shimmer", n, 7.0), "Engine One + Spectral - Glass Shimmer" });
    }
    // 6. Sound Events: riser -> impact + sub drop.
    parts.push_back ({ 36.0, preset ("Spectral Riser", { { 0.0, 60, 110, 0.5 } }, 8.5), "Sound Events - Spectral Riser" });
    parts.push_back ({ 44.0, preset ("Impact Slam", { { 0.0, 60, 127, 0.5 } }, 6.0), "Sound Events - Impact Slam" });
    parts.push_back ({ 44.0, preset ("Sub Drop Abyss", { { 0.0, 48, 120, 0.5 } }, 7.0), "Sound Events - Sub Drop Abyss" });

    // 7. Sample Synth: a recording made from MONOLITH itself, played as an instrument.
    const File sampleFile = File::getSpecialLocation (File::tempDirectory).getChildFile ("monolith_showreel_bell.wav");
    writeWav (sampleFile, preset ("Ceramic Bells", { { 0.0, 60, 115, 0.2 } }, 2.5), 24);
    auto sampler = [&] (std::function<void (MonolithProcessor&)> extra)
    {
        return [&sampleFile, extra] (MonolithProcessor& p)
        {
            set (p, IDs::mode, 2.0f);   // MIDI TO: Sample Synth
            p.sampleZones().appendChild (SampleLibrary::makeZone (sampleFile, 0, 127, 60), nullptr);
            p.rebuildSampleSynth();
            set (p, MonolithProcessor::ssId ("release"), 1.2f);
            extra (p);
        };
    };
    {
        std::vector<Note> n;
        const int mel[] = { 48, 55, 60, 62, 67, 72, 74, 79, 84 };
        for (int i = 0; i < 9; ++i) n.push_back ({ 0.45 * i, mel[i], 100, 0.6 });
        append (n, chord (4.3, { 36, 43, 52, 59, 64 }, 100, 1.8, 0.04));
        parts.push_back ({ 52.5, render (sampler ([] (MonolithProcessor&) {}), n, 7.5), "Sample Synth - clean, across five octaves" });
    }
    {
        std::vector<Note> n;
        const int mel[] = { 36, 36, 43, 36, 39, 36, 46, 43 };
        for (int i = 0; i < 8; ++i) n.push_back ({ 0.25 * i, mel[i], 110, 0.2 });
        append (n, chord (2.2, { 24, 31, 36 }, 120, 2.0));
        parts.push_back ({ 60.5, render (sampler ([] (MonolithProcessor& p)
        {
            set (p, MonolithProcessor::ssId ("fx.type"), 2.0f);   // Fold
            set (p, MonolithProcessor::ssId ("fx.drive"), 0.45f);
            set (p, MonolithProcessor::ssId ("fx.bits"), 8.0f);
            set (p, MonolithProcessor::ssId ("filter.type"), 7.0f);   // Ladder
            set (p, MonolithProcessor::ssId ("filter.cutoff"), 1800.0f);
            set (p, MonolithProcessor::ssId ("filter.resonance"), 0.5f);
        }), n, 5.5), "Sample Synth - fold distortion, 8 bit, ladder filter" });
    }

    }

    // Quiet sections are brought up towards about -24 dB RMS (at most +12 dB); loud ones stay as they are.
    for (auto& part : parts)
    {
        double sum = 0.0;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < part.audio.getNumSamples(); ++i)
                sum += (double) part.audio.getSample (c, i) * part.audio.getSample (c, i);
        const double rms = std::sqrt (sum / (2.0 * part.audio.getNumSamples()));
        const float gain = (float) jlimit (1.0, 4.0, 0.063 / std::max (rms, 1.0e-6));
        part.audio.applyGain (gain);
        std::printf ("%-52s level %+5.1f dB\n", part.label, 20.0 * std::log10 (gain));
    }

    // Mix on one timeline, through a final -1 dBFS limiter.
    double end = 0.0;
    for (const auto& part : parts) end = std::max (end, part.at + part.audio.getNumSamples() / kRate);
    AudioBuffer<float> mix (2, (int) (end * kRate) + 1);
    mix.clear();
    for (const auto& part : parts)
        for (int c = 0; c < 2; ++c)
            mix.addFrom (c, (int) (part.at * kRate), part.audio, c, 0, part.audio.getNumSamples());
    monolith::Limiter limiter;
    limiter.prepare ((float) kRate);
    limiter.process (mix.getWritePointer (0), mix.getWritePointer (1), mix.getNumSamples());

    if (! writeWav (out, mix, 24))
        return 1;
    for (const auto& part : parts)
        std::printf ("%5.1f s  %s\n", part.at, part.label);
    std::printf ("wrote %s (%.1f s), peak %.3f\n", out.getFullPathName().toRawUTF8(), end, (double) mix.getMagnitude (0, mix.getNumSamples()));
    return 0;
}
