// MONOLITH — soak: the Phase 8 endurance test, rendered offline (as fast as the machine allows)
// through the full plugin with all three engines, plus two checks from Phase 5:
//   1. ENDURANCE   hours of audio: random notes on several channels, MPE on and off, pitch bend,
//                  sustain, aftertouch, random parameter changes, MIDI TO changes, factory presets,
//                  Sound Events with engine layers. Every 10 minutes of audio: all notes off and a
//                  check that no voice is left. Checked on every block: no NaN / inf, nothing above
//                  0 dBFS. Reported: speed, memory (peak RSS) and CPU per 10-minute segment.
//   2. FREEZE      spectral freeze on Engine One held for 10 minutes: stays finite, level steady.
//   3. GRANULAR    8 held granular voices on the Sample Synth: CPU (% of one core).
//
// Usage:   soak [hours of audio, default 1] [block size, default 512]
// Output:  the report on stdout and in soak_report.txt (current folder). Exit code 0 = all passed.
// Build:   cmake -DMONOLITH_BUILD_SOAK=ON ...  (off by default)
#include "PluginProcessor.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#if JUCE_MAC || JUCE_LINUX
 #include <sys/resource.h>
#endif

using namespace juce;
using IDs = MonolithProcessor::IDs;

namespace
{
constexpr double kRate = 48000.0;

double maxRssMb()
{
#if JUCE_MAC || JUCE_LINUX
    struct rusage usage {};
    getrusage (RUSAGE_SELF, &usage);
   #if JUCE_MAC
    return (double) usage.ru_maxrss / (1024.0 * 1024.0);   // bytes on macOS
   #else
    return (double) usage.ru_maxrss / 1024.0;              // kilobytes on Linux
   #endif
#else
    return 0.0;   // not measured on this platform
#endif
}

double seconds (std::chrono::steady_clock::time_point since)
{
    return std::chrono::duration<double> (std::chrono::steady_clock::now() - since).count();
}

void set (MonolithProcessor& p, const String& id, float plain)
{
    if (auto* prm = p.apvts.getParameter (id))
        prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
}

struct Report
{
    StringArray lines;
    int failures = 0;

    void line (const String& s)
    {
        lines.add (s);
        std::printf ("%s\n", s.toRawUTF8());
        std::fflush (stdout);
    }
    void check (bool ok, const String& s)
    {
        if (! ok) ++failures;
        line ((ok ? "PASS  " : "FAIL  ") + s);
    }
};

// A generated two-second recording (a bell-like tone) as a Sample Synth zone over the whole keyboard.
bool addSample (MonolithProcessor& p, const File& file)
{
    AudioBuffer<float> b (2, 96000);
    for (int i = 0; i < 96000; ++i)
    {
        const float t = (float) i / 48000.0f, env = std::exp (-1.5f * t) * std::min (1.0f, t * 400.0f);
        const float v = env * (0.55f * std::sin (2.0f * 3.14159265f * 220.0f * t) + 0.25f * std::sin (2.0f * 3.14159265f * 553.0f * t)
                               + 0.12f * std::sin (2.0f * 3.14159265f * 1197.0f * t));
        b.setSample (0, i, v);
        b.setSample (1, i, v * 0.9f);
    }
    WavAudioFormat wav;
    file.deleteFile();
    {
        std::unique_ptr<OutputStream> out = std::make_unique<FileOutputStream> (file);
        auto writer = wav.createWriterFor (out, AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (24));
        if (writer == nullptr)
            return false;
        writer->writeFromAudioSampleBuffer (b, 0, 96000);
    }
    auto zone = SampleLibrary::makeZone (file, 0, 127, 57);
    zone.setProperty ("loop", 1, nullptr);
    zone.setProperty ("loopStart", 20000, nullptr);
    zone.setProperty ("loopEnd", 80000, nullptr);
    p.sampleZones().appendChild (zone, nullptr);
    p.rebuildSampleSynth();
    return p.sampleLibrary.waitUntilIdle (20000);
}

void prepare (MonolithProcessor& p, int block)
{
    p.setRateAndBufferSizeDetails (kRate, block);
    p.prepareToPlay (kRate, block);
}

// Renders 'blocks' blocks with no MIDI; returns the largest absolute sample (main + all buses).
float renderSilence (MonolithProcessor& p, AudioBuffer<float>& buffer, int blocks)
{
    float peak = 0.0f;
    for (int i = 0; i < blocks; ++i)
    {
        MidiBuffer none;
        buffer.clear();
        p.processBlock (buffer, none);
        peak = std::max (peak, buffer.getMagnitude (0, buffer.getNumSamples()));
    }
    return peak;
}

// ---------------------------------------------------------------------------
// 1. Endurance
// ---------------------------------------------------------------------------
void endurance (Report& report, double hours, int block, const File& sampleFile)
{
    report.line ("");
    report.line ("1. ENDURANCE: " + String (hours, 2) + " h of audio, block " + String (block) + ", all three engines");

    MonolithProcessor p;
    set (p, IDs::mode, 6.0f);   // All Three Engines
    for (int e = 0; e < 3; ++e)
        set (p, MonolithProcessor::evLayerId (e, "on"), 1.0f);
    prepare (p, block);
    report.check (addSample (p, sampleFile), "Sample Synth zone loaded");

    // Parameters that are fair game for random changes (not routing, MIDI TO, MPE, outputs or channel switches).
    std::vector<RangedAudioParameter*> randomisable;
    for (auto* prm : p.getParameters())
        if (auto* ranged = dynamic_cast<RangedAudioParameter*> (prm))
        {
            const auto id = ranged->getParameterID();
            if (id == IDs::mode || id == IDs::mpe || id.startsWith ("route.") || id.endsWith (".output") || id.endsWith (".on")
                || id == "master.gain")
                continue;
            randomisable.push_back (ranged);
        }
    report.line ("   " + String ((int) randomisable.size()) + " parameters change at random");

    Random rng (20261223);
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), block);
    struct Held { int channel, note, offAt; };
    std::vector<Held> held;
    held.reserve (256);

    const int64 total = (int64) (hours * 3600.0 * kRate);
    const int segmentBlocks = (int) (600.0 * kRate / block);   // 10 minutes of audio
    int64 badSamples = 0, overs = 0;
    int stuckFailures = 0, stuckChecks = 0, mpeOn = 0;
    bool sustain = false;
    std::vector<double> segmentSeconds, segmentRss;
    auto segmentStart = std::chrono::steady_clock::now();
    const auto runStart = segmentStart;
    int blockIndex = 0;

    for (int64 pos = 0; pos < total; pos += block, ++blockIndex)
    {
        MidiBuffer midi;
        const int mpeChannels = mpeOn ? 8 : 2;

        // Notes: about four per second, held 50 ms .. 4 s.
        if (rng.nextFloat() < 4.0f * (float) block / (float) kRate)
        {
            const int channel = mpeOn ? 2 + rng.nextInt (mpeChannels) : 1 + rng.nextInt (2);
            const int note = 24 + rng.nextInt (77);
            midi.addEvent (MidiMessage::noteOn (channel, note, (uint8) (20 + rng.nextInt (108))), rng.nextInt (block));
            if ((int) held.size() < 200)
                held.push_back ({ channel, note, blockIndex + 1 + (int) ((0.05 + 4.0 * rng.nextDouble()) * kRate / block) });
        }
        for (size_t i = 0; i < held.size();)
        {
            if (held[i].offAt <= blockIndex)
            {
                midi.addEvent (MidiMessage::noteOff (held[i].channel, held[i].note), 0);
                held[i] = held.back();
                held.pop_back();
            }
            else
                ++i;
        }
        // Controllers.
        if (rng.nextFloat() < 0.02f)
            midi.addEvent (MidiMessage::pitchWheel (1 + rng.nextInt (mpeChannels + 1), rng.nextInt (16384)), 0);
        if (rng.nextFloat() < 0.02f)
            midi.addEvent (MidiMessage::channelPressureChange (1 + rng.nextInt (mpeChannels + 1), rng.nextInt (128)), 0);
        if (rng.nextFloat() < 0.01f)
            midi.addEvent (MidiMessage::controllerEvent (1, 1, rng.nextInt (128)), 0);
        if (rng.nextFloat() < 0.003f)
        {
            sustain = ! sustain;
            midi.addEvent (MidiMessage::controllerEvent (1, 64, sustain ? 127 : 0), 0);
        }

        // Every ~2 s of audio: three random parameter changes. Every minute: MIDI TO. Every 5 minutes: a preset.
        if (blockIndex % (int) (2.0 * kRate / block) == 0)
            for (int k = 0; k < 3 && ! randomisable.empty(); ++k)
                randomisable[(size_t) rng.nextInt ((int) randomisable.size())]->setValueNotifyingHost (rng.nextFloat());
        if (blockIndex % (int) (60.0 * kRate / block) == 0)
            set (p, IDs::mode, (float) rng.nextInt (7));
        if (blockIndex % (int) (300.0 * kRate / block) == 0)
            p.presets.loadFactory (rng.nextInt (PresetManager::numFactory()));

        buffer.clear();
        p.processBlock (buffer, midi);
        for (int c = 0; c < buffer.getNumChannels(); ++c)
        {
            const float* d = buffer.getReadPointer (c);
            for (int i = 0; i < block; ++i)
            {
                if (! std::isfinite (d[i])) ++badSamples;
                else if (std::fabs (d[i]) > 1.0001f) ++overs;
            }
        }

        // End of a 10-minute segment: no voice may survive "all notes off".
        if ((blockIndex + 1) % segmentBlocks == 0)
        {
            MidiBuffer off;
            for (int c = 1; c <= 16; ++c)
            {
                off.addEvent (MidiMessage::controllerEvent (c, 64, 0), 0);
                off.addEvent (MidiMessage::allNotesOff (c), 0);
            }
            sustain = false;
            held.clear();
            buffer.clear();
            p.processBlock (buffer, off);
            renderSilence (p, buffer, (int) (2.0 * kRate / block));
            ++stuckChecks;
            const int left = p.activeVoices.load();
            if (left != 0)
            {
                ++stuckFailures;
                report.line ("   segment " + String (stuckChecks) + ": " + String (left) + " voices left after all notes off");
            }
            segmentSeconds.push_back (seconds (segmentStart));
            segmentRss.push_back (maxRssMb());
            report.line ("   " + String (stuckChecks * 10) + " min of audio: segment took " + String (segmentSeconds.back(), 1)
                         + " s (" + String (100.0 * segmentSeconds.back() / 600.0, 1) + " % of real time), peak memory "
                         + String (segmentRss.back(), 1) + " MB");
            if (rng.nextFloat() < 0.5f)
            {
                mpeOn = mpeOn ? 0 : 1;
                set (p, IDs::mpe, (float) mpeOn);
            }
            segmentStart = std::chrono::steady_clock::now();
        }
    }

    const double wall = seconds (runStart);
    report.line ("   rendered " + String (hours, 2) + " h of audio in " + String (wall / 60.0, 1) + " min ("
                 + String (hours * 3600.0 / wall, 1) + " x real time)");
    report.check (badSamples == 0, "no NaN / inf samples (" + String (badSamples) + ")");
    report.check (overs == 0, "nothing above 0 dBFS on any output (" + String (overs) + " samples)");
    report.check (stuckChecks > 0 && stuckFailures == 0, "no stuck voices after all notes off (" + String (stuckChecks) + " checks, "
                                                         + String (stuckFailures) + " failed)");
    if (segmentSeconds.size() >= 3)
    {
        // Compare the second segment (after warm-up) with the last.
        const double cpuRatio = segmentSeconds.back() / segmentSeconds[1];
        report.check (cpuRatio < 1.5, "CPU does not grow over time (last / second segment: " + String (cpuRatio, 2) + ")");
        const double growth = segmentRss.back() - segmentRss[1];
        report.check (segmentRss.back() <= 0.0 || growth < 50.0, "memory does not grow over time (+" + String (growth, 1)
                                                                  + " MB peak since the second segment)");
    }
    else
        report.line ("   (CPU and memory growth need at least 30 minutes of audio)");
}

// ---------------------------------------------------------------------------
// 2. Spectral freeze, 10 minutes
// ---------------------------------------------------------------------------
void freezeTest (Report& report, int block)
{
    report.line ("");
    report.line ("2. SPECTRAL FREEZE on Engine One, held 10 minutes");
    MonolithProcessor p;
    set (p, IDs::mode, 0.0f);
    set (p, MonolithProcessor::specId (IDs::e1Spec, "on"), 1.0f);
    set (p, MonolithProcessor::specId (IDs::e1Spec, "mix"), 1.0f);
    prepare (p, block);
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), block);

    const int blocksPerMinute = (int) (60.0 * kRate / block);
    std::vector<double> minuteRms;
    double sum = 0.0;
    int64 bad = 0;
    float peak = 0.0f;
    for (int b = 0; b < blocksPerMinute * 10 + (int) (kRate / block); ++b)
    {
        MidiBuffer midi;
        if (b == 0)
            for (int n : { 45, 52, 57, 64 })
                midi.addEvent (MidiMessage::noteOn (1, n, (uint8) 110), 0);
        if (b == (int) (0.5 * kRate / block))
            set (p, MonolithProcessor::specId (IDs::e1Spec, "freeze"), 1.0f);   // freeze while the chord sounds
        buffer.clear();
        p.processBlock (buffer, midi);
        if (b < (int) (kRate / block))
            continue;   // the first second: before and around the freeze
        const float* d = buffer.getReadPointer (0);
        for (int i = 0; i < block; ++i)
        {
            if (! std::isfinite (d[i])) ++bad;
            sum += (double) d[i] * d[i];
            peak = std::max (peak, std::fabs (d[i]));
        }
        if ((b - (int) (kRate / block) + 1) % blocksPerMinute == 0)
        {
            minuteRms.push_back (std::sqrt (sum / ((double) blocksPerMinute * block)));
            sum = 0.0;
        }
    }
    report.check (bad == 0 && peak <= 1.0001f, "finite and below 0 dBFS for 10 minutes (peak " + String (peak, 3) + ")");
    if (minuteRms.size() >= 2 && minuteRms.front() > 1.0e-6)
    {
        double worst = 0.0;
        for (const double r : minuteRms)
            worst = std::max (worst, std::fabs (20.0 * std::log10 (std::max (r, 1.0e-12) / minuteRms.front())));
        report.check (worst < 3.0, "level steady minute by minute (largest change " + String (worst, 2) + " dB, first minute "
                                   + String (20.0 * std::log10 (minuteRms.front()), 1) + " dBFS RMS)");
    }
    else
        report.check (false, "the frozen sound is audible (first minute RMS " + String (minuteRms.empty() ? 0.0 : minuteRms.front(), 6) + ")");
}

// ---------------------------------------------------------------------------
// 3. Granular CPU, 8 voices
// ---------------------------------------------------------------------------
void granularCpu (Report& report, int block, const File& sampleFile)
{
    report.line ("");
    report.line ("3. GRANULAR: 8 held voices on the Sample Synth");
    MonolithProcessor p;
    set (p, IDs::mode, 2.0f);
    set (p, MonolithProcessor::ssId ("mode"), 1.0f);   // Granular
    prepare (p, block);
    if (! addSample (p, sampleFile))
    {
        report.check (false, "Sample Synth zone loaded");
        return;
    }
    AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), block);
    MidiBuffer chord;
    for (int n : { 36, 43, 48, 55, 60, 64, 67, 72 })
        chord.addEvent (MidiMessage::noteOn (1, n, (uint8) 110), 0);
    buffer.clear();
    p.processBlock (buffer, chord);
    renderSilence (p, buffer, (int) (kRate / block));   // warm-up

    const double audioSeconds = 60.0;
    const auto t0 = std::chrono::steady_clock::now();
    const float peak = renderSilence (p, buffer, (int) (audioSeconds * kRate / block));
    const double cpu = 100.0 * seconds (t0) / audioSeconds;
    report.check (peak > 1.0e-3f, "the granular chord sounds (peak " + String (peak, 3) + ")");
    report.check (cpu < 20.0, "8 granular voices: " + String (cpu, 1) + " % of one core (target below 20 %, whole plugin)");
}
} // namespace

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI init;
    const double hours = argc > 1 ? jlimit (0.01, 48.0, String (argv[1]).getDoubleValue()) : 1.0;
    const int block = argc > 2 ? jlimit (16, 4096, String (argv[2]).getIntValue()) : 512;
    const auto sampleFile = File::getSpecialLocation (File::tempDirectory).getChildFile ("monolith_soak_tone.wav");

    Report report;
    report.line ("MONOLITH soak  " + Time::getCurrentTime().toString (true, true) + "  " + SystemStats::getOperatingSystemName()
                 + "  " + SystemStats::getCpuModel());
    endurance (report, hours, block, sampleFile);
    freezeTest (report, block);
    granularCpu (report, block, sampleFile);
    sampleFile.deleteFile();

    report.line ("");
    report.line (report.failures == 0 ? "ALL PASSED" : String (report.failures) + " CHECK(S) FAILED");
    File::getCurrentWorkingDirectory().getChildFile ("soak_report.txt").replaceWithText (report.lines.joinIntoString ("\n") + "\n");
    return report.failures == 0 ? 0 : 1;
}
